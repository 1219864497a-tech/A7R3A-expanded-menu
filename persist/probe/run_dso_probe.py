#!/usr/bin/env python3
"""Post-approval host runner: dlopen the minimal read-only probe DSO into im.elf.

THIS FILE DOES NOT RUN UNTIL THE USER SEPARATELY APPROVES IN-PROCESS DSO
INJECTION.  It was not executed against a camera while it was written; the
only tests that ran it used fake USB/shell modules on the host.

What it does (only after `--confirm-a7r3a-dso-probe`):

  1. Strictly verifies build/persist-loader/a7r3_fsys_probe.so against the
     pinned size/sha256, build report, current source sha256 and ELF shape.
  2. Opens the existing USB stack and accepts ONLY an already-present
     SonySenserDevice with a live Service Terminal.  It never switches from
     MSC, never rebinds a driver, and never enables/authenticates the terminal.
  3. Reads the full /proc/mounts and requires the LAST entry whose mountpoint
     field is exactly /tmp_bt to have fstype tmpfs (refuses otherwise; never
     mounts/remounts it).  Re-checks before uploads and before every rm.
  4. Reproduces the allocation/stub/remote-helper sequence of the existing
     deploy_ram.cmd_deploy remote-dlopen path (NOT cmd_deploy itself, and
     WITHOUT its marker/gate writes): remote mmap2(0x10000) via
     build_remote_svc_elf; upload build_mem_writer_elf/build_show_hex_elf;
     write build_dlopen_stub_bytes via the writer; cacheflush with
     build_remote_svc_elf; call build_remote_dlopen_elf (ptrace attach,
     redirect to the stub, dlopen(path, RTLD_NOW=2), restore registers,
     detach); read the handle at res_addr with the existing reader.
  5. DSO output channel: the DSO build (PR_DSO_FILE_OUTPUT) never writes fd 1
     (im.elf fd1 is /dev/console); it buffers, unlocks, checks /proc/mounts
     itself, then unlink + O_WRONLY|O_CREAT|O_EXCL creates/writes only the
     fixed RAM tmpfs file /tmp_bt/a7r3_fsys_probe_result.txt.  This runner
     pre-cleans that fixed file (after the tmpfs check), then after dlopen
     waits for and reads it, prints it into the transcript and saves it in
     the local log.  It also records the dlopen handle/dlerror pointer,
     /proc/<pid>/fd/1 target and DSO maps lines.  fd1 stdout is NOT relied on.
  6. finally-style cleanup limited to RAM: munmap the 64 KiB trampoline page
     with build_remote_svc_elf (syscall 91, as cmd_deploy does) and remove
     only the helper files, DSO file this run uploaded, and the fixed result
     file, all under /tmp_bt and only after another strict tmpfs check.
     There is NO dlclose: the loaded DSO stays in im.elf until cold boot.

Hard exclusions: no FL4/KMOD load, no init_module/rmmod/insmod, no mount,
no flash//etc writes, no addon markers, no cmd_deploy call, no bypass of
deploy_ram.validate_arm32_shared_elf by editing it.  Every camera shell
command goes through the small allow-list below.

Run only after separate explicit user approval:
    python -B persist/probe/run_dso_probe.py --confirm-a7r3a-dso-probe

Offline artifact check (no USB modules imported):
    python -B persist/probe/run_dso_probe.py --check-only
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
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PROBE_DIR = Path(__file__).resolve().parent
BUILD = ROOT / "build" / "persist-loader"
DSO = BUILD / "a7r3_fsys_probe.so"
REPORT = BUILD / "a7r3_fsys_probe_build.json"
SRC = PROBE_DIR / "a7r3_fsys_probe.c"
HOST = ROOT / "host"
PROBE_PYDEPS = BUILD / "probe-pydeps"      # optional local keystone-engine fallback

CONFIRM_FLAG = "--confirm-a7r3a-dso-probe"
DSO_PIN_SIZE = 20612
DSO_PIN_SHA256 = "001329eab27bebb3b3c5c3cffed6f66a790678e01cacc799714d0f4032252870"
DSO_REL = "build/persist-loader/a7r3_fsys_probe.so"
MAX_SLOT = 31
RESULT_PATH = "/tmp_bt/a7r3_fsys_probe_result.txt"
RESULT_POLL_TRIES = 20
RESULT_POLL_INTERVAL = 0.25

# Proven A7R3A fw1.00 offsets (r3a_inject.resolve() over sysroot dynsym, with
# the same values as its verified fallback).  deploy_ram's defaults 0xBC9 and
# 0xE05 are the old ILCE-7RM3 (R3) libdl offsets, 0x18 too high for A7R3A:
# calling them lands INSIDE dlopen/dlerror and caused the DL_RC_25 failure.
A7R3A_LIBDL_DLOPEN_OFF = 0x00000BB1
A7R3A_LIBDL_DLERROR_OFF = 0x00000DED
A7R3A_LIBC_SVC_OFF = 0x00024F78
A7R3A_OFFSETS = {"dlopen": A7R3A_LIBDL_DLOPEN_OFF,
                 "dlerror": A7R3A_LIBDL_DLERROR_OFF,
                 "svc": A7R3A_LIBC_SVC_OFF}


class ShellDenied(RuntimeError):
    """A camera shell command was not on the probe's tiny allow-list."""


