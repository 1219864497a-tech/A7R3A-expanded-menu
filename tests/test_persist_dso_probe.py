"""Offline tests for persist/probe/run_dso_probe.py (post-approval DSO injector).

NO camera, NO USB, NO ARM execution.  The real orchestrator is exercised only
against fake shell/Fsys-helper modules; the local artifact gate reads the real
pinned 19,544-byte DSO built by build_probe.py.

Run:  python -B -m unittest tests.test_persist_dso_probe -v
"""
from __future__ import annotations

import hashlib
import importlib.util
import json
import re
import struct
import subprocess
import sys
import unittest
import contextlib
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
PROBE = ROOT / "persist" / "probe"
RUNNER = PROBE / "run_dso_probe.py"
DSO = ROOT / "build" / "persist-loader" / "a7r3_fsys_probe.so"
REPORT = ROOT / "build" / "persist-loader" / "a7r3_fsys_probe_build.json"
SRC = PROBE / "a7r3_fsys_probe.c"
RESULT_PATH = "/tmp_bt/a7r3_fsys_probe_result.txt"

_spec = importlib.util.spec_from_file_location("a7r3_run_dso_probe_test", RUNNER)
runner = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(runner)


def _cli(*args):
    return subprocess.run([sys.executable, "-B", str(RUNNER), *args], cwd=str(ROOT),
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace", timeout=120)


# --------------------------------------------------------------------------
# Local artifact gate / CLI guards
# --------------------------------------------------------------------------
class ArtifactGateTests(unittest.TestCase):
    def test_pinned_dso_matches_report_and_source(self):
        data = runner.load_verified_dso()
        self.assertEqual(len(data), runner.DSO_PIN_SIZE)
        self.assertEqual(len(data), 20612)
        self.assertEqual(hashlib.sha256(data).hexdigest(), runner.DSO_PIN_SHA256)
        rep = json.loads(REPORT.read_text(encoding="utf-8"))
        self.assertEqual(rep["artifacts"]["dso"]["size"], 20612)
        self.assertEqual(rep["artifacts"]["dso"]["sha256"], runner.DSO_PIN_SHA256)

    def test_pin_gate_rejects_tampered_data_or_report_or_source(self):
        data = runner.load_verified_dso()
        rep = json.loads(REPORT.read_text(encoding="utf-8"))
        src_sha = hashlib.sha256(SRC.read_bytes()).hexdigest()
        builder = runner._load_builder()
        runner.verify_pinned_dso(data, rep, src_sha, builder)  # baseline passes
        bad = bytearray(data)
        bad[-1] ^= 0x01
        with self.assertRaises(RuntimeError):
            runner.verify_pinned_dso(bytes(bad), rep, src_sha, builder)
        with self.assertRaises(RuntimeError):
            runner.verify_pinned_dso(data[:-1], rep, src_sha, builder)
        with self.assertRaises(RuntimeError):
            runner.verify_pinned_dso(data, rep, "0" * 64, builder)
        rep2 = json.loads(json.dumps(rep))
        rep2["artifacts"]["dso"]["sha256"] = "0" * 64
        with self.assertRaises(RuntimeError):
            runner.verify_pinned_dso(data, rep2, src_sha, builder)
        rep3 = json.loads(json.dumps(rep))
        rep3["artifacts"]["dso"]["path"] = "/tmp/other.so"
        with self.assertRaises(RuntimeError):
            runner.verify_pinned_dso(data, rep3, src_sha, builder)

    def test_cli_check_only_and_confirmation_guard(self):
        p = _cli("--check-only")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn("no camera code imported", p.stdout)
        self.assertIn("20612", p.stdout)
        p = _cli()
        self.assertEqual(p.returncode, 2)
        self.assertIn("refusing DSO injection", p.stderr)
        p = _cli("--check-only", runner.CONFIRM_FLAG)
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn("no camera code imported", p.stdout)

    def test_a7r3a_offsets_resolved_and_stub_targets_use_a7r3a_values(self):
        off = runner.resolve_a7r3a_offsets()
        self.assertEqual(off, {"dlopen": 0xBB1, "dlerror": 0xDED, "svc": 0x24F78})
        libdl_base = 0x0405F000          # libdl r-xp base from the failed-run maps_before
        libc_base = 0x0424D000           # libc r-xp base from the failed-run maps_before
        self.assertEqual(libdl_base + off["dlopen"], 0x0405FBB1)
        self.assertEqual(libdl_base + off["dlerror"], 0x0405FDED)
        self.assertEqual(libc_base + off["svc"], 0x04271F78)
        self.assertNotEqual(libdl_base + off["dlopen"], libdl_base + 0xBC9)
        self.assertNotEqual(libdl_base + off["dlerror"], libdl_base + 0xE05)
        # Fail closed on the stale R3 values.
        with self.assertRaises(RuntimeError):
            runner._validated_a7r3a_offsets(
                {"dlopen": 0xBC9, "dlerror": 0xE05, "svc": 0x24F78})
        with self.assertRaises(RuntimeError):
            runner._validated_a7r3a_offsets(
                {"dlopen": 0xBB1, "dlerror": 0xE05, "svc": 0x24F78})

    def test_source_uses_only_the_low_level_remote_dlopen_mechanism(self):
        import ast
        txt = RUNNER.read_text(encoding="utf-8")
        doc = ast.get_docstring(ast.parse(txt)) or ""
        code = re.sub(r"#[^\n]*", "", txt.replace(doc, ""))
        self.assertNotIn("cmd_deploy", code)            # never call it / never bypass its validator
        self.assertNotIn("validate_arm32_shared_elf", code)
        for bad in ("init_module", "rmmod", "insmod", "modprobe", "mount(", "mkfs", "/etc/",
                    "HARDENED_ADDON_MARKERS", "addon_arm", "addon_live", "addon_quit", "--kmod", "--so"):
            self.assertNotIn(bad, code, bad)
        for need in ("RT.build_remote_svc_elf(", "RT.build_dlopen_stub_bytes(",
                     "RT.build_remote_dlopen_elf(", "MW.build_mem_writer_elf(",
                     "SH.build_show_hex_elf(", "D.upload_tmpbt(", "D.read_mem_bytes(",
                     "D.parse_syscall_result(", "D.parse_map_rx_base(", "RT.build_remote_svc_elf(pid, svc_addr, 91"):
            self.assertIn(need, code, need)
        self.assertNotIn("subprocess", code)
        self.assertNotIn("os.system", code)
        self.assertIn("SonySenserDevice", code)
        self.assertNotIn("/bin/busybox grep", txt)   # main must use the allow-listed cat
        self.assertIn('RESULT_PATH = "/tmp_bt/a7r3_fsys_probe_result.txt"', code)
        self.assertIn("A7R3A_LIBDL_DLOPEN_OFF = 0x00000BB1", code)
        self.assertIn("A7R3A_LIBDL_DLERROR_OFF = 0x00000DED", code)
        self.assertIn("A7R3A_LIBC_SVC_OFF = 0x00024F78", code)
        self.assertIn("import r3a_inject as R", code)

    def test_inject_function_cannot_import_usb_or_call_anything_outside_helpers(self):
        import ast
        txt = RUNNER.read_text(encoding="utf-8")
        tree = ast.parse(txt)
        fn = next(n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name == "inject_dso_once")
        names = {n.id for n in ast.walk(fn) if isinstance(n, ast.Name)}
        for banned in ("subprocess", "os", "open", "eval", "exec", "__import__"):
            self.assertNotIn(banned, names)


# --------------------------------------------------------------------------
# Shell allow-list
# --------------------------------------------------------------------------
GOOD_SHELL = [
    "echo PING",
    "/bin/busybox cat /proc/mounts",
    "/bin/busybox pidof im.elf",
    "/bin/busybox cat /proc/158/comm 2>/dev/null || true",
    "/bin/busybox cat /proc/158/maps",
    "/bin/busybox readlink /proc/158/fd/1 2>/dev/null || true",
    "if [ -e /tmp_bt/addon_ram.so ]; then echo EXISTS; else echo FREE; fi",
    "/bin/busybox cat /tmp_bt/a7r3_fsys_probe_result.txt",
    "/bin/busybox rm -f /tmp_bt/a /tmp_bt/b; echo RM_RC_$?",
    "if [ -f /tmp_bt/a7r3dpdeadbeef_mmap ]; then /bin/busybox md5sum /tmp_bt/a7r3dpdeadbeef_mmap; fi",
    "echo QUJD | /bin/busybox base64 -d > /tmp_bt/x",
    "echo QUJD | /bin/busybox base64 -d >> /tmp_bt/x",
    "/bin/busybox md5sum /tmp_bt/x",
    "/bin/busybox chmod 700 /tmp_bt/x; echo RC_$?",
    "/tmp_bt/a7r3dpdeadbeef_mmap; echo SVC_RC_$?",
    "/tmp_bt/a7r3dpdeadbeef_writer 0x15b00000 /tmp_bt/a7r3dpdeadbeef_stub; echo WR_$?",
    "/tmp_bt/a7r3dpdeadbeef_reader 0x15b00200 8",
    "/tmp_bt/a7r3dpdeadbeef_dlopen; echo DL_RC_$?",
]
BAD_SHELL = [
    "rm -rf /etc", "/bin/busybox rm -f /etc/passwd", "/bin/busybox rm -f /tmp_bt/x /etc/passwd; echo RM_RC_$?",
    "echo x > /etc/passwd", "echo x > /tmp_bt/x", "cat /etc/passwd",
    "/bin/busybox md5sum /etc/passwd", "/bin/busybox cat /proc/self/maps",
    "/bin/busybox cat /tmp_bt/some_other_file", "/bin/busybox cat /etc/passwd",
    "mount -t tmpfs none /tmp_bt", "insmod /tmp_bt/a.ko", "rmmod a7r3", "modprobe a7r3_fl4",
    "dd if=/dev/zero of=/tmp_bt/x", "/bin/sh -c 'cat /etc/passwd'", "echo PING; id",
    "/tmp_bt/a7r3dpdeadbeef_mmap; echo SVC_RC_$?; cat /etc/passwd",
    "if [ -e /tmp_bt/x ]; then echo EXISTS; else echo FREE; fi; cat /etc/passwd",
    "/tmp_bt/a7r3dpdeadbeef_writer 0x15b00000 /etc/passwd; echo WR_$?",
    "/tmp_bt/../etc/passwd; echo SVC_RC_$?",
    "/tmp_bt/a7r3dpdeadbeef_reader 0x15b00200 9999999",
    "grep tmpfs /proc/mounts", "echo PING\ncat /etc/passwd",
]


class ShellAllowListTests(unittest.TestCase):
    def test_good_commands_are_allowed(self):
        for c in GOOD_SHELL:
            self.assertTrue(runner.allowed_shell_command(c), c)

    def test_bad_commands_are_denied(self):
        for c in BAD_SHELL:
            self.assertFalse(runner.allowed_shell_command(c), c)

    def test_checked_shell_raises_before_invoking_sh(self):
        calls = []

        def fake_sh(cmd, timeout=15):
            calls.append(cmd)
            return "PING\n"

        with self.assertRaises(runner.ShellDenied):
            runner.checked_shell(fake_sh, "rm -rf /etc")
        self.assertEqual(calls, [])
        self.assertEqual(runner.checked_shell(fake_sh, "echo PING"), "PING\n")
        self.assertEqual(calls, ["echo PING"])

    def test_no_unallowlisted_shell_operator_in_any_pattern(self):
        # The only characters that can reach the camera are these templates.
        for p in runner.ALLOWED_SHELL_PATTERNS:
            self.assertNotIn("`", p)
            self.assertNotIn("$(", p)
            self.assertNotIn("&", p)
            self.assertNotIn("\n", p)


# --------------------------------------------------------------------------
# Strict /proc/mounts parsing and target-slot selection
# --------------------------------------------------------------------------
class MountAndTargetTests(unittest.TestCase):
    def test_tmpfs_parser_rejects_fake_lines(self):
        good = ("rootfs / rootfs rw 0 0\nnone /tmp_bt tmpfs rw,size=16384k 0 0\n"
                "proc /proc proc rw 0 0\n")
        self.assertTrue(runner.tmp_bt_is_tmpfs(good))
        for text in (
            "rootfs / rootfs rw 0 0\n",
            "none /tmp_bt ext4 rw,tmpfs 0 0\n",
            "tmpfs /tmp_bt_evil tmpfs rw 0 0\n",
            "none /var ext4 rw,x=/tmp_bt 0 0\n",
            "none /tmp_bt ext4 rw 0 0\ntmpfs /tmp_bt2 tmpfs rw 0 0\n",
            "tmpfs /tmp_bt tmpfs rw 0 0\nnone /tmp_bt ext4 rw 0 0\n",
            "grep fake tmpfs /tmp_bt line\n",
        ):
            self.assertFalse(runner.tmp_bt_is_tmpfs(text), text)
        self.assertTrue(runner.tmp_bt_is_tmpfs(
            "none /tmp_bt ext4 rw 0 0\ntmpfs /tmp_bt tmpfs rw 0 0\n"))

    def test_target_selection_skips_mapped_and_existing_slots(self):
        def csh_free(cmd, timeout=15):
            return "FREE\n"

        def csh_existing(cmd, timeout=15):
            path = cmd.split()[3]
            return "EXISTS\n" if path in ("/tmp_bt/addon_ram_2.so",) else "FREE\n"

        maps = "b7000000-b7001000 r-xp 0 00:0 0 /tmp_bt/addon_ram.so\n"
        self.assertEqual(runner.pick_target_so("", csh_free), "/tmp_bt/addon_ram.so")
        self.assertEqual(runner.pick_target_so(maps, csh_free), "/tmp_bt/addon_ram_2.so")
        self.assertEqual(runner.pick_target_so(maps, csh_existing), "/tmp_bt/addon_ram_3.so")

        def csh_all_exist(cmd, timeout=15):
            return "EXISTS\n"

        with self.assertRaises(RuntimeError):
            runner.pick_target_so("", csh_all_exist)

    def test_tmpfs_fake_rejected_before_uploads_in_inject(self):
        # Fake mounts response that looks grep-like but is not a valid tmpfs line.
        st = FakeState(with_probe_stdout=False)
        st.mounts = "none /tmp_bt ext4 rw,tmpfs 0 0\n"
        with self.assertRaises(RuntimeError):
            runner.inject_dso_once(st, object(), b"x" * runner.DSO_PIN_SIZE,
                                   D=st.D, RT=FakeRT, MW=FakeMW, SH=FakeSH,
                                   token="deadbeef", log=lambda *_: None,
                                   offsets=dict(runner.A7R3A_OFFSETS))
        self.assertEqual(st.uploads, [])


# --------------------------------------------------------------------------
# Fake host/USB pipeline (real orchestrator, fake modules)
# --------------------------------------------------------------------------
class FakeState:
    """Fake camera shell + deploy_ram-style pure helpers.

    It emulates only what the probe runner is allowed to ask for; any
    unexpected command raises AssertionError.  Bytes are never executed.
    """

    def __init__(self, with_probe_stdout=False, dlopen_ok=True, null_handle=False,
                 produce_result=True):
        self.cmds = []
        self.uploads = []
        self.files = set()
        self.maps = self._base_maps()
        self.mounts = "rootfs / rootfs rw 0 0\nnone /tmp_bt tmpfs rw 0 0\nproc /proc proc rw 0 0\n"
        self.alloc = 0x15B00000
        self.with_probe_stdout = with_probe_stdout
        self.dlopen_ok = dlopen_ok
        self.produce_result = produce_result
        self.handle = 0 if (null_handle or not dlopen_ok) else 0x12345678
        self.errptr = 0 if not (null_handle or not dlopen_ok) else 0x15B00300
        self.res_addr = 0x15B00200
        self.reader_path = None
        self.dso_path = None
        self.dlopen_calls = 0
        self.rm_cmds = 0
        self.result_content = None
        self.D = self._make_D()

    @staticmethod
    def _base_maps():
        lines = [
            "0424d000-0433a000 r-xp 00000000 00:00 0 /lib/libc-2.11.2.so",
            "0405f000-04062000 r-xp 00000000 00:00 0 /lib/libdl-2.11.2.so",
            "72000000-72001000 r-xp 00000000 00:00 0 /lib/libObj.so",
            "73000000-73001000 r-xp 00000000 00:00 0 /lib/viewUnified2.so",
            "74000000-74001000 r-xp 00000000 00:00 0 /lib/libBizFw.so",
            "75000000-75001000 r-xp 00000000 00:00 0 /lib/libInfraFsys.so",
        ]
        return "\n".join(lines) + "\n"

    # ---- shell fake ----
    def __call__(self, cmd, timeout=15):
        self.cmds.append(cmd)
        if cmd == "echo PING":
            return "PING\n"
        if cmd == "/bin/busybox pidof im.elf":
            return "158\n"
        if cmd == "/bin/busybox cat /proc/158/comm 2>/dev/null || true":
            return "im.elf\n"
        if cmd == "/bin/busybox cat /proc/mounts":
            return self.mounts
        if cmd == "/bin/busybox cat /proc/158/maps":
            return self.maps
        if cmd == f"/bin/busybox cat {RESULT_PATH}":
            if self.result_content is None:
                raise AssertionError("cat result file while absent")
            return self.result_content
        if cmd == "/bin/busybox readlink /proc/158/fd/1 2>/dev/null || true":
            return "/dev/console\n"
        if cmd.startswith("if [ -e "):
            path = cmd.split()[3]
            return "EXISTS\n" if path in self.files else "FREE\n"
        if cmd.startswith("/bin/busybox md5sum "):
            return "deadbeefdeadbeefdeadbeefdeadbeef  " + cmd.split()[-1] + "\n"
        if cmd.startswith("/bin/busybox chmod 700 "):
            return "RC_0\n"
        if cmd.endswith("; echo WR_$?"):
            return "WR_0\n"
        if cmd.endswith("; echo DL_RC_$?"):
            self.dlopen_calls += 1
            if not self.dlopen_ok:
                return "DL_RC_25\n"
            if self.handle != 0:
                assert self.dso_path is not None
                self.maps += f"{self.alloc:x}-{self.alloc + 0x1000:x} r-xp 00000000 00:00 0 {self.dso_path}\n"
                if self.produce_result:
                    self.result_content = ("A7R3_FSYS_PROBE 1\nMODE=dso\n"
                                           "UNLOCK_CALLED=1 UNLOCK_RC=0x00000000 UNLOCK_OK=1\n"
                                           "PROBE_RESULT=COMPLETE ENUM=EXECUTED\n")
                    self.files.add(RESULT_PATH)
            pre = ("A7R3_FSYS_PROBE 1\nMODE=dso\nPROBE_RESULT=COMPLETE ENUM=EXECUTED\n"
                   if self.with_probe_stdout else "")
            return pre + "DL_RC_0\n"
        if cmd.endswith("; echo RM_RC_$?"):
            body = cmd[len("/bin/busybox rm -f "):].split("; echo RM_RC_$?")[0]
            for p in body.split():
                self.files.discard(p)
                if p == RESULT_PATH:
                    self.result_content = None
            self.rm_cmds += 1
            return "RM_RC_0\n"
        if cmd.endswith("; echo SVC_RC_$?"):
            helper = cmd.split(";")[0]
            if helper.endswith("_mmap"):
                return f"{self.alloc:08x} SVC_RC_0\n"
            if helper.endswith("_munmap") or helper.endswith("_cflush"):
                return "00000000 SVC_RC_0\n"
            raise AssertionError("unexpected SVC helper: " + helper)
        parts = cmd.split()
        if (len(parts) == 3 and parts[0] == self.reader_path
                and parts[1].startswith("0x") and parts[2].isdigit()):
            addr = int(parts[1], 16)
            length = int(parts[2])
            if addr == self.res_addr:
                return struct.pack("<II", self.handle, self.errptr).hex()
            if addr == self.errptr and self.errptr:
                raw = (b"fake dlerror\0" + b"\0" * length)[:length]
                return raw.hex()
            raise AssertionError("unexpected reader address")
        raise AssertionError("unexpected shell command: " + cmd)

    # ---- deploy_ram-style helpers needed by inject_dso_once ----
    def _make_D(self):
        state = self

        def parse_map_rx_base(maps_text, suffix):
            for line in maps_text.splitlines():
                parts = line.split()
                if len(parts) >= 6 and parts[-1].endswith(suffix) and parts[1] == "r-xp":
                    return int(parts[0].split("-")[0], 16)
            return None

        def parse_syscall_result(text):
            rc = re.search(r"(?:^|\s)SVC_RC_(\d+)\s*$", text)
            scalar = re.search(r"(?:^|\s)([a-f0-9]{8})\s+SVC_RC_0\s*$", text)
            if not rc or int(rc[1]) != 0 or not scalar:
                raise RuntimeError("Remote syscall failed: " + repr(text))
            val = int(scalar[1], 16)
            if val >= 0xFFFFF001:
                raise OSError((1 << 32) - val, f"errno {(1 << 32) - val}")
            return val

        def read_mem_bytes(sh, reader, addr, length):
            hexstr = sh(f"{reader} 0x{addr:x} {length}").strip().replace(" ", "").replace("\n", "")
            data = bytes.fromhex(hexstr)
            if len(data) != length:
                raise RuntimeError("short read")
            return data

        def get_verified_im_pid(sh, force=False):
            raw = sh("/bin/busybox pidof im.elf").strip()
            toks = [t for t in raw.split() if t.isdigit()]
            if len(toks) != 1:
                raise RuntimeError("bad pidof")
            pid = int(toks[0])
            comm = sh(f"/bin/busybox cat /proc/{pid}/comm 2>/dev/null || true").strip()
            if comm != "im.elf":
                raise RuntimeError("comm mismatch")
            if pid != 158 and not force:
                raise RuntimeError("unexpected pid")
            return pid

        def upload_tmpbt(backend, sh, remote_path, data, executable=False):
            if not re.fullmatch(r"/tmp_bt/[A-Za-z0-9._-]+", remote_path):
                raise ValueError("unsafe path " + remote_path)
            if not data:
                raise ValueError("empty upload")
            state.uploads.append((remote_path, len(data), bool(executable)))
            state.files.add(remote_path)
            sh(f"/bin/busybox md5sum {remote_path}")
            if remote_path.startswith("/tmp_bt/addon_ram"):
                state.dso_path = remote_path
            if remote_path.endswith("_reader"):
                state.reader_path = remote_path

        return SimpleNamespace(
            LIBC_SVC_OFF=0x24F78, LIBDL_DLOPEN_OFF=0x0BC9, LIBDL_DLERROR_OFF=0x0E05,
            REQUIRED_IM_LIBS=("/libc-2.11.2.so", "/libdl-2.11.2.so", "/libObj.so",
                              "/viewUnified2.so", "/libBizFw.so", "/libInfraFsys.so"),
            parse_map_rx_base=parse_map_rx_base, parse_syscall_result=parse_syscall_result,
            read_mem_bytes=read_mem_bytes, get_verified_im_pid=get_verified_im_pid,
            upload_tmpbt=upload_tmpbt,
        )


class FakeRT:
    @staticmethod
    def build_remote_svc_elf(pid, svc, nr, args):
        assert pid == 158 and svc == 0x04271F78
        if nr == 192:
            assert tuple(args) == (0, 0x10000, 7, 0x22, 0xFFFFFFFF, 0)
        elif nr == 0xF0002:
            assert len(args) == 3 and args[1] == args[0] + 0x1000
        elif nr == 91:
            assert tuple(args) == (0x15B00000, 0x10000)
        else:
            raise AssertionError("unexpected remote syscall")
        return b"SVC-%d" % nr

    @staticmethod
    def build_dlopen_stub_bytes(stub_addr, dlopen_addr, dlerror_addr, path_str):
        assert stub_addr == 0x15B00000
        assert dlopen_addr == 0x0405FBB1 and dlerror_addr == 0x0405FDED
        assert dlopen_addr != 0x0405FBC9 and dlerror_addr != 0x0405FE05
        assert path_str == "/tmp_bt/addon_ram.so"
        return b"STUB", stub_addr + 0x100, stub_addr + 0x200, stub_addr + 0x40

    @staticmethod
    def build_remote_dlopen_elf(pid, stub_addr, stack_top, trap_addr):
        assert pid == 158 and stub_addr == 0x15B00000 and stack_top == 0x15B0F800
        assert trap_addr == 0x15B00040
        return b"DLOPEN-HELPER"


class FakeMW:
    @staticmethod
    def build_mem_writer_elf(pid=158):
        assert pid == 158
        return b"MEM-WRITER"


class FakeSH:
    @staticmethod
    def build_show_hex_elf(source_path, max_bytes):
        assert source_path == "/proc/158/mem" and max_bytes == 256
        return b"SHOW-HEX"


class FakePipelineTests(unittest.TestCase):
    def _inject(self, state):
        transcript = {}
        logs = []
        res = runner.inject_dso_once(
            state, object(), b"\x7fELF" + b"\0" * (runner.DSO_PIN_SIZE - 4),
            D=state.D, RT=FakeRT, MW=FakeMW, SH=FakeSH, token="deadbeef",
            log=logs.append, transcript=transcript,
            offsets=dict(runner.A7R3A_OFFSETS))
        return res, transcript, logs

    def test_happy_path_calls_remote_dlopen_once_and_cleans_ram(self):
        st = FakeState()
        res, transcript, _ = self._inject(st)
        self.assertTrue(res["ok"])
        self.assertEqual(res["target_so"], "/tmp_bt/addon_ram.so")
        self.assertEqual(res["handle"], 0x12345678)
        self.assertEqual(res["alloc_base"], 0x15B00000)
        self.assertEqual(res["dso_maps_lines_after"], 1)
        self.assertFalse(res["probe_stdout_captured"])
        self.assertTrue(res["probe_result_captured"])
        self.assertIn("A7R3_FSYS_PROBE 1", res["probe_result_text"])
        self.assertIn("PROBE_RESULT=COMPLETE", res["probe_result_text"])
        self.assertIn("probe_result_file", transcript)
        self.assertIn("PROBE_RESULT=COMPLETE", transcript["probe_result_file"])
        self.assertEqual(res["im_stdout_target"], "/dev/console")
        self.assertEqual(res["cleanup"]["munmap_ok"], True)
        self.assertEqual(res["cleanup"]["rm_ok"], True)
        self.assertEqual(res["cleanup"]["dlclose_called"], False)
        self.assertEqual(res["cleanup"]["dso_remains_loaded"], True)
        self.assertIn(RESULT_PATH, res["cleanup"]["rm_paths"])
        self.assertEqual(st.dlopen_calls, 1)
        self.assertEqual(st.rm_cmds, 2)   # stale pre-clean + final cleanup
        self.assertEqual(st.files, set())                # every uploaded file removed
        self.assertIsNone(st.result_content)
        # upload sequence: DSO first, then helpers, then cleanup munmap
        names = [u[0] for u in st.uploads]
        self.assertEqual(names[0], "/tmp_bt/addon_ram.so")
        self.assertEqual(len(names), 8)
        self.assertTrue(all(n.startswith("/tmp_bt/") for n in names))
        self.assertTrue(any(n.endswith("_dlopen") for n in names))
        self.assertTrue(any(n.endswith("_munmap") for n in names))
        # exactly one dlopen remote call; it happens after cflush and before reader
        i_dl = next(i for i, c in enumerate(st.cmds) if c.endswith("; echo DL_RC_$?"))
        i_cf = next(i for i, c in enumerate(st.cmds) if c.endswith("; echo SVC_RC_$?")
                    and "_cflush" in c)
        self.assertLess(i_cf, i_dl)
        self.assertIn("dlopen_transcript", transcript)
        self.assertIn("maps_after", transcript)
        self.assertIn("munmap", transcript)

    def test_stub_targets_use_a7r3a_offsets_not_deploy_ram_r3_defaults(self):
        st = FakeState()
        # Fake D deliberately carries deploy_ram's stale R3 libdl defaults.
        self.assertEqual(st.D.LIBDL_DLOPEN_OFF, 0xBC9)
        self.assertEqual(st.D.LIBDL_DLERROR_OFF, 0xE05)
        res, transcript, _ = self._inject(st)
        self.assertEqual(res["libc_base"], 0x0424D000)
        self.assertEqual(res["libdl_base"], 0x0405F000)
        self.assertEqual(res["dlopen_addr"], 0x0405FBB1)
        self.assertEqual(res["dlerror_addr"], 0x0405FDED)
        self.assertEqual(res["libc_svc_off"], 0x24F78)
        self.assertEqual(res["libdl_dlopen_off"], 0xBB1)
        self.assertEqual(res["libdl_dlerror_off"], 0xDED)
        for k in ("libc_base", "libdl_base", "dlopen_addr", "dlerror_addr",
                  "alloc_base", "trap_addr", "stack_top"):
            self.assertIn(k, res)
            self.assertIsNotNone(res[k])
            self.assertIn(f"{k}=", transcript["addresses"])
        self.assertIn("dlopen_addr=0x0405fbb1", transcript["addresses"])
        self.assertIn("dlerror_addr=0x0405fded", transcript["addresses"])
        self.assertIn("alloc_base=0x15b00000", transcript["addresses"])
        self.assertIn("trap_addr=0x15b00040", transcript["addresses"])
        self.assertIn("stack_top=0x15b0f800", transcript["addresses"])
        self.assertNotIn("0x0405fbc9", transcript["addresses"])

    def test_probe_stdout_is_claimed_only_if_present_in_dlopen_transcript(self):
        st = FakeState(with_probe_stdout=True)
        res, transcript, _ = self._inject(st)
        self.assertTrue(res["probe_stdout_captured"])
        self.assertIn("A7R3_FSYS_PROBE 1", transcript["dlopen_transcript"])
        self.assertIn("PROBE_RESULT=COMPLETE", transcript["dlopen_transcript"])
        st2 = FakeState(with_probe_stdout=False)
        res2, transcript2, _ = self._inject(st2)
        self.assertFalse(res2["probe_stdout_captured"])
        self.assertNotIn("A7R3_FSYS_PROBE 1", transcript2["dlopen_transcript"])
        self.assertTrue(res["probe_result_captured"])
        self.assertTrue(res2["probe_result_captured"])

    def test_dlopen_helper_failure_still_munmaps_and_removes_ram_files(self):
        st = FakeState(dlopen_ok=False)
        with self.assertRaises(RuntimeError):
            self._inject(st)
        self.assertEqual(st.dlopen_calls, 1)
        self.assertEqual(st.rm_cmds, 2)
        self.assertEqual(st.files, set())
        self.assertTrue(any(c.endswith("; echo SVC_RC_$?") and "_munmap" in c for c in st.cmds))

    def test_dlopen_null_handle_reports_dlerror_and_cleans(self):
        st = FakeState(null_handle=True)
        transcript = {}
        with self.assertRaises(RuntimeError) as cm:
            runner.inject_dso_once(st, object(), b"x" * runner.DSO_PIN_SIZE,
                                   D=st.D, RT=FakeRT, MW=FakeMW, SH=FakeSH,
                                   token="deadbeef", log=lambda *_: None, transcript=transcript,
                                   offsets=dict(runner.A7R3A_OFFSETS))
        self.assertIn("dlopen returned NULL", str(cm.exception))
        self.assertIn("fake dlerror", transcript.get("dlerror_text", ""))
        self.assertEqual(st.files, set())
        self.assertEqual(st.rm_cmds, 2)

    def test_mount_unmount_check_blocks_upload_when_not_tmpfs(self):
        st = FakeState()
        st.mounts = "none /tmp_bt ext4 rw 0 0\n"
        with self.assertRaises(RuntimeError):
            self._inject(st)
        self.assertEqual(st.uploads, [])
        self.assertEqual(st.cmds, ["/bin/busybox cat /proc/mounts"])

    def test_stale_result_precleaned_only_fixed_file_and_other_tmpfs_untouched(self):
        st = FakeState()
        st.files.add(RESULT_PATH)
        st.result_content = "STALE-OLD-RESULT\n"
        sentinel = "/tmp_bt/a7r3dpdeadbeef_other_sentinel"
        st.files.add(sentinel)
        res, transcript, _ = self._inject(st)
        self.assertIn("RM_RC_0", transcript["result_preclear"])
        self.assertTrue(res["probe_result_captured"])
        self.assertIn("PROBE_RESULT=COMPLETE", res["probe_result_text"])
        self.assertNotIn("STALE", res["probe_result_text"])
        self.assertEqual(st.files, {sentinel})       # foreign file not touched
        self.assertIn(RESULT_PATH, res["cleanup"]["rm_paths"])
        self.assertNotIn(sentinel, res["cleanup"]["rm_paths"])

    def test_missing_result_file_is_recorded_and_cleanup_still_succeeds(self):
        st = FakeState(produce_result=False)
        with mock.patch.object(runner, "RESULT_POLL_TRIES", 2), \
                mock.patch.object(runner, "RESULT_POLL_INTERVAL", 0):
            res, transcript, _ = self._inject(st)
        self.assertTrue(res["ok"])
        self.assertFalse(res["probe_result_captured"])
        self.assertIsNone(res["probe_result_text"])
        self.assertNotIn("probe_result_file", transcript)
        self.assertEqual(st.files, set())
        self.assertEqual(st.rm_cmds, 2)


class _FakeSenserDevice:
    """Marker class used by the main() success test; no USB code is touched."""


def _make_fake_D_for_main(state):
    @contextlib.contextmanager
    def open_usb_drivers():
        yield object()

    def shell_command(dev, cmd, timeout=15):
        if not isinstance(dev, _FakeSenserDevice):
            raise AssertionError("unexpected device passed to shell_command")
        return state(cmd, timeout=timeout)

    d = SimpleNamespace(**vars(state.D))
    d.open_usb_drivers = open_usb_drivers
    d.getDevice = lambda driver: _FakeSenserDevice()
    d.SonySenserDevice = _FakeSenserDevice
    d.shell_command = shell_command
    d.SenserPlatformBackend = lambda cam: ("fake-backend", cam)
    d.SonySenserCamera = lambda dev: ("fake-camera", dev)
    return d


class MainEntryTests(unittest.TestCase):
    def test_real_main_confirmed_fake_camera_reaches_inject_and_succeeds(self):
        """Regression for the main() grep-vs-allow-list P0: real main() must
        get past its own /tmp_bt check and reach the real inject_dso_once."""
        st = FakeState()
        fakeD = _make_fake_D_for_main(st)
        before = set(runner.BUILD.glob("a7r3_dso_probe_run_*.log"))
        with mock.patch.object(sys, "argv", ["run_dso_probe.py", runner.CONFIRM_FLAG]), \
                mock.patch.object(runner, "_import_camera_modules",
                                  lambda: (fakeD, FakeRT, FakeMW, FakeSH)):
            rc = runner.main()
        try:
            self.assertEqual(rc, 0)
            self.assertEqual(st.dlopen_calls, 1)            # main really reached inject
            self.assertEqual(st.files, set())                # and cleanup ran
            self.assertTrue(any(c == "echo PING" for c in st.cmds))
            self.assertTrue(any(c == "/bin/busybox cat /proc/mounts" for c in st.cmds))
            self.assertFalse(any("/bin/busybox grep" in c for c in st.cmds))
            self.assertTrue(any(c.endswith("; echo DL_RC_$?") for c in st.cmds))
            self.assertEqual(st.uploads[0][0], "/tmp_bt/addon_ram.so")
        finally:
            for p in set(runner.BUILD.glob("a7r3_dso_probe_run_*.log")) - before:
                p.unlink(missing_ok=True)

    def test_real_main_without_confirmation_never_imports_or_injects(self):
        calls = []
        with mock.patch.object(sys, "argv", ["run_dso_probe.py"]), \
                mock.patch.object(runner, "_import_camera_modules",
                                  lambda: calls.append("imported") or (_ for _ in ()).throw(
                                      AssertionError("must not import camera modules"))):
            rc = runner.main()
        self.assertEqual(rc, 2)
        self.assertEqual(calls, [])


if __name__ == "__main__":
    unittest.main()
