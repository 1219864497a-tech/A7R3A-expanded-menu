"""Offline tests for persist/probe (A7R3A read-only Fsys contract probe).

NO camera, NO USB, NO ARM execution, NO upload.  Two kinds of checks:

  * static source/ELF audits on persist/probe/a7r3_fsys_probe.c and the two
    ARM artifacts built by persist/probe/build_probe.py (ELf static + DSO);
  * a HOST-ONLY simulator compile of the real core with fake syscalls and
    fake Fsys functions, checking output formatting and the safety state
    machine (only A bit0 -> get_drv("A:\\\\") once, get_mutex only for a
    /dev/mmc* name, exactly one unlock for every path, only stdout writes).

Run:  python -B -m unittest tests.test_persist_probe -v
"""
from __future__ import annotations

import collections
import hashlib
import importlib.util
import os
import re
import struct
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PROBE = ROOT / "persist" / "probe"
SRC = PROBE / "a7r3_fsys_probe.c"
HOSTSIM = PROBE / "a7r3_fsys_probe_hostsim.c"
BUILD = ROOT / "build" / "persist-loader"
HOST = BUILD / "host"
HOSTSIM_EXE = HOST / "a7r3_fsys_probe_hostsim.exe"

_spec = importlib.util.spec_from_file_location("a7r3_probe_build", PROBE / "build_probe.py")
probe_build = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(probe_build)


def _strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", " ", text)


def _c_string_literals(code: str) -> list[str]:
    """Raw contents (escapes kept) of every C double-quoted literal."""
    out = []
    for m in re.finditer(r'"((?:[^"\\\n]|\\.)*)"', code):
        out.append(m.group(1))
    return out


# Tokens that would indicate a write-capable / store / loader API or libc use
# in the probe source.  Only raw syscalls on /proc/self/maps and fd 1 exist.
FORBIDDEN_SOURCE_TOKENS = (
    "O_WRONLY", "O_RDWR", "O_RDONLY", "O_CREAT", "O_TRUNC", "O_APPEND", "O_DIRECT",
    "O_SYNC", "O_EXCL", "O_NONBLOCK", "openat", "open64", "creat", "unlink", "unlinkat",
    "rename", "renameat", "mkdir", "mkdirat", "rmdir", "truncate", "ftruncate", "chmod",
    "fchmod", "chown", "lchown", "mount", "umount", "ioctl", "mmap", "mmap2", "munmap",
    "mprotect", "execve", "execl", "system", "popen", "fork", "vfork", "clone", "writev",
    "pwrite", "pwritev", "sendfile", "copy_file_range", "fallocate", "fsync", "fdatasync",
    "init_module", "delete_module", "dlopen", "dlsym", "dlclose", "set_ctx", "set_context",
    "Fsys_Context", "fopen", "fread", "fwrite", "fclose", "fflush", "fseek", "ftell",
    "opendir", "readdir", "closedir", "stat", "lstat", "fstat", "printf", "fprintf",
    "sprintf", "snprintf", "puts", "malloc", "calloc", "free", "memcpy", "memset",
    "strlen", "strcpy", "ptrace", "process_vm_readv", "process_vm_writev",
)

# Byte tokens that must not appear in either ARM artifact.
FORBIDDEN_BINARY_TOKENS = (
    b"nflash", b"NFLASH", b"/dev/sd", b"O_WRONLY", b"O_RDWR", b"O_CREAT", b"O_TRUNC",
    b"openat", b"unlink", b"mkdir", b"truncate", b"ioctl", b"mmap", b"execve", b"fork",
    b"popen", b"writev", b"pwrite", b"sendfile", b"fsync", b"init_module", b"dlopen",
    b"dlsym", b"set_ctx", b"fopen", b"fwrite", b"fread", b"fclose", b"system",
)

ALLOWED_SYSCALLS = {
    "PR_SYS_EXIT": 1, "PR_SYS_READ": 3, "PR_SYS_WRITE": 4, "PR_SYS_OPEN": 5,
    "PR_SYS_CLOSE": 6, "PR_SYS_UNLINK": 10,
}


# --------------------------------------------------------------------------
# Host-only simulator helpers
# --------------------------------------------------------------------------
_HOST_EXE_CACHE = None
_SIM_CACHE: dict[tuple[str, str], tuple[str, dict[str, str]]] = {}
SMALL_OUT_EXE = HOST / "a7r3_fsys_probe_hostsim_small.exe"
DSO_FILE_HOSTSIM_EXE = HOST / "a7r3_fsys_probe_hostsim_dsofile.exe"


def _compile_hostsim(out: Path, extra: tuple[str, ...] = ()) -> Path:
    zig = probe_build.find_zig()
    if not zig:
        raise unittest.SkipTest("no zig compiler found (set ZIG_EXE)")
    if (out.is_file() and out.stat().st_mtime >= HOSTSIM.stat().st_mtime
            and out.stat().st_mtime >= SRC.stat().st_mtime):
        return out
    HOST.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    env["ZIG_GLOBAL_CACHE_DIR"] = str(BUILD / "probe-zig-global")
    env["ZIG_LOCAL_CACHE_DIR"] = str(BUILD / "probe-zig-local")
    cmd = [zig, "cc", "-std=gnu99", "-O1", "-Wall", "-Wextra", "-Werror",
           *extra, "-o", str(out), str(HOSTSIM)]
    p = subprocess.run(cmd, cwd=str(ROOT), env=env, capture_output=True, text=True,
                       errors="replace", timeout=300)
    if p.returncode != 0:
        raise AssertionError("host simulator compile failed:\n" + p.stdout[-2000:] +
                             p.stderr[-4000:])
    return out


def host_exe() -> Path:
    return _compile_hostsim(HOSTSIM_EXE)


