"""Offline tests for persist/port (A7R3A device-port prototype).

NO camera, NO USB, NO flash access, NO ARM execution.  The host harness in
persist/port/a7r3a_port_hostsim.c fakes the kernel syscalls and the
libInfraFsys table; the REAL persist/port/a7r3a_port.c, persist_policy.c,
persist_format.c and sha256.c are compiled and executed on the host.

The confirmed-FAT builds below pass -DA7R3P_CONFIRMED_FAT_FS_TYPE=0x03, the
value measured read-only on the real A7R3A A drive (fs_type=0x03).  The host
fake models the measured A-drive PF letter 'E' (paths/patterns use E:\, NOT
A:\); a PF of 'A' or any other letter is rejected.  The ctx-restore gate
remains default-off, so the default build must still refuse before any I/O.

Run:  python -B -m unittest tests.test_persist_port -v
"""
from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import unittest
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PERSIST = ROOT / "persist"
PORT = PERSIST / "port"
BUILD = ROOT / "build" / "persist-loader"
HOST = BUILD / "host"
TEST_TMP = BUILD / "test-tmp-port"

_TESTS_DIR = ROOT / "tests"
if str(_TESTS_DIR) not in sys.path:
    sys.path.insert(0, str(_TESTS_DIR))
if str(PERSIST) not in sys.path:
    sys.path.insert(0, str(PERSIST))

import persist_sd_layout as layout  # noqa: E402
import test_persist_loader as loader_tests  # noqa: E402

SYNTHETIC_FAT = 0x03  # measured read-only on real A7R3A drive A (not synthetic)

PORT_SOURCES = [
    PORT / "a7r3a_port_hostsim.c",
    PORT / "a7r3a_port.c",
    PERSIST / "persist_policy.c",
    PERSIST / "persist_format.c",
    PERSIST / "sha256.c",
]
PORT_HEADERS = [
    PORT / "a7r3a_port.h",
    PERSIST / "persist_policy.h",
    PERSIST / "persist_format.h",
    PERSIST / "sha256.h",
]


# --------------------------------------------------------------------------
# Build helpers (host harness: x2; ARM: compile-only, never executed)
# --------------------------------------------------------------------------
def _zig_env():
    env = dict(os.environ)
    env["ZIG_GLOBAL_CACHE_DIR"] = str(BUILD / "port-zig-global")
    env["ZIG_LOCAL_CACHE_DIR"] = str(BUILD / "port-zig-local")
    return env


def _newer_than_sources(out: Path, sources) -> bool:
    if not out.exists():
        return True
    t = out.stat().st_mtime
    for s in sources:
        if s.stat().st_mtime > t:
            return True
    return False


_HOST_EXE = {}


def host_exe(confirmed: bool) -> Path:
    """Compile (or reuse) the host fake-kernel harness; never run ARM code.

    confirmed=True  -> -DA7R3P_CONFIRMED_FAT_FS_TYPE=0x03 (measured A-drive
                       value; matches the header default).
    confirmed=False -> compile-time override to the sentinel 0xFFFFFFFFu, used
                       only to test that the optional FAT gate still fails closed.
    There is no ctx-restore compile gate anymore: set_ctx(ctx) is called once
    and not restored, matching the verified A7R3A config.c/lut.c calling style.
    """
    key = bool(confirmed)
    if key in _HOST_EXE:
        return _HOST_EXE[key]
    zig = loader_tests._find_zig()
    if not zig:
        raise unittest.SkipTest("no zig compiler found (set ZIG_EXE)")
    HOST.mkdir(parents=True, exist_ok=True)
    name = ("a7r3a_port_hostsim_confirmed.exe" if confirmed else
            "a7r3a_port_hostsim_unconfirmed.exe")
    if os.name != "nt":
        name = name[:-4]
    out = HOST / name
    # Always (re)compile: Zig's cache makes this cheap and the harness flags
    # differ between the confirmed and unconfirmed variants.
    if True:
        cmd = [zig, "cc", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror"]
        if os.name == "nt":
            cmd += ["-target", "x86_64-windows-gnu"]
        cmd += ["-DA7R3P_PORT_HOST_TEST",
                "-DA7R3P_EARLY_GET_DRV_PROBE=1"]
        if confirmed:
            cmd += ["-DA7R3P_CONFIRMED_FAT_FS_TYPE=0x%X" % SYNTHETIC_FAT]
        else:
            cmd += ["-DA7R3P_CONFIRMED_FAT_FS_TYPE=0xFFFFFFFFu"]
        cmd += ["-I", str(PERSIST), "-I", str(PORT)]
        cmd += [str(s) for s in PORT_SOURCES]
        cmd += ["-o", str(out)]
        p = subprocess.run(cmd, capture_output=True, text=True, errors="replace",
                           env=_zig_env(), timeout=900)
        if p.returncode != 0:
            raise AssertionError("host harness compile failed:\n" +
                                 p.stdout[-4000:] + p.stderr[-4000:])
    _HOST_EXE[key] = out
    return out


def run_scenario(confirmed: bool, scenario: str, *args, timeout: int = 120) -> str:
    exe = host_exe(confirmed)
    p = subprocess.run([str(exe), scenario, *[str(a) for a in args]],
                       capture_output=True, text=True, errors="replace",
                       timeout=timeout)
    if p.returncode != 0:
        raise AssertionError("host scenario %s exited %s\nstdout:\n%s\nstderr:\n%s" %
                             (scenario, p.returncode, p.stdout[-4000:], p.stderr[-2000:]))
    return p.stdout


# --------------------------------------------------------------------------
# Tiny output parsers for the harness text protocol
# --------------------------------------------------------------------------
def _kv(parts):
    d = {}
    for t in parts:
        if "=" in t:
            k, v = t.split("=", 1)
            d[k] = v
    return d


# Lines whose first key is NOT a tag name but a plain common field.  Tagged
# lines come in two shapes:
#   RESULT read_exact rc=0 len=160 ...          (tag is a bare word)
#   RESULT write_ok rc=0 size=96 ...            (older style, tag=value)
UNTAGGED_KEYS = {
    "bad", "dlopen_base", "sleep_requested_ms", "selected", "module_loaded",
    "fat_confirmed", "setup_failed", "fl4_setup_failed", "usage",
    "pack_read_failed", "select_failed", "make_port_failed",
}


def _all_results(out: str):
    """Yield (tag_or_None, dict) for every RESULT line."""
    for line in out.splitlines():
        if not line.startswith("RESULT "):
            continue
        parts = line.split()[1:]
        if not parts:
            continue
        first = parts[0]
        if "=" in first:
            key = first.split("=", 1)[0]
            if key in UNTAGGED_KEYS:
                yield None, _kv(parts)
            else:
                yield key, _kv(parts)  # includes the tag's own value pair
        else:
            yield first, _kv(parts[1:])


def results(out: str, tag: str | None = None):
    return [d for t, d in _all_results(out) if t == tag]


def result1(out: str, tag: str):
    r = results(out, tag)
    if len(r) != 1:
        raise AssertionError("expected exactly one RESULT %s, got %r" % (tag, r))
    return r[0]


def untagged(out: str):
    d = {}
    for item in results(out, None):
        d.update(item)
    return d


def counts(out: str):
    d = {}
    for line in out.splitlines():
        if not line.startswith("COUNT "):
            continue
        for t in line.split()[1:]:
            if "=" in t:
                k, v = t.split("=", 1)
                d[k] = int(v)
    return d


def logs(out: str):
    """Every 'LOG ...' line from the section after '----LOG----'."""
    i = out.find("----LOG----")
    if i < 0:
        return []
    return [ln for ln in out[i:].splitlines()[1:] if ln.startswith("LOG ")]


def log_index(log, needle, start=0):
    for i in range(start, len(log)):
        if needle in log[i]:
            return i
    raise AssertionError("log line containing %r not found after %d:\n%s" %
                         (needle, start, "\n".join(log[:80])))


def _new_tmp(prefix="port_"):
    TEST_TMP.mkdir(parents=True, exist_ok=True)
    # tempfile.mkdtemp()'s ACL is not writable under the workspace sandbox;
    # a plain mkdir inherits the parent ACL (same trick as the existing tests).
    d = TEST_TMP / (prefix + uuid.uuid4().hex[:10])
    d.mkdir(parents=True, exist_ok=False)
    return d


def _pack(files: dict) -> bytes:
    b = bytearray()
    for name, data in files.items():
        nb = name.encode("ascii")
        b += struct.pack("<I", len(nb)) + nb
        b += struct.pack("<I", len(data)) + data
    return bytes(b)


def _unpack(data: bytes) -> dict:
    out = {}
    off = 0
    while off < len(data):
        nl = struct.unpack_from("<I", data, off)[0]
        off += 4
        name = data[off:off + nl].decode("ascii")
        off += nl
        sz = struct.unpack_from("<I", data, off)[0]
        off += 4
        out[name] = data[off:off + sz]
        off += sz
    if off != len(data):
        raise AssertionError("bad pack length")
    return out


# ==========================================================================
class GateAndNameTests(unittest.TestCase):
    """Default FAT=0x03 (measured); the optional FAT override still fails closed."""

    def test_optional_fat_override_unconfirmed_denies_everything_before_any_syscall(self):
        out = run_scenario(False, "gate")
        self.assertIn("RESULT fat_confirmed=0", out)
        gates = {int(r["fs"]): int(r["names_mask"], 16) for r in results(out, "gate")}
        self.assertEqual(len(gates), 6)
        self.assertTrue(all(v == 0 for v in gates.values()), gates)
        file_ok = {int(r["idx"]): int(r["allowed"]) for r in results(out, "file_ok")}
        self.assertEqual([file_ok[i] for i in range(8)], [1] * 8)
        self.assertTrue(all(file_ok[i] == 0 for i in range(8, 13)))
        init = result1(out, "init_rc")
        self.assertEqual(int(init["rc"]), 0)
        self.assertEqual((init["sys_open"], init["get_drv"], init["selected"]),
                         ("0", "0", "0"))
        rd = result1(out, "read_rc")
        self.assertEqual(rd["rc"], "-1")
        self.assertEqual((rd["sys_open"], rd["get_drv"]), ("0", "0"))
        c = counts(out)
        for k in ("sys_open", "sys_read", "sys_write", "sys_sleep",
                  "sys_init_module", "sys_fsync", "sys_close",
                  "get_drv", "get_mutex", "unlock", "set_ctx", "fopen_r",
                  "fopen_w", "fread", "fwrite", "pf_fsync", "pf_fclose",
                  "get_mounts", "dlopen"):
            self.assertEqual(c[k], 0, k)
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"]), ("0", "0"))

    def test_confirmed_constant_accepts_only_that_fs_value_and_mmc_names(self):
        out = run_scenario(True, "gate")
        self.assertIn("RESULT fat_confirmed=1", out)
        gates = {int(r["fs"]): int(r["names_mask"], 16) for r in results(out, "gate")}
        # names index bits: 0=/dev/mmcblk0, 1=/dev/mmcblk0p1, 3=/dev/mmcb
        self.assertEqual(SYNTHETIC_FAT, 0x03)
        self.assertEqual(gates[0x03], 0b1011)
        for fs, mask in gates.items():
            if fs != 0x03:
                self.assertEqual(mask, 0, "fs=%d must be denied" % fs)
        # explicit: TNTFS 0x10 is in the tested list and denied
        self.assertEqual(gates[0x10], 0)
        self.assertEqual(gates[0x2A], 0)
        file_ok = {int(r["idx"]): int(r["allowed"]) for r in results(out, "file_ok")}
        self.assertEqual([file_ok[i] for i in range(8)], [1] * 8)
        self.assertTrue(all(file_ok[i] == 0 for i in range(8, 13)))

    def test_source_default_fat_is_measured_003_and_pf_is_E(self):
        h = (PORT / "a7r3a_port.h").read_text(encoding="utf-8")
        self.assertRegex(h, r"#\s*define\s+A7R3P_CONFIRMED_FAT_FS_TYPE\s+0x03u")
        self.assertNotIn("A7R3P_CTX_RESTORE_CONFIRMED", h)
        self.assertNotIn("a7r3p_a7r3a_ctx_restore_confirmed", h)
        self.assertRegex(h, r"#\s*define\s+A7R3P_A7R3A_SD_PF_LETTER\s+'E'")
        self.assertIn("A7R3A A-drive read-only probe", h)
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        self.assertIn("A7R3P_CONFIRMED_FAT_FS_TYPE", c)
        # The old hard A->E PF gate is gone; R3-style fallback is used.
        self.assertNotIn("A7R3P_A7R3A_SD_PF_LETTER", c)
        self.assertRegex(c, r"if \(pf < 'A' \|\| pf > 'Z'\)\s*\n\s*pf = letter;")
        self.assertIn("a7r3p_a7r3a_fat_confirmed", c)
        self.assertNotIn("CTX_RESTORE", c)
        self.assertNotIn("saved_ctx", c)
        self.assertRegex(c, r"if\s*\(!\s*a7r3p_a7r3a_fat_confirmed\(\)\)\s*\n?\s*return 0;")
        # ctx follows the verified style: set_ctx(ctx) once, no restore call
        self.assertIn("dev->fsys.set_ctx((void *)ctxp);", c)
        self.assertNotIn("dev->fsys.set_ctx(dev->", c)

    def test_protocol_file_names_match_layout_and_are_exactly_the_eight(self):
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        m = re.search(r"static const char \*const names\[\]\s*=\s*\{(.*?)\};", c, re.S)
        self.assertIsNotNone(m)
        names = re.findall(r'"([A-Z0-9_.]+)"', m.group(1))
        expected = ["DISABLE", layout.STATE_NAME,
                    layout.MANIFEST_NAMES[0], layout.MANIFEST_NAMES[1],
                    layout.PLUGIN_NAMES[0], layout.PLUGIN_NAMES[1],
                    layout.FL4_NAMES[0], layout.FL4_NAMES[1]]
        self.assertEqual(names, expected)
        self.assertEqual(layout.STATE_NAME, "STATE.BIN")
        # slot naming from the format/design doc
        self.assertEqual(layout.MANIFEST_NAMES, {0: "SLOT_A.MF", 1: "SLOT_B.MF"})
        self.assertEqual(layout.PLUGIN_NAMES, {0: "PLUGIN_A.SO", 1: "PLUGIN_B.SO"})
        self.assertEqual(layout.FL4_NAMES, {0: "FL4_A.KO", 1: "FL4_B.KO"})


class MapsTests(unittest.TestCase):
    def test_maps_parser_finds_exact_basename_lowest_base_and_bounds(self):
        out = run_scenario(True, "maps")
        m = result1(out, "maps_rc")
        self.assertEqual(m["rc"], "1")
        self.assertEqual(int(m["fsys_base"], 16), 0x71000000)  # not the .bak or 0x72 segment
        self.assertEqual(int(m["libdl_base"], 16), 0x74000000)
        self.assertEqual(m["ranges"], "5")  # the ---p line is not readable
        r = result1(out, "readable_in")
        self.assertEqual((r["readable_in"], r["at_lo"], r["at_hi"], r["below"],
                          r["null_len0"]), ("1", "1", "1", "0", "0"))
        o = result1(out, "maps_overlong_rc")
        self.assertEqual((o["rc"], o["ranges"]), ("0", "0"))
        u = untagged(out)
        self.assertEqual(u["bad"], "0")


class SelectTests(unittest.TestCase):
    def test_only_drive_a_is_probed_even_when_other_mount_bits_are_set(self):
        out = run_scenario(True, "select")
        r = result1(out, "select_ok")
        self.assertEqual((r["rc"], r["drive_is_allowed"], r["sd_available"]),
                         ("1", "1", "1"))
        u = untagged(out)
        self.assertEqual((u["selected"], u["letter"], u["index"], u["fs"], u["name"]),
                         ("1", "A", "0", str(SYNTHETIC_FAT), "/dev/mmcblk0"))
        self.assertEqual((u["bad"], u["locks_held"], u["ctx_null"]), ("0", "0", "0"))
        c = counts(out)
        # mask has A,B,C bits set; B/C are never touched: exactly one acquire.
        # set_ctx is called once per successful acquisition and NOT restored.
        self.assertEqual((c["get_drv"], c["get_mutex"], c["unlock"], c["set_ctx"]),
                         (1, 1, 1, 1))
        self.assertEqual(c["get_mounts"], 1)
        self.assertEqual(c["fopen_r"], 0)

    def test_rejected_a_continues_to_next_valid_mmc_candidate(self):
        # 2026-12-23c drive-letter scan: A (TNTFS) is rejected after its
        # mutex is unlocked; the scan continues to B (valid /dev/mmc* FAT)
        # and selects it.  C (nflash) is never touched (get_drv == 2).
        out = run_scenario(True, "select_reject")
        r = result1(out, "select_ok")
        self.assertEqual((r["rc"], r["drive_is_allowed"], r["sd_available"]),
                         ("1", "1", "1"))
        u = untagged(out)
        self.assertEqual((u["selected"], u["letter"], u["index"], u["fs"],
                          u["name"], u["bad"], u["locks_held"], u["ctx_null"]),
                         ("1", "B", "1", str(SYNTHETIC_FAT), "/dev/mmcblk1",
                          "0", "0", "0"))
        c = counts(out)
        # A tried+rejected; B tried+selected; C untouched.
        self.assertEqual((c["get_drv"], c["get_mutex"], c["unlock"], c["set_ctx"]),
                         (2, 2, 2, 1))
        self.assertEqual(c["get_mounts"], 1)
        self.assertEqual(c["sys_init_module"], 0)
        self.assertEqual(c["dlopen"], 0)

    def test_zero_mount_mask_is_not_guessed(self):
        out = run_scenario(True, "select_empty")
        r = result1(out, "select_ok")
        self.assertEqual((r["rc"], r["selected"]), ("0", "0"))
        c = counts(out)
        self.assertEqual((c["get_drv"], c["get_mutex"], c["unlock"], c["get_mounts"]),
                         (0, 0, 0, 1))
        self.assertEqual(untagged(out)["bad"], "0")

    def test_unlock_failure_poisons_port_and_turns_missing_into_error(self):
        out = run_scenario(True, "unlockfail")
        r = result1(out, "unlockfail_read")
        self.assertEqual((r["rc"], r["poisoned"], r["second_rc"]), ("-1", "1", "-1"))
        self.assertEqual(r["get_drv_after1"], r["get_drv_after2"])  # no retry traffic
        self.assertEqual(r["bad"], "0")
        s = result1(out, "unlockfail_select")
        self.assertEqual((s["rc"], s["poisoned"], s["selected"], s["drive_is_allowed"]),
                         ("0", "1", "0", "0"))
        c = counts(out)  # last hs_setup reset counters; one selection attempt
        self.assertEqual((c["get_drv"], c["get_mutex"], c["unlock"]), (1, 1, 1))
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"]), ("0", "0"))

    def test_only_b_bit_set_selects_the_valid_mmc_on_b(self):
        # 2026-12-23c: no A bit at all; only B is set and B is a valid
        # /dev/mmc* FAT drive -> selected on B (no hardcoded A).
        out = run_scenario(True, "select_no_a")
        r = result1(out, "select_ok")
        self.assertEqual((r["rc"], r["selected"]), ("1", "1"))
        u = untagged(out)
        self.assertEqual((u["selected"], u["letter"], u["index"], u["fs"],
                          u["name"], u["bad"], u["locks_held"]),
                         ("1", "B", "1", str(SYNTHETIC_FAT), "/dev/mmcblk1",
                          "0", "0"))
        c = counts(out)
        self.assertEqual((c["get_drv"], c["get_mutex"], c["unlock"], c["get_mounts"]),
                         (1, 1, 1, 1))

    def test_pf_letter_accepts_any_A_Z_and_falls_back_to_drive_letter(self):
        # R3 rule: pf = drv+0x0a if 'A'..'Z', else the candidate drive letter.
        out = run_scenario(True, "select_pf")
        rows = {r["pf"]: r for r in results(out, "select_pf")}
        self.assertEqual(set(rows), {"E", "A", "B", "F", "?", "a"})
        for pf in ("E", "A", "B", "F"):
            x = rows[pf]
            self.assertEqual((x["ok"], x["selected"], x["get_drv"], x["get_mutex"],
                              x["unlock"], x["set_ctx"], x["letter"],
                              x["pf_letter"]),
                             ("1", "1", "1", "1", "1", "1", "A", pf), pf)
        for pf in ("?", "a"):  # invalid raw PF -> fallback to drive letter 'A'
            x = rows[pf]
            self.assertEqual((x["ok"], x["selected"], x["get_drv"], x["get_mutex"],
                              x["unlock"], x["set_ctx"], x["letter"],
                              x["pf_letter"]),
                             ("1", "1", "1", "1", "1", "1", "A", "A"), pf)
        self.assertEqual(untagged(out)["bad"], "0")

    def test_null_ctx_is_rejected_with_one_unlock(self):
        out = run_scenario(True, "select_ctxnull")
        r = result1(out, "select_ok")
        self.assertEqual((r["rc"], r["selected"]), ("0", "0"))
        c = counts(out)
        self.assertEqual((c["get_drv"], c["get_mutex"], c["unlock"]), (1, 1, 1))
        self.assertEqual((c["set_ctx"], untagged(out)["locks_held"]), (0, "0"))

    def test_get_mutex_failure_poisons_port_and_stops_all_further_fsys(self):
        out = run_scenario(True, "lockfail")
        r = result1(out, "select_ok")
        self.assertEqual((r["rc"], r["poisoned"], r["selected"]),
                         ("0", "1", "0"))
        self.assertEqual(r["read_rc"], "-1")
        self.assertEqual(r["exists_rc"], "-1")
        self.assertEqual(r["fm_after"], r["fm_before"])  # no further Fsys traffic
        u = untagged(out)
        self.assertEqual((u["bad"], u["poisoned"]), ("0", "1"))
        self.assertEqual(u["locks_held"], "1")  # unresolved lock, deliberately reported
        c = counts(out)
        self.assertEqual((c["get_drv"], c["get_mutex"], c["unlock"], c["set_ctx"]),
                         (1, 1, 0, 0))
        self.assertEqual((c["fopen_r"], c["fopen_w"], c["sys_open"]), (0, 0, 2))


class ReadTests(unittest.TestCase):
    def test_exact_length_reads_never_truncate_and_always_unlock(self):
        out = run_scenario(True, "read")
        ex = result1(out, "read_exact")
        self.assertEqual((ex["rc"], ex["len"], ex["match"]), ("0", "160", "1"))
        self.assertEqual((result1(out, "read_cap_small")["rc"],
                          result1(out, "read_cap_small")["len"]), ("-1", "0"))
        big = result1(out, "read_cap_big")
        self.assertEqual((big["rc"], big["len"], big["match"]), ("0", "160", "1"))
        miss = result1(out, "read_missing")
        self.assertEqual((miss["rc"], miss["len"]), ("-2", "0"))
        r1000 = result1(out, "read_1000")
        self.assertEqual((r1000["rc"], r1000["len"], r1000["match"]),
                         ("0", "1000", "1"))
        self.assertEqual(result1(out, "read_1000_smallcap")["rc"], "-1")
        self.assertEqual((result1(out, "read_1000_smallcap")["len"]), "0")
        self.assertEqual(result1(out, "read_disable_smallcap")["rc"], "-1")
        self.assertEqual(result1(out, "read_disable_smallcap")["len"], "0")
        self.assertEqual((result1(out, "read_cap0")["rc"],
                          result1(out, "read_cap0")["len"]), ("-1", "0"))
        bad = result1(out, "read_badname")
        self.assertEqual((bad["rc"], bad["len"], bad["fsys_delta"]), ("-1", "0", "0"))
        self.assertEqual(result1(out, "read_badname_space")["fsys_delta"], "0")
        self.assertEqual(result1(out, "exists_disable")["rc"], "1")
        self.assertEqual(result1(out, "exists_missing")["rc"], "0")
        self.assertEqual(result1(out, "exists_badname")["rc"], "-1")
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"], u["ctx_null"]), ("0", "0", "0"))
        c = counts(out)
        self.assertEqual(c["get_drv"], c["get_mutex"])
        self.assertEqual(c["get_mutex"], c["unlock"])
        # set_ctx(ctx) once per acquisition, never restored (verified call style)
        self.assertEqual(c["set_ctx"], c["get_drv"])
        self.assertEqual(c["fopen_w"], 0)       # read path never writes
        self.assertEqual(c["fwrite"], 0)
        self.assertEqual(c["pf_fsync"], 0)
        self.assertEqual(c["sys_open"] > 0, True)  # only /proc/self/maps via raw syscalls


class WriteTests(unittest.TestCase):
    def test_only_state_bin_is_writable_and_write_is_exact_durable_readback(self):
        out = run_scenario(True, "write")
        self.assertEqual(result1(out, "write_invalid_name")["rc"], "-1")
        # no Fsys acquisition for the invalid name; get_drv is from the initial select
        self.assertEqual(result1(out, "write_invalid_name")["get_drv"], "1")
        bl = result1(out, "write_bad_len")
        self.assertEqual((bl["rc"], bl["get_drv_delta"]), ("-1", "0"))
        ok = result1(out, "write_ok")
        self.assertEqual((ok["rc"], ok["size"], ok["match"]), ("0", "96", "1"))
        self.assertEqual((ok["fsync"], ok["fopen_w"], ok["fopen_r"], ok["fclose"],
                          ok["unlock_delta"]), ("1", "1", "1", "2", "1"))
        # 96 bytes in 7-byte driver chunks => 14 writes; a short write would fail
        self.assertGreaterEqual(int(ok["fwrite"]), 14)
        self.assertEqual(result1(out, "write_fsync_fail")["rc"], "-1")
        self.assertEqual(result1(out, "write_fsync_fail")["unlock_delta"], "1")
        self.assertEqual(result1(out, "write_short")["rc"], "-1")
        self.assertEqual(result1(out, "write_short")["unlock_delta"], "1")
        self.assertEqual(result1(out, "write_close_fail")["rc"], "-1")
        self.assertEqual(result1(out, "write_close_fail")["unlock_delta"], "1")
        rb = result1(out, "write_readback_mismatch")
        self.assertEqual((rb["rc"], rb["unlock_delta"], rb["corrupt_left"]),
                         ("-1", "1", "0"))
        c = counts(out)
        self.assertEqual((c["get_drv"], c["get_mutex"], c["unlock"]), (6, 6, 6))
        self.assertEqual(c["set_ctx"], c["get_drv"])  # once per acquire, no restore
        # 1 successful "w" + fsync-fail/short-write/readback-mismatch attempts;
        # the close-failure case is rejected already at the pre-write existing-
        # STATE readability check (fclose(r) != 0) and never reaches "w".
        self.assertEqual(c["fopen_w"], 4)
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"], u["ctx_null"]), ("0", "0", "0"))

    def test_state_write_sequence_is_open_w_write_fsync_close_then_readback(self):
        out = run_scenario(True, "write")
        log = logs(out)
        i_w = log_index(log, "LOG fopen STATE.BIN w")
        i_fsync = log_index(log, "LOG pf_fsync", i_w)
        i_close = log_index(log, "LOG pf_fclose w", i_fsync)
        i_read = log_index(log, "LOG fopen STATE.BIN r", i_close)
        self.assertLess(i_w, i_fsync)
        self.assertLess(i_fsync, i_close)
        self.assertLess(i_close, i_read)
        # exactly one Fsys open-for-write and three read-only opens in the port
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        self.assertEqual(len(re.findall(r'fopen\(path,\s*"w"\)', c)), 1)
        self.assertEqual(len(re.findall(r'fopen\(path,\s*"r"\)', c)), 3)  # exists, read, readback


class Fl4Tests(unittest.TestCase):
    def test_fl4_init_module_modules_whole_file_and_abi_probes(self):
        out = run_scenario(True, "fl4")
        r = result1(out, "fl4_ok")
        self.assertEqual((r["rc"], r["verified"], r["init_calls"]), ("0", "1", "1"))
        r2 = result1(out, "fl4_second")
        self.assertEqual((r2["rc"], r2["init_delta"]), ("-1", "0"))
        bad = result1(out, "fl4_badsha")
        self.assertEqual((bad["rc"], bad["init_delta"], bad["verified"]),
                         ("-1", "0", "0"))
        fi = result1(out, "fl4_init_fail")
        self.assertEqual(fi["rc"], "-1")
        self.assertEqual(fi["verified"], "0")
        self.assertEqual((fi["step"], fi["sys_rc"], fi["aux"]), ("4", "-1", "0"))
        self.assertEqual(fi["uargs_nonnull"], "1")  # Linux 3.0 strndup_user needs non-NULL uargs
        self.assertEqual(result1(out, "fl4_notlisted")["rc"], "-1")
        self.assertEqual(result1(out, "fl4_notlisted")["verified"], "0")
        # only prefix-like module names (a7r3_fl4x / a7r3_fl42 / xa7r3_fl4) listed
        pref = result1(out, "fl4_prefix_only")
        self.assertEqual((pref["rc"], pref["verified"]), ("-1", "0"))
        # /proc/modules bigger than the 64 KiB cap must fail, not prefix-scan
        big = result1(out, "fl4_modules_big")
        self.assertEqual((big["rc"], big["verified"]), ("-1", "0"))
        self.assertEqual(result1(out, "fl4_abi_wrong")["rc"], "-1")
        self.assertEqual(result1(out, "fl4_abi_wrong")["verified"], "0")
        self.assertEqual(result1(out, "fl4_stat_fail")["rc"], "-1")
        self.assertEqual(result1(out, "fl4_stat_fail")["verified"], "0")
        after = result1(out, "dlopen_after_failed_fl4")
        self.assertEqual((after["rc"], after["stage_opens"], after["dlopen"]),
                         ("-1", "0", "0"))
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"], u["ctx_null"]), ("0", "0", "0"))

    def test_fl4_good_path_order_is_init_module_then_proc_modules_then_abi(self):
        out = run_scenario(True, "fl4_good")
        self.assertEqual(result1(out, "fl4_good")["rc"], "0")
        fg = result1(out, "fl4_good")
        self.assertEqual((fg["step"], fg["sys_rc"], fg["aux"]), ("8", "0", "1"))
        self.assertEqual(fg["uargs_nonnull"], "1")
        log = logs(out)
        i_init = log_index(log, "LOG sys_init_module image_len=2048")
        i_mod = log_index(log, "LOG sys_open /proc/modules flags=0", i_init)
        i_abi = log_index(log, "LOG write FD_ABI -> 3", i_mod)
        i_stat = log_index(log, "LOG write FD_STAT -> 0", i_abi)
        self.assertLess(i_init, i_mod)
        self.assertLess(i_mod, i_abi)
        self.assertLess(i_abi, i_stat)
        # no dlopen happens before the FL4 ABI/STAT probes succeed (first run)
        self.assertTrue(all("LOG dlopen" not in ln for ln in log))
        # only raw init_module/read/write; no insmod/rmmod-like external helper
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        self.assertNotIn("rmmod", c)
        self.assertEqual(c.count("A7R3P_A7R3A_SYS_INIT_MODULE"), 1)


class DlopenTests(unittest.TestCase):
    def test_tmpfs_must_be_last_mount_and_stage_is_verified_before_dlopen(self):
        out = run_scenario(True, "dlopen")
        a = result1(out, "dl_open_empty_mounts")
        self.assertEqual((a["rc"], a["stage_opens_delta"], a["dlopen_delta"]),
                         ("-1", "0", "0"))
        b = result1(out, "dl_other_mount")
        self.assertEqual((b["rc"], b["stage_opens_delta"]), ("-1", "0"))
        c = result1(out, "dl_not_tmpfs")
        self.assertEqual((c["rc"], c["stage_opens_delta"]), ("-1", "0"))
        d = result1(out, "dl_overmounted")
        self.assertEqual((d["rc"], d["stage_opens_delta"]), ("-1", "0"))
        ok = result1(out, "dl_ok")
        self.assertEqual((ok["rc"], ok["stage_size"], ok["stage_match"], ok["dlopen_calls"]),
                         ("0", "8192", "1", "1"))
        self.assertEqual(ok["path"], "/tmp_bt/a7r3_persist_addon.so")
        self.assertEqual((ok["flags"], int(ok["base"], 16), int(ok["off"], 16)),
                         ("2", 0x7D000000, 0xBB1))
        # pre-existing stage file was unlinked and recreated; addon_off/quit
        # were removed and addon_arm was created before dlopen.
        st = result1(out, "dl_ok_state")
        self.assertEqual((st["arm"], st["off"], st["quit"], st["stage_created"]),
                         ("1", "0", "0", "1"))
        lg = result1(out, "dl_ok_log")
        self.assertEqual((lg["log_present_after"], lg["fresh"]), ("0", "1"))
        uf = result1(out, "dl_unlink_fail")
        self.assertEqual((uf["rc"], uf["dlopen_delta"], uf["arm"]), ("-1", "0", "0"))
        ee = result1(out, "dl_eexist")
        self.assertEqual((ee["rc"], ee["dlopen_delta"], ee["arm"]), ("-1", "0", "0"))
        am = result1(out, "dl_arm_missing")
        self.assertEqual((am["rc"], am["dlopen_delta"], am["arm"]), ("-1", "0", "0"))
        null = result1(out, "dl_null")
        self.assertEqual((null["rc"], null["handle"], null["dlopen_calls"]),
                         ("-1", "0", "1"))
        bad = result1(out, "dl_badsha")
        self.assertEqual((bad["rc"], bad["stage_opens_delta"], bad["dlopen_delta"]),
                         ("-1", "0", "0"))
        rb = result1(out, "dl_readback_bad")
        self.assertEqual((rb["rc"], rb["dlopen_delta"]), ("-1", "0"))
        fs = result1(out, "dl_fsync_bad")
        self.assertEqual((fs["rc"], fs["dlopen_delta"]), ("-1", "0"))
        sm = result1(out, "dl_too_small")
        self.assertEqual((sm["rc"], sm["dlopen_delta"]), ("-1", "0"))
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"], u["ctx_null"]), ("0", "0", "0"))

    def test_stage_write_is_chunked_eintr_safe_and_dlopen_comes_last(self):
        out = run_scenario(True, "dlopen_good")
        self.assertEqual(result1(out, "dlopen_good")["rc"], "0")
        log = logs(out)
        # O_WRONLY|O_CREAT|O_EXCL = 0000301 octal = 0xc1 (no O_TRUNC, no follow)
        i_unlink = log_index(log, "LOG sys_unlink /tmp_bt/a7r3_persist_addon.so")
        i_open = log_index(log, "LOG sys_open /tmp_bt/a7r3_persist_addon.so flags=c1", i_unlink)
        i_eintr = log_index(log, "LOG sys_write EINTR", i_open)
        i_fsync = log_index(log, "LOG sys_fsync fd=", i_eintr)
        i_probe = log_index(log, "LOG sys_open /tmp_bt/a7r3_persist_addon.so flags=0", i_fsync)
        i_arm = log_index(log, "LOG sys_open /tmp_bt/addon_arm flags=c1", i_probe)
        i_dlopen = log_index(log, "LOG dlopen base=7d000000 off=bb1 path=/tmp_bt/a7r3_persist_addon.so flags=2", i_arm)
        self.assertLess(i_unlink, i_open)
        self.assertLess(i_open, i_eintr)
        self.assertLess(i_eintr, i_fsync)
        self.assertLess(i_fsync, i_probe)
        self.assertLess(i_probe, i_arm)
        self.assertLess(i_arm, i_dlopen)
        # no mount("/tmp_bt"...) helper call exists: only parsing /proc/mounts
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        self.assertIsNone(re.search(r"(?<![A-Za-z0-9_])mount\s*\(", c))
        self.assertNotIn("/etc", c)
        self.assertNotIn("nflash", c)


class DirectoryExistenceTests(unittest.TestCase):
    """P0-2: fopen(NULL) is never used to decide missing vs present."""

    def test_directory_listing_errors_are_io_errors_never_missing_and_never_write(self):
        out = run_scenario(True, "dirfail")
        b = result1(out, "dir_baseline")
        self.assertEqual((b["exists_disable"], b["read_rc"], b["len"]),
                         ("0", "0", "96"))
        e = result1(out, "dir_fsfirst_error")
        self.assertEqual((e["exists"], e["read"], e["read_len"], e["write"]),
                         ("-1", "-1", "0", "-1"))
        self.assertEqual((e["fopen_w_delta"], e["fwrite_delta"]), ("0", "0"))
        # fsnext error while looking for DISABLE must not be reported as absent
        n = result1(out, "dir_fsnext_error")
        self.assertEqual((n["exists"], n["read"], n["read_len"]), ("-1", "-1", "0"))
        r = result1(out, "dir_recovered")
        self.assertEqual((r["exists_disable"], r["read_rc"], r["len"]),
                         ("0", "0", "160"))
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"], u["ctx_null"]), ("0", "0", "0"))
        self.assertEqual(counts(out)["fopen_w"], 0)

    def test_listed_but_unopenable_state_is_error_not_missing_and_write_refuses(self):
        out = run_scenario(True, "openfail")
        o = result1(out, "openfail")
        self.assertEqual((o["read_state"], o["read_len"]), ("-1", "0"))
        # absent from a completed listing => 0; listed present => 1 even when
        # pf2_fopen would return NULL (DISABLE marker content is irrelevant)
        self.assertEqual((o["exists_absent"], o["exists_present"]), ("0", "1"))
        # existing STATE present in listing but unreadable: write refuses before open("w")
        self.assertEqual((o["write_existing"], o["fopen_w_delta"]), ("-1", "0"))
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"]), ("0", "0"))


class HealthEvidenceTests(unittest.TestCase):
    def test_health_requires_addon_log_completion_abi3_no_fault_and_tmpfs(self):
        out = run_scenario(True, "health")
        h = result1(out, "health")
        self.assertEqual(h["good"], "0")
        for k in ("nofresh", "nocomplete", "fault", "abi2", "nolog", "notmpfs",
                  "nohandle", "abiprobe"):
            self.assertEqual(h[k], "-1", k)
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"], u["selected"], u["fl4"]),
                         ("0", "0", "1", "1"))

    def test_old_good_log_is_removed_and_therefore_cannot_pass_health(self):
        out = run_scenario(True, "logfresh")
        r = result1(out, "logfresh_after_dlopen")
        self.assertEqual((r["rc"], r["old_log_present"], r["fresh"]),
                         ("0", "0", "1"))
        h = result1(out, "logfresh_health")
        self.assertEqual((h["before"], h["after_new_log"]), ("-1", "0"))
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"]), ("0", "0"))


