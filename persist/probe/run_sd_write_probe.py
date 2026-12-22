#!/usr/bin/env python3
"""POST-APPROVAL host runner: controlled SD write OR read-only verification DSO.

Two strictly separated modes (both require their own explicit confirmation flag):

  write mode (default, requires --confirm-a7r3a-sd-write-probe):
      dlopen build/persist-loader/a7r3_sd_write_probe.so into im.elf.
      The DSO may create the ONE directory E:\\A7R3EXT\\PERSIST if absent and
      ONE new file E:\\A7R3EXT\\PERSIST\\R1_WRITE.TXT; it refuses if the
      file (or the directory state) cannot be proven safe.  It never deletes
      the file and never touches flash/B0/any other SD path.

  read-only verify mode (--verify-existing --confirm-a7r3a-sd-verify-probe):
      dlopen build/persist-loader/a7r3_sd_verify_probe.so instead.  It only
      reads via PRFILE fsfirst/fopen("r")/fread and reports whether the file
      still exists and matches the fixed content/sha256 after cold boot.

Both modes use the existing low-level remote-dlopen machinery of
run_dso_probe.inject_dso_once (A7R3A offsets resolved via r3a_inject.resolve;
Senser-only gate; strict /tmp_bt tmpfs checks; result read from the fixed
/tmp_bt/a7r3_fsys_probe_result.txt; RAM cleanup only).  The SD test file is
never removed; the runner only cleans its own tmpfs uploads/result.

This file was written offline and was NOT executed against a camera.

    python -B persist/probe/run_sd_write_probe.py --check-only
    python -B persist/probe/run_sd_write_probe.py --confirm-a7r3a-sd-write-probe
    python -B persist/probe/run_sd_write_probe.py --verify-existing --confirm-a7r3a-sd-verify-probe
"""
from __future__ import annotations

import argparse
import datetime
import hashlib
import importlib.util
import json
import re
import secrets
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PROBE_DIR = Path(__file__).resolve().parent
BUILD = ROOT / "build" / "persist-loader"
SRC = PROBE_DIR / "a7r3_sd_write_probe.c"
REPORT = BUILD / "a7r3_sd_probe_build.json"
WRITE_DSO = BUILD / "a7r3_sd_write_probe.so"
VERIFY_DSO = BUILD / "a7r3_sd_verify_probe.so"
WRITE_PIN_SIZE = 28856
WRITE_PIN_SHA256 = "b28b8a2d4011542d3351187e0584f83252c3f85dae4ae3b7a13657906b8b79ba"
VERIFY_PIN_SIZE = 24236
VERIFY_PIN_SHA256 = "bd58a39412b4212f740ac387b90d76940d1eb20e9951bc1262414fede2f5a6b7"
WRITE_CONFIRM = "--confirm-a7r3a-sd-write-probe"
VERIFY_CONFIRM = "--confirm-a7r3a-sd-verify-probe"


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


BASE = _load_module("a7r3_sd_probe_base_dso_runner", PROBE_DIR / "run_dso_probe.py")
BUILDER = _load_module("a7r3_sd_probe_builder", PROBE_DIR / "build_sd_probe.py")


