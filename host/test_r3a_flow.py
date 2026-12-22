#!/usr/bin/env python3
"""End-to-end check of the A7R3A desktop injector path against a real camera.

Drives host/deploy_ram.py through the same steps the injector uses:

    python host\\test_r3a_flow.py --dry                          # detect + mount report only
    python host\\test_r3a_flow.py --so build\\addon_lut.so        # validate + deploy + report

The CameraInfo model gate runs inside ensure_service_terminal() before the
MSC -> Service Mode switch (unless --force is given explicitly).  Old
pre-hardening .so artifacts are refused by validate_arm32_shared_elf().
"""
import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def _load_deploy_ram():
    for p in (ROOT / "host" / "vendor", ROOT / "tools", ROOT / "host", ROOT / ".toolchain"):
        if p.is_dir() and str(p) not in sys.path:
            sys.path.insert(0, str(p))
    import deploy_ram as D  # noqa: E402

    return D


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dry", action="store_true", help="不注入，只看挂载点报告")
    ap.add_argument("--force", action="store_true", help="跳过 CameraInfo 机型校验（仅已确认机型/固件的开发者）")
    ap.add_argument("--so", type=Path, default=ROOT / "build" / "addon_lut.so", help="要注入的 .so")
    a = ap.parse_args()

    D = _load_deploy_ram()
    print(f"[*] 使用的部署模块: {D.__file__}")

    if not a.so.is_file():
        print(f"[X] 找不到模块: {a.so}（用 --so 指定，或先构建）")
        return 2
    if not a.force:
        # Fail fast (before USB mode switch) on a wrong-arch or old unhardened
        # artifact.  cmd_deploy() validates again unconditionally.
        D.validate_arm32_shared_elf(a.so)
    print(f"[*] 待注入: {a.so}  ({a.so.stat().st_size:,} B)")

    with D.open_usb_drivers() as driver:
        dev = D.ensure_service_terminal(driver, force=a.force, require_model=True)
        backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
        sh = lambda cmd, timeout=240: D.shell_command(dev, cmd, timeout=timeout)

        print("\n=== 1) 机型识别 ===")
        if a.force:
            print("    -> --force：跳过 CameraInfo 在线校验（仅限已独立确认机型/固件的开发者）")
        else:
            print(f"    -> CameraInfo 在线校验已通过（只接受 {D.SUPPORTED_MODEL}）")
        print(f"    -> 生效偏移 dlopen={D.LIBDL_DLOPEN_OFF:#x} "
              f"dlerror={D.LIBDL_DLERROR_OFF:#x} svc={D.LIBC_SVC_OFF:#x}")

        print("\n=== 2) 相机 shell 能看到哪些卡挂载点 ===")
        found = False
        for line in sh("/bin/busybox cat /proc/mounts").splitlines():
            f = line.split()
            if len(f) >= 3 and ("sd" in f[1] or "mmc" in f[1] or f[2] in ("vfat", "exfat")):
                print("      " + line)
                found = True
        if not found:
            print("      （看不到任何 vfat/exfat 挂载点）")

        if a.dry:
            print("\n[*] --dry：到此为止（未注入）")
            return 0

        print("\n=== 3) 桌面部署路径（validate + 上传 + dlopen） ===")
        rc = D.cmd_deploy(backend, sh, a.so, False, force=a.force)
        print(f"    DEPLOY_RC {rc}")

        print("\n=== 4) 相机侧日志里的 SDK 行 ===")
        print(sh("/bin/busybox grep -a '^SDK' /tmp_bt/addon.log 2>/dev/null "
                 "| /bin/busybox tail -20 || true").strip() or "(没有 SDK 行)")

    return rc


if __name__ == "__main__":
    raise SystemExit(main())
