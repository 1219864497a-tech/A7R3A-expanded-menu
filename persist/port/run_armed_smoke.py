#!/usr/bin/env python3
"""POST-APPROVAL host runner: one remote dlopen of the ARMED smoke candidate DSO.

NOT APPROVED / NOT RUN.  This file was written offline and only its pin /
check-only helpers were tested on the host.  Do not invoke the camera path
without a fresh, explicit user approval for this exact artifact and run.

What it does (only after `--confirm-a7r3a-armed-smoke`):

  * Strictly verifies build/persist-loader/a7r3_persist_preload_worker_port_armed_smoke.so
    against the pinned size/sha256 in this file and build/persist-loader/port-artifacts.json,
    plus basic ELF32/ET_DYN/EM_ARM shape.  Refuses otherwise.
  * Opens the existing USB stack; accepts ONLY an already-present SonySenserDevice
    with a live Service Terminal.  Never switches MSC->Service Mode / rebinds / enables
    the terminal.
  * Strictly checks that the LAST /tmp_bt entry in /proc/mounts has fstype tmpfs.
  * Reuses persist/probe/run_dso_probe.py's low-level alloc/stub/ptrace remote-dlopen
    sequence (A7R3A resolved offsets 0xBB1/0xDED/0x24F78) for ONE dlopen of the ARMED
    smoke DSO.  It patches only the base runner's fixed result filename to
    /tmp_bt/a7r3_persist_smoke_result.txt (the probe result file is never written).
  * DSO default ARMED path: existing 20 s worker wait -> policy/port with measured
    A-drive FAT=0x03 / PF='E' -> on the current layout (PERSIST only has R1_WRITE.TXT,
    no STATE/SLOT manifests) returns NOOP_NO_VALID_SLOT (5); after boot returns the
    glue safely writes "ARMED_RC=5\\n" to the fixed /tmp_bt tmpfs marker.  It must not
    write SD/STATE, init_module or dlopen.
  * The runner waits for and reads ONLY that smoke marker, checks ARMED_RC=5, then
    finally-style cleanup limited to RAM: munmap the 64 KiB trampoline page and remove
    only this run's uploaded tmpfs helper files plus the fixed smoke result file.
    NO dlclose: the DSO stays mapped in im.elf until cold boot.
  * No flash, no /etc, no FL4/KMOD, no addon markers, no state writes by the runner.
    The runner cannot itself prove the DSO made no SD write; that is enforced by the
    policy path (NOOP_NO_VALID_SLOT) and verified offline by host tests.

Run only after separate explicit user approval:
    python -B persist/port/run_armed_smoke.py --confirm-a7r3a-armed-smoke

Offline artifact check (never imports USB):
    python -B persist/port/run_armed_smoke.py --check-only
"""
from __future__ import annotations

import argparse
import datetime
import hashlib
import importlib.util
import json
import re
import secrets
import struct
import sys
from contextlib import contextmanager
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PORT_DIR = Path(__file__).resolve().parent
PROBE_DIR = ROOT / "persist" / "probe"
BUILD = ROOT / "build" / "persist-loader"
DSO = BUILD / "a7r3_persist_preload_worker_port_armed_smoke.so"
REPORT = BUILD / "port-artifacts.json"
DSO_REL = "build/persist-loader/a7r3_persist_preload_worker_port_armed_smoke.so"
CONFIRM_FLAG = "--confirm-a7r3a-armed-smoke"
SMOKE_RESULT_PATH = "/tmp_bt/a7r3_persist_smoke_result.txt"
EXPECTED_RC = 5  # A7R3P_RES_NOOP_NO_VALID_SLOT

# Pinned artifact (ARMED smoke build; compile-only, never executed on ARM here).
PIN_SIZE = 154092
PIN_SHA256 = "9b4eb1de586a362d40baf44fb280fbe1622b7c25f9314bbcad46f5def89e1206"


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


BASE = _load_module("a7r3_armed_smoke_base_dso_runner", PROBE_DIR / "run_dso_probe.py")
# The ARMED worker needs roughly two minutes on the A7R3A before its early
# no-op marker appears (measured 2026-12-22: marker at uptime ~120 s, while the
# base runner's default 20 x 0.25 s poll gives up after 5 s).  Give it a
# conservative 240 s window; the probe result is only a RAM marker, and the
# runner still exits immediately once it appears.  Keep this override local
# to the smoke-runner process so the ordinary probe runner keeps its short
# timeout.
BASE.RESULT_POLL_TRIES = 960
BASE.RESULT_POLL_INTERVAL = 0.25

_SMOKE_CAT_RE = r"/bin/busybox cat /tmp_bt/a7r3_persist_smoke_result\.txt"