def _sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def load_verified_sd_dso(mode: str) -> bytes:
    """Strict local pin/report/source/ELF-shape gate for write/verify DSOs."""
    if mode not in ("write", "verify"):
        raise RuntimeError(f"bad mode {mode!r}")
    if not REPORT.is_file() or not SRC.is_file():
        raise RuntimeError("SD probe build report/source missing; run build_sd_probe.py")
    rep = json.loads(REPORT.read_text(encoding="utf-8"))
    key = "write_dso" if mode == "write" else "verify_dso"
    want_path = "build/persist-loader/" + ("a7r3_sd_write_probe.so" if mode == "write"
                                           else "a7r3_sd_verify_probe.so")
    pin_size = WRITE_PIN_SIZE if mode == "write" else VERIFY_PIN_SIZE
    pin_sha = WRITE_PIN_SHA256 if mode == "write" else VERIFY_PIN_SHA256
    a = rep["artifacts"][key]
    data = (BUILD / Path(a["path"]).name).read_bytes()
    if a.get("path") != want_path or a.get("size") != pin_size or a.get("sha256") != pin_sha:
        raise RuntimeError(f"{mode} DSO build report does not match pinned size/sha/path")
    if len(data) != pin_size or _sha(data) != pin_sha:
        raise RuntimeError(f"{mode} DSO bytes do not match pinned size/sha")
    if rep.get("source_sha256") != _sha(SRC.read_bytes()):
        raise RuntimeError("SD probe source changed since build; rebuild before any run")
    base_builder = BASE._load_builder()
    base_builder.check_probe_dso(data)
    return data


def _write_local_logs(transcript: dict, result_text: str | None, mode: str):
    BUILD.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%S%fZ")
    tpath = BUILD / f"a7r3_sd_probe_run_{mode}_{stamp}.log"
    chunks = []
    for k, v in transcript.items():
        chunks.append(f"===== {k} =====\n{v}\n")
    tpath.write_text("".join(chunks), encoding="utf-8", newline="\n")
    rpath = None
    if result_text is not None:
        rpath = BUILD / f"a7r3_sd_probe_result_{mode}_{stamp}.txt"
        rpath.write_text(result_text, encoding="utf-8", newline="\n")
    return tpath, rpath


def result_success(mode: str, result_text: str | None) -> bool:
    """Strict post-run gate: operation OK + successful unlock + complete +
    not overflowed.  An unlock failure leaves the operation result as-is but
    must never count as a successful run."""
    if not isinstance(result_text, str) or not result_text:
        return False
    expected = "WRITE_RESULT=OK" if mode == "write" else "VERIFY_RESULT=OK"
    lines = {ln.strip() for ln in result_text.splitlines()}
    return (expected in lines and
            "UNLOCK_OK=1" in lines and
            "PROBE_RESULT=COMPLETE" in lines and
            "PROBE_OUTPUT_OVERFLOW=1" not in lines)


