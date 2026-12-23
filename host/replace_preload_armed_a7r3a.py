#!/usr/bin/env python3
"""Replace only /etc/A7R3PRE.SO with the pinned ARMED preload DSO.

Requirements enforced before any write:
  * /etc is on /dev/nflasha10 vfat
  * /etc/ld.so.preload contains exactly '/etc/A7R3PRE.SO\n'
  * /etc/A7R3PRE.SO currently has the previous ARMED md5 pinned as OLD_MD5
  * local ARMED DSO hash/size pin matches the reviewed build
  * /tmp_bt is already a tmpfs
Writes go to /tmp_bt -> /etc/A7R3PRE.NEW -> verified then busybox mv -f over
/etc/A7R3PRE.SO (same-filesystem rename, never an in-place write of the
currently mapped old library).  The existing ld.so.preload is not modified.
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
PIN_SIZE = 186912
PIN_SHA = "bb02e67d6dc3f54ec0dd5794aa4cd51e66b46a90f76f963fc9c7b86140f24af7"
# Previous ARMED build (5710..., md5 d3e091...): active mount was after early get_drv.
OLD_MD5 = "d3e0914eb71a2522ff4caad3ba3c58e4"
TMP = "/tmp_bt/A7R3PRE.ARMED.NEW"
NEW = "/etc/A7R3PRE.NEW"
DST = "/etc/A7R3PRE.SO"
PRE = "/etc/ld.so.preload"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--confirm-nflasha10-armed-replace", action="store_true")
    a = ap.parse_args()
    if not a.confirm_nflasha10_armed_replace:
        print("REFUSE: missing --confirm-nflasha10-armed-replace")
        return 2
    data = DSO.read_bytes()
    if len(data) != PIN_SIZE or hashlib.sha256(data).hexdigest() != PIN_SHA:
        print("REFUSE: local ARMED DSO pin mismatch")
        return 3
    md5 = hashlib.md5(data).hexdigest()
    with D.open_usb_drivers() as driver:
        dev = R._open_terminal(D, driver, False, R._senser_wait_callback(), require_model=False)
        sh = lambda c, timeout=60: D.shell_command(dev, c, timeout=timeout)
        mountline = sh("/bin/busybox grep ' /etc ' /proc/mounts").strip()
        if "/dev/nflasha10" not in mountline or " vfat " not in mountline:
            print("REFUSE: /etc is not nflasha10 vfat")
            return 4
        ents = [x.split() for x in sh("/bin/busybox cat /proc/mounts").strip().splitlines()]
        t = [x for x in ents if len(x) >= 3 and x[1] == "/tmp_bt"]
        if not t or t[-1][2] != "tmpfs":
            print("REFUSE: /tmp_bt is not tmpfs (RAM staging required)")
            return 5
        pre = sh(f"/bin/busybox cat {PRE}").strip()
        if pre != DST:
            print("REFUSE: unexpected ld.so.preload content:", repr(pre))
            return 6
        old = sh(f"/bin/busybox md5sum {DST}").strip()
        if not old.startswith(OLD_MD5 + " "):
            print("REFUSE: current /etc/A7R3PRE.SO is not the expected previous ARMED DSO:", old)
            return 7
        if sh(f"if [ -e {NEW} ]; then echo EXISTS; else echo FREE; fi").strip() != "FREE":
            print("REFUSE: /etc/A7R3PRE.NEW already exists")
            return 8
        backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
        D.upload_tmpbt(backend, sh, TMP, data, executable=False)
        if not sh(f"/bin/busybox md5sum {TMP}").strip().startswith(md5 + " "):
            print("REFUSE: RAM staging md5 mismatch")
            return 9
        out = sh(f"/bin/busybox cp {TMP} {NEW}; echo RC_$?")
        if not out.strip().endswith("RC_0"):
            print("copy to /etc/A7R3PRE.NEW failed:", out)
            return 10
        got = sh(f"/bin/busybox md5sum {NEW}").strip()
        if not got.startswith(md5 + " "):
            print("REFUSE: /etc/A7R3PRE.NEW md5 mismatch; not renaming")
            sh(f"/bin/busybox rm -f {NEW}")
            return 11
        # Replace atomically via same-filesystem rename; never overwrite the mapped inode.
        out = sh(f"/bin/busybox mv -f {NEW} {DST}; echo RC_$?")
        if not out.strip().endswith("RC_0"):
            print("rename failed:", out)
            return 12
        got2 = sh(f"/bin/busybox md5sum {DST}").strip()
        if not got2.startswith(md5 + " "):
            print("REFUSE: target md5 mismatch after rename:", got2)
            return 13
        sh("/bin/busybox sync")
        sh(f"/bin/busybox rm -f {TMP}")
        print("ARMED PRELOAD REPLACED:", DST, "sha256", PIN_SHA, "md5", md5)
        print("ld.so.preload unchanged:", PRE, "=", sh(f"/bin/busybox cat {PRE}").strip())
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
