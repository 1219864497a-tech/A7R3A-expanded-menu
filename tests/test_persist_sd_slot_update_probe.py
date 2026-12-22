"""Offline tests for the single-DSO SLOT_A.MF seq1->seq2 update + read STATE probe.

No camera/USB/ARM: host sim compiles the real probe core with fake syscalls/Fsys.
"""
from __future__ import annotations

import contextlib
import hashlib
import importlib.util
import os
import re
import struct
import subprocess
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
TESTS = ROOT / "tests"
if str(TESTS) not in sys.path:
    sys.path.insert(0, str(TESTS))
import test_persist_loader as loader_tests  # noqa: E402

PROBE = ROOT / "persist" / "probe"
SRC = PROBE / "a7r3_sd_slot_update_probe.c"
HOSTSIM = PROBE / "a7r3_sd_slot_update_hostsim.c"
RUNNER_PATH = PROBE / "run_sd_slot_update_probe.py"
BUILD = ROOT / "build" / "persist-loader"
HOST = BUILD / "host"
EXE = HOST / "a7r3_sd_slot_update_hostsim.exe"
OLD_PATH = ROOT / "build" / "persist-sd-candidate" / "A7R3EXT" / "PERSIST" / "SLOT_A.MF"
NEW_PATH = ROOT / "build" / "persist-update-A2" / "A7R3EXT" / "PERSIST" / "SLOT_A.MF"
OLD = OLD_PATH.read_bytes()
NEW = NEW_PATH.read_bytes()
OLD_SHA = "4d33669ba3bb417073aa58e54fe033402e4606e07d34b3a18e4f7207652f4222"
NEW_SHA = "bf072cf0c2aba72963af40f99d433e075bd7d6ba6440ae80a089ac60bcedb2a8"
NEW_DIGEST = NEW[128:160]


def _load_runner():
    spec = importlib.util.spec_from_file_location("a7r3_sd_slot_runner_test", RUNNER_PATH)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


runner = _load_runner()
BASE = runner.BASE


def _compile():
    zig = loader_tests._find_zig()
    if not zig:
        raise unittest.SkipTest("no zig compiler found (set ZIG_EXE)")
    if EXE.is_file() and EXE.stat().st_mtime >= max(HOSTSIM.stat().st_mtime, SRC.stat().st_mtime):
        return EXE
    HOST.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    env["ZIG_GLOBAL_CACHE_DIR"] = str(BUILD / "probe-zig-global")
    env["ZIG_LOCAL_CACHE_DIR"] = str(BUILD / "probe-zig-local")
    cmd = [zig, "cc", "-std=gnu99", "-O1", "-Wall", "-Wextra", "-Werror",
           "-o", str(EXE), str(HOSTSIM)]
    p = subprocess.run(cmd, cwd=str(ROOT), env=env, capture_output=True, text=True,
                       errors="replace", timeout=300)
    if p.returncode != 0:
        raise AssertionError(f"slot hostsim compile failed:\n{p.stdout[-2000:]}\n{p.stderr[-4000:]}")
    return EXE


_SIM_CACHE = {}


def run_sim(scenario: str):
    if scenario in _SIM_CACHE:
        return _SIM_CACHE[scenario]
    p = subprocess.run([str(_compile()), scenario], cwd=str(ROOT), capture_output=True,
                       text=True, encoding="utf-8", errors="replace", timeout=120)
    if p.returncode != 0:
        raise AssertionError(f"hostsim {scenario} rc={p.returncode}: {p.stderr[-2000:]}")
    sim = {}
    stdout = []
    for line in p.stdout.splitlines():
        if line.startswith("SIM_") and "=" in line:
            k, v = line[4:].split("=", 1)
            sim[k] = v
        else:
            stdout.append(line)
    result = bytes.fromhex(sim.get("RESULT_HEX", "")).decode("utf-8", "replace")
    slot = bytes.fromhex(sim.get("SLOT_HEX", ""))
    out = ("\n".join(stdout) + "\n", sim, result, slot)
    _SIM_CACHE[scenario] = out
    return out


def _lines(text):
    return {ln.strip() for ln in text.splitlines()}


