"""Static regression guards for the 2026-12-19 elser3a port tranche.

The device-facing values here came from A7R3A-customized's running-slot
checks and logs.  These tests only pin the offline integration; they do not
claim the rebuilt .so/.ko has been exercised on a camera.
"""

from __future__ import annotations

import base64
import hashlib
import json
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8", errors="replace")


def defines(text: str) -> dict[str, int]:
    out: dict[str, int] = {}
    for m in re.finditer(r"^\s*#define\s+([A-Z0-9_]+)\s+(?:\(\s*)?(0x[0-9A-Fa-f]+)u?L?",
                         text, re.MULTILINE):
        out[m.group(1)] = int(m.group(2), 16)
    return out


class OffsetCorrections(unittest.TestCase):
    def setUp(self) -> None:
        self.p5 = defines(read("tools/recovered_p5/offsets.h"))

    def test_pb_focus_feacore_vptr_is_runtime_value(self) -> None:
        self.assertEqual(self.p5["MPR_FEACORE_PTR_OFF"], 0x008656B4)
        self.assertEqual(self.p5["MPR_FEACORE_VPTR_OFF"], 0x009F93D0)
        self.assertEqual(self.p5["MPR_FEACORE_SENDCB_REAL"], 0x004FD1DD)

    def test_objsystemsound_pm_slots_and_reals_are_corrected(self) -> None:
        want = {
            "LIBOBJ_SYSSND_STOP_SLOT": 0x011E0CB8,
            "LIBOBJ_SYSSND_STOP_REAL": 0x002928BD,
            "LIBOBJ_SYSSND_RESUME_SLOT": 0x011E0CD8,
            "LIBOBJ_SYSSND_RESUME_REAL": 0x002927A1,
            "LIBOBJ_SYSSND_SUSPEND_SLOT": 0x011E0CDC,
            "LIBOBJ_SYSSND_SUSPEND_REAL": 0x002925F1,
        }
        for key, value in want.items():
            with self.subTest(key=key):
                self.assertEqual(self.p5[key], value)

    def test_frame_mask_vtable_reals_and_helpers_are_corrected(self) -> None:
        want = {
            "VU2_GRID_VT_DTOR1": 0x0089BB78,
            "VU2_GRID_VT_DTOR0": 0x0089BB7C,
            "VU2_GRID_VT_UPDATE": 0x0089BCB8,
            "VU2_GRID_DTOR1_REAL": 0x0048C501,
            "VU2_GRID_DTOR0_REAL": 0x0048C54D,
            "VU2_GRID_UPDATE_REAL": 0x0052DC69,
            "VU2_GRID_UPDATE_IMPL": 0x0052D9F1,
            "VU2_GRID_HAS_DIRTY": 0x0052DC11,
        }
        for key, value in want.items():
            with self.subTest(key=key):
                self.assertEqual(self.p5[key], value)

    def test_grid_set_size_has_thumb_bit_in_json_header_and_build(self) -> None:
        rows = json.loads(read("tools/offsets_r3a.json"))
        row = next(r for r in rows if r["k"] == "VU2_PAS_GRID_SET_SIZE")
        self.assertEqual(row["resolved"], 0x005447DD)
        self.assertEqual(row["value"], 0x005447DD)
        self.assertIn("Thumb", row["evidence"])
        self.assertIn("#define VU2_PAS_GRID_SET_SIZE          0x005447DDu",
                      read("include/a7r3a_offsets.h"))

    def test_recovered_alias_does_not_hide_the_old_even_grid_address(self) -> None:
        self.assertNotIn("0x005447DCu", read("include/a7r3a_offsets.h"))
        self.assertNotIn("0x009F93C8UL", read("tools/recovered_p5/offsets.h"))
        for old in ("0x011E0BA0UL", "0x011E0BC0UL", "0x011E0BC4UL",
                    "0x0029283DUL", "0x00292721UL", "0x00292571UL"):
            with self.subTest(old=old):
                self.assertNotIn(old, read("tools/recovered_p5/offsets.h"))


