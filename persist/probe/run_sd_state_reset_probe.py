#!/usr/bin/env python3
"""POST-APPROVAL host runner: minimal STATE.BIN reset probe (ONE fixed file).

Scope (user-authorized reset after the stuck SD STATE.BIN=TRYING):
  delete ONLY `E:\\A7R3EXT\\PERSIST\\STATE.BIN`
  via the exported libInfraFsys `pf2_remove` (dynsym 0x2d0d9, Thumb bit set;
  disassembly confirms `int pf2_remove(const char *path)`).
The DSO first proves the file exists with PRFILE fsfirst exact, then calls
pf2_remove once, then re-checks fsfirst and reports RESET_RESULT=OK only when
the call returned 0 AND the file is gone.  It never touches manifests, plugin,
FL4, R1_WRITE.TXT or any other SD path.  Same A-drive safety gates as the SD
write probe (A-only get_drv, /dev/mmc* name, PF='E', fs_type=0x03, ctx,
get_mutex/unlock, one set_ctx(ctx) call NOT restored).  result goes to the
fixed RAM tmpfs path after unlock; no stdout/fd1 in the DSO; RAM cleanup only.

This file was written offline and was NOT executed against a camera.

    python -B persist/probe/run_sd_state_reset_probe.py --check-only
    python -B persist/probe/run_sd_state_reset_probe.py --confirm-a7r3a-state-reset
"""
from __future__ import annotations

import argparse
import datetime
import hashlib
import importlib.util
import json
import secrets
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PROBE_DIR = Path(__file__).resolve().parent
BUILD = ROOT / "build" / "persist-loader"
SRC = PROBE_DIR / "a7r3_sd_state_reset_probe.c"
REPORT = BUILD / "a7r3_sd_state_reset_probe_build.json"
DSO = BUILD / "a7r3_sd_state_reset_probe.so"
PIN_SIZE = 19532
PIN_SHA256 = "34beedcad37bb654dcadcf9432cb20abcd7ab731e094e3216a4d999a8b16206c"
CONFIRM_FLAG = "--confirm-a7r3a-state-reset"


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


BASE = _load_module("a7r3_state_reset_base_dso_runner", PROBE_DIR / "run_dso_probe.py")


def _sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def load_verified_dso() -> bytes:
    """Strict local pin/report/source/ELF-shape gate for the reset DSO."""
    if not REPORT.is_file() or not SRC.is_file():
        raise RuntimeError("state-reset build report/source missing; run build_sd_state_reset_probe.py")
    rep = json.loads(REPORT.read_text(encoding="utf-8"))
    a = rep["artifacts"]["dso"]
    want_path = "build/persist-loader/a7r3_sd_state_reset_probe.so"
    data = (BUILD / Path(a["path"]).name).read_bytes()
    if a.get("path") != want_path or a.get("size") != PIN_SIZE or a.get("sha256") != PIN_SHA256:
        raise RuntimeError("state-reset DSO build report does not match pinned size/sha/path")
    if len(data) != PIN_SIZE or _sha(data) != PIN_SHA256:
        raise RuntimeError("state-reset DSO bytes do not match pinned size/sha")
    if rep.get("source_sha256") != _sha(SRC.read_bytes()):
        raise RuntimeError("state-reset probe source changed since build; rebuild before any run")
    BASE._load_builder().check_probe_dso(data)
    return data


def result_success(result_text: str | None) -> bool:
    """Strict success gate: exact RESET_RESULT=OK + UNLOCK_OK=1 +
    PROBE_RESULT=COMPLETE + no output-overflow marker."""
    if not isinstance(result_text, str) or not result_text:
        return False
    lines = {ln.strip() for ln in result_text.splitlines()}
    return ("RESET_RESULT=OK" in lines and
            "UNLOCK_OK=1" in lines and
            "PROBE_RESULT=COMPLETE" in lines and
            "PROBE_OUTPUT_OVERFLOW=1" not in lines)


def _write_local_logs(transcript: dict, result_text: str | None):
    BUILD.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%S%fZ")
    tpath = BUILD / f"a7r3_sd_state_reset_run_{stamp}.log"
    chunks = []
    for k, v in transcript.items():
        chunks.append(f"===== {k} =====\n{v}\n")
    tpath.write_text("".join(chunks), encoding="utf-8", newline="\n")
    rpath = None
    if result_text is not None:
        rpath = BUILD / f"a7r3_sd_state_reset_result_{stamp}.txt"
        rpath.write_text(result_text, encoding="utf-8", newline="\n")
    return tpath, rpath


def main() -> int:
    ap = argparse.ArgumentParser(
        description="POST-APPROVAL minimal A7R3A SD STATE.BIN reset probe (one fixed file)")
    ap.add_argument(CONFIRM_FLAG, dest="confirm_reset", action="store_true",
                    help="explicit user approval to delete ONLY E:\\A7R3EXT\\PERSIST\\STATE.BIN")
    ap.add_argument("--check-only", action="store_true",
                    help="verify pinned artifact offline only; never imports USB")
    a = ap.parse_args()

    if a.check_only:
        try:
            data = load_verified_dso()
            print(f"[ok] state-reset DSO size={len(data)} sha256={_sha(data)}")
        except Exception as exc:
            print(f"[X] local state-reset artifact gate: {exc}", file=sys.stderr)
            return 2
        print("[ok] offline only; no camera code imported")
        return 0

    if not a.confirm_reset:
        print(f"[X] refusing STATE.BIN reset without {CONFIRM_FLAG}", file=sys.stderr)
        return 2
    try:
        dso = load_verified_dso()
    except Exception as exc:
        print(f"[X] local state-reset artifact gate: {exc}", file=sys.stderr)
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
    print(f"[+] mode=state_reset DSO size={len(dso)} sha256={_sha(dso)}")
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
            print(f"[+] state-reset result captured: {captured} (handle={res.get('handle')})")
            if result_text is not None:
                print("[+] ---- /tmp_bt/a7r3_fsys_probe_result.txt ----")
                print(result_text)
                print("[+] ---- end result file ----")
            rc = 0 if (captured and result_success(result_text)) else 1
            if rc != 0:
                print("[!] state-reset success criteria not met: need RESET_RESULT=OK, "
                      "UNLOCK_OK=1, PROBE_RESULT=COMPLETE and no "
                      "PROBE_OUTPUT_OVERFLOW=1; rc=1")
            print("[*] RAM-only cleanup was done inside inject_dso_once; only STATE.BIN may be gone on SD")
    except Exception as exc:
        print(f"[X] {type(exc).__name__}: {exc}", file=sys.stderr)
        rc = 1
    finally:
        if transcript or result_text is not None:
            try:
                tpath, rpath = _write_local_logs(transcript, result_text)
                print(f"[*] saved local transcript: {tpath.relative_to(ROOT).as_posix()}")
                if rpath is not None:
                    print(f"[*] saved local result: {rpath.relative_to(ROOT).as_posix()}")
            except Exception as exc:
                print(f"[!] could not save local logs: {exc}", file=sys.stderr)
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