def main() -> int:
    ap = argparse.ArgumentParser(
        description="POST-APPROVAL A7R3A controlled SD write / read-only verify probe")
    ap.add_argument("--verify-existing", action="store_true",
                    help="read-only verification of an existing R1_WRITE.TXT")
    ap.add_argument(WRITE_CONFIRM, dest="confirm_write", action="store_true",
                    help="explicit user approval for creating/writing the ONE SD test file")
    ap.add_argument(VERIFY_CONFIRM, dest="confirm_verify", action="store_true",
                    help="explicit user approval for the read-only SD verification")
    ap.add_argument("--check-only", action="store_true",
                    help="verify pinned artifacts offline only; never imports USB")
    a = ap.parse_args()
    mode = "verify" if a.verify_existing else "write"

    if a.check_only:
        try:
            for m in ("write", "verify"):
                data = load_verified_sd_dso(m)
                print(f"[ok] {m} DSO size={len(data)} sha256={_sha(data)}")
        except Exception as exc:
            print(f"[X] local SD probe artifact gate: {exc}", file=sys.stderr)
            return 2
        print("[ok] offline only; no camera code imported")
        return 0

    if mode == "write" and not a.confirm_write:
        print(f"[X] refusing controlled SD write without {WRITE_CONFIRM}", file=sys.stderr)
        return 2
    if mode == "verify" and not a.confirm_verify:
        print(f"[X] refusing read-only SD verify without --verify-existing and {VERIFY_CONFIRM}",
              file=sys.stderr)
        return 2
    try:
        dso = load_verified_sd_dso(mode)
    except Exception as exc:
        print(f"[X] local SD probe artifact gate: {exc}", file=sys.stderr)
        return 2

    try:
        D, RT, MW, SH = BASE._import_camera_modules()
    except Exception as exc:
        print(f"[X] host dependency import failed: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 2
    try:
        offsets = BASE.resolve_a7r3a_offsets()
        D.LIBDL_DLOPEN_OFF = offsets["dlopen"]
        D.LIBDL_DLERROR_OFF = offsets["dlerror"]
        D.LIBC_SVC_OFF = offsets["svc"]
    except Exception as exc:
        print(f"[X] A7R3A offset resolution failed (fail-closed): {exc}", file=sys.stderr)
        return 2
    print(f"[+] mode={mode} DSO size={len(dso)} sha256={_sha(dso)}")
    print(f"[+] A7R3A offsets: dlopen=0x{offsets['dlopen']:x} "
          f"dlerror=0x{offsets['dlerror']:x} svc=0x{offsets['svc']:x}")

    transcript: dict = {}
    result_text = None
    rc = 1
    try:
        with D.open_usb_drivers() as driver:
            dev = D.getDevice(driver)
            if dev is None:
                raise RuntimeError("no Sony device found")
            senser_cls = getattr(D, "SonySenserDevice", None)
            if not isinstance(senser_cls, type) or not isinstance(dev, senser_cls):
                raise RuntimeError(
                    f"REFUSING: live device kind {type(dev).__name__} is not SonySenserDevice; "
                    "this tool never switches MSC -> Service Mode and never rebinds drivers")
            try:
                D.shell_command(dev, "echo PING", timeout=3)
            except Exception as exc:
                raise RuntimeError(
                    "SonySenser Service Terminal is not live; enable it via the existing approved "
                    f"flow first (this tool does not authenticate/enable it): {exc}") from exc
            sh = lambda cmd, timeout=15: D.shell_command(dev, cmd, timeout=timeout)
            mounts = BASE.checked_shell(sh, "/bin/busybox cat /proc/mounts", timeout=10)
            if not BASE.tmp_bt_is_tmpfs(mounts):
                raise RuntimeError(f"/tmp_bt is not a confirmed tmpfs mount; refusing: {mounts!r}")
            backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
            token = secrets.token_hex(4)
            res = BASE.inject_dso_once(sh, backend, dso, D=D, RT=RT, MW=MW, SH=SH,
                                       token=token, log=print, transcript=transcript,
                                       offsets=offsets)
            result_text = res.get("probe_result_text")
            captured = bool(res.get("probe_result_captured"))
            print(f"[+] SD probe result captured: {captured} "
                  f"(handle={res.get('handle')})")
            if result_text is not None:
                print(f"[+] ---- /tmp_bt/a7r3_fsys_probe_result.txt ----")
                print(result_text)
                print("[+] ---- end result file ----")
            expected = "WRITE_RESULT=OK" if mode == "write" else "VERIFY_RESULT=OK"
            rc = 0 if (captured and result_success(mode, result_text)) else 1
            if rc != 0:
                print(f"[!] SD probe success criteria not met: need {expected!r}, "
                      "UNLOCK_OK=1, PROBE_RESULT=COMPLETE and no "
                      "PROBE_OUTPUT_OVERFLOW=1; rc=1")
            print("[*] RAM-only cleanup was done inside inject_dso_once; the SD test file is NOT deleted")
    except Exception as exc:
        print(f"[X] {type(exc).__name__}: {exc}", file=sys.stderr)
        rc = 1
    finally:
        if transcript or result_text is not None:
            try:
                tpath, rpath = _write_local_logs(transcript, result_text, mode)
                print(f"[*] saved local transcript: {tpath.relative_to(ROOT).as_posix()}")
                if rpath is not None:
                    print(f"[*] saved local result: {rpath.relative_to(ROOT).as_posix()}")
            except Exception as exc:
                print(f"[!] could not save local logs: {exc}", file=sys.stderr)
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
