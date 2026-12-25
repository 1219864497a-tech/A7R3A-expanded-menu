#!/usr/bin/env python3
"""A7R3A beginner one-click persistence installer.

Run via ``一键固化.cmd`` (self-elevating).  The flow is deliberately fixed to
the A7R3A fw1.00, a pinned loader, a pinned FL4, and the last real-device
confirmed plugin.  Advanced users can supply another plugin with --plugin;
its ELF shape is still checked by persist_sd_layout.write_slot validation.

Steps:
  1. verify local artifacts (loader against install_preload_a7r3a.py pin)
  2. auto-detect/stage the SD card's A7R3EXT\\PERSIST slot (no camera USB needed)
  3. auto-bind the camera USB driver to libusb-win32
  4. read /etc state: already-installed target is idempotent; unknown files abort
  5. on a fresh camera, mount a 16M RAM tmpfs, require a full nflasha10 backup,
     then call the reviewed install_preload_a7r3a.py installer
  6. restore the native Windows camera driver

Only the two reviewed nflasha10 files are written by the installer:
/etc/A7R3PRE.SO and /etc/ld.so.preload.  Never writes nflashB0/B1, nflasha5,
a partition table, /usr, or /setting.  The SD staging writes only under
A7R3EXT\\PERSIST and never handles STATE=TRYING automatically.
"""
from __future__ import annotations

import argparse
import ctypes
import hashlib
import os
import subprocess
import sys
import time
from contextlib import contextmanager
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "persist"))
import persist_sd_layout as L  # noqa: E402

# Stable, real-device-confirmed plugin (display normal on A7R3A fw1.00).
# --plugin lets an advanced user point at a newer build; the basic one-click
# workflow never needs it.
PLUGIN_DEFAULT = ROOT / "build" / "addon_lut_zh.so"
PLUGIN_SIZE = 2038912
PLUGIN_SHA256 = "01b758a1ab7ba44a0b354c4db5f8e6ce76b3662f2e7624d8c4ac42ff4cc3424a"

FL4_DEFAULT = ROOT / "build" / "a7r3_fl4_r3a.ko"
FL4_SIZE = 34620
FL4_SHA256 = "b8dc9419048b5939cdc1adde2e287e31a3a8589571fdd61ba40f589a665d78d7"

# The tracked rollback branch (6b337ad baseline) no longer contains the final
# dynamic-drive-scan loader source; its reviewed final artifact is preserved
# here by the earlier pin backup.  This is the DSO that produced the real
# no-USB EXEC-triggered persistent success (d6ed0491...).
LOADER = (ROOT / "build" / "persist-loader" /
          "pin-d6ed0491-drivescan-20261223" /
          "a7r3_persist_preload_worker_port_armed_smoke.so")
LOADER_SIZE = 223436
LOADER_SHA256 = "d6ed04913e9d0ef962e6e473e8a036aaa596eefb3da11aac86d3c3b1c9ff24d1"
LOADER_MD5 = "f496f6272c87cd4eb4499449824aab4d"
PRELOAD_TEXT = "/etc/A7R3PRE.SO\n"

PERSIST_DIR = Path("A7R3EXT") / "PERSIST"


class Refuse(RuntimeError):
    """A user-facing stopped-without-writing condition."""


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def verify_file(path: Path, size: int, sha256: str, what: str) -> None:
    if not path.is_file():
        raise Refuse(f"缺少{what}: {path}")
    actual_size = path.stat().st_size
    actual_sha = sha256_file(path)
    if actual_size != size or actual_sha.lower() != sha256.lower():
        raise Refuse(
            f"{what}校验不符，拒绝安装: {path}\n"
            f"  size={actual_size} (want {size})\n"
            f"  sha256={actual_sha}\n  want  ={sha256}"
        )