def _run_sim_exe(exe: Path, scenario: str) -> tuple[str, dict[str, str]]:
    p = subprocess.run([str(exe), scenario], cwd=str(ROOT), capture_output=True,
                       text=True, encoding="utf-8", errors="replace", timeout=120)
    if p.returncode != 0:
        raise AssertionError(f"host simulator {scenario!r} failed rc={p.returncode}: {p.stderr[-2000:]}")
    probe_lines: list[str] = []
    sim: dict[str, str] = {}
    for line in p.stdout.splitlines():
        if line.startswith("SIM_") and "=" in line:
            k, v = line[4:].split("=", 1)
            sim[k] = v
        else:
            probe_lines.append(line)
    return ("\n".join(probe_lines) + "\n", sim)


def run_sim(scenario: str) -> tuple[str, dict[str, str]]:
    """Run the host-only simulator once and split probe text from SIM_ counters."""
    key = ("default", scenario)
    if key in _SIM_CACHE:
        return _SIM_CACHE[key]
    result = _run_sim_exe(host_exe(), scenario)
    _SIM_CACHE[key] = result
    return result


def run_small_out_sim(scenario: str) -> tuple[str, dict[str, str]]:
    """Host-only simulator compiled with -DPR_OUT_CAP=512 to exercise overflow."""
    key = ("small", scenario)
    if key in _SIM_CACHE:
        return _SIM_CACHE[key]
    exe = _compile_hostsim(SMALL_OUT_EXE, ("-DPR_OUT_CAP=512",))
    result = _run_sim_exe(exe, scenario)
    _SIM_CACHE[key] = result
    return result


def run_dso_file_sim(scenario: str) -> tuple[str, dict[str, str]]:
    """Host-only simulator compiled with -DPR_DSO_FILE_OUTPUT=1 (DSO channel)."""
    key = ("dsofile", scenario)
    if key in _SIM_CACHE:
        return _SIM_CACHE[key]
    exe = _compile_hostsim(DSO_FILE_HOSTSIM_EXE, ("-DPR_DSO_FILE_OUTPUT=1",))
    result = _run_sim_exe(exe, scenario)
    _SIM_CACHE[key] = result
    return result


def _result_text(sim: dict[str, str]) -> str:
    return bytes.fromhex(sim.get("RESULT_HEX", "")).decode("utf-8", "replace")


def _first_match(text: str, pattern: str) -> str:
    m = re.search(pattern, text, flags=re.M)
    if not m:
        raise AssertionError(f"pattern {pattern!r} not found in probe output:\n{text}")
    return m.group(0)


