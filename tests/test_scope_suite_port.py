"""V2.10 live/playback scope port: static integration and lifecycle contracts."""
from __future__ import annotations

from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


class ScopeBackendContract(unittest.TestCase):
    def test_v2_modes_and_optional_readonly_install_are_preserved(self) -> None:
        lv = read("local/modules/a7r3_lv_wave.c")
        pb = read("local/modules/a7r3_pb_wave.c")
        entry = read("local/a7r3a_entry.c")
        self.assertIn("#define A7R3_LV_WAVE_MODE_COUNT 5", read("local/modules/a7r3_lv_wave.h"))
        self.assertIn("#define A7R3_PB_WAVE_MODE_COUNT  5", read("local/modules/a7r3_pb_wave.h"))
        self.assertIn('A7R3_MAP_SHARED, fd, MAP_PHYS >> 12', lv)
        self.assertIn('A7R3_PROT_READ, A7R3_MAP_SHARED, fd, MAP_PHYS >> 12', pb)
        self.assertIn("if (rc != 0 || !a7r3_lv_wave_is_ready())", entry)
        self.assertIn("if (rc != 0 || !a7r3_pb_wave_is_ready())", entry)
        self.assertNotIn('a7r3_file_exists("/tmp_bt/addon_pbwave")', entry)
        self.assertIn("a7r3_lv_wave_tick();", entry)
        self.assertIn("a7r3_pb_wave_tick();", entry)

    def test_live_touch_is_routed_through_installed_playback_scope(self) -> None:
        pb = read("local/modules/a7r3_pb_wave.c")
        self.assertIn("a7r3_input_set_touch_intercept_cb(pb_wave_touch_cb);", pb)
        self.assertIn("a7r3_input_set_pbwave_key_cb(pb_wave_key_cb);", pb)
        self.assertIn("a7r3_lv_wave_handle_touch(", pb)
        inp = read("local/core/a7r3_input.c")
        key = inp.index("if (!is_pass && g_pbwave_key_cb)")
        hold = inp.index("if (!is_pass && g_ev_hold_cb)")
        touch = inp.index("if (g_touch_intercept_cb &&")
        tap = inp.index("if (g_tp_tap_watch &&", touch)
        self.assertLess(key, hold)
        self.assertLess(touch, tap)
        self.assertIn("g_pbwave_key_cb = NULL;", inp)
        self.assertIn("g_touch_intercept_cb = NULL;", inp)
        entry = read("local/a7r3a_entry.c")
        scheduled = entry.split("if ((unsigned)(now - last_wave_ms) >= 100u) {", 1)[1]
        scheduled = scheduled.split("}", 1)[0]
        after = entry.split("if ((unsigned)(now - last_wave_ms) >= 100u) {", 1)[1].split("}", 1)[1]
        self.assertIn("a7r3_pb_wave_tick();", scheduled)
        self.assertNotIn("a7r3_lv_wave_tick();", scheduled)
        self.assertIn("a7r3_lv_wave_tick();", after.split("if (want_grid)", 1)[0])
        self.assertIn("a7r3_audio_pos_set_moved(a7r3_lv_wave_get_mode() != A7R3_LV_WAVE_OFF);",
                      after.split("if (want_grid)", 1)[0])

    def test_missing_newer_ui_is_explicitly_adapted_without_fake_hooks(self) -> None:
        compat = read("local/modules/a7r3_v33_compat.c")
        # A2 replaces the placeholder with the real V2.10 radial-menu module.
        self.assertNotIn("a7r3_radial_menu_is_open", compat)
        self.assertIn("int a7r3_radial_menu_is_open(void)",
                      read("local/modules/a7r3_radial_menu.c"))
        self.assertNotIn("a7r3_dexp_browser_is_open", compat)
        self.assertIn("int a7r3_dexp_browser_is_open(void)",
                      read("local/modules/a7r3_double_exp.c"))
        self.assertIn("int a7r3_disp_has_left_bar(void) { return 1; }", compat)
        hud = read("vendor/upstream-src/modules/a7r3_dual_hud.c")
        self.assertIn("g_real_mode = mode;", hud)
        self.assertIn("int a7r3_dual_hud_get_lcd_mode(void)", hud)

    def test_new_overlay_slots_keep_local_unmap_guard(self) -> None:
        fb = read("local/core/a7r3_fb.c")
        for api in ("a7r3_fb_overlay_set_scaled(", "a7r3_fb_badge_set(",
                    "a7r3_fb_last_ioctl_ms("):
            self.assertIn(api, fb)
        close = fb.split("void a7r3_fb_close(void)", 1)[1].split("a7r3_fb_pack_frame", 1)[0]
        self.assertIn("g_ioctl_installed_once", close)
        self.assertIn("SDK_FB_CLOSE_KEEPMAP=1", close)
        # V2's dead pre-flip helper is not wired to a VDF hook for the generic
        # overlay slots; the VDF hook above the definition contains only
        # explicitly compatible ghost/panel/toast/reticle paths.
        vdf = fb.split("static int vdf_set_entry_hook", 1)[1].split("return g_orig_set_entry", 1)[0]
        self.assertNotIn("g_ov_slot", vdf)
        self.assertNotIn("g_bg_slot", vdf)

    def test_playback_focus_exposes_point_and_movie_context(self) -> None:
        hdr = read("local/modules/a7r3_pb_focus.h")
        src = read("local/modules/a7r3_pb_focus.c")
        self.assertIn("a7r3_pb_focus_get_point(int *cx, int *cy)", hdr)
        self.assertIn("a7r3_pb_focus_is_movie(void)", hdr)
        self.assertIn("int a7r3_pb_focus_get_point(int *cx, int *cy)", src)
        self.assertIn("int a7r3_pb_focus_is_movie(void)", src)
        self.assertIn("a7r3_pb_wave_is_enlarged()", src)
        self.assertIn("a7r3_fb_badge_hide();", src)


