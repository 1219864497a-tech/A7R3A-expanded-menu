"""Offline tests for the controlled SD write/verify probe (persist/probe/*sd*).

NO camera/USB/ARM execution.  The real probe C is compiled twice as a host
simulator (write / verify) with fake syscalls and fake Fsys functions.
"""
from __future__ import annotations

import contextlib
import hashlib
import importlib.util
import json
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
SRC = PROBE / "a7r3_sd_write_probe.c"
HOSTSIM = PROBE / "a7r3_sd_probe_hostsim.c"
RUNNER_PATH = PROBE / "run_sd_write_probe.py"
BUILD = ROOT / "build" / "persist-loader"
HOST = BUILD / "host"
WRITE_EXE = HOST / "a7r3_sd_probe_hostsim_write.exe"
VERIFY_EXE = HOST / "a7r3_sd_probe_hostsim_verify.exe"
WRITE_DSO = BUILD / "a7r3_sd_write_probe.so"
VERIFY_DSO = BUILD / "a7r3_sd_verify_probe.so"

EXPECTED_CONTENT = (b"A7R3A-SD-WRITE-TEST-V1\n" +
                    b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_.:"
                    b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabc")
EXPECTED_LEN = 128
EXPECTED_SHA = "851988586af0ca04dc8294491062f58d28122fdcbc635f56a71ecd995fa810d5"
assert len(EXPECTED_CONTENT) == EXPECTED_LEN and hashlib.sha256(EXPECTED_CONTENT).hexdigest() == EXPECTED_SHA


def _load_runner():
    spec = importlib.util.spec_from_file_location("a7r3_sd_probe_runner_test", RUNNER_PATH)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


runner = _load_runner()
BASE = runner.BASE

_EXE_CACHE = {}


def _compile(mode: str) -> Path:
    zig = loader_tests._find_zig()
    if not zig:
        raise unittest.SkipTest("no zig compiler found (set ZIG_EXE)")
    out = WRITE_EXE if mode == "write" else VERIFY_EXE
    if out.is_file() and out.stat().st_mtime >= HOSTSIM.stat().st_mtime:
        return out
    HOST.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    env["ZIG_GLOBAL_CACHE_DIR"] = str(BUILD / "probe-zig-global")
    env["ZIG_LOCAL_CACHE_DIR"] = str(BUILD / "probe-zig-local")
    cmd = [zig, "cc", "-std=gnu99", "-O1", "-Wall", "-Wextra", "-Werror",
           "-DPR_SD_MODE_VERIFY=1" if mode == "verify" else "-DA7R3_SD_TEST_WRITE_MODE=1",
           "-o", str(out), str(HOSTSIM)]
    p = subprocess.run(cmd, cwd=str(ROOT), env=env, capture_output=True, text=True,
                       errors="replace", timeout=300)
    if p.returncode != 0:
        raise AssertionError(f"hostsim compile {mode} failed:\n{p.stdout[-2000:]}\n{p.stderr[-4000:]}")
    return out


_SIM_CACHE = {}


def run_sim(mode: str, scenario: str):
    key = (mode, scenario)
    if key in _SIM_CACHE:
        return _SIM_CACHE[key]
    exe = _compile(mode)
    p = subprocess.run([str(exe), scenario], cwd=str(ROOT), capture_output=True,
                       text=True, encoding="utf-8", errors="replace", timeout=120)
    if p.returncode != 0:
        raise AssertionError(f"hostsim {mode}/{scenario} rc={p.returncode}: {p.stderr[-2000:]}")
    sim = {}
    probe_lines = []
    for line in p.stdout.splitlines():
        if line.startswith("SIM_") and "=" in line:
            k, v = line[4:].split("=", 1)
            sim[k] = v
        else:
            probe_lines.append(line)
    result = bytes.fromhex(sim.get("RESULT_HEX", "")).decode("utf-8", "replace")
    file_bytes = bytes.fromhex(sim.get("FILE_HEX", "")) if sim.get("FILE_HEX") else b""
    out = ("\n".join(probe_lines) + "\n", sim, result, file_bytes)
    _SIM_CACHE[key] = out
    return out


class HostSimTests(unittest.TestCase):
    def test_write_happy_full_flow_and_expected_content(self):
        stdout, sim, result, fbytes = run_sim("write", "write_happy")
        self.assertEqual(stdout.strip(), "")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["STDOUT_BYTES"], "0")
        self.assertEqual(sim["SET_CTX_CALLS"], "1")
        self.assertEqual(sim["SET_CTX_CTX_OK"], "1")
        self.assertEqual(sim["OPS_BEFORE_CTX"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertEqual(sim["FIRST_WRITE_UNLOCK_CALLS"], "1")
        self.assertEqual(sim["MKDIR_CALLS"], "1")
        self.assertEqual(sim["OPEN_W_CALLS"], "1")
        self.assertEqual(sim["OPEN_R_CALLS"], "1")
        self.assertEqual(sim["FWRITE_CALLS"], "4")
        self.assertEqual(sim["FSYNC_CALLS"], "1")
        self.assertEqual(sim["FCLOSE_CALLS"], "2")
        self.assertGreaterEqual(int(sim["FREAD_CALLS"]), 1)
        self.assertEqual(sim["OVERWRITE_ATTEMPTS"], "0")
        self.assertEqual(sim["BAD_PATH_CALLS"], "0")
        self.assertEqual(sim["FILE_EXISTS_AFTER"], "1")
        self.assertEqual(sim["FILE_LEN"], "128")
        self.assertEqual(fbytes, EXPECTED_CONTENT)
        self.assertEqual(hashlib.sha256(fbytes).hexdigest(), EXPECTED_SHA)
        self.assertIn("MODE=write", result)
        self.assertIn("SD_GATES_OK=1", result)
        self.assertIn("SET_CTX_CALLED=1", result)
        self.assertIn("SET_CTX_RESTORED=0", result)
        self.assertIn(r"MKDIR_CALLED=1 MKDIR_RC=0 MKDIR_PATH=E:\A7R3EXT\PERSIST", result)
        self.assertIn("PERSIST_DIR_CONFIRMED=1", result)
        self.assertIn("TARGET_EXISTS=0 TARGET_FS_FIRST_RC=0x00000002", result)
        self.assertIn("FOPEN_W_CALLED=1 FOPEN_W_OK=1", result)
        self.assertEqual(result.count("FWRITE idx="), 4)
        for ln in result.splitlines():
            if ln.startswith("FWRITE idx="):
                self.assertIn(" size=1 count=32 ret=32 ok=1", ln)
        self.assertIn("FSYNC_RC=0", result)
        self.assertIn("FCLOSE_W_RC=0", result)
        self.assertIn("READBACK_MATCH=1", result)
        self.assertIn("FREAD_R_BYTES=128", result)
        self.assertIn("CONTENT_LEN=128", result)
        self.assertIn("CONTENT_SHA256=" + EXPECTED_SHA, result)
        self.assertIn("POST_DIR_FILE_FOUND=1", result)
        self.assertIn("POST_DIR_SCAN_OK=1", result)
        self.assertIn("WRITE_RESULT=OK", result)
        self.assertIn("UNLOCK_CALLED=1 UNLOCK_RC=0x00000000", result)
        self.assertIn("UNLOCK_OK=1", result)
        self.assertIn("PROBE_RESULT=COMPLETE", result)

    def test_write_existing_persist_dir_is_not_mkdir_again(self):
        _, sim, result, _ = run_sim("write", "write_persist_exists")
        self.assertEqual(sim["MKDIR_CALLS"], "0")
        self.assertEqual(sim["OPEN_W_CALLS"], "1")
        self.assertIn("PERSIST_DIR_PREEXISTING=1", result)
        self.assertIn("MKDIR_CALLED=0 PERSIST_DIR_CONFIRMED=1", result)
        self.assertIn("WRITE_RESULT=OK", result)
        self.assertEqual(sim["UNLOCK_CALLS"], "1")

    def test_write_refuses_existing_target_and_preserves_bytes(self):
        _, sim, result, fbytes = run_sim("write", "write_file_exists")
        self.assertEqual(sim["MKDIR_CALLS"], "0")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertEqual(sim["FWRITE_CALLS"], "0")
        self.assertEqual(sim["FSYNC_CALLS"], "0")
        self.assertEqual(sim["OVERWRITE_ATTEMPTS"], "0")
        self.assertEqual(fbytes, b"ORIGINAL-DO-NOT-OVERWRITE")
        self.assertIn("TARGET_EXISTS=1", result)
        self.assertIn("WRITE_RESULT=REFUSED_TARGET_EXISTS", result)
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")

    def test_write_mkdir_failure_aborts_without_opening_w(self):
        _, sim, result, _ = run_sim("write", "write_mkdir_fail")
        self.assertEqual(sim["MKDIR_CALLS"], "1")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertEqual(sim["FWRITE_CALLS"], "0")
        self.assertIn("WRITE_RESULT=FAIL_MKDIR_OR_CONFIRM", result)
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["FILE_EXISTS_AFTER"], "0")

    def test_write_short_fwrite_is_reported_and_fails(self):
        _, sim, result, _ = run_sim("write", "write_fwrite_short")
        self.assertEqual(sim["FWRITE_CALLS"], "1")
        self.assertEqual(sim["FSYNC_CALLS"], "1")
        self.assertEqual(sim["FCLOSE_CALLS"], "2")
        self.assertIn("FWRITE idx=0 off=0 size=1 count=32 ret=31 ok=0", result)
        self.assertIn("READBACK_MATCH=0", result)
        self.assertIn("WRITE_RESULT=FAIL", result)
        self.assertEqual(sim["FILE_LEN"], "31")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")

    def test_write_wrong_pf_or_fs_is_fail_closed_before_setctx_or_storage(self):
        for scenario, reason in (("write_pf_wrong", "PF_NOT_E"),
                                 ("write_fs_wrong", "FS_TYPE_NOT_0x03")):
            _, sim, result, _ = run_sim("write", scenario)
            self.assertEqual(sim["SET_CTX_CALLS"], "0", scenario)
            self.assertEqual(sim["MKDIR_CALLS"], "0", scenario)
            self.assertEqual(sim["OPEN_W_CALLS"], "0", scenario)
            self.assertEqual(sim["FILE_EXISTS_AFTER"], "0", scenario)
            self.assertIn("SD_GATES_OK=0 SD_GATE_REASON=" + reason, result)
            self.assertEqual(sim["UNLOCK_CALLS"], "1", scenario)
            self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0", scenario)
            self.assertEqual(sim["FD1_WRITE_CALLS"], "0", scenario)

    def test_write_non_mmc_does_not_take_mutex_or_touch_storage(self):
        _, sim, result, _ = run_sim("write", "write_non_mmc")
        self.assertEqual(sim["MUTEX_CALLS"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "0")
        self.assertEqual(sim["SET_CTX_CALLS"], "0")
        self.assertEqual(sim["MKDIR_CALLS"], "0")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertIn("PROBE_RESULT=STOP_NAME_NOT_MMC", result)
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["FILE_EXISTS_AFTER"], "0")

    def test_write_mode_result_is_not_written_when_tmpfs_bad(self):
        _, sim, result, _ = run_sim("write", "write_tmpfs_bad")
        self.assertEqual(sim["RESULT_LEN"], "0")
        self.assertEqual(sim["RESULT_OPEN_CALLS"], "0")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["FILE_EXISTS_AFTER"], "1")   # SD write happened; only result not written
        self.assertEqual(result, "")

    def test_write_unlock_failure_is_independent_of_operation_result(self):
        _, sim, result, fbytes = run_sim("write", "write_unlock_fail")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(fbytes, EXPECTED_CONTENT)
        self.assertIn("WRITE_RESULT=OK", result)            # operation result is preserved
        self.assertIn("UNLOCK_CALLED=1 UNLOCK_RC=0xffffffff", result)
        self.assertIn("\nUNLOCK_OK=0\n", result)
        self.assertNotIn("\nUNLOCK_OK=1\n", result)
        self.assertIn("\nPROBE_RESULT=UNLOCK_FAILED\n", result)
        self.assertNotIn("\nPROBE_RESULT=COMPLETE\n", result)

    def test_verify_ok_is_read_only_and_matches(self):
        _, sim, result, fbytes = run_sim("verify", "verify_ok")
        self.assertEqual(sim["MKDIR_CALLS"], "0")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertEqual(sim["FWRITE_CALLS"], "0")
        self.assertEqual(sim["FSYNC_CALLS"], "0")
        self.assertEqual(sim["OPEN_R_CALLS"], "1")
        self.assertGreaterEqual(int(sim["FREAD_CALLS"]), 1)
        self.assertEqual(sim["SET_CTX_CALLS"], "1")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(fbytes, EXPECTED_CONTENT)
        self.assertIn("MODE=verify", result)
        self.assertIn("VERIFY_FILE_EXISTS=1", result)
        self.assertIn("READBACK_MATCH=1", result)
        self.assertIn("VERIFY_RESULT=OK", result)
        self.assertIn("FOPEN_R_CALLED=1 FOPEN_R_OK=1", result)

    def test_verify_missing_and_mismatch_are_reported(self):
        _, sim, result, _ = run_sim("verify", "verify_missing")
        self.assertEqual(sim["OPEN_R_CALLS"], "0")
        self.assertIn("VERIFY_FILE_EXISTS=0", result)
        self.assertIn("VERIFY_RESULT=NOT_FOUND", result)
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["MKDIR_CALLS"], "0")
        _, sim, result, _ = run_sim("verify", "verify_mismatch")
        self.assertEqual(sim["OPEN_R_CALLS"], "1")
        self.assertIn("READBACK_MATCH=0", result)
        self.assertIn("VERIFY_RESULT=FAIL_MISMATCH", result)
        self.assertEqual(sim["FWRITE_CALLS"], "0")
        self.assertEqual(sim["MKDIR_CALLS"], "0")

    def test_verify_wrong_pf_is_fail_closed(self):
        _, sim, result, _ = run_sim("verify", "verify_pf_wrong")
        self.assertEqual(sim["SET_CTX_CALLS"], "0")
        self.assertEqual(sim["OPEN_R_CALLS"], "0")
        self.assertIn("SD_GATES_OK=0 SD_GATE_REASON=PF_NOT_E", result)
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")

    def test_verify_unlock_failure_does_not_claim_complete(self):
        _, sim, result, fbytes = run_sim("verify", "verify_unlock_fail")
        self.assertEqual(fbytes, EXPECTED_CONTENT)
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertIn("VERIFY_RESULT=OK", result)            # operation result is preserved
        self.assertIn("UNLOCK_OK=0", result)
        self.assertNotIn("\nUNLOCK_OK=1\n", result)
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", result)
        self.assertNotIn("\nPROBE_RESULT=COMPLETE\n", result)


class SourceArtifactAuditTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        raw = SRC.read_text(encoding="utf-8")
        cls.raw = raw
        cls.code = re.sub(r"/\*.*?\*/", " ", raw, flags=re.S)
        cls.code = re.sub(r"//[^\n]*", " ", cls.code)
        cls.lits = [m.group(1) for m in re.finditer(r'"((?:[^"\\\n]|\\.)*)"', cls.code)]
        cls.write = runner.load_verified_sd_dso("write")
        cls.verify = runner.load_verified_sd_dso("verify")

    def test_drive_literals_are_only_a_root_and_e_paths(self):
        drive = [s for s in self.lits if re.match(r"^[A-Za-z]:", s)]
        self.assertEqual({s.split(":", 1)[0] for s in drive}, {"A", "E"})
        self.assertEqual(sum(s.startswith("A:") for s in drive), 1)   # get_drv root only
        for s in drive:
            if s.startswith("A:"):
                self.assertEqual(s, r"A:\\")
        joined = "|".join(drive)
        for want in ("A7R3EXT", r"A7R3EXT\\PERSIST", r"A7R3EXT\\PERSIST\\R1_WRITE.TXT"):
            self.assertIn(want, joined)
        self.assertNotRegex(self.code, r'"[B-DF-Z]:')

    def test_absolute_path_literals_are_only_expected(self):
        abs_lits = {s for s in self.lits if s.startswith("/")}
        self.assertEqual(abs_lits, {"/proc/self/maps", "/proc/mounts",
                                    "/tmp_bt/a7r3_fsys_probe_result.txt", "/tmp_bt",
                                    "/dev/mmc"})

    def test_no_stdout_and_only_fixed_result_output(self):
        self.assertNotIn("A7R3_FSYS_PROBE", self.code)
        self.assertNotIn("STDOUT", self.code.upper())
        self.assertNotIn("probe_sys(PR_SYS_WRITE, 1", self.code)
        self.assertEqual(len(re.findall(r"probe_sys\(PR_SYS_WRITE\b", self.code)), 1)
        self.assertIn("probe_sys(PR_SYS_WRITE, fd,", self.code)
        self.assertRegex(self.code, r"PR_SYS_UNLINK,\s*\(intptr_t\)\(uintptr_t\)PR_RESULT_PATH,\s*0,\s*0\)")
        self.assertEqual(len(re.findall(r"probe_sys\(PR_SYS_UNLINK\b", self.code)), 1)
        self.assertIn('PR_RESULT_PATH          "/tmp_bt/a7r3_fsys_probe_result.txt"', self.raw)
        self.assertIn("PR_RESULT_OPEN_FLAGS    193u", self.raw)
        self.assertIn("PR_RESULT_OPEN_MODE     0600u", self.raw)

    def test_write_calls_are_restricted_to_the_one_dir_and_one_file(self):
        self.assertEqual(self.code.count("ops.set_ctx("), 1)
        self.assertEqual(len(re.findall(r"ops\.mkdir\(", self.code)), 1)
        self.assertRegex(self.code, r"ops\.mkdir\(PR_DIR_PERSIST\)")
        self.assertEqual(len(re.findall(r"ops\.fwrite\(", self.code)), 1)
        self.assertEqual(len(re.findall(r"ops\.fsync\(", self.code)), 1)
        self.assertEqual(len(re.findall(r'ops\.fopen\(PR_TEST_FILE, "w"\)', self.code)), 1)
        self.assertEqual(len(re.findall(r'ops\.fopen\(PR_TEST_FILE, "r"\)', self.code)), 2)
        self.assertEqual(len(re.findall(r"ops\.fopen\(", self.code)), 3)
        self.assertNotRegex(self.code, r"rmdir|rename|remove\(")
        self.assertIn("PR_SD_CONTENT_LEN 128u", self.code)
        self.assertIn(EXPECTED_SHA, self.code)
        self.assertIn("SET_CTX_RESTORED=0", self.code)
        self.assertIn("SD_GATES_OK=", self.code)
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", self.code)
        self.assertIn('pr_out_str(&out, "UNLOCK_OK=")', self.code)
        self.assertIn("PR_DRV_EXPECTED_PF         0x45u", self.code)
        self.assertIn("PR_DRV_EXPECTED_FS_TYPE    0x03u", self.code)

    def test_dso_artifacts_pins_shape_and_mode_separation(self):
        self.assertEqual(len(self.write), runner.WRITE_PIN_SIZE)
        self.assertEqual(len(self.verify), runner.VERIFY_PIN_SIZE)
        self.assertEqual(hashlib.sha256(self.write).hexdigest(), runner.WRITE_PIN_SHA256)
        self.assertEqual(hashlib.sha256(self.verify).hexdigest(), runner.VERIFY_PIN_SHA256)
        b = BASE._load_builder()
        b.check_probe_dso(self.write)
        b.check_probe_dso(self.verify)
        for name, data in (("write", self.write), ("verify", self.verify)):
            w = [i for i in range(0, len(data) - 3, 4)
                 if (struct.unpack_from("<I", data, i)[0] & 0xFF000000) in (0xEF000000, 0xDF000000)]
            self.assertEqual(len(w), 1, name)
            self.assertIn(b"A7R3_SD_PROBE 1", data)
            self.assertNotIn(b"nflash", data.lower())
            self.assertNotIn(b"/dev/sd", data)
        self.assertIn(b"WRITE_RESULT=OK", self.write)
        self.assertIn(b"VERIFY_RESULT=OK", self.verify)
        self.assertNotIn(b"VERIFY_RESULT", self.write)
        self.assertNotIn(b"FWRITE idx=", self.verify)
        self.assertNotIn(b"MKDIR_CALLED", self.verify)
        self.assertIn(EXPECTED_SHA.encode(), self.verify)

    def test_runner_cli_guards_and_check_only(self):
        def run(*args):
            return subprocess.run([sys.executable, "-B", str(RUNNER_PATH), *args],
                                  cwd=str(ROOT), capture_output=True, text=True,
                                  encoding="utf-8", errors="replace", timeout=120)

        p = run("--check-only")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn("no camera code imported", p.stdout)
        self.assertIn("write DSO", p.stdout)
        self.assertIn("verify DSO", p.stdout)
        p = run()
        self.assertEqual(p.returncode, 2)
        self.assertIn("refusing controlled SD write", p.stderr)
        p = run("--verify-existing")
        self.assertEqual(p.returncode, 2)
        self.assertIn("refusing read-only SD verify", p.stderr)
        p = run("--verify-existing", runner.WRITE_CONFIRM)
        self.assertEqual(p.returncode, 2)

    def test_runner_source_guards(self):
        txt = RUNNER_PATH.read_text(encoding="utf-8")
        for bad in ("cmd_deploy", "init_module", "rmmod", "insmod", "modprobe", "--kmod", "--so"):
            self.assertNotIn(bad, txt)
        for needle in (runner.WRITE_CONFIRM, runner.VERIFY_CONFIRM, "--verify-existing",
                       "BASE.inject_dso_once", "BASE.resolve_a7r3a_offsets"):
            self.assertIn(needle, txt)