def verify_artifacts(plugin: Path, fl4: Path) -> tuple[bytes, bytes]:
    # Loader and default plugin/FL4 are fixed pins.  A custom --plugin is
    # allowed for advanced users but still checked as an ELF32 DSO by layout.
    verify_file(LOADER, LOADER_SIZE, LOADER_SHA256, "持久化 loader")
    verify_file(fl4, FL4_SIZE, FL4_SHA256, "FL4 内核模块")
    if plugin.resolve() == PLUGIN_DEFAULT.resolve():
        verify_file(plugin, PLUGIN_SIZE, PLUGIN_SHA256, "默认插件")
    elif not plugin.is_file():
        raise Refuse(f"缺少插件: {plugin}")
    pb = plugin.read_bytes()
    fb = fl4.read_bytes()
    if not (L.PLUGIN_MIN <= len(pb) <= L.PLUGIN_MAX and
            len(pb) >= 52 and pb[:4] == b"\x7fELF" and pb[4] == 1 and pb[5] == 1
            and pb[16] == 3 and pb[18] == 40):
        raise Refuse("插件不是 A7R3A 可用的 ELF32 ET_DYN ARM 文件")
    if not (L.FL4_MIN <= len(fb) <= L.FL4_MAX and
            L.FL4_VERMAGIC in fb):
        raise Refuse("FL4 不是 A7R3A ABI-3 内核模块")
    return pb, fb


def _same_payload(m: dict, plugin: bytes, fl4: bytes) -> bool:
    return (m.get("plugin_size") == len(plugin) and m.get("fl4_size") == len(fl4)
            and m.get("plugin_sha256") == hashlib.sha256(plugin).digest()
            and m.get("fl4_sha256") == hashlib.sha256(fl4).digest())


def assess_sd(persist_dir: Path, plugin: bytes, fl4: bytes) -> dict:
    """Classify the SD state without writing.  Returns a plan dictionary.

    Only fresh/clean cards and cards already holding this exact plugin+FL4 are
    accepted.  Existing different payloads, malformed STATE and sticky TRYING
    are deliberately refused: a novice one-click must not overwrite them.
    """
    pdir = Path(persist_dir)
    try:
        state = L.read_state(pdir)
    except (OSError, ValueError) as exc:
        return {"action": "refuse", "reason": f"STATE.BIN 无效: {exc}；不要格式化，先保留现场"}
    valid = L.valid_slots(pdir)
    disabled = (pdir / L.DISABLE_NAME).exists()
    if state is not None and state["state"] == "TRYING":
        return {"action": "refuse", "reason":
                "SD 处于 TRYING（上次启动未完成健康检查）。为防止循环崩溃，一键流程不会自动删 STATE.BIN。"}
    if state is not None and state["state"] == "OK":
        sid = state["slot_id"]
        m = valid.get(sid)
        if m is None:
            return {"action": "refuse", "reason": "STATE=OK 指向的槽不完整/校验失败；先保留现场"}
        if m["seq"] != state["seq"] or m["digest"] != state["manifest_digest"]:
            return {"action": "refuse", "reason": "STATE 与槽清单不一致；先保留现场"}
        if not _same_payload(m, plugin, fl4):
            return {"action": "refuse", "reason":
                    "SD 已有正常运行的旧版内容，但与本安装包不同。为保护当前可用槽，不自动覆盖；请按升级指南处理。"}
        return {"action": "ready", "reason":
                f"SD 已有本包内容在槽 {state['slot']} seq={state['seq']}",
                "clear_disable": disabled}
    if valid:
        sid = L.pick_clean_slot(pdir)
        m = valid[sid]
        if _same_payload(m, plugin, fl4):
            return {"action": "ready", "reason":
                    f"SD 槽 {L.SLOT_NAMES[sid]} seq={m['seq']} 已是本包内容（尚无 STATE）",
                    "clear_disable": disabled}
        return {"action": "refuse", "reason":
                "SD 上有有效旧槽但没有 STATE，且内容非本包；不自动覆盖，请保留现场"}
    # No valid manifest.  Only a blank PERSIST directory (possibly just a
    # DISABLE marker) is safe for the first install.
    slot_files = [n for n in (*L.MANIFEST_NAMES.values(), *L.PLUGIN_NAMES.values(),
                              *L.FL4_NAMES.values()) if (pdir / n).exists()]
    if slot_files:
        return {"action": "refuse", "reason":
                "SD 的 PERSIST 已有不完整/无效槽文件，拒绝覆盖: " + ", ".join(slot_files)}
    return {"action": "fresh", "slot": "A", "seq": 1,
            "reason": "SD 是空的新布局，将写槽 A seq=1", "clear_disable": disabled}