class DualHudPort(unittest.TestCase):
    def test_patch_uses_a7r3a_wid_but_keeps_fail_closed_hardening(self) -> None:
        patches = read("tools/port_patches.py")
        self.assertIn("#define WID_HISTOGRAM           0xd9d2f364u", patches)
        self.assertIn("A7R3_DUAL_HUD_HAS_EMBEDDED_PAYLOAD", patches)
        self.assertIn("dual_load_embedded_payload()", patches)
        self.assertIn("dual_fnv1a32(g_dual_level_rec.payload", patches)
        self.assertIn("0x03ea05d8u", patches)
        self.assertIn("int slot_ok = 0;", patches)
        self.assertIn("original W0", patches)

    def test_embedded_payload_is_the_verified_2380_byte_a7r3a_payload(self) -> None:
        raw = base64.b64decode("".join(read("local/dual_hud_payload.b64").split()))
        self.assertEqual(len(raw), 2380)
        self.assertEqual(hashlib.sha256(raw).hexdigest(),
                         "bc3c2a74c332aa2ba294103c4f0f0212f05be3f17c85275053ca20bb443ef070")
        h = 0x811C9DC5
        for byte in raw:
            h = ((h ^ byte) * 0x01000193) & 0xFFFFFFFF
        self.assertEqual(h, 0x03EA05D8)

    def test_embedded_payload_is_generated_only_in_build_tree(self) -> None:
        build = read("build.ps1")
        self.assertIn("local\\dual_hud_payload.b64", build)
        self.assertIn("a7r3_dual_hud_payload_fallback", build)
        self.assertIn("A7R3_DUAL_HUD_PAYLOAD_FALLBACK_LEN 2380u", build)
        self.assertIn("bc3c2a74c332aa2ba294103c4f0f0212f05be3f17c85275053ca20bb443ef070", build)

    @unittest.skipUnless((ROOT / "build/src/modules/a7r3_dual_hud.c").is_file(),
                         "generated tree not present")
    def test_generated_dual_hud_tree_contains_a7r3a_wid_and_fallback(self) -> None:
        src = read("build/src/modules/a7r3_dual_hud.c")
        self.assertIn("#define WID_HISTOGRAM           0xd9d2f364u", src)
        self.assertIn("dual_load_embedded_payload()", src)
        self.assertIn("SDK_DUAL_PAYLOAD_EMBED=", src)
        # Current hardening must survive the cherry-pick.
        self.assertIn("if (slot_ok) {", src)
        self.assertIn("return -3;", src)
        self.assertTrue((ROOT / "build/src/modules/a7r3_dual_hud_payload.local.h").is_file())


