"""Load a kernel module on the camera and report what the kernel says.

Reuses deploy_ram's USB/service-terminal plumbing. Nothing is written to flash:
the module is copied into /tmp_bt (tmpfs) and insmod'ed from there.

Usage:
    python host/kmod_load.py prebuilt\\a7r3_fl4.ko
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
    if args and args[0] == "--unload":
        unload = True
        args = args[1:]
    if not args:
        print("usage: kmod_load.py [--unload] <module.ko|module-name>")
        return 2

    dr.require_usb_runtime()
    driver = dr.open_usb_drivers()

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

    backend, sh = dr.ensure_service_terminal(driver)

    print("[*] kernel:", sh("cat /proc/version").strip()[:120])

    if unload:
        name = Path(args[0]).stem
        print("[*] rmmod", name)
        print(sh(f"rmmod {name} 2>&1; echo RC_$?").strip())
        return 0

    ko = Path(args[0])
    if not ko.is_file():
        print("module not found:", ko)
        return 2
    data = ko.read_bytes()
    remote = "/tmp_bt/" + ko.name
    print(f"[*] uploading {ko.name} ({len(data)} B) -> {remote}")
    dr.upload_tmpbt(backend, sh, remote, data)
    print("[*] insmod")
    out = sh(f"insmod {remote} 2>&1; echo RC_$?").strip()
    print(out)
    print("[*] lsmod")
    print(sh("lsmod | head -5").strip())
    print("[*] dmesg tail")
    print(sh("dmesg | tail -12").strip())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())