def apply_sd_plan(persist_dir: Path, plan: dict, plugin: bytes, fl4: bytes) -> None:
    pdir = Path(persist_dir)
    action = plan.get("action")
    if action == "refuse":
        raise Refuse(plan.get("reason", "SD state refused"))
    if plan.get("clear_disable"):
        L.clear_disable(pdir)
        print("[*] 已清除 SD DISABLE 标记（之前被手动禁用）")
    if action == "fresh":
        # write_slot is payload-first, manifest-last and refuses occupied
        # slots / non-increasing seq.  It creates A7R3EXT\PERSIST as needed.
        mf = L.write_slot(pdir, plan["slot"], int(plan["seq"]), plugin, fl4)
        m = L.decode_manifest(mf)
        print(f"[OK] SD 已写入槽 {m['slot']} seq={m['seq']} manifest={m['digest'].hex()[:16]}")
    elif action == "ready":
        print("[OK] SD 已是本安装包内容，无需重复写入")
    else:
        raise Refuse(f"unknown SD plan: {action}")
    check = L.valid_slots(pdir)
    if not check:
        raise Refuse("SD 写后校验失败：没有有效槽")
    if not any(_same_payload(m, plugin, fl4) for m in check.values()):
        raise Refuse("SD 写后校验失败：槽内容与安装包不一致")


def select_sd(explicit: str | None) -> Path:
    if explicit:
        p = Path(explicit).expanduser()
        if len(str(p)) == 2 and str(p)[1] == ":":
            p = Path(str(p) + "\\")
        if not p.is_dir():
            raise Refuse(f"SD 路径不存在: {p}")
        return p
    if os.name != "nt":
        raise Refuse("自动找 SD 仅支持 Windows；请用 --sd 指定 SD 根目录")
    candidates: list[tuple[Path, bool]] = []
    k32 = ctypes.windll.kernel32
    for code in range(ord("D"), ord("Z") + 1):
        root = Path(f"{chr(code)}:\\")
        try:
            if not root.exists() or k32.GetDriveTypeW(str(root)) != 2:
                continue
        except OSError:
            continue
        candidates.append((root, (root / PERSIST_DIR).is_dir()))
    if not candidates:
        raise Refuse("没有检测到可移动磁盘。请把 SD 卡插入读卡器（不是相机模式），再运行；也可用 --sd E:\\ 指定。")
    if len(candidates) == 1:
        return candidates[0][0]
    print("检测到多个可移动磁盘：")
    for i, (root, has_layout) in enumerate(candidates, 1):
        print(f"  {i}. {root}  {'(已有 A7R3EXT\\PERSIST)' if has_layout else ''}")
    ans = input("请输入 SD 卡对应的序号: ").strip()
    if not ans.isdigit() or not (1 <= int(ans) <= len(candidates)):
        raise Refuse("无效选择")
    return candidates[int(ans) - 1][0]


def ask_token(prompt: str, token: str) -> None:
    print(prompt)
    ans = input(f"请输入大写 {token} 继续: ").strip()
    if ans != token:
        raise Refuse("用户取消，未做更改")


def _run(cmd: list[str], what: str) -> None:
    print(f"[*] {what}: {' '.join(str(x) for x in cmd)}")
    rc = subprocess.run(cmd, cwd=str(ROOT)).returncode
    if rc != 0:
        raise Refuse(f"{what} 失败 (exit={rc})")


def _is_admin() -> bool:
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except Exception:
        return False