class LutFixes(unittest.TestCase):
    def test_local_override_unlocks_every_post_acquire_exit(self) -> None:
        lut = read("local/modules/a7r3_lut.c")
        body = lut.split("static int acquire_drive(", 1)[1].split(
            "static int try_read_sd_dir(", 1)[0]
        self.assertIn("every exit path\n     * below MUST unlock it before returning.", body)
        self.assertIn("SDK_LUT_LOCK_NOID=", body)
        self.assertIn("SDK_LUT_SKIP_NFLASH=", body)
        self.assertIn("SDK_LUT_SKIP_STATE_PTR=", body)
        self.assertIn("SDK_LUT_STATE=", body)
        self.assertGreaterEqual(body.count("g_fsys_unlock_dev(mutex_id);"), 4)
        self.assertNotIn("if (!drv || !a7r3_pm_readable(drv, 0x980u))", body)

    def test_lut_install_defers_scan_and_uses_mount_mask(self) -> None:
        lut = read("local/modules/a7r3_lut.c")
        install = lut.split("int a7r3_lut_install(void)", 1)[1].split(
            "void a7r3_lut_remove(void)", 1)[0]
        self.assertNotIn("try_load_bundle_internal(0);", install)
        self.assertIn("defer SD scan", install)
        self.assertIn("SDK_LUT_DRIVES=", lut)
        self.assertIn("drives = 0x3u", lut)
        self.assertIn("if (!(drives & (1u << (unsigned)d_idx)))", lut)
        self.assertIn("return g_lut_installed;", lut)

    def test_issue4_no_second_get_drv_on_unusable_drive_and_safe_install_order(self) -> None:
        lut = read("local/modules/a7r3_lut.c")
        self.assertIn("return -2;   /* drive unusable: caller must not call get_drv again */", lut)
        self.assertIn('a7r3_log_hex("SDK_LUT_DRIVE_SKIP="', lut)
        scan = lut.split("if (!found && g_fsys_mount_drives) {", 1)[1].split(
            "if (!found && try_load_ram_packs", 1)[0]
        self.assertIn("for (d_idx = 0; d_idx < 26; d_idx++)", scan)
        self.assertIn("if (n == -2) {", scan)
        self.assertIn("break;", scan)
        self.assertIn("if (!(drives & (1u << (unsigned)d_idx)))", scan)
        entry = read("local/a7r3a_entry.c")
        self.assertLess(entry.index("a7r3_bulb14_install()"), entry.index("a7r3_lut_install()"))
        self.assertLess(entry.index("a7r3_staple_track_install()"), entry.index("a7r3_lut_install()"))
        self.assertLess(entry.index("a7r3_wifi5g_install()"), entry.index("a7r3_lut_install()"))

    def test_first_open_of_pack_list_rescans_and_clamps(self) -> None:
        tab = read("local/modules/a7r3_native_tab7.c")
        block = tab.split("if (node == NODE_LUT_PACK) {", 1)[1].split(
            "if (node == NODE_LUT_SEL) {", 1)[0]
        self.assertIn("if (a7r3_lut_count() <= 1)", block)
        self.assertIn("a7r3_lut_rescan_sd_sync()", block)
        self.assertIn("a7r3_lut_get_pack() >= a7r3_lut_pack_count()", block)
        self.assertIn("NODE_LUT_SEL->count != a7r3_lut_count()", block)


