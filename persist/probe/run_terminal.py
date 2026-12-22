#!/usr/bin/env python3
"""OPTIONAL host runner for the standalone A7R3A read-only Fsys probe.

This is the ONLY file here that can talk to a camera, and it refuses to do so
unless --confirm-a7r3a-readonly-probe is passed on the command line.  It was
NOT executed against a camera while this tool was written.  With the explicit
flag it:

  1. re-verifies the local ELF against build/persist-loader/a7r3_fsys_probe_build.json
     (size/sha256/ELF shape/source sha); a mismatch refuses before USB;
  2. opens the existing host USB stack and accepts ONLY an already-present
     SonySenserDevice (never switches from MSC, never rebinds a driver);
  3. verifies /tmp_bt is tmpfs, uploads the 16 KB ELF with the existing
     deploy_ram.upload_tmpbt() to /tmp_bt/a7r3_fsys_probe (RAM only), checks
     its camera-side md5, runs it as `/tmp_bt/a7r3_fsys_probe; echo ...RC`,
     prints/captures its stdout, then removes that one file from tmpfs.

It NEVER loads an addon/kmod, NEVER calls init_module or dlopen, NEVER opens a
block device or SD path, and NEVER runs ARM code locally.  The ELF itself only
reads /proc/self/maps and writes to fd 1 until it exits; see the README.

Usage after separate user approval (camera already in Service Mode / Senser):
    python -B persist/probe/run_terminal.py --confirm-a7r3a-readonly-probe

Offline check only (no camera, no USB import):
    python -B persist/probe/run_terminal.py --check-only
"""
from __future__ import annotations

import argparse
import importlib.util
import json
import re
import sys
import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PROBE_DIR = Path(__file__).resolve().parent
BUILD = ROOT / "build" / "persist-loader"
ELF = BUILD / "a7r3_fsys_probe.elf"
REPORT = BUILD / "a7r3_fsys_probe_build.json"
SRC = PROBE_DIR / "a7r3_fsys_probe.c"
REMOTE = "/tmp_bt/a7r3_fsys_probe"
RC_RE = re.compile(r"^A7R3_PROBE_RC=(\d+)\s*$", re.M)