# --------------------------------------------------------------------------
# Runner main() with fake camera / fake inject (no camera, no USB)
# --------------------------------------------------------------------------
class _FakeSenser:
    pass


def _make_fake_D_for_main():
    @contextlib.contextmanager
    def open_usb_drivers():
        yield object()

    def shell_command(dev, cmd, timeout=15):
        if not isinstance(dev, _FakeSenser):
            raise AssertionError("bad dev")
        if cmd == "echo PING":
            return "PING\n"
        if cmd == "/bin/busybox cat /proc/mounts":
            return "rootfs / rootfs rw 0 0\nnone /tmp_bt tmpfs rw 0 0\nproc /proc proc rw 0 0\n"
        raise AssertionError("unexpected fake shell command: " + cmd)

    d = SimpleNamespace(
        open_usb_drivers=open_usb_drivers, shell_command=shell_command,
        getDevice=lambda driver: _FakeSenser(),
        SonySenserDevice=_FakeSenser,
        SenserPlatformBackend=lambda cam: ("fake-backend", cam),
        SonySenserCamera=lambda dev: ("fake-camera", dev),
        LIBDL_DLOPEN_OFF=0, LIBDL_DLERROR_OFF=0, LIBC_SVC_OFF=0,
    )
    return d


class RunnerMainTests(unittest.TestCase):
    def _run_main(self, mode: str, argv, result_text=None, captured=True):
        fakeD = _make_fake_D_for_main()
        calls = []
        transcript_seen = {}

        def fake_inject(sh, backend, dso, **kw):
            calls.append({"dso": dso, "kw": kw})
            transcript = kw["transcript"]
            transcript["fake_step"] = mode
            transcript_seen.update(transcript)
            marker = "WRITE_RESULT=OK" if mode == "write" else "VERIFY_RESULT=OK"
            text = result_text if result_text is not None else (
                "A7R3_SD_PROBE 1\nMODE=" + mode + "\n" + marker +
                "\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n")
            return {"probe_result_captured": captured,
                    "probe_result_text": text,
                    "handle": 0x12345678}

        with mock.patch.object(runner, "_write_local_logs",
                               lambda t, r, m: (ROOT / "build/persist-loader/a7r3_sd_probe_run_fake.log",
                                                ROOT / "build/persist-loader/a7r3_sd_probe_result_fake.txt")), \
                mock.patch.object(BASE, "_import_camera_modules", lambda: (fakeD, None, None, None)), \
                mock.patch.object(BASE, "inject_dso_once", fake_inject), \
                mock.patch.object(sys, "argv", argv):
            rc = runner.main()
        return rc, calls, transcript_seen

    def test_main_write_mode_injects_write_dso_and_reports_ok(self):
        rc, calls, tr = self._run_main("write", ["run_sd_write_probe.py", runner.WRITE_CONFIRM])
        self.assertEqual(rc, 0)
        self.assertEqual(len(calls), 1)
        self.assertEqual(calls[0]["dso"], runner.load_verified_sd_dso("write"))
        self.assertIn("fake_step", tr)
        self.assertEqual(calls[0]["kw"]["offsets"], dict(BASE.A7R3A_OFFSETS))

    def test_main_verify_mode_injects_verify_dso_and_reports_ok(self):
        rc, calls, tr = self._run_main("verify", ["run_sd_write_probe.py", "--verify-existing",
                                                   runner.VERIFY_CONFIRM])
        self.assertEqual(rc, 0)
        self.assertEqual(len(calls), 1)
        self.assertEqual(calls[0]["dso"], runner.load_verified_sd_dso("verify"))
        self.assertIn("fake_step", tr)

    def test_result_success_requires_unlock_complete_and_no_overflow(self):
        ok = ("WRITE_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n")
        self.assertTrue(runner.result_success("write", ok))
        self.assertTrue(runner.result_success("verify",
                                              ok.replace("WRITE_RESULT", "VERIFY_RESULT")))
        self.assertFalse(runner.result_success("verify", ok))
        self.assertFalse(runner.result_success("write", None))
        self.assertFalse(runner.result_success(
            "write", "WRITE_RESULT=OK\nUNLOCK_OK=0\nPROBE_RESULT=COMPLETE\n"))
        self.assertFalse(runner.result_success(
            "write", "WRITE_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=UNLOCK_FAILED\n"))
        self.assertFalse(runner.result_success(
            "write", "WRITE_RESULT=OK\nPROBE_RESULT=COMPLETE\n"))
        self.assertFalse(runner.result_success(
            "write", "WRITE_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"
                     "PROBE_OUTPUT_OVERFLOW=1\n"))

    def test_main_unlock_failure_is_nonzero_even_when_write_result_ok(self):
        bad = ("A7R3_SD_PROBE 1\nMODE=write\nWRITE_RESULT=OK\n"
               "UNLOCK_CALLED=1 UNLOCK_RC=0xffffffff\nUNLOCK_OK=0\n"
               "PROBE_RESULT=UNLOCK_FAILED\n")
        rc, calls, tr = self._run_main("write", ["run_sd_write_probe.py", runner.WRITE_CONFIRM],
                                       result_text=bad)
        self.assertNotEqual(rc, 0)
        self.assertEqual(len(calls), 1)

    def test_main_overflow_or_missing_complete_is_nonzero(self):
        for text in ("WRITE_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"
                     "PROBE_OUTPUT_OVERFLOW=1\n",
                     "WRITE_RESULT=OK\nUNLOCK_OK=1\n"):
            rc, _, _ = self._run_main("write", ["run_sd_write_probe.py", runner.WRITE_CONFIRM],
                                      result_text=text)
            self.assertNotEqual(rc, 0, text)


if __name__ == "__main__":
    unittest.main()