class DisplayCalibrationPort(unittest.TestCase):
    def test_real_module_is_compiled_instead_of_compat_stub(self) -> None:
        build = read("build.ps1")
        self.assertIn('"modules\\a7r3_display_cal.c"', build)
        self.assertNotIn('(Join-Path $src "modules\\a7r3_display_cal_compat.c")', build)
        self.assertFalse((ROOT / "local/modules/a7r3_display_cal_compat.c").exists())
        self.assertIn("libcompiler_rt_pic.a", build)

    def test_dcal_is_opt_in_not_part_of_default_or_partial_masks(self) -> None:
        entry = read("local/a7r3a_entry.c")
        self.assertIn('#define GATE_DCAL "/tmp_bt/addon_dcal"', entry)
        self.assertIn("want_dcal    = full_features && a7r3_file_exists(GATE_DCAL);", entry)
        self.assertIn('a7r3_log_str("SDK_DCAL_SKIPPED_OPT_IN\\n");', entry)
        self.assertIn("A7R3A_LIFE_DCAL", entry)

    def test_dcal_install_failure_disables_only_itself(self) -> None:
        entry = read("local/a7r3a_entry.c")
        self.assertIn('a7r3_log_str("SDK_DCAL_DISABLED\\n");', entry)
        self.assertNotIn('abort_init(&live, "display_cal");', entry)

    def test_dcal_uses_main_loop_tick_not_an_unbounded_worker(self) -> None:
        dcal = read("local/modules/a7r3_display_cal.c")
        self.assertNotIn("pthread_create", dcal)
        self.assertNotIn("dcal_thread", dcal)
        self.assertIn("void a7r3_display_cal_tick(void)", dcal)
        entry = read("local/a7r3a_entry.c")
        self.assertIn("if (live & A7R3A_LIFE_DCAL)", entry)
        self.assertIn("a7r3_display_cal_tick();", entry)

    def test_dcal_targets_only_vph_display_and_not_backup_or_flash(self) -> None:
        dcal = read("local/modules/a7r3_display_cal.c")
        self.assertIn("#define VPH_PA       0x00F3445000UL", dcal)
        self.assertIn("A7R3_DCAL_PRESET_APPLE_P3", dcal)
        self.assertIn("A7R3_DCAL_PARAM_GAMMA", dcal)
        self.assertIn("write_stock", dcal)
        self.assertNotIn("Backup_", dcal)
        self.assertNotIn("/dev/nflash", dcal)
        # P1-1: the live sidebar shares the LUT sidebar's framebuffer panel
        # compositor; it still must not introduce its own worker thread.
        self.assertIn("a7r3_fb_panel_set(", dcal)
        self.assertIn("a7r3_fb_panel_hide()", dcal)
        self.assertNotIn("pthread_create", dcal)

    def test_dcal_cleanup_handles_failed_map_and_never_unmaps_live_path(self) -> None:
        dcal = read("local/modules/a7r3_display_cal.c")
        self.assertIn("SDK_DCAL_MAP_FAIL", dcal)
        self.assertIn("SDK_DCAL_MODE_UNKNOWN", dcal)
        self.assertIn("a7r3_munmap((void *)g_p, VPH_LEN);", dcal)
        remove = dcal.split("void a7r3_display_cal_remove(void)", 1)[1].split(
            "int a7r3_display_cal_is_ready", 1)[0]
        self.assertIn("Do not munmap here", remove)
        self.assertIn("g_ready = 0", remove)

    def test_menu_wiring_and_grayout_exist(self) -> None:
        tab = read("local/modules/a7r3_native_tab7.c")
        self.assertIn('#include "a7r3_display_cal.h"', tab)
        self.assertIn("#define PROC_ID_EXT_DCAL_SUBMENU     0x7f2f", tab)
        self.assertIn("#define PROC_ID_EXT_DCAL_RESET       0x7f37", tab)
        # A2 added the radial-menu shortcut at 0x7f7c; A3 appends the V2
        # focus-bracket sidebar procs 0x7f7d..0x7f7f.
        self.assertRegex(tab, r"#define\s+PROC_ID_EXT_MAX\s+0x7f7f\b")
        self.assertIn("is_dcal_proc(proc_id) && !a7r3_display_cal_is_ready()", tab)
        self.assertIn("a7r3_display_cal_set_param(A7R3_DCAL_PARAM_TEMP", tab)
        self.assertIn("case PROC_ID_EXT_DCAL_RESET:", tab)
        self.assertIn("zero_node(&g_p3_nodes[4], node_vptr, g_sub_dcal_page_ptrs, 4,", tab)
        self.assertIn("zero_node(&g_page_nodes[2], node_vptr, g_p3_ptrs, 6,", tab)

    def test_weak_stubs_cover_every_dcal_symbol_referenced_by_menu(self) -> None:
        stubs = read("local/a7r3a_stubs.c")
        for fn in ("install", "remove", "is_ready", "get_enabled", "set_enabled",
                   "get_preset", "set_preset", "get_param", "set_param", "reset",
                   "tick", "is_view_open"):
            with self.subTest(fn=fn):
                self.assertRegex(stubs, rf"WEAK\s+[a-z ]+\s+a7r3_display_cal_{fn}\s*\(")

    def test_lifecycle_tears_down_menu_before_dcal(self) -> None:
        life = read("local/a7r3a_lifecycle.h")
        self.assertIn("A7R3A_LIFE_DCAL", life)
        self.assertIn("#define A7R3A_LIFE_ALL 0xfffffffu", life)
        order = life.split("static const unsigned A7R3A_TEARDOWN_ORDER[] = {", 1)[1]
        self.assertLess(order.index("A7R3A_LIFE_TAB7"), order.index("A7R3A_LIFE_DCAL"))