class SmokeResultTests(unittest.TestCase):
    def test_smoke_result_writer_only_on_tmpfs_and_replaces_fixed_path(self):
        out = run_scenario(True, "smokeresult")
        a = result1(out, "smokeresult_tmpfs")
        self.assertEqual((a["rc"], a["created"], a["match"]), ("0", "1", "1"))
        b = result1(out, "smokeresult_nontmpfs")
        self.assertEqual((b["rc"], b["created"]), ("-1", "1"))
        c = result1(out, "smokeresult_replace")
        self.assertEqual((c["rc"], c["created"], c["match"]), ("0", "1", "1"))
        d = result1(out, "smokeresult_detail")
        self.assertEqual((d["rc"], d["created"], d["match"]), ("0", "1", "1"))
        e = result1(out, "smokeresult_tmpfs_detail")
        self.assertEqual((e["rc"], e["created"], e["match"]), ("0", "1", "1"))
        # Marker buffer enlarged 512 -> 1024 -> 2048: every field at maximum
        # decimal width (the old 512-byte buffer would have overflowed) is
        # written byte-exactly, including the appended EXEC + MOUNT +
        # ACQUIRE-SNAPSHOT / POST-EXEC-DELAY blocks.
        f = result1(out, "smokeresult_maxfields")
        self.assertEqual((f["rc"], f["created"]), ("0", "1"))
        self.assertEqual(int(f["size"]), 1241)  # fits the 2048-byte buf
        hexline = [ln for ln in out.splitlines() if ln.startswith("SMOKEHEX ")]
        self.assertEqual(len(hexline), 1)
        got = bytes.fromhex(hexline[0].split(" ", 1)[1]).decode("ascii")
        maxv = "2147483647"
        minv = "-2147483648"
        expected = "".join(x + "\n" for x in (
            "ARMED_RC=" + maxv,
            "FL4_STEP=" + maxv, "FL4_RC=" + minv, "FL4_AUX=" + maxv,
            "TMPFS_STEP=" + maxv, "TMPFS_RC=" + minv,
            "INIT_ATTEMPTS=" + maxv, "INIT_ROUNDS=" + maxv,
            "INIT_LIGHT_CHECKS=" + maxv, "EARLY_GET_DRV_ATTEMPTS=" + maxv,
            "EARLY_GET_DRV_OK=" + maxv, "EARLY_GET_DRV_CS=" + maxv,
            "INIT_START_CS=" + maxv, "INIT_READY_CS=" + maxv,
            "INIT_MS=" + maxv, "TOTAL_MS=" + maxv,
            "EXEC_STATE=" + maxv, "EXEC_ROUNDS=" + maxv,
            "EXEC_PATCH_CS=" + maxv, "EXEC_HIT_CS=" + maxv,
            "EXEC_HIT=" + maxv, "EXEC_HIT_COUNT=7",
            "EXEC_WAIT_MS=" + maxv,
            "MOUNT_ATTEMPTED=" + maxv, "MOUNT_BEFORE=" + maxv,
            "MOUNT_RC=" + minv, "MOUNT_LETTER=" + maxv,
            "MOUNT_AFTER=" + maxv, "MOUNT_AFTER_CS=" + maxv,
            "FIRST_FAIL_DETAIL=" + maxv, "FIRST_LIGHT_MODE=" + maxv,
            "LIGHT_MODE1_ROUNDS=" + maxv, "LIGHT_MODE2_ROUNDS=" + maxv,
            "ACQ_FAIL_STEP=" + maxv, "SEL_FAIL_STEP=" + maxv,
            "ACQ_GET_DRV_RC=" + minv, "ACQ_DRV_PTR=" + maxv,
            "ACQ_MUTEX_ID=" + minv, "ACQ_FS_TYPE=" + maxv,
            "ACQ_PF=" + maxv, "ACQ_NAME_LEN=" + maxv,
            "ACQ_STATE_WORD=" + maxv, "ACQ_CTX_PTR=" + maxv,
            "ACQ_LOCK_POISONED=" + maxv, "POST_EXEC_DELAY_MS=" + maxv,
            "POST_EXEC_DELAY_RC=" + minv,
            "ACQ_LETTER=" + maxv, "SELECTED_LETTER=" + maxv,
            "SELECTED_PF=" + maxv, "SCAN_BIT_COUNT=" + maxv,
            "SCAN_MASK=" + maxv,
        ))
        self.assertEqual(got, expected)
        self.assertGreater(len(got), 512)  # genuinely needs the enlarged buffer


class ExecTriggerHostTests(unittest.TestCase):
    """Host fake harness, real a7r3a_port.c code: A7R3A viewUnified2 trigger.

    The fake viewUnified2 mapping is placed so the A7R3A slot VAs land on a
    host-side fake vtable; the classifier/patcher/wait loop under test are the
    exact functions linked into the ARM ARMED DSO.  Nothing here is executed
    on ARM/camera.
    """

    @classmethod
    def setUpClass(cls):
        cls.out = run_scenario(True, "exectrigger")

    def test_exec_diag_and_marker_detail_layouts_are_appended(self):
        a = result1(self.out, "exec_layout")
        self.assertEqual(
            tuple(int(a[k]) for k in ("size", "state", "rounds", "patch_cs",
                                      "hit_cs", "hit", "hit_count", "wait_ms",
                                      "last_rc")),
            (32, 0, 4, 8, 12, 16, 20, 24, 28))
        b = result1(self.out, "exec_detail_layout")
        self.assertEqual(
            tuple(int(b[k]) for k in ("exec_state", "exec_rounds",
                                      "exec_patch_cs", "exec_hit_cs",
                                      "exec_hit", "exec_hit_count",
                                      "exec_wait_ms")),
            (60, 64, 68, 72, 76, 80, 84))
        self.assertEqual(int(b["size"]), 200)
        c = result1(self.out, "mount_detail_layout")
        self.assertEqual(
            tuple(int(c[k]) for k in ("size", "mount_attempted", "mount_before",
                                      "mount_rc", "mount_letter", "mount_after",
                                      "mount_after_cs")),
            (200, 88, 92, 96, 100, 104, 108))
        d = result1(self.out, "init_diag_mount_layout")
        self.assertEqual(
            tuple(int(d[k]) for k in ("size", "mount_attempted", "mount_before",
                                      "mount_rc", "mount_letter", "mount_after",
                                      "mount_after_cs")),
            (160, 48, 52, 56, 60, 64, 68))
        e = result1(self.out, "first_fail_layout")
        self.assertEqual(
            tuple(int(e[k]) for k in ("smoke_size", "smoke_first_fail",
                                      "smoke_first_mode", "smoke_m1",
                                      "smoke_m2", "init_size", "init_first_fail",
                                      "init_first_mode", "init_m1", "init_m2")),
            (200, 112, 116, 120, 124, 160, 72, 76, 80, 84))

    def test_pure_classifier_stock_match_wait_refuse_unwritable(self):
        r = result1(self.out, "exec_classify")
        self.assertEqual(
            tuple(int(r[k]) for k in ("ok", "raw", "half1", "half2", "ref1",
                                      "ref2", "ref3", "unw1", "unw2",
                                      "wrongbase")),
            (0, 1, 1, 1, -2, -2, -2, -1, -1, -2))

    def test_injected_buffer_patch_only_on_exact_stock_and_preserves_hook_bits(self):
        ok = result1(self.out, "exec_patch_ok")
        self.assertEqual((ok["rc"], ok["dis"], ok["ex"], ok["lowbits"]),
                         ("0", "11111111", "22222223", "1"))
        raw = result1(self.out, "exec_patch_raw")
        self.assertEqual((raw["rc"], raw["dis"], raw["ex"]),
                         ("1", "004372ed", "004372e1"))
        half = result1(self.out, "exec_patch_half")
        self.assertEqual(half["rc"], "1")
        self.assertEqual(half["ex"], "004372e1")
        self.assertNotEqual(half["dis"], "11111111")   # no partial hook write
        ref = result1(self.out, "exec_patch_refuse")
        self.assertEqual(ref["rc"], "-2")
        self.assertEqual(ref["dis"], "deadbeef")       # untouched
        self.assertNotEqual(ref["ex"], "22222223")
        unw = result1(self.out, "exec_patch_unwritable")
        self.assertEqual(unw["rc"], "-1")
        self.assertNotEqual(unw["dis"], "11111111")
        self.assertNotEqual(unw["ex"], "22222223")

    def test_wait_refuses_unexpected_slot_values_without_fsys(self):
        r = result1(self.out, "exec_refuse")
        self.assertEqual((r["rc"], r["state"], r["rounds"], r["patch_cs"],
                          r["hit_cs"], r["hit"], r["hit_count"], r["last_rc"]),
                         ("0", "5", "1", "0", "0", "0", "0", "-2"))
        self.assertEqual((r["dis"], r["ex"]), ("11111111", "22222223"))

    def test_wait_times_out_when_viewunified2_never_maps(self):
        r = result1(self.out, "exec_timeout")
        self.assertEqual((r["rc"], r["state"], r["rounds"], r["patch_cs"],
                          r["hit_cs"], r["hit"], r["last_rc"]),
                         ("0", "6", "3", "0", "0", "0", "0"))

    def test_wait_refuses_read_only_mapping_before_any_write(self):
        r = result1(self.out, "exec_unwritable_wait")
        self.assertEqual((r["rc"], r["state"], r["rounds"], r["last_rc"],
                          r["patch_cs"]),
                         ("0", "5", "1", "-1", "0"))
        self.assertNotIn(r["dis"], ("11111111",))
        self.assertNotIn(r["ex"], ("22222223",))

    def test_wait_does_not_deref_mapped_but_unreadable_slot_ranges(self):
        # P1 regression: viewUnified2 base is mapped but the RW segment/slots
        # are absent from the same maps snapshot.  The fake base puts the slot
        # VAs at non-canonical x86-64 addresses, so any dereference would fault
        # and the subprocess/scenario would die.  It must instead keep a
        # bounded WAIT_MAP and end in TIMEOUT with no patch attempt.
        r = result1(self.out, "exec_no_readable")
        self.assertEqual(
            (r["rc"], r["state"], r["rounds"], r["patch_cs"], r["hit_cs"],
             r["hit"], r["last_rc"], r["vu2_mapped"]),
            ("0", "6", "3", "0", "0", "0", "0", "1"))

    def test_nanosleep_failure_after_patch_fails_closed_without_busy_loop(self):
        # P2 regression: the sleep right after PATCH fails (non-EINTR).  The
        # loop must stop after exactly one failed nanosleep with state
        # SLEEP_FAIL and last_rc=-4; hooks were installed but the worker
        # returns 0, so no Fsys/SD/boot action happens.
        r = result1(self.out, "exec_sleep_fail")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "state", "rounds", "patch_cs",
                                 "hit_cs", "hit", "hit_count", "wait_ms",
                                 "last_rc", "patched_words")),
            ("0", "7", "1", "100000", "0", "0", "0", "0", "-4", "1"))
        self.assertEqual(r["sleep"], "1")

    def test_full_wait_raw_then_relocated_patch_then_exec_hit(self):
        r = result1(self.out, "exec_full")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "state", "rounds", "patch_cs",
                                 "hit_cs", "hit", "hit_count", "wait_ms",
                                 "last_rc", "seen_patched", "dis_rc",
                                 "exec_rc1", "exec_rc2", "vu2_ok")),
            ("1", "4", "4", "100120", "100250", "1", "2", "2500", "0", "1",
             "0", "1", "1", "1"))
        again = result1(self.out, "exec_hook_again")
        self.assertEqual((again["rc"], again["dis_rc"]), ("1", "0"))

    def test_no_fsys_sd_fl4_dlopen_or_sleep_before_hit_in_wait(self):
        c = counts(self.out)
        for k in ("get_drv", "get_mutex", "unlock", "set_ctx", "fopen_r",
                  "fopen_w", "fread", "fwrite", "pf_fsync", "pf_fclose",
                  "get_mounts", "dlopen", "dlopen_null", "sys_init_module",
                  "sys_write", "sys_write_stage", "sys_write_abi", "sys_fsync",
                  "sys_unlink", "fsfirst", "fsnext"):
            self.assertEqual(c[k], 0, k)
        side = result1(self.out, "exec_side_effects")
        self.assertEqual((side["mount"], side["lstat"], side["sleep"],
                          side["initmod"], side["dlopen"]),
                         ("0", "0", "0", "0", "0"))
        self.assertGreaterEqual(int(side["open"]), 1)  # /proc reads only
        u = untagged(self.out)
        self.assertEqual((u["bad"], u["locks_held"]), ("0", "0"))