def _load_builder():
    spec = importlib.util.spec_from_file_location("a7r3_probe_build_runner", PROBE_DIR / "build_probe.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def load_verified_elf() -> bytes:
    import hashlib
    b = _load_builder()
    if not REPORT.is_file() or not ELF.is_file():
        raise RuntimeError("probe build report/elf missing; run: python -B persist/probe/build_probe.py")
    rep = json.loads(REPORT.read_text(encoding="utf-8"))
    a = rep["artifacts"]["elf"]
    data = ELF.read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    if (len(data) != a["size"] or sha != a["sha256"] or a["path"] != "build/persist-loader/a7r3_fsys_probe.elf"):
        raise RuntimeError("ELF does not match the build report; rebuild/verify before any upload")
    if rep.get("source_sha256") != hashlib.sha256(SRC.read_bytes()).hexdigest():
        raise RuntimeError("probe source changed since the build report; rebuild before any upload")
    b.check_probe_elf(data)
    return data


def tmp_bt_mount_fstype(mounts_text: str):
    """fstype of the LAST /proc/mounts entry whose mountpoint is exactly /tmp_bt.

    /proc/mounts uses the real format (device mountpoint fstype options ...)
    without escape sequences; a strict whitespace split and exact field
    comparison is used.  grep output / lines with 'tmpfs' only in an option or
    a device name are NOT accepted.  If the mount was over-mounted later, the
    last entry for /tmp_bt is the effective one and must be tmpfs.
    """
    last = None
    for line in (mounts_text or "").splitlines():
        f = line.split()
        if len(f) >= 4 and f[1] == "/tmp_bt":
            last = f[2]
    return last


def tmp_bt_is_tmpfs(mounts_text: str) -> bool:
    return tmp_bt_mount_fstype(mounts_text) == "tmpfs"


def main() -> int:
    ap = argparse.ArgumentParser(description="A7R3A read-only Fsys probe terminal runner (OFFLINE unless confirmed)")
    ap.add_argument("--confirm-a7r3a-readonly-probe", action="store_true",
                    help="explicit user authorization for: Senser Service Terminal, upload ELF to /tmp_bt, run it")
    ap.add_argument("--check-only", action="store_true", help="verify local artifacts only; never imports USB code")
    a = ap.parse_args()

    try:
        elf = load_verified_elf()
    except Exception as exc:
        print(f"[X] local artifact gate: {exc}", file=sys.stderr)
        return 2
    if a.check_only:
        print(f"[ok] local ELF size={len(elf)}; no camera code imported")
        return 0
    if not a.confirm_a7r3a_readonly_probe:
        print("[X] refusing to contact a camera without --confirm-a7r3a-readonly-probe", file=sys.stderr)
        return 2

    for p in (str(ROOT / "host"), str(ROOT / "tools")):
        if p not in sys.path:
            sys.path.insert(0, p)
    import deploy_ram as D  # noqa: E402
    import r3a_inject as R  # noqa: E402
    import nf10_backup_a7r3a as N  # noqa: E402

    with D.open_usb_drivers() as driver:
        N._require_senser_node(D, driver)               # Senser-only precheck
        dev, kind = N._open_senser_terminal(D, R, driver)  # no MSC branch, no rebind callback
        sh = lambda cmd, timeout=30: D.shell_command(dev, cmd, timeout=timeout)

        def read_mounts(timeout=10):
            return sh("/bin/busybox cat /proc/mounts", timeout=timeout)

        fstype = tmp_bt_mount_fstype(read_mounts())
        if fstype != "tmpfs":
            print(f"[X] /tmp_bt effective mount fstype is {fstype!r}, not 'tmpfs' "
                  "(strict /proc/mounts parse); refusing upload", file=sys.stderr)
            return 3

        backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
        out = None
        try:
            # Re-read the mount table right before upload: the mount may have changed.
            if not tmp_bt_is_tmpfs(read_mounts()):
                print("[X] /tmp_bt is no longer the effective tmpfs mount; refusing upload", file=sys.stderr)
                return 3
            print(f"[*] uploading {len(elf)}-byte standalone ELF to {REMOTE} (tmpfs RAM only; md5 checked)")
            D.upload_tmpbt(backend, sh, REMOTE, elf, executable=True)
            if not tmp_bt_is_tmpfs(read_mounts()):
                print("[X] /tmp_bt mount changed after upload; refusing to execute the ELF", file=sys.stderr)
                return 3
            print("[*] running the read-only probe (no addon/kmod is loaded by this runner)")
            out = sh(f"{REMOTE}; echo A7R3_PROBE_RC=$?", timeout=60)
        finally:
            try:
                # Re-read again before the cleanup rm; never rm if /tmp_bt changed.
                if not tmp_bt_is_tmpfs(read_mounts()):
                    print("[!] /tmp_bt is no longer the effective tmpfs mount; refusing rm", file=sys.stderr)
                else:
                    c = sh(f"/bin/busybox rm -f {REMOTE}; echo A7R3_PROBE_RM_RC=$?", timeout=10)
                    print(c.strip())
            except Exception as exc:  # cleanup best effort; the file is only in RAM
                print(f"[!] cleanup of {REMOTE} not confirmed: {exc}", file=sys.stderr)

    if out is not None:
        print(out)
        stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
        log = BUILD / f"a7r3_fsys_probe_run_{stamp}.log"
        log.write_text(out, encoding="utf-8", newline="\n")
        print(f"[*] saved local transcript: {log.relative_to(ROOT).as_posix()}")
        m = RC_RE.search(out)
        return int(m.group(1)) if m else 1
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
