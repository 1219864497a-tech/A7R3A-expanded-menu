#!/usr/bin/env python3
"""POST-APPROVAL host runner: single-DSO SD DISABLE set/clear probe.

Only one fixed SD file is operated on:
  `E:\\A7R3EXT\\PERSIST\\DISABLE`  (A7R3P_NAME_DISABLE)

Mode is selected by exactly one strict confirmation flag (one DSO is used for
both modes; the mode is passed through a fixed RAM tmpfs marker file that the
runner uploads/removes around the dlopen):
  set:   --confirm-a7r3a-disable-set
         prove absent by fsfirst exact -> fopen("w") -> fwrite("1",1,1) ->
         fsync -> fclose -> fsfirst exact confirm present.
  clear: --confirm-a7r3a-disable-clear
         prove present -> pf2_remove(DISABLE) -> fsfirst exact confirm absent.

No other SD path is touched; STATE.BIN/SLOT*.MF/PLUGIN_A.SO/FL4_A.KO/
R1_WRITE.TXT and everything else are protected.  Same A7R3A safety gates as
the SD write/state-reset probes.  Result only to fixed tmpfs result after
unlock; DSO has no stdout/fd1.  runner finally cleans only its RAM uploads
(mode marker + whatever inject_dso_once itself uploads/cleans); SD never
deleted by the runner or finally.

This file was written offline and was NOT executed against a camera.

    python -B persist/probe/run_sd_disable_probe.py --check-only
    python -B persist/probe/run_sd_disable_probe.py --confirm-a7r3a-disable-set
    python -B persist/probe/run_sd_disable_probe.py --confirm-a7r3a-disable-clear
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
SRC = PROBE_DIR / "a7r3_sd_disable_probe.c"
REPORT = BUILD / "a7r3_sd_disable_probe_build.json"
DSO = BUILD / "a7r3_sd_disable_probe.so"
MODE_PATH = "/tmp_bt/a7r3_sd_disable_mode"
PIN_SIZE = 24288
PIN_SHA256 = "ccadb2422de75ace5e3dfe3a31cbe03f35226a0dbf387b1b72bca664ca843909"
SET_CONFIRM = "--confirm-a7r3a-disable-set"
CLEAR_CONFIRM = "--confirm-a7r3a-disable-clear"


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


BASE = _load_module("a7r3_sd_disable_base_runner", PROBE_DIR / "run_dso_probe.py")


def _sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def load_verified_dso() -> bytes:
    """Strict local pin/report/source/ELF-shape gate for the disable DSO."""
    if not REPORT.is_file() or not SRC.is_file():
        raise RuntimeError("SD disable build report/source missing; run build_sd_disable_probe.py")
    rep = json.loads(REPORT.read_text(encoding="utf-8"))
    a = rep["artifacts"]["dso"]
    want_path = "build/persist-loader/a7r3_sd_disable_probe.so"
    data = (BUILD / Path(a["path"]).name).read_bytes()
    if a.get("path") != want_path or a.get("size") != PIN_SIZE or a.get("sha256") != PIN_SHA256:
        raise RuntimeError("SD disable DSO build report does not match pinned size/sha/path")
    if len(data) != PIN_SIZE or _sha(data) != PIN_SHA256:
        raise RuntimeError("SD disable DSO bytes do not match pinned size/sha")
    if rep.get("source_sha256") != _sha(SRC.read_bytes()):
        raise RuntimeError("SD disable source changed since build; rebuild before any run")
    BASE._load_builder().check_probe_dso(data)
    return data


def result_success(mode: str, result_text: str | None) -> bool:
    """Strict success gate for the requested mode."""
    if mode not in ("set", "clear"):
        return False
    if not isinstance(result_text, str) or not result_text:
        return False
    expected = "SET_RESULT=OK" if mode == "set" else "CLEAR_RESULT=OK"
    lines = {ln.strip() for ln in result_text.splitlines()}
    return (f"MODE={mode}" in lines and
            expected in lines and
            "UNLOCK_OK=1" in lines and
            "PROBE_RESULT=COMPLETE" in lines and
            "PROBE_OUTPUT_OVERFLOW=1" not in lines)


def _write_local_logs(transcript: dict, result_text: str | None, mode: str):
    BUILD.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%S%fZ")
    tpath = BUILD / f"a7r3_sd_disable_run_{mode}_{stamp}.log"
    chunks = []
    for k, v in transcript.items():
        chunks.append(f"===== {k} =====\n{v}\n")
    tpath.write_text("".join(chunks), encoding="utf-8", newline="\n")
    rpath = None
    if result_text is not None:
        rpath = BUILD / f"a7r3_sd_disable_result_{mode}_{stamp}.txt"
        rpath.write_text(result_text, encoding="utf-8", newline="\n")
    return tpath, rpath


def main() -> int:
    ap = argparse.ArgumentParser(
        description="POST-APPROVAL single-DSO A7R3A SD DISABLE set/clear probe (one fixed file)")
    ap.add_argument(SET_CONFIRM, dest="confirm_set", action="store_true",
                    help="explicit approval: create/write ONLY E:\\A7R3EXT\\PERSIST\\DISABLE with '1'")
    ap.add_argument(CLEAR_CONFIRM, dest="confirm_clear", action="store_true",
                    help="explicit approval: remove ONLY E:\\A7R3EXT\\PERSIST\\DISABLE")
    ap.add_argument("--check-only", action="store_true",
                    help="verify pinned artifact offline only; never imports USB")
    a = ap.parse_args()
    if a.check_only:
        try:
            data = load_verified_dso()
            print(f"[ok] SD disable DSO size={len(data)} sha256={_sha(data)}")
        except Exception as exc:
            print(f"[X] local SD disable artifact gate: {exc}", file=sys.stderr)
            return 2
        print("[ok] offline only; no camera code imported")
        return 0
    if a.confirm_set == a.confirm_clear:
        print(f"[X] specify exactly one of {SET_CONFIRM} or {CLEAR_CONFIRM}", file=sys.stderr)
        return 2
    mode = "set" if a.confirm_set else "clear"
    try:
        dso = load_verified_dso()
    except Exception as exc:
        print(f"[X] local SD disable artifact gate: {exc}", file=sys.stderr)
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
            # Pre-clean only our fixed RAM mode marker after another strict tmpfs check.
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
                print(f"[+] SD disable result captured: {captured} (handle={res.get('handle')})")
                if result_text is not None:
                    print("[+] ---- /tmp_bt/a7r3_fsys_probe_result.txt ----")
                    print(result_text)
                    print("[+] ---- end result file ----")
                rc = 0 if (captured and result_success(mode, result_text)) else 1
                if rc != 0:
                    expected = "SET_RESULT=OK" if mode == "set" else "CLEAR_RESULT=OK"
                    print(f"[!] SD disable success criteria not met: need MODE={mode}, "
                          f"{expected}, UNLOCK_OK=1, PROBE_RESULT=COMPLETE and no "
                          "PROBE_OUTPUT_OVERFLOW=1; rc=1")
                print("[*] RAM-only cleanup was done inside inject_dso_once; only the fixed "
                      "DISABLE file was operated on SD")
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
