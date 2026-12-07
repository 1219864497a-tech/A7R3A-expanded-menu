#!/usr/bin/env python3
"""End-to-end check of the A7R3A path that the A7R3Probe v1.3 APK runs.

Drives the *yn-toolkit* Python code bundled in the APK (A7R3A profile,
merge_lut_packs, ensure_fl4_kmod_loaded, push_lut_to_card, cmd_deploy) against a
camera on USB, so the phone APK's logic is exercised on real hardware even
though the USB transport here is the desktop one.

    python host\\test_r3a_flow.py           # detect + deploy + report
    python host\\test_r3a_flow.py --dry     # detect + pack/mount report only
"""
import argparse
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
YN = Path(r"C:\Users\12198\Desktop\a7r3-toolkit")

# APK code first: the phone bundles exactly these modules.
for p in (YN / "tools" / "vendor", YN / "tools",
          ROOT / "host" / "vendor", ROOT / "host", ROOT / ".toolchain"):
    if p.is_dir() and str(p) not in sys.path:
        sys.path.insert(0, str(p))

import deploy_ram as D  # noqa: E402  (yn-toolkit copy, same as the APK's)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dry", action="store_true", help="不注入，只看机型/合并/挂载点")
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--model", choices=("A7R3", "A7R3A"), default=None)
    a = ap.parse_args()

    print(f"[*] 使用的部署模块: {D.__file__}")
    paths = D.model_paths("A7R3A")
    print("[*] APK 里 A7R3A 的随包文件:")
    for k, v in paths.items():
        ok = v.is_dir() if k == "lut_dir" else v.exists()
        print(f"      {k:<8} {v.name:<28} exists={ok}")

    packs = [(p.name, p.read_bytes()) for p in sorted(paths["lut_dir"].glob("*.bin"))]
    merged = D.merge_lut_packs(packs, max_looks=D.MODEL_PROFILES["A7R3A"]["max_ram_looks"])
    looks = struct.unpack_from("<I", merged, 12)[0]
    print(f"[*] 合并 {len(packs)} 包 -> {len(merged)} B, {looks} looks")

    rc = 0
    with D.open_usb_drivers() as driver:
        dev = D.ensure_service_terminal(driver, force=a.force)
        backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
        sh = lambda cmd, timeout=240: D.shell_command(dev, cmd, timeout=timeout)

        print("\n=== 1) 机型识别（APK 用的是同一段 check_camera_model） ===")
        if a.model:
            D.apply_model_profile(a.model)
            model = a.model
            print(f"    手动指定: {model}")
        else:
            model = D.check_camera_model(dev, force=a.force)
        print(f"    -> {model}, 生效偏移 dlopen={D.LIBDL_DLOPEN_OFF:#x} "
              f"dlerror={D.LIBDL_DLERROR_OFF:#x} svc={D.LIBC_SVC_OFF:#x}")

        print("\n=== 2) 相机 shell 能看到哪些卡挂载点 ===")
        mounts = D.find_card_mounts(sh)
        print(f"    -> {mounts if mounts else '（看不到任何 vfat/exfat 挂载点）'}")
        for line in sh("/bin/busybox cat /proc/mounts").splitlines():
            f = line.split()
            if len(f) >= 3 and ("sd" in f[1] or "mmc" in f[1] or f[2] in ("vfat", "exfat")):
                print("      " + line)

        if a.dry:
            print("\n[*] --dry：到此为止（未注入）")
            return 0

        print("\n=== 3) 走 APK 的部署路径（合并包 + kmod + dlopen） ===")
        rc = D.cmd_deploy(
            backend, sh, paths["so"], False,
            force=True,
            with_lut=True,
            lut_ko=paths["ko"],
            lut_pack_dir=paths["lut_dir"],
        )
        print(f"    DEPLOY_RC {rc}")

        print("\n=== 4) 相机侧日志 ===")
        print(sh("/bin/busybox grep -a 'SDK_LUT' /tmp_bt/addon.log | /bin/busybox tail -12").strip()
              or "(没有 SDK_LUT 行)")

        print("\n=== 5) 内核 STAT ===")
        try:
            D.cmd_lut_stat(backend, sh)
        except Exception as exc:  # noqa: BLE001
            print(f"    cmd_lut_stat 失败: {exc}")

        print("\n=== 6) 卡里是否真的出现了 LUT 文件 ===")
        for mnt in D.find_card_mounts(sh):
            out = sh(f"/bin/busybox ls -l {mnt.rstrip('/')}/LUT 2>&1 | /bin/busybox head -8")
            print(f"    {mnt}/LUT:\n{out}")

    return rc


if __name__ == "__main__":
    raise SystemExit(main())