@contextmanager
def _smoke_shell_allowlist():
    """Temporarily retarget run_dso_probe's result file to the smoke marker.

    Only in-process globals of the imported base runner are changed; original
    values are restored in finally.  The probe result file is not allowed or
    touched while this context is active.
    """
    old_result = BASE.RESULT_PATH
    old_patterns = BASE.ALLOWED_SHELL_PATTERNS
    old_re = getattr(BASE, "_ALLOWED_SHELL_RE", None)
    try:
        BASE.RESULT_PATH = SMOKE_RESULT_PATH
        pats = tuple(p for p in old_patterns
                     if "a7r3_fsys_probe_result" not in p) + (_SMOKE_CAT_RE,)
        BASE.ALLOWED_SHELL_PATTERNS = pats
        BASE._ALLOWED_SHELL_RE = tuple(re.compile(p) for p in pats)
        yield
    finally:
        BASE.RESULT_PATH = old_result
        BASE.ALLOWED_SHELL_PATTERNS = old_patterns
        if old_re is not None:
            BASE._ALLOWED_SHELL_RE = old_re


def smoke_result_matches(text):
    """Parse the first ARMED_RC=<int> line; allow appended FL4_STEP=/RC=/AUX=
    diagnostic lines.  None if the first line is not a valid ARMED_RC."""
    if not isinstance(text, str):
        return None
    m = re.match(r"\s*ARMED_RC=(-?[0-9]{1,6})[ \t]*(?:\r?\n|$)", text)
    if not m:
        return None
    return int(m.group(1))


def load_verified_smoke_dso() -> bytes:
    """Strict local pin/report/ELF-shape gate.  No USB/camera import."""
    if not REPORT.is_file() or not DSO.is_file():
        raise RuntimeError("smoke build report/DSO missing; run tests/build first")
    rep = json.loads(REPORT.read_text(encoding="utf-8"))
    arts = {a.get("path"): a for a in rep.get("artifacts", [])}
    a = arts.get(DSO_REL)
    if not isinstance(a, dict):
        raise RuntimeError(f"build report lacks artifact {DSO_REL}")
    data = DSO.read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    if len(data) != PIN_SIZE or sha != PIN_SHA256:
        raise RuntimeError(f"smoke DSO size/sha {len(data)}/{sha} != pinned "
                           f"{PIN_SIZE}/{PIN_SHA256}")
    if a.get("size") != PIN_SIZE or a.get("sha256") != PIN_SHA256:
        raise RuntimeError("build report smoke artifact size/sha != pinned values")
    cand = rep.get("candidate_loader", {})
    if cand.get("default_armed") != 0:
        raise RuntimeError("default candidate is not reported as unarmed; refusing")
    asm = cand.get("armed_smoke", {})
    if (asm.get("armed") != 1 or asm.get("expected_no_valid_rc") != EXPECTED_RC or
            asm.get("result_path") != SMOKE_RESULT_PATH or
            asm.get("result_prefix") != "ARMED_RC="):
        raise RuntimeError("build report armed_smoke metadata mismatch")
    if len(data) < 52 or data[:4] != b"\x7fELF" or (data[4], data[5]) != (1, 1):
        raise RuntimeError("not an ELF32 little-endian object")
    if struct.unpack_from("<HH", data, 16) != (3, 40):  # ET_DYN, EM_ARM
        raise RuntimeError("not ET_DYN/EM_ARM32")
    for tok in (b"/tmp_bt/a7r3_persist_smoke_result.txt", b"ARMED_RC=",
                b"NOOP_NO_VALID_SLOT", b"/tmp_bt/a7r3_persist_addon.so"):
        if tok not in data:
            raise RuntimeError(f"smoke DSO lacks expected marker/path {tok!r}")
    for tok in (b"nflash", b"/dev/mem", b"/etc", b"/dev/block", b"mmcblk"):
        if tok in data:
            raise RuntimeError(f"smoke DSO contains forbidden token {tok!r}")
    return data


def inject_smoke_once(sh, backend, dso_bytes: bytes, *, D, RT, MW, SH, token: str,
                      log=print, transcript: dict | None = None,
                      offsets: dict | None = None) -> dict:
    """One remote dlopen of the ARMED smoke DSO, reusing the base low-level injection."""
    if transcript is None:
        transcript = {}
    with _smoke_shell_allowlist():
        res = BASE.inject_dso_once(sh, backend, dso_bytes, D=D, RT=RT, MW=MW, SH=SH,
                                   token=token, log=log, transcript=transcript,
                                   offsets=offsets)
    text = res.get("probe_result_text")
    return {
        "ok": bool(res.get("ok")),
        "pid": res.get("pid"),
        "target_so": res.get("target_so"),
        "handle": res.get("handle"),
        "dlerror_ptr": res.get("dlerror_ptr"),
        "alloc_base": res.get("alloc_base"),
        "smoke_result_captured": bool(res.get("probe_result_captured")),
        "smoke_result_text": text,
        "smoke_rc": smoke_result_matches(text),
        "dso_maps_lines_after": res.get("dso_maps_lines_after"),
        "cleanup": res.get("cleanup", {}),
    }


