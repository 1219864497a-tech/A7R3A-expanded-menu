"""Offline checks for the A7R3A persistence prototype (no camera, no flash).

The host simulator compiles persist/persist_policy.c as-is and replaces only
the platform port (an in-memory/fake-SD directory).  Each subprocess run is
one simulated boot.  These checks prove policy behavior on the host only;
they do not prove anything about ARM runtime, SD drivers or the camera.

Run:  python -B -m unittest tests.test_persist_loader -v
"""
from __future__ import annotations

import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import unittest
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PERSIST = ROOT / "persist"
if str(PERSIST) not in sys.path:
    sys.path.insert(0, str(PERSIST))

import persist_sd_layout as layout  # noqa: E402

VERMAGIC = b"vermagic=3.0.27_nl-rt106+ SMP preempt mod_unload ARMv7 "
TEST_GRACE_MS = 20          # short REAL wait for fast tests; policy default stays 30000

# The host temp directory may be non-writable under the workspace sandbox;
# keep scratch SD images inside build/ (same convention as the other tests).
TEST_TMP = ROOT / "build" / "persist-loader" / "test-tmp"


def new_tempdir(prefix: str) -> Path:
    TEST_TMP.mkdir(parents=True, exist_ok=True)
    # tempfile.mkdtemp() creates a directory whose ACL is not writable under
    # the Windows workspace sandbox; a plain mkdir inherits the parent's ACL.
    d = TEST_TMP / (prefix + uuid.uuid4().hex[:10])
    d.mkdir(parents=True, exist_ok=False)
    return d


# --------------------------------------------------------------------------
# Fake payload builders (synthetic ELF headers, never executed anywhere)
# --------------------------------------------------------------------------
def fake_plugin(seed: bytes = b"plugin", total: int = layout.PLUGIN_MIN) -> bytes:
    b = bytearray(total)
    b[0:7] = b"\x7fELF\x01\x01\x01"
    struct.pack_into("<HHIIIIIHHHHHH", b, 16, 3, 40, 1, 0, 52, 0,
                     0x05000000, 52, 32, 1, 40, 0, 0)
    for i in range(52, total):
        b[i] = (i * 37 + seed[i % len(seed)]) & 0xFF
    return bytes(b)


def fake_fl4(seed: bytes = b"fl4", total: int = layout.FL4_MIN) -> bytes:
    b = bytearray(total)
    b[0:7] = b"\x7fELF\x01\x01\x01"
    struct.pack_into("<HHIIIIIHHHHHH", b, 16, 1, 40, 1, 0, 0, 0,
                     0x05000000, 52, 0, 0, 40, 0, 0)
    b[64:64 + len(VERMAGIC)] = VERMAGIC
    for i in range(52, total):
        if 64 <= i < 64 + len(VERMAGIC):
            continue
        b[i] = (i * 53 + seed[i % len(seed)]) & 0xFF
    return bytes(b)


# --------------------------------------------------------------------------
# ELF32 inspector used by the compile-only preload checks
# --------------------------------------------------------------------------
def _elf32_sections(data: bytes):
    if len(data) < 52 or data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise ValueError("not an ELF32 little-endian file")
    shoff = struct.unpack_from("<I", data, 32)[0]
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 46)
    if shoff == 0 or shnum == 0 or shentsize < 40:
        raise ValueError("no section headers")
    raw = []
    for i in range(shnum):
        off = shoff + i * shentsize
        name, stype, flags, addr, offset, size, link, info, align, entsize = \
            struct.unpack_from("<IIIIIIIIII", data, off)
        raw.append(dict(name_off=name, type=stype, flags=flags, addr=addr,
                        offset=offset, size=size, link=link, info=info,
                        align=align, entsize=entsize))
    strsec = raw[shstrndx]
    names = data[strsec["offset"]:strsec["offset"] + strsec["size"]]
    for s in raw:
        end = names.find(b"\x00", s["name_off"])
        s["name"] = names[s["name_off"]:end].decode("ascii", "replace")
    return raw


def _elf_dyn_undefined(data: bytes):
    secs = _elf32_sections(data)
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
        if st_name == 0 or shndx != 0:
            continue
        end = strtab.find(b"\x00", st_name)
        out.append(strtab[st_name:end].decode("ascii", "replace"))
    return out