# --------------------------------------------------------------------------
# Source audit
# --------------------------------------------------------------------------
class SourceAuditTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = SRC.read_text(encoding="utf-8")
        cls.code = _strip_comments(cls.raw)

    def test_no_forbidden_write_or_loader_tokens(self):
        found = [tok for tok in FORBIDDEN_SOURCE_TOKENS
                 if re.search(r"\b" + re.escape(tok) + r"\b", self.code)]
        self.assertEqual(found, [])
        self.assertIsNone(re.search(r"\bO_[A-Z0-9_]+\b", self.code))

    def test_syscall_defines_are_exactly_the_five_read_stdout_ones(self):
        defs = {m.group(1): int(m.group(2)) for m in re.finditer(
            r"^\s*#\s*define\s+(PR_SYS_[A-Z]+)\s+(\d+)\s*$", self.code, re.M)}
        self.assertEqual(defs, ALLOWED_SYSCALLS)

    def test_exactly_one_svc_instruction_text_and_one_call_site_per_syscall(self):
        self.assertEqual(len(re.findall(r"\bsvc\s+#0\b", self.code)), 1)
        calls = re.findall(r"\bprobe_sys\(\s*(PR_SYS_[A-Z]+)", self.code)
        self.assertEqual(collections.Counter(calls),
                         collections.Counter({"PR_SYS_EXIT": 1, "PR_SYS_READ": 2,
                                              "PR_SYS_WRITE": 1, "PR_SYS_OPEN": 3,
                                              "PR_SYS_CLOSE": 3, "PR_SYS_UNLINK": 1}))
        # Every probe_sys call's first argument must be one of the five above.
        self.assertEqual(set(calls), set(ALLOWED_SYSCALLS))

    def test_open_sites_are_only_maps_mounts_and_fixed_result(self):
        maps = re.findall(
            r"probe_sys\(PR_SYS_OPEN,\s*\(intptr_t\)\(uintptr_t\)PR_MAPS_PATH,\s*0,\s*0\)",
            self.code)
        mounts = re.findall(
            r"probe_sys\(PR_SYS_OPEN,\s*\(intptr_t\)\(uintptr_t\)PR_MOUNTS_PATH,\s*0,\s*0\)",
            self.code)
        result = re.findall(
            r"probe_sys\(PR_SYS_OPEN,\s*\(intptr_t\)\(uintptr_t\)PR_RESULT_PATH,\s*"
            r"\(intptr_t\)PR_RESULT_OPEN_FLAGS,\s*\(intptr_t\)PR_RESULT_OPEN_MODE\)",
            self.code)
        self.assertEqual((len(maps), len(mounts), len(result)), (1, 1, 1))
        self.assertEqual(len(re.findall(r"probe_sys\(PR_SYS_OPEN\b", self.code)), 3)
        self.assertRegex(self.code, r'#\s*define\s+PR_MAPS_PATH\s+"/proc/self/maps"')
        self.assertRegex(self.code, r'#\s*define\s+PR_MOUNTS_PATH\s+"/proc/mounts"')
        self.assertRegex(self.code,
                         r'#\s*define\s+PR_RESULT_PATH\s+"/tmp_bt/a7r3_fsys_probe_result\.txt"')
        self.assertRegex(self.code, r"PR_RESULT_OPEN_FLAGS\s+193u")
        self.assertRegex(self.code, r"#\s*define\s+PR_RESULT_OPEN_MODE\s+0600u")

    def test_single_write_site_and_fd1_only_in_stdout_branch(self):
        self.assertEqual(len(re.findall(r"probe_sys\(PR_SYS_WRITE\b", self.code)), 1)
        self.assertIn("probe_sys(PR_SYS_WRITE, fd,", self.code)
        self.assertNotIn("probe_sys(PR_SYS_WRITE, 1", self.code)
        i_ifndef = self.code.index("#ifndef PR_DSO_FILE_OUTPUT")
        i_else = self.code.index("#else", i_ifndef)
        stdout_branch = self.code[i_ifndef:i_else]
        self.assertEqual(stdout_branch.count("pr_out_write_fd(1,"), 2)
        dso_branch = self.code[i_else:self.code.index("#endif", i_else)]
        self.assertNotIn("pr_out_write_fd(1,", dso_branch)
        self.assertIn("pr_out_write_fd((int)fd,", dso_branch)

    def test_exit_only_in_elf_entry_not_in_core_or_ctor(self):
        calls = list(re.finditer(r"probe_sys\(PR_SYS_EXIT", self.code))
        self.assertEqual(len(calls), 1)
        entry = self.code.index("void a7r3_probe_entry(long *sp)")
        self.assertGreater(calls[0].start(), entry)
        dso = self.code[self.code.rindex("#elif defined(A7R3_PROBE_DSO)"):]
        self.assertNotIn("PR_SYS_EXIT", dso)
        self.assertIn("__attribute__((constructor))", dso)
        self.assertIn("a7r3_probe_core();", dso)

    def test_absolute_path_literals_are_only_expected_fixed_paths(self):
        lits = _c_string_literals(self.code)
        abs_lits = {s for s in lits if s.startswith("/")}
        self.assertEqual(abs_lits, {"/proc/self/maps", "/proc/mounts",
                                    "/tmp_bt/a7r3_fsys_probe_result.txt", "/tmp_bt",
                                    "/dev/mmc"})
        self.assertNotIn("nflash", self.code.lower())

    def test_only_a_root_and_e_pfile_prefix_exist_in_drive_literals(self):
        lits = _c_string_literals(self.code)
        drive = [s for s in lits if re.match(r"^[A-Za-z]:", s)]
        self.assertEqual(len(drive), 5)
        self.assertEqual({s.split(":", 1)[0] for s in drive}, {"A", "E"})
        roots = [s for s in drive if s.startswith("A:")]
        prefs = [s for s in drive if s.startswith("E:")]
        self.assertEqual(roots, [r"A:\\"])          # get_drv root remains A-only
        self.assertEqual(len(prefs), 4)             # all four PRFILE patterns use E:
        self.assertEqual(sum("PERSIST_ABSENT" in s for s in drive), 1)
        self.assertEqual(sum("CONFIG.CFG" in s for s in drive), 1)
        self.assertEqual(sum(s.endswith("PERSIST\\\\*") for s in drive), 1)
        self.assertIn("PR_DRV_EXPECTED_PF", self.code)
        self.assertIn("PF_NOT_E", self.code)

    def test_each_fsys_call_has_exactly_one_source_call_site(self):
        for name, count in (("get_mount_drives", 1), ("get_drv", 1), ("get_mutex", 1),
                            ("unlock_dev", 1), ("fsfirst", 1), ("fsnext", 1)):
            self.assertEqual(len(re.findall(r"ops(?:\.|->)" + name + r"\(", self.code)), count, name)
        self.assertRegex(self.code, r"ops\.get_drv\(PR_ROOT_A,\s*&drv\)")
        self.assertRegex(self.code, r"ops\.get_mutex\(\(const char \*\)drv \+ PR_DRV_OFF_NAME\)")

    def test_mutex_gate_is_the_mmc_prefix_and_only_a_one_branch(self):
        self.assertRegex(self.code, r'#\s*define\s+PR_DEV_MMC_PREFIX\s+"/dev/mmc"')
        i_guard = self.code.index("if (!name_mmc) {")
        i_mutex = self.code.index("mid = ops.get_mutex(")
        self.assertLess(i_guard, i_mutex)
        guard = self.code[i_guard:i_mutex]
        self.assertIn("return PR_EXIT_BAD_NAME;", guard)
        self.assertNotIn("unlock_dev", guard)
        self.assertNotRegex(self.code, r"for\s*\([^)]*get_drv")

    def test_after_mutex_success_no_return_before_the_single_unlock(self):
        a = self.code.index('pr_out_str(&out, "GET_MUTEX_OK=1\\n");')
        b = self.code.index("unlock_rc = ops.unlock_dev(mid);")
        self.assertLess(a, b)
        body = self.code[a:b]
        self.assertNotRegex(body, r"\breturn\b")
        self.assertEqual(len(re.findall(r"ops\.unlock_dev\(", self.code)), 1)
        # The skip reasons cover the lock-adjacent reads; enumeration is gated.
        for reason in ("STATE_BUSY_0x140", "FS_TYPE_0x10_TNTFS", "FIND_CACHE_NOT_WRITABLE",
                       "CTX_NULL", "STATE_WORD_UNREADABLE"):
            self.assertIn(reason, self.code)
        self.assertIn("ENUM_ALLOWED=0 ENUM_SKIP_REASON=", self.code)

    def test_fsfirst_preceded_by_info_zero_and_cache_clear(self):
        a = self.code.index("pr_zero(find_info, PR_FIND_INFO_SIZE);")
        b = self.code.index("*(volatile uint8_t *)cache_addr = 0;")
        c = self.code.index("ops->fsfirst(drv, pattern, PR_FIND_ATTR_DEFAULT, find_info)")
        self.assertLess(a, b)
        self.assertLess(b, c)
        self.assertRegex(self.code, r"PR_FIND_INFO_SIZE\s+2112u")
        self.assertRegex(self.code, r"PR_FIND_ATTR_DEFAULT\s+0x80u")
        self.assertRegex(self.code, r"PR_FIND_MAX_ENTRIES\s+64u")
        # fsnext is only reached while rc == 0 and count is below the cap.
        self.assertIn("if (rc != 0)\n                break;", self.code)
        self.assertIn("if (count >= PR_FIND_MAX_ENTRIES)", self.code)

    def test_output_is_buffered_and_never_written_between_mutex_and_unlock(self):
        self.assertIn("#define PR_OUT_CAP 12288u", self.code)
        self.assertIn("struct pr_out {", self.code)
        self.assertIn("uint32_t overflow;", self.code)
        # pr_out_ch only appends; it must not flush on newline or capacity.
        ch = self.code[self.code.index("static void pr_out_ch(struct pr_out *o, char c)"):
                       self.code.index("static void pr_out_str(struct pr_out *o, const char *s)")]
        self.assertNotIn("pr_out_flush", ch)
        self.assertIn("pr_out_append", ch)
        self.assertIn("o->overflow = 1;", self.code)
        self.assertIn("PROBE_OUTPUT_OVERFLOW=1", self.code)
        # No flush call between a successful get_mutex and unlock_dev.
        a = self.code.index('pr_out_str(&out, "GET_MUTEX_OK=1\\n");')
        b = self.code.index("unlock_rc = ops.unlock_dev(mid);")
        self.assertLess(a, b)
        self.assertNotIn("pr_out_flush", self.code[a:b])
        # The single write call site is inside pr_out_write_fd.
        w = self.code.index("static int pr_out_write_fd(int fd, const char *p, uint32_t n)")
        w_end = self.code.index("#ifndef PR_DSO_FILE_OUTPUT", w)
        self.assertEqual(self.code.count("probe_sys(PR_SYS_WRITE"), 1)
        self.assertIn("probe_sys(PR_SYS_WRITE", self.code[w:w_end])
        self.assertNotIn("probe_sys(PR_SYS_WRITE", self.code[:w] + self.code[w_end:])

    def test_dso_file_output_is_the_only_non_stdout_channel(self):
        self.assertIn("#if defined(A7R3_PROBE_DSO) && !defined(PR_DSO_FILE_OUTPUT)", self.code)
        self.assertIn("#error \"DSO build requires PR_DSO_FILE_OUTPUT", self.code)
        self.assertEqual(self.code.count('"/tmp_bt/a7r3_fsys_probe_result.txt"'), 1)
        self.assertEqual(len(re.findall(r"probe_sys\(PR_SYS_UNLINK\b", self.code)), 1)
        self.assertRegex(self.code,
                         r"PR_SYS_UNLINK,\s*\(intptr_t\)\(uintptr_t\)PR_RESULT_PATH,\s*0,\s*0\)")
        # In the DSO flush branch: tmpfs check first, then unlink, open, write fd, close.
        i_else = self.code.index("#else", self.code.index("#ifndef PR_DSO_FILE_OUTPUT"))
        i_end = self.code.index("#endif", i_else)
        dso = self.code[i_else:i_end]
        i_t = dso.index("if (!pr_tmp_bt_last_is_tmpfs())")
        i_u = dso.index("PR_SYS_UNLINK")
        i_o = dso.index("PR_RESULT_OPEN_FLAGS")
        self.assertLess(i_t, i_u)
        self.assertLess(i_u, i_o)
        self.assertIn("pr_out_write_fd((int)fd,", dso)