def _validated_a7r3a_offsets(offsets) -> dict:
    """Fail closed unless all three are the proven A7R3A values."""
    try:
        got = {"dlopen": int(offsets["dlopen"]),
               "dlerror": int(offsets["dlerror"]),
               "svc": int(offsets["svc"])}
    except (KeyError, TypeError, ValueError) as exc:
        raise RuntimeError(f"invalid A7R3A offset table: {exc}") from exc
    if got != A7R3A_OFFSETS:
        raise RuntimeError(
            f"refusing non-A7R3A offsets {got!r}; expected {A7R3A_OFFSETS!r} "
            "(deploy_ram R3 defaults 0xBC9/0xE05 are WRONG for A7R3A)")
    return got


def resolve_a7r3a_offsets() -> dict:
    """Use the repository's proven A7R3A resolver: r3a_inject.resolve().

    With sysroot/libdl-2.11.2.so present it reads dynsym; without sysroot it
    returns the firmware-1.00 verified fallback.  Either way we fail closed
    unless the result is exactly dlopen=0xBB1, dlerror=0xDED, svc=0x24F78.
    No USB/camera module is touched here.
    """
    if str(HOST) not in sys.path:
        sys.path.insert(0, str(HOST))
    import r3a_inject as R  # noqa: E402  (local, offline-safe import)
    raw = R.resolve()
    try:
        got = {"dlopen": int(raw["dlopen"]),
               "dlerror": int(raw["dlerror"]),
               "svc": int(raw["svc"])}
    except (KeyError, TypeError, ValueError) as exc:
        raise RuntimeError(f"r3a_inject.resolve() returned no usable offsets: {exc}") from exc
    return _validated_a7r3a_offsets(got)


