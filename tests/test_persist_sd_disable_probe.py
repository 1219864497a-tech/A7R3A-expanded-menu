"""Offline tests for the single-DSO SD DISABLE set/clear probe.

No camera/USB/ARM: host sim compiles the real probe core with fake syscalls/
Fsys; the runner main tests patch camera import + inject.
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
SRC = PROBE / "a7r3_sd_disable_probe.c"
HOSTSIM = PROBE / "a7r3_sd_disable_hostsim.c"
RUNNER_PATH = PROBE / "run_sd_disable_probe.py"
BUILD = ROOT / "build" / "persist-loader"
HOST = BUILD / "host"
EXE = HOST / "a7r3_sd_disable_hostsim.exe"
DSO = BUILD / "a7r3_sd_disable_probe.so"


def _load_runner():
    spec = importlib.util.spec_from_file_location("a7r3_sd_disable_runner_test", RUNNER_PATH)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


runner = _load_runner()
BASE = runner.BASE


def _compile():
    zig = loader_tests._find_zig()
    if not zig:
        raise unittest.SkipTest("no zig compiler found (set ZIG_EXE)")
    if EXE.is_file() and EXE.stat().st_mtime >= HOSTSIM.stat().st_mtime:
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
        raise AssertionError(f"SD disable hostsim compile failed:\n{p.stdout[-2000:]}\n{p.stderr[-4000:]}")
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
    probe_lines = []
    for line in p.stdout.splitlines():
        if line.startswith("SIM_") and "=" in line:
            k, v = line[4:].split("=", 1)
            sim[k] = v
        else:
            probe_lines.append(line)
    result = bytes.fromhex(sim.get("RESULT_HEX", "")).decode("utf-8", "replace")
    out = ("\n".join(probe_lines) + "\n", sim, result)
    _SIM_CACHE[scenario] = out
    return out


def _lines(text):
    return {ln.strip() for ln in text.splitlines()}


class HostSimTests(unittest.TestCase):
    def test_set_ok_writes_one_byte_and_confirms_presence(self):
        stdout, sim, result = run_sim("set_ok")
        self.assertEqual(stdout.strip(), "")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["STDOUT_BYTES"], "0")
        self.assertEqual(sim["SET_CTX_CALLS"], "1")
        self.assertEqual(sim["SET_CTX_CTX_OK"], "1")
        self.assertEqual(sim["OPS_BEFORE_CTX"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertEqual(sim["FIRST_WRITE_UNLOCK_CALLS"], "1")
        self.assertEqual(sim["FSFIRST_CALLS"], "2")
        self.assertEqual(sim["OPEN_W_CALLS"], "1")
        self.assertEqual(sim["FWRITE_CALLS"], "1")
        self.assertEqual(sim["FSYNC_CALLS"], "1")
        self.assertEqual(sim["FCLOSE_CALLS"], "1")
        self.assertEqual(sim["OVERWRITE_ATTEMPTS"], "0")
        self.assertEqual(sim["REMOVE_CALLS"], "0")
        self.assertEqual(sim["REMOVE_BAD_PATH"], "0")
        self.assertEqual(sim["DISABLE_EXISTS_AFTER"], "1")
        self.assertEqual(sim["DISABLE_LEN"], "1")
        self.assertEqual(sim["DISABLE_HEX"], "31")       # ASCII '1'
        self.assertEqual(sim["BAD_FS_PATH_CALLS"], "0")
        self.assertIn("MODE=set", _lines(result))
        self.assertIn("MODE_FILE_OK=1", _lines(result))
        self.assertIn("SD_GATES_OK=1", result)
        self.assertIn("SET_CTX_RESTORED=0", result)
        self.assertIn("DISABLE_EXISTS_BEFORE=0", result)
        self.assertIn(r"FOPEN_W_CALLED=1 FOPEN_W_OK=1 FOPEN_W_PATH=E:\A7R3EXT\PERSIST\DISABLE", result)
        self.assertIn("FWRITE_CALLED=1 FWRITE_BYTES=1 FWRITE_EXPECTED=1", result)
        self.assertIn("FSYNC_RC=0", result)
        self.assertIn("FCLOSE_W_RC=0", result)
        self.assertIn("DISABLE_EXISTS_AFTER=1", result)
        self.assertIn("SET_RESULT=OK", _lines(result))
        self.assertIn("UNLOCK_OK=1", _lines(result))
        self.assertIn("PROBE_RESULT=COMPLETE", _lines(result))

    def test_set_refuses_existing_file_without_overwrite(self):
        _, sim, result = run_sim("set_already_exists")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertEqual(sim["FWRITE_CALLS"], "0")
        self.assertEqual(sim["OVERWRITE_ATTEMPTS"], "0")
        self.assertEqual(sim["DISABLE_EXISTS_AFTER"], "1")
        self.assertIn("DISABLE_EXISTS_BEFORE=1", result)
        self.assertIn("SET_RESULT=ALREADY_EXISTS", _lines(result))
        self.assertNotIn("SET_RESULT=OK", _lines(result))

    def test_set_fopen_failure_aborts_without_fwrite(self):
        _, sim, result = run_sim("set_fopen_fail")
        self.assertEqual(sim["OPEN_W_CALLS"], "1")
        self.assertEqual(sim["FWRITE_CALLS"], "0")
        self.assertEqual(sim["FSYNC_CALLS"], "0")
        self.assertEqual(sim["DISABLE_EXISTS_AFTER"], "0")
        self.assertIn("SET_RESULT=FAIL_FOPEN_W", _lines(result))
        self.assertNotIn("SET_RESULT=OK", _lines(result))

    def test_set_write_fsync_fclose_failures_are_reported_and_not_ok(self):
        for scenario, marker in (("set_write_fail", "SET_RESULT=WRITE_FAILED"),
                                 ("set_fsync_fail", "SET_RESULT=FSYNC_FAILED"),
                                 ("set_fclose_fail", "SET_RESULT=FCLOSE_FAILED")):
            _, sim, result = run_sim(scenario)
            self.assertEqual(sim["OPEN_W_CALLS"], "1", scenario)
            self.assertEqual(sim["FWRITE_CALLS"], "1", scenario)
            self.assertEqual(sim["FSYNC_CALLS"], "1", scenario)
            self.assertEqual(sim["FCLOSE_CALLS"], "1", scenario)
            self.assertIn(marker, _lines(result), scenario)
            self.assertNotIn("SET_RESULT=OK", _lines(result), scenario)

    def test_set_unlock_failure_keeps_set_result_but_not_complete(self):
        _, sim, result = run_sim("set_unlock_fail")
        self.assertEqual(sim["OPEN_W_CALLS"], "1")
        self.assertEqual(sim["DISABLE_EXISTS_AFTER"], "1")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertIn("SET_RESULT=OK", _lines(result))
        self.assertIn("UNLOCK_OK=0", _lines(result))
        self.assertNotIn("UNLOCK_OK=1", _lines(result))
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", _lines(result))
        self.assertNotIn("PROBE_RESULT=COMPLETE", _lines(result))

    def test_set_wrong_pf_or_fs_fail_closed_before_setctx_or_ops(self):
        for scenario, reason in (("set_pf_wrong", "PF_NOT_E"),
                                 ("set_fs_wrong", "FS_TYPE_NOT_0x03")):
            _, sim, result = run_sim(scenario)
            self.assertEqual(sim["SET_CTX_CALLS"], "0", scenario)
            self.assertEqual(sim["FSFIRST_CALLS"], "0", scenario)
            self.assertEqual(sim["OPEN_W_CALLS"], "0", scenario)
            self.assertEqual(sim["FWRITE_CALLS"], "0", scenario)
            self.assertIn("SD_GATES_OK=0 SD_GATE_REASON=" + reason, result)
            self.assertEqual(sim["UNLOCK_CALLS"], "1", scenario)
            self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0", scenario)
            self.assertNotIn("SET_RESULT=OK", _lines(result))

    def test_set_non_tmpfs_result_channel_suppressed_only(self):
        _, sim, result = run_sim("set_tmpfs_bad")
        self.assertEqual(sim["OPEN_W_CALLS"], "1")
        self.assertEqual(sim["DISABLE_EXISTS_AFTER"], "1")
        self.assertEqual(sim["RESULT_LEN"], "0")
        self.assertEqual(sim["RESULT_OPEN_CALLS"], "0")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")

    def test_clear_ok_removes_only_disable(self):
        _, sim, result = run_sim("clear_ok")
        self.assertEqual(sim["FSFIRST_CALLS"], "2")
        self.assertEqual(sim["REMOVE_CALLS"], "1")
        self.assertEqual(sim["REMOVE_BAD_PATH"], "0")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertEqual(sim["FWRITE_CALLS"], "0")
        self.assertEqual(sim["FSYNC_CALLS"], "0")
        self.assertEqual(sim["DISABLE_EXISTS_AFTER"], "0")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertIn("MODE=clear", _lines(result))
        self.assertIn("DISABLE_EXISTS_BEFORE=1", result)
        self.assertIn(r"PF2_REMOVE_CALLED=1 PF2_REMOVE_PATH=E:\A7R3EXT\PERSIST\DISABLE", result)
        self.assertIn("PF2_REMOVE_RC=0x00000000", result)
        self.assertIn("DISABLE_EXISTS_AFTER=0", result)
        self.assertIn("CLEAR_RESULT=OK", _lines(result))
        self.assertIn("UNLOCK_OK=1", _lines(result))
        self.assertIn("PROBE_RESULT=COMPLETE", _lines(result))

    def test_clear_missing_does_not_call_remove(self):
        _, sim, result = run_sim("clear_missing")
        self.assertEqual(sim["FSFIRST_CALLS"], "1")
        self.assertEqual(sim["REMOVE_CALLS"], "0")
        self.assertIn("DISABLE_EXISTS_BEFORE=0", result)
        self.assertIn("CLEAR_RESULT=NOT_FOUND", _lines(result))
        self.assertNotIn("PF2_REMOVE_CALLED=1", result)
        self.assertNotIn("CLEAR_RESULT=OK", _lines(result))

    def test_clear_failure_or_still_exists_is_not_ok(self):
        _, sim, result = run_sim("clear_remove_fail")
        self.assertEqual(sim["REMOVE_CALLS"], "1")
        self.assertEqual(sim["DISABLE_EXISTS_AFTER"], "1")
        self.assertIn("CLEAR_RESULT=REMOVE_FAILED", _lines(result))
        self.assertNotIn("CLEAR_RESULT=OK", _lines(result))
        _, sim, result = run_sim("clear_still_exists")
        self.assertEqual(sim["REMOVE_CALLS"], "1")
        self.assertEqual(sim["DISABLE_EXISTS_AFTER"], "1")
        self.assertIn("PF2_REMOVE_RC=0x00000000", result)
        self.assertIn("CLEAR_RESULT=STILL_EXISTS", _lines(result))
        self.assertNotIn("CLEAR_RESULT=OK", _lines(result))

    def test_clear_unlock_failure_keeps_clear_result_but_not_complete(self):
        _, sim, result = run_sim("clear_unlock_fail")
        self.assertEqual(sim["REMOVE_CALLS"], "1")
        self.assertEqual(sim["DISABLE_EXISTS_AFTER"], "0")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertIn("CLEAR_RESULT=OK", _lines(result))
        self.assertIn("UNLOCK_OK=0", _lines(result))
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", _lines(result))
        self.assertNotIn("PROBE_RESULT=COMPLETE", _lines(result))

    def test_clear_wrong_pf_or_fs_fail_closed(self):
        for scenario, reason in (("clear_pf_wrong", "PF_NOT_E"),
                                 ("clear_fs_wrong", "FS_TYPE_NOT_0x03")):
            _, sim, result = run_sim(scenario)
            self.assertEqual(sim["SET_CTX_CALLS"], "0", scenario)
            self.assertEqual(sim["FSFIRST_CALLS"], "0", scenario)
            self.assertEqual(sim["REMOVE_CALLS"], "0", scenario)
            self.assertIn("SD_GATES_OK=0 SD_GATE_REASON=" + reason, result)
            self.assertEqual(sim["UNLOCK_CALLS"], "1", scenario)
            self.assertNotIn("CLEAR_RESULT=OK", _lines(result))

    def test_invalid_mode_marker_stops_before_any_fsys_or_lock(self):
        _, sim, result = run_sim("mode_invalid")
        self.assertEqual(sim["SET_CTX_CALLS"], "0")
        self.assertEqual(sim["FSFIRST_CALLS"], "0")
        self.assertEqual(sim["OPEN_W_CALLS"], "0")
        self.assertEqual(sim["REMOVE_CALLS"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "0")
        self.assertIn("MODE=invalid", _lines(result))
        self.assertIn("PROBE_RESULT=STOP_MODE_FILE_INVALID", _lines(result))


class SourceArtifactAuditTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = SRC.read_text(encoding="utf-8")
        code = re.sub(r"/\*.*?\*/", " ", cls.raw, flags=re.S)
        cls.code = re.sub(r"//[^\n]*", " ", code)
        cls.lits = [m.group(1) for m in re.finditer(r'"((?:[^"\\\n]|\\.)*)"', cls.code)]
        cls.data = runner.load_verified_dso()

    def test_only_fixed_disable_path_and_a_root_drive_literals(self):
        drive = [s for s in self.lits if re.match(r"^[A-Za-z]:", s)]
        self.assertEqual(sorted(drive), sorted([r"A:\\", r"E:\\A7R3EXT\\PERSIST\\DISABLE"]))
        for bad in ("STATE.BIN", "R1_WRITE", "SLOT_A", "SLOT_B", "PLUGIN_A", "FL4_A",
                    "MANIFEST", "addon_arm", "remove(\"STATE"):
            self.assertNotIn(bad, self.code)
        self.assertIn('PR_MODE_PATH        "/tmp_bt/a7r3_sd_disable_mode"', self.raw)

    def test_absolute_path_literals_are_only_expected(self):
        abs_lits = {s for s in self.lits if s.startswith("/")}
        self.assertEqual(abs_lits, {"/proc/self/maps", "/proc/mounts",
                                    "/tmp_bt/a7r3_fsys_probe_result.txt", "/tmp_bt",
                                    "/dev/mmc", "/tmp_bt/a7r3_sd_disable_mode"})

    def test_write_and_remove_calls_are_restricted_to_fixed_disable_path(self):
        self.assertEqual(len(re.findall(r'ops\.fopen\(PR_DISABLE_FILE, "w"\)', self.code)), 1)
        self.assertEqual(len(re.findall(r"ops\.fopen\(", self.code)), 1)
        self.assertEqual(len(re.findall(r"ops\.fwrite\(", self.code)), 1)
        self.assertEqual(len(re.findall(r"ops\.fsync\(", self.code)), 1)
        self.assertEqual(len(re.findall(r"ops\.fclose\(", self.code)), 1)
        self.assertEqual(len(re.findall(r"ops\.pf2_remove\(", self.code)), 1)
        self.assertIn("ops.pf2_remove(PR_DISABLE_FILE)", self.code)
        self.assertEqual(len(re.findall(r"ops\.set_ctx\(", self.code)), 1)
        self.assertEqual(len(re.findall(r"ops(?:\.|->)fsfirst\(", self.code)), 1)
        for forbidden in ("ops.mkdir", "ops.fread", "ops.fsnext", "rmdir", "rename("):
            self.assertNotIn(forbidden, self.code, forbidden)
        for off in ("0x0002D0D9u", "0x0002CB85u", "0x0002CD75u", "0x0002CD55u", "0x0002C9F9u"):
            self.assertIn(off, self.code)
        self.assertIn('PR_FSYS_OFF_PF2_REMOVE     0x0002D0D9u', self.code)

    def test_no_stdout_and_only_fixed_tmpfs_result_channel(self):
        self.assertNotIn("STDOUT", self.code.upper())
        self.assertNotIn("probe_sys(PR_SYS_WRITE, 1", self.code)
        self.assertEqual(len(re.findall(r"probe_sys\(PR_SYS_WRITE\b", self.code)), 1)
        self.assertEqual(len(re.findall(r"probe_sys\(PR_SYS_UNLINK\b", self.code)), 1)
        self.assertIn("PR_RESULT_OPEN_FLAGS    193u", self.raw)
        self.assertIn("PR_RESULT_OPEN_MODE     0600u", self.raw)
        self.assertIn("SET_RESULT=OK", self.code)
        self.assertIn("CLEAR_RESULT=OK", self.code)
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", self.code)
        self.assertIn("STOP_MODE_FILE_INVALID", self.code)

    def test_dso_artifact_pin_shape_and_scope_strings(self):
        self.assertEqual(len(self.data), runner.PIN_SIZE)
        self.assertEqual(hashlib.sha256(self.data).hexdigest(), runner.PIN_SHA256)
        BASE._load_builder().check_probe_dso(self.data)
        w = [i for i in range(0, len(self.data) - 3, 4)
             if (struct.unpack_from("<I", self.data, i)[0] & 0xFF000000) in (0xEF000000, 0xDF000000)]
        self.assertEqual(len(w), 1)
        for s in (b"A7R3_SD_DISABLE_PROBE 1", b"E:\\A7R3EXT\\PERSIST\\DISABLE",
                  b"/tmp_bt/a7r3_sd_disable_mode", b"SET_RESULT=OK", b"CLEAR_RESULT=OK",
                  b"PROBE_RESULT=UNLOCK_FAILED", b"PF2_REMOVE_RC="):
            self.assertIn(s, self.data)
        for bad in (b"STATE.BIN", b"R1_WRITE", b"SLOT_A", b"PLUGIN_A", b"FL4_A",
                    b"nflash", b"/dev/sd", b"mkdir"):
            self.assertNotIn(bad, self.data)

    def test_runner_cli_flags_and_source_guards(self):
        def run(*args):
            return subprocess.run([sys.executable, "-B", str(RUNNER_PATH), *args],
                                  cwd=str(ROOT), capture_output=True, text=True,
                                  encoding="utf-8", errors="replace", timeout=120)
        p = run("--check-only")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn("SD disable DSO", p.stdout)
        self.assertIn("offline only", p.stdout)
        p = run()
        self.assertEqual(p.returncode, 2)
        self.assertIn("specify exactly one", p.stderr)
        p = run(runner.SET_CONFIRM, runner.CLEAR_CONFIRM)
        self.assertEqual(p.returncode, 2)
        self.assertIn("specify exactly one", p.stderr)
        txt = RUNNER_PATH.read_text(encoding="utf-8")
        for bad in ("cmd_deploy", "init_module", "rmmod", "insmod", "modprobe", "--kmod", "--so"):
            self.assertNotIn(bad, txt)
        for needle in (runner.SET_CONFIRM, runner.CLEAR_CONFIRM, runner.MODE_PATH,
                       "BASE.inject_dso_once", "BASE.resolve_a7r3a_offsets", "result_success",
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
        if cmd.startswith("/bin/busybox rm -f /tmp_bt/a7r3_sd_disable_mode;"):
            if not record.get("mode_uploaded"):
                # preclean or final cleanup both succeed (rm -f is idempotent)
                return "RM_RC_0\n"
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

        def fake_inject(sh, backend, dso, **kw):
            calls.append({"dso": dso, "kw": kw})
            kw["transcript"]["fake_step"] = mode
            if result_text is not None:
                text = result_text
            elif mode == "set":
                text = ("A7R3_SD_DISABLE_PROBE 1\nMODE=set\nSET_RESULT=OK\n"
                        "UNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n")
            else:
                text = ("A7R3_SD_DISABLE_PROBE 1\nMODE=clear\nCLEAR_RESULT=OK\n"
                        "UNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n")
            return {"probe_result_captured": True, "probe_result_text": text,
                    "handle": 0x12345678}

        flag = runner.SET_CONFIRM if mode == "set" else runner.CLEAR_CONFIRM
        with mock.patch.object(runner, "_write_local_logs",
                               lambda t, r, m: (ROOT / "build/persist-loader/a7r3_sd_disable_run_fake.log",
                                                 ROOT / "build/persist-loader/a7r3_sd_disable_result_fake.txt")), \
                mock.patch.object(BASE, "_import_camera_modules", lambda: (fakeD, None, None, None)), \
                mock.patch.object(BASE, "inject_dso_once", fake_inject), \
                mock.patch.object(sys, "argv", ["run_sd_disable_probe.py", flag]):
            rc = runner.main()
        return rc, calls, record

    def test_result_success_requires_mode_ok_unlock_complete_and_no_overflow(self):
        self.assertTrue(runner.result_success(
            "set", "MODE=set\nSET_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"))
        self.assertTrue(runner.result_success(
            "clear", "MODE=clear\nCLEAR_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"))
        self.assertFalse(runner.result_success(
            "set", "MODE=clear\nSET_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"))
        self.assertFalse(runner.result_success(
            "set", "MODE=set\nSET_RESULT=ALREADY_EXISTS\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"))
        self.assertFalse(runner.result_success(
            "clear", "MODE=clear\nCLEAR_RESULT=OK\nUNLOCK_OK=0\nPROBE_RESULT=COMPLETE\n"))
        self.assertFalse(runner.result_success(
            "clear", "MODE=clear\nCLEAR_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=UNLOCK_FAILED\n"))
        self.assertFalse(runner.result_success(
            "set", "MODE=set\nSET_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\nPROBE_OUTPUT_OVERFLOW=1\n"))

    def test_main_set_uploads_set_mode_marker_then_cleans_it(self):
        rc, calls, record = self._run_main("set")
        self.assertEqual(rc, 0)
        self.assertEqual(len(calls), 1)
        self.assertEqual(calls[0]["dso"], runner.load_verified_dso())
        self.assertEqual(record["uploads"], [(runner.MODE_PATH, b"set", False)])
        self.assertGreaterEqual(record.get("marker_removed", 0), 1)
        self.assertIn("mode_marker_cleanup", calls[0]["kw"]["transcript"])
        self.assertEqual(calls[0]["kw"]["offsets"], dict(BASE.A7R3A_OFFSETS))

    def test_main_clear_uploads_clear_mode_marker_and_succeeds(self):
        rc, calls, record = self._run_main("clear")
        self.assertEqual(rc, 0)
        self.assertEqual(record["uploads"], [(runner.MODE_PATH, b"clear", False)])
        self.assertEqual(calls[0]["dso"], runner.load_verified_dso())
        self.assertGreaterEqual(record.get("marker_removed", 0), 1)

    def test_main_unlock_failure_mode_mismatch_and_overflow_are_nonzero(self):
        bad_results = [
            ("set", "MODE=set\nSET_RESULT=OK\nUNLOCK_OK=0\nPROBE_RESULT=UNLOCK_FAILED\n"),
            ("set", "MODE=set\nSET_RESULT=ALREADY_EXISTS\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"),
            ("clear", "MODE=clear\nCLEAR_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\nPROBE_OUTPUT_OVERFLOW=1\n"),
            ("clear", "MODE=clear\nCLEAR_RESULT=REMOVE_FAILED\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"),
        ]
        for mode, text in bad_results:
            rc, calls, record = self._run_main(mode, result_text=text)
            self.assertNotEqual(rc, 0, text)
            self.assertEqual(len(calls), 1)
            self.assertGreaterEqual(record.get("marker_removed", 0), 1)


if __name__ == "__main__":
    unittest.main()
