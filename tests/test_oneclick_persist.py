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

    def test_state_ok_different_payload_stages_other_slot_and_keeps_active(self) -> None:
        m = L.write_slot(self.pdir, "A", 1, self.plugin, self.fl4)
        md = L.decode_manifest(m)
        L.write_state(self.pdir, "OK", "A", 1, md["digest"])
        newp = fake_plugin(b"different")
        before_state = (self.pdir / L.STATE_NAME).read_bytes()
        before_active = {n: (self.pdir / n).read_bytes() for n in
                         (L.PLUGIN_NAMES[0], L.FL4_NAMES[0], L.MANIFEST_NAMES[0])}
        plan = O.assess_sd(self.pdir, newp, self.fl4)
        self.assertEqual(plan["action"], "update")
        self.assertEqual((plan["slot"], plan["seq"]), ("B", 2))
        self.assertEqual((plan["base_slot"], plan["base_seq"]), ("A", 1))
        self.assertFalse(plan["force"])
        O.apply_sd_plan(self.pdir, plan, newp, self.fl4)
        after_active = {n: (self.pdir / n).read_bytes() for n in
                        (L.PLUGIN_NAMES[0], L.FL4_NAMES[0], L.MANIFEST_NAMES[0])}
        self.assertEqual(before_active, after_active)
        self.assertEqual(before_state, (self.pdir / L.STATE_NAME).read_bytes())
        valid = L.valid_slots(self.pdir)
        self.assertEqual(sorted(valid), [0, 1])
        self.assertEqual(valid[0]["seq"], 1)
        self.assertEqual(valid[1]["seq"], 2)
        self.assertEqual(valid[1]["plugin_sha256"], hashlib.sha256(newp).digest())
        # The loader will pick pending B seq2 next boot.  Re-running the same
        # one-click must recognise that pending identical package and not write
        # a third copy / bump seq.
        snapshot = {p.name: p.read_bytes() for p in self.pdir.iterdir()}
        plan2 = O.assess_sd(self.pdir, newp, self.fl4)
        self.assertEqual(plan2["action"], "ready")
        self.assertIn("另一槽", plan2["reason"])
        O.apply_sd_plan(self.pdir, plan2, newp, self.fl4)
        self.assertEqual(snapshot, {p.name: p.read_bytes() for p in self.pdir.iterdir()})
        # A third package while that pending slot is unverified is refused.
        third = fake_plugin(b"third")
        self.assertEqual(O.assess_sd(self.pdir, third, self.fl4)["action"], "refuse")

    def test_ab_update_overwrites_only_nonactive_slot_with_higher_seq(self) -> None:
        m = L.write_slot(self.pdir, "A", 1, self.plugin, self.fl4)
        L.write_state(self.pdir, "OK", "A", 1, L.decode_manifest(m)["digest"])
        # Leftover/incomplete files in the non-active slot make it occupied but
        # invalid, so the loader still selects the OK slot A.  The update must
        # overwrite only B (force=True) and keep A/STATE untouched.
        for name in (L.PLUGIN_NAMES[1], L.FL4_NAMES[1], L.MANIFEST_NAMES[1]):
            L._write_bytes(self.pdir / name, b"incomplete")
        newp = fake_plugin(b"new")
        plan = O.assess_sd(self.pdir, newp, self.fl4)
        self.assertEqual(plan["action"], "update")
        self.assertEqual((plan["slot"], plan["seq"], plan["force"]), ("B", 2, True))
        O.apply_sd_plan(self.pdir, plan, newp, self.fl4)
        valid = L.valid_slots(self.pdir)
        self.assertEqual(valid[0]["seq"], 1)
        self.assertEqual(valid[1]["seq"], 2)
        self.assertEqual(valid[1]["plugin_sha256"], hashlib.sha256(newp).digest())

    def test_ab_update_after_successful_boot_sees_new_active_slot(self) -> None:
        m = L.write_slot(self.pdir, "A", 1, self.plugin, self.fl4)
        L.write_state(self.pdir, "OK", "A", 1, L.decode_manifest(m)["digest"])
        newp = fake_plugin(b"next")
        plan = O.assess_sd(self.pdir, newp, self.fl4)
        O.apply_sd_plan(self.pdir, plan, newp, self.fl4)
        vb = L.read_manifest(self.pdir, "B")
        L.write_state(self.pdir, "OK", "B", vb["seq"], vb["digest"])
        ready = O.assess_sd(self.pdir, newp, self.fl4)
        self.assertEqual(ready["action"], "ready")
        self.assertIn("SD 已有本包内容在槽 B", ready["reason"])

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
        # One-click now installs the auto-trigger rebuild of the final dynamic
        # scan loader so it also works on stock menus without CertificationLogo.
        self.assertEqual(len(O.LOADER_SHA256), 64)
        self.assertEqual(len(O.PLUGIN_SHA256), 64)
        self.assertEqual(len(O.FL4_SHA256), 64)
        self.assertEqual(O.LOADER_SIZE, 225952)
        self.assertTrue(O.LOADER_SHA256.startswith("dd718a0e"))
        self.assertEqual(O.LOADER_MD5, "1a2a70722635c77edf064b3deaf2a7b1")
        self.assertEqual(O.LOADER.name, "a7r3_auto_preload_cn.so")
        # 2026-12-28: default plugin/FL4 are the current optimized build pins.
        self.assertEqual(O.PLUGIN_SIZE, 2326724)
        self.assertTrue(O.PLUGIN_SHA256.startswith("691a6450"))
        self.assertEqual(O.PLUGIN_DEFAULT.name, "addon_lut.so")
        self.assertEqual(O.FL4_SIZE, 34652)
        self.assertTrue(O.FL4_SHA256.startswith("a54701b4"))
        self.assertEqual(O.PLUGIN_DEFAULT.parent, O.ONECLICK_PACK)
        self.assertEqual(O.LOADER.parent, O.ONECLICK_PACK)
        self.assertEqual(O.FL4_DEFAULT.parent, O.ONECLICK_PACK)
        helper = (ROOT / "host" / "oneclick_persist_a7r3a.py").read_text(encoding="utf-8")
        self.assertNotIn('"install_preload_a7r3a.py"', helper)
        self.assertIn("oneclick-a7r3a-20261226", helper)

    def test_cmd_launcher_is_self_elevating_and_uses_python_helper(self) -> None:
        cmd = (ROOT / "一键固化.cmd").read_text(encoding="utf-8", errors="replace")
        self.assertIn("Start-Process", cmd)
        self.assertIn("-Verb RunAs", cmd)
        self.assertIn('host\\oneclick_persist_a7r3a.py', cmd)
        self.assertIn("net session", cmd)
        self.assertIn("where python", cmd)

    def test_packaged_prebuilt_artifacts_match_pins_and_auto_loader(self) -> None:
        for path, size, sha in (
            (O.LOADER, O.LOADER_SIZE, O.LOADER_SHA256),
            (O.PLUGIN_DEFAULT, O.PLUGIN_SIZE, O.PLUGIN_SHA256),
            (O.FL4_DEFAULT, O.FL4_SIZE, O.FL4_SHA256),
        ):
            with self.subTest(path=path.name):
                self.assertEqual(path.stat().st_size, size)
                self.assertEqual(O.sha256_file(path), sha)
        loader = O.LOADER.read_bytes()
        plugin = O.PLUGIN_DEFAULT.read_bytes()
        self.assertIn(b"ARMED_RC=", loader)
        self.assertIn(b"/tmp_bt/a7r3_persist_addon.so", loader)
        self.assertNotIn(b"CertificationLogo", loader)
        # The bundled default plugin is the latest current build (SA2 source
        # marker is a cheap sanity check that the new payload was copied).
        self.assertIn(b"SDK_SHOOT_INSTALLED=", plugin)

    def test_sd_auto_selection_prefers_the_single_persistent_layout_volume(self) -> None:
        # Reproduce this PC with the camera in native USB Mass Storage mode:
        # F: is the SD (has A7R3EXT\PERSIST), while I:/J: are other removable
        # volumes exposed by the camera.  The fixed layout folder must pick F:.
        f, i, j = (Path("F:\\"), Path("I:\\"), Path("J:\\"))
        self.assertEqual(
            O.preferred_sd_candidate([(i, False), (j, False), (f, True)]),
            (f, True),
        )
        # A lone blank card is still eligible for first-time setup.
        blank = Path("H:\\")
        self.assertEqual(O.preferred_sd_candidate([(blank, False)]), (blank, False))
        # Ambiguous cases must never guess a disk to write.
        self.assertEqual(
            O.preferred_sd_candidate([(f, True), (blank, True)]), (None, False)
        )
        self.assertEqual(
            O.preferred_sd_candidate([(i, False), (j, False)]), (None, False)
        )
        self.assertEqual(O.preferred_sd_candidate([]), (None, False))

    # ---- repeat-safe camera-side planning (pure, no USB) --------------------
    def test_camera_classification_covers_fresh_same_old_partial_and_foreign(self) -> None:
        target = "a" * 32
        old = "b" * 32
        c = O.classify_camera_state
        for pre in ("missing", "empty"):
            p = c(None, pre, target)
            self.assertEqual(p["action"], "fresh")
            self.assertTrue(p["need_loader"] and p["need_preload"])
        p = c(None, "ours", target)
        self.assertEqual((p["action"], p["need_loader"], p["need_preload"]), ("repair", True, False))
        p = c(old, "ours", target)
        self.assertEqual((p["action"], p["need_loader"], p["need_preload"]), ("upgrade", True, False))
        for pre in ("missing", "empty"):
            p = c(old, pre, target)
            self.assertEqual((p["action"], p["need_loader"], p["need_preload"]), ("upgrade", True, True))
        p = c(target, "ours", target)
        self.assertEqual((p["action"], p["need_loader"], p["need_preload"]), ("installed", False, False))
        for pre in ("missing", "empty"):
            p = c(target, pre, target)
            self.assertEqual((p["action"], p["need_loader"], p["need_preload"]), ("repair", False, True))
        for dso in (None, target, old):
            self.assertEqual(c(dso, "foreign", target)["action"], "refuse")
        with self.assertRaises(ValueError):
            c("not-an-md5", "ours", target)

    def test_df_free_space_parser_handles_busybox_sample_rows(self) -> None:
        sample = (
            "Filesystem           1K-blocks      Used Available Use% Mounted on\n"
            "/dev/nflasha10           12288      4800      7488  39% /etc\n"
        )
        self.assertEqual(O.parse_df_available_kb(sample), 7488)
        self.assertIsNone(O.parse_df_available_kb("unknown format"))
        # Must use the Available column, never total/used.
        self.assertEqual(O.parse_df_available_kb("/dev/x 12288 4800 7488 39% /etc"), 7488)
        # BusyBox variants without a literal % or without a Use% column.
        self.assertEqual(O.parse_df_available_kb("/dev/x 12288 4800 7488 39 /etc"), 7488)
        self.assertEqual(O.parse_df_available_kb("/dev/x 12288 4800 7488 /etc"), 7488)
        # Plain multi-mount df: only the /etc row counts, never a later row.
        multi = ("/dev/root 50000 49999 1 99% /\n"
                 "/dev/nflasha10 12288 4800 7488 39% /etc\n"
                 "/dev/mmcblk0 60000 50000 10000 83% /media/x\n")
        self.assertEqual(O.parse_df_available_kb(multi), 7488)
        self.assertIsNone(O.parse_df_available_kb("/dev/root 50000 49999 1 99% /\n"))

    def test_df_fallback_tries_plain_busybox_df_when_path_form_unparsed(self) -> None:
        calls = []
        def fake_sh(cmd):
            calls.append(cmd)
            if cmd.endswith("/etc"):
                return "df: /etc: No such file or directory\n"
            if cmd == "/bin/busybox df -k":
                return ("Filesystem 1K-blocks Used Available Use% Mounted on\n"
                        "/dev/nflasha10 12288 4800 7488 39% /etc\n")
            return ""
        avail, attempts = O.camera_free_kb(fake_sh)
        self.assertEqual(avail, 7488)
        self.assertEqual(calls[:2], ["/bin/busybox df -k /etc", "/bin/busybox df -k"])
        self.assertEqual(len(attempts), 2)

    def test_missing_df_applet_is_not_a_hard_failure_and_stops_trying(self) -> None:
        calls = []
        def no_df(sh_cmd):
            calls.append(sh_cmd)
            return "df: applet not found\n"
        avail, attempts = O.camera_free_kb(no_df)
        self.assertIsNone(avail)
        # One probe is enough: the same BusyBox lacks df for every spelling.
        self.assertEqual(len(calls), 1)
        self.assertEqual(len(attempts), 1)
        # None is advisory-unavailable, not "zero bytes": actual protection is
        # the verified .NEW/.PREV copy-rename transaction.
        self.assertTrue(O.free_space_allows(None, 10**9))
        self.assertFalse(O.free_space_allows(100, 101))
        self.assertTrue(O.free_space_allows(101, 101))

    def test_transaction_uses_staged_rename_and_keeps_prev_backup(self) -> None:
        src = (ROOT / "host" / "oneclick_persist_a7r3a.py").read_text(encoding="utf-8")
        # No direct in-place copy onto the active DSO / preload.
        self.assertNotIn("cp {tmp} {dst}", src)
        self.assertIn('new = "/etc/A7R3PRE.NEW"', src)
        self.assertIn('prev = "/etc/A7R3PRE.PREV"', src)
        self.assertIn('pre = "/etc/ld.so.preload"', src)
        self.assertIn('pre_new = "/etc/ld.so.preload.NEW"', src)
        self.assertIn("mv -f {new} {dst}", src)
        self.assertIn("mv -f {pre_new} {pre}", src)
        self.assertIn("旧 loader 已保存为 /etc/A7R3PRE.PREV", src)
        self.assertIn("备份后相机 /etc 状态发生变化", src)
        self.assertIn("parse_df_available_kb", src)
        self.assertIn("剩余空间不足", src)
        self.assertIn("恢复并使用旧 loader", src)
        self.assertIn("A7R3PRE.PREV", src)
        # Recovery entry points are wired to the CLI.
        self.assertIn('ap.add_argument("--restore-prev"', src)
        self.assertIn('ap.add_argument("--uninstall"', src)
        self.assertIn("def restore_previous_loader", src)
        self.assertIn("def uninstall_camera_entry", src)


if __name__ == "__main__":
    unittest.main()