class EnsureTmpfsTests(unittest.TestCase):
    def test_ensure_tmpfs_self_mount_matrix(self):
        out = run_scenario(True, "ensuretmb")
        a = result1(out, "ensure_already")
        self.assertEqual((a["rc"], a["step"], a["sys_rc"], a["mounts"],
                          a["lstats"]), ("1", "2", "0", "0", "0"))
        m = result1(out, "ensure_mounted")
        self.assertEqual((m["rc"], m["step"], m["sys_rc"], m["mounts"],
                          m["lstats"], m["tmpfs_seen"]),
                         ("1", "6", "0", "1", "1", "1"))
        n = result1(out, "ensure_nodir")
        self.assertEqual((n["rc"], n["step"], n["sys_rc"], n["mounts"],
                          n["lstats"]), ("0", "3", "-2", "0", "1"))
        f = result1(out, "ensure_notdir")
        self.assertEqual((f["rc"], f["step"], f["sys_rc"], f["mounts"],
                          f["lstats"]), ("0", "3", "33188", "0", "1"))
        o = result1(out, "ensure_othermount")
        self.assertEqual((o["rc"], o["step"], o["sys_rc"], o["mounts"],
                          o["lstats"]), ("0", "1", "2", "0", "0"))
        e = result1(out, "ensure_mountfail")
        self.assertEqual((e["rc"], e["step"], e["sys_rc"], e["mounts"],
                          e["lstats"]), ("0", "4", "-1", "1", "1"))
        v = result1(out, "ensure_verifyfail")
        self.assertEqual((v["rc"], v["step"], v["sys_rc"], v["mounts"],
                          v["lstats"]), ("0", "5", "0", "1", "1"))
        b = result1(out, "ensure_boot_gate")
        self.assertEqual((b["ensure"], b["step"], b["fopen_w"],
                          b["sys_init_module"], b["selected"]),
                         ("0", "3", "0", "0", "1"))
        c = counts(out)
        self.assertEqual((c["sys_init_module"], c["fopen_w"], c["fwrite"],
                          c["pf_fsync"], c["sys_write_stage"]),
                         (0, 0, 0, 0, 0))
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"]), ("0", "0"))
        self.assertEqual(untagged(out)["bad"], "0")


class WaitInitTests(unittest.TestCase):
    """LEGACY host-only readiness polling (wait_init).  Compiled only in the
    host simulator; the ARMED device path uses OneShotInitTests instead."""

    def test_readiness_waits_for_libs_and_retries_init_without_side_effects(self):
        out = run_scenario(True, "waitinit")
        a = result1(out, "waitinit_recover")
        self.assertEqual((a["rc"], a["selected"], a["attempts"], a["rounds"],
                          a["stage"], a["flags"], a["mounts"], a["fopen_w"],
                          a["initmod"], a["detail"], a["start_cs"],
                          a["ready_cs"], a["init_ms"], a["light"],
                          a["early_attempts"], a["early_ok"], a["early_cs"]),
                         ("1", "1", "1", "3", "0", "3", "0", "0", "0", "0",
                          "100000", "101234", "12340", "0", "0", "0", "0"))
        b = result1(out, "waitinit_timeout")
        self.assertEqual((b["rc"], b["selected"], b["attempts"], b["rounds"],
                          b["stage"], b["flags"], b["mounts"], b["fopen_w"],
                          b["initmod"], b["detail"], b["start_cs"],
                          b["ready_cs"], b["init_ms"], b["light"],
                          b["early_attempts"], b["early_ok"], b["early_cs"]),
                         ("0", "0", "0", "3", "2", "0", "0", "0", "0", "0",
                          "200000", "0", "1500", "0", "0", "0", "0"))
        # detail 10 with the drive present and mask hook making A appear:
        # experimental early get_drv("A:\\") succeeds in the first light round
        # without a second full init; detail 10 stays recorded.
        c = result1(out, "waitinit_initretry")
        self.assertEqual((c["rc"], c["selected"], c["attempts"], c["rounds"],
                          c["stage"], c["flags"], c["mounts"], c["fopen_w"],
                          c["initmod"], c["detail"], c["start_cs"],
                          c["ready_cs"], c["init_ms"], c["light"],
                          c["early_attempts"], c["early_ok"], c["early_cs"]),
                         ("1", "1", "1", "2", "0", "3", "0", "0", "0", "10",
                          "300000", "300550", "5500", "1", "1", "1", "300550"))
        # persistent mask 0 and its get_drv also fails (fake enforces mask):
        # first full init fails detail 10, light round tries early get_drv
        # once (fails), get_mount_drives still 0, then timeout; attempts 1.
        d = result1(out, "waitinit_initerrors")
        self.assertEqual((d["rc"], d["selected"], d["attempts"], d["rounds"],
                          d["stage"], d["flags"], d["mounts"], d["fopen_w"],
                          d["initmod"], d["detail"], d["start_cs"],
                          d["ready_cs"], d["init_ms"], d["light"],
                          d["early_attempts"], d["early_ok"], d["early_cs"]),
                         ("0", "0", "1", "2", "4", "3", "0", "0", "0", "10",
                          "400000", "0", "0", "1", "1", "0", "0"))
        # detail 11 (get_drv absent): light path retries only select_drive;
        # the hook makes the drive present, so attempts stays 1 and detail 11
        # is preserved after success.
        e = result1(out, "waitinit_selretry")
        self.assertEqual((e["rc"], e["selected"], e["attempts"], e["rounds"],
                          e["stage"], e["flags"], e["mounts"], e["fopen_w"],
                          e["initmod"], e["detail"], e["start_cs"],
                          e["ready_cs"], e["init_ms"], e["light"],
                          e["early_attempts"], e["early_ok"], e["early_cs"],
                          e["mount_attempted"], e["mount_before"],
                          e["mount_rc"], e["mount_letter"], e["mount_after"],
                          e["mount_after_cs"], e["mount_calls"],
                          e["first_fail_detail"], e["first_light_mode"],
                          e["mode1_rounds"], e["mode2_rounds"]),
                         ("1", "1", "1", "2", "0", "3", "0", "0", "0", "11",
                          "500000", "500500", "5000", "1", "0", "0", "0",
                          "0", "0", "0", "0", "0", "0", "0",
                          "11", "2", "0", "1"))
        # Experimental bypass: get_mount_drives stays 0 (no A bit), but
        # direct get_drv("A:\\") succeeds; full mmc/fs03/PF E/set_ctx checks
        # run through port_acquire and the mutex is released (locks_held=0).
        f = result1(out, "waitinit_earlygetdrv")
        self.assertEqual((f["rc"], f["selected"], f["attempts"], f["rounds"],
                          f["stage"], f["flags"], f["mounts"], f["fopen_w"],
                          f["initmod"], f["detail"], f["start_cs"],
                          f["ready_cs"], f["init_ms"], f["light"],
                          f["early_attempts"], f["early_ok"], f["early_cs"]),
                         ("1", "1", "1", "2", "0", "3", "0", "0", "0", "10",
                          "600000", "600000", "0", "1", "1", "1", "600000"))
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"]), ("0", "0"))


class WaitInitMountTests(unittest.TestCase):
    """LEGACY host-only active Fsys_Mount experiment in the detail-10 light
    wait.  Superseded on the device path by the one-shot init (no mount).

    Host fake Fsys_Mount records its arguments and only makes the A bit appear
    when a scenario asks for a successful mount; the real wait_init code path
    (init -> detail10 -> light wait -> optional one mount -> full init) runs.
    """

    @classmethod
    def setUpClass(cls):
        cls.out = run_scenario(True, "waitinit_mount")

    def test_mount_success_wakes_a_then_existing_full_init_succeeds(self):
        r = result1(self.out, "mount_success")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "early_attempts", "early_ok",
                                 "detail", "stage", "mount_attempted",
                                 "mount_before", "mount_rc", "mount_letter",
                                 "mount_after", "mount_after_cs", "mount_calls",
                                 "mount_path", "mount_flags", "mount_bootinfo",
                                 "initmod", "fopen_w", "dlopen", "bad", "locks")),
            ("1", "1", "2", "2", "0", "0", "0", "10", "0", "1", "0", "0",
             "65", "1", "200000", "1", "/dev/mmcb", "41000100", "0", "0",
             "0", "0", "0", "0"))

    def test_mount_success_marker_block_is_emitted_after_existing_fields(self):
        m = result1(self.out, "mount_marker")
        self.assertEqual((m["rc"], m["created"], m["size"]),
                         ("0", "1", "107"))
        hexline = [ln for ln in self.out.splitlines()
                   if ln.startswith("SMOKEHEX ")]
        self.assertEqual(len(hexline), 1)
        got = bytes.fromhex(hexline[0].split(" ", 1)[1]).decode("ascii")
        self.assertEqual(
            got,
            "ARMED_RC=0\n"
            "MOUNT_ATTEMPTED=1\nMOUNT_BEFORE=0\nMOUNT_RC=0\n"
            "MOUNT_LETTER=65\nMOUNT_AFTER=1\nMOUNT_AFTER_CS=200000\n")

    def test_first_fail_detail_first_light_mode_and_mode_round_diagnostics(self):
        def vals(tag):
            d = result1(self.out, tag)
            return (d["first_fail_detail"], d["first_light_mode"],
                    d["mode1_rounds"], d["mode2_rounds"])

        # mount succeeds at the initial detail-10 full-init failure: no light
        # mode is ever entered (mode counters stay 0).
        self.assertEqual(vals("mount_success_diag"), ("10", "0", "0", "0"))
        self.assertEqual(vals("mount_error_diag"), ("10", "1", "2", "0"))
        self.assertEqual(vals("mount_fallback_diag"), ("10", "1", "1", "0"))
        self.assertEqual(vals("mount_not_needed_diag"), ("0", "0", "0", "0"))
        self.assertEqual(vals("mount_no_effect_diag"), ("10", "1", "2", "0"))

    def test_mount_error_with_mask0_is_bounded_exactly_one_call_and_no_success(self):
        r = result1(self.out, "mount_error")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "early_attempts", "detail", "stage",
                                 "mount_attempted", "mount_before", "mount_rc",
                                 "mount_letter", "mount_after", "mount_after_cs",
                                 "mount_calls", "mount_path", "mount_flags",
                                 "initmod", "fopen_w", "dlopen", "sys_mount",
                                 "bad", "locks")),
            ("0", "0", "1", "3", "2", "1", "10", "4", "1", "0", "-5", "0",
             "0", "210000", "1", "/dev/mmcb", "41000100", "0", "0", "0",
             "0", "0", "0"))

    def test_mount_error_still_falls_back_to_early_getdrv_when_it_would_succeed(self):
        # Ordering fix: mount is tried FIRST; when it fails (rc -5, mask stays 0)
        # the pre-existing early get_drv fallback must still run afterwards and
        # succeed (fake ignores the missing mask bit), exactly as before.
        r = result1(self.out, "mount_error_early_fallback")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "early_attempts", "early_ok",
                                 "early_cs", "detail", "stage",
                                 "mount_attempted", "mount_before", "mount_rc",
                                 "mount_letter", "mount_after", "mount_after_cs",
                                 "mount_calls", "initmod", "fopen_w",
                                 "dlopen", "bad", "locks")),
            ("1", "1", "1", "2", "1", "1", "1", "240000", "10", "0",
             "1", "0", "-5", "0", "0", "240000", "1", "0", "0", "0", "0", "0"))

    def test_mode2_detail10_transition_calls_mount_immediately_once(self):
        # Review reachability: first full init fails detail11 while A is in the
        # mask, so the helper's fresh-mask gate skips the mount and leaves the
        # one-shot unused.  light_mode2's select_drive retry then fails
        # detail10 right after the mask loses A; the mount must be called
        # immediately at that transition (not left to the next round), its
        # success wakes A, and the next round's full init succeeds.  Exactly
        # one mount call (no double call, no detail11 mask-A mount).
        r = result1(self.out, "mount_mode2_detail10")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "early_attempts", "early_ok",
                                 "early_cs", "detail", "stage",
                                 "mount_attempted", "mount_before", "mount_rc",
                                 "mount_letter", "mount_after", "mount_after_cs",
                                 "mount_calls", "mount_path", "mount_flags",
                                 "initmod", "fopen_w", "dlopen", "sys_mount",
                                 "bad", "locks")),
            ("1", "1", "2", "3", "1", "0", "0", "0", "10", "0",
             "1", "0", "0", "65", "1", "270000", "1", "/dev/mmcb",
             "41000100", "0", "0", "0", "0", "0", "0"))
        d = result1(self.out, "mount_mode2_detail10_diag")
        self.assertEqual((d["first_fail_detail"], d["first_light_mode"],
                          d["mode1_rounds"], d["mode2_rounds"]),
                         ("11", "2", "0", "1"))

    def test_no_mount_call_when_a_bit_already_present(self):
        r = result1(self.out, "mount_not_needed")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "mount_attempted", "mount_before",
                                 "mount_rc", "mount_after", "mount_after_cs",
                                 "mount_calls", "bad", "locks")),
            ("1", "1", "1", "1", "0", "0", "0", "0", "0", "0", "0", "0", "0"))

    def test_mount_rc0_but_mask_stays0_is_not_retried_or_treated_as_success(self):
        r = result1(self.out, "mount_no_effect")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "early_attempts", "stage",
                                 "mount_attempted", "mount_before", "mount_rc",
                                 "mount_letter", "mount_after", "mount_after_cs",
                                 "mount_calls", "initmod", "fopen_w", "dlopen",
                                 "sys_mount", "bad", "locks")),
            ("0", "0", "1", "3", "2", "1", "4", "1", "0", "0", "65", "0",
             "230000", "1", "0", "0", "0", "0", "0", "0"))
        c = counts(self.out)  # last hs_setup() in the scenario is this case
        self.assertEqual(c["fsys_mount"], 1)
        self.assertEqual((c["get_drv"], c["get_mounts"]), (1, 7))
        for k in ("get_mutex", "unlock", "set_ctx", "fopen_r", "fopen_w",
                  "fread", "fwrite", "pf_fsync", "pf_fclose",
                  "sys_init_module", "dlopen", "sys_write", "sys_write_stage",
                  "sys_write_abi", "sys_fsync", "sys_unlink", "fsfirst",
                  "fsnext"):
            self.assertEqual(c[k], 0, k)


class OneShotInitTests(unittest.TestCase):
    """Minimal ARMED device init: a7r3p_a7r3a_try_init_once().

    Real port.c + fake Fsys.  Exactly ONE a7r3p_a7r3a_init attempt: no retry,
    no light mode, no early get_drv, no Fsys_Mount and no sleep.  On failure
    the glue stops (rc 18); on success it continues ensure/make_port/boot.
    """

    @classmethod
    def setUpClass(cls):
        cls.fail_out = run_scenario(True, "oneshot")

    def test_diag_layout_offsets_old_fields_unchanged_new_fields_appended(self):
        r = result1(self.fail_out, "oneshot_layout")
        self.assertEqual(
            tuple(r[k] for k in ("init_size", "off_attempts", "off_rounds",
                                 "off_light", "off_stage", "off_flags",
                                 "off_start", "off_ready", "off_ms",
                                 "off_detail", "off_first_detail",
                                 "off_first_mode", "off_mount",
                                 "smoke_size", "smoke_mount")),
            ("160", "0", "4", "32", "8", "12", "16", "20", "24", "28",
             "72", "76", "48", "200", "88"))
        # appended acquire-snapshot + delay fields (init_diag 88 -> 140,
        # smoke_detail 128 -> 180; existing offsets above unchanged).
        # 2026-12-23c appends the scan fields: init_diag 140 -> 160,
        # smoke_detail 180 -> 200.
        self.assertEqual(
            tuple(r[k] for k in ("off_sel_step", "off_acq_fail",
                                 "off_acq_get_drv_rc", "off_acq_drv_ptr",
                                 "off_acq_mutex_id", "off_acq_fs_type",
                                 "off_acq_pf", "off_acq_name_len",
                                 "off_acq_state_word", "off_acq_ctx_ptr",
                                 "off_acq_lock_poisoned", "off_delay_ms",
                                 "off_delay_rc")),
            ("88", "92", "96", "100", "104", "108", "112", "116", "120",
             "124", "128", "132", "136"))
        self.assertEqual(
            tuple(r[k] for k in ("smoke_sel", "smoke_acq", "smoke_mutex",
                                 "smoke_state", "smoke_ctx", "smoke_delay_ms")),
            ("128", "132", "144", "160", "164", "172"))
        self.assertEqual(
            tuple(r[k] for k in ("off_acq_letter", "off_selected_letter",
                                 "off_selected_pf", "off_scan_bit_count",
                                 "off_scan_mask")),
            ("140", "144", "148", "152", "156"))
        self.assertEqual(
            tuple(r[k] for k in ("smoke_selected_letter", "smoke_selected_pf",
                                 "smoke_scan_bit_count", "smoke_scan_mask")),
            ("184", "188", "192", "196"))

    def test_fail_mask_zero_does_exactly_one_init_then_stops(self):
        # F1: get_mount_drives() mask == 0.  The fake early get_drv ignores
        # the mask and the fake Fsys_Mount would succeed, so the legacy
        # wait_init would retry / probe / mount.  The one-shot must do none
        # of that: exactly one a7r3p_a7r3a_init (get_mounts == 1), zero
        # get_drv, zero fsys_mount, zero sleeps, zero SD opens/writes, zero
        # init_module/dlopen.
        r = result1(self.fail_out, "oneshot_fail_mask_zero")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "flags", "stage", "detail",
                                 "first_fail_detail", "first_light_mode",
                                 "start_cs", "ready_cs", "init_ms",
                                 "early_attempts", "early_ok", "early_cs",
                                 "mount_attempted", "mount_before",
                                 "mount_rc", "mount_letter", "mount_after",
                                 "mount_after_cs", "get_mounts", "get_drv",
                                 "get_mutex", "unlock", "set_ctx",
                                 "fsys_mount", "sys_mount", "sleeps",
                                 "fopen_r", "fopen_w", "initmod", "dlopen",
                                 "bad", "locks")),
            ("0", "0", "1", "0", "0", "3", "4", "10", "10", "0",
             "200000", "0", "0", "0", "0", "0",
             "0", "0", "0", "0", "0", "0", "1", "0",
             "0", "0", "0", "0", "0", "0", "0", "0", "0", "0",
             "0", "0"))
        self.assertEqual((r["rc"], r["selected"], r["attempts"]),
                         ("0", "0", "1"))
        # exact failure step: select_drive stopped at the mask==0 gate,
        # acquire was never entered (snapshot reset); scan fields all zero.
        self.assertEqual(
            tuple(r[k] for k in ("acq_sel_step", "acq_fail_step",
                                 "acq_get_drv_rc", "acq_drv_ptr",
                                 "acq_mutex_id", "acq_fs_type", "acq_pf",
                                 "acq_name_len", "acq_state_word",
                                 "acq_ctx_ptr", "acq_lock_poisoned",
                                 "acq_letter", "selected_letter",
                                 "selected_pf", "scan_bit_count",
                                 "scan_mask")),
            ("5", "0", "0", "0", "-1", "0", "0", "0", "0", "0", "0",
             "0", "0", "0", "0", "0"))

    def test_fail_detail11_does_not_retry_select_drive_or_sleep(self):
        # F2: A bit present but get_drv fails (detail 11).  Exactly one get_drv
        # and one get_mount_drives from the single init; no lock taken, no
        # select_drive retry, no light mode, no mount, no sleep.
        r = result1(self.fail_out, "oneshot_fail_detail11")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "flags", "stage", "detail",
                                 "first_fail_detail", "first_light_mode",
                                 "start_cs", "ready_cs", "init_ms",
                                 "early_attempts", "early_ok", "early_cs",
                                 "mount_attempted", "get_mounts", "get_drv",
                                 "get_mutex", "unlock", "set_ctx",
                                 "fsys_mount", "sys_mount", "sleeps",
                                 "fopen_w", "initmod", "dlopen", "bad", "locks")),
            ("0", "0", "1", "0", "0", "3", "4", "11", "11", "0",
             "210000", "0", "0", "0", "0", "0", "0", "1", "1", "0", "0",
             "0", "0", "0", "0", "0", "0", "0", "0", "0"))
        self.assertEqual((r["rc"], r["selected"], r["attempts"]),
                         ("0", "0", "1"))
        # exact failure step: get_drv failed (rc -1, NULL drv) -> step 1;
        # no mutex id obtained (-1), nothing else observed, not poisoned.
        self.assertEqual(
            tuple(r[k] for k in ("acq_sel_step", "acq_fail_step",
                                 "acq_get_drv_rc", "acq_drv_ptr",
                                 "acq_mutex_id", "acq_fs_type", "acq_pf",
                                 "acq_name_len", "acq_state_word",
                                 "acq_ctx_ptr", "acq_lock_poisoned")),
            ("6", "1", "-1", "0", "-1", "0", "0", "0", "0", "0", "0"))

    def test_fail_strict_fs_type_check_stops_after_one_attempt(self):
        # F3: get_drv succeeds but the TNTFS fs_type fails the strict gate: one
        # mutex acquire + one unlock, detail 11, no set_ctx, then stop.  The
        # armed fake Fsys_Mount is never called.
        r = result1(self.fail_out, "oneshot_fail_fs_type")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "flags", "stage", "detail",
                                 "start_cs", "ready_cs", "get_mounts",
                                 "get_drv", "get_mutex", "unlock", "set_ctx",
                                 "fsys_mount", "sys_mount", "sleeps",
                                 "fopen_r", "fopen_w", "initmod", "dlopen",
                                 "bad", "locks")),
            ("0", "0", "1", "0", "0", "3", "4", "11", "220000", "0",
             "1", "1", "1", "1", "0", "0", "0", "0",
             "0", "0", "0", "0", "0", "0"))
        for fld in ("rounds", "light", "early_attempts", "early_ok",
                    "mount_attempted", "first_light_mode"):
            self.assertEqual(r[fld], "0", fld)
        # exact failure step: get_drv + get_mutex OK, drive_allowed rejected
        # the TNTFS fs_type -> acquire step 7; the mutex was released once
        # (unlock=1), set_ctx was never called, PF was not reached.
        self.assertEqual(
            tuple(r[k] for k in ("acq_sel_step", "acq_fail_step",
                                 "acq_get_drv_rc", "acq_mutex_id",
                                 "acq_fs_type", "acq_pf", "acq_name_len",
                                 "acq_state_word", "acq_ctx_ptr",
                                 "acq_lock_poisoned")),
            ("6", "7", "0", "500", "16", "0", "12", "0", "0", "0"))
        self.assertGreater(int(r["acq_drv_ptr"]), 0)

    def test_fail_state_busy_reports_step10_and_raw_state_word(self):
        r = result1(self.fail_out, "oneshot_fail_state_busy")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "detail", "acq_sel_step",
                                 "acq_fail_step", "acq_get_drv_rc",
                                 "acq_mutex_id", "acq_fs_type", "acq_pf",
                                 "acq_name_len", "acq_state_word",
                                 "acq_ctx_ptr", "acq_lock_poisoned",
                                 "get_mounts", "get_drv", "get_mutex",
                                 "unlock", "set_ctx", "fsys_mount",
                                 "sys_mount", "sleeps", "initmod", "dlopen",
                                 "bad", "locks")),
            ("0", "0", "1", "0", "0", "11", "6", "10", "0", "500", "3",
             "0", "12", "320", "0", "0", "1", "1", "1", "1", "0", "0",
             "0", "0", "0", "0", "0", "0"))
        self.assertGreater(int(r["acq_drv_ptr"]), 0)

    def test_fail_ctx_invalid_reports_step12(self):
        r = result1(self.fail_out, "oneshot_fail_ctx_invalid")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "detail", "acq_sel_step",
                                 "acq_fail_step", "acq_get_drv_rc",
                                 "acq_mutex_id", "acq_fs_type", "acq_pf",
                                 "acq_name_len", "acq_state_word",
                                 "acq_ctx_ptr", "acq_lock_poisoned",
                                 "get_mounts", "get_drv", "get_mutex",
                                 "unlock", "set_ctx", "fsys_mount",
                                 "sys_mount", "sleeps", "initmod", "dlopen",
                                 "bad", "locks")),
            ("0", "0", "1", "0", "0", "11", "6", "12", "0", "500", "3",
             "0", "12", "0", "0", "0", "1", "1", "1", "1", "0", "0",
             "0", "0", "0", "0", "0", "0"))
        self.assertGreater(int(r["acq_drv_ptr"]), 0)

    def test_invalid_pf_falls_back_to_drive_letter_and_succeeds(self):
        # F6: raw PF char '?' is not A..Z -> R3 fallback to the candidate
        # drive letter 'A' (65).  The old E-only gate is gone: selection
        # succeeds with effective PF 'A'; selected/acq letter+PF are recorded.
        r = result1(self.fail_out, "oneshot_pf_fallback_success")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "detail", "acq_sel_step",
                                 "acq_fail_step", "acq_get_drv_rc",
                                 "acq_mutex_id", "acq_fs_type", "acq_pf",
                                 "acq_name_len", "acq_state_word",
                                 "acq_lock_poisoned", "acq_letter",
                                 "selected_letter", "selected_pf",
                                 "scan_bit_count", "scan_mask",
                                 "get_mounts", "get_drv", "get_mutex",
                                 "unlock", "set_ctx", "fsys_mount",
                                 "sys_mount", "sleeps", "initmod", "dlopen",
                                 "bad", "locks")),
            ("1", "1", "1", "0", "0", "0", "0", "0", "0", "500", "3",
             "65", "12", "0", "0", "65", "65", "65", "1", "1",
             "1", "1", "1", "1", "1", "0", "0", "0", "0", "0", "0", "0"))
        self.assertGreater(int(r["acq_drv_ptr"]), 0)
        self.assertGreater(int(r["acq_ctx_ptr"]), 0)

    def test_fail_get_mutex_reports_step4_and_lock_poisoned(self):
        # get_mutex returns -2 -> no id to unlock: lock_poisoned=1 -> detail 12
        # (existing semantics); snapshot records mutex_id=-2 and step 4.
        r = result1(self.fail_out, "oneshot_fail_get_mutex")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "detail", "acq_sel_step",
                                 "acq_fail_step", "acq_get_drv_rc",
                                 "acq_mutex_id", "acq_fs_type", "acq_pf",
                                 "acq_name_len", "acq_state_word",
                                 "acq_ctx_ptr", "acq_lock_poisoned",
                                 "get_mounts", "get_drv", "get_mutex",
                                 "unlock", "set_ctx", "fsys_mount",
                                 "sys_mount", "sleeps", "initmod", "dlopen",
                                 "bad")),
            ("0", "0", "1", "0", "0", "12", "6", "4", "0", "-2", "0",
             "0", "12", "0", "0", "1", "1", "1", "1", "0", "0", "0",
             "0", "0", "0", "0", "0"))
        self.assertGreater(int(r["acq_drv_ptr"]), 0)

    def test_success_then_ensure_tmpfs_make_port_and_policy_boot_ok(self):
        # S: one init selects A (attempts == 1, detail 0, ready_cs set); then
        # the glue order ensure_tmp_bt -> make_port -> boot runs unchanged and
        # completes the full policy path (STATE OK, FL4 init_module, dlopen).
        td = _new_tmp("oneshot_")
        self.addCleanup(shutil.rmtree, str(td), True)
        sd = td / "sd"
        sd.mkdir()
        layout.write_slot(sd, "A", 1, loader_tests.fake_plugin(b"plugin-a"),
                          loader_tests.fake_fl4(b"fl4-a"))
        pack = td / "in.pack"
        pack.write_bytes(_pack({p.name: p.read_bytes() for p in sd.iterdir()}))
        out_pack = td / "out.pack"
        out = run_scenario(True, "oneshot", str(pack), str(out_pack), "ok")
        r = result1(out, "oneshot_success")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "flags", "stage", "detail",
                                 "first_fail_detail", "first_light_mode",
                                 "start_cs", "ready_cs", "init_ms",
                                 "early_attempts", "early_ok", "early_cs",
                                 "mount_attempted", "mount_before",
                                 "mount_rc", "mount_letter", "mount_after",
                                 "mount_after_cs", "get_mounts", "get_drv",
                                 "get_mutex", "unlock", "set_ctx",
                                 "fsys_mount", "sys_mount", "sleeps",
                                 "fopen_r", "fopen_w", "initmod", "dlopen",
                                 "bad", "locks")),
            ("1", "1", "1", "0", "0", "3", "0", "0", "0", "0",
             "123456", "123456", "0", "0", "0", "0",
             "0", "0", "0", "0", "0", "0", "1", "1",
             "1", "1", "1", "0", "0", "0", "0", "0", "0", "0",
             "0", "0"))
        e = result1(out, "oneshot_ensure")
        self.assertEqual((e["rc"], e["step"], e["ensure_rc"]), ("1", "2", "0"))
        m = result1(out, "oneshot_make_port")
        self.assertEqual(m["rc"], "1")
        b = result1(out, "oneshot_boot")
        self.assertEqual((b["boot_rc"], b["boot_name"]), ("0", "OK"))
        files = _unpack(out_pack.read_bytes())
        st = layout.decode_state(files["STATE.BIN"])
        self.assertEqual((st["state"], st["slot"], st["seq"]), ("OK", "A", 1))
        c = counts(out)
        # the one-shot init phase (oneshot_success above) has sleeps=0 and
        # sys_mount=0; the later boot grace may sleep, but no mount is ever
        # called and fsys_mount stays 0 for the whole run.
        self.assertEqual(c["fsys_mount"], 0)
        self.assertEqual(r["sys_mount"], "0")
        self.assertEqual(r["sleeps"], "0")
        self.assertEqual((c["sys_init_module"], c["dlopen"], c["dlopen_null"]),
                         (1, 1, 0))
        self.assertEqual((c["fopen_w"], c["dlopen"]), (2, 1))
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"]), ("0", "0"))

    def test_scan_fields_for_oneshot_cases(self):
        # acq_letter, selected_letter, selected_pf, scan_bit_count, scan_mask
        cases = {
            "oneshot_fail_mask_zero": ("0", "0", "0", "0", "0"),
            "oneshot_fail_detail11": ("65", "0", "0", "1", "1"),
            "oneshot_fail_fs_type": ("65", "0", "0", "1", "1"),
            "oneshot_fail_state_busy": ("65", "0", "0", "1", "1"),
            "oneshot_fail_ctx_invalid": ("65", "0", "0", "1", "1"),
            "oneshot_pf_fallback_success": ("65", "65", "65", "1", "1"),
            "oneshot_fail_get_mutex": ("65", "0", "0", "1", "1"),
        }
        for tag, exp in cases.items():
            r = result1(self.fail_out, tag)
            self.assertEqual(
                tuple(r[k] for k in ("acq_letter", "selected_letter",
                                     "selected_pf", "scan_bit_count",
                                     "scan_mask")),
                exp, tag)