# --------------------------------------------------------------------------
# ARM artifacts (built offline; never executed)
# --------------------------------------------------------------------------
class ArmArtifactTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        zig = probe_build.find_zig()
        if not zig:
            raise unittest.SkipTest("no zig compiler found (set ZIG_EXE)")
        cls.report = probe_build.build()
        cls.elf = (BUILD / "a7r3_fsys_probe.elf").read_bytes()
        cls.dso = (BUILD / "a7r3_fsys_probe.so").read_bytes()

    def test_build_report_matches_artifacts_and_source(self):
        rep = self.report
        self.assertEqual(rep["source_sha256"], hashlib.sha256(SRC.read_bytes()).hexdigest())
        for key, data in (("elf", self.elf), ("dso", self.dso)):
            a = rep["artifacts"][key]
            self.assertEqual(a["size"], len(data))
            self.assertEqual(a["sha256"], hashlib.sha256(data).hexdigest())
            self.assertLessEqual(len(data), 32768)
        # Recorded, pinned here so an accidental rebuild is noticed.
        self.assertEqual(len(self.elf), 21920)
        self.assertEqual(len(self.dso), 20612)

    def test_elf_shape_is_static_single_rx_load_no_bss(self):
        info = probe_build.check_probe_elf(self.elf)
        self.assertEqual(info["e_type"], 2)
        self.assertEqual(info["e_machine"], 40)
        self.assertEqual(len(info["loads"]), 1)
        load = info["loads"][0]
        self.assertEqual(load["filesz"], load["memsz"])
        self.assertEqual(load["flags"] & 2, 0)
        self.assertTrue(load["flags"] & 1)
        self.assertNotIn(b"PT_INTERP", self.elf)

    def test_dso_is_pic_with_relocated_ctor_and_no_imports(self):
        info = probe_build.check_probe_dso(self.dso)
        self.assertEqual(info["e_type"], 3)
        self.assertEqual(info["needed"], 0)
        self.assertEqual(info["undefined_dynamic_symbols"], [])
        self.assertGreaterEqual(info["init_array_size"], 4)
        self.assertGreaterEqual(info["init_array_relocations"], 1)
        self.assertGreater(info["dt_init_arraysz"], 0)

    def test_single_svc_instruction_word_in_each_artifact(self):
        for name, data in (("elf", self.elf), ("dso", self.dso)):
            words = []
            for i in range(0, len(data) - 3, 4):
                w = struct.unpack_from("<I", data, i)[0]
                if (w & 0xFF000000) in (0xEF000000, 0xDF000000):
                    words.append((i, hex(w)))
            self.assertEqual(len(words), 1, f"{name}: {words}")
            self.assertEqual(words[0][1], "0xef000000")

    def test_expected_tokens_present_and_forbidden_absent(self):
        for name, data in (("elf", self.elf), ("dso", self.dso)):
            self.assertIn(b"/proc/self/maps", data, name)
            self.assertIn(b"/dev/mmc", data, name)
            for tok in FORBIDDEN_BINARY_TOKENS:
                self.assertNotIn(tok, data, f"{name} contains {tok!r}")
            self.assertIn(b"A7R3_FSYS_PROBE 1", data)
            for pat in (b"A7R3EXT", b"CONFIG.CFG", b"PERSIST_ABSENT"):
                self.assertIn(pat, data, name)
            for letter in b"BCDFGHIJKLMNOPQRSTUVWXYZ":
                self.assertNotIn(bytes((letter,)) + b":\\", data, name)
            self.assertIn(b"E:\\A7R3EXT", data, name)
        # DSO file output is compiled only into the DSO, never into the ELF.
        self.assertNotIn(b"/proc/mounts", self.elf)
        self.assertNotIn(b"/tmp_bt", self.elf)
        self.assertIn(b"/proc/mounts", self.dso)
        self.assertIn(b"/tmp_bt/a7r3_fsys_probe_result.txt", self.dso)