class FrameMaskSubmenuPort(unittest.TestCase):
    def test_submenu_is_restored_but_requires_installed_mask(self) -> None:
        tab = read("local/modules/a7r3_native_tab7.c")
        self.assertIn("#define PROC_ID_EXT_MASK_SUBMENU     0x7f24", tab)
        self.assertIn("DECL_SUBMENU_ITEM(g_sub_mask_root, STR_SYN_MASK_T, STR_SYN_MASK_G, PROC_ID_EXT_MASK_SUBMENU)", tab)
        self.assertIn("zero_node(&g_p2_nodes[4], node_vptr, g_sub_mask_page_ptrs, 1, &g_sub_mask_root_props);", tab)
        self.assertIn("zero_node(&g_sub_mask_nodes[0], node_vptr, g_mask_mode_ptrs, 3, &g_p2_mask_props);", tab)
        self.assertIn("zero_node(&g_page_nodes[1], node_vptr, g_p2_ptrs, 6, &g_page2_props);", tab)
        self.assertIn("proc_id == PROC_ID_EXT_MASK_SUBMENU", tab)
        self.assertIn("a7r3_frame_mask_is_ready()", tab)
        self.assertIn("WEAK int  a7r3_frame_mask_is_ready(void) { return 0; }", read("local/a7r3a_stubs.c"))

    def test_mask_ready_helper_comes_from_real_module(self) -> None:
        src = read("local/modules/a7r3_frame_mask.c")
        self.assertIn("int a7r3_frame_mask_is_ready(void)", src)
        self.assertIn("return g_fm_installed ? 1 : 0;", src)
        # The full file override is copied after port_patches; the vendor copy
        # is no longer patched for the mask.
        self.assertIn('"local\\modules"', read("build.ps1"))
        self.assertNotIn('("modules/a7r3_frame_mask.c"', read("tools/port_patches.py"))
        if (ROOT / "build/src/modules/a7r3_frame_mask.c").is_file():
            self.assertIn("int a7r3_frame_mask_is_ready(void)",
                          read("build/src/modules/a7r3_frame_mask.c"))


class ConfigPersistencePort(unittest.TestCase):
    def test_config_is_owned_by_shoot_assist_and_uses_lifecycle(self) -> None:
        entry = read("local/a7r3a_entry.c")
        # The independent /tmp_bt/addon_config gate was redundant: shoot-assist
        # installs and ticks ev_dial + config itself.
        self.assertNotIn("GATE_CONFIG", entry)
        self.assertNotIn("want_config", entry)
        self.assertIn("a7r3_shoot_assist_install()", entry)
        self.assertIn("case A7R3A_LIFE_CONFIG:   a7r3_config_remove();", entry)
        self.assertIn("A7R3A_LIFE_CONFIG", read("local/a7r3a_lifecycle.h"))
        self.assertIn("WEAK int  a7r3_config_install(void) { return -1; }",
                      read("local/a7r3a_stubs.c"))

    def test_config_uses_confirmed_a7r3a_fsys_offsets_not_backup(self) -> None:
        cfg = read("local/modules/a7r3_config.c")
        for off in ("0x0002CD75UL", "0x0002CD55UL", "0x0002CF71UL", "0x0002CB85UL"):
            with self.subTest(off=off):
                self.assertIn(off, cfg)
        # Comments mention Backup_*; actual calls are forbidden.
        self.assertNotIn("Backup_", cfg.split("*/", 1)[1])
        # /dev/nflash is referenced only to refuse it in acquire().
        self.assertIn('"/dev/nflash"', cfg)
        self.assertIn("A7R3EXT\\\\CONFIG.CFG", cfg)

    def test_config_has_current_module_getters_and_auto_save_debounce(self) -> None:
        cfg = read("local/modules/a7r3_config.c")
        for sym in ("a7r3_display_cal_get_param", "a7r3_lut_view_get_shortcut",
                    "a7r3_dual_hud_get_enabled", "a7r3_wifi5g_get_mode",
                    "a7r3_frame_mask_get_ratio", "a7r3_staple_track_get_enabled"):
            with self.subTest(sym=sym):
                self.assertIn(sym, cfg)
        self.assertIn("1500u", cfg)
        self.assertIn("SDK_CFG_LOAD=", cfg)
        self.assertIn("SDK_CFG_SAVE=", cfg)
        self.assertIn("a7r3_config.c", read("build.ps1"))


