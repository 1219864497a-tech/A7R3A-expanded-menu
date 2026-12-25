"""Offline tests for the beginner one-click persistence orchestrator.

The SD planner/apply path uses only temporary directories and fake ELF payloads;
no test opens USB, a camera, or a real SD card.
"""
from __future__ import annotations

import hashlib
import importlib.util
import shutil
import struct
import sys
import tempfile
import unittest
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "persist"))
import persist_sd_layout as L  # noqa: E402

SPEC = importlib.util.spec_from_file_location(
    "oneclick_persist_a7r3a", ROOT / "host" / "oneclick_persist_a7r3a.py")
O = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(O)

VERMAGIC = L.FL4_VERMAGIC


def fake_plugin(seed: bytes = b"plugin", total: int = L.PLUGIN_MIN) -> bytes:
    b = bytearray(total)
    b[0:7] = b"\x7fELF\x01\x01\x01"
    struct.pack_into("<HHIIIIIHHHHHH", b, 16, 3, 40, 1, 0, 52, 0,
                     0x05000000, 52, 32, 1, 40, 0, 0)
    for i in range(52, total):
        b[i] = (i * 37 + seed[i % len(seed)]) & 0xFF
    return bytes(b)


def fake_fl4(seed: bytes = b"fl4", total: int = L.FL4_MIN) -> bytes:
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


