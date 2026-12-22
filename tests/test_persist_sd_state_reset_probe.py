"""Offline tests for the minimal SD STATE.BIN reset probe (OFFLINE ONLY).

No camera/USB/ARM execution: host simulator compiles the real probe core with
fake syscalls/Fsys; runner tests patch camera import/inject.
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
SRC = PROBE / "a7r3_sd_state_reset_probe.c"
HOSTSIM = PROBE / "a7r3_sd_state_reset_hostsim.c"
RUNNER_PATH = PROBE / "run_sd_state_reset_probe.py"
BUILD = ROOT / "build" / "persist-loader"
HOST = BUILD / "host"
EXE = HOST / "a7r3_sd_state_reset_hostsim.exe"
DSO = BUILD / "a7r3_sd_state_reset_probe.so"
FW_FSYS = ROOT / "build" / "fw_r3a" / "libInfraFsys.so"


def _load_runner():
    spec = importlib.util.spec_from_file_location("a7r3_state_reset_runner_test", RUNNER_PATH)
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
        raise AssertionError(f"state-reset hostsim compile failed:\n{p.stdout[-2000:]}\n{p.stderr[-4000:]}")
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
    def test_reset_ok_deletes_only_the_fixed_state_file(self):
        stdout, sim, result = run_sim("reset_ok")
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
        self.assertEqual(sim["REMOVE_CALLS"], "1")
        self.assertEqual(sim["REMOVE_BAD_PATH"], "0")
        self.assertEqual(sim["BAD_FS_PATH_CALLS"], "0")
        self.assertEqual(sim["MUTEX_CALLS"], "1")
        self.assertEqual(sim["MOUNT_CALLS"], "1")
        self.assertEqual(sim["DRV_CALLS"], "1")
        self.assertEqual(sim["STATE_EXISTS_AFTER"], "0")
        self.assertIn("MODE=state_reset", result)
        self.assertIn("SD_GATES_OK=1", result)
        self.assertIn("SET_CTX_CALLED=1", result)
        self.assertIn("SET_CTX_RESTORED=0", result)
        self.assertIn("FSFIRST_EXACT label=STATE_BIN_BEFORE RC=0x00000000", result)
        self.assertIn("name=STATE.BIN", result)
        self.assertIn("STATE_EXISTS_BEFORE=1", result)
        self.assertIn(r"PF2_REMOVE_CALLED=1 PF2_REMOVE_PATH=E:\A7R3EXT\PERSIST\STATE.BIN", result)
        self.assertIn("PF2_REMOVE_RC=0x00000000", result)
        self.assertIn("STATE_EXISTS_AFTER=0", result)
        self.assertIn("RESET_RESULT=OK", result)
        self.assertIn("UNLOCK_CALLED=1 UNLOCK_RC=0x00000000", result)
        self.assertIn("UNLOCK_OK=1", _lines(result))
        self.assertIn("PROBE_RESULT=COMPLETE", _lines(result))

    def test_missing_state_file_never_calls_remove(self):
        _, sim, result = run_sim("reset_missing")
        self.assertEqual(sim["FSFIRST_CALLS"], "1")
        self.assertEqual(sim["REMOVE_CALLS"], "0")
        self.assertIn("STATE_EXISTS_BEFORE=0", result)
        self.assertIn("RESET_RESULT=NOT_FOUND", result)
        self.assertNotIn("PF2_REMOVE_CALLED=1", result)
        self.assertNotIn("RESET_RESULT=OK", _lines(result))
        self.assertEqual(sim["UNLOCK_CALLS"], "1")

    def test_remove_failure_is_reported_and_not_success(self):
        _, sim, result = run_sim("reset_remove_fail")
        self.assertEqual(sim["REMOVE_CALLS"], "1")
        self.assertEqual(sim["REMOVE_BAD_PATH"], "0")
        self.assertEqual(sim["STATE_EXISTS_AFTER"], "1")
        self.assertIn("PF2_REMOVE_RC=0xffffffff", result)
        self.assertIn("STATE_EXISTS_AFTER=1", result)
        self.assertIn("RESET_RESULT=REMOVE_FAILED", result)
        self.assertNotIn("RESET_RESULT=OK", _lines(result))
        self.assertEqual(sim["UNLOCK_CALLS"], "1")

    def test_remove_returning_zero_but_file_still_listed_is_not_ok(self):
        _, sim, result = run_sim("reset_still_exists")
        self.assertEqual(sim["REMOVE_CALLS"], "1")
        self.assertEqual(sim["STATE_EXISTS_AFTER"], "1")
        self.assertIn("PF2_REMOVE_RC=0x00000000", result)
        self.assertIn("STATE_EXISTS_AFTER=1", result)
        self.assertIn("RESET_RESULT=STILL_EXISTS", result)
        self.assertNotIn("RESET_RESULT=OK", _lines(result))

    def test_unlock_failure_keeps_reset_result_but_not_complete(self):
        _, sim, result = run_sim("reset_unlock_fail")
        self.assertEqual(sim["REMOVE_CALLS"], "1")
        self.assertEqual(sim["STATE_EXISTS_AFTER"], "0")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertIn("RESET_RESULT=OK", _lines(result))
        self.assertIn("UNLOCK_OK=0", _lines(result))
        self.assertNotIn("UNLOCK_OK=1", _lines(result))
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", _lines(result))
        self.assertNotIn("PROBE_RESULT=COMPLETE", _lines(result))
        self.assertEqual(sim["UNLOCK_CALLS"], "1")

    def test_wrong_pf_or_fs_gate_fails_before_setctx_fsfirst_or_remove(self):
        for scenario, reason in (("reset_pf_wrong", "PF_NOT_E"),
                                 ("reset_fs_wrong", "FS_TYPE_NOT_0x03")):
            _, sim, result = run_sim(scenario)
            self.assertEqual(sim["SET_CTX_CALLS"], "0", scenario)
            self.assertEqual(sim["FSFIRST_CALLS"], "0", scenario)
            self.assertEqual(sim["REMOVE_CALLS"], "0", scenario)
            self.assertIn("SD_GATES_OK=0 SD_GATE_REASON=" + reason, result)
            self.assertEqual(sim["UNLOCK_CALLS"], "1", scenario)
            self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0", scenario)
            self.assertNotIn("RESET_RESULT=OK", _lines(result))

    def test_non_mmc_does_not_take_mutex_setctx_or_remove(self):
        _, sim, result = run_sim("reset_non_mmc")
        self.assertEqual(sim["MUTEX_CALLS"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "0")
        self.assertEqual(sim["SET_CTX_CALLS"], "0")
        self.assertEqual(sim["FSFIRST_CALLS"], "0")
        self.assertEqual(sim["REMOVE_CALLS"], "0")
        self.assertIn("PROBE_RESULT=STOP_NAME_NOT_MMC", result)
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")

    def test_non_tmpfs_result_channel_blocks_only_the_result_write(self):
        _, sim, result = run_sim("reset_tmpfs_bad")
        self.assertEqual(sim["REMOVE_CALLS"], "1")
        self.assertEqual(sim["STATE_EXISTS_AFTER"], "0")
        self.assertEqual(sim["RESULT_LEN"], "0")
        self.assertEqual(sim["RESULT_OPEN_CALLS"], "0")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(result, "")


class SourceArtifactAuditTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = SRC.read_text(encoding="utf-8")
        code = re.sub(r"/\*.*?\*/", " ", cls.raw, flags=re.S)
        cls.code = re.sub(r"//[^\n]*", " ", code)
        cls.lits = [m.group(1) for m in re.finditer(r'"((?:[^"\\\n]|\\.)*)"', cls.code)]
        cls.data = runner.load_verified_dso()

    def test_only_fixed_state_path_and_a_root_drive_literals(self):
        drive = [s for s in self.lits if re.match(r"^[A-Za-z]:", s)]
        self.assertEqual(sorted(drive), sorted([r"A:\\", r"E:\\A7R3EXT\\PERSIST\\STATE.BIN"]))
        for bad in ("R1_WRITE", "MANIFEST", "PLUGIN", "FL4", "SLOT_A", "SLOT_B", "addon_arm"):
            self.assertNotIn(bad, self.code)

    def test_absolute_path_literals_are_only_expected(self):
        abs_lits = {s for s in self.lits if s.startswith("/")}
        self.assertEqual(abs_lits, {"/proc/self/maps", "/proc/mounts",
                                    "/tmp_bt/a7r3_fsys_probe_result.txt", "/tmp_bt",
                                    "/dev/mmc"})

    def test_only_one_remove_call_on_exact_fixed_path(self):
        self.assertEqual(len(re.findall(r"ops\.pf2_remove\(", self.code)), 1)
        self.assertIn("ops.pf2_remove(PR_STATE_FILE)", self.code)
        self.assertEqual(len(re.findall(r"ops\.set_ctx\(", self.code)), 1)
        self.assertEqual(len(re.findall(r"ops(?:\.|->)fsfirst\(", self.code)), 1)
        for forbidden in ("ops.mkdir", "ops.fopen", "ops.fwrite", "ops.fsync",
                          "ops.fread", "ops.fclose", "ops.fsnext", "rmdir", "rename("):
            self.assertNotIn(forbidden, self.code, forbidden)
        self.assertIn('PR_STATE_FILE       "E:\\\\A7R3EXT\\\\PERSIST\\\\STATE.BIN"', self.raw)

    def test_pf2_remove_dynsym_and_thumb_offset_evidence(self):
        self.assertIn("PR_FSYS_OFF_PF2_REMOVE     0x0002D0D9u", self.code)
        self.assertIn("PR_FSYS_OFF_PF2_REMOVE     0x0002D0D9u", self.raw)
        # Independent dynsym check (no pyelftools).
        d = FW_FSYS.read_bytes()
        shoff = struct.unpack_from("<I", d, 32)[0]
        shent = struct.unpack_from("<H", d, 46)[0]
        shnum = struct.unpack_from("<H", d, 48)[0]
        shstr = struct.unpack_from("<H", d, 50)[0]
        secs = [struct.unpack_from("<10I", d, shoff + i * shent) for i in range(shnum)]
        st = secs[shstr]
        names = {}
        for s in secs:
            end = d.index(b"\0", st[4] + s[0])
            names[d[st[4] + s[0]:end].decode("latin1")] = s
        tab = names[".dynsym"]; strtab = secs[tab[6]]
        syms = {}
        for i in range(tab[5] // 16):
            o = tab[4] + i * 16
            sn, sv, sz, inf, oth, sh = struct.unpack_from("<IIIBBH", d, o)
            if sn == 0:
                continue
            e = d.index(b"\0", strtab[4] + sn)
            syms[d[strtab[4] + sn:e].decode("latin1")] = (sv, sz)
        self.assertEqual(syms["pf2_remove"], (0x2D0D9, 76))
        self.assertTrue(syms["pf2_remove"][0] & 1)          # Thumb bit included
        self.assertEqual(syms["pf2_mkdir"][0], 0x2CF71)     # same convention as config.c
        self.assertEqual(syms["pf2_rmdir"][0], 0x2D1A5)
        self.assertTrue(all(syms[n][0] & 1 for n in ("pf2_remove", "pf2_mkdir", "pf2_rmdir")))

    def test_no_stdout_and_only_fixed_tmpfs_result_channel(self):
        self.assertNotIn("STDOUT", self.code.upper())
        self.assertNotIn("probe_sys(PR_SYS_WRITE, 1", self.code)
        self.assertEqual(len(re.findall(r"probe_sys\(PR_SYS_WRITE\b", self.code)), 1)
        self.assertEqual(len(re.findall(r"probe_sys\(PR_SYS_UNLINK\b", self.code)), 1)
        self.assertIn("PR_RESULT_OPEN_FLAGS    193u", self.raw)
        self.assertIn("PR_RESULT_OPEN_MODE     0600u", self.raw)
        self.assertIn("RESET_RESULT=OK", self.code)
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", self.code)
        self.assertIn('pr_out_str(&out, "UNLOCK_OK=")', self.code)

    def test_dso_artifact_pin_shape_and_scope_strings(self):
        self.assertEqual(len(self.data), runner.PIN_SIZE)
        self.assertEqual(hashlib.sha256(self.data).hexdigest(), runner.PIN_SHA256)
        BASE._load_builder().check_probe_dso(self.data)
        w = [i for i in range(0, len(self.data) - 3, 4)
             if (struct.unpack_from("<I", self.data, i)[0] & 0xFF000000) in (0xEF000000, 0xDF000000)]
        self.assertEqual(len(w), 1)
        self.assertIn(b"A7R3_SD_STATE_RESET_PROBE 1", self.data)
        self.assertIn(b"E:\\A7R3EXT\\PERSIST\\STATE.BIN", self.data)
        self.assertIn(b"PF2_REMOVE_CALLED=1", self.data)
        self.assertIn(b"RESET_RESULT=OK", self.data)
        for bad in (b"R1_WRITE", b"MANIFEST", b"PLUGIN", b"FL4", b"nflash", b"/dev/sd", b"mkdir", b"fopen"):
            self.assertNotIn(bad, self.data)

    def test_runner_cli_and_source_guards(self):
        def run(*args):
            return subprocess.run([sys.executable, "-B", str(RUNNER_PATH), *args],
                                  cwd=str(ROOT), capture_output=True, text=True,
                                  encoding="utf-8", errors="replace", timeout=120)
        p = run("--check-only")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn("state-reset DSO", p.stdout)
        self.assertIn("offline only", p.stdout)
        p = run()
        self.assertEqual(p.returncode, 2)
        self.assertIn("refusing STATE.BIN reset", p.stderr)
        txt = RUNNER_PATH.read_text(encoding="utf-8")
        for bad in ("cmd_deploy", "init_module", "rmmod", "insmod", "modprobe", "--kmod", "--so"):
            self.assertNotIn(bad, txt)
        for needle in (runner.CONFIRM_FLAG, "--check-only", "BASE.inject_dso_once",
                       "BASE.resolve_a7r3a_offsets", "result_success"):
            self.assertIn(needle, txt)


class _FakeSenser:
    pass


def _make_fake_D():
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

    return SimpleNamespace(
        open_usb_drivers=open_usb_drivers, shell_command=shell_command,
        getDevice=lambda driver: _FakeSenser(),
        SonySenserDevice=_FakeSenser,
        SenserPlatformBackend=lambda cam: ("fake-backend", cam),
        SonySenserCamera=lambda dev: ("fake-camera", dev),
        LIBDL_DLOPEN_OFF=0, LIBDL_DLERROR_OFF=0, LIBC_SVC_OFF=0,
    )


class RunnerMainTests(unittest.TestCase):
    def _run_main(self, argv, result_text=None):
        fakeD = _make_fake_D()
        calls = []
        transcript_seen = {}
        default = ("A7R3_SD_STATE_RESET_PROBE 1\nMODE=state_reset\nRESET_RESULT=OK\n"
                   "UNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n")

        def fake_inject(sh, backend, dso, **kw):
            calls.append({"dso": dso, "kw": kw})
            tr = kw["transcript"]
            tr["fake_step"] = "state_reset"
            transcript_seen.update(tr)
            return {"probe_result_captured": True,
                    "probe_result_text": default if result_text is None else result_text,
                    "handle": 0x12345678}

        with mock.patch.object(runner, "_write_local_logs",
                               lambda t, r: (ROOT / "build/persist-loader/a7r3_sd_state_reset_run_fake.log",
                                             ROOT / "build/persist-loader/a7r3_sd_state_reset_result_fake.txt")), \
                mock.patch.object(BASE, "_import_camera_modules", lambda: (fakeD, None, None, None)), \
                mock.patch.object(BASE, "inject_dso_once", fake_inject), \
                mock.patch.object(sys, "argv", argv):
            rc = runner.main()
        return rc, calls, transcript_seen

    def test_result_success_requires_ok_unlock_complete_and_no_overflow(self):
        ok = "RESET_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"
        self.assertTrue(runner.result_success(ok))
        self.assertFalse(runner.result_success(None))
        self.assertFalse(runner.result_success("RESET_RESULT=NOT_FOUND\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n"))
        self.assertFalse(runner.result_success("RESET_RESULT=OK\nUNLOCK_OK=0\nPROBE_RESULT=COMPLETE\n"))
        self.assertFalse(runner.result_success("RESET_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=UNLOCK_FAILED\n"))
        self.assertFalse(runner.result_success("RESET_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\nPROBE_OUTPUT_OVERFLOW=1\n"))
        self.assertFalse(runner.result_success("RESET_RESULT=OK\nUNLOCK_OK=1\n"))

    def test_main_state_reset_success_injects_pinned_dso(self):
        rc, calls, tr = self._run_main(["run_sd_state_reset_probe.py", runner.CONFIRM_FLAG])
        self.assertEqual(rc, 0)
        self.assertEqual(len(calls), 1)
        self.assertEqual(calls[0]["dso"], runner.load_verified_dso())
        self.assertIn("fake_step", tr)
        self.assertEqual(calls[0]["kw"]["offsets"], dict(BASE.A7R3A_OFFSETS))

    def test_main_unlock_failure_or_remove_failure_is_nonzero(self):
        for text in ("RESET_RESULT=OK\nUNLOCK_OK=0\nPROBE_RESULT=UNLOCK_FAILED\n",
                     "RESET_RESULT=REMOVE_FAILED\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\n",
                     "RESET_RESULT=OK\nUNLOCK_OK=1\nPROBE_RESULT=COMPLETE\nPROBE_OUTPUT_OVERFLOW=1\n"):
            rc, calls, _ = self._run_main(["run_sd_state_reset_probe.py", runner.CONFIRM_FLAG],
                                          result_text=text)
            self.assertNotEqual(rc, 0, text)
            self.assertEqual(len(calls), 1)


if __name__ == "__main__":
    unittest.main()