# --- camera-side helpers (called only by the Windows full flow) -------------
@contextmanager
def _camera_sh():
    sys.path.insert(0, str(ROOT / "host"))
    import deploy_ram as D  # noqa: PLC0415
    import r3a_inject as R  # noqa: PLC0415
    with D.open_usb_drivers() as driver:
        dev = R._open_terminal(D, driver, False, R._senser_wait_callback(), require_model=False)
        sh = lambda c, timeout=60: D.shell_command(dev, c, timeout=timeout)  # noqa: E731
        yield D, dev, sh


def read_camera_etc() -> str:
    """Return 'free', 'installed' or 'unknown' (read-only)."""
    with _camera_sh() as (_D, _dev, sh):
        dso = sh("if [ -e /etc/A7R3PRE.SO ]; then /bin/busybox md5sum /etc/A7R3PRE.SO; else echo MISSING; fi").strip()
        pre = sh("if [ -e /etc/ld.so.preload ]; then /bin/busybox cat /etc/ld.so.preload; else echo MISSING; fi").strip()
        if dso == "MISSING" and pre == "MISSING":
            return "free"
        dso_parts = dso.split()
        if dso_parts and dso_parts[0].lower() == LOADER_MD5 and pre == PRELOAD_TEXT.strip():
            return "installed"
        print("  现有 /etc 状态:", repr(dso), repr(pre))
        return "unknown"


def prepare_ram_tmpfs() -> None:
    """Ensure /tmp_bt is a RAM tmpfs (needed for backup/install staging)."""
    with _camera_sh() as (_D, _dev, sh):
        out = sh("/bin/busybox mkdir -p /tmp_bt; (/bin/busybox grep ' /tmp_bt ' /proc/mounts || /bin/busybox mount -t tmpfs -o size=16M tmpfs /tmp_bt); /bin/busybox grep ' /tmp_bt ' /proc/mounts")
        ok = any(len(parts) >= 3 and parts[1] == "/tmp_bt" and parts[2] == "tmpfs"
                 for parts in (line.split() for line in out.strip().splitlines()))
        if not ok:
            raise Refuse("无法把 /tmp_bt 确认为 16M tmpfs，停止（未写 /etc）")
        print("[OK] /tmp_bt 已是 RAM tmpfs")


def install_camera_loader(data: bytes) -> None:
    """Write exactly /etc/A7R3PRE.SO and /etc/ld.so.preload on a confirmed-free /etc.

    This embeds the reviewed final loader installer sequence so it does not
    depend on the older install_preload_a7r3a.py on the rollback baseline.
    Refuses to overwrite any existing /etc target; callers check idempotence
    first via read_camera_etc().
    """
    if len(data) != LOADER_SIZE or hashlib.sha256(data).hexdigest().lower() != LOADER_SHA256:
        raise Refuse("持久化 loader 本地 pin 不匹配")
    md5 = hashlib.md5(data).hexdigest()
    tmp = "/tmp_bt/A7R3PRE.SO"
    dst = "/etc/A7R3PRE.SO"
    pre = "/etc/ld.so.preload"
    with _camera_sh() as (D, dev, sh):
        def rc_of(out: str):
            for line in reversed(out.strip().splitlines()):
                if line.startswith("RC_"):
                    try:
                        return int(line[3:].strip())
                    except ValueError:
                        return None
            return None

        mountline = sh("/bin/busybox grep ' /etc ' /proc/mounts").strip()
        if "/dev/nflasha10" not in mountline or " vfat " not in mountline:
            raise Refuse("/etc 不是 /dev/nflasha10 vfat；拒绝写入: " + mountline)
        tmount = sh("/bin/busybox cat /proc/mounts").strip().splitlines()
        ents = [x.split() for x in tmount if len(x.split()) >= 3 and x.split()[1] == "/tmp_bt"]
        if not ents or ents[-1][2] != "tmpfs":
            raise Refuse("/tmp_bt 不是最后的 tmpfs；拒绝写入")
        exist = sh(f"if [ -e {dst} ] || [ -e {pre} ]; then echo TARGET_EXISTS; else echo TARGET_FREE; fi").strip()
        if exist != "TARGET_FREE":
            raise Refuse("目标已存在或状态不明，拒绝自动覆盖: " + exist)
        if sh("/bin/busybox ls -ld /tmp_bt /etc").strip().count("\n") < 1:
            raise Refuse("缺少 /tmp_bt 或 /etc")
        backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
        D.upload_tmpbt(backend, sh, tmp, data, executable=False)
        got_tmp = sh(f"/bin/busybox md5sum {tmp}").strip()
        if not got_tmp.startswith(md5 + " "):
            raise Refuse("RAM 上传后 md5 不匹配: " + got_tmp)
        out = sh(f"/bin/busybox cp {tmp} {dst}; echo RC_$?")
        if rc_of(out) != 0:
            raise Refuse("复制到 /etc 失败: " + out)
        got_dst = sh(f"/bin/busybox md5sum {dst}").strip()
        if not got_dst.startswith(md5 + " "):
            sh(f"/bin/busybox rm -f {dst}")
            raise Refuse("/etc/A7R3PRE.SO 复制后 md5 不匹配；已删除新文件")
        out = sh(f"echo {PRELOAD_TEXT.strip()} > {pre}; echo RC_$?")
        if rc_of(out) != 0:
            sh(f"/bin/busybox rm -f {dst} {pre}")
            raise Refuse("ld.so.preload 写入失败；已清除两个新文件")
        sh("/bin/busybox sync")
        got_pre = sh(f"/bin/busybox cat {pre}").strip()
        if got_pre != PRELOAD_TEXT.strip():
            raise Refuse("ld.so.preload 内容不匹配: " + repr(got_pre))
        sh(f"/bin/busybox rm -f {tmp}")
        print("[OK] 已写入 /etc/A7R3PRE.SO 与 /etc/ld.so.preload，读回摘要完成")