class HostSimTests(unittest.TestCase):
    def test_update_ok_verifies_old_then_writes_reads_back_new_160b(self):
        stdout, sim, result, slot = run_sim("update_ok")
        self.assertEqual(stdout.strip(), "")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["STDOUT_BYTES"], "0")
        self.assertEqual(sim["SET_CTX_CALLS"], "1")
        self.assertEqual(sim["SET_CTX_CTX_OK"], "1")
        self.assertEqual(sim["OPS_BEFORE_CTX"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertEqual(sim["FIRST_WRITE_UNLOCK_CALLS"], "1")
        self.assertEqual(sim["OPEN_W_CALLS"], "1")
        self.assertEqual(sim["OPEN_R_CALLS"], "2")
        self.assertEqual(sim["FWRITE_CALLS"], "5")
        self.assertEqual(sim["FSYNC_CALLS"], "1")
        self.assertEqual(sim["FCLOSE_CALLS"], "3")
        self.assertGreaterEqual(int(sim["FREAD_CALLS"]), 4)
        self.assertEqual(sim["SLOT_LEN"], "160")
        self.assertEqual(slot, NEW)
        self.assertEqual(hashlib.sha256(slot).hexdigest(), NEW_SHA)
        self.assertIn("MODE=update", _lines(result))
        self.assertIn("SD_GATES_OK=1", result)
        self.assertIn("SLOT_EXISTS_BEFORE=1", result)
        self.assertIn("FOPEN_R_OLD_CALLED=1 FOPEN_R_OLD_OK=1", result)
        self.assertIn("OLD_READ_BYTES=160 FCLOSE_OLD_RC=0 OLD_MANIFEST_MATCH=1", result)
        self.assertIn("OLD_SHA256_EXPECTED=" + OLD_SHA, result)
        self.assertEqual(result.count("FWRITE idx="), 5)
        for ln in result.splitlines():
            if ln.startswith("FWRITE idx="):
                self.assertIn(" count=32 ret=32 ok=1", ln)
        self.assertIn("FSYNC_RC=0", result)
        self.assertIn("FCLOSE_W_RC=0", result)
        self.assertIn("NEW_READBACK_BYTES=160 FCLOSE_READBACK_RC=0 READBACK_MATCH=1", result)
        self.assertIn("NEW_SHA256_EXPECTED=" + NEW_SHA, result)
        self.assertIn("SLOT_EXISTS_AFTER=1", result)
        self.assertIn("UPDATE_RESULT=OK", _lines(result))
        self.assertIn("UNLOCK_OK=1", _lines(result))
        self.assertIn("PROBE_RESULT=COMPLETE", _lines(result))

    def test_update_missing_slot_never_reads_or_writes(self):
        _, sim, result, _ = run_sim("update_missing")
        self.assertEqual(sim["OPEN_R_CALLS"], "0")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertEqual(sim["FWRITE_CALLS"], "0")
        self.assertIn("SLOT_EXISTS_BEFORE=0", result)
        self.assertIn("UPDATE_RESULT=NOT_FOUND", _lines(result))
        self.assertNotIn("UPDATE_RESULT=OK", _lines(result))

    def test_update_wrong_old_bytes_refuses_overwrite(self):
        for scenario in ("update_old_mismatch", "update_old_short"):
            _, sim, result, slot = run_sim(scenario)
            self.assertEqual(sim["OPEN_R_CALLS"], "1", scenario)
            self.assertEqual(sim["OPEN_W_CALLS"], "0", scenario)
            self.assertEqual(sim["FWRITE_CALLS"], "0", scenario)
            self.assertNotEqual(hashlib.sha256(slot).hexdigest(), NEW_SHA, scenario)
            self.assertIn("OLD_MANIFEST_MATCH=0", result, scenario)
            self.assertIn("UPDATE_RESULT=OLD_MISMATCH", _lines(result), scenario)
            self.assertNotIn("UPDATE_RESULT=OK", _lines(result), scenario)

    def test_update_open_failures(self):
        _, sim, result, _ = run_sim("update_fopen_r_fail")
        self.assertEqual(sim["OPEN_R_CALLS"], "1")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertIn("UPDATE_RESULT=FAIL_FOPEN_R_OLD", _lines(result))
        _, sim, result, _ = run_sim("update_fopen_w_fail")
        self.assertEqual(sim["OPEN_W_CALLS"], "1")
        self.assertEqual(sim["FWRITE_CALLS"], "0")
        self.assertIn("UPDATE_RESULT=FAIL_FOPEN_W", _lines(result))

    def test_update_write_fsync_fclose_failures_are_reported(self):
        for scenario, marker in (("update_write_fail", "UPDATE_RESULT=WRITE_FAILED"),
                                 ("update_fsync_fail", "UPDATE_RESULT=FSYNC_FAILED"),
                                 ("update_fclose_fail", "UPDATE_RESULT=FCLOSE_FAILED")):
            _, sim, result, _ = run_sim(scenario)
            self.assertEqual(sim["OPEN_W_CALLS"], "1", scenario)
            self.assertIn(marker, _lines(result), scenario)
            self.assertNotIn("UPDATE_RESULT=OK", _lines(result), scenario)
            self.assertIn("PROBE_RESULT=COMPLETE", _lines(result), scenario)

    def test_update_readback_mismatch_is_not_ok(self):
        _, sim, result, _ = run_sim("update_readback_fail")
        self.assertEqual(sim["OPEN_R_CALLS"], "2")
        self.assertIn("READBACK_MATCH=0", result)
        self.assertIn("UPDATE_RESULT=READBACK_FAILED", _lines(result))
        self.assertNotIn("UPDATE_RESULT=OK", _lines(result))

    def test_update_unlock_failure_keeps_result_but_not_complete(self):
        _, sim, result, slot = run_sim("update_unlock_fail")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertEqual(slot, NEW)
        self.assertIn("UPDATE_RESULT=OK", _lines(result))
        self.assertIn("UNLOCK_OK=0", _lines(result))
        self.assertNotIn("UNLOCK_OK=1", _lines(result))
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", _lines(result))
        self.assertNotIn("PROBE_RESULT=COMPLETE", _lines(result))

    def test_update_wrong_pf_or_fs_fails_before_setctx_or_io(self):
        for scenario, reason in (("update_pf_wrong", "PF_NOT_E"),
                                 ("update_fs_wrong", "FS_TYPE_NOT_0x03")):
            _, sim, result, _ = run_sim(scenario)
            self.assertEqual(sim["SET_CTX_CALLS"], "0", scenario)
            self.assertEqual(sim["FSFIRST_CALLS"], "0", scenario)
            self.assertEqual(sim["OPEN_R_CALLS"], "0", scenario)
            self.assertEqual(sim["OPEN_W_CALLS"], "0", scenario)
            self.assertIn("SD_GATES_OK=0 SD_GATE_REASON=" + reason, result)
            self.assertEqual(sim["UNLOCK_CALLS"], "1", scenario)
            self.assertNotIn("UPDATE_RESULT=OK", _lines(result), scenario)

    def test_update_tmpfs_bad_suppresses_result_only(self):
        _, sim, result, slot = run_sim("update_tmpfs_bad")
        self.assertEqual(slot, NEW)
        self.assertEqual(sim["RESULT_LEN"], "0")
        self.assertEqual(sim["RESULT_OPEN_CALLS"], "0")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")

    def test_read_ok_parses_seq2_slot_a_digest_ok_and_is_read_only(self):
        _, sim, result, _ = run_sim("read_ok")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertEqual(sim["FWRITE_CALLS"], "0")
        self.assertEqual(sim["FSYNC_CALLS"], "0")
        self.assertEqual(sim["OPEN_R_CALLS"], "1")
        self.assertGreaterEqual(int(sim["FREAD_CALLS"]), 1)
        self.assertIn("MODE=read", _lines(result))
        self.assertIn("FOPEN_R_STATE_CALLED=1 FOPEN_R_STATE_OK=1", result)
        self.assertIn("STATE_READ_BYTES=96", result)
        self.assertIn("STATE_HEADER_OK=1", result)
        self.assertIn("STATE_SEQ=2", result)
        self.assertIn("STATE_SLOT=A", result)
        self.assertIn("STATE_CODE=OK", result)
        self.assertIn("STATE_DIGEST_OK=1", result)
        self.assertIn("STATE_DIGEST_HEX=" + NEW_DIGEST.hex(), result)
        self.assertIn("STATE_RESULT=OK", _lines(result))
        self.assertIn("PROBE_RESULT=COMPLETE", _lines(result))

    def test_read_trying_and_digest_mismatch_and_missing(self):
        _, sim, result, _ = run_sim("read_trying")
        self.assertIn("STATE_SEQ=2", result)
        self.assertIn("STATE_CODE=TRYING", result)
        self.assertIn("STATE_DIGEST_OK=1", result)
        self.assertIn("STATE_RESULT=OK", _lines(result))
        _, sim, result, _ = run_sim("read_mismatch")
        self.assertIn("STATE_SEQ=2", result)
        self.assertIn("STATE_DIGEST_OK=0", result)
        self.assertIn("STATE_RESULT=MISMATCH", _lines(result))
        _, sim, result, _ = run_sim("read_missing")
        self.assertEqual(sim["OPEN_R_CALLS"], "0")
        self.assertIn("STATE_RESULT=NOT_FOUND", _lines(result))

    def test_read_unlock_failure_keeps_state_result_but_not_complete(self):
        _, sim, result, _ = run_sim("read_unlock_fail")
        self.assertIn("STATE_RESULT=OK", _lines(result))
        self.assertIn("UNLOCK_OK=0", _lines(result))
        self.assertNotIn("UNLOCK_OK=1", _lines(result))
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", _lines(result))
        self.assertNotIn("PROBE_RESULT=COMPLETE", _lines(result))
        self.assertEqual(sim["OPEN_W_CALLS"], "0")

    def test_invalid_mode_marker_stops_before_any_fsys(self):
        _, sim, result, _ = run_sim("mode_invalid")
        self.assertEqual(sim["SET_CTX_CALLS"], "0")
        self.assertEqual(sim["FSFIRST_CALLS"], "0")
        self.assertEqual(sim["OPEN_R_CALLS"], "0")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertIn("MODE=invalid", _lines(result))
        self.assertIn("PROBE_RESULT=STOP_MODE_FILE_INVALID", _lines(result))

    def test_rollback_ok_writes_back_seq1_after_verifying_seq2(self):
        stdout, sim, result, slot = run_sim("rollback_ok")
        self.assertEqual(stdout.strip(), "")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertEqual(sim["OPEN_R_CALLS"], "2")
        self.assertEqual(sim["OPEN_W_CALLS"], "1")
        self.assertEqual(sim["FWRITE_CALLS"], "5")
        self.assertEqual(sim["FSYNC_CALLS"], "1")
        self.assertEqual(sim["FCLOSE_CALLS"], "3")
        self.assertEqual(sim["SLOT_LEN"], "160")
        self.assertEqual(slot, OLD)
        self.assertEqual(hashlib.sha256(slot).hexdigest(), OLD_SHA)
        self.assertIn("MODE=rollback", _lines(result))
        self.assertIn("OLD_READ_BYTES=160 FCLOSE_OLD_RC=0 OLD_MANIFEST_MATCH=1", result)
        self.assertIn("OLD_SHA256_EXPECTED=" + NEW_SHA, result)
        self.assertIn("NEW_SHA256_EXPECTED=" + OLD_SHA, result)
        self.assertIn("NEW_DIGEST=3625e98d5fe63bf28b1699cd38f0590c21f9bb641d220940c2af12020b88ff51", result)
        self.assertEqual(result.count("FWRITE idx="), 5)
        self.assertIn("READBACK_MATCH=1", result)
        self.assertIn("ROLLBACK_RESULT=OK", _lines(result))
        self.assertNotIn("UPDATE_RESULT=OK", _lines(result))
        self.assertIn("UNLOCK_OK=1", _lines(result))
        self.assertIn("PROBE_RESULT=COMPLETE", _lines(result))

    def test_rollback_refuses_when_old_is_seq1_not_seq2(self):
        _, sim, result, slot = run_sim("rollback_wrong_old")
        self.assertEqual(sim["OPEN_R_CALLS"], "1")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertEqual(sim["FWRITE_CALLS"], "0")
        self.assertEqual(slot, OLD)
        self.assertIn("OLD_MANIFEST_MATCH=0", result)
        self.assertIn("ROLLBACK_RESULT=OLD_MISMATCH", _lines(result))
        self.assertNotIn("ROLLBACK_RESULT=OK", _lines(result))

    def test_rollback_unlock_fail_and_readback_fail(self):
        _, sim, result, slot = run_sim("rollback_unlock_fail")
        self.assertEqual(slot, OLD)
        self.assertIn("ROLLBACK_RESULT=OK", _lines(result))
        self.assertIn("UNLOCK_OK=0", _lines(result))
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", _lines(result))
        self.assertNotIn("PROBE_RESULT=COMPLETE", _lines(result))
        _, sim, result, _ = run_sim("rollback_readback_fail")
        self.assertIn("READBACK_MATCH=0", result)
        self.assertIn("ROLLBACK_RESULT=READBACK_FAILED", _lines(result))
        self.assertNotIn("ROLLBACK_RESULT=OK", _lines(result))

    def test_read1_ok_parses_seq1_digest_and_is_read_only(self):
        _, sim, result, _ = run_sim("read1_ok")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertEqual(sim["FWRITE_CALLS"], "0")
        self.assertEqual(sim["FSYNC_CALLS"], "0")
        self.assertIn("MODE=read1", _lines(result))
        self.assertIn("STATE_HEADER_OK=1", result)
        self.assertIn("STATE_SEQ=1", result)
        self.assertIn("STATE_SLOT=A", result)
        self.assertIn("STATE_CODE=OK", result)
        self.assertIn("STATE_DIGEST_OK=1", result)
        self.assertIn("STATE_DIGEST_HEX=3625e98d5fe63bf28b1699cd38f0590c21f9bb641d220940c2af12020b88ff51", result)
        self.assertIn("EXPECTED_DIGEST=3625e98d5fe63bf28b1699cd38f0590c21f9bb641d220940c2af12020b88ff51", result)
        self.assertIn("STATE_RESULT=OK", _lines(result))
        self.assertIn("PROBE_RESULT=COMPLETE", _lines(result))

    def test_read1_mismatch_and_unlock_fail(self):
        _, sim, result, _ = run_sim("read1_mismatch")
        self.assertIn("STATE_SEQ=1", result)
        self.assertIn("STATE_DIGEST_OK=0", result)
        self.assertIn("STATE_RESULT=MISMATCH", _lines(result))
        _, sim, result, _ = run_sim("read1_unlock_fail")
        self.assertIn("STATE_RESULT=OK", _lines(result))
        self.assertIn("UNLOCK_OK=0", _lines(result))
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", _lines(result))
        self.assertNotIn("PROBE_RESULT=COMPLETE", _lines(result))


class SourceArtifactAuditTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = SRC.read_text(encoding="utf-8")
        code = re.sub(r"/\*.*?\*/", " ", cls.raw, flags=re.S)
        cls.code = re.sub(r"//[^\n]*", " ", code)
        cls.lits = [m.group(1) for m in re.finditer(r'"((?:[^"\\\n]|\\.)*)"', cls.code)]
        cls.data = runner.load_verified_dso()

    def test_only_fixed_slot_and_state_paths_and_a_root_drive_literals(self):
        drive = [s for s in self.lits if re.match(r"^[A-Za-z]:", s)]
        self.assertEqual(sorted(drive), sorted([r"A:\\", r"E:\\A7R3EXT\\PERSIST\\SLOT_A.MF",
                                                r"E:\\A7R3EXT\\PERSIST\\STATE.BIN"]))
        for bad in ("DISABLE", "R1_WRITE", "SLOT_B", "PLUGIN_A", "PLUGIN_B", "FL4_A", "FL4_B"):
            self.assertNotIn(bad, self.code)
        self.assertIn('PR_MODE_PATH        "/tmp_bt/a7r3_sd_slot_update_mode"', self.raw)

    def test_absolute_path_literals_are_only_expected(self):
        abs_lits = {s for s in self.lits if s.startswith("/")}
        self.assertEqual(abs_lits, {"/proc/self/maps", "/proc/mounts",
                                    "/tmp_bt/a7r3_fsys_probe_result.txt", "/tmp_bt",
                                    "/dev/mmc", "/tmp_bt/a7r3_sd_slot_update_mode"})

    def test_embedded_manifests_match_expected_files_and_hashes(self):
        self.assertEqual(OLD, OLD_PATH.read_bytes())
        self.assertEqual(NEW, NEW_PATH.read_bytes())
        self.assertEqual(len(OLD), 160)
        self.assertEqual(len(NEW), 160)
        self.assertEqual(hashlib.sha256(OLD).hexdigest(), OLD_SHA)
        self.assertEqual(hashlib.sha256(NEW).hexdigest(), NEW_SHA)
        self.assertEqual(NEW[128:160].hex(), "32654ac1cdc6eace8769507257f8344b3c8059832cbc66334ed59be2bb5ad2f1")
        self.assertEqual(OLD[16:20], (1).to_bytes(4, "little"))
        self.assertEqual(NEW[16:20], (2).to_bytes(4, "little"))
        # source contains both full sha strings + old/new byte arrays
        self.assertIn(OLD_SHA, self.code)
        self.assertIn(NEW_SHA, self.code)
        # Parse array literals from source and compare exactly.
        for name, expected in (("PR_OLD_MANIFEST", OLD), ("PR_NEW_MANIFEST", NEW)):
            m = re.search(name + r"\[160\] = \{(.*?)\};", self.code, re.S)
            self.assertIsNotNone(m, name)
            vals = [int(x[:-1], 0) for x in re.findall(r"0x[0-9a-fA-F]+u", m.group(1))]
            self.assertEqual(bytes(vals), expected, name)

    def test_only_fixed_slot_write_and_read_calls(self):
        self.assertEqual(len(re.findall(r'ops\.fopen\(PR_SLOT_FILE, "w"\)', self.code)), 1)
        self.assertEqual(len(re.findall(r'ops\.fopen\(PR_SLOT_FILE, "r"\)', self.code)), 2)
        self.assertEqual(len(re.findall(r'ops\.fopen\(PR_STATE_FILE, "r"\)', self.code)), 1)
        self.assertEqual(len(re.findall(r"ops\.fopen\(", self.code)), 4)
        self.assertEqual(len(re.findall(r"ops\.fwrite\(", self.code)), 1)
        self.assertEqual(len(re.findall(r"ops\.fsync\(", self.code)), 1)
        self.assertEqual(len(re.findall(r"ops\.fread\(", self.code)), 3)
        self.assertEqual(len(re.findall(r"ops\.fclose\(", self.code)), 4)
        self.assertEqual(len(re.findall(r"ops\.set_ctx\(", self.code)), 1)
        self.assertEqual(len(re.findall(r"ops(?:\.|->)fsfirst\(", self.code)), 1)
        for forbidden in ("ops.mkdir", "ops.pf2_remove", "ops.fsnext", "rmdir", "rename("):
            self.assertNotIn(forbidden, self.code, forbidden)
        self.assertNotIn("PR_FSYS_OFF_PF2_REMOVE", self.raw)
        self.assertIn("PR_FSYS_OFF_FREAD          0x0002CC31u", self.raw)
        self.assertIn("PR_FSYS_OFF_FOPEN          0x0002CB85u", self.raw)
        self.assertIn("PR_FSYS_OFF_FWRITE         0x0002CD75u", self.raw)
        self.assertIn("PR_FSYS_OFF_FSYNC          0x0002CD55u", self.raw)
        self.assertIn("PR_FSYS_OFF_FCLOSE         0x0002C9F9u", self.raw)

    def test_no_stdout_and_only_fixed_tmpfs_result_channel(self):
        self.assertNotIn("STDOUT", self.code.upper())
        self.assertNotIn("probe_sys(PR_SYS_WRITE, 1", self.code)
        self.assertEqual(len(re.findall(r"probe_sys\(PR_SYS_WRITE\b", self.code)), 1)
        self.assertEqual(len(re.findall(r"probe_sys\(PR_SYS_UNLINK\b", self.code)), 1)
        self.assertIn("PR_RESULT_OPEN_FLAGS    193u", self.raw)
        self.assertIn("PR_RESULT_OPEN_MODE     0600u", self.raw)
        self.assertIn("UPDATE_RESULT=", self.code)
        self.assertIn("ROLLBACK_RESULT=", self.code)
        self.assertIn("PR_OLD_DIGEST_HEX", self.code)
        self.assertIn("STATE_RESULT=OK", self.code)
        self.assertIn("STATE_DIGEST_OK=", self.code)
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", self.code)

    def test_dso_artifact_pin_shape_and_scope_strings(self):
        self.assertEqual(len(self.data), runner.PIN_SIZE)
        self.assertEqual(hashlib.sha256(self.data).hexdigest(), runner.PIN_SHA256)
        BASE._load_builder().check_probe_dso(self.data)
        w = [i for i in range(0, len(self.data) - 3, 4)
             if (struct.unpack_from("<I", self.data, i)[0] & 0xFF000000) in (0xEF000000, 0xDF000000)]
        self.assertEqual(len(w), 1)
        for s in (b"A7R3_SD_SLOT_UPDATE_PROBE 1", b"E:\\A7R3EXT\\PERSIST\\SLOT_A.MF",
                  b"E:\\A7R3EXT\\PERSIST\\STATE.BIN", b"/tmp_bt/a7r3_sd_slot_update_mode",
                  OLD_SHA.encode(), NEW_SHA.encode(), b"UPDATE_RESULT=", b"STATE_RESULT=OK",
                  b"ROLLBACK_RESULT=", b"STATE_DIGEST_OK=",
                  b"3625e98d5fe63bf28b1699cd38f0590c21f9bb641d220940c2af12020b88ff51"):
            self.assertIn(s, self.data)
        for bad in (b"DISABLE", b"R1_WRITE", b"SLOT_B", b"PLUGIN_A", b"FL4_A",
                    b"nflash", b"/dev/sd", b"mkdir"):
            self.assertNotIn(bad, self.data)

    def test_runner_cli_flags_and_source_guards(self):
        def run(*args):
            return subprocess.run([sys.executable, "-B", str(RUNNER_PATH), *args],
                                  cwd=str(ROOT), capture_output=True, text=True,
                                  encoding="utf-8", errors="replace", timeout=120)
        p = run("--check-only")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn("SD slot update DSO", p.stdout)
        self.assertIn("offline only", p.stdout)
        p = run()
        self.assertEqual(p.returncode, 2)
        self.assertIn("slot update requires", p.stderr)
        p = run("--verify-state")
        self.assertEqual(p.returncode, 2)
        self.assertIn("--verify-state requires", p.stderr)
        p = run(runner.UPDATE_CONFIRM, "--verify-state", runner.VERIFY_CONFIRM)
        self.assertEqual(p.returncode, 2)
        p = run(runner.VERIFY_CONFIRM)   # verify confirm without --verify-state
        self.assertEqual(p.returncode, 2)
        p = run("--rollback-to-seq1")
        self.assertEqual(p.returncode, 2)
        self.assertIn("rollback requires", p.stderr)
        p = run(runner.ROLLBACK_CONFIRM)   # rollback confirm without --rollback-to-seq1
        self.assertEqual(p.returncode, 2)
        p = run("--rollback-to-seq1", runner.ROLLBACK_CONFIRM, runner.UPDATE_CONFIRM)
        self.assertEqual(p.returncode, 2)
        p = run("--verify-state", "--expect-seq1")
        self.assertEqual(p.returncode, 2)
        txt = RUNNER_PATH.read_text(encoding="utf-8")
        for bad in ("cmd_deploy", "init_module", "rmmod", "insmod", "modprobe", "--kmod", "--so"):
            self.assertNotIn(bad, txt)
        for needle in (runner.UPDATE_CONFIRM, runner.ROLLBACK_CONFIRM, runner.VERIFY_CONFIRM,
                       "--verify-state", "--rollback-to-seq1", "--expect-seq1",
                       runner.MODE_PATH, "BASE.inject_dso_once", "result_success",
                       "upload_tmpbt", "RM_RC_0"):
            self.assertIn(needle, txt)


class _FakeSenser:
    pass


def _make_fake_D(record):
    @contextlib.contextmanager
    def open_usb_drivers():
        yield object()

    def shell_command(dev, cmd, timeout=15):
        if not isinstance(dev, _FakeSenser):
            raise AssertionError("bad dev")
        record.setdefault("shell", []).append(cmd)
        if cmd == "echo PING":
            return "PING\n"
        if cmd == "/bin/busybox cat /proc/mounts":
            return "rootfs / rootfs rw 0 0\nnone /tmp_bt tmpfs rw 0 0\nproc /proc proc rw 0 0\n"
        if cmd.startswith("/bin/busybox rm -f /tmp_bt/a7r3_sd_slot_update_mode;"):
            if record.get("mode_uploaded"):
                record["marker_removed"] = record.get("marker_removed", 0) + 1
            return "RM_RC_0\n"
        raise AssertionError("unexpected fake shell command: " + cmd)

    def upload_tmpbt(backend, csh, remote_path, data, executable=True):
        record.setdefault("uploads", []).append((remote_path, bytes(data), executable))
        record["mode_uploaded"] = True

    return SimpleNamespace(
        open_usb_drivers=open_usb_drivers, shell_command=shell_command,
        upload_tmpbt=upload_tmpbt,
        getDevice=lambda driver: _FakeSenser(),
        SonySenserDevice=_FakeSenser,
        SenserPlatformBackend=lambda cam: ("fake-backend", cam),
        SonySenserCamera=lambda dev: ("fake-camera", dev),
        LIBDL_DLOPEN_OFF=0, LIBDL_DLERROR_OFF=0, LIBC_SVC_OFF=0,
    )


class RunnerMainTests(unittest.TestCase):
    def _run_main(self, mode: str, result_text=None):
        record = {}
        fakeD = _make_fake_D(record)
        calls = []
        default = None
        if result_text is None:
            if mode == "update":
                default = ("A7R3_SD_SLOT_UPDATE_PROBE 1\nMODE=update\nUPDATE_RESULT=OK\n"
                           "UNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n")
            elif mode == "rollback":
                default = ("A7R3_SD_SLOT_UPDATE_PROBE 1\nMODE=rollback\nROLLBACK_RESULT=OK\n"
                           "UNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n")
            else:
                seq = "1" if mode == "read1" else "2"
                default = ("A7R3_SD_SLOT_UPDATE_PROBE 1\nMODE=" + mode + "\nSTATE_HEADER_OK=1\n"
                           "STATE_SEQ=" + seq + "\nSTATE_SLOT=A\nSTATE_CODE=OK\n"
                           "STATE_DIGEST_OK=1\nSTATE_RESULT=OK\n"
                           "UNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n")

        def fake_inject(sh, backend, dso, **kw):
            calls.append({"dso": dso, "kw": kw})
            kw["transcript"]["fake_step"] = mode
            return {"probe_result_captured": True,
                    "probe_result_text": default if result_text is None else result_text,
                    "handle": 0x12345678}

        argv = ["run_sd_slot_update_probe.py"]
        if mode == "update":
            argv.append(runner.UPDATE_CONFIRM)
        elif mode == "rollback":
            argv += ["--rollback-to-seq1", runner.ROLLBACK_CONFIRM]
        elif mode == "read1":
            argv += ["--verify-state", "--expect-seq1", runner.VERIFY_CONFIRM]
        else:
            argv += ["--verify-state", runner.VERIFY_CONFIRM]
        with mock.patch.object(runner, "_write_local_logs",
                               lambda t, r, m: (ROOT / "build/persist-loader/a7r3_sd_slot_update_run_fake.log",
                                                 ROOT / "build/persist-loader/a7r3_sd_slot_update_result_fake.txt")), \
                mock.patch.object(BASE, "_import_camera_modules", lambda: (fakeD, None, None, None)), \
                mock.patch.object(BASE, "inject_dso_once", fake_inject), \
                mock.patch.object(sys, "argv", argv):
            rc = runner.main()
        return rc, calls, record

    def test_result_success_update_and_read_requirements(self):
        upd = "MODE=update\nUPDATE_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"
        self.assertTrue(runner.result_success("update", upd))
        self.assertFalse(runner.result_success("update", upd.replace("UPDATE_RESULT=OK", "UPDATE_RESULT=OLD_MISMATCH")))
        self.assertFalse(runner.result_success("update", upd.replace("UNLOCK_OK=1", "UNLOCK_OK=0")))
        self.assertFalse(runner.result_success("update", upd + "PROBE_OUTPUT_OVERFLOW=1\n"))
        read = ("MODE=read\nSTATE_RESULT=OK\nSTATE_SEQ=2\nSTATE_SLOT=A\n"
                "STATE_DIGEST_OK=1\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n")
        self.assertTrue(runner.result_success("read", read))
        for bad in (read.replace("STATE_SEQ=2", "STATE_SEQ=1"),
                    read.replace("STATE_SLOT=A", "STATE_SLOT=B"),
                    read.replace("STATE_DIGEST_OK=1", "STATE_DIGEST_OK=0"),
                    read.replace("STATE_RESULT=OK", "STATE_RESULT=MISMATCH"),
                    read.replace("PROBE_RESULT=COMPLETE", "PROBE_RESULT=UNLOCK_FAILED")):
            self.assertFalse(runner.result_success("read", bad))
        rb = "MODE=rollback\nROLLBACK_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"
        self.assertTrue(runner.result_success("rollback", rb))
        self.assertFalse(runner.result_success("rollback", rb.replace("ROLLBACK_RESULT=OK", "ROLLBACK_RESULT=OLD_MISMATCH")))
        self.assertFalse(runner.result_success("rollback", rb.replace("UNLOCK_OK=1", "UNLOCK_OK=0")))
        self.assertFalse(runner.result_success("update", rb))
        read1 = ("MODE=read1\nSTATE_RESULT=OK\nSTATE_SEQ=1\nSTATE_SLOT=A\n"
                 "STATE_DIGEST_OK=1\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n")
        self.assertTrue(runner.result_success("read1", read1))
        self.assertFalse(runner.result_success("read1", read1.replace("STATE_SEQ=1", "STATE_SEQ=2")))
        self.assertFalse(runner.result_success("read", read1))

    def test_main_update_uploads_update_marker_and_succeeds(self):
        rc, calls, record = self._run_main("update")
        self.assertEqual(rc, 0)
        self.assertEqual(len(calls), 1)
        self.assertEqual(calls[0]["dso"], runner.load_verified_dso())
        self.assertEqual(record["uploads"], [(runner.MODE_PATH, b"update", False)])
        self.assertGreaterEqual(record.get("marker_removed", 0), 1)
        self.assertIn("mode_marker_cleanup", calls[0]["kw"]["transcript"])

    def test_main_verify_state_uploads_read_marker_and_succeeds(self):
        rc, calls, record = self._run_main("read")
        self.assertEqual(rc, 0)
        self.assertEqual(len(calls), 1)
        self.assertEqual(record["uploads"], [(runner.MODE_PATH, b"read", False)])
        self.assertGreaterEqual(record.get("marker_removed", 0), 1)

    def test_main_rollback_uploads_rollback_marker_and_succeeds(self):
        rc, calls, record = self._run_main("rollback")
        self.assertEqual(rc, 0)
        self.assertEqual(len(calls), 1)
        self.assertEqual(record["uploads"], [(runner.MODE_PATH, b"rollback", False)])
        self.assertEqual(calls[0]["dso"], runner.load_verified_dso())
        self.assertGreaterEqual(record.get("marker_removed", 0), 1)

    def test_main_verify_state_seq1_uploads_read1_marker_and_succeeds(self):
        rc, calls, record = self._run_main("read1")
        self.assertEqual(rc, 0)
        self.assertEqual(len(calls), 1)
        self.assertEqual(record["uploads"], [(runner.MODE_PATH, b"read1", False)])
        self.assertGreaterEqual(record.get("marker_removed", 0), 1)

    def test_main_failures_are_nonzero_and_marker_cleaned(self):
        bads = [
            ("update", "MODE=update\nUPDATE_RESULT=OLD_MISMATCH\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"),
            ("update", "MODE=update\nUPDATE_RESULT=OK\nUNLOCK_OK=0\nPROBE_RESULT=UNLOCK_FAILED\n"),
            ("update", "MODE=update\nUPDATE_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\nPROBE_OUTPUT_OVERFLOW=1\n"),
            ("read", "MODE=read\nSTATE_RESULT=MISMATCH\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"),
            ("read", "MODE=read\nSTATE_RESULT=OK\nSTATE_SEQ=1\nSTATE_SLOT=A\nSTATE_DIGEST_OK=1\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"),
            ("rollback", "MODE=rollback\nROLLBACK_RESULT=OLD_MISMATCH\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"),
            ("rollback", "MODE=rollback\nROLLBACK_RESULT=OK\nUNLOCK_OK=0\nPROBE_RESULT=UNLOCK_FAILED\n"),
            ("read1", "MODE=read1\nSTATE_RESULT=MISMATCH\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"),
            ("read1", "MODE=read1\nSTATE_RESULT=OK\nSTATE_SEQ=2\nSTATE_SLOT=A\nSTATE_DIGEST_OK=1\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"),
        ]
        for mode, text in bads:
            rc, calls, record = self._run_main(mode, result_text=text)
            self.assertNotEqual(rc, 0, text)
            self.assertEqual(len(calls), 1)
            self.assertGreaterEqual(record.get("marker_removed", 0), 1)


if __name__ == "__main__":
    unittest.main()