class OneClickPersistOffline(unittest.TestCase):
    def setUp(self) -> None:
        # tempfile.mkdtemp gives a restrictive ACL under the Windows sandbox;
        # a plain mkdir below build/ inherits the writable parent ACL.
        base = ROOT / "build" / "tmp" / "oneclick-tests"
        base.mkdir(parents=True, exist_ok=True)
        self.root = base / ("run-" + uuid.uuid4().hex[:10])
        self.root.mkdir(parents=True, exist_ok=False)
        self.sd = self.root / "sd"
        self.pdir = self.sd / "A7R3EXT" / "PERSIST"
        self.plugin = fake_plugin(b"plugin-a")
        self.fl4 = fake_fl4(b"fl4-a")

    def tearDown(self) -> None:
        shutil.rmtree(self.root, ignore_errors=True)

    def test_fresh_sd_installs_slot_a_seq1_and_clears_disable(self) -> None:
        self.pdir.mkdir(parents=True)
        (self.pdir / L.DISABLE_NAME).write_bytes(b"")
        plan = O.assess_sd(self.pdir, self.plugin, self.fl4)
        self.assertEqual(plan["action"], "fresh")
        self.assertEqual((plan["slot"], plan["seq"]), ("A", 1))
        self.assertTrue(plan["clear_disable"])
        O.apply_sd_plan(self.pdir, plan, self.plugin, self.fl4)
        self.assertFalse((self.pdir / L.DISABLE_NAME).exists())
        valid = L.valid_slots(self.pdir)
        self.assertEqual(sorted(valid), [0])
        self.assertEqual(valid[0]["seq"], 1)
        self.assertFalse((self.pdir / L.STATE_NAME).exists())

    def test_same_payload_with_state_ok_is_ready_and_never_rewrites(self) -> None:
        plan = O.assess_sd(self.pdir, self.plugin, self.fl4)
        O.apply_sd_plan(self.pdir, plan, self.plugin, self.fl4)
        m = L.read_manifest(self.pdir, "A")
        L.write_state(self.pdir, "OK", "A", 1, m["digest"])
        before = {p.name: p.read_bytes() for p in self.pdir.iterdir()}
        plan2 = O.assess_sd(self.pdir, self.plugin, self.fl4)
        self.assertEqual(plan2["action"], "ready")
        O.apply_sd_plan(self.pdir, plan2, self.plugin, self.fl4)
        after = {p.name: p.read_bytes() for p in self.pdir.iterdir()}
        self.assertEqual(before, after)

    def test_state_ok_different_payload_is_refused_without_overwrite(self) -> None:
        m = L.write_slot(self.pdir, "A", 1, self.plugin, self.fl4)
        md = L.decode_manifest(m)
        L.write_state(self.pdir, "OK", "A", 1, md["digest"])
        newp = fake_plugin(b"different")
        before = {p.name: p.read_bytes() for p in self.pdir.iterdir()}
        plan = O.assess_sd(self.pdir, newp, self.fl4)
        self.assertEqual(plan["action"], "refuse")
        with self.assertRaises(O.Refuse):
            O.apply_sd_plan(self.pdir, plan, newp, self.fl4)
        after = {p.name: p.read_bytes() for p in self.pdir.iterdir()}
        self.assertEqual(before, after)

    def test_trying_is_never_auto_cleared(self) -> None:
        m = L.decode_manifest(L.write_slot(self.pdir, "A", 1, self.plugin, self.fl4))
        L.write_state(self.pdir, "TRYING", "A", 1, m["digest"])
        before = (self.pdir / L.STATE_NAME).read_bytes()
        plan = O.assess_sd(self.pdir, self.plugin, self.fl4)
        self.assertEqual(plan["action"], "refuse")
        self.assertIn("TRYING", plan["reason"])
        self.assertEqual(before, (self.pdir / L.STATE_NAME).read_bytes())

    def test_incomplete_slot_files_are_refused(self) -> None:
        self.pdir.mkdir(parents=True)
        (self.pdir / L.MANIFEST_NAMES[0]).write_bytes(b"junk")
        plan = O.assess_sd(self.pdir, self.plugin, self.fl4)
        self.assertEqual(plan["action"], "refuse")
        self.assertEqual((self.pdir / L.MANIFEST_NAMES[0]).read_bytes(), b"junk")

    def test_malformed_state_is_refused(self) -> None:
        self.pdir.mkdir(parents=True)
        (self.pdir / L.STATE_NAME).write_bytes(b"broken")
        plan = O.assess_sd(self.pdir, self.plugin, self.fl4)
        self.assertEqual(plan["action"], "refuse")
        self.assertIn("STATE.BIN", plan["reason"])

    def test_valid_slot_without_state_is_ready_not_overwritten(self) -> None:
        L.write_slot(self.pdir, "A", 3, self.plugin, self.fl4)
        plan = O.assess_sd(self.pdir, self.plugin, self.fl4)
        self.assertEqual(plan["action"], "ready")
        self.assertIn("尚无 STATE", plan["reason"])
        O.apply_sd_plan(self.pdir, plan, self.plugin, self.fl4)
        self.assertEqual(L.read_manifest(self.pdir, "A")["seq"], 3)

    def test_final_loader_pin_is_documented_and_not_old_unarmed_installer(self) -> None:
        # The rollback baseline's install_preload_a7r3a.py pins an older/unarmed
        # DSO; one-click must use the proven final dynamic-scan ARMED loader pin.
        self.assertEqual(len(O.LOADER_SHA256), 64)
        self.assertEqual(len(O.PLUGIN_SHA256), 64)
        self.assertEqual(len(O.FL4_SHA256), 64)
        self.assertEqual(O.LOADER_SIZE, 223436)
        self.assertTrue(O.LOADER_SHA256.startswith("d6ed0491"))
        helper = (ROOT / "host" / "oneclick_persist_a7r3a.py").read_text(encoding="utf-8")
        self.assertNotIn('"install_preload_a7r3a.py"', helper)
        self.assertIn("pin-d6ed0491-drivescan-20261223", helper)

    def test_cmd_launcher_is_self_elevating_and_uses_python_helper(self) -> None:
        cmd = (ROOT / "一键固化.cmd").read_text(encoding="utf-8", errors="replace")
        self.assertIn("Start-Process", cmd)
        self.assertIn("-Verb RunAs", cmd)
        self.assertIn('host\\oneclick_persist_a7r3a.py', cmd)
        self.assertIn("net session", cmd)
        self.assertIn("where python", cmd)


if __name__ == "__main__":
    unittest.main()
