"""Static guards for P1-2: A7R3A shutter-SFX v2.2 state hardening.

Ported from A7R3A-customized v2.2 (donor commit f3f3906).  These tests are
pure source analysis: no camera, no compiler, no build output is touched.

Source under test: local/modules/a7r3_shutter_sfx.c (the authoritative
A7R3A override, based on the pre-existing build/src/modules copy; the
donor's older file was NOT copied over because it lacks the A7R3A
hardening that is already in the baseline).

Review follow-up: the accepted-trigger mode+es snapshot is ONE packed
volatile uint32_t published before g_trigger_seq++ with a7r3_dsb(); the SFX
worker keeps the baseline blocking futex wait and does not poll, while the
sole periodic 100 ms poll lives in local/a7r3a_entry.c (port_worker).
"""

from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SFX = ROOT / "local" / "modules" / "a7r3_shutter_sfx.c"
ENTRY = ROOT / "local" / "a7r3a_entry.c"


def strip_comments(source: str) -> str:
    source = re.sub(r"/\*.*?\*/", "", source, flags=re.S)
    return re.sub(r"//[^\n]*", "", source)


def function_body(source: str, name: str) -> str:
    """Return the brace-balanced body (including braces) of a definition."""
    src = strip_comments(source)
    header = re.compile(
        r"^[^\n;{}]*\b" + re.escape(name) + r"\s*\([^;{}]*\)\s*\{",
        re.M,
    )
    m = header.search(src)
    if not m:
        raise AssertionError(f"function definition not found: {name}")
    start = m.end() - 1
    depth = 0
    for i in range(start, len(src)):
        ch = src[i]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return src[start:i + 1]
    raise AssertionError(f"unbalanced braces in {name}")