class DriveScanTests(unittest.TestCase):
    """2026-12-23c: scan every get_mount_drives() bit (R3-style).

    Real-device diagnosis: after playback A: was /dev/nflasha23 (fs 0) while
    the SD /dev/mmcb was at another letter.  select_drive must reject+unlock
    nflash, continue, select the validated /dev/mmc* FAT drive (actual
    letter/PF), and only ever do file I/O on that drive.
    """

    @classmethod
    def setUpClass(cls):
        cls.out = run_scenario(True, "drive_scan")

    def test_mixed_a_nflash_b_mmc_selects_b_with_pf_f(self):
        # A = /dev/nflasha23 fs0, B = /dev/mmcb fs3 with PF 'F' (not E).
        r = result1(self.out, "scan_success_mixed")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "flags", "stage", "detail",
                                 "start_cs", "ready_cs", "init_ms",
                                 "get_mounts", "get_drv", "get_mutex",
                                 "unlock", "set_ctx", "fsys_mount", "sys_mount",
                                 "sleeps", "fopen_r", "fopen_w", "initmod",
                                 "dlopen", "bad", "locks", "acq_sel_step",
                                 "acq_fail_step", "acq_get_drv_rc",
                                 "acq_mutex_id", "acq_fs_type", "acq_pf",
                                 "acq_name_len", "acq_state_word",
                                 "acq_lock_poisoned", "acq_letter",
                                 "selected_letter", "selected_pf",
                                 "scan_bit_count", "scan_mask", "fsfirst",
                                 "fsnext")),
            ("1", "1", "1", "0", "0", "3", "0", "0", "100000", "100000",
             "0", "1", "2", "2", "2", "1", "0", "0", "0", "0", "0", "0",
             "0", "0", "0", "0", "0", "0", "501", "3", "70", "9", "0",
             "0", "66", "66", "70", "2", "3", "0", "0"))
        self.assertGreater(int(r["acq_drv_ptr"]), 0)
        self.assertGreater(int(r["acq_ctx_ptr"]), 0)

    def test_nflash_only_fails_safely_with_zero_file_io(self):
        # A = /dev/nflasha23 fs0, mask=1: rejected at drive_allowed (acq step
        # 7), mutex unlocked, no file/dir operation, no init_module/dlopen.
        r = result1(self.out, "scan_fail_nflash_only")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "flags", "stage", "detail",
                                 "start_cs", "ready_cs", "init_ms",
                                 "get_mounts", "get_drv", "get_mutex",
                                 "unlock", "set_ctx", "fsys_mount", "sys_mount",
                                 "sleeps", "fopen_r", "fopen_w", "initmod",
                                 "dlopen", "bad", "locks", "acq_sel_step",
                                 "acq_fail_step", "acq_get_drv_rc",
                                 "acq_mutex_id", "acq_fs_type", "acq_pf",
                                 "acq_name_len", "acq_state_word",
                                 "acq_ctx_ptr", "acq_lock_poisoned",
                                 "acq_letter", "selected_letter",
                                 "selected_pf", "scan_bit_count", "scan_mask",
                                 "fsfirst", "fsnext")),
            ("0", "0", "1", "0", "0", "3", "4", "11", "110000", "0", "0",
             "1", "1", "1", "1", "0", "0", "0", "0", "0", "0", "0", "0",
             "0", "0", "6", "7", "0", "500", "0", "0", "14", "0", "0",
             "0", "65", "0", "0", "1", "1", "0", "0"))
        self.assertGreater(int(r["acq_drv_ptr"]), 0)

    def test_b_mmc_with_invalid_raw_pf_falls_back_to_letter_b(self):
        # B = /dev/mmcb fs3, raw PF '?' -> effective PF = letter 'B' (66).
        r = result1(self.out, "scan_pf_fallback_success")
        self.assertEqual(
            tuple(r[k] for k in ("rc", "selected", "attempts", "rounds",
                                 "light", "flags", "stage", "detail",
                                 "start_cs", "ready_cs", "init_ms",
                                 "get_mounts", "get_drv", "get_mutex",
                                 "unlock", "set_ctx", "fsys_mount", "sys_mount",
                                 "sleeps", "fopen_r", "fopen_w", "initmod",
                                 "dlopen", "bad", "locks", "acq_sel_step",
                                 "acq_fail_step", "acq_get_drv_rc",
                                 "acq_mutex_id", "acq_fs_type", "acq_pf",
                                 "acq_name_len", "acq_state_word",
                                 "acq_lock_poisoned", "acq_letter",
                                 "selected_letter", "selected_pf",
                                 "scan_bit_count", "scan_mask")),
            ("1", "1", "1", "0", "0", "3", "0", "0", "120000", "120000",
             "0", "1", "2", "2", "2", "1", "0", "0", "0", "0", "0", "0",
             "0", "0", "0", "0", "0", "0", "501", "3", "66", "9", "0",
             "0", "66", "66", "66", "2", "3"))
        self.assertGreater(int(r["acq_drv_ptr"]), 0)
        self.assertGreater(int(r["acq_ctx_ptr"]), 0)

    def test_full_boot_from_b_mmc_with_pf_f_completes_policy_path(self):
        td = _new_tmp("scan_")
        self.addCleanup(shutil.rmtree, str(td), True)
        sd = td / "sd"
        sd.mkdir()
        layout.write_slot(sd, "A", 1, loader_tests.fake_plugin(b"plugin-a"),
                          loader_tests.fake_fl4(b"fl4-a"))
        pack = td / "in.pack"
        pack.write_bytes(_pack({p.name: p.read_bytes() for p in sd.iterdir()}))
        out_pack = td / "out.pack"
        out = run_scenario(True, "drive_scan", str(pack), str(out_pack), "ok")
        m = result1(out, "scan_success_mixed")
        self.assertEqual((m["rc"], m["selected"], m["selected_letter"],
                          m["selected_pf"], m["scan_bit_count"], m["bad"]),
                         ("1", "1", "66", "70", "2", "0"))
        b = result1(out, "scan_boot_mixed")
        self.assertEqual((b["ensure"], b["make_port"], b["boot_rc"],
                          b["boot_name"], b["bad"], b["locks"]),
                         ("1", "1", "0", "OK", "0", "0"))
        # File I/O happened only through the fake SD drive B with its
        # effective PF 'F' (any other prefix would have set bad / failed boot).
        self.assertEqual((b["initmod"], b["dlopen"]),
                         ("1", "1"))
        self.assertGreater(int(b["fopen_w"]), 0)
        self.assertGreater(int(b["fopen_r"]), 0)
        self.assertGreater(int(b["fsfirst"]), 0)
        files = _unpack(out_pack.read_bytes())
        st = layout.decode_state(files["STATE.BIN"])
        self.assertEqual((st["state"], st["slot"], st["seq"]), ("OK", "A", 1))


class PostExecDelayTests(unittest.TestCase):
    """Post-EXEC grace delay: pure nanosleep, zero Fsys/maps calls."""

    @classmethod
    def setUpClass(cls):
        cls.out = run_scenario(True, "postexecdelay")

    def test_delay_1500ms_is_pure_nanosleep_with_zero_fsys(self):
        r = result1(self.out, "postexec_delay")
        self.assertEqual((r["rc"], r["sleep_calls"], r["requested_ms"]),
                         ("0", "1", "1500"))
        for k in ("get_mounts", "get_drv", "get_mutex", "unlock", "set_ctx",
                  "fsys_mount", "sys_mount", "sys_open", "fopen_w", "initmod",
                  "dlopen"):
            self.assertEqual(r[k], "0", k)
        self.assertEqual((r["bad"], r["locks"]), ("0", "0"))

    def test_delay_eintr_uses_kernel_remainder_and_still_no_fsys(self):
        r = result1(self.out, "postexec_delay_eintr")
        self.assertEqual((r["rc"], r["sleep_calls"], r["requested_ms"]),
                         ("0", "2", "2250"))  # 1500, then kernel remainder 750
        for k in ("get_mounts", "get_drv", "fsys_mount", "sys_mount"):
            self.assertEqual(r[k], "0", k)
        self.assertEqual((r["bad"], r["locks"]), ("0", "0"))

    def test_delay_failure_is_reported_and_zero_means_no_sleep(self):
        f = result1(self.out, "postexec_delay_fail")
        self.assertEqual((f["rc"], f["sleep_calls"], f["requested_ms"]),
                         ("-1", "1", "1500"))
        self.assertEqual((f["get_mounts"], f["get_drv"], f["fsys_mount"],
                          f["sys_mount"], f["bad"]), ("0", "0", "0", "0", "0"))
        z = result1(self.out, "postexec_delay_zero")
        self.assertEqual((z["rc"], z["sleep_calls"], z["requested_ms"]),
                         ("0", "0", "0"))
        self.assertEqual((z["get_mounts"], z["get_drv"], z["fsys_mount"],
                          z["sys_mount"], z["bad"]), ("0", "0", "0", "0", "0"))


class GraceTests(unittest.TestCase):
    def test_nanosleep_loops_over_eintr_using_kernel_remaining_time(self):
        out = run_scenario(True, "grace")
        g = result1(out, "grace_rc")
        self.assertEqual(g["rc"], "0")
        self.assertEqual(g["sleep_calls"], "3")  # two -EINTR, then completion
        self.assertGreaterEqual(int(g["requested_ms"]), 1234)
        self.assertEqual(g["requested_ms"], "2159")  # 1234 + 617 + 308 (fake rem=half)
        f = result1(out, "grace_fail_rc")
        self.assertEqual(f["rc"], "-1")
        c = counts(out)
        self.assertEqual(c["sys_sleep"], 4)  # 3 for the good wait + 1 failing call
        self.assertEqual(untagged(out)["bad"], "0")


class AdaptiveGraceTests(unittest.TestCase):
    def test_adaptive_grace_polls_log_with_three_second_stability(self):
        out = run_scenario(True, "adaptivegrace")
        a = result1(out, "grace_adaptive_immediate")
        self.assertEqual((a["rc"], a["slept_ms"], a["sleeps"], a["health"]),
                         ("0", "3200", "16", "0"))
        b = result1(out, "grace_adaptive_late")
        self.assertEqual((b["rc"], b["slept_ms"], b["sleeps"], b["health"]),
                         ("0", "4000", "20", "0"))
        # SDK_FAULT appears before the stability window finishes: reset and
        # eventually fail at the original 30 s maximum; health also fails.
        c = result1(out, "grace_adaptive_fault")
        self.assertEqual((c["rc"], c["slept_ms"], c["sleeps"], c["health"]),
                         ("-1", "30000", "150", "-1"))
        # healthy only at the final poll: no 3 s soak completed, so grace
        # fails closed even though a later health_check would now pass.
        d = result1(out, "grace_adaptive_latestable")
        self.assertEqual((d["rc"], d["slept_ms"], d["sleeps"], d["health"]),
                         ("-1", "30000", "150", "0"))


class BootIntegrationTests(unittest.TestCase):
    """Real port callbacks + real policy core over fake Fsys/raw syscalls."""

    def _make_pack(self, mode="ok", mutate=None):
        td = _new_tmp("boot_")
        self.addCleanup(shutil.rmtree, str(td), True)
        sd = td / "sd"
        sd.mkdir()
        layout.write_slot(sd, "A", 1, loader_tests.fake_plugin(b"plugin-a"),
                          loader_tests.fake_fl4(b"fl4-a"))
        files = {p.name: p.read_bytes() for p in sd.iterdir()}
        if mutate:
            mutate(files)
        pack = td / "in.pack"
        pack.write_bytes(_pack(files))
        return td, pack, files

    def _boot(self, pack, td, mode="ok"):
        out_pack = td / ("out_%s.pack" % mode)
        out = run_scenario(True, "boot", str(pack), str(out_pack), mode)
        return out, out_pack, _unpack(out_pack.read_bytes()) if out_pack.exists() else {}

    def test_full_boot_ok_with_real_port_and_policy(self):
        td, pack, _ = self._make_pack()
        out, out_pack, files = self._boot(pack, td, "ok")
        self.assertEqual(result1(out, "boot_rc"), {"rc": "0", "boot_name": "OK"})
        self.assertIn("STATE.BIN", files)
        st = layout.decode_state(files["STATE.BIN"])
        self.assertEqual((st["state"], st["slot"], st["seq"]), ("OK", "A", 1))
        u = untagged(out)
        self.assertEqual((u["selected"], u["letter"], u["index"], u["fs"], u["name"]),
                         ("1", "A", "0", str(SYNTHETIC_FAT), "/dev/mmcblk0"))
        self.assertEqual((u["bad"], u["locks_held"], u["ctx_null"]), ("0", "0", "0"))
        # the fake B drive is nflash in the mount mask; it was never touched
        self.assertEqual(counts(out)["fopen_r"] > 0, True)
        self.assertEqual((u["module_loaded"], u["fl4"], u["handle"], u["poisoned"]),
                         ("1", "1", "1", "0"))
        self.assertEqual(u["dlopen_path"], "/tmp_bt/a7r3_persist_addon.so")
        self.assertEqual((u["dlopen_flags"], int(u["dlopen_base"], 16), int(u["dlopen_off"], 16)),
                         ("2", 0x7D000000, 0xBB1))
        c = counts(out)
        self.assertEqual(c["get_drv"], c["get_mutex"])
        self.assertEqual(c["get_mutex"], c["unlock"])
        # every acquisition validates drive A and calls set_ctx(ctx) once; no restore
        self.assertEqual(c["set_ctx"], c["get_drv"])
        self.assertEqual((c["fopen_w"], c["sys_init_module"], c["dlopen"], c["dlopen_null"]),
                         (2, 1, 1, 0))
        self.assertGreater(c["get_drv"], 10)  # selection + per-op re-acquire
        self.assertGreater(c["fsfirst"], 0)
        self.assertGreater(c["fsnext"], 0)
        self.assertEqual((c["sys_write_stage"], c["sys_unlink"] >= 4), (1, True))

    def test_boot_log_orders_trying_init_module_dlopen_then_ok(self):
        td, pack, _ = self._make_pack()
        out, _, _ = self._boot(pack, td, "ok")
        log = logs(out)
        i_w1 = log_index(log, "LOG fopen STATE.BIN w")
        i_init = log_index(log, "LOG sys_init_module")
        i_abi = log_index(log, "LOG write FD_ABI -> 3", i_init)
        i_unlink = log_index(log, "LOG sys_unlink /tmp_bt/a7r3_persist_addon.so", i_abi)
        i_stage = log_index(log, "LOG sys_open /tmp_bt/a7r3_persist_addon.so flags=c1", i_unlink)
        i_arm = log_index(log, "LOG sys_open /tmp_bt/addon_arm flags=c1", i_stage)
        i_dl = log_index(log, "LOG dlopen base=7d000000 off=bb1", i_arm)
        i_w2 = log_index(log, "LOG fopen STATE.BIN w", i_dl)
        self.assertLess(i_w1, i_init)
        self.assertLess(i_init, i_abi)
        self.assertLess(i_abi, i_unlink)
        self.assertLess(i_unlink, i_stage)
        self.assertLess(i_stage, i_arm)
        self.assertLess(i_arm, i_dl)
        self.assertLess(i_dl, i_w2)
        self.assertEqual(sum("LOG fopen STATE.BIN w" in x for x in log), 2)
        # after the second STATE.BIN write there must be a readback and no further write
        i_rb = log_index(log, "LOG fopen STATE.BIN r", i_w2)
        self.assertGreater(i_rb, i_w2)

    def test_fl4_failure_leaves_trying_no_dlopen_and_next_boot_refuses(self):
        td, pack, _ = self._make_pack()
        out, out_pack, files = self._boot(pack, td, "fl4fail")
        r = result1(out, "boot_rc")
        self.assertEqual((r["rc"], r["boot_name"]), ("10", "FAIL_FL4"))
        self.assertIn("STATE.BIN", files)
        st = layout.decode_state(files["STATE.BIN"])
        self.assertEqual((st["state"], st["slot"], st["seq"]), ("TRYING", "A", 1))
        c = counts(out)
        self.assertEqual((c["dlopen"], c["dlopen_null"], c["sys_write_stage"]), (0, 0, 0))
        self.assertEqual(c["sys_init_module"], 1)
        self.assertNotIn("LOG dlopen", "\n".join(logs(out)))
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"], u["module_loaded"], u["handle"]),
                         ("0", "0", "0", "0"))
        # second boot from the saved pack: STATE=TRYING must be sticky
        out2, _, files2 = self._boot(out_pack, td, "trying")
        r2 = result1(out2, "boot_rc")
        self.assertEqual((r2["rc"], r2["boot_name"]), ("6", "REFUSE_STATE_TRYING"))
        self.assertEqual(files2["STATE.BIN"], files["STATE.BIN"])
        c2 = counts(out2)
        self.assertEqual((c2["sys_init_module"], c2["dlopen"], c2["fopen_w"]), (0, 0, 0))
        self.assertEqual(untagged(out2)["bad"], "0")

    def test_disable_marker_is_noop_without_any_write_or_module_action(self):
        td, pack, _ = self._make_pack()
        out, _, files = self._boot(pack, td, "disable")
        r = result1(out, "boot_rc")
        self.assertEqual((r["rc"], r["boot_name"]), ("1", "NOOP_DISABLED"))
        self.assertNotIn("STATE.BIN", files)
        c = counts(out)
        self.assertEqual((c["sys_init_module"], c["sys_write"], c["dlopen"],
                          c["fopen_w"], c["pf_fsync"]), (0, 0, 0, 0, 0))
        self.assertNotIn("LOG fopen STATE.BIN w", "\n".join(logs(out)))
        self.assertEqual(untagged(out)["bad"], "0")

    def test_health_log_not_complete_or_fault_leaves_trying_no_ok(self):
        for mode in ("healthfail", "healthfault"):
            td, pack, _ = self._make_pack()
            out, out_pack, files = self._boot(pack, td, mode)
            r = result1(out, "boot_rc")
            self.assertEqual((r["rc"], r["boot_name"]), ("13", "FAIL_HEALTH"), mode)
            st = layout.decode_state(files["STATE.BIN"])
            self.assertEqual(st["state"], "TRYING", mode)
            c = counts(out)
            self.assertEqual((c["sys_init_module"], c["dlopen"], c["fopen_w"]),
                             (1, 1, 1), mode)
            m = result1(out, "addon_markers")
            self.assertEqual((m["arm"], m["off"], m["quit"]), ("1", "0", "0"), mode)
            self.assertEqual(untagged(out)["bad"], "0", mode)
            self.assertEqual(sum("LOG fopen STATE.BIN w" in x for x in logs(out)), 1, mode)

    def test_stale_good_log_without_new_addon_log_fails_health(self):
        # Input scenario contains an old SDK_INSTALL_COMPLETE + ABI3 log.  The
        # port unlinks it before dlopen; the simulated addon creates no new log,
        # so health must fail and the STATE must stay TRYING.
        td, pack, _ = self._make_pack()
        out, out_pack, files = self._boot(pack, td, "stale")
        r = result1(out, "boot_rc")
        self.assertEqual((r["rc"], r["boot_name"]), ("13", "FAIL_HEALTH"))
        st = layout.decode_state(files["STATE.BIN"])
        self.assertEqual(st["state"], "TRYING")
        c = counts(out)
        self.assertEqual((c["sys_init_module"], c["dlopen"], c["fopen_w"]), (1, 1, 1))
        self.assertIn("LOG sys_unlink /tmp_bt/addon.log", "\n".join(logs(out)))
        m = result1(out, "addon_markers")
        self.assertEqual((m["arm"], m["off"], m["quit"]), ("1", "0", "0"))
        self.assertEqual(untagged(out)["bad"], "0")

    def test_boot_with_no_persist_files_is_noop_and_never_writes_sd(self):
        td = _new_tmp("boot_")
        self.addCleanup(shutil.rmtree, str(td), True)
        pack = td / "empty.pack"
        pack.write_bytes(_pack({}))
        out, out_pack, files = self._boot(pack, td, "ok")
        r = result1(out, "boot_rc")
        self.assertEqual((r["rc"], r["boot_name"]), ("5", "NOOP_NO_VALID_SLOT"))
        self.assertEqual(files, {})
        c = counts(out)
        self.assertEqual((c["fopen_w"], c["fwrite"], c["pf_fsync"],
                          c["sys_init_module"], c["dlopen"], c["sys_unlink"],
                          c["sys_write"]), (0, 0, 0, 0, 0, 0, 0))
        m = result1(out, "addon_markers")
        self.assertEqual((m["arm"], m["off"], m["quit"]), ("0", "0", "0"))
        u = untagged(out)
        self.assertEqual((u["bad"], u["locks_held"]), ("0", "0"))
        self.assertEqual((c["get_drv"], c["get_mutex"], c["unlock"]),
                         (c["unlock"],) * 3, "all drive locks released before NOOP")
        self.assertGreater(c["get_drv"], 0)

    def test_boot_with_corrupt_state_refuses_without_any_write_or_load(self):
        def corrupt(files):
            files[layout.STATE_NAME] = b"\x00" * layout.STATE_SIZE
        td, pack, _ = self._make_pack(mutate=corrupt)
        out, out_pack, files = self._boot(pack, td, "ok")
        r = result1(out, "boot_rc")
        self.assertEqual((r["rc"], r["boot_name"]), ("7", "REFUSE_STATE_INVALID"))
        self.assertEqual(files["STATE.BIN"], b"\x00" * 96)
        c = counts(out)
        self.assertEqual((c["fopen_w"], c["sys_init_module"], c["dlopen"],
                          c["sys_unlink"], c["sys_write"]), (0, 0, 0, 0, 0))
        self.assertEqual(untagged(out)["bad"], "0")

    @staticmethod
    def _with_state(files):
        mf = files[layout.MANIFEST_NAMES[0]]
        files[layout.STATE_NAME] = layout.build_state("OK", "A", 1, mf[128:160])

    def test_directory_error_or_unopenable_state_refuses_without_rewriting_state(self):
        # FindFirst error: NOOP_NO_SD before any STATE read/write.
        td, pack, _ = self._make_pack()
        out, out_pack, files = self._boot(pack, td, "dirfail")
        r = result1(out, "boot_rc")
        self.assertEqual((r["rc"], r["boot_name"]), ("4", "NOOP_NO_SD"))
        self.assertNotIn("STATE.BIN", files)
        c = counts(out)
        self.assertEqual((c["sys_init_module"], c["dlopen"], c["fopen_w"]), (0, 0, 0))
        self.assertEqual(untagged(out)["bad"], "0")

        # Read of an existing STATE transiently returns fopen(NULL): the
        # listing says present, so it must be an I/O refusal, not clean/absent;
        # the old STATE bytes must be unchanged and no write may occur.
        td2, pack2, _ = self._make_pack(mutate=self._with_state)
        in_state = pack2 and _unpack(pack2.read_bytes())["STATE.BIN"]
        out2, _, files2 = self._boot(pack2, td2, "openfail")
        r2 = result1(out2, "boot_rc")
        self.assertEqual((r2["rc"], r2["boot_name"]), ("4", "NOOP_NO_SD"))
        self.assertEqual(files2["STATE.BIN"], in_state)
        c2 = counts(out2)
        self.assertEqual((c2["sys_init_module"], c2["dlopen"], c2["fopen_w"]), (0, 0, 0))
        self.assertGreaterEqual(c2["fopen_r"], 1)
        self.assertEqual(untagged(out2)["bad"], "0")


