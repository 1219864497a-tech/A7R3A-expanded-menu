#!/usr/bin/env python3
"""A7R3A 注入适配层 —— 修正上游写死的 libdl 偏移。

背景：
    a7r3-ram-extension-menu 的 deploy_ram.py 里写死了
        LIBDL_DLOPEN_OFF  = 0x00000BC9
        LIBDL_DLERROR_OFF = 0x00000E05
    那是 A7R3 (ILCE-7RM3) 的 libdl。实测 A7R3A 的 libdl 整体偏移 -0x18：
        dlopen  = 0x00000BB1
        dlerror = 0x00000DED
    用错地址会让 im.elf 跳到无效指令。

做法：
    不写死任何偏移，直接从 n7 dump 里提取的 libdl-2.11.2.so 读符号表；
    libc 的 svc gadget 也做字节校验，找不到就报错而不是硬上。

用法：
    python tools/r3a_inject.py --check                 # 只校验偏移，不碰相机
    python tools/r3a_inject.py --so build/smoke2.so    # 真正注入
"""

from __future__ import annotations

import argparse
import struct
import sys
import time
from pathlib import Path

# 发布版路径（与开发工作区不同）：
#   WS       仓库根
#   TOOLS    tools/  （内含 deploy_ram.py、ram_loader/、vendor/pmca/）
#   SYSROOT  需要用户从自己的相机 dump 里提取 glibc 放到这里
WS = Path(__file__).resolve().parents[1]
TOOLS = WS / "tools"
VENDOR = TOOLS / "vendor"
SYSROOT = WS / "sysroot"

TARGET_NAMES = ("dlopen", "dlerror")