class ScopeMenuAndConfig(unittest.TestCase):
    def test_display_menu_preserves_five_pages_and_adds_five_plus_five_modes(self) -> None:
        tab = read("local/modules/a7r3_native_tab7.c")
        self.assertIn("static struct cmn_setting_node g_pbwave_nodes[5];", tab)
        self.assertIn("static struct cmn_setting_node g_lvwave_nodes[5];", tab)
        self.assertIn("zero_node(&g_sub_pbe_nodes[1], node_vptr, g_pbwave_ptrs,  5, &g_pbwave_props);", tab)
        self.assertIn("zero_node(&g_sub_pbe_nodes[3], node_vptr, g_lvwave_ptrs, 5, &g_lvwave_props);", tab)
        self.assertIn("zero_node(&g_sub_pbe_page, node_vptr, g_sub_pbe_ptrs, 4, &g_subpage_props);", tab)
        self.assertIn("static struct cmn_setting_node g_p1_nodes[6];", tab)
        self.assertIn("zero_node(&g_tab7_node, node_vptr, g_tab7_page_ptrs, 5, &g_tab7_props);", tab)
        self.assertEqual(tab.count("if (proc_id == PROC_ID_EXT_LV_WAVE)"), 2)
        self.assertEqual(tab.count("if (proc_id == PROC_ID_EXT_PB_WAVE)"), 2)
        self.assertIn("a7r3_lv_wave_set_mode(0);", tab)
        self.assertIn("a7r3_pb_wave_set_mode(0);", tab)

    def test_both_scope_modes_are_persisted(self) -> None:
        cfg = read("local/modules/a7r3_config.c")
        self.assertIn('{ "pb_wave", 0, A7R3_PB_WAVE_MODE_COUNT - 1, r_one, a7r3_pb_wave_get_mode, a7r3_pb_wave_set_mode }', cfg)
        self.assertIn('{ "lv_wave", 0, A7R3_LV_WAVE_MODE_COUNT - 1, r_one, a7r3_lv_wave_get_mode, a7r3_lv_wave_set_mode }', cfg)

    def test_lifecycle_has_new_scope_and_tears_it_down_before_fb(self) -> None:
        life = read("local/a7r3a_lifecycle.h")
        entry = read("local/a7r3a_entry.c")
        self.assertIn("A7R3A_LIFE_LV_WAVE  = 1u << 23", life)
        self.assertIn("#define A7R3A_LIFE_ALL 0x7ffffffu", life)
        order = life.split("static const unsigned A7R3A_TEARDOWN_ORDER[] = {", 1)[1]
        self.assertLess(order.index("A7R3A_LIFE_LV_WAVE"),
                        order.index("A7R3A_LIFE_FB_HOOK"))
        self.assertLess(order.index("A7R3A_LIFE_PB_WAVE"),
                        order.index("A7R3A_LIFE_LV_WAVE"))
        self.assertIn("case A7R3A_LIFE_LV_WAVE:  a7r3_lv_wave_remove();", entry)

    def test_audio_relocation_follows_live_scope_and_fails_closed(self) -> None:
        audio = read("local/modules/a7r3_audio_pos.c")
        entry = read("local/a7r3a_entry.c")
        life = read("local/a7r3a_lifecycle.h")
        self.assertIn("if (!g_set_pos || !g_get_pos)", audio)
        self.assertIn('a7r3_log_str("SDK_AUDIOPOS=RT_MISS\\n");', audio)
        self.assertIn("if (*g_slot == (unsigned long)(uintptr_t)&hook_act_slot80)", audio)
        self.assertIn("A7R3A_LIFE_AUDIO_POS = 1u << 24", life)
        self.assertIn("live &= ~A7R3A_LIFE_AUDIO_POS;", entry)
        self.assertIn("case A7R3A_LIFE_AUDIO_POS: a7r3_audio_pos_remove();", entry)


if __name__ == "__main__":
    unittest.main()