# --------------------------------------------------------------------------
# Static source audits + ARM compile-only artifacts
# --------------------------------------------------------------------------
FORBIDDEN_TOKENS = ["nflash", "/dev/mem", "/etc", "/dev/block", "mmcblk",
                    "partition", "dlclose", "rmmod"]


def _code(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return text


class SourceAuditTests(unittest.TestCase):
    def test_port_sources_have_no_forbidden_paths_or_dangerous_helpers(self):
        for p in (PORT / "a7r3a_port.c", PORT / "a7r3a_port.h",
                  PORT / "a7r3a_port_preload.c"):
            c = _code(p.read_text(encoding="utf-8"))
            for tok in FORBIDDEN_TOKENS:
                self.assertNotIn(tok, c, "%s contains %r" % (p.name, tok))
            self.assertIsNone(re.search(r"(?<![A-Za-z0-9_])(mount|system|popen|execve|exec)\s*\(", c),
                              "%s has a forbidden call" % p.name)
        # the only host-test-only hooks must be under #ifdef A7R3P_PORT_HOST_TEST
        pc = (PORT / "a7r3a_port.c").read_text(encoding="utf-8")
        self.assertIn("a7r3p_port_test_syscall", pc)
        self.assertIn("a7r3p_port_test_dlopen", pc)
        self.assertIn("A7R3P_PORT_HOST_TEST", pc)

    def test_fsys_offsets_and_literals_are_the_documented_a7r3a_values(self):
        h = _code((PORT / "a7r3a_port.h").read_text(encoding="utf-8"))
        expected = {
            "A7R3P_FSYS_OFF_GET_DRV": "0x00016AF1UL",
            "A7R3P_FSYS_OFF_GET_MUTEX": "0x00016A11UL",
            "A7R3P_FSYS_OFF_UNLOCK": "0x00024F09UL",
            "A7R3P_FSYS_OFF_GET_MOUNTS": "0x00017D71UL",
            "A7R3P_FSYS_OFF_SET_CTX": "0x0002501DUL",
            "A7R3P_FSYS_OFF_FOPEN": "0x0002CB85UL",
            "A7R3P_FSYS_OFF_FREAD": "0x0002CC31UL",
            "A7R3P_FSYS_OFF_FCLOSE": "0x0002C9F9UL",
            "A7R3P_FSYS_OFF_FWRITE": "0x0002CD75UL",
            "A7R3P_FSYS_OFF_FSYNC": "0x0002CD55UL",
            "A7R3P_FSYS_OFF_PRFILE_FSFIRST": "0x0002033DUL",
            "A7R3P_FSYS_OFF_PRFILE_FSNEXT": "0x00020531UL",
            "A7R3P_FSYS_OFF_MOUNT": "0x00017121UL",
            "A7R3P_LIBDL_OFF_DLOPEN": "0x00000BB1UL",
            "A7R3P_LIBDL_OFF_DERROR": "0x00000DEDUL",
        }
        for k, v in expected.items():
            self.assertRegex(h, r"#define\s+%s\s+%s" % (k, re.escape(v)))
        self.assertRegex(h, r"#define\s+A7R3P_RTLD_NOW\s+2")
        self.assertRegex(h, r"#define\s+A7R3P_A7R3A_STAGE_PATH\s+\"/tmp_bt/a7r3_persist_addon\.so\"")
        self.assertRegex(h, r"#define\s+A7R3P_A7R3A_STAGE_FLAGS\s+0000301")
        self.assertRegex(h, r"#define\s+A7R3P_A7R3A_ADDON_ARM\s+\"/tmp_bt/addon_arm\"")
        self.assertRegex(h, r"#define\s+A7R3P_A7R3A_ADDON_LOG\s+\"/tmp_bt/addon\.log\"")
        self.assertRegex(h, r'#define\s+A7R3P_FSYS_MOUNT_DEV_PATH\s+"/dev/mmcb"')
        self.assertRegex(h, r"#define\s+A7R3P_FSYS_MOUNT_FLAGS\s+0x41000100u")
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        for lit in ('"/proc/self/maps"', '"/proc/mounts"', '"/proc/modules"',
                    '"A7R3EXT\\\\PERSIST\\\\"', '"a7r3_fl4"', '"STATE.BIN"',
                    '"libInfraFsys.so"', '"libdl-2.11.2.so"',
                    '"SDK_INSTALL_COMPLETE"', '"SDK_LUT_ABI=0x3"', '"SDK_FAULT"'):
            self.assertIn(lit, c, lit)
        self.assertIn("A7R3P_A7R3A_SYS_INIT_MODULE", c)
        self.assertIn("A7R3P_A7R3A_FD_ABI", c)
        self.assertIn("A7R3P_A7R3A_FD_STAT", c)
        self.assertIn("A7R3P_A7R3A_SYS_UNLINK", c)
        self.assertIn("A7R3P_A7R3A_ADDON_ARM", c)
        self.assertIn("A7R3P_A7R3A_ADDON_OFF", c)
        self.assertIn("A7R3P_A7R3A_ADDON_QUIT", c)
        self.assertIn("prfile_fsfirst", c)
        self.assertIn("prfile_fsnext", c)
        self.assertIn("A7R3P_FSYS_MOUNT_DEV_PATH", c)
        self.assertIn("A7R3P_FSYS_MOUNT_FLAGS", c)
        self.assertIn("A7R3P_FSYS_OFF_MOUNT", c)
        self.assertIn("fsys_mount", c)
        # ARMED smoke RAM marker writer: fixed tmpfs path, ARMED_RC=<int>\n
        self.assertIn("a7r3p_a7r3a_write_smoke_result", c)
        self.assertIn("A7R3P_A7R3A_SMOKE_RESULT_PATH", c)
        self.assertIn("ARMED_RC=", c)
        self.assertIn("a7r3p_tmp_bt_is_tmpfs()", c)

    def test_preload_glue_uses_existing_worker_contract_and_default_is_armed_off(self):
        g = _code((PORT / "a7r3a_port_preload.c").read_text(encoding="utf-8"))
        self.assertIn("int a7r3p_device_attempt(void)", g)
        # MINIMAL ONE-SHOT device path: the glue calls try_init_once and has no
        # reference whatsoever to the legacy wait_init / active-mount path.
        self.assertIn("a7r3p_a7r3a_try_init_once(&a7r3p_g_port_dev", g)
        for legacy in ("wait_init", "active_mount", "A7R3P_PRELOAD_INIT_",
                       "fsys_mount", "A7R3P_FSYS_MOUNT_DEV_PATH",
                       "a7r3p_a7r3a_early_probe_a"):
            self.assertNotIn(legacy, g, legacy)
        # no polling loop of any kind remains in the glue
        self.assertEqual(g.count("for ("), 0)
        self.assertEqual(g.count("while ("), 0)
        self.assertNotIn("a7r3p_a7r3a_init(&a7r3p_g_port_dev)", g)
        self.assertNotIn("a7r3p_g_inited", g)
        self.assertIn("a7r3p_g_init_ready", g)
        self.assertIn("a7r3p_g_init_diag", g)
        self.assertIn("a7r3p_boot(&a7r3p_g_boot, &port)", g)
        self.assertIn("A7R3P_RES_ONESHOT_INIT_FAIL", g)
        self.assertNotIn("A7R3P_RES_NOOP_DRIVE_DENIED", g)
        # integrated candidate is compiled with the worker, but the top-level
        # arming gate defaults 0: no SD/Fsys/FL4/dlopen action until armed.
        self.assertRegex(g, r"#ifndef\s+A7R3P_PRELOAD_ARMED")
        self.assertRegex(g, r"#\s*define\s+A7R3P_PRELOAD_ARMED\s+0")
        self.assertIn("if (A7R3P_PRELOAD_ARMED != 1)", g)
        self.assertIn("return -38;", g)
        self.assertLess(g.index("if (A7R3P_PRELOAD_ARMED != 1)"),
                        g.index("a7r3p_a7r3a_try_init_once(&a7r3p_g_port_dev"))
        # ARMED path writes the RAM marker only after boot/init has returned;
        # the unarmed early return -38 never reaches that helper.
        self.assertIn("a7r3p_armed_smoke_finish(rc)", g)
        self.assertIn("a7r3p_a7r3a_write_smoke_result_info(", g)
        self.assertIn("a7r3p_g_entry_cs", g)
        self.assertIn("a7r3p_g_smoke_total_ms", g)
        self.assertIn("a7r3p_g_init_diag.attempts", g)
        self.assertIn("a7r3p_g_init_diag.poll_rounds", g)
        self.assertIn("a7r3p_g_init_diag.at_boot_cs", g)
        self.assertIn("a7r3p_g_init_diag.init_ready_cs", g)
        self.assertIn("a7r3p_g_init_diag.init_elapsed_ms", g)
        self.assertIn("a7r3p_g_init_diag.light_checks", g)
        self.assertIn("a7r3p_g_port_dev.fl4_step", g)
        self.assertIn("a7r3p_g_port_dev.fl4_rc", g)
        self.assertIn("a7r3p_g_port_dev.fl4_aux", g)
        self.assertIn("a7r3p_g_port_dev.ensure_step", g)
        self.assertIn("a7r3p_g_port_dev.ensure_rc", g)
        # EXEC wait -> ONE try_init_once -> on failure finish(18) and return
        # (before ensure/boot); on success ensure -> make_port -> boot.  The
        # failure return is placed BEFORE ensure so a failed init can never
        # reach any Fsys/SD/boot action beyond that single init attempt.
        i_try = g.index("a7r3p_a7r3a_try_init_once(&a7r3p_g_port_dev")
        i_fail18 = g.index(
            "return a7r3p_armed_smoke_finish(A7R3P_RES_ONESHOT_INIT_FAIL)")
        i_ens = g.index("a7r3p_a7r3a_ensure_tmp_bt(&a7r3p_g_port_dev)")
        i_ens_fail = g.index("A7R3P_RES_FAIL_ENSURE_TMPFS")
        i_boot = g.index("a7r3p_boot(&a7r3p_g_boot, &port)")
        i_exec = g.index("a7r3p_a7r3a_wait_exec_trigger(&a7r3p_g_port_dev")
        self.assertLess(i_exec, i_try)
        self.assertLess(i_try, i_fail18)
        self.assertLess(i_fail18, i_ens)
        self.assertLess(i_ens, i_ens_fail)
        self.assertLess(i_ens_fail, i_boot)
        self.assertLess(i_boot, g.index("return a7r3p_armed_smoke_finish(rc)"))
        # exactly one try_init_once call; exactly one init failure return
        self.assertEqual(g.count("a7r3p_a7r3a_try_init_once("), 1)
        self.assertEqual(g.count("try_init_once"), 1)
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        self.assertIn("a7r3p_a7r3a_try_init_once", c)
        self.assertIn("a7r3p_a7r3a_wait_init", c)  # legacy source kept for host tests
        self.assertIn("a7r3p_a7r3a_ensure_tmp_bt", c)
        self.assertIn("A7R3P_A7R3A_SYS_MOUNT", c)
        self.assertIn("A7R3P_A7R3A_SYS_LSTAT64", c)
        self.assertIn("a7r3p_ensure_mount_src", c)
        self.assertIn("a7r3p_ensure_mount_data", c)
        self.assertIn("size=16M", c)
        self.assertIn("a7r3p_a7r3a_fl4_args_empty", c)
        self.assertIn("A7R3P_GRACE_STABLE_MS", c)
        self.assertIn("A7R3P_GRACE_POLL_MS", c)
        self.assertLess(g.index("if (A7R3P_PRELOAD_ARMED != 1)"),
                        g.index("return a7r3p_armed_smoke_finish("))
        # the existing preload source is untouched by this work
        pl = (PERSIST / "preload" / "a7r3_persist_preload.c").read_text(encoding="utf-8")
        self.assertIn("A7R3P_PRELOAD_EXTERNAL_DEVICE_PORT", pl)
        self.assertIn("A7R3P_PRELOAD_ENABLE_WORKER", pl)
        self.assertIn("#define A7R3P_PRELOAD_WAIT_MS 20000u", pl)
        pol = (PERSIST / "persist_policy.h").read_text(encoding="utf-8")
        self.assertIn("#define A7R3P_GRACE_MS       30000u", pol)


def _c_function_body(code: str, signature: str) -> str:
    """Return the brace-delimited body of the first C function with signature."""
    i = code.index(signature)
    j = code.index("{", i)
    depth = 0
    for k in range(j, len(code)):
        if code[k] == "{":
            depth += 1
        elif code[k] == "}":
            depth -= 1
            if depth == 0:
                return code[j + 1:k]
    raise AssertionError("unbalanced braces after %r" % signature)


class ExecTriggerSourceAuditTests(unittest.TestCase):
    """Static evidence for the A7R3A EXEC-triggered ARMED preload change."""

    def test_exec_constants_are_exact_a7r3a_values_and_r3_offsets_are_not_used(self):
        h = _code((PORT / "a7r3a_port.h").read_text(encoding="utf-8"))
        expected = {
            "A7R3P_VU2_SLOT_DIS_VA": "0x0088D9E0UL",
            "A7R3P_VU2_SLOT_EXEC_VA": "0x0088DA00UL",
            "A7R3P_VU2_STOCK_DIS": "0x004372EDUL",
            "A7R3P_VU2_STOCK_EXEC": "0x004372E1UL",
        }
        for k, v in expected.items():
            self.assertRegex(h, r"#\s*define\s+%s\s+%s" % (k, re.escape(v)), k)
        self.assertRegex(h, r"#\s*ifndef\s+A7R3P_EXEC_POLL_MS\s*\n\s*#\s*define\s+A7R3P_EXEC_POLL_MS\s+200u")
        self.assertRegex(h, r"#\s*ifndef\s+A7R3P_EXEC_TIMEOUT_MS\s*\n\s*#\s*define\s+A7R3P_EXEC_TIMEOUT_MS\s+600000u")
        # R3's loader constants differ and must never appear in executable code.
        r3 = ("0x0088D898", "0x0088D8B8", "0x004371B9", "0x004371AD",
              "0x88D898", "0x88D8B8", "0x4371B9", "0x4371AD")
        for p in (PORT / "a7r3a_port.h", PORT / "a7r3a_port.c",
                  PORT / "a7r3a_port_preload.c"):
            c = _code(p.read_text(encoding="utf-8"))
            for v in r3:
                self.assertNotIn(v, c, "%s uses R3 constant %s" % (p.name, v))

    def test_armed_gate_then_exec_trigger_then_oneshot_init_ensure_boot_order(self):
        g = _code((PORT / "a7r3a_port_preload.c").read_text(encoding="utf-8"))
        self.assertRegex(g, r"#ifndef\s+A7R3P_PRELOAD_ARMED\s*\n#\s*define\s+A7R3P_PRELOAD_ARMED\s+0")
        i_gate = g.index("if (A7R3P_PRELOAD_ARMED != 1)")
        i_ret = g.index("return -38;", i_gate)
        i_exec = g.index("a7r3p_a7r3a_wait_exec_trigger(&a7r3p_g_port_dev")
        i_try = g.index("a7r3p_a7r3a_try_init_once(&a7r3p_g_port_dev")
        i_fail18 = g.index(
            "return a7r3p_armed_smoke_finish(A7R3P_RES_ONESHOT_INIT_FAIL)")
        i_ens = g.index("a7r3p_a7r3a_ensure_tmp_bt(&a7r3p_g_port_dev)")
        i_boot = g.index("a7r3p_boot(&a7r3p_g_boot, &port)")
        self.assertLess(i_gate, i_ret)
        self.assertLess(i_ret, i_exec)
        self.assertLess(i_exec, i_try)
        self.assertLess(i_try, i_fail18)
        self.assertLess(i_fail18, i_ens)
        self.assertLess(i_ens, i_boot)
        # no Fsys/SD/boot call textually precedes the EXEC-trigger wait
        pre = g[i_ret:i_exec]
        for bad in ("a7r3p_a7r3a_wait_init(", "a7r3p_a7r3a_try_init_once(",
                    "a7r3p_a7r3a_active_mount_once(",
                    "a7r3p_a7r3a_ensure_tmp_bt(", "a7r3p_boot(",
                    "a7r3p_a7r3a_init(", "dlopen", "fsys_mount"):
            self.assertNotIn(bad, pre, bad)
        # the legacy polling wait / active Fsys_Mount are nowhere in the glue
        for bad in ("a7r3p_a7r3a_wait_init", "wait_init",
                    "a7r3p_a7r3a_active_mount_once", "active_mount",
                    "fsys_mount", "A7R3P_FSYS_MOUNT_DEV_PATH",
                    "A7R3P_FSYS_MOUNT_FLAGS"):
            self.assertNotIn(bad, g, bad)
        # the one-shot attempt is the only init-family call: exactly one call,
        # bounded by the atomic attempt guard above it.
        self.assertEqual(g.count("a7r3p_a7r3a_try_init_once("), 1)
        self.assertLess(i_ret, g.index("__atomic_exchange_n(&a7r3p_g_attempt_once"))
        self.assertLess(g.index("__atomic_exchange_n(&a7r3p_g_attempt_once"),
                        i_exec)
        # no early return -38 may appear before the ARMED gate check
        # (first occurrence of return -38 is the gate itself)
        self.assertEqual(g.count("return -38;"), 1)
        # refusal/timeout returns 17 without a marker; the smoke finish copies
        # the appended EXEC diagnostics from the BSS diag.
        self.assertIn("A7R3P_RES_NO_EXEC_TRIGGER", g)
        self.assertIn("A7R3P_EXEC_POLL_MS", g)
        self.assertIn("A7R3P_EXEC_TIMEOUT_MS", g)
        self.assertIn("static struct a7r3p_a7r3a_exec_diag a7r3p_g_exec_diag", g)
        # ARMED single-shot guard after the gate: repeated calls cannot re-run
        # the one-shot init/boot (the EXEC hook itself only sets a flag).
        self.assertIn("a7r3p_g_attempt_once", g)
        self.assertIn("A7R3P_RES_NOOP_ALREADY_ATTEMPTED", g)
        for fld in ("state", "rounds", "patch_cs", "hit_cs", "hit",
                    "hit_count", "wait_ms"):
            self.assertIn("a7r3p_g_exec_diag." + fld, g, fld)
            self.assertIn("d.exec_" + fld + " = a7r3p_g_exec_diag." + fld, g, fld)

    def test_exec_wait_only_reads_proc_checks_maps_and_patches_vtable(self):
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        body = _c_function_body(c, "int a7r3p_a7r3a_wait_exec_trigger(")
        for good in ("a7r3p_a7r3a_maps_load", "a7r3p_a7r3a_maps_writable",
                     "a7r3p_a7r3a_maps_readable",
                     "a7r3p_a7r3a_vu2_patch_words", "a7r3p_a7r3a_uptime_cs",
                     "__atomic_load_n(&a7r3p_g_exec_hit_flag",
                     "A7R3P_EXEC_STATE_HIT", "A7R3P_EXEC_STATE_REFUSED",
                     "A7R3P_EXEC_STATE_TIMEOUT", "A7R3P_EXEC_STATE_SLEEP_FAIL",
                     "A7R3P_VU2_SLEEP_FAIL", "a7r3p_sleep_ms_exact(poll_ms) != 0"):
            self.assertIn(good, body, good)
        for bad in ("dev->fsys", "a7r3p_a7r3a_init(", "a7r3p_a7r3a_select_drive",
                    "a7r3p_port_acquire", "a7r3p_a7r3a_ensure_tmp_bt",
                    "a7r3p_boot", "init_module", "dlopen", "open_retry",
                    "write_all_fd", "A7R3P_A7R3A_SYS_MOUNT"):
            self.assertNotIn(bad, body, bad)
        # in each round the EXEC flag is checked before any maps read
        self.assertLess(body.index("a7r3p_g_exec_hit_flag"),
                        body.index("a7r3p_a7r3a_maps_load(&dev->maps)"))
        # P1: both slot ranges must be maps_readable in the SAME snapshot
        # before the call that dereferences them.
        self.assertIn("if (patched &&", body)
        self.assertLess(body.index("if (patched &&"),
                        body.index("__atomic_load_n(&a7r3p_g_exec_hit_flag"))
        self.assertLess(body.index("a7r3p_a7r3a_maps_readable(&dev->maps"),
                        body.index("a7r3p_a7r3a_vu2_patch_words("))
        # P2: sleep failure returns immediately (no `(void)` ignored result)
        self.assertNotIn("(void)a7r3p_sleep_ms_exact(poll_ms)", body)
        self.assertIn("A7R3P_EXEC_STATE_SLEEP_FAIL;", body)
        self.assertIn("diag->last_rc = A7R3P_VU2_SLEEP_FAIL;", body)
        cls_body = _c_function_body(c, "int a7r3p_a7r3a_vu2_classify(")
        for bad in ("maps", "fsys", "a7r3p_sys", "dlopen"):
            self.assertNotIn(bad, cls_body, bad)
        patch_body = _c_function_body(c, "int a7r3p_a7r3a_vu2_patch_words(")
        for bad in ("maps", "fsys", "a7r3p_sys", "dlopen"):
            self.assertNotIn(bad, patch_body, bad)
        # writable==0 returns before any *dis/*ex read
        self.assertLess(patch_body.index("if (!writable)"),
                        patch_body.index("*dis"))
        self.assertLess(patch_body.index("if (!writable)"),
                        patch_body.index("*ex"))
        # R3 raw/half-relocated wait logic is present verbatim
        self.assertIn("if ((dis_raw || dis_ok) && (ex_raw || ex_ok))", cls_body)
        self.assertIn("return A7R3P_VU2_WAIT;", cls_body)
        self.assertIn("return A7R3P_VU2_PATCH;", cls_body)
        self.assertIn("return A7R3P_VU2_REFUSE;", cls_body)

    def test_hooks_are_thumb_attributed_pointer_verbatim_and_atomic_idempotent(self):
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        self.assertIn('target("thumb")', c)
        self.assertIn("A7R3P_THUMB_HOOK_ATTR int a7r3p_a7r3a_pre_dis_hook(void *self)", c)
        self.assertIn("A7R3P_THUMB_HOOK_ATTR int a7r3p_a7r3a_pre_exec_hook(void *self)", c)
        self.assertIn("(uint32_t)(uintptr_t)&a7r3p_a7r3a_pre_dis_hook", c)
        self.assertIn("(uint32_t)(uintptr_t)&a7r3p_a7r3a_pre_exec_hook", c)
        # no masking of the Thumb bit: the pointer is converted, not & ~1
        self.assertNotRegex(c, r"a7r3p_a7r3a_pre_(?:dis|exec)_hook\s*\)\s*&\s*~?1")
        self.assertIn("__atomic_store_n(&a7r3p_g_exec_hit_flag, 1u, __ATOMIC_RELEASE)", c)
        self.assertIn("__atomic_load_n(&a7r3p_g_exec_hit_flag, __ATOMIC_ACQUIRE)", c)
        self.assertIn("__atomic_fetch_add(&a7r3p_g_exec_hit_count", c)
        dis_body = _c_function_body(c, "int a7r3p_a7r3a_pre_dis_hook(")
        self.assertRegex(dis_body, r"return\s+0\s*;")
        self.assertNotIn("Bkup", dis_body)
        ex_body = _c_function_body(c, "int a7r3p_a7r3a_pre_exec_hook(")
        self.assertRegex(ex_body, r"return\s+1\s*;")
        self.assertNotIn("wait_init", ex_body)
        self.assertNotIn("a7r3p_boot", ex_body)
        self.assertNotIn("a7r3p_device_attempt", ex_body)
        self.assertNotIn("a7r3p_a7r3a_wait_exec_trigger", ex_body)

    def test_marker_writer_buffer_enlarged_bounded_and_exec_block_appended(self):
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        self.assertIn("char buf[2048];", c)
        self.assertNotIn("char buf[1024];", c)
        self.assertNotIn("char buf[512];", c)
        self.assertIn("a7r3p_buf_int", c)
        # no unbounded format_int(buf + n, ...) append remains
        self.assertNotIn("a7r3p_format_int(buf + n", c)
        body = _c_function_body(c, "int a7r3p_a7r3a_write_smoke_result_info(")
        for lit in ("EXEC_STATE=", "EXEC_ROUNDS=", "EXEC_PATCH_CS=",
                    "EXEC_HIT_CS=", "EXEC_HIT=", "EXEC_HIT_COUNT=",
                    "EXEC_WAIT_MS="):
            self.assertIn(lit, c, lit)
        # EXEC block comes after the retained timing block / TOTAL_MS
        self.assertLess(body.index("total_ms_literal"), body.index("exec_state_literal"))
        self.assertLess(body.index("exec_state_literal"), body.index("exec_wait_ms_literal"))
        # still fails closed (no tmpfs write) when the content would not fit
        self.assertLess(body.index("if (n >= (uint32_t)sizeof(buf))"),
                        body.index("a7r3p_tmp_bt_is_tmpfs()"))

    def test_exec_state_codes_and_marker_field_names_are_present(self):
        h = _code((PORT / "a7r3a_port.h").read_text(encoding="utf-8"))
        for name, val in (("A7R3P_EXEC_STATE_IDLE", "0u"),
                          ("A7R3P_EXEC_STATE_WAIT_MAP", "1u"),
                          ("A7R3P_EXEC_STATE_WAIT_RELOC", "2u"),
                          ("A7R3P_EXEC_STATE_PATCHED", "3u"),
                          ("A7R3P_EXEC_STATE_HIT", "4u"),
                          ("A7R3P_EXEC_STATE_REFUSED", "5u"),
                          ("A7R3P_EXEC_STATE_TIMEOUT", "6u"),
                          ("A7R3P_EXEC_STATE_SLEEP_FAIL", "7u")):
            self.assertRegex(h, r"#\s*define\s+%s\s+%s" % (name, val))
        self.assertRegex(h, r"#\s*define\s+A7R3P_VU2_SLEEP_FAIL\s+\(-4\)")
        self.assertIn("uintptr_t vu2_base;", h)
        self.assertIn("A7R3P_RES_NO_EXEC_TRIGGER 17", h)


class ActiveMountSourceAuditTests(unittest.TestCase):
    """Static evidence for the one-shot explicit-A Fsys_Mount experiment."""

    def test_fsys_mount_abi_field_appended_and_resolved_at_17121(self):
        h = _code((PORT / "a7r3a_port.h").read_text(encoding="utf-8"))
        self.assertRegex(
            h,
            r"typedef int \(\*a7r3p_fsys_mount_fn\)\(const char \*path, "
            r"uint32_t flags,\s*uint8_t \*out_letter, void \*boot_info\);")
        m = re.search(r"struct a7r3p_a7r3a_fsys_ops \{(.*?)\};", h, re.S)
        self.assertIsNotNone(m)
        ops = m.group(1)
        self.assertIn("fsys_mount;", ops)
        self.assertLess(ops.index("prfile_fsnext"), ops.index("fsys_mount;"))
        self.assertRegex(h, r"#\s*define\s+A7R3P_FSYS_OFF_MOUNT\s+0x00017121UL")
        self.assertRegex(h, r'#\s*define\s+A7R3P_FSYS_MOUNT_DEV_PATH\s+"/dev/mmcb"')
        self.assertRegex(h, r"#\s*define\s+A7R3P_FSYS_MOUNT_FLAGS\s+0x41000100u")
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        line = ("A7R3P_FSYS_FN(fsys_mount, a7r3p_fsys_mount_fn, "
                "A7R3P_FSYS_OFF_MOUNT);")
        self.assertEqual(c.count(line), 1)
        init_body = _c_function_body(c, "int a7r3p_a7r3a_init(")
        self.assertIn(line, init_body)

    def test_mount_helper_is_the_only_fsys_mount_call_site_and_is_one_shot(self):
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        helper = _c_function_body(
            c, "static int a7r3p_a7r3a_active_mount_once(")
        self.assertEqual(c.count("dev->fsys.fsys_mount("), 1)
        self.assertEqual(helper.count("dev->fsys.fsys_mount("), 1)
        wait = _c_function_body(c, "int a7r3p_a7r3a_wait_init(")
        self.assertEqual(wait.count("dev->fsys.fsys_mount("), 0)
        for tok in ("*mount_attempted != 0u", "dev->lock_poisoned",
                    "dev->selected != 0", "dev->fsys.get_mount_drives",
                    "dev->fsys.fsys_mount", "A7R3P_FSYS_MOUNT_DEV_PATH",
                    "A7R3P_FSYS_MOUNT_FLAGS", "&out_letter", "(void *)0",
                    "*mount_attempted = 1u", "diag->mount_before",
                    "diag->mount_rc", "diag->mount_letter",
                    "diag->mount_after_cs", "diag->mount_after"):
            self.assertIn(tok, helper, tok)
        # review gate: a FRESH mask is read; A present => return 0 before
        # *mount_attempted/diag fields/the Fsys_Mount call are touched.
        i_mask = helper.index("mask = dev->fsys.get_mount_drives();")
        i_gate = helper.index("if ((mask &")
        i_one = helper.index("*mount_attempted = 1u;")
        self.assertLess(i_mask, i_gate)
        self.assertLess(i_gate, i_one)
        gate = helper[i_gate:i_one]
        self.assertIn("A7R3P_A7R3A_SD_DRIVE_INDEX", gate)
        self.assertIn("!= 0u", gate)
        self.assertIn("return 0;", gate)

    def test_mount_attempt_placed_at_first_full_init_failure_and_before_early_probe(self):
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        wait = _c_function_body(c, "int a7r3p_a7r3a_wait_init(")
        i_l1 = wait.index("if (light_mode == 1u)")
        i_l2 = wait.index("} else if (light_mode == 2u)")
        i_skip = wait.index("if (!skip_full_init)")
        light1 = wait[i_l1:i_l2]
        light2 = wait[i_l2:i_skip]
        self.assertEqual(wait.count("a7r3p_a7r3a_active_mount_once("), 3)
        # (1) light_mode==1 fallback keeps the old ordering fix: helper call
        # before the early get_drv probe, gated by !mount_woke.
        i_call = light1.index("a7r3p_a7r3a_active_mount_once(")
        i_guard = light1.index("if (!mount_woke &&")
        i_early = light1.index("a7r3p_a7r3a_early_probe_a(dev)")
        self.assertLess(i_call, i_guard)
        self.assertLess(i_guard, i_early)
        self.assertIn("mount_woke = 1;", light1)
        self.assertIn("!mount_attempted", light1)
        self.assertIn("A7R3P_A7R3A_SD_DRIVE_INDEX", light1)
        self.assertIn("a7r3p_a7r3a_active_mount_once(", light1)
        # (2) review reachability: inside the light_mode==2 select_drive-only
        # retry, a detail10 return calls the helper IMMEDIATELY at that
        # transition (before light_mode=1 / the next round).
        self.assertEqual(light2.count("a7r3p_a7r3a_active_mount_once("), 1)
        i_m2_call = light2.index("a7r3p_a7r3a_active_mount_once(")
        m2_before = light2[max(0, i_m2_call - 500):i_m2_call]
        self.assertIn("A7R3P_INIT_DETAIL_GET_MOUNTS_EMPTY", m2_before)
        self.assertIn("mount_called", light2[i_m2_call:])
        self.assertLess(i_m2_call, light2.index("light_mode = 1u;"))
        self.assertIn("diag->mount_after", light2[i_m2_call:])
        # (3) after a FAILED FULL a7r3p_a7r3a_init(), right in the failure
        # handler (detail 10 OR detail 11), the helper is called BEFORE light
        # mode selection and before entering the retry loops.
        i_handler_call = wait.index("a7r3p_a7r3a_active_mount_once(", i_skip)
        before = wait[max(0, i_handler_call - 1400):i_handler_call]
        self.assertIn("A7R3P_INIT_DETAIL_GET_MOUNTS_EMPTY", before)
        self.assertIn("detail == 11u", before)
        self.assertIn("!dev->lock_poisoned", before)
        self.assertIn("!mount_attempted", before)
        self.assertIn("dev->fsys.fsys_mount", before)
        after = wait[i_handler_call:]
        i_next_mode = min(after.index("light_mode = 0u;"),
                          after.index("light_mode = 1u;"),
                          after.index("light_mode = 2u;"))
        self.assertGreater(i_next_mode, 0)
        self.assertIn("first_init_fail_detail = detail;", before)
        # detail 10: mount success (after mask has A) can set light_mode=0;
        # detail 11 keeps light_mode=2 (existing select_drive-only retries).
        self.assertIn("diag->mount_after", after[:i_next_mode])
        # light-mode iteration diagnostics
        self.assertIn("diag->first_light_mode = light_mode", wait)
        self.assertIn("diag->light_mode1_rounds++", wait)
        self.assertIn("diag->light_mode2_rounds++", wait)
        # no other device path or drive loop is introduced anywhere
        for lit in ("/dev/sda", "/dev/mmcblk", "/dev/block", "nflash"):
            self.assertNotIn(lit, c)
        # the mount helper/call is not in the hooks, the EXEC wait, or init
        for sig in ("A7R3P_THUMB_HOOK_ATTR int a7r3p_a7r3a_pre_dis_hook(",
                    "A7R3P_THUMB_HOOK_ATTR int a7r3p_a7r3a_pre_exec_hook(",
                    "int a7r3p_a7r3a_wait_exec_trigger(",
                    "int a7r3p_a7r3a_init("):
            body = _c_function_body(c, sig)
            self.assertNotIn("fsys_mount(", body)
            self.assertNotIn("active_mount_once(", body)
        for bad in ("A7R3P_FSYS_OFF_FORMAT", "Fsys_Format", "Fsys_Remount",
                    "Fsys_Unmount", "fsys_format", "fsys_remount",
                    "fsys_unmount"):
            self.assertNotIn(bad, c)
        self.assertIn("A7R3P_INIT_DETAIL_GET_MOUNTS_EMPTY", c)

    def test_mount_diag_fields_appended_and_marker_block_and_glue_copy(self):
        h = _code((PORT / "a7r3a_port.h").read_text(encoding="utf-8"))
        init_diag = re.search(r"struct a7r3p_a7r3a_init_diag \{(.*?)\};",
                              h, re.S).group(1)
        self.assertLess(init_diag.index("early_get_drv_ok_cs"),
                        init_diag.index("mount_attempted"))
        for f in ("mount_attempted", "mount_before", "mount_rc",
                  "mount_letter", "mount_after", "mount_after_cs",
                  "first_init_fail_detail", "first_light_mode",
                  "light_mode1_rounds", "light_mode2_rounds"):
            self.assertIn(f, init_diag)
        smoke = re.search(r"struct a7r3p_a7r3a_smoke_detail \{(.*?)\};",
                          h, re.S).group(1)
        self.assertLess(smoke.index("exec_wait_ms"), smoke.index("mount_attempted"))
        for f in ("mount_attempted", "mount_before", "mount_rc",
                  "mount_letter", "mount_after", "mount_after_cs",
                  "first_init_fail_detail", "first_light_mode",
                  "light_mode1_rounds", "light_mode2_rounds"):
            self.assertIn(f, smoke)
        self.assertLess(smoke.index("mount_after_cs"),
                        smoke.index("first_init_fail_detail"))
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        for lit in ('"MOUNT_ATTEMPTED="', '"MOUNT_BEFORE="', '"MOUNT_RC="',
                    '"MOUNT_LETTER="', '"MOUNT_AFTER="',
                    '"MOUNT_AFTER_CS="', '"FIRST_FAIL_DETAIL="',
                    '"FIRST_LIGHT_MODE="', '"LIGHT_MODE1_ROUNDS="',
                    '"LIGHT_MODE2_ROUNDS="'):
            self.assertIn(lit, c, lit)
        body = _c_function_body(c, "int a7r3p_a7r3a_write_smoke_result_info(")
        self.assertLess(body.index("exec_wait_ms_literal"),
                        body.index("mount_attempted_literal"))
        self.assertLess(body.index("mount_attempted_literal"),
                        body.index("mount_after_cs_literal"))
        self.assertLess(body.index("mount_after_cs_literal"),
                        body.index("first_fail_detail_literal"))
        self.assertLess(body.index("first_fail_detail_literal"),
                        body.index("light_mode2_rounds_literal"))
        g = _code((PORT / "a7r3a_port_preload.c").read_text(encoding="utf-8"))
        for f in ("mount_attempted", "mount_before", "mount_rc",
                  "mount_letter", "mount_after", "mount_after_cs",
                  "first_init_fail_detail", "first_light_mode",
                  "light_mode1_rounds", "light_mode2_rounds"):
            self.assertIn("d.%s = a7r3p_g_init_diag.%s;" % (f, f), g, f)


class OneShotSourceAuditTests(unittest.TestCase):
    """Static evidence for the minimal one-shot EXEC-triggered device path."""

    def test_result_code_18_and_oneshot_declaration_present(self):
        h = _code((PORT / "a7r3a_port.h").read_text(encoding="utf-8"))
        self.assertRegex(h, r"#\s*define\s+A7R3P_RES_ONESHOT_INIT_FAIL\s+18\b")
        for code in ("A7R3P_RES_FAIL_ENSURE_TMPFS 16",
                     "A7R3P_RES_NO_EXEC_TRIGGER 17",
                     "A7R3P_RES_ONESHOT_INIT_FAIL 18"):
            self.assertIn(code, h)
        self.assertIn(
            "int a7r3p_a7r3a_try_init_once(struct a7r3p_a7r3a_dev *dev,", h)
        self.assertIn("struct a7r3p_a7r3a_init_diag *diag);", h)
        # the legacy wait path is explicitly documented as host-test-only
        hraw = (PORT / "a7r3a_port.h").read_text(encoding="utf-8")
        self.assertIn("LEGACY / OFFLINE HOST TESTS ONLY", hraw)

    def test_try_init_once_body_is_one_init_call_and_no_legacy_or_mount_path(self):
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        body = _c_function_body(c, "int a7r3p_a7r3a_try_init_once(")
        # EXACTLY one a7r3p_a7r3a_init() call, no other init-family call
        self.assertEqual(body.count("a7r3p_a7r3a_init("), 1)
        self.assertEqual(body.count("a7r3p_a7r3a_init(dev)"), 1)
        self.assertRegex(body, r"if\s*\(\s*a7r3p_a7r3a_init\(dev\)\s*\)")
        # no retry loop, no legacy polling/light/early/mount path, no I/O.
        for bad in ("wait_init", "active_mount", "early_probe", "fsys_mount",
                    "get_mount_drives", "fsys.get_drv", "dev->fsys",
                    "select_drive", "map_load",
                    "maps_load", "a7r3p_a7r3a_grace_wait", "nanosleep", "sleep",
                    "ensure_tmp_bt", "a7r3p_boot", "init_module", "dlopen",
                    "for (", "while (", "goto", "a7r3p_sys", "->fsys",
                    "A7R3P_FSYS_"):
            self.assertNotIn(bad, body, bad)
        # only two failure returns (NULL-arg guard + the single failed init)
        # and exactly one success return
        self.assertEqual(body.count("return 0;"), 2)
        self.assertEqual(body.count("return 1;"), 1)
        # diagnostics required for the one-shot
        for tok in ("diag->attempts = 1u",
                    "diag->at_boot_cs = start_cs",
                    "diag->init_ready_cs = now_cs",
                    "diag->init_elapsed_ms = (now_cs - start_cs) * 10u",
                    "diag->last_init_fail_detail = a7r3p_init_fail_detail",
                    "diag->last_fail_stage = A7R3P_INIT_FAIL_INIT",
                    "diag->last_maps_flags",
                    "diag->poll_rounds = 0;",
                    "diag->light_checks = 0;",
                    "diag->early_get_drv_attempts = 0;",
                    "diag->mount_attempted = 0;"):
            self.assertIn(tok, body, tok)
        # the failure path (after the single init call) records and returns;
        # the only call it may make is the diagnostic uptime read.
        i_fail = body.index("diag->last_init_fail_detail = a7r3p_init_fail_detail")
        fail_part = body[body.index("return 1;", 0, i_fail):]
        self.assertIn("a7r3p_a7r3a_uptime_cs()", fail_part)
        for bad in ("a7r3p_a7r3a_init(", "a7r3p_a7r3a_select_drive",
                    "a7r3p_a7r3a_grace_wait", "ensure_tmp_bt", "a7r3p_boot",
                    "fsys_mount", "init_module", "dlopen"):
            self.assertNotIn(bad, fail_part, bad)

    def test_legacy_wait_init_and_active_mount_are_compiled_only_for_host_tests(self):
        raw = (PORT / "a7r3a_port.c").read_text(encoding="utf-8")
        begin = ("#ifdef A7R3P_PORT_HOST_TEST\n"
                 "/* Active one-shot Fsys_Mount experiment helper")
        end = ("#endif /* A7R3P_PORT_HOST_TEST: legacy wait_init/active_mount "
               "(offline only) */")
        self.assertIn(begin, raw)
        self.assertIn(end, raw)
        i_gate = raw.index(begin)
        i_end = raw.index(end)
        i_active = raw.index("static int a7r3p_a7r3a_active_mount_once(")
        i_wait = raw.index("int a7r3p_a7r3a_wait_init(struct a7r3p_a7r3a_dev *dev")
        i_try = raw.index("int a7r3p_a7r3a_try_init_once(struct a7r3p_a7r3a_dev *dev")
        self.assertLess(i_gate, i_active)
        self.assertLess(i_gate, i_wait)
        self.assertLess(i_wait, i_end)
        self.assertLess(i_end, i_try)
        # the one-shot function sits after the legacy #endif, not inside it
        self.assertNotIn("#if", raw[i_end:i_try])
        # the legacy early get_drv probe is also host-test-only
        self.assertRegex(raw,
                         r"#if defined\(A7R3P_PORT_HOST_TEST\) && A7R3P_EARLY_GET_DRV_PROBE")
        # fsys_mount is still resolved (address only) by init, but the only
        # call site remains inside the host-test-only legacy helper.
        self.assertEqual(raw.count("dev->fsys.fsys_mount("), 1)
        i_call = raw.index("dev->fsys.fsys_mount(")
        self.assertLess(i_gate, i_call)
        self.assertLess(i_call, i_end)
        self.assertEqual(raw[:i_gate].count("dev->fsys.fsys_mount("), 0)
        self.assertEqual(raw[i_end:].count("dev->fsys.fsys_mount("), 0)

    def test_post_exec_grace_delay_is_before_single_init_and_makes_no_fsys_calls(self):
        g = _code((PORT / "a7r3a_port_preload.c").read_text(encoding="utf-8"))
        self.assertRegex(
            g,
            r"#ifndef\s+A7R3P_PRELOAD_POST_EXEC_GRACE_MS\s*\n"
            r"#\s*define\s+A7R3P_PRELOAD_POST_EXEC_GRACE_MS\s+1500u\s*\n#endif")
        i_exec = g.index("a7r3p_a7r3a_wait_exec_trigger(&a7r3p_g_port_dev")
        i_delay = g.index("a7r3p_a7r3a_post_exec_delay(")
        i_try = g.index("a7r3p_a7r3a_try_init_once(&a7r3p_g_port_dev")
        self.assertLess(i_exec, i_delay)
        self.assertLess(i_delay, i_try)
        self.assertEqual(g.count("a7r3p_a7r3a_post_exec_delay("), 1)
        # Nothing Fsys/SD/boot-related between the EXEC wait and the one-shot
        # init other than the pure sleep helper call.
        seg = g[i_exec:i_try]
        for bad in ("a7r3p_a7r3a_init(", "fsys", "get_mount_drives",
                    "get_drv", "get_mutex", "unlock_dev", "set_ctx",
                    "ensure_tmp_bt", "a7r3p_boot", "dlopen",
                    "init_module", "wait_init", "active_mount"):
            self.assertNotIn(bad, seg, bad)
        self.assertIn("a7r3p_g_post_exec_delay_ms = A7R3P_PRELOAD_POST_EXEC_GRACE_MS",
                      g)
        self.assertIn("a7r3p_g_post_exec_delay_rc = (int32_t)a7r3p_a7r3a_post_exec_delay(",
                      g)
        # the pure delay helper itself: one a7r3p_sleep_ms_exact call only
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        body = _c_function_body(c, "int a7r3p_a7r3a_post_exec_delay(")
        self.assertEqual(body.count("a7r3p_sleep_ms_exact(ms)"), 1)
        for bad in ("fsys", "maps", "dev", "a7r3p_sys", "open", "read",
                    "write", "mount", "init_module", "dlopen"):
            self.assertNotIn(bad, body, bad)
        # the grace info is written into init_diag after try_init_once cleared it
        self.assertLess(i_try, g.index("a7r3p_g_init_diag.post_exec_delay_ms ="))
        self.assertIn("a7r3p_g_init_diag.post_exec_delay_rc =", g)

    def test_acquire_snapshot_reports_exact_step_and_raw_values_without_extra_calls(self):
        h = _code((PORT / "a7r3a_port.h").read_text(encoding="utf-8"))
        for name, val in (
                ("A7R3P_ACQ_FAIL_NONE", "0u"),
                ("A7R3P_ACQ_FAIL_GET_DRV", "1u"),
                ("A7R3P_ACQ_FAIL_DRV_READABLE", "2u"),
                ("A7R3P_ACQ_FAIL_NAME_READ", "3u"),
                ("A7R3P_ACQ_FAIL_GET_MUTEX", "4u"),
                ("A7R3P_ACQ_FAIL_NAMELEN", "5u"),
                ("A7R3P_ACQ_FAIL_FS_TYPE_READ", "6u"),
                ("A7R3P_ACQ_FAIL_DRIVE_ALLOWED", "7u"),
                ("A7R3P_ACQ_FAIL_STATE_PTR_READ", "8u"),
                ("A7R3P_ACQ_FAIL_STATE_PTR", "9u"),
                ("A7R3P_ACQ_FAIL_STATE_BUSY", "10u"),
                ("A7R3P_ACQ_FAIL_CTX_PTR_READ", "11u"),
                ("A7R3P_ACQ_FAIL_CTX_PTR", "12u"),
                ("A7R3P_ACQ_FAIL_PF_READ", "13u"),
                ("A7R3P_ACQ_FAIL_PF_MISMATCH", "14u"),
                ("A7R3P_ACQ_FAIL_RELEASE", "15u"),
                ("A7R3P_ACQ_FAIL_PRECOND", "16u"),
                ("A7R3P_ACQ_FAIL_MAPS", "17u"),
                ("A7R3P_SEL_FAIL_NONE", "0u"),
                ("A7R3P_SEL_FAIL_POISONED", "1u"),
                ("A7R3P_SEL_FAIL_FAT", "2u"),
                ("A7R3P_SEL_FAIL_OPS", "3u"),
                ("A7R3P_SEL_FAIL_MAPS", "4u"),
                ("A7R3P_SEL_FAIL_NO_A", "5u"),
                ("A7R3P_SEL_FAIL_ACQUIRE", "6u"),
                ("A7R3P_SEL_FAIL_RELEASE", "7u")):
            self.assertRegex(h, r"#\s*define\s+%s\s+%s\b" % (name, val))
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        acq = _c_function_body(c, "static int a7r3p_port_acquire(")
        sel = _c_function_body(c, "int a7r3p_a7r3a_select_drive(")
        for name in ("GET_DRV", "DRV_READABLE", "NAME_READ", "GET_MUTEX",
                     "NAMELEN", "FS_TYPE_READ", "DRIVE_ALLOWED",
                     "STATE_PTR_READ", "STATE_PTR", "STATE_BUSY",
                     "CTX_PTR_READ", "CTX_PTR", "PF_READ",
                     "PRECOND", "MAPS"):
            self.assertIn("dev->acquire_fail_step = A7R3P_ACQ_FAIL_" + name,
                          acq, name)
        # PF mismatch is no longer a failure (R3 fallback to drive letter).
        self.assertNotIn("A7R3P_ACQ_FAIL_PF_MISMATCH", acq)
        self.assertIn("if (pf < 'A' || pf > 'Z')", acq)
        self.assertIn("pf = letter;", acq)
        for name in ("POISONED", "FAT", "OPS", "MAPS", "NO_A", "ACQUIRE",
                     "RELEASE"):
            self.assertIn("dev->select_fail_step = A7R3P_SEL_FAIL_" + name,
                          sel, name)
        for fld in ("acquire_get_drv_rc", "acquire_drv_ptr",
                    "acquire_mutex_id", "acquire_fs_type", "acquire_pf",
                    "acquire_name_len", "acquire_state_word",
                    "acquire_ctx_ptr", "acquire_letter"):
            self.assertIn("dev->" + fld, acq, fld)
        for fld in ("scan_bit_count", "scan_mask"):
            self.assertIn("dev->" + fld, sel, fld)
        # no extra Fsys/memory-probe call added: the exact same single calls
        # per acquire remain (release/early probe bodies excluded).
        self.assertEqual(acq.count("dev->fsys.get_drv("), 1)
        self.assertEqual(acq.count("dev->fsys.get_mutex("), 1)
        self.assertEqual(acq.count("dev->fsys.set_ctx("), 1)
        self.assertEqual(acq.count("dev->fsys.get_mount_drives("), 0)
        self.assertEqual(acq.count("dev->fsys.unlock_dev("), 0)
        self.assertEqual(sel.count("dev->fsys.get_mount_drives("), 1)
        self.assertEqual(sel.count("a7r3p_port_acquire("), 1)
        # try_init_once copies the snapshot on both branches via the helper
        body = _c_function_body(c, "int a7r3p_a7r3a_try_init_once(")
        self.assertEqual(body.count("a7r3p_a7r3a_copy_acquire_diag(dev, diag)"), 2)
        helper = _c_function_body(c, "static void a7r3p_a7r3a_copy_acquire_diag(")
        for fld in ("select_fail_step", "acquire_fail_step",
                    "acquire_get_drv_rc", "acquire_drv_ptr",
                    "acquire_mutex_id", "acquire_fs_type", "acquire_pf",
                    "acquire_name_len", "acquire_state_word",
                    "acquire_ctx_ptr"):
            self.assertIn("diag->" + fld + " = dev->" + fld, helper, fld)
        self.assertIn("diag->acquire_lock_poisoned = dev->lock_poisoned ? 1u : 0u;",
                      helper)
        for fld in ("acquire_letter", "scan_bit_count", "scan_mask"):
            self.assertIn("diag->%s = dev->%s;" % (fld, fld), helper, fld)
        self.assertIn("diag->selected_letter = (uint32_t)(uint8_t)dev->drive_letter;",
                      helper)
        self.assertIn("diag->selected_pf = (uint32_t)(uint8_t)dev->pf_letter;",
                      helper)
        # the acquire snapshot is reset at the start of select_drive/acquire
        self.assertIn("a7r3p_acquire_snapshot_reset(dev);", sel)
        self.assertIn("a7r3p_acquire_snapshot_reset(dev);", acq)
        # glue copies every new diag field into smoke_detail and the marker
        g = _code((PORT / "a7r3a_port_preload.c").read_text(encoding="utf-8"))
        for fld in ("select_fail_step", "acquire_fail_step",
                    "acquire_get_drv_rc", "acquire_drv_ptr",
                    "acquire_mutex_id", "acquire_fs_type", "acquire_pf",
                    "acquire_name_len", "acquire_state_word",
                    "acquire_ctx_ptr", "acquire_lock_poisoned",
                    "post_exec_delay_ms", "post_exec_delay_rc",
                    "acquire_letter", "selected_letter", "selected_pf",
                    "scan_bit_count", "scan_mask"):
            self.assertIn("d.%s = a7r3p_g_init_diag.%s;" % (fld, fld), g, fld)
        for lit in ('"ACQ_FAIL_STEP="', '"SEL_FAIL_STEP="', '"ACQ_GET_DRV_RC="',
                    '"ACQ_DRV_PTR="', '"ACQ_MUTEX_ID="', '"ACQ_FS_TYPE="',
                    '"ACQ_PF="', '"ACQ_NAME_LEN="', '"ACQ_STATE_WORD="',
                    '"ACQ_CTX_PTR="', '"ACQ_LOCK_POISONED="',
                    '"POST_EXEC_DELAY_MS="', '"POST_EXEC_DELAY_RC="',
                    '"ACQ_LETTER="', '"SELECTED_LETTER="', '"SELECTED_PF="',
                    '"SCAN_BIT_COUNT="', '"SCAN_MASK="'):
            self.assertIn(lit, c, lit)

    def test_select_drive_scans_every_mask_bit_and_continues_past_rejects(self):
        c = _code((PORT / "a7r3a_port.c").read_text(encoding="utf-8"))
        sel = _c_function_body(c, "int a7r3p_a7r3a_select_drive(")
        self.assertIn("for (idx = 0u; idx <= 25u; idx++)", sel)
        self.assertIn("if ((mask & (1u << idx)) == 0u)", sel)
        self.assertIn("letter = (char)('A' + idx);", sel)
        self.assertIn("dev->scan_bit_count++;", sel)
        # failed acquire: continue scanning unless the port got poisoned
        self.assertIn("if (dev->lock_poisoned) {", sel)
        self.assertIn("continue;", sel)
        # actual selected letter/PF assigned from the scan (no hardcoded A/E)
        self.assertIn("dev->drive_index = (int)idx;", sel)
        self.assertIn("dev->drive_letter = letter;", sel)
        self.assertIn("dev->pf_letter = pf;", sel)
        self.assertNotIn("A7R3P_A7R3A_SD_DRIVE_LETTER", sel)
        self.assertNotIn("A7R3P_A7R3A_SD_DRIVE_INDEX", sel)
        self.assertNotIn("A7R3P_A7R3A_SD_PF_LETTER", sel)
        # select_drive does no file I/O at all (only acquire Fsys validation)
        for bad in ("fopen(", "fread(", "fwrite(", "fsfirst(", "fsnext(",
                    "fsync("):
            self.assertNotIn(bad, sel, bad)
        self.assertIn("dev->scan_mask = mask;", sel)
        # dir_has no longer requires drive A / PF E; it validates the chosen
        # drive via drive_is_allowed + A..Z PF range.
        dir_body = _c_function_body(c, "static int a7r3p_dir_has(")
        self.assertIn("a7r3p_a7r3a_drive_is_allowed(dev)", dir_body)
        self.assertNotIn("A7R3P_A7R3A_SD_DRIVE_LETTER", dir_body)
        self.assertNotIn("A7R3P_A7R3A_SD_PF_LETTER", dir_body)


# --------------------------------------------------------------------------
# ARM compile-only artifacts (NEVER executed)
# --------------------------------------------------------------------------
_ARM = {}


DT_RELCOUNT = 0x6FFFFFFA
DT_RELACOUNT = 0x6FFFFFF9
DT_DEBUG = 21


def _elf_dynamic_tags(data: bytes):
    secs = loader_tests._elf32_sections(data)
    dyn = next(s for s in secs if s["name"] == ".dynamic")
    out = []
    for i in range(dyn["size"] // 8):
        tag, val = struct.unpack_from("<iI", data, dyn["offset"] + i * 8)
        if tag == 0:
            break
        out.append((tag, val))
    return out


def _patch_dt_relcount_to_debug(path: Path) -> None:
    """Mirror build.ps1/so_doctor.py: lld emits DT_RELCOUNT, old glibc 2.11.2
    dlopen mishandles it (the working addon pipeline rewrites it to DT_DEBUG,
    ignored for a DSO).  This keeps our preload DSOs on the proven pipeline."""
    data = bytearray(path.read_bytes())
    secs = loader_tests._elf32_sections(bytes(data))
    dyn = next(s for s in secs if s["name"] == ".dynamic")
    hits = 0
    for i in range(dyn["size"] // 8):
        off = dyn["offset"] + i * 8
        tag, _val = struct.unpack_from("<iI", data, off)
        if tag == 0:
            break
        if tag == DT_RELCOUNT:
            struct.pack_into("<i", data, off, DT_DEBUG)
            hits += 1
        elif tag == DT_RELACOUNT:
            raise AssertionError("unexpected DT_RELACOUNT in ARM DSO")
    if hits != 1:
        raise AssertionError(f"expected exactly one DT_RELCOUNT, found {hits}")
    patched = bytes(data)
    tags = dict(_elf_dynamic_tags(patched))
    if DT_RELCOUNT in tags or tags.get(DT_DEBUG) is None:
        raise AssertionError("DT_RELCOUNT -> DT_DEBUG patch did not stick")
    path.write_bytes(patched)


def build_arm():
    if "dso" in _ARM:
        return _ARM
    zig = loader_tests._find_zig()
    if not zig:
        raise unittest.SkipTest("no zig compiler found (set ZIG_EXE)")
    BUILD.mkdir(parents=True, exist_ok=True)
    dso = BUILD / "a7r3_persist_preload_worker_port.so"
    armed = BUILD / "a7r3_persist_preload_worker_port_armed_smoke.so"
    obj = BUILD / "a7r3a_port.o"
    common = [zig, "cc", "-target", "arm-linux-gnueabi", "-mcpu=cortex_a9",
              "-mfloat-abi=soft", "-fPIC", "-ffreestanding", "-fno-builtin",
              "-fno-stack-protector", "-fno-asynchronous-unwind-tables",
              "-fno-unwind-tables", "-fvisibility=hidden", "-O2", "-Wall",
              "-Wextra", "-Werror", "-I", str(PERSIST), "-I", str(PORT)]
    preload_srcs = [
        str(PERSIST / "preload" / "a7r3_persist_preload.c"),
        str(PORT / "a7r3a_port_preload.c"),
        str(PORT / "a7r3a_port.c"),
        str(PERSIST / "persist_policy.c"),
        str(PERSIST / "persist_format.c"),
        str(PERSIST / "sha256.c"),
    ]
    env = _zig_env()
    # Mirror the proven addon build (build.ps1): link the sysroot libs on the
    # command line so weak undefined function references get their proper
    # STT_FUNC symbol type, while --as-needed still leaves DT_NEEDED empty.
    sys_libs = [str(ROOT / "sysroot" / x) for x in
                ("libc-2.11.2.so", "libdl-2.11.2.so", "libpthread-2.11.2.so")]
    # Only compile; never execute any ARM output.
    cmd = common + ["-shared", "-nostdlib",
                    "-DA7R3P_PRELOAD_ENABLE_WORKER=1",
                    "-DA7R3P_PRELOAD_EXTERNAL_DEVICE_PORT=1",
                    "-DA7R3P_PRELOAD_WAIT_MS=1000u",
                    "-DA7R3P_EARLY_GET_DRV_PROBE=1",
                    "-DA7R3P_PRELOAD_ARMED=0",
                    "-Wl,--no-gc-sections",
                    "-Wl,-soname,a7r3_persist_preload_worker_port.so",
                    "-o", str(dso)] + preload_srcs + sys_libs
    p = subprocess.run(cmd, capture_output=True, text=True, errors="replace",
                       env=env, timeout=900)
    if p.returncode != 0:
        raise AssertionError("ARM preload compile failed:\n" + p.stdout[-4000:] + p.stderr[-4000:])
    # Separate ARMED smoke artifact: same sources, A7R3P_PRELOAD_ARMED=1.
    # Offline only; never executed.  On the current layout (only R1_WRITE.TXT,
    # no STATE/SLOT manifests) the policy must return NOOP_NO_VALID_SLOT=5 and
    # the glue writes ARMED_RC=5 to /tmp_bt (RAM), with no SD/STATE write,
    # no init_module and no dlopen.
    cmd = common + ["-shared", "-nostdlib",
                    "-DA7R3P_PRELOAD_ENABLE_WORKER=1",
                    "-DA7R3P_PRELOAD_EXTERNAL_DEVICE_PORT=1",
                    "-DA7R3P_PRELOAD_WAIT_MS=1000u",
                    "-DA7R3P_EARLY_GET_DRV_PROBE=1",
                    "-DA7R3P_PRELOAD_ARMED=1",
                    "-Wl,--no-gc-sections",
                    "-Wl,-soname,a7r3_persist_preload_worker_port_armed_smoke.so",
                    "-o", str(armed)] + preload_srcs + sys_libs
    p = subprocess.run(cmd, capture_output=True, text=True, errors="replace",
                       env=env, timeout=900)
    if p.returncode != 0:
        raise AssertionError("ARM ARMED smoke compile failed:\n" + p.stdout[-4000:] + p.stderr[-4000:])
    # Known glibc 2.11.2 dlopen issue in the repo's addon pipeline: lld emits
    # DT_RELCOUNT for the leading relative relocations; rewrite that tag to
    # DT_DEBUG (ignored for a DSO), exactly as build.ps1/tools/so_doctor.py do.
    # Without this, the one non-relative R_ARM_GLOB_DAT (pthread_create) is the
    # sole entry after the relative block and may be skipped by the old loader,
    # leaving the weak GOT slot 0 -> the constructor silently starts no worker.
    for path in (dso, armed):
        _patch_dt_relcount_to_debug(path)
    cmd = common + ["-c", str(PORT / "a7r3a_port.c"), "-o", str(obj)]
    p = subprocess.run(cmd, capture_output=True, text=True, errors="replace",
                       env=env, timeout=900)
    if p.returncode != 0:
        raise AssertionError("ARM port object compile failed:\n" + p.stdout[-4000:] + p.stderr[-4000:])
    _ARM.update({"dso": dso, "armed_smoke": armed, "obj": obj})
    return _ARM


def _symbols_info(data: bytes):
    """Yield (name, bind, type, shndx) from ELF32 .dynsym."""
    secs = loader_tests._elf32_sections(data)
    by_name = {s["name"]: s for s in secs}
    sym = by_name.get(".dynsym")
    if not sym:
        return []
    strsec = secs[sym["link"]]
    strtab = data[strsec["offset"]:strsec["offset"] + strsec["size"]]
    out = []
    for i in range(sym["size"] // 16):
        st_name, value, size, info, other, shndx = struct.unpack_from(
            "<IIIBBH", data, sym["offset"] + i * 16)
        if st_name == 0:
            continue
        end = strtab.find(b"\0", st_name)
        out.append((strtab[st_name:end].decode("ascii", "replace"),
                    info >> 4, info & 0xF, shndx, value))
    return out


def _symtab_info(data: bytes):
    """Return {name: {value,size,type,shndx}} from ELF32 .symtab (DSO/object).

    The ARM test artifacts keep their `.symtab`; values are DSO-relative VAs
    (for the dlopen'd candidate the mapping base is the first mapping of the
    loaded object, so `base + value` is the in-process address).  Thumb
    function symbols carry bit0=1 in st_value.
    """
    secs = loader_tests._elf32_sections(data)
    by_name = {s["name"]: s for s in secs}
    sym = by_name.get(".symtab")
    if not sym:
        return {}
    strsec = secs[sym["link"]]
    strtab = data[strsec["offset"]:strsec["offset"] + strsec["size"]]
    out = {}
    for i in range(sym["size"] // 16):
        st_name, value, size, info, other, shndx = struct.unpack_from(
            "<IIIBBH", data, sym["offset"] + i * 16)
        if st_name == 0:
            continue
        end = strtab.find(b"\0", st_name)
        name = strtab[st_name:end].decode("ascii", "replace")
        out[name] = {"value": value, "size": size, "type": info & 0xF,
                     "shndx": shndx}
    return out


class ArmArtifactTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.arm = build_arm()
        cls.dso = cls.arm["dso"]
        cls.armed = cls.arm["armed_smoke"]
        cls.obj = cls.arm["obj"]
        cls.data = cls.dso.read_bytes()
        cls.armed_data = cls.armed.read_bytes()
        # Machine-readable artifact report (build output; not a device asset).
        report = {
            "note": "OFFLINE compile-only ARM candidates. Not run on a camera; not installable. "
                    "FAT default=0x03 and A-drive PF='E' are measured read-only. "
                    "Default candidate is linked with the preload worker but A7R3P_PRELOAD_ARMED=0 "
                    "(device_attempt returns -38, no I/O). Separate armed_smoke artifact is built "
                    "with A7R3P_PRELOAD_ARMED=1 for a future user-approved single RAM smoke only; "
                    "it is NOT approved or run. THIS BUILD = MINIMAL ONE-SHOT device path: after the "
                    "EXEC hit the glue calls a7r3p_a7r3a_try_init_once() exactly once; init failure "
                    "stops immediately with in-RAM A7R3P_RES_ONESHOT_INIT_FAIL=18 (no retry/light "
                    "modes/early get_drv/Fsys_Mount/ensure/boot). The legacy wait_init/active-mount "
                    "code is host-test-only (A7R3P_PORT_HOST_TEST) and absent from the ARM DSOs.",
            "generated_by": "tests/test_persist_port.py",
            "candidate_loader": {
                "default_armed": 0,
                "worker_enabled_compile": 1,
                "preload_wait_ms": 1000,
                "init_poll_ms": 200,
                "init_timeout_ms": 360000,
                "grace_ms": 30000,
                "early_get_drv_probe": 1,
                "experimental": True,
                "fat_fs_type": 3,
                "sd_drive_letter": "A",
                "sd_pf_letter": "E",
                # MINIMAL ONE-SHOT device path (this build's device path):
                # after EXEC the glue calls a7r3p_a7r3a_try_init_once() once;
                # failure -> rc 18, no retry/light/early/mount/ensure/boot.
                "oneshot": {
                    "enabled": True,
                    "function": "a7r3p_a7r3a_try_init_once",
                    "init_calls_per_exec_hit": 1,
                    "retry": False,
                    "light_modes": False,
                    "early_get_drv": False,
                    "fsys_mount": False,
                    "on_init_fail_rc": 18,
                    "writes_marker_without_tmpfs": False,
                    "legacy_wait_init_compiled_in_arm": False,
                    "legacy_active_mount_compiled_in_arm": False,
                    "post_exec_grace_ms": 1500,
                    "post_exec_grace_no_fsys": True,
                    "post_exec_grace_before_single_init": True,
                    "acquire_failure_snapshot": True,
                    "acquire_fail_step_codes": (
                        "0 none; 1 get_drv rc/nonnull; 2 drv readable; 3 name read; "
                        "4 get_mutex<0; 5 namelen; 6 fs_type read; 7 drive_allowed; "
                        "8 state_ptr read; 9 state_ptr null/unreadable; 10 state busy; "
                        "11 ctx ptr read; 12 ctx null/unreadable; 13 pf read; "
                        "14 reserved legacy (R3 PF fallback no longer raises it); "
                        "15 release fail; 16 preconditions; "
                        "17 acquire maps_load fail"),
                    "drive_letter_scan": {
                        "enabled": True,
                        "iterates": "all set bits of get_mount_drives() mask, ascending 0..25 (A..Z)",
                        "candidate_validation": "a7r3p_port_acquire(letter): get_drv/get_mutex/name/fs_type/state/ctx reads only",
                        "selected": "first candidate passing drive_allowed: /dev/mmc* + fs_type==3 (+ state/ctx/mutex checks)",
                        "rejected_candidates": "unlocked and scan continues; a get_mutex<0/poison stops the scan (detail12)",
                        "all_rejected": "detail11, select_fail_step=6, snapshot = last failed candidate",
                        "pf_rule": "R3: pf=drv+0x0a if 'A'..'Z' else candidate drive letter; no fixed 'E' requirement",
                        "no_file_io_on_candidates": True,
                        "new_diag_fields": "acquire_letter, selected_letter, selected_pf, scan_bit_count, scan_mask",
                    },
                    "in_ram_fail_rc_symbol": "a7r3p_g_smoke_last_rc",
                    "diag_symbol": "a7r3p_g_init_diag",
                    "diag_layout": (
                        "attempts@0 poll_rounds@4 last_fail_stage@8 "
                        "last_maps_flags@12 at_boot_cs@16 init_ready_cs@20 "
                        "init_elapsed_ms@24 last_init_fail_detail@28 "
                        "light_checks@32 early_get_drv_attempts@36 "
                        "early_get_drv_ok@40 early_get_drv_ok_cs@44 "
                        "mount_attempted@48 mount_before@52 mount_rc@56 "
                        "mount_letter@60 mount_after@64 mount_after_cs@68 "
                        "first_init_fail_detail@72 first_light_mode@76 "
                        "light_mode1_rounds@80 light_mode2_rounds@84 "
                        "select_fail_step@88 acquire_fail_step@92 "
                        "acquire_get_drv_rc@96 acquire_drv_ptr@100 "
                        "acquire_mutex_id@104 acquire_fs_type@108 acquire_pf@112 "
                        "acquire_name_len@116 acquire_state_word@120 "
                        "acquire_ctx_ptr@124 acquire_lock_poisoned@128 "
                        "post_exec_delay_ms@132 post_exec_delay_rc@136 "
                        "acquire_letter@140 selected_letter@144 selected_pf@148 "
                        "scan_bit_count@152 scan_mask@156 (size 160)"),
                    "smoke_detail_layout": (
                        "old fields 0..127 unchanged; select_fail_step@128 "
                        "acquire_fail_step@132 acquire_get_drv_rc@136 "
                        "acquire_drv_ptr@140 acquire_mutex_id@144 "
                        "acquire_fs_type@148 acquire_pf@152 acquire_name_len@156 "
                        "acquire_state_word@160 acquire_ctx_ptr@164 "
                        "acquire_lock_poisoned@168 post_exec_delay_ms@172 "
                        "post_exec_delay_rc@176 acquire_letter@180 "
                        "selected_letter@184 selected_pf@188 "
                        "scan_bit_count@192 scan_mask@196 (size 200)"),
                    "marker_buffer_bytes": 2048,
                    "marker_max_bytes": 1241,
                },
                # These two values are retained only for the legacy host-test
                # wait_init (compiled only with A7R3P_PORT_HOST_TEST).  The
                # one-shot device path uses neither: no polling, no timeout.
                "legacy_init_poll": {
                    "scope": "host-test-only (A7R3P_PORT_HOST_TEST); compiled out of the ARM DSO",
                    "init_poll_ms": 200,
                    "init_timeout_ms": 360000,
                    "early_get_drv_probe": 1,
                },
                "armed_smoke": {
                    "armed": 1,
                    "expected_no_valid_rc": 5,
                    "result_path": "/tmp_bt/a7r3_persist_smoke_result.txt",
                    "result_prefix": "ARMED_RC=",
                    "not_run": True,
                    "expected_no_valid_rc_scope": (
                        "EMPTY FIXTURE ONLY: SD with no STATE.BIN and no SLOT "
                        "manifests. NEVER with a valid SLOT_A/STATE OK SD (the "
                        "current camera SD): after EXEC the worker would run "
                        "the full STATE/FL4/dlopen path."),
                },
                # EXEC-triggered ARMED preload (A7R3A viewUnified2 slots):
                # offline only, NOT device tested.  The ARMED worker now
                # waits for the EXEC hook before any Fsys init / SD access.
                "exec_trigger": {
                    "armed_only": True,
                    "device_tested": False,
                    "poll_ms": 200,
                    "timeout_ms": 600000,
                    "timeout_scope": "arming phase (mapping+relocation+patch); hit wait after PATCHED is unbounded",
                    "vu2_slot_dis_va": "0x0088D9E0",
                    "vu2_slot_exec_va": "0x0088DA00",
                    "vu2_stock_dis": "0x004372ED",
                    "vu2_stock_exec": "0x004372E1",
                    "no_fsys_sd_fl4_dlopen_before_hit": True,
                    "slot_readable_checked_before_deref": True,
                    "hit_requires_patched": True,
                    "sleep_failure_state": 7,
                    "sleep_failure_last_rc": -4,
                    "readable_but_unwritable": "UNWRITABLE(-1) -> REFUSED",
                    "unreadable_slots": "unreadable: no deref; bounded WAIT_MAP -> TIMEOUT",
                    "marker_fields": ["EXEC_STATE", "EXEC_ROUNDS", "EXEC_PATCH_CS",
                                      "EXEC_HIT_CS", "EXEC_HIT", "EXEC_HIT_COUNT",
                                      "EXEC_WAIT_MS"],
                    "no_exec_trigger_rc": 17,
                },
                # Active one-shot Fsys_Mount experiment (after EXEC hit, only
                # in the detail-10 light wait, only when the A bit is absent).
                # NOT device tested as of this build; a normal mount may
                # legitimately write FAT metadata.
                "active_mount": {
                    "scope": "LEGACY host-test-only; compiled out of the ARM device DSO; not reachable from the one-shot device glue",
                    "device_tested": False,
                    "api": "Fsys_Mount",
                    "fsys_offset": "0x00017121",
                    "device_path": "/dev/mmcb",
                    "flags": "0x41000100",
                    "flags_note": "('A'<<24) | 0x100 production GREC/recovery option",
                    "max_calls_per_wait_init": 1,
                    "trigger_condition": "after EXEC hit; full init already failed detail10; get_mount_drives lacks A; not tried yet",
                    "outer_fsys_lock_held": False,
                    "may_write_fat_metadata": True,
                    "no_retry_format_unmount": True,
                    "marker_fields": ["MOUNT_ATTEMPTED", "MOUNT_BEFORE", "MOUNT_RC",
                                      "MOUNT_LETTER", "MOUNT_AFTER", "MOUNT_AFTER_CS"],
                    "on_error_or_no_a_after": "existing fail-closed light wait/timeout; no unsafe success",
                },
            },
            "artifacts": [
                {"path": str(cls.dso.relative_to(ROOT)).replace("\\", "/"),
                 "role": "ARM EABI candidate: existing preload worker + policy + format + original device-port code (unarmed by default; compile-only)",
                 "target": "arm-linux-gnueabi / cortex_a9 / soft-float",
                 "size": len(cls.data),
                 "sha256": hashlib.sha256(cls.data).hexdigest()},
                {"path": str(cls.armed.relative_to(ROOT)).replace("\\", "/"),
                 "role": "ARM EABI ARMED SMOKE candidate (A7R3P_PRELOAD_ARMED=1): same worker+policy+format+port, expected NOOP_NO_VALID_SLOT on an EMPTY fixture only (never a valid SLOT_A/STATE OK SD); compile-only, not approved/run",
                 "target": "arm-linux-gnueabi / cortex_a9 / soft-float",
                 "size": len(cls.armed_data),
                 "sha256": hashlib.sha256(cls.armed_data).hexdigest()},
                {"path": str(cls.obj.relative_to(ROOT)).replace("\\", "/"),
                 "role": "ARM EABI device-port relocatable object (compile-only)",
                 "target": "arm-linux-gnueabi / cortex_a9 / soft-float",
                 "size": cls.obj.stat().st_size,
                 "sha256": hashlib.sha256(cls.obj.read_bytes()).hexdigest()},
            ],
        }
        # Record DSO-relative symbol offsets for /proc/<pid>/mem diagnostics.
        armed_syms = _symtab_info(cls.armed_data)
        want_syms = (
            "a7r3p_g_exec_diag", "a7r3p_g_exec_hit_flag",
            "a7r3p_g_exec_hit_count", "a7r3p_g_init_diag",
            "a7r3p_g_port_dev", "a7r3p_g_smoke_last_rc",
            "a7r3p_g_smoke_total_ms", "a7r3p_g_entry_cs",
            "a7r3p_g_init_ready", "a7r3p_g_boot",
            "a7r3p_g_attempt_once",
            "a7r3p_a7r3a_pre_dis_hook", "a7r3p_a7r3a_pre_exec_hook",
            "a7r3p_a7r3a_vu2_classify", "a7r3p_a7r3a_vu2_patch_words",
            "a7r3p_a7r3a_wait_exec_trigger",
            # minimal one-shot device init (this build's device path)
            "a7r3p_a7r3a_try_init_once", "a7r3p_a7r3a_init",
            # drive-letter scan (2026-12-23c)
            "a7r3p_a7r3a_select_drive", "a7r3p_port_acquire",
            # post-EXEC no-Fsys grace delay
            "a7r3p_a7r3a_post_exec_delay",
            "a7r3p_g_post_exec_delay_ms", "a7r3p_g_post_exec_delay_rc",
        )
        report["armed_symbols"] = {
            n: {"value": armed_syms[n]["value"], "size": armed_syms[n]["size"],
                "type": armed_syms[n]["type"]} for n in want_syms
        }
        report["armed_symbols_note"] = (
            "DSO-relative .symtab values of the ARMED smoke artifact; "
            "in-process address = load base (first mapping of the loaded "
            "object) + value. Thumb hook symbols have bit0=1. "
            "a7r3p_g_exec_diag layout: state@0 rounds@4 patch_cs@8 hit_cs@12 "
            "hit@16 hit_count@20 wait_ms@24 last_rc@28 (size 32). "
            "a7r3p_g_init_diag layout: attempts@0 poll_rounds@4 "
            "last_fail_stage@8 last_maps_flags@12 at_boot_cs@16 "
            "init_ready_cs@20 init_elapsed_ms@24 last_init_fail_detail@28 "
            "light_checks@32 early_get_drv_attempts@36 early_get_drv_ok@40 "
            "early_get_drv_ok_cs@44 mount_attempted@48 mount_before@52 "
            "mount_rc@56 mount_letter@60 mount_after@64 mount_after_cs@68 "
            "first_init_fail_detail@72 first_light_mode@76 "
            "light_mode1_rounds@80 light_mode2_rounds@84 "
            "select_fail_step@88 acquire_fail_step@92 acquire_get_drv_rc@96 "
            "acquire_drv_ptr@100 acquire_mutex_id@104 acquire_fs_type@108 "
            "acquire_pf@112 acquire_name_len@116 acquire_state_word@120 "
            "acquire_ctx_ptr@124 acquire_lock_poisoned@128 "
            "post_exec_delay_ms@132 post_exec_delay_rc@136 "
            "acquire_letter@140 selected_letter@144 selected_pf@148 "
            "scan_bit_count@152 scan_mask@156 (size 160). "
            "Smoke detail mirrors them at @128..@196 after the old fields "
            "(size 200); marker buffer 2048, all-fields max 1241 bytes. "
            "Drive-letter scan (2026-12-23c): select_drive walks every set bit "
            "0..25 ascending and picks the first validated /dev/mmc* fs3 drive; "
            "PF uses the R3 rule (raw drv+0x0a if A..Z else drive letter); "
            "rejected candidates are unlocked and never get file I/O. "
            "Post-EXEC grace: 1500 ms pure nanosleep before the single init; "
            "acquire_fail_step is the exact failing check in acquire "
            "(codes in candidate_loader.oneshot.acquire_fail_step_codes). "
            "The two DSOs do NOT contain a7r3p_a7r3a_wait_init or the legacy "
            "active-mount helper (host-test-only, compiled out)."
        )
        (BUILD / "port-artifacts.json").write_text(
            json.dumps(report, indent=2) + "\n", encoding="utf-8")

    def test_dso_is_elf32_arm_et_dyn_with_only_weak_pthread_create_import(self):
        for label, d in (("default", self.data), ("armed_smoke", self.armed_data)):
            self.assertEqual(d[:4], b"\x7fELF", label)
            self.assertEqual((d[4], d[5]), (1, 1), label)
            self.assertEqual(struct.unpack_from("<H", d, 16)[0], 3, label)   # ET_DYN
            self.assertEqual(struct.unpack_from("<H", d, 18)[0], 40, label)  # EM_ARM
            self.assertEqual(loader_tests._elf_dyn_undefined(d), ["pthread_create"], label)
            self.assertEqual(loader_tests._elf_dt_needed(d), [], label)
            infos = [s for s in _symbols_info(d) if s[0] == "pthread_create"]
            self.assertEqual(len(infos), 1, label)
            self.assertEqual(infos[0][1], 2, label)  # STB_WEAK
            self.assertEqual(infos[0][2], 2, label)  # STT_FUNC (sysroot lib linked like addon)
            self.assertEqual(infos[0][3], 0, label)  # SHN_UNDEF
            # no other undefined dynamic symbol (the weak pthread_create is the only one)
            undef = [s for s in _symbols_info(d) if s[3] == 0]
            self.assertEqual([s[0] for s in undef], ["pthread_create"], label)
            # link must not add a libc dependency or PLT calls
            self.assertNotIn(b"libc", d, label)
            # known glibc 2.11.2 issue: DT_RELCOUNT must be rewritten like the
            # working addon pipeline (DT_DEBUG), never left in a camera DSO.
            tags = dict(_elf_dynamic_tags(d))
            self.assertNotIn(DT_RELCOUNT, tags, label)
            self.assertNotIn(DT_RELACOUNT, tags, label)
            self.assertIn(DT_DEBUG, tags, label)

    def test_armed_smoke_dso_is_valid_and_contains_result_marker(self):
        d = self.armed_data
        self.assertEqual(d[:4], b"\x7fELF")
        self.assertEqual((d[4], d[5]), (1, 1))
        self.assertEqual(struct.unpack_from("<H", d, 16)[0], 3)   # ET_DYN
        self.assertEqual(struct.unpack_from("<H", d, 18)[0], 40)  # EM_ARM
        self.assertEqual(loader_tests._elf_dyn_undefined(d), ["pthread_create"])
        self.assertEqual(loader_tests._elf_dt_needed(d), [])
        for tok in (b"/tmp_bt/a7r3_persist_smoke_result.txt", b"ARMED_RC=",
                    b"NOOP_NO_VALID_SLOT", b"A7R3EXT", b"STATE.BIN",
                    b"/tmp_bt/a7r3_persist_addon.so"):
            self.assertIn(tok, d, tok)
        for tok in (b"nflash", b"/dev/mem", b"/etc", b"/dev/block",
                    b"mmcblk", b"/tmp/"):
            self.assertNotIn(tok, d, tok)
        self.assertNotEqual(self.armed_data, self.data)  # distinct ARMED=1 build

    def test_arm_dso_string_audit_expected_paths_and_no_dangerous_tokens(self):
        d = self.data
        for tok in (b"/proc/self/comm", b"/proc/self/maps", b"/proc/mounts",
                    b"/proc/modules", b"/tmp_bt/a7r3_persist_addon.so",
                    b"/tmp_bt/addon.log", b"/tmp_bt/addon_arm",
                    b"/tmp_bt/addon_off", b"/tmp_bt/addon_quit",
                    b"SDK_INSTALL_COMPLETE", b"SDK_LUT_ABI=0x3", b"SDK_FAULT",
                    b"A7R3EXT", b"PERSIST", b"STATE.BIN", b"a7r3_fl4",
                    b"libInfraFsys.so", b"libdl-2.11.2.so"):
            self.assertIn(tok, d, tok)
        for tok in (b"nflash", b"/dev/nflash", b"/dev/mem", b"/etc",
                    b"/dev/block", b"mmcblk", b"/tmp/", b"insmod", b"rmmod",
                    b"dlclose", b"/dev/mmcblk", b"/dev/sda", b"/dev/mmcb"):
            self.assertNotIn(tok, d, "unexpected token in ARM DSO: %r" % tok)
        # MINIMAL ONE-SHOT DEVICE PATH: the legacy active Fsys_Mount helper is
        # host-test-only and compiled out of the ARM DSOs, so not even its
        # explicit "/dev/mmcb" string is present any more.
        self.assertEqual(d.count(b"/dev/mmc"), 0)
        # only raw syscalls + the weak pthread_create; no libc/dlopen import etc.
        undef = loader_tests._elf_dyn_undefined(d)
        self.assertEqual(undef, ["pthread_create"])
        for name in ("mount", "system", "popen", "execve", "dlopen", "dlsym",
                     "open", "write", "read", "close", "fsync", "mmap"):
            self.assertNotIn(name, undef)

    def test_arm_dso_has_no_flash_write_path_and_is_statically_bounded(self):
        d = self.data
        secs = {s["name"]: s for s in loader_tests._elf32_sections(d)}
        self.assertIn(".text", secs)
        self.assertIn(".bss", secs)
        self.assertGreater(secs[".bss"]["size"], 3 * 1024 * 1024)  # documented BSS cost
        self.assertIn("a7r3a_port.o", str(self.obj))
        o = self.obj.read_bytes()
        self.assertEqual(o[:4], b"\x7fELF")
        self.assertEqual(struct.unpack_from("<H", o, 16)[0], 1)   # ET_REL
        self.assertEqual(struct.unpack_from("<H", o, 18)[0], 40)  # EM_ARM
        for tok in (b"A7R3EXT", b"a7r3_fl4", b"STATE.BIN", b"/proc/self/maps"):
            self.assertIn(tok, o, tok)
        for tok in (b"nflash", b"/dev/mem", b"/etc", b"mmcblk"):
            self.assertNotIn(tok, o, tok)
        # artifact report matches the files on disk
        rep = json.loads((BUILD / "port-artifacts.json").read_text(encoding="utf-8"))
        by_path = {a["path"]: a for a in rep["artifacts"]}
        r = by_path[str(self.dso.relative_to(ROOT)).replace("\\", "/")]
        self.assertEqual(r["size"], len(d))
        self.assertEqual(r["sha256"], hashlib.sha256(d).hexdigest())
        self.assertIn("OFFLINE", rep["note"])
        cand = rep["candidate_loader"]
        self.assertEqual((cand["default_armed"], cand["worker_enabled_compile"],
                          cand["preload_wait_ms"], cand["init_poll_ms"],
                          cand["init_timeout_ms"], cand["grace_ms"],
                          cand["fat_fs_type"], cand["sd_pf_letter"]),
                         (0, 1, 1000, 200, 360000, 30000, 3, "E"))
        ar = by_path[str(self.armed.relative_to(ROOT)).replace("\\", "/")]
        self.assertEqual(ar["size"], len(self.armed_data))
        self.assertEqual(ar["sha256"], hashlib.sha256(self.armed_data).hexdigest())
        asm = cand["armed_smoke"]
        self.assertEqual((asm["armed"], asm["expected_no_valid_rc"],
                          asm["result_path"], asm["result_prefix"], asm["not_run"]),
                         (1, 5, "/tmp_bt/a7r3_persist_smoke_result.txt",
                          "ARMED_RC=", True))
        et = cand["exec_trigger"]
        self.assertEqual((et["armed_only"], et["device_tested"], et["poll_ms"],
                          et["timeout_ms"], et["vu2_slot_dis_va"],
                          et["vu2_slot_exec_va"], et["vu2_stock_dis"],
                          et["vu2_stock_exec"], et["no_exec_trigger_rc"]),
                         (True, False, 200, 600000, "0x0088D9E0",
                          "0x0088DA00", "0x004372ED", "0x004372E1", 17))
        self.assertTrue(et["no_fsys_sd_fl4_dlopen_before_hit"])
        self.assertTrue(et["slot_readable_checked_before_deref"])
        self.assertTrue(et["hit_requires_patched"])
        self.assertEqual((et["sleep_failure_state"], et["sleep_failure_last_rc"]),
                         (7, -4))
        self.assertIn("unreadable", et["unreadable_slots"])
        self.assertIn("UNWRITABLE", et["readable_but_unwritable"])
        self.assertIn("EMPTY FIXTURE ONLY",
                      asm["expected_no_valid_rc_scope"])
        self.assertIn("NEVER with a valid SLOT_A/STATE OK SD",
                      asm["expected_no_valid_rc_scope"])
        self.assertEqual(et["marker_fields"],
                         ["EXEC_STATE", "EXEC_ROUNDS", "EXEC_PATCH_CS",
                          "EXEC_HIT_CS", "EXEC_HIT", "EXEC_HIT_COUNT",
                          "EXEC_WAIT_MS"])
        self.assertIn("unbounded", et["timeout_scope"])
        am = cand["active_mount"]
        self.assertEqual((am["device_tested"], am["api"], am["fsys_offset"],
                          am["device_path"], am["flags"],
                          am["max_calls_per_wait_init"],
                          am["outer_fsys_lock_held"], am["may_write_fat_metadata"],
                          am["no_retry_format_unmount"]),
                         (False, "Fsys_Mount", "0x00017121", "/dev/mmcb",
                          "0x41000100", 1, False, True, True))
        self.assertEqual(am["marker_fields"],
                         ["MOUNT_ATTEMPTED", "MOUNT_BEFORE", "MOUNT_RC",
                          "MOUNT_LETTER", "MOUNT_AFTER", "MOUNT_AFTER_CS"])
        self.assertIn("detail10", am["trigger_condition"])
        self.assertIn("fail-closed", am["on_error_or_no_a_after"])
        self.assertIn("LEGACY", am["scope"])
        self.assertIn("compiled out", am["scope"])
        # one-shot device path metadata
        os_ = cand["oneshot"]
        self.assertEqual(
            (os_["enabled"], os_["function"], os_["init_calls_per_exec_hit"],
             os_["retry"], os_["light_modes"], os_["early_get_drv"],
             os_["fsys_mount"], os_["on_init_fail_rc"],
             os_["writes_marker_without_tmpfs"],
             os_["legacy_wait_init_compiled_in_arm"],
             os_["legacy_active_mount_compiled_in_arm"]),
            (True, "a7r3p_a7r3a_try_init_once", 1, False, False, False,
             False, 18, False, False, False))
        self.assertIn("attempts@0", os_["diag_layout"])
        self.assertIn("size 160", os_["diag_layout"])
        self.assertIn("select_fail_step@88", os_["diag_layout"])
        self.assertIn("acquire_fail_step@92", os_["diag_layout"])
        self.assertIn("acquire_state_word@120", os_["diag_layout"])
        self.assertIn("post_exec_delay_ms@132", os_["diag_layout"])
        self.assertIn("selected_pf@148", os_["diag_layout"])
        self.assertIn("scan_mask@156", os_["diag_layout"])
        self.assertIn("size 200", os_["smoke_detail_layout"])
        self.assertIn("selected_letter@184", os_["smoke_detail_layout"])
        self.assertEqual((os_["post_exec_grace_ms"],
                          os_["post_exec_grace_no_fsys"],
                          os_["post_exec_grace_before_single_init"],
                          os_["acquire_failure_snapshot"],
                          os_["marker_buffer_bytes"], os_["marker_max_bytes"]),
                         (1500, True, True, True, 2048, 1241))
        self.assertIn("state busy", os_["acquire_fail_step_codes"])
        self.assertIn("R3 PF fallback", os_["acquire_fail_step_codes"])
        ds = os_["drive_letter_scan"]
        self.assertEqual((ds["enabled"], ds["no_file_io_on_candidates"]),
                         (True, True))
        self.assertIn("all set bits", ds["iterates"])
        self.assertIn("R3", ds["pf_rule"])
        self.assertIn("ascending", ds["iterates"])
        self.assertIn("unlocked", ds["rejected_candidates"])
        self.assertIn("acquire_letter", ds["new_diag_fields"])
        lg = cand["legacy_init_poll"]
        self.assertEqual((lg["init_poll_ms"], lg["init_timeout_ms"],
                          lg["early_get_drv_probe"]), (200, 360000, 1))
        self.assertIn("host-test-only", lg["scope"])

    def test_armed_dso_contains_exec_trigger_path_marker_strings(self):
        d = self.armed_data
        for tok in (b"viewUnified2.so", b"EXEC_STATE=", b"EXEC_ROUNDS=",
                    b"EXEC_PATCH_CS=", b"EXEC_HIT_CS=", b"EXEC_HIT=",
                    b"EXEC_HIT_COUNT=", b"EXEC_WAIT_MS=",
                    b"MOUNT_ATTEMPTED=", b"MOUNT_BEFORE=", b"MOUNT_RC=",
                    b"MOUNT_LETTER=", b"MOUNT_AFTER=", b"MOUNT_AFTER_CS=",
                    b"FIRST_FAIL_DETAIL=", b"FIRST_LIGHT_MODE=",
                    b"LIGHT_MODE1_ROUNDS=", b"LIGHT_MODE2_ROUNDS=",
                    b"ACQ_LETTER=", b"SELECTED_LETTER=", b"SELECTED_PF=",
                    b"SCAN_BIT_COUNT=", b"SCAN_MASK="):
            self.assertIn(tok, d, tok)
        # the legacy active-mount request string is compiled out (host-only)
        self.assertNotIn(b"/dev/mmcb", d)
        # the ARMED DSO still has the only allowed undefined symbol
        self.assertEqual(loader_tests._elf_dyn_undefined(d), ["pthread_create"])
        self.assertEqual(loader_tests._elf_dt_needed(d), [])

    def test_armed_dsos_exclude_legacy_wait_init_and_active_mount_entirely(self):
        # Both ARM DSOs and the port object are built WITHOUT
        # A7R3P_PORT_HOST_TEST, so the legacy polling wait and the active
        # Fsys_Mount helper are not compiled into them at all: no symbols, no
        # "/dev/mmcb" string.  The one-shot function IS present.
        for label, d in (("default", self.data), ("armed", self.armed_data)):
            syms = _symtab_info(d)
            self.assertIn("a7r3p_a7r3a_try_init_once", syms, label)
            self.assertIn("a7r3p_a7r3a_init", syms, label)
            for gone in ("a7r3p_a7r3a_wait_init",
                         "a7r3p_a7r3a_active_mount_once",
                         "a7r3p_a7r3a_early_probe_a"):
                self.assertNotIn(gone, syms, label + ": " + gone)
            self.assertNotIn(b"/dev/mmcb", d, label)
            self.assertNotIn(b"a7r3p_a7r3a_wait_init", d, label)
        osyms = _symtab_info(self.obj.read_bytes())
        self.assertIn("a7r3p_a7r3a_try_init_once", osyms)
        for gone in ("a7r3p_a7r3a_wait_init", "a7r3p_a7r3a_active_mount_once"):
            self.assertNotIn(gone, osyms, gone)
        self.assertNotIn(b"/dev/mmcb", self.obj.read_bytes())

    def test_armed_hooks_are_thumb_and_exec_diag_symbols_are_reported(self):
        syms = _symtab_info(self.armed_data)
        for name in ("a7r3p_a7r3a_pre_dis_hook", "a7r3p_a7r3a_pre_exec_hook"):
            self.assertIn(name, syms, name)
            self.assertEqual(syms[name]["value"] & 1, 1,
                             "%s must be a Thumb function pointer" % name)
            self.assertEqual(syms[name]["type"], 2)  # STT_FUNC
            self.assertLess(syms[name]["size"], 128)
        for name in ("a7r3p_g_exec_diag", "a7r3p_g_exec_hit_flag",
                     "a7r3p_g_exec_hit_count", "a7r3p_g_init_diag",
                     "a7r3p_g_port_dev", "a7r3p_a7r3a_wait_exec_trigger",
                     "a7r3p_a7r3a_vu2_classify",
                     "a7r3p_a7r3a_vu2_patch_words"):
            self.assertIn(name, syms, name)
        self.assertEqual(syms["a7r3p_g_exec_diag"]["size"], 32)
        self.assertGreater(syms["a7r3p_g_exec_diag"]["value"], 0)
        # the object file also keeps the odd Thumb addresses
        osyms = _symtab_info(self.obj.read_bytes())
        for name in ("a7r3p_a7r3a_pre_dis_hook", "a7r3p_a7r3a_pre_exec_hook"):
            self.assertEqual(osyms[name]["value"] & 1, 1, name)
        # report mirrors the ARMED .symtab values (for /proc/<pid>/mem reads)
        rep = json.loads((BUILD / "port-artifacts.json").read_text(encoding="utf-8"))
        asy = rep["armed_symbols"]
        for name in ("a7r3p_g_exec_diag", "a7r3p_g_exec_hit_flag",
                     "a7r3p_g_exec_hit_count", "a7r3p_g_init_diag",
                     "a7r3p_g_port_dev", "a7r3p_a7r3a_pre_dis_hook",
                     "a7r3p_a7r3a_pre_exec_hook",
                     "a7r3p_a7r3a_try_init_once"):
            self.assertEqual(asy[name]["value"], syms[name]["value"], name)
            self.assertGreater(asy[name]["value"], 0)
        self.assertNotIn("a7r3p_a7r3a_wait_init", asy)
        self.assertEqual(asy["a7r3p_g_exec_diag"]["size"], 32)
        self.assertIn("a7r3p_g_exec_diag layout", rep["armed_symbols_note"])
        self.assertIn("a7r3p_g_init_diag layout", rep["armed_symbols_note"])


class ArmedSmokeRunnerTests(unittest.TestCase):
    RUNNER = PORT / "run_armed_smoke.py"

    def _run(self, *args):
        return subprocess.run([sys.executable, "-B", str(self.RUNNER), *args],
                              cwd=str(ROOT), capture_output=True, text=True,
                              timeout=120)

    def test_check_only_verifies_pinned_armed_smoke_without_camera(self):
        p = self._run("--check-only")
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn("ARMED smoke DSO size=", p.stdout)
        self.assertIn("expected ARMED_RC=5", p.stdout)
        self.assertIn("no camera code imported", p.stdout)

    def test_runner_is_explicitly_empty_fixture_only_not_for_valid_sd(self):
        # Review follow-up: EXPECTED_RC=5 / NOOP_NO_VALID_SLOT is valid ONLY for
        # an empty fixture.  The current camera SD has SLOT_A/STATE OK: after
        # EXEC the same ARMED DSO would run the full STATE/FL4/dlopen path and
        # the 240 s runner timeout would not stop the worker.  The device path
        # is now the minimal one-shot init (no polling wait_init).
        text = self.RUNNER.read_text(encoding="utf-8")
        for tok in ("EMPTY-FIXTURE-ONLY", "NEVER use this runner for deployment",
                    "NEVER run it with a valid SD", "current camera SD",
                    "240 s", "MINIMAL ONE-SHOT", "exactly one",
                    "Fsys_Mount", "in-RAM rc 18"):
            self.assertIn(tok, text, tok)
        p = self._run("--check-only")
        self.assertIn("EMPTY-FIXTURE no-STATE SD", p.stdout)
        self.assertIn("NEVER for a valid SLOT_A/STATE OK SD", p.stdout)
        import importlib.util
        spec = importlib.util.spec_from_file_location(
            "a7r3_armed_smoke_runner_scope_test", self.RUNNER)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        self.assertIn("EMPTY FIXTURE ONLY", mod.EMPTY_FIXTURE_SCOPE)
        self.assertIn("NEVER with a valid SLOT_A/STATE OK SD", mod.EMPTY_FIXTURE_SCOPE)

    def test_runner_refuses_without_confirmation_flag(self):
        p = self._run()
        self.assertEqual(p.returncode, 2, p.stdout + p.stderr)
        self.assertIn("--confirm-a7r3a-armed-smoke", p.stderr)

    def test_runner_helpers_retarget_only_the_smoke_result_file(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location("a7r3_armed_smoke_runner_test",
                                                       self.RUNNER)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        data = mod.load_verified_smoke_dso()
        self.assertEqual(len(data), mod.PIN_SIZE)
        self.assertEqual(hashlib.sha256(data).hexdigest(), mod.PIN_SHA256)
        self.assertEqual(mod.smoke_result_matches("ARMED_RC=5\n"), 5)
        self.assertEqual(mod.smoke_result_matches("ARMED_RC=0\n"), 0)
        self.assertEqual(mod.smoke_result_matches(
            "ARMED_RC=10\nFL4_STEP=4\nFL4_RC=-14\nFL4_AUX=0\n"), 10)
        self.assertIsNone(mod.smoke_result_matches("ARMED_RC=x\n"))
        old = mod.BASE.RESULT_PATH
        with mod._smoke_shell_allowlist():
            self.assertEqual(mod.BASE.RESULT_PATH, "/tmp_bt/a7r3_persist_smoke_result.txt")
            self.assertTrue(mod.BASE.allowed_shell_command(
                "/bin/busybox cat /tmp_bt/a7r3_persist_smoke_result.txt"))
            self.assertFalse(mod.BASE.allowed_shell_command(
                "/bin/busybox cat /tmp_bt/a7r3_fsys_probe_result.txt"))
        self.assertEqual(mod.BASE.RESULT_PATH, old)
        self.assertFalse(mod.BASE.allowed_shell_command(
            "/bin/busybox cat /tmp_bt/a7r3_persist_smoke_result.txt"))


if __name__ == "__main__":
    unittest.main()