def _elf_dt_needed(data: bytes):
    secs = _elf32_sections(data)
    dyn = next((s for s in secs if s["name"] == ".dynamic"), None)
    if not dyn:
        return []
    out = []
    for i in range(dyn["size"] // 8):
        tag, val = struct.unpack_from("<iI", data, dyn["offset"] + i * 8)
        if tag == 0:
            break
        if tag == 1:
            out.append(val)
    return out


def _find_zig():
    cands = []
    env_zig = os.environ.get("ZIG_EXE")
    if env_zig:
        cands.append(Path(env_zig))
    which = shutil.which("zig")
    if which:
        cands.append(Path(which))
    cands += [ROOT / ".toolchain" / "ziglang" / "zig.exe", ROOT / ".toolchain" / "zig.exe"]
    local = os.environ.get("LOCALAPPDATA")
    if local:
        base = Path(local) / "uv" / "cache" / "archive-v0"
        if base.is_dir():
            try:
                cands += sorted(base.glob("*/Lib/site-packages/ziglang/zig.exe"))
            except OSError:
                pass
    for c in cands:
        try:
            if c.is_file():
                return str(c)
        except OSError:
            pass
    return None


# --------------------------------------------------------------------------
# Host simulator: compile once, run one process per simulated boot
# --------------------------------------------------------------------------
_SIM = None
_SIM_SKIP = None


def _require_sim():
    global _SIM, _SIM_SKIP
    if _SIM:
        return _SIM
    zig = _find_zig()
    if not zig:
        _SIM_SKIP = "no zig compiler found (set ZIG_EXE to run the C host harness)"
        raise unittest.SkipTest(_SIM_SKIP)
    out = ROOT / "build" / "persist-loader" / "host"
    out.mkdir(parents=True, exist_ok=True)
    for d in ("zig-global", "zig-local"):
        (ROOT / "build" / "persist-loader" / d).mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    env["ZIG_GLOBAL_CACHE_DIR"] = str(ROOT / "build" / "persist-loader" / "zig-global")
    env["ZIG_LOCAL_CACHE_DIR"] = str(ROOT / "build" / "persist-loader" / "zig-local")
    exe = out / ("persist_sim.exe" if os.name == "nt" else "persist_sim")
    cmd = [zig, "cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror"]
    if os.name == "nt":
        cmd += ["-target", "x86_64-windows-gnu"]
    cmd += ["-I", str(PERSIST), str(ROOT / "persist" / "host" / "persist_sim.c"),
            str(PERSIST / "persist_policy.c"), str(PERSIST / "persist_format.c"),
            str(PERSIST / "sha256.c"), "-o", str(exe)]
    p = subprocess.run(cmd, capture_output=True, text=True, errors="replace",
                       env=env, timeout=900)
    if p.returncode != 0:
        raise AssertionError("persist host harness compile failed:\n" + p.stdout[-4000:] + p.stderr[-4000:])
    _SIM = str(exe)
    return _SIM


def _lines(p, prefix):
    return [ln for ln in p.stdout.splitlines() if ln.startswith(prefix)]


def _events(p):
    return [ln.split(" ", 1)[1] for ln in _lines(p, "EVENT ")]


def _calls(p):
    return _lines(p, "CALL ")


def _results(p):
    return [ln.split(" ", 1)[1] for ln in _lines(p, "RESULT ")]


def _counts(p):
    ln = next(ln for ln in p.stdout.splitlines() if ln.startswith("COUNTS "))
    parts = dict(x.split("=") for x in ln.split()[1:])
    return int(parts["fl4"]), int(parts["dlopen"])


def _snapshot(sd: Path):
    return {p.name: p.read_bytes() for p in sorted(Path(sd).iterdir()) if p.is_file()}


class SimCase(unittest.TestCase):
    def setUp(self):
        self.exe = _require_sim()
        self._td = new_tempdir("sd_")
        self.addCleanup(shutil.rmtree, str(self._td), True)
        self.sd = self._td / "sd"
        self.sd.mkdir()
        self.plugin = fake_plugin(b"plugin-a")
        self.fl4 = fake_fl4(b"fl4-a")

    # -- helpers -----------------------------------------------------------
    def install(self, slot, seq, *, plugin=None, fl4=None, **kw):
        plugin = self.plugin if plugin is None else plugin
        fl4 = self.fl4 if fl4 is None else fl4
        mf = layout.write_slot(self.sd, slot, seq, plugin, fl4, **kw)
        return layout.decode_manifest(mf)

    def install_raw(self, slot, seq, *, plugin=None, fl4=None, **kw):
        """Test fixture writer that bypasses the offline tool's install guards.
        Used only to construct deliberately odd (equal-seq etc.) SD images for
        the loader policy; real installs go through layout.write_slot()."""
        plugin = self.plugin if plugin is None else plugin
        fl4 = self.fl4 if fl4 is None else fl4
        sid = layout._slot_id(slot)
        mf = layout.build_manifest(sid, seq, plugin, fl4, **kw)
        layout._write_bytes(self.sd / layout.PLUGIN_NAMES[sid], plugin)
        layout._write_bytes(self.sd / layout.FL4_NAMES[sid], fl4)
        layout._write_bytes(self.sd / layout.MANIFEST_NAMES[sid], mf)
        return layout.decode_manifest(mf)

    def boot(self, *args, sd=None, timeout=60, grace_ms=TEST_GRACE_MS):
        cmd = [self.exe]
        if sd is not False:
            cmd += ["--sd", str(self.sd if sd is None else sd)]
        if grace_ms is not None and not any(
                a == "--grace-ms" or a.startswith("--grace-ms=") for a in args):
            cmd += ["--grace-ms", str(grace_ms)]
        cmd += list(args)
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
        return p

    def assert_boot_ok(self, p):
        self.assertEqual(p.returncode, 0, p.stdout + "\n" + p.stderr)
        self.assertEqual(_results(p), ["OK"], p.stdout + "\n" + p.stderr)

    def install_ok_a(self):
        m = self.install("A", 1)
        self.assert_boot_ok(self.boot())
        self.assertEqual(layout.read_state(self.sd)["state"], "OK")
        return m


class LayoutFormatTests(unittest.TestCase):
    def test_manifest_is_160_bytes_and_self_digested(self):
        p = fake_plugin()
        f = fake_fl4()
        mf = layout.build_manifest("A", 7, p, f)
        self.assertEqual(len(mf), layout.MANIFEST_SIZE)
        self.assertEqual(mf[:8], b"A7R3EXT\x00")
        self.assertEqual(hashlib.sha256(mf[:128]).digest(), mf[128:160])
        m = layout.decode_manifest(mf)
        self.assertEqual((m["slot"], m["seq"], m["plugin_size"], m["fl4_size"]), ("A", 7, len(p), len(f)))
        self.assertEqual(m["plugin_sha256"], hashlib.sha256(p).digest())
        self.assertEqual(m["fl4_sha256"], hashlib.sha256(f).digest())

    def test_state_roundtrip_and_self_digest(self):
        digest = hashlib.sha256(b"manifest").digest()
        raw = layout.build_state("TRYING", "B", 9, digest)
        self.assertEqual(len(raw), layout.STATE_SIZE)
        st = layout.decode_state(raw)
        self.assertEqual((st["state"], st["slot"], st["seq"]), ("TRYING", "B", 9))
        self.assertEqual(st["manifest_digest"], digest)
        self.assertEqual(hashlib.sha256(raw[:64]).digest(), raw[64:96])
        self.assertEqual(layout.build_state("OK", "A", 1, digest)[12], layout.STATE_OK)

    def test_decode_rejects_corruption(self):
        mf = bytearray(layout.build_manifest("A", 1, fake_plugin(), fake_fl4()))
        mf[128] ^= 1
        with self.assertRaises(ValueError):
            layout.decode_manifest(bytes(mf))
        st = bytearray(layout.build_state("OK", "A", 1, b"\x11" * 32))
        st[64] ^= 1
        with self.assertRaises(ValueError):
            layout.decode_state(bytes(st))

    def test_write_slot_writes_manifest_last(self):
        d = new_tempdir("layout_")
        self.addCleanup(shutil.rmtree, d, True)
        layout.write_slot(d, "B", 2, fake_plugin(), fake_fl4())
        self.assertEqual(sorted(x.name for x in d.iterdir()),
                         sorted([layout.PLUGIN_NAMES[1], layout.FL4_NAMES[1], layout.MANIFEST_NAMES[1]]))
        self.assertEqual(layout.read_manifest(d, "B")["seq"], 2)
        self.assertIsNone(layout.read_state(d))

    def test_offline_cli_show_is_read_only(self):
        d = new_tempdir("layout_")
        self.addCleanup(shutil.rmtree, d, True)
        layout.write_slot(d, "A", 3, fake_plugin(), fake_fl4())
        before = _snapshot(d)
        p = subprocess.run([sys.executable, "-B", str(PERSIST / "persist_sd_layout.py"),
                            "show", "--sd", str(d)], capture_output=True, text=True, timeout=60)
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn("slot A: seq=3", p.stdout)
        self.assertIn("state: (none => clean)", p.stdout)
        self.assertEqual(_snapshot(d), before)


class LayoutToolProtectionTests(unittest.TestCase):
    """P1: offline install/recover tool safety (no simulator needed)."""

    def setUp(self):
        self._td = new_tempdir("tool_")
        self.addCleanup(shutil.rmtree, str(self._td), True)
        self.sd = self._td / "sd"
        self.sd.mkdir()
        self.plugin = fake_plugin(b"tool-a")
        self.fl4 = fake_fl4(b"tool-a")
        self.plugin2 = fake_plugin(b"tool-b")
        self.fl4_2 = fake_fl4(b"tool-b")
        inp = self._td / "inputs"
        inp.mkdir()
        self.in_plugin = inp / "plugin.so"
        self.in_fl4 = inp / "fl4.ko"
        self.in_plugin.write_bytes(self.plugin2)
        self.in_fl4.write_bytes(self.fl4_2)

    def cli(self, *args):
        p = subprocess.run([sys.executable, "-B", str(PERSIST / "persist_sd_layout.py")]
                           + [str(a) for a in args],
                           capture_output=True, text=True, timeout=60)
        return p

    def install_args(self, slot, seq, *extra):
        return ["install", "--sd", str(self.sd), "--slot", slot, "--seq", seq,
                "--plugin", str(self.in_plugin), "--fl4", str(self.in_fl4)] + list(extra)

    def digest_of(self, slot):
        return layout.decode_manifest((self.sd / layout.MANIFEST_NAMES[layout._slot_id(slot)]).read_bytes())["digest"]

    def test_write_slot_refuses_overwrite_until_force(self):
        layout.write_slot(self.sd, "A", 1, self.plugin, self.fl4)
        before = _snapshot(self.sd)
        with self.assertRaises(layout.LayoutError):
            layout.write_slot(self.sd, "A", 2, self.plugin2, self.fl4_2)
        self.assertEqual(_snapshot(self.sd), before)
        mf = layout.write_slot(self.sd, "A", 2, self.plugin2, self.fl4_2, force=True)
        self.assertEqual(layout.decode_manifest(mf)["seq"], 2)
        self.assertEqual(_snapshot(self.sd)[layout.PLUGIN_NAMES[0]], self.plugin2)

    def test_write_slot_rejects_non_increasing_seq_without_partial_files(self):
        layout.write_slot(self.sd, "A", 5, self.plugin, self.fl4)
        before = _snapshot(self.sd)
        for seq in (5, 4, 0):
            with self.subTest(seq=seq):
                with self.assertRaises(layout.LayoutError):
                    layout.write_slot(self.sd, "B", seq, self.plugin2, self.fl4_2)
                self.assertEqual(_snapshot(self.sd), before)
                self.assertFalse((self.sd / layout.MANIFEST_NAMES[1]).exists())
        layout.write_slot(self.sd, "B", 6, self.plugin2, self.fl4_2)
        self.assertEqual(layout.read_manifest(self.sd, "B")["seq"], 6)

    def test_install_cli_protects_good_slot_even_under_trying_state(self):
        m = layout.write_slot(self.sd, "A", 1, self.plugin, self.fl4)
        layout.write_state(self.sd, "OK", "A", 1, layout.decode_manifest(m)["digest"])
        before_a = _snapshot(self.sd)
        p = self.cli(*self.install_args("A", 2))
        self.assertNotEqual(p.returncode, 0)
        self.assertEqual(_snapshot(self.sd), before_a)
        p = self.cli(*self.install_args("B", 2))
        self.assertEqual(p.returncode, 0, p.stderr)
        mb = layout.read_manifest(self.sd, "B")
        layout.write_state(self.sd, "TRYING", "B", 2, mb["digest"])
        before_a = _snapshot(self.sd)
        # Old good A must not be overwritten while the state is TRYING.
        p = self.cli(*self.install_args("A", 3))
        self.assertNotEqual(p.returncode, 0)
        self.assertEqual(_snapshot(self.sd), before_a)
        # Explicit --force may replace it, but seq must still increase.
        p = self.cli(*self.install_args("A", 3, "--force"))
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(layout.read_manifest(self.sd, "A")["seq"], 3)
        before = _snapshot(self.sd)
        p = self.cli(*self.install_args("A", 3, "--force"))
        self.assertNotEqual(p.returncode, 0)
        self.assertEqual(_snapshot(self.sd), before)

    def test_install_cli_rejects_non_increasing_seq_for_new_slot(self):
        layout.write_slot(self.sd, "A", 5, self.plugin, self.fl4)
        before = _snapshot(self.sd)
        for seq in (5, 4):
            with self.subTest(seq=seq):
                p = self.cli(*self.install_args("B", seq))
                self.assertNotEqual(p.returncode, 0)
                self.assertEqual(_snapshot(self.sd), before)
                self.assertFalse((self.sd / layout.MANIFEST_NAMES[1]).exists())
        p = self.cli(*self.install_args("B", 6))
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(layout.read_manifest(self.sd, "B")["seq"], 6)

    def test_recover_refuses_ok_state_without_force(self):
        mf = layout.write_slot(self.sd, "A", 1, self.plugin, self.fl4)
        layout.write_state(self.sd, "OK", "A", 1, layout.decode_manifest(mf)["digest"])
        before = _snapshot(self.sd)
        with self.assertRaises(layout.LayoutError):
            layout.recover_state(self.sd)
        self.assertEqual(_snapshot(self.sd), before)
        p = self.cli("recover", "--sd", self.sd)
        self.assertNotEqual(p.returncode, 0)
        self.assertEqual(_snapshot(self.sd), before)
        msg = layout.recover_state(self.sd, force=True)
        self.assertIn("forced", msg)
        self.assertIsNone(layout.read_state(self.sd))

    def test_recover_refuses_to_rearm_same_trying_version(self):
        ma = layout.decode_manifest(layout.write_slot(self.sd, "A", 1, self.plugin, self.fl4))
        layout.write_state(self.sd, "OK", "A", 1, ma["digest"])
        mb = layout.decode_manifest(layout.write_slot(self.sd, "B", 2, self.plugin2, self.fl4_2))
        layout.write_state(self.sd, "TRYING", "B", 2, mb["digest"])
        before = _snapshot(self.sd)
        with self.assertRaises(layout.LayoutError):
            layout.recover_state(self.sd)
        self.assertEqual(_snapshot(self.sd), before)
        p = self.cli("recover", "--sd", self.sd)
        self.assertNotEqual(p.returncode, 0)
        self.assertEqual(_snapshot(self.sd), before)
        # Once the bad slot no longer validates, recovery is allowed and the
        # fixed clean-boot winner is the old good slot A.
        for name in (layout.MANIFEST_NAMES[1], layout.PLUGIN_NAMES[1], layout.FL4_NAMES[1]):
            (self.sd / name).unlink()
        msg = layout.recover_state(self.sd)
        self.assertIn("slot A", msg)
        self.assertIsNone(layout.read_state(self.sd))
        self.assertEqual(layout.pick_clean_slot(self.sd), 0)

    def test_recover_invalid_state_requires_force(self):
        layout._write_bytes(self.sd / layout.STATE_NAME, b"\x00" * layout.STATE_SIZE)
        before = _snapshot(self.sd)
        with self.assertRaises(layout.LayoutError):
            layout.recover_state(self.sd)
        self.assertEqual(_snapshot(self.sd), before)
        msg = layout.recover_state(self.sd, force=True)
        self.assertIn("forced", msg)
        self.assertIsNone(layout.read_state(self.sd))


class BootTests(SimCase):
    def test_clean_boot_valid_slot_loads_once_then_ok(self):
        m = self.install("A", 1)
        p = self.boot()
        self.assert_boot_ok(p)
        self.assertEqual(_results(p), ["OK"])
        self.assertEqual(_calls(p), ["CALL load_fl4 len=1024", "CALL dlopen len=4096",
                                      "CALL health_check"])
        self.assertIn("WAIT grace_ms=%d" % TEST_GRACE_MS, p.stdout)
        ev = _events(p)
        self.assertIn("STATE_CLEAN", ev)
        self.assertIn("STATE_TRYING_VERIFIED", ev)
        self.assertIn("GRACE_BEGIN", ev)
        self.assertIn("GRACE_END", ev)
        self.assertIn("HEALTH_CHECK", ev)
        self.assertIn("HEALTH_OK", ev)
        self.assertIn("STATE_OK_VERIFIED", ev)
        self.assertLess(ev.index("STATE_TRYING_VERIFIED"), ev.index("GRACE_BEGIN"))
        self.assertLess(ev.index("GRACE_END"), ev.index("HEALTH_CHECK"))
        self.assertLess(ev.index("HEALTH_OK"), ev.index("STATE_OK_VERIFIED"))
        st = layout.read_state(self.sd)
        self.assertEqual((st["state"], st["slot"], st["seq"]), ("OK", "A", 1))
        self.assertEqual(st["manifest_digest"], m["digest"])

    def test_no_attempt_twice_in_same_boot(self):
        self.install("A", 1)
        p = self.boot("--twice")
        self.assertEqual(p.returncode, 0)
        self.assertEqual([ln.split(" ", 1)[1] for ln in _lines(p, "RESULT")],
                         ["OK", "NOOP_ALREADY_ATTEMPTED"])
        self.assertEqual(_counts(p), (1, 1))
        self.assertEqual(p.stdout.count("CALL load_fl4"), 1)
        self.assertEqual(p.stdout.count("CALL dlopen"), 1)

    def test_next_fresh_boot_reloads_same_slot_once(self):
        self.install("A", 1)
        self.assert_boot_ok(self.boot())
        p = self.boot()
        self.assert_boot_ok(p)
        self.assertEqual(_counts(p), (1, 1))
        self.assertIn("STATE_OK", _events(p))

    # -- P1: int grace/health, real wait, atomic claim, drive gate -----------
    def test_health_failure_after_grace_does_not_write_ok(self):
        self.install("A", 1)
        p = self.boot("--health-fail")
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual(_results(p), ["FAIL_HEALTH"])
        self.assertEqual(_calls(p), ["CALL load_fl4 len=1024", "CALL dlopen len=4096",
                                      "CALL health_check"])
        ev = _events(p)
        self.assertLess(ev.index("GRACE_END"), ev.index("HEALTH_CHECK"))
        self.assertIn("HEALTH_FAIL", ev)
        self.assertNotIn("HEALTH_OK", ev)
        self.assertNotIn("STATE_OK_VERIFIED", ev)
        st = layout.read_state(self.sd)
        self.assertEqual((st["state"], st["slot"], st["seq"]), ("TRYING", "A", 1))
        before = _snapshot(self.sd)
        p2 = self.boot()
        self.assertEqual(_results(p2), ["REFUSE_STATE_TRYING"])
        self.assertEqual(_calls(p2), [])
        self.assertEqual(_snapshot(self.sd), before)

    def test_grace_wait_failure_does_not_run_health_or_write_ok(self):
        self.install("A", 1)
        p = self.boot("--grace-fail")
        self.assertEqual(_results(p), ["FAIL_GRACE"])
        ev = _events(p)
        self.assertIn("GRACE_BEGIN", ev)
        self.assertIn("GRACE_FAIL", ev)
        self.assertNotIn("GRACE_END", ev)
        self.assertNotIn("HEALTH_CHECK", ev)
        self.assertNotIn("STATE_OK_VERIFIED", ev)
        self.assertNotIn("CALL health_check", p.stdout)
        self.assertEqual(layout.read_state(self.sd)["state"], "TRYING")
        self.assertEqual(_results(self.boot()), ["REFUSE_STATE_TRYING"])

    def test_grace_wait_is_real_and_ok_comes_only_after_it(self):
        self.install("A", 1)
        gms = 60
        t0 = time.monotonic()
        p = self.boot("--grace-ms", str(gms), grace_ms=None)
        wall = time.monotonic() - t0
        self.assert_boot_ok(p)
        self.assertIn("WAIT grace_ms=60", p.stdout)
        start = int(next(ln.split("=", 1)[1] for ln in p.stdout.splitlines()
                         if ln.startswith("GRACE_START_US=")))
        end = int(next(ln.split("=", 1)[1] for ln in p.stdout.splitlines()
                       if ln.startswith("GRACE_END_US=")))
        self.assertGreaterEqual(end - start, gms * 1000)
        self.assertGreaterEqual(wall, gms / 1000.0)
        lines = p.stdout.splitlines()
        i_end = next(i for i, ln in enumerate(lines) if ln.startswith("GRACE_END_US="))
        i_health = lines.index("EVENT HEALTH_CHECK")
        i_ok = lines.index("EVENT STATE_OK_VERIFIED")
        self.assertLess(i_end, i_health)
        self.assertLess(i_health, i_ok)

    def test_default_grace_remains_30000(self):
        self.install("A", 1)
        # Crash at grace start so the default value is observed without waiting 30 s.
        p = self.boot("--crash-before-ok", grace_ms=None)
        self.assertEqual(p.returncode, 97, p.stdout + p.stderr)
        self.assertIn("WAIT grace_ms=30000", p.stdout)
        self.assertEqual(layout.read_state(self.sd)["state"], "TRYING")

    def test_concurrent_calls_admit_exactly_one(self):
        self.install("A", 1)
        for _ in range(2):
            p = self.boot("--race")
            self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
            res = [ln.split(" ", 1)[1] for ln in _lines(p, "RACE_RESULT")]
            self.assertEqual(sorted(res), ["NOOP_ALREADY_ATTEMPTED", "OK"])
            self.assertEqual(_counts(p), (1, 1))
            self.assertEqual(layout.read_state(self.sd)["state"], "OK")

    def test_entry_claim_consumed_even_by_a_noop_call(self):
        # First call is a no-op (no SD); the atomic entry claim is consumed, so
        # a second call in the same boot must not load even if SD "appears".
        self.install("A", 1)
        p = self.boot("--no-sd", "--twice")
        self.assertEqual([ln.split(" ", 1)[1] for ln in _lines(p, "RESULT")],
                         ["NOOP_NO_SD", "NOOP_ALREADY_ATTEMPTED"])
        self.assertEqual(_counts(p), (0, 0))
        self.assertEqual(layout.read_state(self.sd), None)

    def test_long_disable_marker_is_noop_regardless_of_length(self):
        self.install("A", 1)
        layout.write_disable(self.sd, b"X" * 5000)      # far beyond every fixed buffer
        before = _snapshot(self.sd)
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_DISABLED"])
        self.assertEqual(_calls(p), [])
        self.assertEqual(_events(p), ["DISABLED"])
        self.assertEqual(_snapshot(self.sd), before)
        self.assertFalse((self.sd / layout.STATE_NAME).exists())

    def test_long_disable_marker_keeps_existing_state_untouched(self):
        self.install_ok_a()
        layout.write_disable(self.sd, b"Y" * 4096)
        before = _snapshot(self.sd)
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_DISABLED"])
        self.assertEqual(_calls(p), [])
        self.assertEqual(_snapshot(self.sd), before)
        self.assertEqual(layout.read_state(self.sd)["state"], "OK")

    def test_disabled_is_full_noop_even_with_valid_slot_and_ok_state(self):
        self.install("A", 1)
        self.assert_boot_ok(self.boot())
        layout.write_disable(self.sd, b"user pulled the safety valve\n")
        before = _snapshot(self.sd)
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_DISABLED"])
        self.assertEqual(_calls(p), [])
        self.assertEqual(_counts(p), (0, 0))
        self.assertEqual(_events(p), ["DISABLED"])
        self.assertEqual(_snapshot(self.sd), before)

    def test_disabled_wins_before_trying_state_and_does_not_clear_it(self):
        self.install("A", 1)
        layout.write_state(self.sd, "TRYING", "A", 1, layout.read_manifest(self.sd, "A")["digest"])
        layout.write_disable(self.sd)
        before = _snapshot(self.sd)
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_DISABLED"])
        self.assertEqual(_calls(p), [])
        self.assertEqual(_snapshot(self.sd), before)

    def test_no_sd_is_noop_and_writes_nothing(self):
        self.install("A", 1)
        before = _snapshot(self.sd)
        p = self.boot("--no-sd")
        self.assertEqual(_results(p), ["NOOP_NO_SD"])
        self.assertEqual(_calls(p), [])
        self.assertEqual(_snapshot(self.sd), before)

    def test_missing_marker_manifest_is_noop_without_state_write(self):
        # No slot files at all: nothing to load, no STATE.BIN is created.
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"])
        self.assertEqual(_calls(p), [])
        self.assertIn("NO_VALID_MANIFEST", _events(p))
        self.assertFalse((self.sd / layout.STATE_NAME).exists())

    def test_truncated_manifest_is_rejected(self):
        self.install("A", 1)
        path = self.sd / layout.MANIFEST_NAMES[0]
        path.write_bytes(path.read_bytes()[:100])
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"])
        self.assertEqual(_calls(p), [])
        self.assertIn("MANIFEST_A_INVALID", _events(p))
        self.assertFalse((self.sd / layout.STATE_NAME).exists())

    def test_manifest_self_digest_flip_is_rejected(self):
        self.install("A", 1)
        path = self.sd / layout.MANIFEST_NAMES[0]
        b = bytearray(path.read_bytes())
        b[159] ^= 0x80
        path.write_bytes(bytes(b))
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"])
        self.assertEqual(_calls(p), [])
        self.assertIn("MANIFEST_A_INVALID", _events(p))

    def test_manifest_with_wrong_loader_abi_or_fl4_abi_is_rejected(self):
        for kw in ({"loader_abi": 2}, {"fl4_abi": 2}, {"flags": 1}, {"seq": 0}):
            with self.subTest(kw=kw):
                self.setUp()
                plugin, fl4 = fake_plugin(b"abi"), fake_fl4(b"abi")
                kw = dict(kw)
                seq = kw.pop("seq", 1)
                mf = layout.build_manifest("A", seq, plugin, fl4, **kw)
                layout._write_bytes(self.sd / layout.PLUGIN_NAMES[0], plugin)
                layout._write_bytes(self.sd / layout.FL4_NAMES[0], fl4)
                layout._write_bytes(self.sd / layout.MANIFEST_NAMES[0], mf)
                p = self.boot()
                self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"])
                self.assertEqual(_calls(p), [])
                self.assertIn("MANIFEST_A_INVALID", _events(p))

    def test_manifest_written_into_wrong_slot_is_rejected(self):
        plugin, fl4 = fake_plugin(b"wrongslot"), fake_fl4(b"wrongslot")
        mf = layout.build_manifest("B", 1, plugin, fl4)
        layout._write_bytes(self.sd / layout.PLUGIN_NAMES[0], plugin)
        layout._write_bytes(self.sd / layout.FL4_NAMES[0], fl4)
        layout._write_bytes(self.sd / layout.MANIFEST_NAMES[0], mf)
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"])
        self.assertEqual(_calls(p), [])

    def test_bad_plugin_hash_is_rejected(self):
        self.install("A", 1)
        path = self.sd / layout.PLUGIN_NAMES[0]
        b = bytearray(path.read_bytes())
        b[-1] ^= 1
        path.write_bytes(bytes(b))
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"])
        self.assertEqual(_calls(p), [])
        self.assertIn("CANDIDATE_BAD_PAYLOAD", _events(p))
        self.assertFalse((self.sd / layout.STATE_NAME).exists())

    def test_bad_fl4_hash_is_rejected(self):
        self.install("A", 1)
        path = self.sd / layout.FL4_NAMES[0]
        b = bytearray(path.read_bytes())
        b[-1] ^= 1
        path.write_bytes(bytes(b))
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"])
        self.assertEqual(_calls(p), [])
        self.assertIn("CANDIDATE_BAD_PAYLOAD", _events(p))

    def test_truncated_and_oversized_plugin_are_rejected(self):
        for new in (self.plugin[:2000], self.plugin + b"x"):
            with self.subTest(extra=len(new) - len(self.plugin)):
                self.setUp()
                self.install("A", 1)
                (self.sd / layout.PLUGIN_NAMES[0]).write_bytes(new)
                p = self.boot()
                self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"])
                self.assertEqual(_calls(p), [])
                self.assertIn("CANDIDATE_BAD_PAYLOAD", _events(p))

    def test_non_dyn_plugin_with_valid_hash_is_rejected(self):
        bad = bytearray(fake_plugin(b"etexec"))
        struct.pack_into("<H", bad, 16, 2)       # ET_EXEC instead of ET_DYN
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"])
        self.assertEqual(_calls(p), [])
        # build a valid manifest over the bad bytes so only the ELF check can fail
        self.setUp()
        self.install("A", 1, plugin=bytes(bad))
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"])
        self.assertEqual(_calls(p), [])
        self.assertIn("CANDIDATE_BAD_PAYLOAD", _events(p))

    def test_elf_program_header_table_bounds_are_enforced(self):
        # Each case keeps size/SHA valid (manifest is rebuilt over the bytes),
        # so only the ELF structural bounds can reject it.
        variants = [
            ("phoff_huge", 28, "<I", 0xFFFFFFF0),
            ("phoff_past_end", 28, "<I", 4096 - 8),
            ("phnum_zero", 44, "<H", 0),
            ("phnum_too_big", 44, "<H", 0xFFFF),
            ("phentsize_bad", 42, "<H", 16),
        ]
        for name, off, fmt, value in variants:
            with self.subTest(name=name):
                self.setUp()
                bad = bytearray(fake_plugin(b"phdr-" + name.encode()))
                struct.pack_into(fmt, bad, off, value)
                self.install("A", 1, plugin=bytes(bad))
                p = self.boot()
                self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"], name)
                self.assertEqual(_calls(p), [], name)
                self.assertIn("CANDIDATE_BAD_PAYLOAD", _events(p), name)

    def test_fl4_program_header_bounds_are_enforced(self):
        self.setUp()
        bad = bytearray(fake_fl4(b"fl4-phdr"))
        struct.pack_into("<H", bad, 44, 0xFFFF)       # e_phnum huge
        self.install("A", 1, fl4=bytes(bad))
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"])
        self.assertEqual(_calls(p), [])
        self.assertIn("CANDIDATE_BAD_PAYLOAD", _events(p))

    def test_fl4_without_expected_vermagic_is_rejected(self):
        bad = bytearray(fake_fl4(b"novermagic"))
        bad[64:64 + len(VERMAGIC)] = b"\x00" * len(VERMAGIC)
        self.setUp()
        self.install("A", 1, fl4=bytes(bad))
        p = self.boot()
        self.assertEqual(_results(p), ["NOOP_NO_VALID_SLOT"])
        self.assertEqual(_calls(p), [])

    def test_sha256_matches_hashlib(self):
        d = self._td
        for name, data in (("empty", b""), ("abc", b"abc"), ("million_a", b"a" * 1000000)):
            f = d / name
            f.write_bytes(data)
            p = subprocess.run([self.exe, "--sha256", str(f)], capture_output=True, text=True, timeout=60)
            self.assertEqual(p.returncode, 0, p.stderr)
            self.assertEqual(p.stdout.strip(), hashlib.sha256(data).hexdigest())

    def _gate(self, dev, fs):
        p = subprocess.run([self.exe, "--gate", dev, str(fs)], capture_output=True,
                           text=True, timeout=30)
        self.assertEqual(p.returncode, 0, p.stderr)
        return dict(ln.split(" ", 1) for ln in p.stdout.splitlines())

    def test_drive_name_whitelist_is_strict(self):
        allow = ["/dev/mmcblk0p1", "/dev/mmcblk0", "/dev/mmc0"]
        deny = ["/dev/nflasha10", "/dev/nflashb0", "/dev/nflash", "/dev/sda1",
                "/dev/mmc", "/dev/mmc/", "/dev/mmcblk0/../x", "/dev/mmcblk0\\..\\x",
                "/dev/mmcblk0p1.", "/dev/mmcblk0p1 ", "/dev/mmc:1", ""]
        for dev in allow:
            with self.subTest(dev=dev):
                out = self._gate(dev, 0)
                self.assertEqual(out.get("NAME"), "ALLOW", dev)
                # No confirmed FAT fs_type in this tree => GATE stays fail-closed.
                self.assertEqual(out.get("GATE"), "DENY", dev)
        for dev in deny:
            with self.subTest(dev=dev):
                out = self._gate(dev, 0)
                self.assertEqual(out.get("NAME"), "DENY", dev)
                self.assertEqual(out.get("GATE"), "DENY", dev)

    def test_drive_gate_fs_type_is_positive_whitelist_fail_closed(self):
        # 0x10 is TNTFS.  No positive FA T value is confirmed by current
        # code/docs, so the sentinel must deny every 8-bit fs_type until a
        # real value is filled in (TODO in persist_format.h).
        for fs in ("0", "1", "2", "15", "16", "17", "255", "256"):
            with self.subTest(fs=fs):
                out = self._gate("/dev/mmcblk0p1", fs)
                self.assertEqual(out.get("NAME"), "ALLOW")
                self.assertEqual(out.get("GATE"), "DENY")

    def test_policy_calls_drive_gate_before_any_read_and_denies(self):
        self.install("A", 1)
        cases = [
            ["--drive-denied"],
            ["--drive-name", "/dev/nflasha10", "--drive-fs", "0"],
            ["--drive-name", "/dev/mmcblk0/../x", "--drive-fs", "0"],
            ["--drive-name", "/dev/mmcblk0p1", "--drive-fs", "16"],   # TNTFS
            ["--drive-name", "/dev/mmcblk0p1", "--drive-fs", "0"],    # FAT unconfirmed
        ]
        for extra in cases:
            with self.subTest(extra=extra):
                before = _snapshot(self.sd)
                p = self.boot(*extra)
                self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
                self.assertEqual(_results(p), ["NOOP_DRIVE_DENIED"])
                self.assertEqual(_calls(p), [])
                self.assertEqual(_events(p), ["DRIVE_DENIED"])
                self.assertEqual(_snapshot(self.sd), before)

    # -- crash-loop breaker -------------------------------------------------
    def test_crash_before_ok_leaves_trying_and_next_boot_refuses(self):
        self.install("A", 1)
        m = layout.read_manifest(self.sd, "A")
        p = self.boot("--crash-before-ok")
        self.assertEqual(p.returncode, 97, p.stdout + p.stderr)
        self.assertIn("CALL load_fl4", p.stdout)
        self.assertIn("CALL dlopen", p.stdout)
        self.assertIn("WAIT grace_ms=%d" % TEST_GRACE_MS, p.stdout)
        self.assertNotIn("EVENT HEALTH_CHECK", p.stdout)
        self.assertNotIn("EVENT STATE_OK_VERIFIED", p.stdout)
        st = layout.read_state(self.sd)
        self.assertEqual((st["state"], st["slot"], st["seq"]), ("TRYING", "A", 1))
        self.assertEqual(st["manifest_digest"], m["digest"])
        before = _snapshot(self.sd)
        p = self.boot()
        self.assertEqual(p.returncode, 0)
        self.assertEqual(_results(p), ["REFUSE_STATE_TRYING"])
        self.assertEqual(_calls(p), [])
        self.assertEqual(_counts(p), (0, 0))
        self.assertIn("STATE_TRYING_REFUSE", _events(p))
        self.assertNotIn("STATE_TRYING_VERIFIED", _events(p))
        self.assertEqual(_snapshot(self.sd), before)     # state was not rewritten
        # and again: refusal is sticky until the user removes/changes state
        self.assertEqual(_results(self.boot()), ["REFUSE_STATE_TRYING"])

    def test_crash_during_fl4_leaves_trying_and_never_dlopens(self):
        self.install("A", 1)
        p = self.boot("--crash-in-fl4")
        self.assertEqual(p.returncode, 96, p.stdout + p.stderr)
        self.assertIn("CALL load_fl4", p.stdout)
        self.assertNotIn("CALL dlopen", p.stdout)
        self.assertEqual(layout.read_state(self.sd)["state"], "TRYING")
        p2 = self.boot()
        self.assertEqual(_results(p2), ["REFUSE_STATE_TRYING"])
        self.assertEqual(_calls(p2), [])

    def test_fl4_failure_blocks_dlopen_and_locks_next_boot(self):
        self.install("A", 1)
        p = self.boot("--fl4-fail")
        self.assertEqual(_results(p), ["FAIL_FL4"])
        self.assertEqual(_calls(p), ["CALL load_fl4 len=1024"])
        self.assertEqual(layout.read_state(self.sd)["state"], "TRYING")
        p2 = self.boot()
        self.assertEqual(_results(p2), ["REFUSE_STATE_TRYING"])
        self.assertEqual(_calls(p2), [])

    def test_dlopen_failure_locks_next_boot_and_no_second_attempt_same_boot(self):
        self.install("A", 1)
        p = self.boot("--dlopen-fail", "--twice")
        self.assertEqual([ln.split(" ", 1)[1] for ln in _lines(p, "RESULT")],
                         ["FAIL_DLOPEN", "NOOP_ALREADY_ATTEMPTED"])
        self.assertEqual(_counts(p), (1, 1))
        self.assertEqual(layout.read_state(self.sd)["state"], "TRYING")
        p2 = self.boot()
        self.assertEqual(_results(p2), ["REFUSE_STATE_TRYING"])
        self.assertEqual(_calls(p2), [])

    def test_trying_refuses_even_when_an_older_ok_slot_is_present(self):
        self.install_ok_a()                      # good A, state OK
        # a newer B is tried and crashes inside grace
        self.plugin_b = fake_plugin(b"plugin-b")
        self.fl4_b = fake_fl4(b"fl4-b")
        self.install("B", 2, plugin=self.plugin_b, fl4=self.fl4_b)
        p = self.boot("--crash-before-ok")
        self.assertEqual(p.returncode, 97, p.stdout + p.stderr)
        self.assertIn("CALL dlopen len=4096", p.stdout)
        st = layout.read_state(self.sd)
        self.assertEqual((st["state"], st["slot"], st["seq"]), ("TRYING", "B", 2))
        # good A is still intact, but TRYING is an unconditional refusal: no fallback.
        self.assertIsNotNone(layout.read_manifest(self.sd, "A"))
        before = _snapshot(self.sd)
        p2 = self.boot()
        self.assertEqual(_results(p2), ["REFUSE_STATE_TRYING"])
        self.assertEqual(_calls(p2), [])
        self.assertEqual(_snapshot(self.sd), before)

    def test_corrupt_state_refuses_without_loading_or_writing(self):
        self.install("A", 1)
        layout._write_bytes(self.sd / layout.STATE_NAME, b"\x00" * layout.STATE_SIZE)
        before = _snapshot(self.sd)
        p = self.boot()
        self.assertEqual(_results(p), ["REFUSE_STATE_INVALID"])
        self.assertEqual(_calls(p), [])
        self.assertEqual(_snapshot(self.sd), before)
        # corrupt the self-digest of an otherwise valid OK record
        st = bytearray(layout.build_state("OK", "A", 1, layout.read_manifest(self.sd, "A")["digest"]))
        st[95] ^= 1
        layout._write_bytes(self.sd / layout.STATE_NAME, bytes(st))
        p2 = self.boot()
        self.assertEqual(_results(p2), ["REFUSE_STATE_INVALID"])
        self.assertEqual(_calls(p2), [])

    def test_disable_added_during_grace_prevents_ok(self):
        self.install("A", 1)
        p = self.boot("--disable-during-grace")
        self.assertEqual(_results(p), ["REFUSE_GATE_CHANGED"])
        self.assertEqual(layout.read_state(self.sd)["state"], "TRYING")
        self.assertTrue((self.sd / layout.DISABLE_NAME).exists())
        self.assertEqual(_results(self.boot()), ["NOOP_DISABLED"])
        layout.clear_disable(self.sd)
        self.assertEqual(_results(self.boot()), ["REFUSE_STATE_TRYING"])

    # -- A/B updates and good-slot preference ------------------------------
    def test_good_ok_then_next_new_version_loads(self):
        self.install_ok_a()
        self.plugin_b = fake_plugin(b"plugin-b")
        self.fl4_b = fake_fl4(b"fl4-b")
        mb = self.install("B", 2, plugin=self.plugin_b, fl4=self.fl4_b)
        p = self.boot()
        self.assert_boot_ok(p)
        self.assertEqual(_calls(p), ["CALL load_fl4 len=1024", "CALL dlopen len=4096",
                                      "CALL health_check"])
        st = layout.read_state(self.sd)
        self.assertEqual((st["state"], st["slot"], st["seq"]), ("OK", "B", 2))
        self.assertEqual(st["manifest_digest"], mb["digest"])
        # now B is the good slot and is loaded again on the next fresh boot
        p2 = self.boot()
        self.assert_boot_ok(p2)
        self.assertEqual(layout.read_state(self.sd)["slot"], "B")

    def test_validation_failure_of_new_slot_keeps_loading_good_slot(self):
        ma = self.install_ok_a()
        self.plugin_b = fake_plugin(b"plugin-b")
        self.fl4_b = fake_fl4(b"fl4-b")
        self.install("B", 2, plugin=self.plugin_b, fl4=self.fl4_b)
        # corrupt B's payload; its manifest is still valid and seq is higher
        bpath = self.sd / layout.PLUGIN_NAMES[1]
        b = bytearray(bpath.read_bytes())
        b[-1] ^= 0xFF
        bpath.write_bytes(bytes(b))
        before_b_mf = (self.sd / layout.MANIFEST_NAMES[1]).read_bytes()
        p = self.boot()
        self.assert_boot_ok(p)
        ev = _events(p)
        self.assertIn("CANDIDATE_BAD_PAYLOAD", ev)
        # fallback loaded A only; state stays a valid OK for A, B was not cleared
        st = layout.read_state(self.sd)
        self.assertEqual((st["state"], st["slot"], st["seq"]), ("OK", "A", 1))
        self.assertEqual(st["manifest_digest"], ma["digest"])
        self.assertEqual((self.sd / layout.MANIFEST_NAMES[1]).read_bytes(), before_b_mf)
        self.assertEqual(_counts(p), (1, 1))

    def test_bad_manifest_newer_slot_falls_back_to_good_slot(self):
        self.install_ok_a()
        self.install("B", 5, plugin=fake_plugin(b"plugin-b"), fl4=fake_fl4(b"fl4-b"))
        (self.sd / layout.MANIFEST_NAMES[1]).write_bytes(b"not a manifest")
        p = self.boot()
        self.assert_boot_ok(p)
        self.assertEqual(layout.read_state(self.sd)["slot"], "A")
        self.assertIn("MANIFEST_B_INVALID", _events(p))

    def test_clean_boot_picks_highest_valid_sequence(self):
        self.install("A", 1)
        mb = self.install("B", 2, plugin=fake_plugin(b"plugin-b"), fl4=fake_fl4(b"fl4-b"))
        p = self.boot()
        self.assert_boot_ok(p)
        st = layout.read_state(self.sd)
        self.assertEqual((st["slot"], st["seq"]), ("B", 2))
        self.assertEqual(st["manifest_digest"], mb["digest"])

    def test_clean_boot_tie_prefers_slot_a(self):
        self.install("A", 1)
        # Deliberate off-tool fixture: equal seq cannot be produced by install.
        self.install_raw("B", 1, plugin=fake_plugin(b"plugin-b"), fl4=fake_fl4(b"fl4-b"))
        p = self.boot()
        self.assert_boot_ok(p)
        self.assertEqual(layout.read_state(self.sd)["slot"], "A")

    def test_equal_sequence_keeps_good_slot_even_if_other_valid(self):
        self.install_ok_a()
        self.install_raw("B", 1, plugin=fake_plugin(b"plugin-b"), fl4=fake_fl4(b"fl4-b"))
        p = self.boot()
        self.assert_boot_ok(p)
        self.assertEqual(layout.read_state(self.sd)["slot"], "A")

    def test_user_recovery_refuses_to_rearm_trying_slot_then_recovers(self):
        self.install_ok_a()
        self.install("B", 2, plugin=fake_plugin(b"plugin-b"), fl4=fake_fl4(b"fl4-b"))
        self.assertEqual(self.boot("--crash-before-ok").returncode, 97)
        self.assertEqual(_results(self.boot()), ["REFUSE_STATE_TRYING"])
        # The recovery helper refuses to remove STATE.BIN while the exact
        # TRYING version is still the clean-boot winner.
        before = _snapshot(self.sd)
        with self.assertRaises(layout.LayoutError):
            layout.recover_state(self.sd)
        self.assertEqual(_snapshot(self.sd), before)
        # Explicit user recovery: remove the bad new slot, then remove
        # STATE.BIN; a clean boot now picks A (the loader itself never
        # deletes anything).
        for name in (layout.MANIFEST_NAMES[1], layout.PLUGIN_NAMES[1], layout.FL4_NAMES[1]):
            (self.sd / name).unlink()
        msg = layout.recover_state(self.sd)
        self.assertIn("slot A", msg)
        self.assertIsNone(layout.read_state(self.sd))
        p = self.boot()
        self.assert_boot_ok(p)
        self.assertEqual(layout.read_state(self.sd)["slot"], "A")


class PreloadArtifactTests(unittest.TestCase):
    """Compile-only checks for the freestanding ARM skeleton (never run it)."""

    @classmethod
    def setUpClass(cls):
        zig = _find_zig()
        if not zig:
            raise unittest.SkipTest("no zig compiler found")
        cls.dir = ROOT / "build" / "persist-loader"
        cls.dir.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ)
        env["ZIG_GLOBAL_CACHE_DIR"] = str(cls.dir / "zig-global")
        env["ZIG_LOCAL_CACHE_DIR"] = str(cls.dir / "zig-local")
        common = [zig, "cc", "-target", "arm-linux-gnueabi", "-mcpu=cortex_a9",
                  "-mfloat-abi=soft", "-shared", "-fPIC", "-nostdlib", "-ffreestanding",
                  "-fno-builtin", "-fno-stack-protector", "-fno-asynchronous-unwind-tables",
                  "-fno-unwind-tables", "-fvisibility=hidden", "-O2", "-Wall", "-Wextra",
                  "-Werror"]
        src = str(PERSIST / "preload" / "a7r3_persist_preload.c")
        cls.gate = cls.dir / "a7r3_persist_preload_gate_only.so"
        cls.worker = cls.dir / "a7r3_persist_preload_worker_skeleton.so"
        p1 = subprocess.run(common + ["-Wl,-z,defs", "-Wl,-soname,a7r3_persist_preload_gate_only.so",
                                      "-o", str(cls.gate), src],
                            capture_output=True, text=True, env=env, timeout=600)
        if p1.returncode != 0:
            raise AssertionError("gate-only preload compile failed:\n" + p1.stdout + p1.stderr)
        p2 = subprocess.run(common + ["-DA7R3P_PRELOAD_ENABLE_WORKER=1",
                                      "-Wl,-soname,a7r3_persist_preload_worker_skeleton.so",
                                      "-o", str(cls.worker), src],
                            capture_output=True, text=True, env=env, timeout=600)
        if p2.returncode != 0:
            raise AssertionError("worker skeleton compile failed:\n" + p2.stdout + p2.stderr)

    def test_both_artifacts_are_arm_elf32_shared_objects(self):
        for path in (self.gate, self.worker):
            d = path.read_bytes()
            self.assertEqual(d[:4], b"\x7fELF", path.name)
            self.assertEqual((d[4], d[5]), (1, 1), path.name)
            self.assertEqual(struct.unpack_from("<H", d, 16)[0], 3, "ET_DYN " + path.name)
            self.assertEqual(struct.unpack_from("<H", d, 18)[0], 40, "EM_ARM " + path.name)
            self.assertIn(b"/proc/self/comm", d, path.name)

    def test_gate_only_has_no_imports_needed_or_external_calls(self):
        d = self.gate.read_bytes()
        self.assertEqual(_elf_dyn_undefined(d), [],
                         "gate-only preload must not import any symbol")
        self.assertEqual(_elf_dt_needed(d), [],
                         "gate-only preload must not depend on a shared library")
        for token in (b"pthread_create", b"dlopen", b"init_module", b"dlsym",
                      b"/dev/", b"/dev/mmc", b"/dev/nflash", b"nflash",
                      b"STATE.BIN", b"A7R3EXT", b"/tmp", b"/etc", b"SLOT_A", b"a7r3_fl4"):
            self.assertNotIn(token, d, "unexpected high-risk token in gate-only build: %r" % token)

    def test_worker_skeleton_only_weak_import_is_pthread_create(self):
        d = self.worker.read_bytes()
        self.assertEqual(_elf_dyn_undefined(d), ["pthread_create"])
        self.assertEqual(_elf_dt_needed(d), [])
        for token in (b"dlopen", b"init_module", b"dlsym", b"/dev/", b"nflash",
                      b"STATE.BIN", b"A7R3EXT", b"/tmp", b"/etc", b"SLOT_A", b"a7r3_fl4"):
            self.assertNotIn(token, d, "worker skeleton must stay SD/dlopen-free: %r" % token)
        self.assertIn(b"pthread_create", d)

    def test_constructor_source_gates_on_comm_before_any_worker_start(self):
        src = (PERSIST / "preload" / "a7r3_persist_preload.c").read_text(encoding="utf-8")
        self.assertIn("#ifndef A7R3P_PRELOAD_ENABLE_WORKER\n#define A7R3P_PRELOAD_ENABLE_WORKER 0", src)
        i = src.index("static void a7r3p_preload_ctor(void)")
        body = src[i:]
        self.assertLess(body.index("if (!a7r3p_comm_is_im())"),
                        body.index("pthread_create"))
        self.assertNotIn("malloc(", src)
        self.assertNotIn("free(", src)
        self.assertNotIn("memcpy(", src)
        self.assertNotIn("strlen(", src)
        # Comments explain why R3's trigger is not used; check the code only.
        code = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
        for token in ("0x0088D898", "0x0088D8B8", "0x004371B9", "0x004371AD",
                      "viewUnified2", "CertificationLogo", "a7r3_loader_trigger"):
            self.assertNotIn(token, code, "R3 trigger hooks must not be copied: " + token)


if __name__ == "__main__":
    unittest.main()
