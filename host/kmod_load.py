"""Load a kernel module on the camera and report what the kernel says.

Reuses deploy_ram's USB/service-terminal plumbing. Nothing is written to flash:
the module is copied into /tmp_bt (tmpfs) and insmod'ed from there.

Usage:
    python host/kmod_load.py prebuilt\\a7r3_fl4.ko
    python host/kmod_load.py --probe kmod\\fl4\\build\\a7r3_fl4_r3a_probe.ko
    python host/kmod_load.py --unload a7r3_fl4
"""

from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import deploy_ram as dr  # noqa: E402


def main() -> int:
    args = sys.argv[1:]
    unload = False
    probe = False
    if args and args[0] == "--unload":
        unload = True
        args = args[1:]
    elif args and args[0] == "--probe":
        probe = True
        args = args[1:]
    if not args:
        print("usage: kmod_load.py [--probe|--unload] <module.ko|module-name>")
        return 2

    try:
        name = dr.validate_kmod_module_name(Path(args[0]).stem)
    except ValueError as exc:
        print(f"[X] {exc}")
        return 2

    ko = None
    data = None
    if not unload:
        ko = Path(args[0])
        if not ko.is_file():
            print("module not found:", ko)
            return 2
        data = ko.read_bytes()
        try:
            dr.validate_tmpbt_path("/tmp_bt/" + ko.name)
        except ValueError as exc:
            print(f"[X] {exc}")
            return 2
        # A read-only probe has its own marker and lifecycle (it returns -22
        # and unloads itself).  Never use the real-module marker gate for it
        # and never accept a probe through the real --kmod path.
        if probe:
            dr.require_hardened_probe_module(data)
        else:
            dr.require_hardened_kernel_module(data)

    dr.require_usb_runtime()
    with dr.open_usb_drivers() as driver:
        # Show what libusb can actually claim before trying to switch modes.
        try:
            from pmca.commands.usb import listDevices  # type: ignore

            found = [d for d in listDevices(driver, True)]
            print(f"[*] libusb sees {len(found)} Sony node(s):")
            for d in found:
                pid = getattr(getattr(d, "device", None), "idProduct", None)
                print("      ", type(d).__name__, f"PID=0x{pid:04x}" if pid else "")
        except Exception as exc:
            print("[*] enumeration probe failed:", exc)

        dev = dr.ensure_service_terminal(driver)
        backend = dr.SenserPlatformBackend(dr.SonySenserCamera(dev))
        sh = lambda cmd, timeout=60: dr.shell_command(dev, cmd, timeout=timeout)

        print("[*] kernel:", sh("cat /proc/version").strip()[:120])

        if unload:
            print("[*] rmmod", name)
            out = sh(f"rmmod {name} 2>&1; echo RC_$?")
            print(out.strip())
            return 0 if dr.parse_trailing_rc(out, "RC_") == 0 else 5

        remote = "/tmp_bt/" + ko.name
        print(f"[*] uploading {ko.name} ({len(data)} B) -> {remote}")
        dr.upload_tmpbt(backend, sh, remote, data)
        print("[*] insmod")
        out = sh(f"insmod {remote} 2>&1; echo RC_$?").strip()
        print(out)
        print("[*] lsmod")
        print(sh("lsmod | head -5").strip())
        print("[*] dmesg tail")
        dmesg = sh("dmesg | tail -30").strip()
        print(dmesg)
        rc = dr.parse_trailing_rc(out, "RC_")
        if probe:
            ok = (
                "A7R3A_FL4_PROBE_READ_ONLY_HARDENED" in dmesg
                and "probe done 5/5 matched, nothing written (dry run)" in dmesg
            )
            if ok:
                print("FL4_PROBE_5_OF_5_READ_ONLY")
                return 0
            print("[X] 探针未报告加固只读构建的 5/5 匹配；禁止进入真实注入。")
            return 6
        if rc == 0 and "installed 5/5 hooks" in dmesg:
            print("FL4_READY_5_OF_5")
            return 0
        print("[X] 真实内核模块未同时满足退出码 0 与 installed 5/5 hooks。")
        return 6 if rc == 0 else 5


if __name__ == "__main__":
    raise SystemExit(main())