def _write_local_logs(transcript: dict, result_text):
    BUILD.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    tpath = BUILD / f"a7r3_armed_smoke_run_{stamp}.log"
    chunks = []
    for k, v in transcript.items():
        chunks.append(f"===== {k} =====\n{v}\n")
    tpath.write_text("".join(chunks), encoding="utf-8", newline="\n")
    rpath = None
    if result_text is not None:
        rpath = BUILD / f"a7r3_armed_smoke_result_{stamp}.txt"
        rpath.write_text(result_text, encoding="utf-8", newline="\n")
    return tpath, rpath


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(
        description="POST-APPROVAL A7R3A ARMED smoke: one remote dlopen; expected NOOP_NO_VALID_SLOT")
    ap.add_argument(CONFIRM_FLAG, dest="confirm", action="store_true",
                    help="explicit user approval for ONE ARMED smoke DSO dlopen")
    ap.add_argument("--check-only", action="store_true",
                    help="verify pinned smoke artifact offline only; never imports USB")
    a = ap.parse_args(argv)

    try:
        dso = load_verified_smoke_dso()
    except Exception as exc:
        print(f"[X] local ARMED smoke artifact gate: {exc}", file=sys.stderr)
        return 2
    if a.check_only:
        print(f"[ok] ARMED smoke DSO size={len(dso)} sha256={PIN_SHA256}; "
              "expected ARMED_RC=5 at /tmp_bt/a7r3_persist_smoke_result.txt; "
              "offline only, no camera code imported")
        return 0
    if not a.confirm:
        print(f"[X] refusing ARMED smoke dlopen without {CONFIRM_FLAG}", file=sys.stderr)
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
        print(f"[X] A7R3A offset resolution failed (fail-closed): "
              f"{type(exc).__name__}: {exc}", file=sys.stderr)
        return 2
    print(f"[+] ARMED smoke DSO size={len(dso)} sha256={PIN_SHA256}")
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
                    "SonySenser Service Terminal is not live; enable it via the existing "
                    f"approved flow first (this tool does not authenticate/enable it): {exc}"
                ) from exc
            sh = lambda cmd, timeout=15: D.shell_command(dev, cmd, timeout=timeout)
            mounts = BASE.checked_shell(sh, "/bin/busybox cat /proc/mounts", timeout=10)
            if not BASE.tmp_bt_is_tmpfs(mounts):
                raise RuntimeError(f"/tmp_bt is not a confirmed tmpfs mount; refusing: {mounts!r}")
            if not BASE.tmp_bt_is_tmpfs(
                    BASE.checked_shell(sh, "/bin/busybox cat /proc/mounts", timeout=10)):
                raise RuntimeError("/tmp_bt mount changed before injection; refusing")
            backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
            token = secrets.token_hex(4)
            res = inject_smoke_once(sh, backend, dso, D=D, RT=RT, MW=MW, SH=SH,
                                    token=token, log=print, transcript=transcript,
                                    offsets=offsets)
            result_text = res.get("smoke_result_text")
            captured = bool(res.get("smoke_result_captured"))
            print(f"[+] ARMED smoke result captured: {captured} "
                  f"(handle={res.get('handle')} rc={res.get('smoke_rc')})")
            if result_text is not None:
                print(f"[+] ---- {SMOKE_RESULT_PATH} ----")
                print(result_text)
                print("[+] ---- end smoke result ----")
            rc = 0 if (captured and res.get("smoke_rc") == EXPECTED_RC) else 1
            if rc != 0:
                print(f"[!] expected ARMED_RC={EXPECTED_RC} (NOOP_NO_VALID_SLOT) in the "
                      "smoke result; rc=1")
            print("[!] No dlclose: the DSO remains mapped in im.elf until a cold boot. "
                  "RAM-only cleanup was done inside the base injection helper.")
    except Exception as exc:
        print(f"[X] {type(exc).__name__}: {exc}", file=sys.stderr)
        rc = 1
    finally:
        if transcript or result_text is not None:
            try:
                tpath, rpath = _write_local_logs(transcript, result_text)
                print(f"[*] saved local transcript: {tpath.relative_to(ROOT).as_posix()}")
                if rpath is not None:
                    print(f"[*] saved local smoke result: {rpath.relative_to(ROOT).as_posix()}")
            except Exception as exc:
                print(f"[!] could not save local logs: {exc}", file=sys.stderr)
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
