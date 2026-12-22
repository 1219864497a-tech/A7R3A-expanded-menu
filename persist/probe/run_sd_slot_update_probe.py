#!/usr/bin/env python3
"""POST-APPROVAL host runner: single-DSO SLOT_A.MF seq1->seq2 update / rollback / read STATE.

Only this fixed SD file is written:
  `E:\\A7R3EXT\\PERSIST\\SLOT_A.MF` (160-byte manifest; old seq1 -> new seq2)
Update mode (default, requires --confirm-a7r3a-slot-update):
  exact fsfirst proves SLOT_A.MF exists -> read old 160B via pf2_fopen("r")/
  fread/fclose -> require byte-exact equality with embedded old seq1 manifest
  (hence sha256 == 4d33669b...4222) -> fopen("w") -> 5x32B fwrite -> fsync ->
  fclose -> reopen read 160B (plus one sentinel byte) -> require byte-exact
  equality with embedded new seq2 manifest (sha256 bf072cf0...b2a8) -> fsfirst
  confirms exists.  Never touches STATE.BIN/DISABLE/SLOT_B/PLUGIN/FL4/R1_WRITE
  or any other path.
Read mode (--verify-state --confirm-a7r3a-slot-verify-state):
  READ-ONLY on SD: exact fsfirst STATE.BIN -> fopen("r")/fread/fclose ->
  parse 96B state envelope and report STATE_SEQ/STATE_SLOT/STATE_CODE plus
  STATE_DIGEST_OK=1 only when the state digest equals the embedded new manifest
  digest (32654ac1...d2f1), and STATE_RESULT=OK only when envelope valid and
  digest matches.  No writes/removes in read mode.

Mode is passed through fixed RAM tmpfs marker /tmp_bt/a7r3_sd_slot_update_mode
("update"/"read"), uploaded by the runner before dlopen and always removed in
its inner finally (plus preclean).  Result only to fixed tmpfs result after
unlock; DSO has no stdout/fd1.  runner finally cleans only RAM uploads; it
never deletes SD files.

This file was written offline and was NOT executed against a camera.

    python -B persist/probe/run_sd_slot_update_probe.py --check-only
    python -B persist/probe/run_sd_slot_update_probe.py --confirm-a7r3a-slot-update
    python -B persist/probe/run_sd_slot_update_probe.py --rollback-to-seq1 --confirm-a7r3a-slot-rollback
    python -B persist/probe/run_sd_slot_update_probe.py --verify-state --confirm-a7r3a-slot-verify-state
    python -B persist/probe/run_sd_slot_update_probe.py --verify-state --expect-seq1 --confirm-a7r3a-slot-verify-state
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
SRC = PROBE_DIR / "a7r3_sd_slot_update_probe.c"
REPORT = BUILD / "a7r3_sd_slot_update_probe_build.json"
DSO = BUILD / "a7r3_sd_slot_update_probe.so"
MODE_PATH = "/tmp_bt/a7r3_sd_slot_update_mode"
PIN_SIZE = 30824
PIN_SHA256 = "82af80cba3fab6a4787ac6ad12ae9db0f83b0b872848f1182b28bb1299cfd47b"
UPDATE_CONFIRM = "--confirm-a7r3a-slot-update"
ROLLBACK_CONFIRM = "--confirm-a7r3a-slot-rollback"
VERIFY_CONFIRM = "--confirm-a7r3a-slot-verify-state"


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


BASE = _load_module("a7r3_sd_slot_update_base_runner", PROBE_DIR / "run_dso_probe.py")


def _sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def load_verified_dso() -> bytes:
    if not REPORT.is_file() or not SRC.is_file():
        raise RuntimeError("slot update build report/source missing; run build_sd_slot_update_probe.py")
    rep = json.loads(REPORT.read_text(encoding="utf-8"))
    a = rep["artifacts"]["dso"]
    want_path = "build/persist-loader/a7r3_sd_slot_update_probe.so"
    data = (BUILD / Path(a["path"]).name).read_bytes()
    if a.get("path") != want_path or a.get("size") != PIN_SIZE or a.get("sha256") != PIN_SHA256:
        raise RuntimeError("slot update DSO build report does not match pinned size/sha/path")
    if len(data) != PIN_SIZE or _sha(data) != PIN_SHA256:
        raise RuntimeError("slot update DSO bytes do not match pinned size/sha")
    if rep.get("source_sha256") != _sha(SRC.read_bytes()):
        raise RuntimeError("slot update source changed since build; rebuild before any run")
    BASE._load_builder().check_probe_dso(data)
    return data


def result_success(mode: str, result_text: str | None) -> bool:
    if mode not in ("update", "rollback", "read", "read1"):
        return False
    if not isinstance(result_text, str) or not result_text:
        return False
    lines = {ln.strip() for ln in result_text.splitlines()}
    base_ok = (f"MODE={mode}" in lines and
               "UNLOCK_OK=1" in lines and
               "PROBE_RESULT=COMPLETE" in lines and
               "PROBE_OUTPUT_OVERFLOW=1" not in lines)
    if not base_ok:
        return False
    if mode == "update":
        return "UPDATE_RESULT=OK" in lines
    if mode == "rollback":
        return "ROLLBACK_RESULT=OK" in lines
    seq = "STATE_SEQ=1" if mode == "read1" else "STATE_SEQ=2"
    return ("STATE_RESULT=OK" in lines and
            seq in lines and
            "STATE_SLOT=A" in lines and
            "STATE_DIGEST_OK=1" in lines)


def _write_local_logs(transcript: dict, result_text: str | None, mode: str):
    BUILD.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%S%fZ")
    tpath = BUILD / f"a7r3_sd_slot_update_run_{mode}_{stamp}.log"
    chunks = []
    for k, v in transcript.items():
        chunks.append(f"===== {k} =====\n{v}\n")
    tpath.write_text("".join(chunks), encoding="utf-8", newline="\n")
    rpath = None
    if result_text is not None:
        rpath = BUILD / f"a7r3_sd_slot_update_result_{mode}_{stamp}.txt"
        rpath.write_text(result_text, encoding="utf-8", newline="\n")
    return tpath, rpath


def main() -> int:
    ap = argparse.ArgumentParser(
        description="POST-APPROVAL single-DSO A7R3A SLOT_A.MF seq1->seq2 update / read STATE")
    ap.add_argument(UPDATE_CONFIRM, dest="confirm_update", action="store_true",
                    help="explicit approval: overwrite ONLY SLOT_A.MF with embedded seq2 after verifying old sha")
    ap.add_argument("--rollback-to-seq1", dest="rollback_to_seq1", action="store_true",
                    help="reverse mode: verify current SLOT_A.MF is embedded seq2 then write back embedded seq1")
    ap.add_argument(ROLLBACK_CONFIRM, dest="confirm_rollback", action="store_true",
                    help="explicit approval for the seq2->seq1 SLOT_A.MF rollback write")
    ap.add_argument("--verify-state", dest="verify_state", action="store_true",
                    help="read-only parse STATE.BIN (requires verify-state confirmation flag)")
    ap.add_argument("--expect-seq1", dest="expect_seq1", action="store_true",
                    help="with --verify-state: require STATE_SEQ=1 and digest=old seq1 digest")
    ap.add_argument(VERIFY_CONFIRM, dest="confirm_verify_state", action="store_true",
                    help="explicit approval for read-only STATE.BIN verification")
    ap.add_argument("--check-only", action="store_true",
                    help="verify pinned artifact offline only; never imports USB")
    a = ap.parse_args()
    if a.check_only:
        try:
            data = load_verified_dso()
            print(f"[ok] SD slot update DSO size={len(data)} sha256={_sha(data)}")
        except Exception as exc:
            print(f"[X] local slot update artifact gate: {exc}", file=sys.stderr)
            return 2
        print("[ok] offline only; no camera code imported")
        return 0

    if a.verify_state:
        if (a.confirm_update or a.confirm_rollback or a.rollback_to_seq1 or
                not a.confirm_verify_state):
            print(f"[X] --verify-state requires {VERIFY_CONFIRM} and no write/rollback flags",
                  file=sys.stderr)
            return 2
        mode = "read1" if a.expect_seq1 else "read"
    elif a.rollback_to_seq1:
        if (a.confirm_update or a.confirm_verify_state or a.expect_seq1 or
                not a.confirm_rollback):
            print(f"[X] rollback requires --rollback-to-seq1 plus exactly {ROLLBACK_CONFIRM}",
                  file=sys.stderr)
            return 2
        mode = "rollback"
    else:
        if (not a.confirm_update or a.confirm_rollback or a.confirm_verify_state or
                a.expect_seq1):
            print(f"[X] slot update requires exactly {UPDATE_CONFIRM} (or --rollback-to-seq1 "
                  f"{ROLLBACK_CONFIRM}, or --verify-state {VERIFY_CONFIRM})", file=sys.stderr)
            return 2
        mode = "update"
    try:
        dso = load_verified_dso()
    except Exception as exc:
        print(f"[X] local slot update artifact gate: {exc}", file=sys.stderr)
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

            def csh(cmd: str, timeout: int = 15):
                return BASE.checked_shell(sh, cmd, timeout=timeout)

            mounts = csh("/bin/busybox cat /proc/mounts", timeout=10)
            if not BASE.tmp_bt_is_tmpfs(mounts):
                raise RuntimeError(f"/tmp_bt is not a confirmed tmpfs mount; refusing: {mounts!r}")
            backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
            token = secrets.token_hex(4)
            if not BASE.tmp_bt_is_tmpfs(csh("/bin/busybox cat /proc/mounts", timeout=10)):
                raise RuntimeError("/tmp_bt mount changed before mode marker cleanup; refusing")
            out = csh(f"/bin/busybox rm -f {MODE_PATH}; echo RM_RC_$?", timeout=15)
            transcript["mode_marker_preclear"] = out
            if "RM_RC_0" not in out:
                raise RuntimeError(f"could not preclean RAM mode marker {MODE_PATH}: {out!r}")
            marker_uploaded = False
            try:
                if not BASE.tmp_bt_is_tmpfs(csh("/bin/busybox cat /proc/mounts", timeout=10)):
                    raise RuntimeError("/tmp_bt mount changed before mode marker upload; refusing")
                D.upload_tmpbt(backend, csh, MODE_PATH, mode.encode("ascii"), executable=False)
                marker_uploaded = True
                transcript["mode_marker"] = f"{MODE_PATH} <- {mode!r}"
                res = BASE.inject_dso_once(sh, backend, dso, D=D, RT=RT, MW=MW, SH=SH,
                                           token=token, log=print, transcript=transcript,
                                           offsets=offsets)
                result_text = res.get("probe_result_text")
                captured = bool(res.get("probe_result_captured"))
                print(f"[+] SD slot probe result captured: {captured} (handle={res.get('handle')})")
                if result_text is not None:
                    print("[+] ---- /tmp_bt/a7r3_fsys_probe_result.txt ----")
                    print(result_text)
                    print("[+] ---- end result file ----")
                rc = 0 if (captured and result_success(mode, result_text)) else 1
                if rc != 0:
                    if mode == "update":
                        need = "MODE=update, UPDATE_RESULT=OK, UNLOCK_OK=1, PROBE_RESULT=COMPLETE"
                    elif mode == "rollback":
                        need = "MODE=rollback, ROLLBACK_RESULT=OK, UNLOCK_OK=1, PROBE_RESULT=COMPLETE"
                    elif mode == "read":
                        need = ("MODE=read, STATE_RESULT=OK, STATE_SEQ=2, STATE_SLOT=A, "
                                "STATE_DIGEST_OK=1, UNLOCK_OK=1, PROBE_RESULT=COMPLETE")
                    else:
                        need = ("MODE=read1, STATE_RESULT=OK, STATE_SEQ=1, STATE_SLOT=A, "
                                "STATE_DIGEST_OK=1, UNLOCK_OK=1, PROBE_RESULT=COMPLETE")
                    print(f"[!] SD slot probe success criteria not met: need {need}, "
                          "and no PROBE_OUTPUT_OVERFLOW=1; rc=1")
                print("[*] RAM-only cleanup was done inside inject_dso_once; only the fixed "
                      "SLOT_A.MF (update mode) or read-only STATE state info was operated on SD")
            finally:
                try:
                    out2 = csh(f"/bin/busybox rm -f {MODE_PATH}; echo RM_RC_$?", timeout=15)
                    transcript["mode_marker_cleanup"] = out2
                    print(f"[*] RAM mode marker cleanup (uploaded={marker_uploaded}): {out2.strip()!r}")
                    if "RM_RC_0" not in out2:
                        print("[!] RAM mode marker cleanup did not confirm RM_RC_0", file=sys.stderr)
                except Exception as exc:
                    print(f"[!] could not clean RAM mode marker: {type(exc).__name__}: {exc}",
                          file=sys.stderr)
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