class EvDialPort(unittest.TestCase):
    def test_ev_dial_uses_a7r3a_symbol_addresses(self) -> None:
        src = read("local/modules/a7r3_ev_dial.c")
        self.assertIn("#define VU2_EV_SET_BIAS_REAL 0x002c0315UL", src)
        self.assertIn("#define VU2_EV_GET_BIAS_REAL 0x002c03d1UL", src)
        self.assertIn("#define VU2_EV_GET_STEP_REAL 0x002c04a9UL", src)
        self.assertIn("a7r3_input_set_ev_hold_cb", src)
        self.assertIn("a7r3_ev_dial.c", read("build.ps1"))

    def test_ev_dial_is_owned_by_shoot_assist_and_lifecycle_managed(self) -> None:
        entry = read("local/a7r3a_entry.c")
        self.assertNotIn("GATE_EVDIAL", entry)
        self.assertNotIn("want_evdial", entry)
        self.assertIn("a7r3_shoot_assist_install()", entry)
        self.assertIn("case A7R3A_LIFE_EVDIAL:   a7r3_ev_dial_remove();", entry)
        self.assertIn("A7R3A_LIFE_EVDIAL", read("local/a7r3a_lifecycle.h"))
        self.assertIn("WEAK int  a7r3_ev_dial_install(void) { return -1; }",
                      read("local/a7r3a_stubs.c"))

    def test_input_exposes_raw_hold_callback_only_after_shortcuts(self) -> None:
        inp = read("local/core/a7r3_input.c")
        hdr = read("local/core/a7r3_input.h")
        self.assertIn("typedef int (*a7r3_key_raw_cb)(unsigned code, unsigned w1, unsigned w2);", hdr)
        self.assertIn("void a7r3_input_set_ev_hold_cb(a7r3_key_raw_cb cb);", hdr)
        self.assertIn("if (!is_pass && g_ev_hold_cb)", inp)
        self.assertLess(inp.index("if (!is_pass && g_shortcut_cb)"),
                        inp.index("if (!is_pass && g_ev_hold_cb)"))
        self.assertIn("g_ev_hold_cb = NULL;", inp)
        self.assertIn("void a7r3_input_set_ev_hold_cb(a7r3_key_raw_cb cb)", inp)

    def test_ev_hold_menu_row_wired_to_real_module_without_shield_coupling(self) -> None:
        tab = read("local/modules/a7r3_native_tab7.c")
        # EV Hold sits directly under the EV-shield row on page 1.
        self.assertRegex(tab, r"#define\s+PROC_ID_EXT_EV_HOLD_KEY\s+0x7f60\b")
        self.assertIn(
            "DECL_TOGGLE_ITEM(g_ev_hold_row,  STR_SYN_EV_HOLD_T,    STR_SYN_EV_HOLD_LIVE, PROC_ID_EXT_EV_HOLD_KEY)",
            tab,
        )
        self.assertIn(
            "zero_node(&g_p1_nodes[1], node_vptr, g_ev_hold_opt_ptrs, A7R3_EV_HOLD_COUNT, &g_ev_hold_row_props);",
            tab,
        )
        self.assertIn("case PROC_ID_EXT_EV_HOLD_KEY:", tab)
        self.assertIn("if (proc_id == PROC_ID_EXT_EV_HOLD_KEY)\n        return !a7r3_ev_dial_is_ready();", tab)
        self.assertIn("a7r3_ev_dial_apply_hold_key(val);", tab)
        self.assertIn("a7r3_ev_dial_reset();", tab)
        self.assertIn("a7r3_ev_dial_get_hold_key()", tab)
        # Choosing a hold key must not enable or require the physical EV shield.
        ev = read("local/modules/a7r3_ev_dial.c")
        self.assertNotIn("a7r3_input_get_ev_dial_shield()", ev)
        self.assertNotIn("a7r3_input_set_ev_dial_shield(", ev)

    def test_ev_hold_and_lut_view_shortcut_conflict_is_resolved(self) -> None:
        cfg = read("local/modules/a7r3_config.c")
        tab = read("local/modules/a7r3_native_tab7.c")
        self.assertIn("static void cfg_ev_hold_set(int v)", cfg)
        self.assertIn("static void cfg_lut_shortcut_set(int v)", cfg)
        self.assertLess(cfg.index('{ "lut.shortcut"'), cfg.index('{ "ev.hold_key"'))
        self.assertIn("a7r3_ev_dial_set_hold_key(0);", tab)
        self.assertIn("a7r3_lut_view_set_shortcut(0);", tab)