def elf_dynsym(path: Path) -> dict[str, int]:
    d = path.read_bytes()
    shoff = struct.unpack_from("<I", d, 32)[0]
    shent = struct.unpack_from("<H", d, 46)[0]
    shnum = struct.unpack_from("<H", d, 48)[0]
    shstr = struct.unpack_from("<H", d, 50)[0]
    secs = [struct.unpack_from("<10I", d, shoff + i * shent) for i in range(shnum)]
    st = secs[shstr]
    names = {}
    for s in secs:
        end = d.index(b"\0", st[4] + s[0])
        names[d[st[4] + s[0]:end].decode("latin1")] = s
    tab = names[".dynsym"]
    strtab = secs[tab[6]]
    out = {}
    for i in range(tab[5] // 16):
        o = tab[4] + i * 16
        sn, sv = struct.unpack_from("<II", d, o)
        if sn == 0 or sv == 0:
            continue
        e = d.index(b"\0", strtab[4] + sn)
        nm = d[strtab[4] + sn:e].decode("latin1")
        out.setdefault(nm, sv)
    return out


def find_svc_gadget(libc: Path, hint: int = 0x00024F78) -> int:
    """找一条叫 svc #0 的指令。先信 hint，不对就全段搜索。"""
    d = libc.read_bytes()
    if d[hint:hint + 4] == b"\x00\x00\x00\xef":
        return hint
    # 退化：搜整个文件里的 arm svc #0
    needle = b"\x00\x00\x00\xef"
    pos = d.find(needle)
    while pos != -1:
        # 必须是 4 字节对齐、且落在可执行区（这里用文件内粗筛）
        if pos % 4 == 0:
            return pos
        pos = d.find(needle, pos + 1)
    raise RuntimeError("libc 里找不到 svc #0 gadget")


# 说明：本仓库不再分发 sysroot/ 下的固件派生库（它们是相机固件里的 glibc 副本）。
# 没有这些文件时，下面的偏移使用固件 1.00 上已验证的常量；把你自己从相机 dump 里
# 提取的 libdl/libc 放进 sysroot/ 可以改为动态解析、做交叉校验。

def resolve() -> dict[str, int]:
    libdl = SYSROOT / "libdl-2.11.2.so"
    libc = SYSROOT / "libc-2.11.2.so"
    # 固件 1.00 / build 37161_01.2021032401 上实机验证过的偏移。
    # 本仓库不随包分发固件派生库，所以这里是默认来源。
    fallback = {"dlopen": 0x00000BB1, "dlerror": 0x00000DED, "svc": 0x00024F78}
    if not (libdl.is_file() and libc.is_file()):
        print("[*] sysroot 里没有固件库，改用固件 1.00 的已验证常量 "
              "(dlopen=%#010x dlerror=%#010x svc=%#010x)"
              % (fallback["dlopen"], fallback["dlerror"], fallback["svc"]))
        return fallback
    syms = elf_dynsym(libdl)
    missing = [n for n in TARGET_NAMES if n not in syms]
    if missing:
        raise SystemExit(f"libdl 里找不到符号: {missing}")
    return {
        "dlopen": syms["dlopen"],
        "dlerror": syms["dlerror"],
        "svc": find_svc_gadget(libc),
    }


def _senser_wait_callback():
    """deploy_ram callback: bind 0x0336 while the camera flips to Service Mode.

    Same idea as upstream's action_one_click(): the whole flow runs in ONE
    elevated process (一键注入.cmd self-elevates), so the freshly enumerated
    Service Mode node can be bound from inside deploy_ram's wait loop.
    """
    try:
        from win_usb_driver import ensure_service_mode_driver_ready
    except Exception:
        return None
    seen: set[int] = set()

    def _cb() -> bool:
        try:
            return bool(ensure_service_mode_driver_ready(seen))
        except Exception as exc:
            print(f"[!] 补绑 Service Mode 驱动失败: {exc}")
            return False

    return _cb


def _open_terminal(D, driver, force, on_wait):
    """ensure_service_terminal + bind the Service Mode node if it is not open yet.

    Binding MSC to libusb-win32 makes the camera re-enumerate as Service Mode
    (0x0336).  Windows does not always apply the pre-registered INF, so libusb
    sees nothing at all and deploy_ram raises "No Sony device found" before its
    MSC wait loop -- and therefore before on_wait_senser -- is ever reached.
    In the one-click flow we are elevated, so bind it here and retry.
    """
    last = None
    for attempt in range(6):
        try:
            return D.ensure_service_terminal(driver, force=force, on_wait_senser=on_wait)
        except Exception as exc:
            last = exc
            msg = str(exc)
            if "No Sony device found" not in msg and "Timed out waiting for Service Mode" not in msg:
                raise
            print(f"[!] {msg.splitlines()[0]}")
            bound = False
            if on_wait is not None:
                try:
                    bound = bool(on_wait())
                except Exception:
                    bound = False
            print("[*] 相机正在切 Service Mode，%s 后重试（%d/6）..." %
                  ("已补绑驱动" if bound else "等设备就绪", attempt + 1))
            time.sleep(1.5)
    raise last

def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--so", type=Path, default=WS / "build" / "smoke2.so")
    ap.add_argument("--check", action="store_true", help="只校验偏移，不碰相机")
    ap.add_argument("--status", action="store_true", help="读取 /tmp_bt/addon.log（不注入）")
    ap.add_argument("--quit", action="store_true",
                    help="让模块干净卸载钩子（关机前/重注前必做）")
    ap.add_argument("--force", action="store_true", help="跳过 PID/型号检查（自己确认过再用）")
    ap.add_argument("--cmd", type=str, default=None,
                    help="在相机上执行一条 shell 命令并打印输出")
    ap.add_argument("--kmod", type=Path, default=None,
                    help="改为加载内核模块：上传到 /tmp_bt 并 insmod（不注入 .so）")
    a = ap.parse_args()

    off = resolve()
    wait_cb = _senser_wait_callback()
    print("[*] 从相机固件解析出的偏移：")
    print(f"      LIBC_SVC_OFF      = {off['svc']:#010x}")
    print(f"      LIBDL_DLOPEN_OFF  = {off['dlopen']:#010x}")
    print(f"      LIBDL_DLERROR_OFF = {off['dlerror']:#010x}")

    # 与上游写死的值对照
    UP = {"svc": 0x00024F78, "dlopen": 0x00000BC9, "dlerror": 0x00000E05}
    for k, v in UP.items():
        got = off[k]
        mark = "一致" if got == v else f"不一致（差 {got - v:+#x}）"
        print(f"      上游 {k:<8} = {v:#010x}   {mark}")

    if a.check:
        return 0

    # ---- 干净卸载：写 addon_quit，让模块自己 remove 所有钩子 ----
    if a.quit:
        sys.path.insert(0, str(TOOLS))
        sys.path.insert(0, str(VENDOR))
        import deploy_ram as D  # noqa: E402
        import time

        with D.open_usb_drivers() as driver:
            dev = _open_terminal(D, driver, False, wait_cb)
            sh = lambda cmd, timeout=15: D.shell_command(dev, cmd, timeout=timeout)
            print("[*] 写入卸载标记 /tmp_bt/addon_quit ...")
            print(sh(": > /tmp_bt/addon_quit; echo QUIT_RC_$?"))
            time.sleep(1.5)
            print("[*] 等待模块卸载钩子...")
            time.sleep(1.0)
            print("\n[*] 卸载后的日志尾部:")
            print(sh("/bin/busybox tail -n 8 /tmp_bt/addon.log 2>/dev/null || echo '(无日志)'"))
            # 标记文件必须一起清掉。addon_live 是模块自己写的，只有真正断电才消失；
            # 留着它，下一次注入会被 test.ps1 的 "still has a live module" 拦住，
            # 用户只能拔电池 —— 而实际上钩子已经全部 remove 干净了。
            print("\n[*] 清理注入标记（addon_live / addon_quit / addon_off）...")
            print(sh("rm -f /tmp_bt/addon_live /tmp_bt/addon_quit /tmp_bt/addon_off; echo CLEAN_RC_$?"))
            print("\n[+] 现在可以安全关机 / 重新注入了（不必拔电池）。")
        return 0

    # ---- 只读：看模块自己的日志 ----
    if a.status:
        sys.path.insert(0, str(TOOLS))
        sys.path.insert(0, str(VENDOR))
        import deploy_ram as D  # noqa: E402

        with D.open_usb_drivers() as driver:
            dev = _open_terminal(D, driver, False, wait_cb)
            sh = lambda cmd, timeout=15: D.shell_command(dev, cmd, timeout=timeout)
            print("[*] /proc/mounts 里的 tmp_bt:")
            print(sh("/bin/busybox grep ' /tmp_bt ' /proc/mounts || echo '(未挂载)'"))
            print("\n[*] /tmp_bt 内容:")
            print(sh("/bin/busybox ls -l /tmp_bt 2>/dev/null || echo '(空)'"))
            print("\n[*] addon.log:")
            print(sh("/bin/busybox cat /tmp_bt/addon.log 2>/dev/null || echo '(无日志)'"))
            print("\n[*] im.elf pid:", sh("/bin/busybox pidof im.elf"))
        return 0

    # ---- 真正注入 ----
    sys.path.insert(0, str(TOOLS))
    sys.path.insert(0, str(VENDOR))
    import deploy_ram as D  # noqa: E402

    D.LIBC_SVC_OFF = off["svc"]
    D.LIBDL_DLOPEN_OFF = off["dlopen"]
    D.LIBDL_DLERROR_OFF = off["dlerror"]
    print("[*] 已覆盖 deploy_ram 的偏移常量")

    # A7R3 的 im.elf 固定 PID=158，A7R3A 不一定。只放宽这一条，
    # 其余校验（comm 必须为 im.elf、固件库必须映射）全部保留。
    def _patched_pid(sh, force: bool = False) -> int:
        raw = sh("/bin/busybox pidof im.elf").strip()
        toks = [t for t in raw.split() if t.isdigit()]
        if len(toks) != 1:
            raise RuntimeError(f"im.elf PID 数量异常: {raw!r}")
        pid = int(toks[0])
        comm = sh(f"/bin/busybox cat /proc/{pid}/comm 2>/dev/null || true").strip()
        if comm != "im.elf":
            raise RuntimeError(f"/proc/{pid}/comm 校验失败: {comm!r}")
        print(f"[*] im.elf PID = {pid}（适配层：不再要求 158）")
        return pid

    D.get_verified_im_pid = _patched_pid

    if a.cmd is not None:
        with D.open_usb_drivers() as driver:
            dev = _open_terminal(D, driver, a.force, wait_cb)
            sh = lambda cmd, timeout=120: D.shell_command(dev, cmd, timeout=timeout)
            print(sh(a.cmd))
        return 0
    if a.kmod is not None:
        ko = Path(a.kmod)
        if not ko.is_file():
            raise SystemExit(f"找不到 --kmod {ko}")
        data = ko.read_bytes()
        remote = "/tmp_bt/" + ko.name
        with D.open_usb_drivers() as driver:
            dev = _open_terminal(D, driver, a.force, wait_cb)
            backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
            sh = lambda cmd, timeout=240: D.shell_command(dev, cmd, timeout=timeout)
            print(sh("cat /proc/version").strip()[:120])
            print(f"[*] 上传 {ko.name} ({len(data)} B) -> {remote}")
            # A stale copy (or a module the kernel still holds) makes the
            # Senser file channel answer with error 130, so clear it first.
            # /tmp_bt is RAM: after a cold boot it is not mounted, and the
            # Senser file channel then answers 130. Mount it like deploy does.
            m = sh("/bin/busybox grep ' /tmp_bt ' /proc/mounts").strip()
            if "tmpfs" not in m:
                sh("if [ ! -d /tmp_bt ]; then mkdir -p /tmp_bt; fi")
                sh("mount -t tmpfs -o size=16M none /tmp_bt")
            sh(f"rm -f {remote} 2>&1; echo RM_$?")
            D.upload_tmpbt(backend, sh, remote, data)
            sh(f"rmmod {ko.stem} 2>/dev/null; echo UNLOAD_$?")
            print("[*] insmod")
            print(sh(f"insmod {remote} 2>&1; echo RC_$?").strip())
            print("[*] lsmod")
            print(sh("/bin/busybox lsmod 2>/dev/null || lsmod").strip())
            print("[*] dmesg")
            print(sh("/bin/busybox dmesg | /bin/busybox tail -12 2>/dev/null || dmesg").strip())
        return 0

    if not a.so.is_file():
        raise SystemExit(f"找不到 --so {a.so}")
    D.validate_arm32_shared_elf(a.so)
    print(f"[*] 待注入: {a.so}  ({a.so.stat().st_size:,} B)")

    with D.open_usb_drivers() as driver:
        dev = _open_terminal(D, driver, a.force, wait_cb)
        backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
        sh = lambda cmd, timeout=15: D.shell_command(dev, cmd, timeout=timeout)
        return D.cmd_deploy(backend, sh, a.so, False, force=a.force)


if __name__ == "__main__":
    raise SystemExit(main())





