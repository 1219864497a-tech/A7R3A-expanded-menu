#!/usr/bin/env python3
"""EMPTY-FIXTURE-ONLY host harness: one remote dlopen of the ARMED candidate DSO.

!! NOT A DEPLOYMENT TOOL.  NOT SAFE FOR THE CURRENT CAMERA SD. !!

The pinned ARMED DSO is the real ARMED loader: after the EXEC hook fires it
runs the normal policy/port path (STATE.BIN write, FL4 init_module, addon
dlopen).  EXPECTED_RC = 5 (NOOP_NO_VALID_SLOT) happens ONLY on an EMPTY test
fixture - an SD whose A7R3EXT\\PERSIST has no STATE.BIN and no SLOT_* manifests
(the 2026-12-22 smoke fixture, which only held R1_WRITE.TXT).  The current
camera SD is NOT in that state: it holds a valid SLOT_A manifest and STATE OK.
Running this harness against it after pressing EXEC would perform the FULL
STATE/FL4/dlopen path, not a no-op.  NEVER use this runner for deployment and
NEVER run it with a valid SD.

MINIMAL ONE-SHOT: after EXEC the ARMED worker sleeps a 1500 ms pure-nanosleep
no-Fsys grace and then performs exactly one a7r3p_a7r3a_try_init_once()
attempt.  It never polls/retries and has no light wait, early get_drv or
Fsys_Mount; a failed init stops immediately (in-RAM rc 18) with the exact
ACQ_FAIL_STEP snapshot in g_init_diag.  If it succeeds, ensure/boot then run
the normal policy path.
Also: this runner waits only 240 s for the marker, and a timeout here does
NOT stop the worker: cleanup is RAM-only and there is no dlclose, so the DSO
stays mapped - and a successful init can still write STATE / init_module /
dlopen later.  Do NOT treat rc != 0 as "nothing happened".

NOT APPROVED / NOT RUN.  Written offline; only its pin / --check-only helpers
were tested on the host.  Do not invoke the camera path without a fresh,
explicit user approval for this exact artifact AND a well-defined EMPTY
fixture.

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
    candidate DSO.  It patches only the base runner's fixed result filename to
    /tmp_bt/a7r3_persist_smoke_result.txt (the probe result file is never written).
  * DSO ARMED path: 1 s worker wait -> EXEC-trigger gate (no Fsys/SD access):
    poll /proc/self/maps for viewUnified2.so, verify BOTH A7R3A CertificationLogo
    slots equal their relocated stock pointers, install the in-RAM DIS/EXEC
    hooks, and wait for the EXEC hook flag.  Only after the user presses EXEC
    (flag set) does the worker do ONE a7r3p_a7r3a_try_init_once() attempt
    (no retry/light wait/early get_drv/Fsys_Mount) and, only if that one init
    selected A, continue with the existing ensure/boot/policy path using
    measured A-drive FAT=0x03 / PF='E'.  A failed one-shot init stops with
    in-RAM rc 18 (A7R3P_RES_ONESHOT_INIT_FAIL) and no marker unless /tmp_bt
    is already a verified tmpfs.  On an EMPTY fixture (no STATE.BIN, no SLOT manifests) that
    returns NOOP_NO_VALID_SLOT (5); after boot the glue writes
    "ARMED_RC=5\\n" plus EXEC_* diagnostics to the tmpfs marker WITHOUT writing
    SD/STATE, init_module or dlopen.  On a valid SD (SLOT_A/STATE OK - the
    current camera state) the same DSO goes on to write STATE, load FL4 and
    dlopen the addon; EXPECTED_RC=5 does NOT apply there.  If viewUnified2
    never maps / slots mismatch / EXEC is never pressed there is NO marker
    (in-RAM diagnostics only); a valid-SD run may then still be in progress.
  * The runner waits up to 240 s for that marker, checks ARMED_RC=5 (EMPTY
    fixture only), then finally-style cleanup limited to RAM: munmap the 64 KiB
    trampoline page and remove only this run's uploaded tmpfs helper files plus
    the fixed smoke result file.  NO dlclose: the DSO stays mapped in im.elf
    until cold boot.
  * The runner itself does not write flash, /etc, FL4/KMOD, addon markers or
    SD/STATE.  The loaded DSO CAN do the full STATE/FL4/dlopen path after EXEC
    when the SD is valid, so this is NOT a "no SD write" guarantee for that
    case.  Offline host tests cover only the EMPTY-fixture NOOP_NO_VALID_SLOT
    branch.

Run only after separate explicit user approval AND only with an empty fixture:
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
# A7R3P_RES_NOOP_NO_VALID_SLOT: ONLY for the EMPTY fixture (no STATE.BIN and no
# SLOT manifests).  NOT valid for the current camera SD (SLOT_A/STATE OK):
# after EXEC the worker would run the full STATE/FL4/dlopen path there.
EXPECTED_RC = 5
# Scope warning that must be present in build/persist-loader/port-artifacts.json.
EMPTY_FIXTURE_SCOPE = (
    "EMPTY FIXTURE ONLY: SD with no STATE.BIN and no SLOT manifests. NEVER "
    "with a valid SLOT_A/STATE OK SD (the current camera SD): after EXEC the "
    "worker would run the full STATE/FL4/dlopen path.")

# Pinned artifact (ARMED smoke build; compile-only, never executed on ARM here).
PIN_SIZE = 223436
PIN_SHA256 = "d6ed04913e9d0ef962e6e473e8a036aaa596eefb3da11aac86d3c3b1c9ff24d1"


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


BASE = _load_module("a7r3_armed_smoke_base_dso_runner", PROBE_DIR / "run_dso_probe.py")
# The ARMED worker now blocks in the EXEC-trigger gate until the user presses
# EXEC; only after that do the existing wait_init/ensure/boot steps run and the
# marker appear.  Keep a conservative 240 s window after injection (the old
# non-EXEC build needed ~120 s to its early no-op marker, while the base
# runner's default 20 x 0.25 s poll gave up after 5 s) and press EXEC within
# it.  The probe result is only a RAM marker; the runner still exits immediately
# once it appears.  Keep this override local to the smoke-runner process so the
# ordinary probe runner keeps its short timeout.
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
    scope = str(asm.get("expected_no_valid_rc_scope", ""))
    if ("EMPTY FIXTURE ONLY" not in scope or
            "NEVER with a valid SLOT_A/STATE OK SD" not in scope):
        raise RuntimeError(
            "build report lacks the EMPTY-FIXTURE-ONLY scope warning for "
            "EXPECTED_RC=5; refusing (current SD has valid SLOT_A/STATE OK)")
    if len(data) < 52 or data[:4] != b"\x7fELF" or (data[4], data[5]) != (1, 1):
        raise RuntimeError("not an ELF32 little-endian object")
    if struct.unpack_from("<HH", data, 16) != (3, 40):  # ET_DYN, EM_ARM
        raise RuntimeError("not ET_DYN/EM_ARM32")
    for tok in (b"/tmp_bt/a7r3_persist_smoke_result.txt", b"ARMED_RC=",
                b"NOOP_NO_VALID_SLOT", b"/tmp_bt/a7r3_persist_addon.so",
                b"viewUnified2.so", b"EXEC_STATE=", b"EXEC_HIT_COUNT=",
                b"MOUNT_ATTEMPTED=", b"MOUNT_AFTER_CS=",
                b"ACQ_FAIL_STEP=", b"SEL_FAIL_STEP=", b"POST_EXEC_DELAY_MS=",
                b"ACQ_LETTER=", b"SELECTED_LETTER=", b"SELECTED_PF=",
                b"SCAN_BIT_COUNT=", b"SCAN_MASK="):
        if tok not in data:
            raise RuntimeError(f"smoke DSO lacks expected marker/path {tok!r}")
    # MINIMAL ONE-SHOT: the legacy wait_init / active Fsys_Mount code is
    # host-test-only, so the ARM DSO must not carry it (no /dev/mmcb request,
    # no wait_init symbol).  A regression fails the pin gate here.
    for tok in (b"nflash", b"/dev/mem", b"/etc", b"/dev/block", b"mmcblk",
                b"/dev/mmcb", b"a7r3p_a7r3a_wait_init"):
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
        description="EMPTY-FIXTURE-ONLY A7R3A ARMED smoke harness (one remote "
                    "dlopen). EXPECTED_RC=5/NOOP_NO_VALID_SLOT applies ONLY to an "
                    "SD with NO STATE.BIN and NO SLOT manifests. NEVER run on a "
                    "valid SD (current camera: SLOT_A/STATE OK) - after EXEC it "
                    "would perform the full STATE/FL4/dlopen path.")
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
              "expected ARMED_RC=5 at /tmp_bt/a7r3_persist_smoke_result.txt ONLY "
              "for an EMPTY-FIXTURE no-STATE SD (NEVER for a valid SLOT_A/STATE "
              "OK SD: the current camera SD would run the full STATE/FL4/dlopen "
              "path after EXEC); "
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
    print("[!] EMPTY-FIXTURE-ONLY harness: EXPECTED_RC=5 is valid only when "
          "A7R3EXT\\PERSIST has NO STATE.BIN and NO SLOT manifests. The current "
          "camera SD has a valid SLOT_A/STATE OK: NEVER use this runner there - "
          "after EXEC the ARMED DSO would run the full STATE/FL4/dlopen path.")
    print("[!] Runner waits only 240 s. MINIMAL ONE-SHOT: after EXEC there is "
          "exactly one init attempt (no retry/light wait/early get_drv/"
          "Fsys_Mount); failure stops with in-RAM rc 18. A timeout here does "
          "NOT stop the worker (RAM-only cleanup, no dlclose).")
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
                      "smoke result; rc=1. That expectation is valid ONLY for an "
                      "EMPTY-fixture SD with no STATE/SLOT (the current SD is NOT "
                      "empty: valid SLOT_A/STATE OK). On a valid SD the worker "
                      "runs the full STATE/FL4/dlopen path; a timeout does not "
                      "stop it.")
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