class RemovedExperimentalFeatures(unittest.TestCase):
    def test_old_lcd60_probe_stays_removed_while_v2_rear_lcd_is_lifecycle_owned(self) -> None:
        self.assertFalse((ROOT / "local/modules/a7r3_lcd60_probe.c").exists())
        self.assertFalse((ROOT / "local/modules/a7r3_lcd60_probe.h").exists())
        lifecycle = read("local/a7r3a_lifecycle.h")
        self.assertIn("A7R3A_LIFE_REAR_LCD60", lifecycle)
        self.assertIn("#define A7R3A_LIFE_ALL 0xfffffffu", lifecycle)
        self.assertIn("a7r3_rear_lcd60_remove();", read("local/a7r3a_entry.c"))
        self.assertIn("WEAK int  a7r3_rear_lcd60_install(void) { return -1; }",
                      read("local/a7r3a_stubs.c"))
        self.assertIn('"modules\\a7r3_rear_lcd60.c"', read("build.ps1"))

    def test_direct_drive_dof_menu_entry_is_removed(self) -> None:
        tab = read("local/modules/a7r3_native_tab7.c")
        for needle in ("g_sa_sub_dof", "PROC_ID_EXT_SA_DOF_", "addon_sa_dof",
                       "g_page6_props", "g_p6_ptrs"):
            with self.subTest(needle=needle):
                self.assertNotIn(needle, tab)
        self.assertIn("zero_node(&g_tab7_node, node_vptr, g_tab7_page_ptrs, 5, &g_tab7_props);", tab)
        # Progress-window toggle stays on page 4 instead of disappearing.
        self.assertIn(
            "zero_node(&g_p4_nodes[1], node_vptr, g_sa_prog_opt_ptrs, 2, &g_sa_prog_row_props);",
            tab,
        )

    def test_mask_43_option_removed_while_stored_values_stay_compatible(self) -> None:
        tab = read("local/modules/a7r3_native_tab7.c")
        self.assertNotIn("STR_SYN_MASK_43", tab)
        self.assertNotIn("g_opt_mask_m1", tab)
        self.assertIn("DECL_OPT_REC(g_opt_mask_m2, STR_SYN_MASK_11,      STR_SYN_MASK_G, 0u, 0u, 2u)", tab)
        self.assertIn("DECL_OPT_REC(g_opt_mask_m3, STR_SYN_MASK_235,     STR_SYN_MASK_G, 0u, 0u, 3u)", tab)
        self.assertIn("static struct cmn_setting_node g_mask_mode_nodes[3];", tab)

    def test_trimmed_menu_layout_and_bulb_submenu(self) -> None:
        tab = read("local/modules/a7r3_native_tab7.c")
        for needle in ("g_sa_sub_fm", "g_sa_fm_sava", "g_sa_sub_brk",
                       "g_sa_brk_mode_row", "g_p5_evsh_row", "g_sa_reset_row"):
            with self.subTest(needle=needle):
                self.assertNotIn(needle, tab)
        self.assertIn("static struct cmn_setting_node g_p1_nodes[6];", tab)
        # A2: page 2 gains a sixth row (radial-menu shortcut) after the mask row.
        self.assertIn("static struct cmn_setting_node g_p2_nodes[6];", tab)
        self.assertIn("static struct cmn_setting_node g_p4_nodes[3];", tab)
        self.assertIn("static void *g_p4_ptrs[6] = {", tab)
        self.assertIn("    &g_sub_fb_root, &g_sub_bulb_root, &g_p4_nodes[0],", tab)
        self.assertIn("static struct cmn_setting_node g_p5_nodes[3];", tab)
        self.assertIn("zero_node(&g_page_nodes[4], node_vptr, g_p5_ptrs, 3, &g_page5_props);", tab)
        self.assertIn("zero_node(&g_page_nodes[3], node_vptr, g_p4_ptrs, 6, &g_page4_props);", tab)
        self.assertIn("zero_node(&g_page_nodes[1], node_vptr, g_p2_ptrs, 6, &g_page2_props);", tab)
        # Version row moved from page 2 to page 5.
        self.assertIn("zero_node(&g_p5_nodes[2], node_vptr, NULL, 0, &g_p2_ver_props);", tab)
        self.assertIn("zero_node(&g_p2_nodes[4], node_vptr, g_sub_mask_page_ptrs, 1, &g_sub_mask_root_props);", tab)
        # B门选项 = BULB 14-bit RAW + timed BULB HDR submenu.
        self.assertIn("DECL_SUBMENU_ITEM(g_sub_bulb_root, STR_SYN_BULB_OPT_SUB_T, STR_SYN_BULB_OPT_SUB_G,", tab)
        self.assertIn("zero_node(&g_sub_bulb_nodes[0], node_vptr, g_bulb_opt_ptrs, 2, &g_p1_bulb_props);", tab)
        self.assertIn("zero_node(&g_sub_bulb_nodes[1], node_vptr, g_sub_sa_tb_page_ptrs, 1, &g_sa_sub_tb_props);", tab)
        self.assertIn('case STR_SYN_BULB_OPT_SUB_T:   return "B门选项";', tab)
        self.assertIn("PROC_ID_EXT_BULB_OPT_SUBMENU 0x7f73", tab)


