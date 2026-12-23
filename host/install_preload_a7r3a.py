#!/usr/bin/env python3
"""A7R3A staged persistent-preload installer (explicit, guarded, nflash10 only).

Writes ONLY these two files on nflasha10 (mounted at /etc):
  /etc/A7R3PRE.SO      (the reviewed ARMED one-shot EXEC preload DSO, pinned below)
  /etc/ld.so.preload   (exact one-line ASCII path)

Refuses if either target already exists, if /etc is not on /dev/nflasha10, or if
/tmp_bt is not already a tmpfs.  The binary is uploaded to /tmp_bt (RAM) with
the existing verified uploader, then copied with busybox to /etc and hashed
back.  This script does NOT do a USB driver switch and does not touch
nflashB0/B1, /usr, /setting or any partition table.

This minimal variant installs only the EXEC trigger hook at boot. Fsys is touched
once after EXEC; it never calls wait_init, active mount, or early get_drv.
"""
from __future__ import annotations
import argparse
import hashlib
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "host"))
import deploy_ram as D  # noqa: E402
import r3a_inject as R  # noqa: E402

DSO = ROOT / "build" / "persist-loader" / "a7r3_persist_preload_worker_port_armed_smoke.so"
PIN_SIZE = 223436
PIN_SHA256 = "d6ed04913e9d0ef962e6e473e8a036aaa596eefb3da11aac86d3c3b1c9ff24d1"
TMP = "/tmp_bt/A7R3PRE.SO"
DST = "/etc/A7R3PRE.SO"
PRELOAD = "/etc/ld.so.preload"
PRELOAD_TEXT = "/etc/A7R3PRE.SO\n"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--confirm-nflasha10-preload-install", action="store_true")
    ap.add_argument("--rollback", action="store_true", help="remove ONLY the two files we installed")
    args = ap.parse_args()
    if args.confirm_nflasha10_preload_install is False and not args.rollback:
        print("REFUSE: pass --confirm-nflasha10-preload-install (or --rollback)")
        return 2
    data = DSO.read_bytes()
    if len(data) != PIN_SIZE or hashlib.sha256(data).hexdigest() != PIN_SHA256:
        print("REFUSE: local one-shot ARMED DSO pin mismatch")
        return 3
    md5 = hashlib.md5(data).hexdigest()

    with D.open_usb_drivers() as driver:
        dev = R._open_terminal(D, driver, False, R._senser_wait_callback(), require_model=False)
        sh = lambda c, timeout=60: D.shell_command(dev, c, timeout=timeout)

        def rc_of(out: str) -> int | None:
            for line in reversed(out.strip().splitlines()):
                if line.startswith("RC_"):
                    try:
                        return int(line[3:].strip())
                    except ValueError:
                        return None
            return None

        # Strict target filesystem proof + preconditions.
        mountline = sh("/bin/busybox grep ' /etc ' /proc/mounts").strip()
        if "/dev/nflasha10" not in mountline or " vfat " not in mountline:
            print("REFUSE: /etc is not /dev/nflasha10 vfat:", mountline)
            return 4
        tmount = sh("/bin/busybox cat /proc/mounts").strip().splitlines()
        ents = [x.split() for x in tmount if len(x.split()) >= 3 and x.split()[1] == "/tmp_bt"]
        if not ents or ents[-1][2] != "tmpfs":
            print("REFUSE: /tmp_bt is not last tmpfs")
            return 5
        if args.rollback:
            out = sh(f"/bin/busybox rm -f {DST} {PRELOAD}; echo RC_$?")
            print("rollback:", out.strip())
            print(sh(f"/bin/busybox ls -l {DST} {PRELOAD} 2>&1 || true").strip())
            sh("/bin/busybox sync")
            return 0 if rc_of(out) == 0 else 6

        # Never overwrite any existing file at our targets.
        exist = sh(f"if [ -e {DST} ] || [ -e {PRELOAD} ]; then echo TARGET_EXISTS; else echo TARGET_FREE; fi").strip()
        if exist != "TARGET_FREE":
            print("REFUSE:", exist, "— inspect existing files before any write")
            return 7
        if sh("/bin/busybox ls -ld /tmp_bt /etc").strip().count("\n") < 1:
            print("REFUSE: missing /tmp_bt or /etc")
            return 8

        backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
        D.upload_tmpbt(backend, sh, TMP, data, executable=False)
        got_tmp = sh(f"/bin/busybox md5sum {TMP}").strip()
        if not got_tmp.startswith(md5 + " "):
            print("REFUSE: RAM upload readback md5 mismatch:", got_tmp)
            return 9
        out = sh(f"/bin/busybox cp {TMP} {DST}; echo RC_$?")
        if rc_of(out) != 0:
            print("copy to /etc failed:", out)
            return 10
        # Verify full hash of the persistent destination before touching ld.so.preload.
        got_dst = sh(f"/bin/busybox md5sum {DST}").strip()
        if not got_dst.startswith(md5 + " "):
            print("REFUSE: /etc/A7R3PRE.SO md5 mismatch after copy:", got_dst)
            # best effort remove our just-created DSO (preload is not installed yet)
            sh(f"/bin/busybox rm -f {DST}")
            return 11
        # Only now enable the preload; exact one-line path.
        out = sh(f"echo {PRELOAD_TEXT.strip()} > {PRELOAD}; echo RC_$?")
        if rc_of(out) != 0:
            print("preload write failed:", out)
            sh(f"/bin/busybox rm -f {DST} {PRELOAD}")
            return 12
        sh("/bin/busybox sync")
        got_pre = sh(f"/bin/busybox cat {PRELOAD}").strip()
        if got_pre != PRELOAD_TEXT.strip():
            print("REFUSE: preload content mismatch:", repr(got_pre))
            return 13
        print("ONE-SHOT ARMED PRELOAD INSTALLED:", DST, "sha256", PIN_SHA256)
        print("PRELOAD FILE:", PRELOAD, "=", got_pre)
        print("MD5 DST:", got_dst)
        # keep RAM staging duplicate temporarily? cleanup it; /etc copy is verified.
        sh(f"/bin/busybox rm -f {TMP}; echo RC_$?")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