# --------------------------------------------------------------------------
# Host simulator behaviour
# --------------------------------------------------------------------------
class HostSimulatorTests(unittest.TestCase):
    def test_maps_without_fsys_stops_before_any_fsys_call(self):
        probe, sim = run_sim("no_fsys_map")
        self.assertEqual(sim["RC"], "3")
        self.assertIn("MAPS_FSYS=ABSENT", probe)
        self.assertIn("PROBE_RESULT=STOP_NO_FSYS_BASE", probe)
        for k in ("MOUNT_CALLS", "DRV_CALLS", "MUTEX_CALLS", "UNLOCK_CALLS",
                  "FSFIRST_CALLS", "FSNEXT_CALLS"):
            self.assertEqual(sim[k], "0", k)

    def test_no_a_bit_stops_without_get_drv(self):
        probe, sim = run_sim("no_a_bit")
        self.assertEqual(sim["RC"], "4")
        self.assertIn("MOUNT_MASK=0x00000002 MOUNT_MASK_DEC=2 A_BIT0=0", probe)
        self.assertIn("PROBE_RESULT=STOP_NO_A_BIT", probe)
        self.assertEqual(sim["MOUNT_CALLS"], "1")
        self.assertEqual(sim["DRV_CALLS"], "0")
        self.assertEqual(sim["MUTEX_CALLS"], "0")

    def test_ok_full_sequence_reports_contract_and_clears_cache_each_time(self):
        probe, sim = run_sim("ok")
        self.assertEqual(sim["RC"], "0")
        # mask has B/C bits set too, but only A is ever touched.
        self.assertIn("MOUNT_MASK=0x00000007 MOUNT_MASK_DEC=7 A_BIT0=1 OTHER_BITS=0x00000006", probe)
        self.assertIn("FSYS_STEP=get_drv root=A:\\", probe)
        self.assertEqual(_first_match(probe, r"^GET_DRV_RC=0x00000000 .*$"),
                         "GET_DRV_RC=0x00000000 GET_DRV_RC_S=0 DRV=" +
                         _first_match(probe, r"DRV=(0x[0-9a-f]+)")[4:] +
                         " DRV_NULL=0")
        self.assertIn("DRV_RD_PF=1 DRV_PF=0x45 DRV_PF_CHAR=E", probe)
        self.assertIn("DRV_RD_FS_TYPE=1 DRV_FS_TYPE=0x2a", probe)
        self.assertIn("DRV_RD_NAME=1 DRV_NAME_LEN=12 DRV_NAME_MMC_PREFIX=1 DRV_NAME=/dev/mmcblk0", probe)
        self.assertRegex(probe, r"DRV_RD_CTX=1 DRV_CTX=0x[0-9a-f]+ DRV_CTX_NONNULL=1")
        self.assertRegex(probe, r"DRV_RD_STATE_PTR=1 DRV_STATE_PTR=0x[0-9a-f]+ DRV_STATE_PTR_NONNULL=1")
        self.assertIn("DRV_RD_STATE_WORD=1 DRV_STATE_WORD=0x00000000 DRV_STATE_BUSY_140=0", probe)
        self.assertIn("DRV_RD_FIND_CACHE=1 DRV_FIND_CACHE=0x5a DRV_FIND_CACHE_WRITABLE=1", probe)
        self.assertIn("GET_MUTEX_CALLED=1 GET_MUTEX_RC=0x00000005 GET_MUTEX_RC_S=5 MUTEX_ID=5", probe)
        self.assertIn("GET_MUTEX_OK=1", probe)
        self.assertIn("ENUM_ALLOWED=1", probe)
        self.assertIn("attr=0x80 info_zero=2112 cache_zero=1", probe)
        self.assertIn("FIND label=A7R3EXT_ALL FIRST_RC=0x00000000 FIRST_RC_S=0", probe)
        self.assertIn("FIND label=A7R3EXT_ALL COUNT=3 NEXT_CALLS=3 END_RC=0x00000002 END_RC_S=2 LIMIT_HIT=0", probe)
        self.assertIn("  ENTRY idx=0 attr=0x20 name=CONFIG.CFG", probe)
        self.assertIn("  ENTRY idx=1 attr=0x10 name=PERSIST", probe)
        self.assertIn("  ENTRY idx=2 attr=0x20 name=LUT", probe)
        self.assertIn("FIND label=CONFIG_CFG COUNT=1 NEXT_CALLS=1 END_RC=0x00000002", probe)
        self.assertIn("FIND label=PERSIST_ABSENT FIRST_RC=0x00000002 FIRST_RC_S=2", probe)
        self.assertIn("FIND label=PERSIST_ABSENT COUNT=0 NEXT_CALLS=0 END_RC=0x00000002", probe)
        self.assertIn("FIND label=PERSIST_ALL COUNT=2 NEXT_CALLS=2 END_RC=0x00000002", probe)
        self.assertIn("  ENTRY idx=0 attr=0x20 name=STATE.BIN", probe)
        self.assertIn("  ENTRY idx=1 attr=0x20 name=SLOT_A.MF", probe)
        self.assertIn("UNLOCK_CALLED=1 UNLOCK_RC=0x00000000 UNLOCK_RC_S=0 UNLOCK_OK=1", probe)
        self.assertIn("PROBE_RESULT=COMPLETE ENUM=EXECUTED", probe)
        # exact Fsys call counts and only the A root
        self.assertEqual(sim["MOUNT_CALLS"], "1")
        self.assertEqual(sim["DRV_CALLS"], "1")
        self.assertEqual(sim["DRV_ROOTS"], "A:\\|")
        self.assertEqual(sim["MUTEX_CALLS"], "1")
        self.assertEqual(sim["MUTEX_NAME_PTR_OK"], "1")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["FSFIRST_CALLS"], "4")
        self.assertEqual(sim["FSNEXT_CALLS"], "6")
        self.assertEqual(sim["OTHER_OPEN_CALLS"], "0")
        self.assertEqual(sim["BAD_WRITE_FD"], "0")
        self.assertEqual(sim["BAD_DRV_ARG"], "0")
        self.assertEqual(sim["BAD_ATTR"], "0")
        self.assertEqual(sim["FSFIRST_INFO_ZERO"], "4")
        self.assertEqual(sim["FSFIRST_CACHE_ZERO"], "4")
        # host build never calls exit; syscalls are only read/write/open/close
        self.assertEqual(sim["EXIT_CALLS"], "0")
        self.assertEqual(sim["SYSCALL_MASK"], "0x00000078")
        # P1: no stdout write at all before unlock_dev; first write sees 1 unlock call.
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertEqual(sim["FIRST_WRITE_UNLOCK_CALLS"], "1")
        self.assertGreater(int(sim["WRITES_AFTER_UNLOCK"]), 0)
        self.assertLessEqual(int(sim["STDOUT_BYTES"]), 12288)
        self.assertIn("MODE=host", probe)

    def test_output_overflow_is_bounded_and_unlock_still_happens_first(self):
        probe, sim = run_small_out_sim("ok")
        self.assertEqual(sim["RC"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertEqual(sim["FIRST_WRITE_UNLOCK_CALLS"], "1")
        self.assertIn("PROBE_OUTPUT_OVERFLOW=1", probe)
        self.assertIn("A7R3_FSYS_PROBE 1", probe)
        self.assertLessEqual(int(sim["STDOUT_BYTES"]), 512 + 40)
        self.assertNotIn("PROBE_RESULT=COMPLETE", probe)   # tail was dropped, bounded

    def test_pf_char_e_is_required_and_all_patterns_use_e_prefix(self):
        probe, sim = run_sim("ok")
        self.assertIn("DRV_RD_PF=1 DRV_PF=0x45 DRV_PF_CHAR=E", probe)
        self.assertEqual(sim["FSFIRST_CALLS"], "4")
        self.assertEqual(sim["RC"], "0")
        self.assertIn("PROBE_RESULT=COMPLETE ENUM=EXECUTED", probe)
        find_lines = [ln for ln in probe.splitlines()
                      if ln.startswith("FIND label=") and " pattern=" in ln]
        self.assertEqual(len(find_lines), 4)
        for line in find_lines:
            self.assertIn(" pattern=E:\\", line)
            self.assertNotIn(" pattern=A:\\", line)
        self.assertIn(" pattern=E:\\A7R3EXT\\*", probe)
        self.assertIn(" pattern=E:\\A7R3EXT\\CONFIG.CFG", probe)
        self.assertIn(" pattern=E:\\A7R3EXT\\PERSIST_ABSENT_*", probe)
        self.assertIn(" pattern=E:\\A7R3EXT\\PERSIST\\*", probe)

    def test_pf_not_e_fails_closed_before_any_fsfirst_and_still_unlocks(self):
        probe, sim = run_sim("pf_not_e")
        self.assertEqual(sim["RC"], "0")
        self.assertIn("DRV_RD_PF=1 DRV_PF=0x41 DRV_PF_CHAR=A", probe)
        self.assertIn("ENUM_ALLOWED=0 ENUM_SKIP_REASON=PF_NOT_E", probe)
        self.assertIn("PROBE_RESULT=COMPLETE ENUM=SKIPPED", probe)
        self.assertEqual(sim["FSFIRST_CALLS"], "0")
        self.assertEqual(sim["FSNEXT_CALLS"], "0")
        self.assertEqual(sim["MUTEX_CALLS"], "1")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")

    def test_non_mmc_name_never_calls_get_mutex_and_is_not_echoed(self):
        probe, sim = run_sim("non_mmc")
        self.assertEqual(sim["RC"], "6")
        self.assertIn("DRV_RD_NAME=1 DRV_NAME_LEN=9 DRV_NAME_MMC_PREFIX=0", probe)
        self.assertIn("DRV_NAME_HEX=2f6465762f73646131", probe)
        self.assertNotIn("/dev/sda1", probe)
        self.assertIn("GET_MUTEX_CALLED=0 GET_MUTEX_SKIP=NAME_NOT_MMC", probe)
        self.assertIn("LOCK_NOTE=GET_DRV_LOCK_STATE_UNRESOLVED_NO_MUTEX_ID", probe)
        self.assertIn("PROBE_RESULT=STOP_NAME_NOT_MMC", probe)
        self.assertEqual(sim["MUTEX_CALLS"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "0")
        self.assertEqual(sim["FSFIRST_CALLS"], "0")

    def test_non_mmc_pf_e_still_never_calls_get_mutex(self):
        probe, sim = run_sim("non_mmc_pf_e")
        self.assertEqual(sim["RC"], "6")
        self.assertIn("DRV_RD_PF=1 DRV_PF=0x45 DRV_PF_CHAR=E", probe)
        self.assertEqual(sim["MUTEX_CALLS"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "0")
        self.assertIn("GET_MUTEX_SKIP=NAME_NOT_MMC", probe)

    def test_get_mutex_negative_leaves_no_id_and_does_not_unlock(self):
        probe, sim = run_sim("mutex_fail")
        self.assertEqual(sim["RC"], "7")
        self.assertIn("GET_MUTEX_CALLED=1 GET_MUTEX_RC=0xffffffff GET_MUTEX_RC_S=-1", probe)
        self.assertIn("GET_MUTEX_OK=0", probe)
        self.assertIn("LOCK_NOTE=NO_MUTEX_ID_GET_DRV_LOCK_STATE_UNRESOLVED", probe)
        self.assertIn("PROBE_RESULT=STOP_GET_MUTEX_FAILED", probe)
        self.assertEqual(sim["MUTEX_CALLS"], "1")
        self.assertEqual(sim["UNLOCK_CALLS"], "0")
        self.assertEqual(sim["FSFIRST_CALLS"], "0")

    def test_unlock_nonzero_is_reported_after_enumeration(self):
        probe, sim = run_sim("unlock_fail")
        self.assertEqual(sim["RC"], "8")
        self.assertIn("UNLOCK_CALLED=1 UNLOCK_RC=0xffffffff UNLOCK_RC_S=-1 UNLOCK_OK=0", probe)
        self.assertIn("PROBE_RESULT=UNLOCK_FAILED", probe)
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["FSFIRST_CALLS"], "4")

    def test_get_drv_failure_or_null_stops_before_mutex(self):
        for scenario in ("getdrv_fail", "getdrv_null"):
            probe, sim = run_sim(scenario)
            self.assertEqual(sim["RC"], "5", scenario)
            self.assertIn("PROBE_RESULT=STOP_GET_DRV_FAILED", probe)
            self.assertEqual(sim["DRV_CALLS"], "1")
            self.assertEqual(sim["MUTEX_CALLS"], "0")
            self.assertEqual(sim["UNLOCK_CALLS"], "0")
        probe, _ = run_sim("getdrv_fail")
        self.assertIn("GET_DRV_RC=0xfffffffb GET_DRV_RC_S=-5", probe)

    def test_busy_state_tntfs_cache_ro_and_bad_state_ptr_skip_enum_but_unlock(self):
        cases = {
            "state_busy": ("DRV_STATE_BUSY_140=1", "ENUM_SKIP_REASON=STATE_BUSY_0x140"),
            "tntfs": ("DRV_FS_TYPE=0x10", "ENUM_SKIP_REASON=FS_TYPE_0x10_TNTFS"),
            "cache_ro": ("DRV_FIND_CACHE_WRITABLE=0", "ENUM_SKIP_REASON=FIND_CACHE_NOT_WRITABLE"),
            "state_badptr": ("DRV_RD_STATE_WORD=0", "ENUM_SKIP_REASON=STATE_WORD_UNREADABLE"),
        }
        for scenario, (needle, reason) in cases.items():
            probe, sim = run_sim(scenario)
            self.assertEqual(sim["RC"], "0", scenario)
            self.assertIn(needle, probe, scenario)
            self.assertIn("ENUM_ALLOWED=0 " + reason, probe, scenario)
            self.assertIn("PROBE_RESULT=COMPLETE ENUM=SKIPPED", probe, scenario)
            self.assertEqual(sim["UNLOCK_CALLS"], "1", scenario)
            self.assertEqual(sim["FSFIRST_CALLS"], "0", scenario)
            self.assertEqual(sim["FSNEXT_CALLS"], "0", scenario)
            self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0", scenario)
            self.assertEqual(sim["FIRST_WRITE_UNLOCK_CALLS"], "1", scenario)

    def test_fsfirst_error_and_fsnext_error_are_reported_not_swallowed(self):
        probe, sim = run_sim("fs_error")
        self.assertEqual(sim["RC"], "0")
        self.assertIn("FIND label=A7R3EXT_ALL FIRST_RC=0x80000005 FIRST_RC_S=-2147483643", probe)
        self.assertIn("FIND label=A7R3EXT_ALL COUNT=0 NEXT_CALLS=0 END_RC=0x80000005", probe)
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        probe, sim = run_sim("next_error")
        self.assertIn("FIND label=A7R3EXT_ALL COUNT=1 NEXT_CALLS=1 END_RC=0x80000003", probe)
        self.assertIn("FIND label=A7R3EXT_ALL FIRST_RC=0x00000000", probe)
        self.assertEqual(sim["UNLOCK_CALLS"], "1")

    def test_find_loop_is_bounded_and_prints_only_first_entries(self):
        probe, sim = run_sim("many_entries")
        self.assertIn("FIND label=A7R3EXT_ALL COUNT=64 NEXT_CALLS=63 END_RC=0x00000000 END_RC_S=0 LIMIT_HIT=1", probe)
        block = probe.split("FIND label=A7R3EXT_ALL FIRST_RC=", 1)[1].split("FIND label=CONFIG_CFG", 1)[0]
        ent = [ln for ln in block.splitlines() if ln.startswith("  ENTRY ")]
        self.assertEqual(len(ent), 8)
        self.assertIn("  ENTRY idx=7 attr=0x20 name=F07.BIN", ent[-1])
        self.assertNotIn("F08.BIN", block)
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["FSFIRST_CALLS"], "4")

    # ---- DSO file-output variant (compiled with -DPR_DSO_FILE_OUTPUT=1) ----
    def test_dso_file_mode_writes_no_fd1_and_only_after_unlock(self):
        probe, sim = run_dso_file_sim("ok")
        self.assertEqual(sim["RC"], "0")
        self.assertEqual(probe.strip(), "")
        self.assertEqual(sim["STDOUT_BYTES"], "0")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["OTHER_OPEN_CALLS"], "0")
        self.assertEqual(sim["BAD_WRITE_FD"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertEqual(sim["FIRST_WRITE_UNLOCK_CALLS"], "1")
        self.assertGreater(int(sim["RESULT_WRITE_CALLS"]), 0)
        self.assertEqual(sim["RESULT_OPEN_CALLS"], "1")
        self.assertEqual(sim["RESULT_UNLINK_CALLS"], "1")
        self.assertEqual(sim["BAD_UNLINK_CALLS"], "0")
        self.assertEqual(sim["SYSCALL_MASK"], "0x00000478")  # read/write/open/close + unlink(10)
        result = _result_text(sim)
        self.assertIn("A7R3_FSYS_PROBE 1", result)
        self.assertIn("UNLOCK_CALLED=1 UNLOCK_RC=0x00000000 UNLOCK_RC_S=0 UNLOCK_OK=1", result)
        self.assertIn("PROBE_RESULT=COMPLETE ENUM=EXECUTED", result)

    def test_dso_file_mode_skipped_enum_also_unlocks_before_result_write(self):
        probe, sim = run_dso_file_sim("state_busy")
        self.assertEqual(sim["RC"], "0")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertEqual(sim["FIRST_WRITE_UNLOCK_CALLS"], "1")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        result = _result_text(sim)
        self.assertIn("ENUM_ALLOWED=0 ENUM_SKIP_REASON=STATE_BUSY_0x140", result)
        self.assertIn("PROBE_RESULT=COMPLETE ENUM=SKIPPED", result)

    def test_dso_file_mode_non_tmpfs_writes_nothing_at_all(self):
        probe, sim = run_dso_file_sim("result_notmpfs")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["STDOUT_BYTES"], "0")
        self.assertEqual(sim["RESULT_WRITE_CALLS"], "0")
        self.assertEqual(sim["RESULT_OPEN_CALLS"], "0")
        self.assertEqual(sim["RESULT_UNLINK_CALLS"], "0")
        self.assertEqual(sim["RESULT_LEN"], "0")
        self.assertEqual(sim["BAD_WRITE_FD"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")   # unlock still happened
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertNotIn("PROBE_RESULT", _result_text(sim))

    def test_dso_file_mode_unlinks_stale_fixed_result_before_excl_create(self):
        probe, sim = run_dso_file_sim("result_stale")
        self.assertEqual(sim["RC"], "0")
        self.assertEqual(sim["RESULT_UNLINK_CALLS"], "1")
        self.assertEqual(sim["RESULT_OPEN_CALLS"], "1")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        result = _result_text(sim)
        self.assertNotIn("STALE-OLD-RESULT", result)
        self.assertIn("PROBE_RESULT=COMPLETE ENUM=EXECUTED", result)

    def test_dso_file_mode_no_lock_id_failure_has_no_fd1_and_still_reports(self):
        # non_mmc: get_drv succeeded but get_mutex was never called (no id).
        # There is no unlock; the partial report goes to tmpfs, never fd 1.
        probe, sim = run_dso_file_sim("non_mmc")
        self.assertEqual(sim["RC"], "6")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["UNLOCK_CALLS"], "0")
        self.assertNotEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        result = _result_text(sim)
        self.assertIn("PROBE_RESULT=STOP_NAME_NOT_MMC", result)
        self.assertIn("LOCK_NOTE=GET_DRV_LOCK_STATE_UNRESOLVED_NO_MUTEX_ID", result)

    def test_dso_file_mode_pf_not_e_skips_enum_after_unlock_without_fd1(self):
        probe, sim = run_dso_file_sim("pf_not_e")
        self.assertEqual(sim["RC"], "0")
        self.assertEqual(sim["FD1_WRITE_CALLS"], "0")
        self.assertEqual(sim["WRITES_BEFORE_UNLOCK"], "0")
        self.assertEqual(sim["FIRST_WRITE_UNLOCK_CALLS"], "1")
        self.assertEqual(sim["UNLOCK_CALLS"], "1")
        self.assertEqual(sim["FSFIRST_CALLS"], "0")
        result = _result_text(sim)
        self.assertIn("ENUM_ALLOWED=0 ENUM_SKIP_REASON=PF_NOT_E", result)
        self.assertIn("PROBE_RESULT=COMPLETE ENUM=SKIPPED", result)


class TerminalRunnerGuardTests(unittest.TestCase):
    def _run(self, *args):
        return subprocess.run([sys.executable, "-B", str(PROBE / "run_terminal.py"), *args],
                              cwd=str(ROOT), capture_output=True, text=True, encoding="utf-8",
                              errors="replace", timeout=120)

    def test_check_only_is_offline_and_ok(self):
        p = self._run("--check-only")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn("[ok] local ELF", p.stdout)

    def test_without_confirmation_refuses(self):
        p = self._run()
        self.assertEqual(p.returncode, 2)
        self.assertIn("refusing to contact a camera", p.stderr)

    def test_runner_has_no_addon_or_kmod_loading_code(self):
        import ast
        txt = (PROBE / "run_terminal.py").read_text(encoding="utf-8")
        self.assertIn("--confirm-a7r3a-readonly-probe", txt)
        doc = ast.get_docstring(ast.parse(txt)) or ""
        code = txt.replace(doc, "")
        for tok in ("kmod_load", "init_module", "addon_arm", "addon_live", "--kmod", "dlopen("):
            self.assertNotIn(tok, code)

    def test_tmpfs_parser_is_strict_and_uses_full_proc_mounts(self):
        spec = importlib.util.spec_from_file_location("a7r3_probe_run_terminal_test",
                                                      PROBE / "run_terminal.py")
        m = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(m)
        good = ("rootfs / rootfs rw 0 0\nnone /tmp_bt tmpfs rw,size=16384k 0 0\n"
                "proc /proc proc rw 0 0\n")
        self.assertTrue(m.tmp_bt_is_tmpfs(good))
        fakes = [
            "rootfs / rootfs rw 0 0\n",
            "none /tmp_bt ext4 rw,tmpfs 0 0\n",                # tmpfs only in options
            "tmpfs /tmp_bt_evil tmpfs rw 0 0\n",                # prefix spoof
            "tmpfs /mnt/tmpfs tmpfs rw 0 0\n",
            "none /var ext4 rw,x=/tmp_bt 0 0\n",
            "tmpfs /tmp_bt tmpfs rw 0 0\nnone /tmp_bt ext4 rw 0 0\n",  # later overmount
            "none /tmp_bt ext4 rw 0 0\ntmpfs /tmp_bt2 tmpfs rw 0 0\n",
            "grep fake tmpfs /tmp_bt line\n",
        ]
        for text in fakes:
            self.assertFalse(m.tmp_bt_is_tmpfs(text), text)
        stacked = "none /tmp_bt ext4 rw 0 0\ntmpfs /tmp_bt tmpfs rw 0 0\n"
        self.assertTrue(m.tmp_bt_is_tmpfs(stacked))
        src = (PROBE / "run_terminal.py").read_text(encoding="utf-8")
        self.assertNotIn("/bin/busybox grep ' /tmp_bt ' /proc/mounts", src)
        self.assertIn("/bin/busybox cat /proc/mounts", src)
        self.assertGreaterEqual(src.count("tmp_bt_is_tmpfs(read_mounts())"), 3)


if __name__ == "__main__":
    unittest.main()