class FrameMaskDrawFixPort(unittest.TestCase):
    def test_local_frame_mask_override_removes_unsafe_paths_and_reapplies(self) -> None:
        src = read("local/modules/a7r3_frame_mask.c")
        self.assertNotIn("/tmp_bt/addon_gd0", src)
        for gate in ("gd1", "gd2", "gd3", "griddraw", "griddraw2",
                     "gridnodraw", "gridnohook", "gridsize"):
            with self.subTest(gate=gate):
                self.assertNotIn('a7r3_file_exists("/tmp_bt/addon_' + gate + '"', src)
        self.assertNotIn("g_pas_grid_set_size(pas_grid", src)
        self.assertNotIn("fm_applied", src)
        self.assertNotIn("if (slot && slot->applied_ratio == ratio", src)
        # Only the product gate /tmp_bt/addon_grid remains (owned by the entry).
        self.assertIn('/tmp_bt/addon_grid ', src)
        self.assertIn("g_lines_set_num(lines, n)", src)
        self.assertIn("g_lines_draw(lines, idx, x, y, w, h)", src)
        self.assertIn("g_sprite_set_color(spr, idx, col)", src)
        self.assertIn("g_set_disp_state(pas_grid, 1)", src)
        self.assertTrue((ROOT / "local/modules/a7r3_frame_mask.c").is_file())

    def test_local_frame_mask_wrapper_preserves_float_bit_patterns(self) -> None:
        src = read("local/modules/a7r3_frame_mask.c")
        self.assertIn("static void fm_draw_lines(void *lines, unsigned idx,\n"
                      "                          uint32_t x, uint32_t y, uint32_t w, uint32_t h)", src)


if __name__ == "__main__":
    unittest.main()