def check_camera_driver_flow(args, plugin: Path, fl4: Path) -> int:
    if os.name != "nt":
        raise Refuse("相机固化仅支持 Windows")
    if not _is_admin():
        raise Refuse("需要管理员权限：请通过 一键固化.cmd 启动（会自动弹 UAC）")
    python = sys.executable
    touched = False
    restore_rc = 0
    result = 1
    try:
        touched = True
        _run([python, "-u", str(ROOT / "host" / "win_usb_driver.py"), "auto-bind"],
             "自动绑定/确认相机 USB 驱动")
        status = read_camera_etc()
        if status == "installed":
            print("[OK] 相机 /etc 已有当前版本固化加载器，无需重复写 nflasha10")
            result = 0
        elif status == "free":
            print("[*] 相机 /etc 目标为空，将安装新的固化加载器")
            prepare_ram_tmpfs()
            backup_dir = ROOT / "build" / ("oneclick-backup-" + time.strftime("%Y%m%d-%H%M%S"))
            print("[*] 先做只读全量备份 /dev/nflasha10（10–60 分钟，请保持 USB 连接、不要断电）")
            _run([python, "-u", str(ROOT / "tools" / "nf10_backup_a7r3a.py"),
                  "--backup", str(backup_dir), "--confirm-a7r3a"], "只读备份 nflasha10")
            if not args.yes:
                print(f"[OK] 备份完成: {backup_dir}")
                ask_token("即将写入 /etc/A7R3PRE.SO 和 /etc/ld.so.preload（只写这两个 nflasha10 文件）。", "YES")
            install_camera_loader(LOADER.read_bytes())
            if read_camera_etc() != "installed":
                raise Refuse("写入后复读 /etc 校验未通过；请保留现场并参考 docs/A7R3A-PERSIST-OPERATIONS.md")
            print("[OK] 相机 /etc 固化加载器已安装并回读校验通过")
            result = 0
        else:
            raise Refuse("相机 /etc 已有未知文件（或仅有一个），拒绝自动写入；请先参考 docs/A7R3A-PERSIST-OPERATIONS.md")
    finally:
        if touched:
            print("[*] 还原 Windows 相机驱动...")
            restore_rc = subprocess.run([python, "-u", str(ROOT / "host" / "win_usb_driver.py"),
                                         "restore"], cwd=str(ROOT)).returncode
            if restore_rc != 0:
                print("[!] 驱动还原未完成。请右键以管理员身份运行：")
                print(f"      python \"{ROOT / 'host' / 'win_usb_driver.py'}\" restore")
                if result == 0:
                    result = 70
    return result


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="A7R3A 一键固化（小白默认流程）")
    ap.add_argument("--sd", help="SD 卡根目录（例如 E:\\）；默认自动检测可移动盘")
    ap.add_argument("--plugin", help="高级：指定要放入 SD 的 .so（默认使用实机验证稳定版）")
    ap.add_argument("--yes", action="store_true", help="高级：跳过确认提示（自动化；普通用户勿用）")
    ap.add_argument("--dry-run", action="store_true", help="只检查和说明，不写 SD、不改 USB 驱动")
    ap.add_argument("--skip-camera", action="store_true", help="只准备 SD，不连接相机")
    args = ap.parse_args(argv)

    print("=" * 70)
    print("A7R3A 一键固化  (fw1.00; only writes /etc/A7R3PRE.SO + /etc/ld.so.preload)")
    print("=" * 70)
    print("准备：1) SD 卡插电脑读卡器  2) 相机开机并用数据线连电脑  3) 相机 USB=大容量存储")
    print("需要：Windows 10/11、Python 3.8+、管理员权限（一键固化.cmd 会自动申请）")
    if not args.yes:
        if not sys.stdin.isatty():
            raise Refuse("非交互终端；请双击 一键固化.cmd，或高级用户加 --yes")
        ask_token(
            "风险提示：本流程会在相机 nflasha10 的 /etc 写入加载器（刷写有风险，需已有备份；"
            "首次会自动做 nflasha10 备份）。不碰 nflashB0/B1、nflasha5、分区表。",
            "AGREE")
    plugin = Path(args.plugin).expanduser() if args.plugin else PLUGIN_DEFAULT
    fl4 = FL4_DEFAULT
    pb, fb = verify_artifacts(plugin, fl4)
    print(f"[OK] 安装包校验：插件 {plugin.name} ({len(pb)} B)，FL4 {fl4.name} ({len(fb)} B)")

    sd_root = select_sd(args.sd)
    pdir = sd_root / PERSIST_DIR
    print(f"[*] 目标 SD: {sd_root}  ({pdir})")
    plan = assess_sd(pdir, pb, fb)
    print(f"[*] SD 判定: {plan['action']} — {plan['reason']}")
    if plan["action"] == "refuse":
        raise Refuse(plan["reason"])
    if args.dry_run:
        print("[DRY-RUN] 未写 SD，也未连接/改驱动。")
        if args.skip_camera:
            return 0
        print("[DRY-RUN] 完整流程接下来会：绑定 USB 驱动 → 检查或安装 /etc 加载器 → 还原驱动。")
        return 0
    if plan["action"] == "fresh" and not args.yes:
        ask_token("即将写 SD 槽 A（payload 先写，manifest 最后写）。", "YES")
    apply_sd_plan(pdir, plan, pb, fb)
    if args.skip_camera:
        print("[OK] 仅完成 SD 准备（--skip-camera），未连接相机。")
        return 0
    rc = check_camera_driver_flow(args, plugin, fl4)
    if rc == 0:
        print("""
================ 一键固化成功 ================
下一步（照做即可）：
 1. 拔掉 USB 线，把 SD 卡插回相机。
 2. 拔相机电池等 10 秒再装回（必须冷启动，不能只按开机/软重启）。
 3. 开机等约 30 秒；进入 MENU → 设置 → 第 7 页，选择「认证标识」按确定执行一次。
 4. 等待约 20–40 秒，再按 MENU，出现第 7 类「拓展菜单」即成功。
以后每次冷启动：开机后执行一次「认证标识」即可自动加载；不执行只加载原厂功能。
卸载固化：见 docs/A7R3A-PERSIST-OPERATIONS.md（只删两个 /etc 文件）。
""")
    return rc


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Refuse as exc:
        print(f"\n[X] 已停止：{exc}", file=sys.stderr)
        raise SystemExit(2)