class SfxV22SourceTests(unittest.TestCase):
    maxDiff = None

    @classmethod
    def setUpClass(cls):
        cls.text = SFX.read_text(encoding="utf-8")
        cls.entry_text = ENTRY.read_text(encoding="utf-8")

    # ------------------------------------------------------------------ IDs
    def test_silent_shutter_id_retained_and_front_e_shutter_added(self):
        self.assertRegex(
            self.text, r"(?m)^#define\s+BKID_SILENT_SHUTTER\s+0x01070B2CUL\b"
        )
        self.assertRegex(
            self.text, r"(?m)^#define\s+BKID_FRONT_E_SHUTTER\s+0x0107086EUL\b"
        )
        # SILENT_SHUTTER is still the only ID that feeds the ON decision.
        refresh = function_body(self.text, "refresh_eshutter_state")
        self.assertIn("g_backup_read(BKID_SILENT_SHUTTER, &raw)", refresh)

    # ----------------------------------------------------------- ON predicate
    def test_only_raw_2_is_full_electronic_on(self):
        refresh = function_body(self.text, "refresh_eshutter_state")
        m = re.search(r"es\s*=\s*\(val\s*==\s*2\)\s*\?\s*1\s*:\s*0\s*;", refresh)
        self.assertIsNotNone(m, "ON predicate must be exactly (val == 2)")
        self.assertRegex(refresh, r"val\s*=\s*\(int\)\(raw\s*&\s*0xffu\)\s*;")
        # Truth table for the extracted predicate: low byte 2 is ON, every
        # other raw value (including transitions/unknowns) is NOT electronic.
        def es_for_raw(raw: int) -> int:
            val = raw & 0xFF
            return 1 if val == 2 else 0

        self.assertEqual(es_for_raw(0x2), 1)
        self.assertEqual(es_for_raw(0x102), 1)  # only the low byte is examined
        for raw in (0, 1, 3, 4, 0x7F, 0x80, 0xFF, 0x100, 0x101, 0x103):
            self.assertEqual(es_for_raw(raw), 0, hex(raw))

    # ------------------------------------------------- stale state / failures
    def test_non_2_and_failed_read_clear_stale_on(self):
        refresh = function_body(self.text, "refresh_eshutter_state")
        # The old bug: an early return for val not in {1,2} kept stale ON.
        self.assertNotRegex(
            refresh, r"if\s*\(\s*val\s*!=\s*1\s*&&\s*val\s*!=\s*2\s*\)"
        )
        predicate = refresh.index("es = (val == 2) ? 1 : 0;")
        assign = refresh.index("g_silent_shutter_on = es;")
        self.assertLess(predicate, assign)
        # No early return between deciding and assigning the new state.
        self.assertNotIn("return", refresh[predicate:assign])
        # ...and the assignment is unconditional at function-body top level.
        line_start = refresh.rfind("\n", 0, assign) + 1
        self.assertEqual(refresh[line_start:assign].strip(), "")
        # Both raw buffers start at zero on every call: a failed read that
        # leaves the buffer untouched yields val 0 -> es 0 (old ON cleared).
        head = refresh[: refresh.index("if (!g_backup_read)")]
        self.assertRegex(head, r"uint32_t\s+raw\s*=\s*0\s*;")
        self.assertRegex(head, r"uint32_t\s+fraw\s*=\s*0\s*;")
        # A missing backup reader also drops any old ON instead of returning
        # with the previous state intact.
        missing = refresh[
            refresh.index("if (!g_backup_read)") : refresh.index("rc = g_backup_read")
        ]
        self.assertIn("g_silent_shutter_on = 0;", missing)
        self.assertIn("return;", missing)
        # rc is diagnostic only (A7R3A success is rc=1); it must not gate ON.
        self.assertRegex(refresh, r"rc\s*=\s*g_backup_read\(BKID_SILENT_SHUTTER,\s*&raw\)\s*;")
        es_line = re.search(r"^.*es\s*=\s*\(val\s*==\s*2\).*$", refresh, re.M).group(0)
        self.assertNotRegex(es_line, r"\brc\b|\bfrc\b|fval|fraw")

    # --------------------------------------------- refresh before trigger
    def test_trigger_refreshes_before_deciding(self):
        hook = function_body(self.text, "parse_reccnt_hook")
        refresh = hook.index("refresh_eshutter_state();")
        read = hook.index("int es = g_silent_shutter_on;")
        decide = hook.index("sfx_should_trigger(mode, es)")
        seq = hook.index("g_trigger_seq++;")
        self.assertLess(refresh, read, "must refresh before reading state")
        self.assertLess(read, decide, "must judge the fresh local es")
        self.assertLess(decide, seq)
        # The decision must never read the live global directly again.
        self.assertNotIn("sfx_should_trigger(mode, g_silent_shutter_on)", hook)
        # Refresh happens inside the validated sub-message block (a real
        # shutter trigger), not unconditionally for every message.
        self.assertLess(hook.index("g_msg_get_id(sub) == 0x1003u"), refresh)
        self.assertLess(refresh, hook.index("return g_real_reccnt"))

    # ---------------------------------------------------- trigger snapshot
    def test_snapshot_only_recorded_for_accepted_trigger(self):
        hook = function_body(self.text, "parse_reccnt_hook")
        accepted = hook.index("if (sfx_should_trigger(mode, es))")
        store = hook.index("g_trigger_state =")
        seq = hook.index("g_trigger_seq++;")
        skipped = hook.index("g_skipped_mech_seq++;")
        self.assertLess(accepted, store)
        self.assertLess(store, seq)
        self.assertLess(seq, skipped, "snapshot must sit in the accepted branch")
        self.assertEqual(len(re.findall(r"\bg_trigger_state\s*=", hook)), 1)
        # Only ONE packed snapshot word exists; the old two-field snapshot
        # (observable half-updated) must be gone from the whole module.
        self.assertNotIn("g_trigger_mode", self.text)
        self.assertNotIn("g_trigger_eshut", self.text)
        self.assertRegex(
            self.text, r"(?m)^static volatile uint32_t g_trigger_state;\s*$"
        )
        self.assertRegex(
            hook,
            r'"SDK_SFX_TRIG_STATE=",\s*\(\(unsigned long\)mode << 16\)\s*\|\s*'
            r'\(\(unsigned long\)es << 8\)\s*\|\s*'
            r'\(unsigned long\)\(g_eshut_raw & 0xffu\)',
        )

    def test_trigger_snapshot_is_single_word_published_before_seq(self):
        hook = function_body(self.text, "parse_reccnt_hook")
        worker = function_body(self.text, "sfx_worker")

        # Hook packs mode (bits 15:8) + is_eshut (bits 7:0) into ONE 32-bit
        # word; there are no separate snapshot field stores anywhere.
        self.assertRegex(
            hook,
            r"g_trigger_state\s*=\s*\(\(uint32_t\)\(unsigned\)mode << 8\)\s*\|\s*"
            r"\(\(uint32_t\)\(unsigned\)es & 0xffu\)\s*;",
        )
        store = hook.index("g_trigger_state =")
        seq = hook.index("g_trigger_seq++;")
        between = hook[store:seq]
        # Publish barrier: the snapshot word lands before the sequence bump.
        self.assertIn("a7r3_dsb();", between)
        self.assertLess(hook.index("a7r3_dsb();", store), seq)
        self.assertEqual(len(re.findall(r"\bg_trigger_state\s*=", between)), 1)

        # Worker: after g_trigger_seq changed, ONE aligned 32-bit load into a
        # local copy; everything below unpacks that local, never the volatile.
        trig = worker.index("if (g_trigger_seq != last_trig)")
        block = worker[trig:worker.index("if (g_skipped_mech_seq != last_mech)")]
        self.assertRegex(block, r"uint32_t\s+snap\s*;")
        self.assertEqual(len(re.findall(r"\bg_trigger_state\b", block)), 1)
        self.assertRegex(block, r"snap\s*=\s*g_trigger_state\s*;")
        self.assertRegex(
            block, r"a7r3_dsb\(\)\s*;\s*snap\s*=\s*g_trigger_state\s*;"
        )
        self.assertLess(
            block.index("last_trig = g_trigger_seq;"),
            block.index("snap = g_trigger_state;"),
        )
        self.assertRegex(
            block,
            r"sfx_should_trigger\(\(int\)\(\(snap >> 8\) & 0xffu\),\s*"
            r"\(int\)\(snap & 0xffu\)\)",
        )
        self.assertNotRegex(block, r"sfx_should_trigger\s*\([^;]*g_trigger_state")
        # Packing layout round-trips for every real mode/es combination.
        for mode in range(4):
            for es in (0, 1):
                packed = ((mode & 0xFF) << 8) | (es & 0xFF)
                self.assertEqual((packed >> 8) & 0xFF, mode)
                self.assertEqual(packed & 0xFF, es)
                self.assertLessEqual(packed.bit_length(), 32)

    def test_worker_uses_snapshot_not_live_state(self):
        worker = function_body(self.text, "sfx_worker")
        self.assertIn("snap = g_trigger_state;", worker)
        self.assertRegex(worker, r"sfx_should_trigger\(\(int\)\(\(snap >> 8\)")
        self.assertNotRegex(worker, r"sfx_should_trigger\s*\(\s*g_sfx_mode")
        self.assertNotIn("g_silent_shutter_on", worker)
        self.assertNotIn("g_eshut_raw", worker)
        self.assertNotIn("BKID_", worker)
        self.assertNotIn("g_trigger_mode", worker)
        self.assertNotIn("g_trigger_eshut", worker)

    # -------------------------------------------------------------- 100 ms
    def test_worker_does_not_self_poll_state(self):
        worker = function_body(self.text, "sfx_worker")
        # The only periodic 100 ms silent-shutter poll is the entry worker's.
        # This module's worker keeps the original blocking futex wait and adds
        # no refresh of its own (no third reader thread / extra 10 Hz wakeups).
        self.assertNotIn("refresh_eshutter_state", worker)
        self.assertNotIn("SFX_STATE_POLL_MS", self.text)
        self.assertRegex(
            worker, r"a7r3_futex_wait\(&g_wake_seq,\s*w,\s*0u\);"
        )
        waits = re.findall(
            r"a7r3_futex_wait\(&g_wake_seq,\s*w,\s*([^)]*)\);", worker
        )
        self.assertEqual(waits, ["0u"])

    def test_entry_owns_the_100ms_state_poll(self):
        # The entry port_worker tick was flipped 500u -> 100u by the main
        # agent / lut-ui (donor parity); it is the single periodic poll.
        self.assertNotIn("last_sfx_ms) >= 500u", self.entry_text)
        self.assertRegex(
            self.entry_text,
            r"if \(\(unsigned\)\(now - last_sfx_ms\) >= 100u\) \{\s*"
            r"last_sfx_ms = now;\s*"
            r"a7r3_shutter_sfx_refresh_state\(\);\s*\}",
        )

    def test_mode_switch_refreshes_state_immediately(self):
        body = function_body(self.text, "a7r3_shutter_sfx_set_mode")
        self.assertRegex(
            body, r"if\s*\(g_sfx_installed\)\s*refresh_eshutter_state\(\)\s*;"
        )
        self.assertLess(body.index("SDK_SFX_MODE="), body.index("refresh_eshutter_state()"))
        self.assertLess(body.index("refresh_eshutter_state()"), body.index("g_prewarm_seq++"))

    # --------------------------------------------------------- EFCS / logs
    def test_efcs_is_diagnostic_only(self):
        self.assertRegex(
            self.text, r"(?m)^#define\s+BKID_FRONT_E_SHUTTER\s+0x0107086EUL\b"
        )
        # define + exactly one read call
        self.assertEqual(
            len(re.findall(r"\bBKID_FRONT_E_SHUTTER\b", self.text)), 2
        )
        refresh = function_body(self.text, "refresh_eshutter_state")
        self.assertIn("frc = g_backup_read(BKID_FRONT_E_SHUTTER, &fraw);", refresh)
        es_line = re.search(r"^.*es\s*=\s*\(val\s*==\s*2\).*$", refresh, re.M).group(0)
        self.assertNotRegex(es_line, r"fval|fraw|frc|efcs|EFCS")
        # EFCS never reaches the trigger filter, the hook or the worker.
        for fn in ("sfx_should_trigger", "parse_reccnt_hook", "sfx_worker"):
            self.assertNotIn("g_efcs_raw", function_body(self.text, fn), fn)
            self.assertNotIn("BKID_FRONT_E_SHUTTER", function_body(self.text, fn), fn)
        # g_efcs_raw is write-only (stored for diagnostics, never read).
        uses = [
            ln
            for ln in self.text.splitlines()
            if "g_efcs_raw" in ln and "static" not in ln
        ]
        self.assertTrue(uses)
        for ln in uses:
            self.assertRegex(ln, r"^\s*g_efcs_raw\s*=\s*(?:\(unsigned\)fval|0u);\s*$")

    def test_diagnostic_logs_present_and_change_gated(self):
        refresh = function_body(self.text, "refresh_eshutter_state")
        gate = refresh.index(
            "if (val != g_logged_eshut_val || es != g_logged_eshut)"
        )
        for key in (
            "SDK_SFX_ESHUT_RC=",
            "SDK_SFX_ESHUT_RAW=",
            "SDK_SFX_ESHUT_VAL=",
            "SDK_SFX_ESHUT=",
        ):
            self.assertEqual(refresh.count(key), 1, key)
            self.assertGreater(refresh.index(key), gate, key)
        efcs_gate = refresh.index("if (fval != g_logged_efcs_val)")
        for key in ("SDK_SFX_EFCS_RC=", "SDK_SFX_EFCS_VAL="):
            self.assertEqual(refresh.count(key), 1, key)
            self.assertGreater(refresh.index(key), efcs_gate, key)
        # Logs are gated by value change: nothing is logged unconditionally.
        self.assertRegex(refresh, r"g_logged_efcs_val\s*=\s*fval\s*;")
        hook = function_body(self.text, "parse_reccnt_hook")
        self.assertIn('"SDK_SFX_TRIG_STATE="', hook)
        self.assertNotIn("SDK_SFX_TRIG_STATE=", refresh)
        # Accepted-trigger log must come after the snapshot word is stored.
        self.assertLess(hook.index("g_trigger_state ="), hook.index("SDK_SFX_TRIG_STATE="))

    # ---------------------------------------------------------- default OFF
    def test_default_mode_is_both_enabled(self):
        # 2026-12-27 user request: shutter sound is ON by default ("均启用",
        # covers mechanical + electronic).  An explicit menu choice can still
        # set OFF; set_mode keeps its invalid-value fallback to OFF.
        self.assertRegex(
            self.text,
            r"(?m)^static volatile int g_sfx_mode\s*=\s*A7R3_SFX_MODE_BOTH\s*;",
        )
        reset = function_body(self.text, "a7r3_shutter_sfx_reset")
        self.assertRegex(reset, r"g_sfx_mode\s*=\s*A7R3_SFX_MODE_BOTH\s*;")
        set_mode = function_body(self.text, "a7r3_shutter_sfx_set_mode")
        self.assertIn("mode = A7R3_SFX_MODE_OFF;", set_mode)
        # 2026-12-28: the old focus bracket is part of the default full build and
        # needs the SFX parse hook's unconditional shot counter, so the default
        # config now installs the SFX hook when want_focus is on.
        self.assertIn("want_focus = full_features && !a7r3_file_exists(GATE_NOFOCUS);",
                      self.entry_text)
        self.assertIn("else if (default_config && !want_focus) {", self.entry_text)
        self.assertIn('"SDK_SFX_SKIPPED_DEFAULT\\n"', self.entry_text)
        self.assertIn("a7r3_focus_bracket_install()", self.entry_text)

    # ------------------------------------------------- preserved hardening
    def test_trigger_filter_semantics_unchanged(self):
        body = function_body(self.text, "sfx_should_trigger")
        self.assertRegex(body, r"mode == A7R3_SFX_MODE_MECH\)\s*return is_eshut \? 0 : 1;")
        self.assertRegex(body, r"mode == A7R3_SFX_MODE_ESHUT\)\s*return is_eshut \? 1 : 0;")
        self.assertRegex(body, r"mode == A7R3_SFX_MODE_BOTH\)\s*return 1;")
        # truth table mirrored from the baseline
        table = {
            (1, 0): 1,
            (1, 1): 0,
            (2, 0): 0,
            (2, 1): 1,
            (3, 0): 1,
            (3, 1): 1,
            (0, 0): 0,
            (0, 1): 0,
        }
        for (mode, es), want in table.items():
            got = 0
            if mode == 1:
                got = 0 if es else 1
            elif mode == 2:
                got = 1 if es else 0
            elif mode == 3:
                got = 1
            self.assertEqual(got, want)

    def test_a7r3a_offsets_preserved(self):
        expected = {
            "LIBOBJ_RECCNT_PARSE_SLOT": "0x01206274UL",
            "LIBOBJ_RECCNT_PARSE_REAL": "0x008641F5UL",
            "LIBOBJ_OBJMSG_GETID_GOT": "0x0121C158UL",
            "LIBOBJ_OBJMSG_GETPRM_GOT": "0x0121B588UL",
            "LIBOBJ_BACKUP_READ_GOT": "0x0121C1D8UL",
            "LIBOBJ_SYSSND_STOP_SLOT": "0x011E0CB8UL",
            "LIBOBJ_SYSSND_STOP_REAL": "0x002928BDUL",
            "LIBOBJ_SYSSND_RESUME_SLOT": "0x011E0CD8UL",
            "LIBOBJ_SYSSND_RESUME_REAL": "0x002927A1UL",
            "LIBOBJ_SYSSND_SUSPEND_SLOT": "0x011E0CDCUL",
            "LIBOBJ_SYSSND_SUSPEND_REAL": "0x002925F1UL",
            "BKID_SILENT_SHUTTER": "0x01070B2CUL",
            "BKID_FRONT_E_SHUTTER": "0x0107086EUL",
            "BIZ_DFCH_SND_ASYNC": "0x00033A29UL",
            "BIZ_ADFCH_CTOR": "0x0003A9D1UL",
            "BIZ_ADFCH_DTOR": "0x0003A399UL",
            "BIZ_ADFCH_SYS_SETTABLE": "0x0003B29DUL",
            "BIZ_ADFCH_SYS_SETPATH": "0x0003B3F5UL",
            "BIZ_ADFCH_SYS_REQUEST": "0x0003B509UL",
            "BIZ_ADFCH_SYS_SETVOL": "0x0003B62DUL",
            "BIZ_DMMCH_CTOR": "0x00035BA9UL",
            "BIZ_DMMCH_DTOR": "0x00035B55UL",
            "BIZ_DMMCH_ALLOC_NEW": "0x00035C19UL",
            "BIZ_DMMCH_OPEN": "0x00035F31UL",
            "BIZ_DMMCH_CLOSE": "0x00036039UL",
            "BIZ_DMMCH_FREE": "0x00036131UL",
            "BIZ_PHYCMEM_CTOR": "0x0003179DUL",
            "BIZ_PHYCMEM_GETLOG": "0x000315F5UL",
            "BIZ_PHYCMEM_DTOR": "0x00031715UL",
            "ADF_DEST_ID": "0x0058003Fu",
            "APP_UNIT_TYPE": "0x00070817u",
            "FSYS_GET_DRV_FROM_PATH": "0x00016AF1UL",
            "FSYS_GET_DEV_MUTEX_ID": "0x00016A11UL",
            "FSYS_UNLOCK_DEVICE": "0x00024F09UL",
            "FSYS_SET_CONTEXT": "0x0002501DUL",
            "FSYS_GET_MOUNT_DRIVES": "0x00017D71UL",
            "FSYS_PRFILE_FSFIRST": "0x0002033DUL",
            "FSYS_PRFILE_FSNEXT": "0x00020531UL",
            "FSYS_PF2_FOPEN": "0x0002CB85UL",
            "FSYS_PF2_FREAD": "0x0002CC31UL",
            "FSYS_PF2_FCLOSE": "0x0002C9F9UL",
            "MC_TNTFS_OPENDIR": "0x0001A2B1UL",
            "MC_TNTFS_CLOSEDIR": "0x0001A3B5UL",
            "MC_TNTFS_READDIR": "0x0001A471UL",
            "MC_TNTFS_FOPEN": "0x0001AA89UL",
            "MC_TNTFS_FCLOSE": "0x0001ABB1UL",
            "MC_TNTFS_FREAD": "0x0001AC6DUL",
        }
        for name, value in expected.items():
            self.assertRegex(
                self.text,
                r"(?m)^#define\s+%s\s+%s\b" % (re.escape(name), re.escape(value)),
                name,
            )

    def test_existing_safety_and_lifecycle_hardening_preserved(self):
        # DMM close/free mangled-ABI tails plus conservative zero tail args.
        self.assertIn(
            "typedef int (*dmm_close_fn)(void *self, void *out_close, uint16_t unit_handle, uint16_t opt);",
            self.text,
        )
        self.assertIn(
            "typedef int (*dmm_free_fn)(void *self, void *out_free, uint16_t unit_handle, uint16_t opt1, uint16_t opt2);",
            self.text,
        )
        self.assertIn("g_dmm_close(dmm, resp, g_dmm_handle, 0u);", self.text)
        self.assertIn("g_dmm_free(dmm, resp, g_dmm_handle, 0u, 0u);", self.text)
        # pthread start handshake / rollback and thread-not-started detection.
        for key in (
            "SDK_SFX_NO_PTHREAD",
            "SDK_SFX_PTHREAD_ERR=",
            "SDK_SFX_THREAD_NOT_STARTED",
        ):
            self.assertIn(key, self.text)
        self.assertGreaterEqual(self.text.count("a7r3_shutter_sfx_uninstall();"), 3)
        # Fail-closed slot verification before writing hooks.
        self.assertIn("SDK_SFX_SLOT_MISMATCH=", self.text)
        self.assertIn("SDK_SFX_SLOT_RO", self.text)
        self.assertIn("if (cur != g_obj_base + LIBOBJ_RECCNT_PARSE_REAL)", self.text)
        # Uninstall restores the saved originals.
        for key in (
            "SDK_SFX_RESTORED=0x1",
            "*g_reccnt_slot = g_orig_reccnt;",
            "*g_syssnd_stop_slot = g_orig_syssnd_stop;",
            "*g_syssnd_suspend_slot = g_orig_syssnd_suspend;",
            "*g_syssnd_resume_slot = g_orig_syssnd_resume;",
        ):
            self.assertIn(key, self.text)

    def test_read_only_backup_access_no_flash_or_backup_writes(self):
        self.assertNotRegex(self.text, r"\bbackup_write\b|\bBackup_write\b")
        ids = set(re.findall(r"g_backup_read\((0x[0-9A-Fa-f]+UL|BKID_[A-Z_]+)", self.text))
        self.assertEqual(
            ids,
            {
                "BKID_SILENT_SHUTTER",
                "BKID_FRONT_E_SHUTTER",
                "0x002b0022UL",
                "0x002b002aUL",
            },
        )
        # No volume-write / config-write / Flash API was introduced.
        for forbidden in ("Backup_write", "Config_write", "flash_write", "a7r3_open("):
            self.assertNotIn(forbidden, self.text)


if __name__ == "__main__":
    unittest.main()
