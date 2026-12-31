"""A3 focus-bracket port contract (offline static checks).

V2.22's focus-bracket engine + sidebar replace the classic R3 v3.1 engine
while keeping the A7R3A-only safety fixes that were proven on the camera:

* V2 tables: 9 shot counts (5..21) and 10 focus steps (1..10 steps);
* around-focus direction is NOT exposed: it needs the V2 LEXP kernel S2 block
  which the A7R3A FL4 ABI3 does not provide;
* MPR photo grouping defaults OFF until the WriteStillParam offsets are proven;
* install waits up to 500 ms for the worker thread (classic device fix);
* single-line first-shot prompt + 400 ms debounce (classic device fix);
* DEXP MPR notifications are retained.

No camera access is involved.
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TAB7 = "local/modules/a7r3_native_tab7.c"
FOCUS = "local/modules/a7r3_focus_bracket.c"
FOCUS_H = "local/modules/a7r3_focus_bracket.h"
VIEW = "local/modules/a7r3_focus_bracket_view.c"
VIEW_H = "local/modules/a7r3_focus_bracket_view.h"
CONFIG = "local/modules/a7r3_config.c"
CONFIG_H = "local/modules/a7r3_config.h"
INPUT_C = "local/core/a7r3_input.c"
INPUT_H = "local/core/a7r3_input.h"
LIFE = "local/a7r3a_lifecycle.h"
ENTRY = "local/a7r3a_entry.c"
STUBS = "local/a7r3a_stubs.c"
RADIAL = "local/modules/a7r3_radial_menu.c"
LV_WAVE = "local/modules/a7r3_lv_wave.c"


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


def block(text: str, start: str, end: str) -> str:
    """Return the text between the first occurrence of start and the next end."""
    head, sep, tail = text.partition(start)
    if not sep:
        raise AssertionError(f"start not found: {start!r}")
    body, sep2, _ = tail.partition(end)
    if not sep2:
        raise AssertionError(f"end not found after {start!r}: {end!r}")
    return body


def func_body(text: str, signature: str) -> str:
    """Return a C function body starting at its definition line and ending at
    the first line that is exactly '}' (test-friendly for the local style)."""
    idx = text.index(signature)
    tail = text[idx:]
    end = tail.index("\n}\n")
    return tail[: end + 3]


class FocusEngineContract(unittest.TestCase):
    def setUp(self) -> None:
        self.src = read(FOCUS)
        self.hdr = read(FOCUS_H)
        self.stubs = read(STUBS)
        self.view = read(VIEW)

    def test_a7r3a_offsets_match_verified_evidence(self) -> None:
        expected = {
            "VU2_WPH_FOCUS_DRIVE": 0x002E8F0D,
            "VU2_GET_FOCUS_MODE": 0x003D1ACD,
            "VU2_SET_FOCUS_MODE": 0x003D1A2D,
            "VU2_GET_FOCUS_DIST": 0x003D1D45,
            "VU2_START_STILL_CAP": 0x003CE511,
            "VU2_SIRCS_CAPTURE": 0x003CE55F,
            "VU2_STOP_STILL_CAP": 0x003CE699,
            "VU2_CAPTURE_STATUS": 0x003CE801,
            "VU2_START_CAP_UMREM": 0x003CE851,
            "LIBOBJ_PLT0_OFF": 0x000FC450,
            "LIBOBJ_MPR_PREREG_DCF_GOT": 0x0121B6C0,
            "LIBOBJ_MPR_END_GROUP_GOT": 0x0121BDB4,
            "LIBOBJ_MPR_WRITE_STILL_GOT": 0x0121C2F4,
            "LIBOBJ_MPR_ENC_STILL_GOT": 0x0121A7F8,
            "LIBOBJ_MPR_MAKE_WSI_GOT": 0x0121C4D0,
            "LIBMPR_PREREG_DCF_REAL": 0x00872BC1,
            "LIBMPR_END_GROUP_REAL": 0x0086D609,
            "LIBMPR_WRITE_STILL_REAL": 0x0086D56B,
            "LIBMPR_ENC_STILL_REAL": 0x0086D4ED,
            "LIBMPR_MAKE_WSI_REAL": 0x0086D645,
        }
        for name, value in expected.items():
            with self.subTest(name=name):
                self.assertRegex(
                    self.src,
                    rf"#define\s+{name}\s+0x{value:08x}UL",
                )
        # The unused R3 step-focus addresses must not be reintroduced as
        # constants (the header comment may still mention why they are gone).
        self.assertNotRegex(self.src, r"#define\s+VU2_STEP_FOCUS_NEAR")
        self.assertNotRegex(self.src, r"#define\s+VU2_STEP_FOCUS_FAR")

    def test_v2_tables_and_a7r3a_defaults(self) -> None:
        self.assertIn("#define A7R3_FB_SHOTS_COUNT 9", self.hdr)
        self.assertIn("#define A7R3_FB_STEP_COUNT  10", self.hdr)
        self.assertIn(
            "static const unsigned g_shots_table[A7R3_FB_SHOTS_COUNT] = {\n"
            "    5u, 7u, 9u, 11u, 13u, 15u, 17u, 19u, 21u\n"
            "};",
            self.src,
        )
        self.assertIn("static volatile int g_cfg_shots_idx = 2;", self.src)
        self.assertIn("static volatile int g_cfg_step_idx = 1;", self.src)
        self.assertIn("static volatile int g_cfg_dir = 0;", self.src)
        self.assertIn("static volatile int g_cfg_auto_return = 1;", self.src)
        # A7R3A safety default: grouping stays OFF until MPR offsets are proven.
        self.assertIn("static volatile int g_cfg_group_photos = 0;", self.src)
        self.assertIn("static volatile int g_cfg_hud_sticky = 1;", self.src)
        reset = func_body(self.src, "void a7r3_focus_bracket_reset(void)")
        self.assertIn("g_cfg_group_photos = 0;", reset)
        self.assertIn("g_cfg_hud_sticky = 1;", reset)
        self.assertIn("g_cfg_shots_idx = 2;", reset)

    def test_around_direction_is_unreachable_and_unexposed(self) -> None:
        self.assertIn("#define A7R3_FB_DIR_COUNT    2", self.hdr)
        self.assertIn("#define A7R3_FB_DIR_AROUND   2", self.hdr)
        # set_dir clamps to the two exposed directions, so around can never be
        # selected through the menu or CONFIG.CFG.
        self.assertIn("g_cfg_dir = clamp_idx(dir, A7R3_FB_DIR_COUNT);", self.src)
        tab = read(TAB7)
        self.assertNotIn("g_opt_fb_dir_around", tab)
        self.assertNotIn("STR_SYN_FB_DIR_AROUND", tab)
        self.assertNotIn("围绕焦点", tab)
        self.assertIn("static struct cmn_setting_node g_fb_dir_nodes[2];", tab)

    def test_thread_start_fix_is_preserved(self) -> None:
        self.assertIn(
            "for (spin = 0u; spin < 100u && !g_fb_thread_running; spin++)\n"
            "                a7r3_nanosleep_ms(5u);",
            self.src,
        )
        self.assertIn(
            'a7r3_log_hex("SDK_FB_THREAD_RUNNING=", (unsigned long)g_fb_thread_running);',
            self.src,
        )
        ready = func_body(self.src, "int a7r3_focus_bracket_is_ready(void)")
        self.assertIn("return g_fb_ready && g_fb_thread_running;", ready)

    def test_single_line_first_prompt_and_400ms_debounce(self) -> None:
        wait = block(
            self.src,
            "static int wait_user_first_shot(unsigned *out_first_shots)",
            "static int step_focus_pulse_settled",
        )
        self.assertIn(
            'mpos = fmt_str(msg, mpos, (unsigned)sizeof(msg), " FOCUS #1 PRESS SHUTTER");',
            wait,
        )
        self.assertIn('a7r3_log_hex("SDK_FB_TOAST_FIRST=", 1UL);', wait)
        self.assertIn("(unsigned)(a7r3_now_ms() - t_show) >= 400u", wait)
        # The 2026-12-27 device regression: two-line prompt was not visible.
        self.assertNotIn("PRESS SHUTTER TO START", wait)

    def test_dexp_notifications_and_mpr_hooks_are_retained(self) -> None:
        self.assertIn('#include "a7r3_double_exp.h"', self.src)
        self.assertIn("a7r3_dexp_note_prereg(mpr_if, mmgr_id,", self.src)
        self.assertIn("a7r3_dexp_on_write_still(mpr_if);", self.src)
        self.assertIn("install_mpr_group_hooks();", self.src)
        self.assertIn("remove_mpr_group_hooks();", self.src)
        self.assertIn("(g_cfg_group_photos && (g_grp_hooked || g_ws_hooked)) ? 1 : 0", self.src)

    def test_sa_busy_guard_covers_view_start(self) -> None:
        self.assertIn('#include "a7r3_shoot_assist.h"', self.src)
        start = block(
            self.src,
            "void a7r3_focus_bracket_start_or_stop(void)",
            "int a7r3_focus_bracket_get_shots_idx(void)",
        )
        self.assertIn("if (a7r3_shoot_assist_is_busy()) {", start)
        # A running sequence can still be cancelled.
        self.assertLess(start.index("if (g_fb_running)"), start.index("a7r3_shoot_assist_is_busy"))

    def test_auto_review_uses_the_local_native_manager_bridge(self) -> None:
        self.assertIn(
            "a7r3_native_tab7_get_native_value(A7R3_NATIVE_PROC_AUTO_REVIEW, &cur)",
            self.src,
        )
        self.assertIn(
            "a7r3_native_tab7_set_native_value(A7R3_NATIVE_PROC_AUTO_REVIEW,",
            self.src,
        )
        self.assertIn("fb_disable_auto_review();", self.src)
        self.assertIn("fb_restore_auto_review();", self.src)

    def test_around_lexp_call_is_a_weak_noop(self) -> None:
        self.assertIn("extern void a7r3_long_exp_set_s2_on_block(int on);", self.src)
        self.assertNotIn('#include "a7r3_long_exp.h"', self.src)
        self.assertIn(
            "WEAK void a7r3_long_exp_set_s2_on_block(int on) { (void)on; }",
            self.stubs,
        )

    def test_new_public_api_is_declared_and_weak_stubbed(self) -> None:
        for proto in (
            "int  a7r3_focus_bracket_get_shots_count(void);",
            "int  a7r3_focus_bracket_get_shots_count_at(int idx);",
            "int  a7r3_focus_bracket_get_hud_sticky(void);",
            "void a7r3_focus_bracket_set_hud_sticky(int on);",
            "int  a7r3_focus_bracket_get_done_count(void);",
            "int  a7r3_focus_bracket_get_total_count(void);",
        ):
            with self.subTest(proto=proto):
                self.assertIn(proto, self.hdr)
        for fn in (
            "get_shots_count",
            "get_shots_count_at",
            "get_hud_sticky",
            "set_hud_sticky",
            "get_done_count",
            "get_total_count",
        ):
            with self.subTest(stub=fn):
                self.assertRegex(
                    self.stubs,
                    rf"WEAK\s+[a-z ]+\s+a7r3_focus_bracket_{fn}\s*\(",
                )


class FocusMenuContract(unittest.TestCase):
    def setUp(self) -> None:
        self.tab = read(TAB7)

    def test_proc_ids_and_is_fb_proc(self) -> None:
        expected = {
            "PROC_ID_EXT_FB_SUBMENU": 0x7F6C,
            "PROC_ID_EXT_FB_START": 0x7F6D,
            "PROC_ID_EXT_FB_SHOTS": 0x7F6E,
            "PROC_ID_EXT_FB_STEP": 0x7F6F,
            "PROC_ID_EXT_FB_DIR": 0x7F70,
            "PROC_ID_EXT_FB_RETURN": 0x7F71,
            "PROC_ID_EXT_FB_GROUP": 0x7F72,
            "PROC_ID_EXT_FB_HUD": 0x7F7D,
            "PROC_ID_EXT_FB_SHORTCUT": 0x7F7E,
            "PROC_ID_EXT_FB_VIEW_OPEN": 0x7F7F,
        }
        for name, value in expected.items():
            with self.subTest(name=name):
                self.assertRegex(
                    self.tab,
                    rf"#define\s+{name}\s+0x{value:x}\b",
                )
        self.assertRegex(self.tab, r"#define\s+PROC_ID_EXT_MAX\s+0x7f7f\b")
        is_fb = block(self.tab, "static int is_fb_proc(int proc_id)", "static int is_lutview_proc")
        self.assertIn("PROC_ID_EXT_FB_SUBMENU && proc_id <= PROC_ID_EXT_FB_GROUP", is_fb)
        self.assertIn("PROC_ID_EXT_FB_HUD && proc_id <= PROC_ID_EXT_FB_VIEW_OPEN", is_fb)

    def test_focus_strings_are_unique_in_range_and_avoid_other_blocks(self) -> None:
        ids: dict[str, int] = {}
        for m in re.finditer(
            r"#define\s+(STR_SYN_[A-Z0-9_]+)\s+(0x[0-9a-fA-F]+)u?", self.tab
        ):
            value = int(m.group(2), 16)
            self.assertNotIn(value, ids.values(), f"duplicate string id {value:#x}")
            ids[m.group(1)] = value
        expected = {
            "STR_SYN_FB_SUB_T": 0x7F0101D4,
            "STR_SYN_FB_GRP_G": 0x7F0101F5,
            "STR_SYN_FB_HUD_T": 0x7F0104E2,
            "STR_SYN_FB_HUD_G": 0x7F0104E3,
            "STR_SYN_FB_KEY_T": 0x7F0104E4,
            "STR_SYN_FB_KEY_G": 0x7F0104E5,
            "STR_SYN_FB_OPEN_T": 0x7F0104E6,
            "STR_SYN_FB_OPEN_G": 0x7F0104E7,
            "STR_SYN_FB_SHOTS_BASE": 0x7F010540,
            "STR_SYN_FB_STEP_BASE": 0x7F010550,
        }
        for name, value in expected.items():
            with self.subTest(name=name):
                self.assertEqual(ids.get(name), value)
        for name, value in ids.items():
            if name.startswith("STR_SYN_FB_"):
                self.assertLessEqual(value, 0x7F0107FF, name)
        # 9 shot labels + 10 step labels must not collide with the old
        # DEXP block (0x500..0x53f) or any earlier feature block.
        occupied = [
            (0x7F010100, 0x7F010141, "LUT rows"),
            (0x7F010168, 0x7F01016F, "LUTVIEW_KEY"),
            (0x7F010170, 0x7F010172, "LUTVIEW_SIDE"),
            (0x7F010180, 0x7F010194, "LUT strength"),
            (0x7F0101A8, 0x7F0101B1, "LUT pack"),
            (0x7F0101C0, 0x7F0101C6, "PBE"),
            (0x7F010220, 0x7F010226, "DCAL presets"),
            (0x7F010240, 0x7F01027D, "DCAL levels"),
            (0x7F010280, 0x7F0102C4, "LUT Detail"),
            (0x7F010300, 0x7F010309, "EV hold"),
            (0x7F010320, 0x7F010329, "EV hold base"),
            (0x7F010500, 0x7F01053F, "DEXP block"),
        ]
        for name, value in ids.items():
            if not name.startswith("STR_SYN_FB_"):
                continue
            for lo, hi, label in occupied:
                with self.subTest(name=name, span=label):
                    self.assertFalse(lo <= value < hi, f"{name}={value:#x} in {label}")
        self.assertRegex(self.tab, r"#define\s+STR_SYN_FB_SHOTS_BASE\s+0x7f010540u")
        self.assertRegex(self.tab, r"#define\s+STR_SYN_FB_STEP_BASE\s+0x7f010550u")

    def test_v2_labels_and_wording(self) -> None:
        self.assertIn(
            '"5张", "7张", "9张", "11张", "13张", "15张", "17张", "19张", "21张"',
            self.tab,
        )
        self.assertIn(
            '"1 步", "2 步", "3 步", "4 步", "5 步",\n'
            '        "6 步", "7 步", "8 步", "9 步", "10 步"',
            self.tab,
        )
        for case in (
            'case STR_SYN_FB_SUB_T:    return "包围对焦设置";',
            'case STR_SYN_FB_START_G:\n'
            '        return "返回取景页并提示等待按快门，对好焦点按快门后自动开始包围对焦";',
            'case STR_SYN_FB_SHOTS_T:  return "拍摄张数";',
            'case STR_SYN_FB_STEP_T:   return "对焦步幅";',
            'case STR_SYN_FB_DIR_T:    return "步进方向";',
            'case STR_SYN_FB_DIR_G:    return "设置对焦点移动方向：由近到远或由远到近";',
            'case STR_SYN_FB_RET_T:    return "拍完回原点";',
            'case STR_SYN_FB_GRP_T:    return "照片以组显示";',
            'case STR_SYN_FB_HUD_T:    return "拍摄时状态常驻";',
            'case STR_SYN_FB_KEY_T:    return "浮窗快捷键";',
            'case STR_SYN_FB_OPEN_T:   return "打开包围对焦浮窗";',
        ):
            with self.subTest(case=case.splitlines()[0]):
                self.assertIn(case, self.tab)
        self.assertNotIn("经典对焦包围", self.tab)
        self.assertNotIn("旧 R3 版", self.tab)

    def test_two_page_submenu_layout(self) -> None:
        self.assertIn("static struct cmn_setting_node g_sub_fb_p2_nodes[3];", self.tab)
        self.assertIn("static struct cmn_setting_node g_sub_fb_pages[2];", self.tab)
        self.assertIn(
            "static void *g_sub_fb_page_ptrs[2] = { &g_sub_fb_pages[0], &g_sub_fb_pages[1] };",
            self.tab,
        )
        self.assertIn("DECL_TOGGLE_ITEM(g_fb_hud,", self.tab)
        self.assertIn("DECL_TOGGLE_ITEM(g_fb_key,", self.tab)
        self.assertIn("DECL_EXEC_ITEM  (g_fb_open,", self.tab)
        p1 = [
            r"g_fb_start_props",
            r"g_fb_shots_ptrs",
            r"g_fb_step_ptrs",
            r"g_fb_dir_ptrs",
            r"g_fb_grp_opt_ptrs",
            r"g_fb_ret_opt_ptrs",
        ]
        for idx, needle in enumerate(p1):
            with self.subTest(page1_row=idx):
                self.assertRegex(
                    self.tab,
                    rf"zero_node\(&g_sub_fb_p1_nodes\[{idx}\][^\n]*{needle}",
                )
        p2 = [r"g_fb_hud_opt_ptrs", r"g_fb_keyopt_ptrs", r"&g_fb_open_props"]
        for idx, needle in enumerate(p2):
            with self.subTest(page2_row=idx):
                self.assertRegex(
                    self.tab,
                    rf"zero_node\(&g_sub_fb_p2_nodes\[{idx}\][^\n]*{needle}",
                )
        self.assertRegex(
            self.tab,
            r"zero_node\(&g_sub_fb_pages\[0\], node_vptr, g_sub_fb_p1_ptrs, 6, &g_subpage_props\);",
        )
        self.assertRegex(
            self.tab,
            r"zero_node\(&g_sub_fb_pages\[1\], node_vptr, g_sub_fb_p2_ptrs, 3, &g_subpage_props\);",
        )
        self.assertRegex(
            self.tab,
            r"zero_node\(&g_sub_fb_root, node_vptr, g_sub_fb_page_ptrs, 2, &g_sub_fb_root_props\);",
        )
        self.assertRegex(
            self.tab,
            r"init_seq_opt_table\(node_vptr, g_fb_keyopt_recs, g_fb_keyopt_props,\s*"
            r"g_fb_keyopt_nodes, g_fb_keyopt_ptrs,\s*"
            r"A7R3_FBVIEW_SHORTCUT_COUNT, STR_SYN_LUTVIEW_KEY_BASE,\s*STR_SYN_FB_KEY_G\);",
        )
        # Page 4 entry position is unchanged.
        self.assertIn("    &g_sub_fb_root, &g_sub_bulb_root, &g_p4_nodes[0],", self.tab)

    def test_getters_setters_exec_reset_and_grayout(self) -> None:
        self.assertIn(
            "case PROC_ID_EXT_FB_HUD:\n"
            "            *out_val = a7r3_focus_bracket_get_hud_sticky() ? 0 : 1;",
            self.tab,
        )
        self.assertIn(
            "case PROC_ID_EXT_FB_SHORTCUT:\n"
            "            *out_val = a7r3_focus_bracket_view_get_shortcut();",
            self.tab,
        )
        self.assertIn("a7r3_focus_bracket_set_hud_sticky(val == 0 ? 1 : 0);", self.tab)
        self.assertIn("a7r3_focus_bracket_view_set_shortcut(val);", self.tab)
        self.assertRegex(
            self.tab,
            r"case PROC_ID_EXT_FB_VIEW_OPEN:\s+"
            r"a7r3_focus_bracket_view_request_open_from_menu\(\);",
        )
        self.assertIn("a7r3_focus_bracket_view_reset();", self.tab)
        self.assertGreaterEqual(
            self.tab.count("proc_id == PROC_ID_EXT_FB_VIEW_OPEN) &&"), 2
        )
        # FB shortcut clears every other owner of the same physical key.
        parts = self.tab.split("case PROC_ID_EXT_FB_SHORTCUT:")
        self.assertEqual(len(parts), 3)
        fb_set = parts[2].split("case PROC_ID_EXT_LUTVIEW_KEY:", 1)[0]
        for callee in (
            "a7r3_lut_view_set_shortcut(A7R3_LUTVIEW_SHORTCUT_OFF)",
            "a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_OFF)",
            "a7r3_ev_dial_set_hold_key(A7R3_EV_HOLD_OFF)",
            "a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF)",
        ):
            with self.subTest(callee=callee):
                self.assertIn(callee, fb_set)
        # Conversely, picking the same key for LUT / EV hold / radial / DCAL
        # releases the focus-bracket sidebar.
        self.assertGreaterEqual(
            self.tab.count("a7r3_focus_bracket_view_set_shortcut(A7R3_FBVIEW_SHORTCUT_OFF)"),
            4,
        )


class FocusConfigContract(unittest.TestCase):
    def setUp(self) -> None:
        self.cfg = read(CONFIG)
        self.hdr = read(CONFIG_H)

    def test_fb_keys_and_ready_gate(self) -> None:
        self.assertIn('#include "a7r3_focus_bracket.h"', self.cfg)
        self.assertIn('#include "a7r3_focus_bracket_view.h"', self.cfg)
        self.assertRegex(
            self.cfg,
            r"static int cfg_fbview_ready\(void\)\s*\{\s*"
            r"return a7r3_focus_bracket_is_ready\(\) && a7r3_focus_bracket_view_is_ready\(\);\s*\}",
        )
        for key in (
            "fb.shots",
            "fb.step",
            "fb.dir",
            "fb.return",
            "fb.group",
            "fb.hud",
            "fb.shortcut",
        ):
            with self.subTest(key=key):
                self.assertIn(f'{{ "{key}",', self.cfg)
        self.assertIn('{ "fb.dir", 0, A7R3_FB_DIR_COUNT - 1,', self.cfg)
        self.assertIn(
            '{ "fb.shortcut", 0, A7R3_FBVIEW_SHORTCUT_COUNT - 1, cfg_fbview_ready, '
            "a7r3_focus_bracket_view_get_shortcut, cfg_fb_shortcut_set }",
            self.cfg,
        )
        self.assertIn("static void cfg_fb_shortcut_set(int v)", self.cfg)

    def test_shortcut_conflicts_are_resolved_in_both_directions(self) -> None:
        fb_set = func_body(self.cfg, "static void cfg_fb_shortcut_set(int v)")
        for callee in (
            "a7r3_lut_view_set_shortcut(A7R3_LUTVIEW_SHORTCUT_OFF)",
            "a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_OFF)",
            "a7r3_ev_dial_set_hold_key(A7R3_EV_HOLD_OFF)",
            "a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF)",
            "a7r3_focus_bracket_view_set_shortcut(v)",
        ):
            with self.subTest(callee=callee):
                self.assertIn(callee, fb_set)
        for fn in (
            "cfg_dcal_shortcut_set",
            "cfg_ev_hold_set",
            "cfg_lut_shortcut_set",
            "cfg_radial_shortcut_set",
        ):
            with self.subTest(fn=fn):
                body = func_body(self.cfg, "static void " + fn + "(int v)")
                self.assertIn("cfg_fbview_ready()", body)
                self.assertIn(
                    "a7r3_focus_bracket_view_set_shortcut(A7R3_FBVIEW_SHORTCUT_OFF)",
                    body,
                )
        self.assertIn("SDK_CFG_FBVIEW_CONFLICT_FIX=", self.cfg)

    def test_autosave_avoids_focus_running_and_view_open(self) -> None:
        tick = func_body(self.cfg, "void a7r3_config_tick(void)")
        self.assertIn("a7r3_focus_bracket_is_running()", tick)
        self.assertIn("a7r3_focus_bracket_view_is_open()", tick)
        self.assertIn("void a7r3_config_mark_dirty(void)", self.cfg)
        self.assertIn("void a7r3_config_mark_dirty(void);", self.hdr)
        dirty = func_body(self.cfg, "void a7r3_config_mark_dirty(void)")
        self.assertIn("g_last_scan_ms = 0u;", dirty)


class FocusWiringContract(unittest.TestCase):
    def test_input_fbview_callback_and_passive_sensor(self) -> None:
        hdr = read(INPUT_H)
        inp = read(INPUT_C)
        self.assertIn("void a7r3_input_set_fbview_cb(a7r3_key_intercept_cb cb);", hdr)
        self.assertIn("static inline int a7r3_input_is_passive_sensor(unsigned code)", hdr)
        self.assertIn("void a7r3_input_set_fbview_cb(a7r3_key_intercept_cb cb)", inp)
        # V2 order: DEXP -> FB view -> radial.
        self.assertLess(
            inp.index("if (!is_pass && g_dexp_key_cb)"),
            inp.index("if (!is_pass && g_fbview_cb)"),
        )
        self.assertLess(
            inp.index("if (!is_pass && g_fbview_cb)"),
            inp.index("if (!is_pass && g_radial_cb)"),
        )
        self.assertIn("g_fbview_cb = NULL;", inp)
        self.assertIn("g_fbview_cb = cb;", inp)
        self.assertIn("a7r3_input_is_passive_sensor(code)", read(VIEW))

    def test_view_module_is_real_and_wired(self) -> None:
        view = read(VIEW)
        self.assertIn("int a7r3_focus_bracket_view_install(void)", view)
        self.assertIn("a7r3_input_set_fbview_cb(fbview_shortcut_cb);", view)
        self.assertIn("a7r3_input_set_fbview_cb(NULL);", view)
        self.assertIn("a7r3_fb_install_ioctl_hook()", view)
        self.assertIn("a7r3_config_mark_dirty();", view)
        self.assertIn('#include "a7r3_focus_bracket_font.h"', view)
        self.assertIn(
            "Auto-generated by tools/gen_fb_view_font.py",
            read("local/modules/a7r3_focus_bracket_font.h"),
        )
        for fn in (
            "install",
            "remove",
            "is_ready",
            "is_open",
            "request_open_from_menu",
            "force_close",
            "get_shortcut",
            "set_shortcut",
            "reset",
            "tick",
        ):
            with self.subTest(fn=fn):
                self.assertRegex(
                    read(STUBS),
                    rf"WEAK\s+[a-z ]+\s+a7r3_focus_bracket_view_{fn}\s*\(",
                )

    def test_lifecycle_entry_tick_and_teardown(self) -> None:
        life = read(LIFE)
        entry = read(ENTRY)
        self.assertRegex(life, r"A7R3A_LIFE_FB_VIEW\s*=\s*1u << 27")
        self.assertIn("#define A7R3A_LIFE_ALL 0xfffffffu", life)
        order = block(life, "static const unsigned A7R3A_TEARDOWN_ORDER[] = {", "};")
        for earlier, later in (
            ("A7R3A_LIFE_FB_VIEW", "A7R3A_LIFE_FOCUS_BRACKET"),
            ("A7R3A_LIFE_FB_VIEW", "A7R3A_LIFE_INPUT"),
            ("A7R3A_LIFE_FB_VIEW", "A7R3A_LIFE_FB_HOOK"),
            ("A7R3A_LIFE_FB_VIEW", "A7R3A_LIFE_FB_OPEN"),
        ):
            with self.subTest(earlier=earlier, later=later):
                self.assertLess(order.index(earlier), order.index(later))
        self.assertIn("case A7R3A_LIFE_FB_VIEW:  a7r3_focus_bracket_view_remove(); break;", entry)
        self.assertIn('#include "a7r3_focus_bracket_view.h"', entry)
        install = block(entry, "/* V2 focus-bracket sidebar:", "/* V2.10 in-camera double exposure")
        self.assertIn("if (live & A7R3A_LIFE_FOCUS_BRACKET) {", install)
        self.assertIn("rc = a7r3_focus_bracket_view_install();", install)
        self.assertIn("live |= A7R3A_LIFE_FB_VIEW;", install)
        self.assertIn("live &= ~A7R3A_LIFE_FB_VIEW;", install)
        self.assertIn("a7r3_focus_bracket_view_remove();", install)
        self.assertIn("if (live & A7R3A_LIFE_FB_VIEW)", entry)
        self.assertIn("a7r3_focus_bracket_view_tick();", entry)
        self.assertLess(
            entry.index("rc = a7r3_focus_bracket_install();"),
            entry.index("rc = a7r3_focus_bracket_view_install();"),
        )
        self.assertLess(
            entry.index("rc = a7r3_focus_bracket_view_install();"),
            entry.index("rc = a7r3_dexp_install();"),
        )

    def test_radial_slot4_and_lv_wave_coexistence(self) -> None:
        radial = read(RADIAL)
        ready = block(
            radial,
            "static int radial_sector_ready(int sec)",
            "static int radial_sector_selectable(int sec)",
        )
        self.assertIn("a7r3_focus_bracket_is_ready()", ready)
        self.assertIn("a7r3_focus_bracket_view_is_ready()", ready)
        self.assertIn("case 4: return (A7R3_FEAT_FOCUS_BRACKET &&", ready)
        lv = read(LV_WAVE)
        self.assertIn('#include "a7r3_focus_bracket_view.h"', lv)
        hide = block(lv, "if (a7r3_radial_menu_is_open() ||", "g_ui_settle_until_ms = now + LV_UI_SETTLE_MS;")
        self.assertIn("a7r3_focus_bracket_view_is_open()", hide)

    def test_build_includes_view_and_keeps_bom_crlf(self) -> None:
        build = read("build.ps1")
        self.assertIn('"modules\\a7r3_focus_bracket.c"', build)
        self.assertIn('"modules\\a7r3_focus_bracket_view.c"', build)
        raw = (ROOT / "build.ps1").read_bytes()
        self.assertTrue(raw.startswith(b"\xef\xbb\xbf"))
        self.assertNotIn(b"\n", raw.replace(b"\r\n", b""))


if __name__ == "__main__":
    unittest.main()