# --------------------------------------------------------------------------
# Local artifact gate (pure Python, no USB imports, no camera)
# --------------------------------------------------------------------------
def _load_builder():
    spec = importlib.util.spec_from_file_location("a7r3_probe_build_for_dso_runner",
                                                  PROBE_DIR / "build_probe.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def verify_pinned_dso(data: bytes, report: dict, current_source_sha256: str, builder) -> None:
    """Strict pin/report/source/ELF-shape gate.  Raises RuntimeError on any mismatch."""
    if len(data) != DSO_PIN_SIZE:
        raise RuntimeError(f"DSO size {len(data)} != pinned {DSO_PIN_SIZE}")
    sha = hashlib.sha256(data).hexdigest()
    if sha != DSO_PIN_SHA256:
        raise RuntimeError(f"DSO sha256 {sha} != pinned {DSO_PIN_SHA256}")
    try:
        a = report["artifacts"]["dso"]
        if a["path"] != DSO_REL:
            raise RuntimeError(f"build report dso path changed: {a['path']!r}")
        if a["size"] != DSO_PIN_SIZE or a["sha256"] != DSO_PIN_SHA256:
            raise RuntimeError("build report dso size/sha differs from the pinned values")
    except (KeyError, TypeError) as exc:
        raise RuntimeError(f"malformed build report: {exc}") from exc
    if report.get("source_sha256") != current_source_sha256:
        raise RuntimeError("probe source sha256 differs from build report; rebuild/verify first")
    # Must independently pass the strict ET_DYN/ctor/no-import shape checks.
    builder.check_probe_dso(data)


def load_verified_dso() -> bytes:
    builder = _load_builder()
    if not REPORT.is_file() or not DSO.is_file() or not SRC.is_file():
        raise RuntimeError("probe build report/DSO/source missing; run build_probe.py first")
    report = json.loads(REPORT.read_text(encoding="utf-8"))
    data = DSO.read_bytes()
    verify_pinned_dso(data, report, hashlib.sha256(SRC.read_bytes()).hexdigest(), builder)
    return data


# --------------------------------------------------------------------------
# Camera-shell allow-list (defense in depth; every command goes through it)
# --------------------------------------------------------------------------
_P = r"/tmp_bt/[A-Za-z0-9._-]+"
_PID = r"[1-9][0-9]{0,4}"
_ADDR = r"0x[0-9a-fA-F]{1,8}"
_LEN = r"[0-9]{1,3}"
_B64 = r"[A-Za-z0-9+/=]{1,4096}"

ALLOWED_SHELL_PATTERNS = (
    r"echo PING",
    r"/bin/busybox cat /proc/mounts",
    r"/bin/busybox df -k /tmp_bt 2>/dev/null \|\| true",
    r"/bin/busybox pidof im\.elf",
    rf"/bin/busybox cat /proc/{_PID}/comm 2>/dev/null \|\| true",
    rf"/bin/busybox cat /proc/{_PID}/maps",
    r"/bin/busybox cat /tmp_bt/a7r3_fsys_probe_result\.txt",
    rf"/bin/busybox readlink /proc/{_PID}/fd/1 2>/dev/null \|\| true",
    rf"if \[ -e {_P} \]; then echo EXISTS; else echo FREE; fi",
    rf"/bin/busybox rm -f {_P}(?: {_P})*; echo RM_RC_\$\?",
    # deploy_ram.upload_tmpbt() internal commands (unmodified existing helper)
    rf"if \[ -f {_P} \]; then /bin/busybox md5sum {_P}; fi",
    rf"echo {_B64} \| /bin/busybox base64 -d (?:>|>>) {_P}",
    rf"/bin/busybox md5sum {_P}",
    rf"/bin/busybox chmod 700 {_P}; echo RC_\$\?",
    # executing only our uploaded helper files / reading remote memory
    rf"{_P}; echo SVC_RC_\$\?",
    rf"{_P} {_ADDR} {_P}; echo WR_\$\?",
    rf"{_P} {_ADDR} {_LEN}",
    rf"{_P}; echo DL_RC_\$\?",
)
_ALLOWED_SHELL_RE = tuple(re.compile(p) for p in ALLOWED_SHELL_PATTERNS)


def allowed_shell_command(cmd: str) -> bool:
    return isinstance(cmd, str) and any(r.fullmatch(cmd) for r in _ALLOWED_SHELL_RE)


def checked_shell(sh, cmd: str, timeout: int = 15):
    if not allowed_shell_command(cmd):
        raise ShellDenied(f"camera shell command not in allow-list: {cmd[:200]!r}")
    return sh(cmd, timeout=timeout)


def tmp_bt_is_tmpfs(mounts_text: str) -> bool:
    """True only if the LAST /proc/mounts entry for the exact mountpoint /tmp_bt
    has fstype tmpfs.  Strict whitespace split of the real /proc/mounts format
    (device mountpoint fstype options ...); no substring/grep acceptance."""
    last = None
    for line in (mounts_text or "").splitlines():
        f = line.split()
        if len(f) >= 4 and f[1] == "/tmp_bt":
            last = f[2]
    return last == "tmpfs"


def pick_target_so(maps_text: str, csh) -> str:
    """First /tmp_bt/addon_ram[.N].so that is neither mapped nor present as a file."""
    for idx in range(1, MAX_SLOT + 1):
        cand = "/tmp_bt/addon_ram.so" if idx == 1 else f"/tmp_bt/addon_ram_{idx}.so"
        if cand in maps_text:
            continue
        out = csh(f"if [ -e {cand} ]; then echo EXISTS; else echo FREE; fi", timeout=5).strip()
        if out == "FREE":
            return cand
        if out != "EXISTS":
            raise RuntimeError(f"unexpected tmpfs existence answer for {cand}: {out!r}")
    raise RuntimeError("all /tmp_bt/addon_ram[.N].so slots are already mapped or present; refusing")


# --------------------------------------------------------------------------
# Equivalent of deploy_ram.cmd_deploy's remote-dlopen section (no markers)
# --------------------------------------------------------------------------
def inject_dso_once(sh, backend, dso_bytes: bytes, *, D, RT, MW, SH, token: str,
                    log=print, transcript: dict | None = None,
                    offsets: dict | None = None) -> dict:
    """Run the alloc/stub/ptrace-dlopen sequence once and always clean up RAM.

    `sh(cmd, timeout=...)` is the raw existing D.shell_command-style callable.
    `D`, `RT`, `MW`, `SH` are the real deploy_ram, ram_loader.build_ram_tools,
    ram_loader.build_mem_writer, ram_loader.build_show_hex modules in
    production, or fakes in the offline tests.  No FL4/addon/gate marker is
    touched.  Raises on failure after best-effort cleanup.
    """
    if transcript is None:
        transcript = {}
    if not isinstance(token, str) or not re.fullmatch(r"[0-9a-f]{8,16}", token):
        raise ValueError("token must be 8..16 lowercase hex characters")
    if offsets is None:
        offsets = resolve_a7r3a_offsets()
    offsets = _validated_a7r3a_offsets(offsets)

    def csh(cmd: str, timeout: int = 15):
        return checked_shell(sh, cmd, timeout=timeout)

    if not tmp_bt_is_tmpfs(csh("/bin/busybox cat /proc/mounts", timeout=10)):
        raise RuntimeError("/tmp_bt is not the last tmpfs mounted there; refusing all uploads")
    # Pre-clean a stale result from an earlier run: ONLY the fixed RAM tmpfs
    # file, after re-checking the strict /proc/mounts condition.
    if not tmp_bt_is_tmpfs(csh("/bin/busybox cat /proc/mounts", timeout=10)):
        raise RuntimeError("/tmp_bt mount changed before stale-result cleanup; refusing")
    out = csh(f"/bin/busybox rm -f {RESULT_PATH}; echo RM_RC_$?", timeout=15)
    transcript["result_preclear"] = out
    if "RM_RC_0" not in out:
        raise RuntimeError(f"could not remove stale result file {RESULT_PATH}: {out!r}")

    names = {k: f"/tmp_bt/a7r3dp{token}_{k}" for k in
             ("mmap", "writer", "reader", "stub", "cflush", "dlopen", "munmap")}
    for p in names.values():
        if not re.fullmatch(_P, p):
            raise RuntimeError(f"internal error: unsafe generated tmpfs path {p!r}")

    # deploy_ram.get_verified_im_pid() still treats PID 158 as the only
    # "normal" value from the R3 v3.10 reference.  On this A7R3A fw1.00 the
    # verified im.elf PID is 155 after the documented cold boot (and in the
    # successful V1.82 sessions).  Keep the strict single-pid + /proc/PID/comm
    # checks, but do not reject A7R3A's real PID.  This is the same narrow
    # A7R3A adaptation that host/r3a_inject.py uses with --force.
    pid = D.get_verified_im_pid(csh, force=True)
    transcript["pid_probe"] = f"pid={pid}"
    maps = csh(f"/bin/busybox cat /proc/{pid}/maps")
    transcript["maps_before"] = maps
    libc_base = D.parse_map_rx_base(maps, "/libc-2.11.2.so")
    libdl_base = D.parse_map_rx_base(maps, "/libdl-2.11.2.so")
    if not libc_base or not libdl_base:
        raise RuntimeError("im.elf maps lack r-xp libc-2.11.2.so or libdl-2.11.2.so")
    missing = [lib for lib in D.REQUIRED_IM_LIBS if D.parse_map_rx_base(maps, lib) is None]
    if missing:
        raise RuntimeError(f"im.elf lacks expected required libraries: {missing}")
    target_so = pick_target_so(maps, csh)
    transcript["target_so"] = target_so

    svc_addr = libc_base + offsets["svc"]
    if libdl_base + offsets["dlopen"] != libdl_base + A7R3A_LIBDL_DLOPEN_OFF or \
            libdl_base + offsets["dlerror"] != libdl_base + A7R3A_LIBDL_DLERROR_OFF or \
            svc_addr != libc_base + A7R3A_LIBC_SVC_OFF:
        raise RuntimeError("internal A7R3A offset assertion failed")
    outcome: dict = {
        "ok": False, "pid": pid, "target_so": target_so,
        "libc_base": libc_base, "libdl_base": libdl_base,
        "libc_svc_off": offsets["svc"],
        "libdl_dlopen_off": offsets["dlopen"], "libdl_dlerror_off": offsets["dlerror"],
        "dlopen_addr": None, "dlerror_addr": None, "stub_addr": None, "stack_top": None,
        "alloc_base": None, "handle": None, "dlerror_ptr": None,
        "probe_stdout_captured": False, "dso_maps_lines_after": None,
        "probe_result_captured": False, "probe_result_text": None,
        "im_stdout_target": None, "uploaded": [], "cleanup": {},
    }
    uploaded: list[str] = []
    outcome["uploaded"] = uploaded
    alloc_base = None

    try:
        for p in [target_so] + list(names.values()):
            out = csh(f"if [ -e {p} ]; then echo EXISTS; else echo FREE; fi", timeout=5).strip()
            if out != "FREE":
                raise RuntimeError(f"refusing to overwrite existing tmpfs path: {p} ({out!r})")

        uploaded.append(target_so)
        if not tmp_bt_is_tmpfs(csh("/bin/busybox cat /proc/mounts", timeout=10)):
            raise RuntimeError("/tmp_bt mount changed before upload; refusing")
        D.upload_tmpbt(backend, csh, target_so, dso_bytes, executable=True)

        # ---- exact low-level sequence from cmd_deploy's dlopen section ----
        uploaded.append(names["mmap"])
        D.upload_tmpbt(backend, csh, names["mmap"],
                       RT.build_remote_svc_elf(pid, svc_addr, 192,
                                               (0, 0x10000, 7, 0x22, 0xFFFFFFFF, 0)),
                       executable=True)
        out = csh(f"{names['mmap']}; echo SVC_RC_$?", timeout=30)
        transcript["mmap"] = out
        alloc_base = D.parse_syscall_result(out)
        if alloc_base == 0 or (alloc_base & 0xFFF) != 0 or alloc_base >= 0xBF000000:
            raise RuntimeError(f"remote mmap2 returned implausible address {alloc_base:#x}")
        outcome["alloc_base"] = alloc_base
        stack_top = alloc_base + 0xF800
        outcome["stack_top"] = stack_top
        _note(log, f"[*] remote mmap2 allocated {alloc_base:#x} (64 KiB, prot=7, flags=0x22)")

        uploaded.append(names["writer"])
        D.upload_tmpbt(backend, csh, names["writer"], MW.build_mem_writer_elf(pid=pid),
                       executable=True)
        uploaded.append(names["reader"])
        D.upload_tmpbt(backend, csh, names["reader"],
                       SH.build_show_hex_elf(source_path=f"/proc/{pid}/mem", max_bytes=256),
                       executable=True)

        stub_addr = alloc_base
        dlopen_addr = libdl_base + offsets["dlopen"]
        dlerror_addr = libdl_base + offsets["dlerror"]
        # Never use deploy_ram's stale R3 defaults here: for A7R3A the entry
        # points are libdl_base+0xBB1 / libdl_base+0xDED, not +0xBC9 / +0xE05.
        if offsets["dlopen"] != A7R3A_LIBDL_DLOPEN_OFF or \
                offsets["dlerror"] != A7R3A_LIBDL_DLERROR_OFF or \
                offsets["svc"] != A7R3A_LIBC_SVC_OFF:
            raise RuntimeError("refusing to build stub with non-A7R3A offsets")
        stub_blob, path_addr, res_addr, trap_addr = RT.build_dlopen_stub_bytes(
            stub_addr, dlopen_addr, dlerror_addr, target_so)
        outcome["stub_addr"] = stub_addr
        outcome["dlopen_addr"] = dlopen_addr
        outcome["dlerror_addr"] = dlerror_addr
        outcome["path_addr"] = path_addr
        outcome["res_addr"] = res_addr
        outcome["trap_addr"] = trap_addr
        transcript["addresses"] = (
            f"libc_base=0x{libc_base:08x}\n"
            f"libdl_base=0x{libdl_base:08x}\n"
            f"dlopen_addr=0x{dlopen_addr:08x}\n"
            f"dlerror_addr=0x{dlerror_addr:08x}\n"
            f"libc_svc_addr=0x{svc_addr:08x}\n"
            f"libc_svc_off=0x{offsets['svc']:x} "
            f"libdl_dlopen_off=0x{offsets['dlopen']:x} "
            f"libdl_dlerror_off=0x{offsets['dlerror']:x}\n"
            f"alloc_base=0x{alloc_base:08x}\n"
            f"stub_addr=0x{stub_addr:08x}\n"
            f"stack_top=0x{stack_top:08x}\n"
            f"trap_addr=0x{trap_addr:08x}\n"
            f"res_addr=0x{res_addr:08x}\n"
            f"path_addr=0x{path_addr:08x}\n"
        )
        uploaded.append(names["stub"])
        D.upload_tmpbt(backend, csh, names["stub"], stub_blob, executable=False)
        out = csh(f"{names['writer']} 0x{alloc_base:x} {names['stub']}; echo WR_$?", timeout=30)
        transcript["stub_write"] = out
        if "WR_0" not in out:
            raise RuntimeError(f"mem_writer did not confirm WR_0: {out!r}")

        uploaded.append(names["cflush"])
        D.upload_tmpbt(backend, csh, names["cflush"],
                       RT.build_remote_svc_elf(pid, svc_addr, 0xF0002,
                                               (alloc_base, alloc_base + 0x1000, 0)),
                       executable=True)
        out = csh(f"{names['cflush']}; echo SVC_RC_$?", timeout=30)
        transcript["cacheflush"] = out
        D.parse_syscall_result(out)

        # Where would the probe's raw fd1 writes go?  Read-only observation.
        try:
            outcome["im_stdout_target"] = csh(
                f"/bin/busybox readlink /proc/{pid}/fd/1 2>/dev/null || true", timeout=5).strip()
        except Exception as exc:
            outcome["im_stdout_target"] = f"<readlink failed: {exc}>"
        target_stdout = outcome["im_stdout_target"]

        uploaded.append(names["dlopen"])
        D.upload_tmpbt(backend, csh, names["dlopen"],
                       RT.build_remote_dlopen_elf(pid, stub_addr, stack_top, trap_addr),
                       executable=True)
        dl_out = csh(f"{names['dlopen']}; echo DL_RC_$?", timeout=60)
        transcript["dlopen_transcript"] = dl_out
        if "DL_RC_0" not in dl_out:
            raise RuntimeError(f"remote dlopen helper did not report DL_RC_0: {dl_out!r}")
        raw8 = D.read_mem_bytes(csh, names["reader"], res_addr, 8)
        handle, errptr = struct.unpack("<II", raw8)
        outcome["handle"] = handle
        outcome["dlerror_ptr"] = errptr
        if handle == 0:
            err_text = ""
            if errptr:
                try:
                    raw = D.read_mem_bytes(csh, names["reader"], errptr, 96)
                    err_text = raw.split(b"\0", 1)[0].decode("ascii", "replace")
                    transcript["dlerror_text"] = err_text
                except Exception as exc:
                    transcript["dlerror_text"] = f"<unreadable: {exc}>"
            raise RuntimeError(f"dlopen returned NULL (dlerror={err_text!r}); constructor did not run")

        # Constructor ran before dlopen returned.  Check evidence, without
        # over-claiming: fd1 text is only "captured" if it appears here.
        outcome["probe_stdout_captured"] = (
            "A7R3_FSYS_PROBE 1" in dl_out and "PROBE_RESULT=" in dl_out)

        # DSO output channel: the fixed /tmp_bt tmpfs result file written by
        # the constructor after unlock.  Wait briefly then read it back.
        result_text = None
        for attempt in range(RESULT_POLL_TRIES):
            ex = csh(f"if [ -e {RESULT_PATH} ]; then echo EXISTS; else echo FREE; fi",
                     timeout=5).strip()
            if ex == "EXISTS":
                result_text = csh(f"/bin/busybox cat {RESULT_PATH}", timeout=10)
                break
            if ex != "FREE":
                raise RuntimeError(f"unexpected result-file existence answer: {ex!r}")
            if attempt + 1 < RESULT_POLL_TRIES:
                time.sleep(RESULT_POLL_INTERVAL)
        outcome["probe_result_captured"] = result_text is not None
        outcome["probe_result_text"] = result_text
        if result_text is not None:
            transcript["probe_result_file"] = result_text
            _note(log, f"[+] read {RESULT_PATH} ({len(result_text)} chars)")
        else:
            _note(log, f"[!] {RESULT_PATH} was not present after {RESULT_POLL_TRIES} checks")

        maps_after = csh(f"/bin/busybox cat /proc/{pid}/maps")
        transcript["maps_after"] = maps_after
        outcome["dso_maps_lines_after"] = sum(1 for ln in maps_after.splitlines() if target_so in ln)
        outcome["ok"] = True
        _note(log, f"[+] dlopen({target_so}) handle={handle:#010x}; "
                   f"maps lines for DSO after={outcome['dso_maps_lines_after']}")
        if outcome["probe_stdout_captured"]:
            _note(log, "[+] probe stdout text WAS present in the dlopen terminal transcript")
        else:
            _note(log, "[!] probe stdout was NOT observed in the terminal transcript "
                       "(DSO writes the fixed result file instead; see probe_result_captured)")
        return outcome
    finally:
        cleanup: dict = {"errors": []}
        outcome["cleanup"] = cleanup
        # ---- cleanup 1: munmap ONLY the 64 KiB trampoline page (RAM) ------
        if alloc_base is not None:
            try:
                uploaded.append(names["munmap"])
                D.upload_tmpbt(backend, csh, names["munmap"],
                               RT.build_remote_svc_elf(pid, svc_addr, 91,
                                                       (alloc_base, 0x10000)),
                               executable=True)
                out = csh(f"{names['munmap']}; echo SVC_RC_$?", timeout=30)
                transcript["munmap"] = out
                D.parse_syscall_result(out)
                cleanup["munmap_ok"] = True
            except Exception as exc:
                cleanup["munmap_ok"] = False
                cleanup["errors"].append(f"munmap: {type(exc).__name__}: {exc}")
        # ---- cleanup 2: remove ONLY this run's uploaded tmpfs files plus
        # the single fixed result file (never anything else) ----------------
        rm_paths = list(uploaded)
        if RESULT_PATH not in rm_paths:
            rm_paths.append(RESULT_PATH)
        try:
            if not tmp_bt_is_tmpfs(csh("/bin/busybox cat /proc/mounts", timeout=10)):
                raise RuntimeError("/tmp_bt is no longer a tmpfs mount; refusing rm")
            for p in rm_paths:
                if not re.fullmatch(_P, p):
                    raise RuntimeError(f"refusing rm of non-tmpfs path {p!r}")
            cmd = "/bin/busybox rm -f " + " ".join(rm_paths) + "; echo RM_RC_$?"
            out = csh(cmd, timeout=15)
            cleanup["rm_ok"] = "RM_RC_0" in out
            cleanup["rm_output"] = out
            cleanup["rm_paths"] = rm_paths
            if not cleanup["rm_ok"]:
                cleanup["errors"].append(f"rm did not confirm RM_RC_0: {out!r}")
        except Exception as exc:
            cleanup["rm_ok"] = False
            cleanup["errors"].append(f"rm: {type(exc).__name__}: {exc}")
        cleanup["dso_remains_loaded"] = bool(outcome.get("handle"))
        cleanup["dlclose_called"] = False
        if cleanup["errors"]:
            _note(log, "[!] cleanup problems: " + "; ".join(cleanup["errors"]))
        _note(log, "[*] cleanup: trampoline munmap=" + str(cleanup.get("munmap_ok")) +
                    " tmpfs-rm=" + str(cleanup.get("rm_ok")) +
                    " (no dlclose: DSO stays mapped in im.elf until cold boot)")


def _note(log, msg: str) -> None:
    try:
        log(msg)
    except Exception:
        pass


# --------------------------------------------------------------------------
# Production entry (camera-touching only after the explicit flag)
# --------------------------------------------------------------------------
def _write_transcript(transcript: dict) -> Path:
    BUILD.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    path = BUILD / f"a7r3_dso_probe_run_{stamp}.log"
    chunks = []
    for k, v in transcript.items():
        chunks.append(f"===== {k} =====\n{v}\n")
    path.write_text("".join(chunks), encoding="utf-8", newline="\n")
    return path


def _import_camera_modules():
    for p in (str(HOST), str(PROBE_PYDEPS)):
        if p not in sys.path and (Path(p) == HOST or Path(p).is_dir()):
            sys.path.insert(0, p)
    import deploy_ram as D  # noqa: E402
    D.require_usb_runtime()
    from ram_loader import build_ram_tools as RT  # noqa: E402
    from ram_loader import build_mem_writer as MW  # noqa: E402
    from ram_loader import build_show_hex as SH  # noqa: E402
    return D, RT, MW, SH


def main() -> int:
    ap = argparse.ArgumentParser(
        description="POST-APPROVAL A7R3A probe: remote dlopen of the read-only Fsys DSO (never FL4)")
    ap.add_argument(CONFIRM_FLAG, dest="confirm", action="store_true",
                    help="explicit user approval for the in-process DSO dlopen injection")
    ap.add_argument("--check-only", action="store_true",
                    help="verify pinned local DSO/report/source only; never imports USB modules")
    a = ap.parse_args()

    try:
        dso = load_verified_dso()
    except Exception as exc:
        print(f"[X] local artifact gate: {exc}", file=sys.stderr)
        return 2
    if a.check_only:
        print(f"[ok] pinned DSO size={len(dso)} sha256={DSO_PIN_SHA256}; no camera code imported")
        return 0
    if not a.confirm:
        print(f"[X] refusing DSO injection without {CONFIRM_FLAG}", file=sys.stderr)
        return 2

    try:
        D, RT, MW, SH = _import_camera_modules()
    except Exception as exc:
        print(f"[X] host dependency import failed: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 2

    # Resolve the proven A7R3A offsets BEFORE touching USB or building a stub;
    # fail closed if the resolver ever returns anything but 0xBB1/0xDED/0x24F78.
    try:
        offsets = resolve_a7r3a_offsets()
        D.LIBDL_DLOPEN_OFF = offsets["dlopen"]
        D.LIBDL_DLERROR_OFF = offsets["dlerror"]
        D.LIBC_SVC_OFF = offsets["svc"]
    except Exception as exc:
        print(f"[X] A7R3A offset resolution failed (fail-closed): {type(exc).__name__}: {exc}",
              file=sys.stderr)
        return 2
    print(f"[+] A7R3A offsets: dlopen=0x{offsets['dlopen']:x} "
          f"dlerror=0x{offsets['dlerror']:x} svc=0x{offsets['svc']:x}")

    transcript: dict = {}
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
            # Terminal must already be live.  This tool never authenticates/enables it.
            try:
                D.shell_command(dev, "echo PING", timeout=3)
            except Exception as exc:
                raise RuntimeError(
                    "SonySenser Service Terminal is not live; enable it via the existing approved "
                    f"flow first (this tool does not authenticate/enable it): {exc}") from exc
            sh = lambda cmd, timeout=15: D.shell_command(dev, cmd, timeout=timeout)
            mounts = checked_shell(sh, "/bin/busybox cat /proc/mounts", timeout=10)
            if not tmp_bt_is_tmpfs(mounts):
                raise RuntimeError(f"/tmp_bt is not a confirmed tmpfs mount; refusing: {mounts!r}")
            backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
            token = secrets.token_hex(4)
            res = inject_dso_once(sh, backend, dso, D=D, RT=RT, MW=MW, SH=SH,
                                  token=token, log=print, transcript=transcript,
                                  offsets=offsets)
            print(f"[+] DSO probe injection completed: handle={res['handle']:#010x} "
                  f"alloc_base={res['alloc_base']:#x} target={res['target_so']}")
            print(f"[+] probe fd1 target before dlopen: {res['im_stdout_target']!r}")
            print(f"[+] probe stdout captured in dlopen transcript: {res['probe_stdout_captured']}")
            print(f"[+] probe result file captured: {res['probe_result_captured']}")
            if res.get("probe_result_text") is not None:
                print(f"[+] ---- {RESULT_PATH} ----")
                print(res["probe_result_text"])
                print("[+] ---- end result file ----")
            print(f"[+] cleanup: {res['cleanup']}")
            print("[!] No dlclose: the DSO remains mapped in im.elf until a cold boot.")
            rc = 0
    except Exception as exc:
        print(f"[X] {type(exc).__name__}: {exc}", file=sys.stderr)
        rc = 1
    finally:
        if transcript:
            try:
                log_path = _write_transcript(transcript)
                print(f"[*] saved local transcript: {log_path.relative_to(ROOT).as_posix()}")
            except Exception as exc:
                print(f"[!] could not save local transcript: {exc}", file=sys.stderr)
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
