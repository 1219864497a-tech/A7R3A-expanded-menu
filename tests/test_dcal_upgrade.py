"""P1-1 display-calibration upgrade: static + host regression tests.

Covers the legacy five axes / six presets (including their old numeric
indices, -30..+30 ranges and CONFIG.CFG keys), the four new axes (hue and
R/G/B gain), the expanded native menu's PROC/STR allocation, the live
sidebar lifecycle (open from menu, hold shortcut, Fn compare, S1 exit,
ENTER confirm, MENU cancel, auto-yield, remove) and the old-config defaults.

The host part compiles the real local/modules/a7r3_display_cal.c against fake
sys/fb/input/draw shims with zig; it never touches a camera, USB, Flash or
Backup.  The harness lives under build/agent-dcal/test-tmp (not a shared
build input) and is overwritten on each run.
"""
from __future__ import annotations

import os
import re
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
H = "local/modules/a7r3_display_cal.h"
C = "local/modules/a7r3_display_cal.c"
TAB7 = "local/modules/a7r3_native_tab7.c"
CFG = "local/modules/a7r3_config.c"
STUBS = "local/a7r3a_stubs.c"


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8", errors="replace")


def int_defines(text: str) -> dict[str, int]:
    out: dict[str, int] = {}
    for m in re.finditer(
        r"^\s*#define\s+([A-Z0-9_]+)\s+\(?\s*(-?(?:0x[0-9A-Fa-f]+|\d+))",
        text,
        re.MULTILINE,
    ):
        out[m.group(1)] = int(m.group(2), 0)
    return out


OLD_PARAMS = ["TEMP", "TINT", "SAT", "CONTRAST", "GAMMA"]
NEW_PARAMS = ["HUE", "RGAIN", "GGAIN", "BGAIN"]
ALL_PARAMS = OLD_PARAMS + NEW_PARAMS
NEW_PROCS = {
    # SA2 uses 0x7f41..0x7f63; the dcal block was moved above it (0x7f64..).
    "PROC_ID_EXT_DCAL_HUE": 0x7F64,
    "PROC_ID_EXT_DCAL_RGAIN": 0x7F65,
    "PROC_ID_EXT_DCAL_GGAIN": 0x7F66,
    "PROC_ID_EXT_DCAL_BGAIN": 0x7F67,
    "PROC_ID_EXT_DCAL_OPEN": 0x7F68,
    "PROC_ID_EXT_DCAL_SHORTCUT": 0x7F69,
    "PROC_ID_EXT_DCAL_SIDE": 0x7F6A,
    "PROC_ID_EXT_DCAL_S1": 0x7F6B,
}
NEW_STRS = {
    "STR_SYN_DCAL_HUE_T": 0x7F0102C4,
    "STR_SYN_DCAL_HUE_G": 0x7F0102C5,
    "STR_SYN_DCAL_RGAIN_T": 0x7F0102C6,
    "STR_SYN_DCAL_RGAIN_G": 0x7F0102C7,
    "STR_SYN_DCAL_GGAIN_T": 0x7F0102C8,
    "STR_SYN_DCAL_GGAIN_G": 0x7F0102C9,
    "STR_SYN_DCAL_BGAIN_T": 0x7F0102CA,
    "STR_SYN_DCAL_BGAIN_G": 0x7F0102CB,
    "STR_SYN_DCAL_OPEN_T": 0x7F0102CC,
    "STR_SYN_DCAL_OPEN_G": 0x7F0102CD,
    "STR_SYN_DCAL_KEY_T": 0x7F0102CE,
    "STR_SYN_DCAL_KEY_G": 0x7F0102CF,
    "STR_SYN_DCAL_SIDE_T": 0x7F0102D0,
    "STR_SYN_DCAL_SIDE_G": 0x7F0102D1,
    "STR_SYN_DCAL_S1_T": 0x7F0102D2,
    "STR_SYN_DCAL_S1_G": 0x7F0102D3,
    "STR_SYN_DCAL_KEY_BASE": 0x7F0102D4,
    "STR_SYN_DCAL_SIDE_BASE": 0x7F0102DB,
}

# Spans owned by earlier features / other dcal strings (start, end-exclusive).
OCCUPIED_STR_SPANS = {
    "LUT rows": (0x7F010100, 0x7F010141),
    "LUTVIEW_KEY": (0x7F010168, 0x7F01016F),
    "LUTVIEW_SIDE": (0x7F010170, 0x7F010172),
    "LUT strength": (0x7F010180, 0x7F010194),
    "LUT pack": (0x7F0101A8, 0x7F0101B1),
    "PBE": (0x7F0101C0, 0x7F0101C6),
    "DCAL presets": (0x7F010220, 0x7F010226),
    "DCAL levels": (0x7F010240, 0x7F01027D),
    "LUT Detail": (0x7F010280, 0x7F0102C4),
    "EV hold": (0x7F010300, 0x7F010309),
    "EV hold base": (0x7F010320, 0x7F010329),
}


class DcalUpgradeStatic(unittest.TestCase):
    def setUp(self) -> None:
        self.header = read(H)
        self.src = read(C)
        self.tab = read(TAB7)
        self.cfg = read(CFG)
        self.hd = int_defines(self.header)

    # ---- public header contract ------------------------------------------------
    def test_old_five_axis_indices_are_unchanged(self) -> None:
        for i, name in enumerate(OLD_PARAMS):
            self.assertEqual(self.hd["A7R3_DCAL_PARAM_" + name], i)

    def test_new_four_axes_exist_after_legacy_five(self) -> None:
        for i, name in enumerate(NEW_PARAMS):
            self.assertEqual(self.hd["A7R3_DCAL_PARAM_" + name], 5 + i)
        self.assertEqual(self.hd["A7R3_DCAL_PARAM_COUNT"], 9)
        for name in ALL_PARAMS:
            self.assertIn("A7R3_DCAL_PARAM_" + name, self.src)

    def test_legacy_slider_range_is_kept_for_all_nine_axes(self) -> None:
        self.assertEqual(self.hd["A7R3_DCAL_SLIDER_MIN"], -30)
        self.assertEqual(self.hd["A7R3_DCAL_SLIDER_MAX"], 30)
        self.assertEqual(self.hd["A7R3_DCAL_SLIDER_STEPS"], 61)

    def test_presets_are_still_the_old_six_and_new_axes_are_neutral(self) -> None:
        self.assertEqual(self.hd["A7R3_DCAL_PRESET_COUNT"], 6)
        self.assertEqual(self.hd["A7R3_DCAL_PRESET_CUSTOM"], 0)
        self.assertEqual(self.hd["A7R3_DCAL_PRESET_APPLE_P3"], 2)
        block = self.src.split("g_preset_params[", 1)[1].split("};", 1)[0]
        rows = []
        for m in re.finditer(r"\{([^{}]*)\}", block):
            rows.append([int(x) for x in re.findall(r"-?\d+", m.group(1))])
        self.assertEqual(len(rows), 6)
        for r in rows:
            self.assertEqual(len(r), 9)
            self.assertEqual(r[5:], [0, 0, 0, 0])
        self.assertEqual(rows[0], [0] * 9)
        self.assertEqual(rows[2][:5], [10, 3, 5, 4, 4])  # default Apple P3
        self.assertEqual(rows[5][:5], [0, 0, -14, 2, 0])
        # default g_params literal keeps the legacy default and zero new axes
        m = re.search(r"static int g_params\[A7R3_DCAL_PARAM_COUNT\]\s*=\s*\{([^}]*)\}", self.src)
        self.assertIsNotNone(m)
        self.assertEqual([int(x) for x in re.findall(r"-?\d+", m.group(1))],
                         [10, 3, 5, 4, 4, 0, 0, 0, 0])

    def test_sidebar_settings_defaults_and_ranges(self) -> None:
        self.assertEqual(self.hd["A7R3_DCAL_SHORTCUT_OFF"], 0)
        self.assertEqual(self.hd["A7R3_DCAL_SHORTCUT_FN"], 1)
        self.assertEqual(self.hd["A7R3_DCAL_SHORTCUT_COUNT"], 7)
        self.assertEqual(self.hd["A7R3_DCAL_SIDE_LEFT"], 0)
        self.assertEqual(self.hd["A7R3_DCAL_SIDE_RIGHT"], 1)
        self.assertEqual(self.hd["A7R3_DCAL_SIDE_COUNT"], 2)
        self.assertIn("static int g_shortcut_mode = A7R3_DCAL_SHORTCUT_OFF;", self.src)
        self.assertIn("static int g_side = A7R3_DCAL_SIDE_LEFT;", self.src)
        self.assertIn("static int g_s1_exit = 1;", self.src)

    # ---- verified A7R3A backend stays untouched -------------------------------
    def test_vph_layout_and_legacy_math_are_preserved(self) -> None:
        self.assertIn("#define VPH_PA       0x00F3445000UL", self.src)
        self.assertIn("0x300", self.src)
        self.assertIn("0x400", self.src)
        self.assertIn("ch * 0x50", self.src)
        self.assertIn("A7R3_DCAL_PARAM_GAMMA", self.src)
        self.assertIn("A7R3_DCAL_PARAM_CONTRAST", self.src)
        self.assertIn("A7R3_DCAL_PARAM_TEMP", self.src)
        self.assertIn("A7R3_DCAL_PARAM_TINT", self.src)
        self.assertIn("A7R3_DCAL_PARAM_SAT", self.src)
        # same A7R3A display-mode heuristic (not the R3 device address)
        self.assertIn("a == 0x00008010u && b == 0x02ff02ffu", self.src)
        self.assertIn("a == 0x0000a010u && b == 0x03bf03bfu", self.src)
        self.assertNotIn("0x04399000", self.src)
        self.assertNotIn("0xA8Cu", self.src)
        # legacy gamma/contrast curve formula and legacy RGB matrix formula
        self.assertIn("d_pow(2.0, -(double)g_params[A7R3_DCAL_PARAM_GAMMA] * 0.015)", self.src)
        self.assertIn("double ck = (double)g_params[A7R3_DCAL_PARAM_CONTRAST] * 0.035;", self.src)
        self.assertIn("double sat = 1.0 + (double)g_params[A7R3_DCAL_PARAM_SAT] * 0.025;", self.src)
        self.assertIn("double tint = (double)g_params[A7R3_DCAL_PARAM_TINT];", self.src)

    def test_new_axes_use_r3_q29_hue_basis_and_rgb_gain(self) -> None:
        for token in ("g_hue_lum", "g_hue_bmat", "g_hue_cmat", "k_hue_cos", "k_hue_sin"):
            self.assertIn(token, self.src)
        self.assertIn("A7R3_DCAL_PARAM_HUE", self.src)
        self.assertIn("A7R3_DCAL_PARAM_RGAIN", self.src)
        self.assertIn("A7R3_DCAL_PARAM_GGAIN", self.src)
        self.assertIn("A7R3_DCAL_PARAM_BGAIN", self.src)
        self.assertIn("* 0.02", self.src)
        self.assertIn("403, -366,  -37,", self.src)
        # matrix results go through the existing 11-bit clamp and word packing
        self.assertIn("if (a < -1024) a = -1024; if (a > 1023) a = 1023;", self.src)
        self.assertIn("g_target_ccm[i] = (((unsigned)a & 0x7ffu) << 16) | ((unsigned)b & 0x7ffu);", self.src)

    def test_no_flash_backup_or_new_thread_and_vph_never_unmapped_live(self) -> None:
        self.assertNotIn("Backup_", self.src)
        self.assertNotIn("/dev/nflash", self.src)
        self.assertNotIn("pthread_create", self.src)
        remove = self.src.split("void a7r3_display_cal_remove(void)", 1)[1].split(
            "int a7r3_display_cal_is_ready", 1)[0]
        self.assertIn("Do not munmap here", remove)
        self.assertNotIn("a7r3_munmap", remove)
        self.assertIn("g_ready = 0", remove)
        # failure cleanup before the mapping is ever live may still unmap
        self.assertIn("a7r3_munmap((void *)g_p, VPH_LEN);", self.src)
        self.assertIn("SDK_DCAL_MAP_FAIL", self.src)
        self.assertIn("SDK_DCAL_MODE_UNKNOWN", self.src)

    # ---- live sidebar wiring / lifecycle ---------------------------------------
    def test_sidebar_is_driven_by_existing_tick_and_shared_fb_panel(self) -> None:
        self.assertIn("a7r3_fb_panel_set(", self.src)
        self.assertIn("a7r3_fb_panel_hide()", self.src)
        self.assertIn("a7r3_fb_open()", self.src)
        self.assertIn("a7r3_fb_install_ioctl_hook()", self.src)
        self.assertIn("a7r3_input_set_panel_cb(dcal_panel_cb);", self.src)
        self.assertIn("a7r3_input_set_panel_cb(NULL);", self.src)
        self.assertIn("a7r3_menu_exit_begin(&g_menu_exit);", self.src)
        self.assertIn("a7r3_menu_exit_step(&g_menu_exit, now)", self.src)
        self.assertIn("a7r3_menu_exit_cancel(&g_menu_exit);", self.src)
        tick = self.src.split("void a7r3_display_cal_tick(void)", 1)[1]
        self.assertIn("dcal_view_tick(now);", tick)
        self.assertNotIn("pthread_create", self.src)
        # mutual exclusion with the LUT sidebar
        self.assertGreaterEqual(self.src.count("a7r3_lut_view_is_open()"), 3)
        self.assertIn("if (a7r3_lut_view_is_open() || a7r3_menu_touch_menu_open())", self.src)

    def test_compare_s1_exit_confirm_and_cancel_are_implemented(self) -> None:
        for token in ("SDK_DCAL_VIEW_OPEN=", "SDK_DCAL_VIEW_OK=", "SDK_DCAL_VIEW_CANCEL=",
                      "SDK_DCAL_VIEW_YIELD=", "SDK_DCAL_COMPARE="):
            self.assertIn(token, self.src)
        self.assertIn("g_compare_stock = g_compare_stock ? 0 : 1;", self.src)
        self.assertIn("write_stock(g_mode);", self.src)
        self.assertIn("close_view(1);", self.src)
        self.assertIn("close_view(commit ? 1 : 0);", self.src)
        self.assertIn("g_req_s1_close = 1;", self.src)
        self.assertIn("if (status == 1u && g_s1_exit)", self.src)
        # shortcut hold-450ms and short-press passthrough, like the LUT sidebar
        self.assertIn("#define LONG_PRESS_MS       450u", self.src)
        self.assertIn("(unsigned)(now - g_hold_start_ms) >= LONG_PRESS_MS", self.src)
        self.assertIn("a7r3_input_send_key_click_passthrough(k, 20u);", self.src)
        # auto-yield closes without swallowing the key
        self.assertIn("g_req_yield_close = 1;", self.src)

    def test_shortcut_hold_is_invalidated_by_external_menu_or_lut(self) -> None:
        # dedicated clear helper resets all hold fields
        self.assertIn("static void view_clear_hold(void)", self.src)
        hold = self.src.split("static void view_clear_hold(void)\n{", 1)[1].split("}", 1)[0]
        for field in ("g_hold_down = 0;", "g_hold_fired = 0;", "g_hold_key = 0u;",
                      "g_hold_start_ms = 0u;"):
            self.assertIn(field, hold)
        # open_view itself re-checks the native menu (not only the LUT sidebar)
        openv = self.src.split("static void open_view(void)", 1)[1].split("dcal_lock();", 1)[0]
        self.assertIn("a7r3_lut_view_is_open()", openv)
        self.assertIn("a7r3_menu_touch_menu_open()", openv)
        # the view tick drops a pending hold when an external owner is open
        tick = self.src.split("static void dcal_view_tick(unsigned now)", 1)[1]
        self.assertRegex(
            tick,
            r"if \(!g_view_open &&\s*\(a7r3_menu_touch_menu_open\(\) \|\| "
            r"a7r3_lut_view_is_open\(\)\)\)",
        )
        # ...and re-checks again at the 450 ms firing point
        self.assertRegex(
            tick,
            r"if \(!g_ready \|\| a7r3_lut_view_is_open\(\) \|\|\s*"
            r"a7r3_menu_touch_menu_open\(\)\) \{\s*view_clear_hold\(\);\s*view_clear_repeat\(\);",
        )
        # panel_cb early return (menu/LUT open) clears hold and repeat state
        cb = self.src.split("static int dcal_panel_cb", 1)[1].split(
            "static void view_clear_repeat", 1)[0]
        self.assertRegex(
            cb,
            r"if \(a7r3_lut_view_is_open\(\) \|\| a7r3_menu_touch_menu_open\(\)\) \{\s*"
            r"view_clear_hold\(\);\s*view_clear_repeat\(\);\s*return 0;\s*\}",
        )
        # auto-yield clears the held repeat state before requesting close
        yield_branch = tick.split("if (g_req_yield_close)", 1)[1].split("return;", 1)[0]
        self.assertIn("view_clear_repeat();", yield_branch)
        cb_yield = cb.split("g_req_yield_close = 1;", 1)[0][-260:]
        self.assertIn("view_clear_repeat();", cb_yield)

    def test_glyph_font_file_is_compact_and_has_legacy_contrast_gamma(self) -> None:
        font = read("local/modules/a7r3_display_cal_font.h")
        for name in ("DC_GLYPH_TITLE", "DC_GLYPH_TEMP", "DC_GLYPH_TINT", "DC_GLYPH_SAT",
                     "DC_GLYPH_CONTRAST", "DC_GLYPH_GAMMA", "DC_GLYPH_HUE",
                     "DC_GLYPH_RGAIN", "DC_GLYPH_GGAIN", "DC_GLYPH_BGAIN", "DC_GLYPH_HINT"):
            self.assertIn("struct dc_glyph " + name, font)
        self.assertIn("const char *hex;", font)
        self.assertLess(len(font), 20000)

    # ---- native menu allocation -----------------------------------------------
    def test_new_proc_ids_are_unique_above_lut_detail(self) -> None:
        procs = {}
        for m in re.finditer(r"#define\s+(PROC_ID_EXT_[A-Z0-9_]+)\s+(0x[0-9a-fA-F]+)", self.tab):
            procs[m.group(1)] = int(m.group(2), 16)
        # A2 added the radial-menu shortcut at 0x7f7c; A3 appends the V2
        # focus-bracket sidebar procs 0x7f7d..0x7f7f.
        self.assertEqual(procs["PROC_ID_EXT_MAX"], 0x7F7F)
        for name, val in NEW_PROCS.items():
            self.assertEqual(procs[name], val)
            others = [v for k, v in procs.items() if k not in (name, "PROC_ID_EXT_MAX")]
            self.assertEqual(others.count(val), 0, f"{name} collides with another PROC id")
            self.assertFalse(0x7F38 <= val <= 0x7F40)
        # LUT Detail block untouched
        self.assertEqual(procs["PROC_ID_EXT_LUTDETAIL_SUBMENU"], 0x7F38)
        self.assertEqual(procs["PROC_ID_EXT_LUTDETAIL_ADJ_SUBMENU"], 0x7F40)
        self.assertEqual(procs["PROC_ID_EXT_DCAL_SUBMENU"], 0x7F2F)
        self.assertEqual(procs["PROC_ID_EXT_DCAL_RESET"], 0x7F37)
        self.assertIn("return proc_id >= PROC_ID_EXT_BASE && proc_id <= PROC_ID_EXT_MAX;", self.tab)

    def test_new_strings_avoid_all_occupied_blocks(self) -> None:
        strs = {}
        for m in re.finditer(r"#define\s+(STR_SYN_[A-Z0-9_]+)\s+(0x[0-9a-fA-F]+)", self.tab):
            strs[m.group(1)] = int(m.group(2), 16)
        for name, val in NEW_STRS.items():
            self.assertEqual(strs[name], val)
            self.assertEqual(list(strs.values()).count(val), 1, f"{name} duplicate value")
            self.assertFalse(0x7F010280 <= val <= 0x7F0102C3, f"{name} in LUT Detail block")
            for span, (lo, hi) in OCCUPIED_STR_SPANS.items():
                self.assertFalse(lo <= val < hi, f"{name} overlaps {span}")
        # full spans of the variable-length new blocks
        self.assertEqual(NEW_STRS["STR_SYN_DCAL_KEY_BASE"] + 7 - 1, 0x7F0102DA)
        self.assertEqual(NEW_STRS["STR_SYN_DCAL_SIDE_BASE"] + 2 - 1, 0x7F0102DC)
        self.assertLess(0x7F0102DC, 0x7F010300)
        # lookups exist for the two new label ranges
        self.assertIn("res_id < STR_SYN_DCAL_KEY_BASE + 7u", self.tab)
        self.assertIn("res_id < STR_SYN_DCAL_SIDE_BASE + 2u", self.tab)

    def test_menu_has_four_dcal_pages_and_all_new_rows(self) -> None:
        for decl in (
            r"DECL_TOGGLE_ITEM\(g_dcal_hue,\s+STR_SYN_DCAL_HUE_T,\s+STR_SYN_DCAL_HUE_G,\s+PROC_ID_EXT_DCAL_HUE\)",
            r"DECL_TOGGLE_ITEM\(g_dcal_rgain,\s+STR_SYN_DCAL_RGAIN_T,\s+STR_SYN_DCAL_RGAIN_G,\s+PROC_ID_EXT_DCAL_RGAIN\)",
            r"DECL_TOGGLE_ITEM\(g_dcal_ggain,\s+STR_SYN_DCAL_GGAIN_T,\s+STR_SYN_DCAL_GGAIN_G,\s+PROC_ID_EXT_DCAL_GGAIN\)",
            r"DECL_TOGGLE_ITEM\(g_dcal_bgain,\s+STR_SYN_DCAL_BGAIN_T,\s+STR_SYN_DCAL_BGAIN_G,\s+PROC_ID_EXT_DCAL_BGAIN\)",
            r"DECL_EXEC_ITEM\s+\(g_dcal_open,\s+STR_SYN_DCAL_OPEN_T,\s+STR_SYN_DCAL_OPEN_G,\s+PROC_ID_EXT_DCAL_OPEN\)",
            r"DECL_TOGGLE_ITEM\(g_dcal_key,\s+STR_SYN_DCAL_KEY_T,\s+STR_SYN_DCAL_KEY_G,\s+PROC_ID_EXT_DCAL_SHORTCUT\)",
            r"DECL_TOGGLE_ITEM\(g_dcal_side,\s+STR_SYN_DCAL_SIDE_T,\s+STR_SYN_DCAL_SIDE_G,\s+PROC_ID_EXT_DCAL_SIDE\)",
            r"DECL_TOGGLE_ITEM\(g_dcal_s1,\s+STR_SYN_DCAL_S1_T,\s+STR_SYN_DCAL_S1_G,\s+PROC_ID_EXT_DCAL_S1\)",
        ):
            self.assertRegex(self.tab, decl)
        for token in (
            "static struct cmn_setting_node g_sub_dcal_p3_nodes[4];",
            "static struct cmn_setting_node g_sub_dcal_p4_nodes[4];",
            "static struct cmn_setting_node g_sub_dcal_pages[4];",
            "zero_node(&g_p3_nodes[4], node_vptr, g_sub_dcal_page_ptrs, 4, &g_sub_dcal_root_props);",
            "zero_node(&g_sub_dcal_pages[2], node_vptr, g_sub_dcal_p3_ptrs, 4, &g_subpage_props);",
            "zero_node(&g_sub_dcal_pages[3], node_vptr, g_sub_dcal_p4_ptrs, 4, &g_subpage_props);",
            "zero_node(&g_sub_dcal_p4_nodes[0], node_vptr, NULL, 0, &g_dcal_open_props);",
            "zero_node(&g_sub_dcal_p4_nodes[1], node_vptr, g_dcal_keyopt_ptrs, 7, &g_dcal_key_props);",
            "zero_node(&g_sub_dcal_p4_nodes[2], node_vptr, g_dcal_sideopt_ptrs, 2, &g_dcal_side_props);",
            "zero_node(&g_sub_dcal_p4_nodes[3], node_vptr, g_dcal_s1_ptrs, 2, &g_dcal_s1_props);",
            "g_dcal_keyopt_recs[7][8]",
            "g_dcal_sideopt_recs[2][8]",
            "7u, STR_SYN_DCAL_KEY_BASE, STR_SYN_DCAL_KEY_G",
            "2u, STR_SYN_DCAL_SIDE_BASE, STR_SYN_DCAL_SIDE_G",
        ):
            self.assertIn(token, self.tab)
        # guides array now dispatches all nine axes
        m = re.search(r"dcal_guides\[A7R3_DCAL_PARAM_COUNT\]\s*=\s*\{([^}]*)\}", self.tab)
        self.assertIsNotNone(m)
        for g in ("STR_SYN_DCAL_TEMP_G", "STR_SYN_DCAL_TINT_G", "STR_SYN_DCAL_SAT_G",
                  "STR_SYN_DCAL_CONTRAST_G", "STR_SYN_DCAL_GAMMA_G", "STR_SYN_DCAL_HUE_G",
                  "STR_SYN_DCAL_RGAIN_G", "STR_SYN_DCAL_GGAIN_G", "STR_SYN_DCAL_BGAIN_G"):
            self.assertIn(g, m.group(1))

    def test_menu_grayout_get_set_exec_and_conflict_rules(self) -> None:
        self.assertIn("is_dcal_proc(proc_id) && !a7r3_display_cal_is_ready()", self.tab)
        # new ids belong to the dcal grayout set
        m = re.search(r"static int is_dcal_proc\(int proc_id\)\s*\{(.*?)\n\}", self.tab, re.S)
        self.assertIsNotNone(m)
        self.assertIn("PROC_ID_EXT_DCAL_HUE", m.group(1))
        self.assertIn("PROC_ID_EXT_DCAL_S1", m.group(1))
        for name in ALL_PARAMS[3:]:  # contrast/gamma were already there
            self.assertIn("A7R3_DCAL_PARAM_" + name, self.tab)
        for proc in NEW_PROCS:
            self.assertIn("case " + proc + ":", self.tab)
        self.assertIn("a7r3_display_cal_request_open_from_menu();", self.tab)
        # menu conflict rules: one key has one owner (last explicit edit wins)
        set_hook = self.tab.split("static int mgr_set_value_hook", 1)[1]
        dcal_key = set_hook.split("case PROC_ID_EXT_DCAL_SHORTCUT:", 1)[1].split("return 1;", 1)[0]
        self.assertIn("a7r3_ev_dial_set_hold_key(0);", dcal_key)
        self.assertIn("a7r3_lut_view_set_shortcut(0);", dcal_key)
        lut_key = set_hook.split("case PROC_ID_EXT_LUTVIEW_KEY:", 1)[1].split("return 1;", 1)[0]
        self.assertIn("a7r3_display_cal_set_shortcut(0);", lut_key)
        ev_key = set_hook.split("case PROC_ID_EXT_EV_HOLD_KEY:", 1)[1].split("return 1;", 1)[0]
        self.assertIn("a7r3_display_cal_set_shortcut(0);", ev_key)

    # ---- config compatibility -------------------------------------------------
    def test_old_config_keys_and_ranges_are_unchanged(self) -> None:
        expected = {
            "preset": '{ "dcal.preset", 0, 5, r_dcal,',
            "enabled": '{ "dcal.enabled", 0, 1, r_dcal,',
            "temp": '{ "dcal.temp", -30, 30, r_dcal,',
            "tint": '{ "dcal.tint", -30, 30, r_dcal,',
            "sat": '{ "dcal.sat", -30, 30, r_dcal,',
            "contrast": '{ "dcal.contrast", -30, 30, r_dcal,',
            "gamma": '{ "dcal.gamma", -30, 30, r_dcal,',
        }
        for key, token in expected.items():
            self.assertIn(token, self.cfg)
        self.assertIn("static int r_dcal(void) { return a7r3_display_cal_is_ready(); }", self.cfg)

    def test_new_config_keys_exist_and_are_r_dcal_gated(self) -> None:
        expected = {
            "hue": '{ "dcal.hue", -30, 30, r_dcal,',
            "rgain": '{ "dcal.rgain", -30, 30, r_dcal,',
            "ggain": '{ "dcal.ggain", -30, 30, r_dcal,',
            "bgain": '{ "dcal.bgain", -30, 30, r_dcal,',
            "shortcut": '{ "dcal.shortcut", 0, A7R3_DCAL_SHORTCUT_COUNT - 1, r_dcal,',
            "side": '{ "dcal.side", 0, A7R3_DCAL_SIDE_COUNT - 1, r_dcal,',
            "s1_exit": '{ "dcal.s1_exit", 0, 1, r_dcal,',
        }
        for key, token in expected.items():
            self.assertIn(token, self.cfg)
        for fn in ("dcal_p5", "dcal_p6", "dcal_p7", "dcal_p8",
                   "dcal_shortcut", "dcal_side", "dcal_s1_exit"):
            self.assertIn(fn, self.cfg)
        # only the dcal.* rows use r_dcal; no new key was granted another gate
        rows = [ln for ln in self.cfg.splitlines() if ln.strip().startswith('{ "dcal.')]
        self.assertEqual(len(rows), 14)
        for ln in rows:
            self.assertIn(", r_dcal,", ln)

    def test_config_loading_keeps_ev_priority_and_resolves_dcal_conflict(self) -> None:
        self.assertIn("a7r3_ev_dial_set_hold_key(0);", self.tab)
        # load-time conflict resolution block (after the legacy LUT rule)
        install = self.cfg.split("int a7r3_config_install(void)", 1)[1]
        self.assertIn("a7r3_display_cal_get_shortcut() == eh", install)
        self.assertIn("a7r3_display_cal_set_shortcut(0);", install)
        # a non-installed LUT sidebar must not "own" its static default Fn
        self.assertIn("int lk = a7r3_lut_view_is_ready() ? a7r3_lut_view_get_shortcut() : 0;", install)
        # SA2's parser (config_parse.c) validates ints, clamps to [min,max] and
        # ignores truncated files unless the end=1 marker is present.
        self.assertIn("sa_cfg_parse(g_readbuf, n, g_kvs, CFG_N, vals, g_minv, g_maxv, 1)", install)
        parse = read("local/modules/a7r3_config_parse.c")
        self.assertIn("if (min_v && v < min_v[i])", parse)
        self.assertIn("if (max_v && v > max_v[i])", parse)
        self.assertIn("if (require_end && !seen_end)", parse)

    def test_weak_stubs_cover_new_dcal_api(self) -> None:
        stubs = read(STUBS)
        for fn in ("get_shortcut", "set_shortcut", "get_side", "set_side",
                   "get_s1_exit", "set_s1_exit", "request_open_from_menu",
                   "view_force_close"):
            self.assertRegex(stubs, rf"WEAK\s+[a-z ]+\s+a7r3_display_cal_{fn}\s*\(")


# ===========================================================================
# Host-side execution of the real C module with fake sys/fb/input shims
# ===========================================================================
def _find_zig():
    cands = []
    env = os.environ.get("ZIG_EXE")
    if env:
        cands.append(Path(env))
    import shutil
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
                cands += sorted(base.glob("*/ziglang/zig.exe"))
            except OSError:
                pass
    for c in cands:
        try:
            if c.is_file():
                return str(c)
        except OSError:
            pass
    return None


_FAKE_SYS_H = r"""
#ifndef A7R3_SYS_H
#define A7R3_SYS_H
#include <stddef.h>
#include <stdint.h>
int a7r3_open(const char *path, int flags, int mode);
int a7r3_close(int fd);
void *a7r3_mmap2(void *addr, size_t len, int prot, int flags, int fd, unsigned long pgoff);
int a7r3_munmap(void *addr, size_t len);
void a7r3_nanosleep_ms(unsigned ms);
unsigned a7r3_now_ms(void);
void a7r3_dsb(void);
void a7r3_log_str(const char *s);
void a7r3_log_hex(const char *prefix, unsigned long v);
#define A7R3_O_RDWR 2
#define A7R3_O_SYNC 0101000
#define A7R3_PROT_READ 1
#define A7R3_PROT_WRITE 2
#define A7R3_MAP_SHARED 1
#endif
"""

_FAKE_INPUT_H = r"""
#ifndef A7R3_INPUT_H
#define A7R3_INPUT_H
typedef int (*a7r3_key_intercept_cb)(unsigned code, unsigned status);
void a7r3_input_set_panel_cb(a7r3_key_intercept_cb cb);
int a7r3_input_send_key_click_passthrough(unsigned key_code, unsigned hold_ms);
#define A7R3_KEY_UP    0x003u
#define A7R3_KEY_DOWN  0x030u
#define A7R3_KEY_LEFT  0x015u
#define A7R3_KEY_RIGHT 0x1afu
#define A7R3_KEY_ENTER 0x1acu
#define A7R3_KEY_MENU  0x1abu
#define A7R3_KEY_FN    0x7095u
#define A7R3_KEY_C1    0x0066u
#define A7R3_KEY_S1    0x01f1u
#define A7R3_KEY_S2    0x00a7u
#define A7R3_KEY_REMOTE_S1 0x1a00000du
#define A7R3_KEY_REMOTE_S2 0x1a00000eu
#define A7R3_KEY_EV_DIAL1 0x70d2u
#define A7R3_KEY_EV_DIAL2 0x70d3u
static inline int a7r3_input_match_shortcut(int mode, unsigned code)
{
    switch (mode) {
    case 1: return code == A7R3_KEY_FN;
    case 2: return code == A7R3_KEY_MENU;
    case 3: return code == A7R3_KEY_C1;
    case 4: return code == 0x70e7u;
    case 5: return code == 0x70ecu;
    case 6: return code == 0x01f8u;
    default: return 0;
    }
}
#endif
"""

_FAKE_MENU_H = r"""
#ifndef A7R3_MENU_TOUCH_H
#define A7R3_MENU_TOUCH_H
struct a7r3_menu_exit_sm { volatile int state; unsigned ts_ms; int tries; };
void a7r3_menu_exit_begin(struct a7r3_menu_exit_sm *sm);
void a7r3_menu_exit_cancel(struct a7r3_menu_exit_sm *sm);
int a7r3_menu_exit_step(struct a7r3_menu_exit_sm *sm, unsigned now_ms);
int a7r3_menu_touch_menu_open(void);
#endif
"""

_FAKE_LUTVIEW_H = r"""
#ifndef A7R3_LUT_VIEW_H
#define A7R3_LUT_VIEW_H
int a7r3_lut_view_is_open(void);
#endif
"""

_FAKE_FB_H = r"""
#ifndef A7R3_FB_H
#define A7R3_FB_H
#include <stdint.h>
#define A7R3_FB_W 640u
int a7r3_fb_open(void);
int a7r3_fb_install_ioctl_hook(void);
void a7r3_fb_panel_set(int x0, int y0, int w, int h, const uint16_t *src_rgba4444);
void a7r3_fb_panel_hide(void);
#endif
"""

_FAKE_DRAW_H = r"""
#ifndef A7R3_DRAW_H
#define A7R3_DRAW_H
#include <stdint.h>
#define A7R3_RGBA4444(r4, g4, b4, a4) \
    ((uint16_t)((((unsigned)(r4) & 0xfu) << 12) | (((unsigned)(g4) & 0xfu) << 8) | \
                (((unsigned)(b4) & 0xfu) << 4) | ((unsigned)(a4) & 0xfu)))
void a7r3_draw_fill_rect_s(uint16_t *buf, int stride, int cw, int ch,
                           int x, int y, int w, int h, uint16_t color);
void a7r3_draw_stroke_rect_s(uint16_t *buf, int stride, int cw, int ch,
                             int x, int y, int w, int h, int thickness, uint16_t color);
void a7r3_draw_alpha4_s(uint16_t *buf, int stride, int cw, int ch,
                        int dx, int dy, int w, int h, const uint8_t *alpha4, uint16_t fg);
void a7r3_draw_text_ascii_s(uint16_t *buf, int stride, int cw, int ch,
                            int x, int y, const char *s, uint16_t color, int scale);
#endif
"""

_HARNESS_C = r"""
/* Host harness for the real local/modules/a7r3_display_cal.c.
 * Fake /dev/mem page, fake input callback registry, fake fb panel/compositor
 * and fake menu-exit SM.  No camera/USB/Flash/Backup. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "a7r3_display_cal.h"
#include "a7r3_display_cal_data.h"
#include "a7r3_input.h"
#include "a7r3_fb.h"
#include "a7r3_draw.h"
#include "a7r3_sys.h"
#include "a7r3_menu_touch.h"
#include "a7r3_lut_view.h"

static unsigned char vph[4096];
static unsigned g_now = 1000u;
static int g_fails;
static int g_checks;
static int g_munmaps;

static void check(int ok, const char *name)
{
    g_checks++;
    if (!ok) { g_fails++; printf("FAIL %s\n", name); }
    else printf("pass %s\n", name);
}

static const unsigned host_stock_ccm[6] = {
    0x02000000u, 0u, 0x02000000u, 0u, 0x200u, 1u
};

unsigned a7r3_now_ms(void) { return g_now; }
void a7r3_nanosleep_ms(unsigned ms) { (void)ms; }
void a7r3_dsb(void) {}
void a7r3_log_str(const char *s) { (void)s; }
void a7r3_log_hex(const char *p, unsigned long v) { (void)p; (void)v; }
int a7r3_open(const char *path, int flags, int mode)
{
    (void)flags; (void)mode;
    return (path && strcmp(path, "/dev/mem") == 0) ? 7 : -1;
}
int a7r3_close(int fd) { (void)fd; return 0; }
void *a7r3_mmap2(void *addr, size_t len, int prot, int flags, int fd, unsigned long pgoff)
{
    (void)addr; (void)len; (void)prot; (void)flags; (void)fd;
    if (pgoff == (0x00F3445000UL >> 12)) return vph;
    return (void *)(intptr_t)-1;
}
int a7r3_munmap(void *addr, size_t len)
{
    (void)addr; (void)len; g_munmaps++; return 0;
}

/* ---- menu-exit state machine shim: immediately reports "menu closed" ---- */
void a7r3_menu_exit_begin(struct a7r3_menu_exit_sm *sm) { if (sm) sm->state = 1; }
void a7r3_menu_exit_cancel(struct a7r3_menu_exit_sm *sm) { if (sm) sm->state = 0; }
int a7r3_menu_exit_step(struct a7r3_menu_exit_sm *sm, unsigned now_ms)
{
    (void)now_ms;
    if (sm && sm->state) { sm->state = 0; return 1; }
    return 0;
}
static int g_menu_open;
int a7r3_menu_touch_menu_open(void) { return g_menu_open; }

/* ---- LUT sidebar mutual-exclusion probe ---- */
static int g_lut_open;
int a7r3_lut_view_is_open(void) { return g_lut_open; }

/* ---- fb panel compositor spy + bounds check ---- */
static int g_panel_sets, g_panel_hides, g_panel_on;
static int g_panel_x = -1, g_panel_y, g_panel_w, g_panel_h;
int a7r3_fb_open(void) { return 0; }
int a7r3_fb_install_ioctl_hook(void) { return 0; }
void a7r3_fb_panel_set(int x, int y, int w, int h, const uint16_t *src)
{
    if (!src || w <= 0 || h <= 0 || w > 176 || h > 424 ||
        x < 0 || y < 0 || x + w > 640 || y + h > 480) {
        g_fails++;
        printf("FAIL panel_bounds x=%d y=%d w=%d h=%d\n", x, y, w, h);
        return;
    }
    g_panel_sets++;
    g_panel_on = 1;
    g_panel_x = x; g_panel_y = y; g_panel_w = w; g_panel_h = h;
}
void a7r3_fb_panel_hide(void) { g_panel_hides++; g_panel_on = 0; }

/* ---- drawing shims: validate every rectangle/alpha blit stays in-bounds ---- */
static int draw_bad(int x, int y, int w, int h, int cw, int ch)
{
    return w < 0 || h < 0 || x < 0 || y < 0 || x + w > cw || y + h > ch;
}
void a7r3_draw_fill_rect_s(uint16_t *buf, int stride, int cw, int ch,
                           int x, int y, int w, int h, uint16_t color)
{
    if (draw_bad(x, y, w, h, cw, ch) || stride != cw) {
        g_fails++; printf("FAIL fill_rect_bounds %d,%d %dx%d\n", x, y, w, h); return;
    }
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++) buf[yy * stride + xx] = color;
}
void a7r3_draw_stroke_rect_s(uint16_t *buf, int stride, int cw, int ch,
                             int x, int y, int w, int h, int t, uint16_t color)
{
    if (draw_bad(x, y, w, h, cw, ch) || t <= 0) {
        g_fails++; printf("FAIL stroke_rect_bounds %d,%d %dx%d\n", x, y, w, h); return;
    }
    for (int k = 0; k < t; k++) {
        for (int xx = x; xx < x + w; xx++) {
            buf[(y + k) * stride + xx] = color;
            buf[(y + h - 1 - k) * stride + xx] = color;
        }
        for (int yy = y; yy < y + h; yy++) {
            buf[yy * stride + x + k] = color;
            buf[yy * stride + x + w - 1 - k] = color;
        }
    }
}
void a7r3_draw_alpha4_s(uint16_t *buf, int stride, int cw, int ch,
                        int dx, int dy, int w, int h, const uint8_t *a, uint16_t fg)
{
    if (!a || draw_bad(dx, dy, w, h, cw, ch)) {
        g_fails++; printf("FAIL alpha_bounds %d,%d %dx%d\n", dx, dy, w, h); return;
    }
    for (int yy = 0; yy < h; yy++)
        for (int xx = 0; xx < w; xx++)
            if (a[yy * w + xx] != 0u) buf[(dy + yy) * stride + dx + xx] = fg;
}
void a7r3_draw_text_ascii_s(uint16_t *buf, int stride, int cw, int ch,
                            int x, int y, const char *s, uint16_t color, int scale)
{
    int len = 0;
    (void)buf; (void)color;
    while (s && s[len]) len++;
    if (len == 0 || scale < 1) return;
    if (draw_bad(x, y, len * 6 * scale, 7 * scale, cw, ch) || stride != cw) {
        g_fails++;
        printf("FAIL ascii_bounds x=%d y=%d len=%d scale=%d\n", x, y, len, scale);
    }
}

/* ---- input callback registry + passthrough spy ---- */
static a7r3_key_intercept_cb g_cb;
static int g_click_count;
static unsigned g_click_key;
static unsigned g_click_ms;
void a7r3_input_set_panel_cb(a7r3_key_intercept_cb cb) { g_cb = cb; }
int a7r3_input_send_key_click_passthrough(unsigned key, unsigned hold_ms)
{
    g_click_count++; g_click_key = key; g_click_ms = hold_ms; return 0;
}
static int host_key(unsigned code, unsigned status)
{
    return g_cb ? g_cb(code, status) : 0;
}

/* ---- VPH fixtures ---- */
static void set_lcd_mode(void)
{
    *(unsigned *)(void *)(vph + 0x100) = 0x00008010u;
    *(unsigned *)(void *)(vph + 0x5c) = 0x02ff02ffu;
}
static void set_evf_mode(void)
{
    *(unsigned *)(void *)(vph + 0x100) = 0x0000a010u;
    *(unsigned *)(void *)(vph + 0x5c) = 0x03bf03bfu;
}
static void put_stock(int mode)
{
    const unsigned *lut = mode == 0 ? g_stock_lut_lcd : g_stock_lut_evf;
    for (int i = 0; i < 6; i++) *(unsigned *)(void *)(vph + 0x300 + i * 4) = host_stock_ccm[i];
    for (int ch = 0; ch < 3; ch++)
        for (int i = 0; i < 17; i++)
            *(unsigned *)(void *)(vph + 0x400 + ch * 0x50 + i * 4) = lut[ch * 17 + i];
}
static int vph_ccm_is_stock(void)
{
    for (int i = 0; i < 6; i++)
        if (*(unsigned *)(const void *)(vph + 0x300 + i * 4) != host_stock_ccm[i]) return 0;
    return 1;
}
static int vph_lut_is_stock(int mode)
{
    const unsigned *lut = mode == 0 ? g_stock_lut_lcd : g_stock_lut_evf;
    for (int ch = 0; ch < 3; ch++)
        for (int i = 0; i < 17; i++)
            if (*(unsigned *)(const void *)(vph + 0x400 + ch * 0x50 + i * 4) != lut[ch * 17 + i])
                return 0;
    return 1;
}
static int vph_is_stock(int mode) { return vph_ccm_is_stock() && vph_lut_is_stock(mode); }
static int vph_lut_legal(void)
{
    for (int ch = 0; ch < 3; ch++) {
        for (int i = 0; i < 17; i++) {
            unsigned w = *(unsigned *)(const void *)(vph + 0x400 + ch * 0x50 + i * 4);
            if (i < 16) {
                /* pair pack: 11-bit a in [0,10], 11-bit b in [16,26] */
                if (w & 0xf8000000u) return 0;
                if ((w & 0xf800u) != 0u) return 0;
                if ((w & 0x7ffu) > 2047u) return 0;
                if (((w >> 16) & 0x7ffu) > 2047u) return 0;
            } else if (w & ~0x7ffu) {
                return 0;
            }
        }
    }
    return 1;
}
static int s11(unsigned u)
{
    u &= 0x7ffu;
    return (u & 0x400u) ? (int)(u - 0x800u) : (int)u;
}
static int vph_ccm_legal(void)
{
    unsigned w[6];
    for (int i = 0; i < 6; i++) w[i] = *(unsigned *)(const void *)(vph + 0x300 + i * 4);
    if ((w[5] & 1u) != 1u) return 0;
    for (int i = 0; i < 5; i++) {
        int a = s11(w[i] >> 16), b = s11(w[i]);
        if (a < -1024 || a > 1023 || b < -1024 || b > 1023) return 0;
    }
    return 1;
}
static void set_all(int v)
{
    for (int i = 0; i < A7R3_DCAL_PARAM_COUNT; i++)
        a7r3_display_cal_set_param(i, v);
}
static void zero_params(void) { set_all(0); }
static void tick60(void) { g_now += 60u; a7r3_display_cal_tick(); }
static void key_press_release(unsigned code)
{
    (void)host_key(code, 1u);
    tick60();
    (void)host_key(code, 0u);
    tick60();
}

static const int host_presets[6][9] = {
    { 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 6, 2, 0, 2, 0, 0, 0, 0, 0 },
    { 10, 3, 5, 4, 4, 0, 0, 0, 0 },
    { -8, 0, 4, 6, 2, 0, 0, 0, 0 },
    { 2, 0, 6, 12, 5, 0, 0, 0, 0 },
    { 0, 0, -14, 2, 0, 0, 0, 0, 0 }
};

int main(void)
{
    /* --- before install: everything is inert, defaults are legacy-like --- */
    set_lcd_mode();
    put_stock(0);
    check(!a7r3_display_cal_is_ready(), "not_ready_before_install");
    a7r3_display_cal_set_enabled(1);
    check(a7r3_display_cal_get_enabled() == 0, "set_enabled_ignored_before_install");
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_HUE, 12);
    check(a7r3_display_cal_get_param(A7R3_DCAL_PARAM_HUE) == 0, "set_param_ignored_before_install");
    check(a7r3_display_cal_get_shortcut() == A7R3_DCAL_SHORTCUT_OFF, "default_shortcut_off");
    check(a7r3_display_cal_get_side() == A7R3_DCAL_SIDE_LEFT, "default_side_left");
    check(a7r3_display_cal_get_s1_exit() == 1, "default_s1_exit_on");
    check(a7r3_display_cal_install() == 0 && a7r3_display_cal_is_ready(), "install_ok");
    check(g_munmaps == 0, "install_does_not_unmap");
    check(a7r3_display_cal_get_preset() == A7R3_DCAL_PRESET_APPLE_P3, "default_preset_apple_p3");
    for (int i = 0; i < 9; i++)
        if (a7r3_display_cal_get_param(i) != host_presets[2][i]) {
            g_fails++; printf("FAIL default_param_%d=%d\n", i, a7r3_display_cal_get_param(i));
        }
    g_checks++;
    check(vph_is_stock(0), "install_leaves_stock_vph");
    check(a7r3_display_cal_get_enabled() == 0, "install_default_disabled");

    /* --- old ranges and new ranges: clamp to -30..+30, no truncation --- */
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_HUE, 99);
    check(a7r3_display_cal_get_param(A7R3_DCAL_PARAM_HUE) == 30, "hue_clamp_hi");
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_HUE, -99);
    check(a7r3_display_cal_get_param(A7R3_DCAL_PARAM_HUE) == -30, "hue_clamp_lo");
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_RGAIN, 31);
    check(a7r3_display_cal_get_param(A7R3_DCAL_PARAM_RGAIN) == 30, "rgain_clamp_hi");
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_GGAIN, -31);
    check(a7r3_display_cal_get_param(A7R3_DCAL_PARAM_GGAIN) == -30, "ggain_clamp_lo");
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_BGAIN, 7);
    check(a7r3_display_cal_get_param(A7R3_DCAL_PARAM_BGAIN) == 7, "bgain_set");
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_TEMP, 40);
    check(a7r3_display_cal_get_param(A7R3_DCAL_PARAM_TEMP) == 30, "legacy_temp_still_-30..30");
    check(a7r3_display_cal_get_preset() == A7R3_DCAL_PRESET_CUSTOM, "edit_switches_to_custom");

    /* --- six legacy presets still drive all nine slots --- */
    for (int p = 0; p < 6; p++) {
        a7r3_display_cal_set_preset(p);
        if (a7r3_display_cal_get_preset() != p) { g_fails++; printf("FAIL preset_get_%d\n", p); }
        for (int i = 0; i < 9; i++)
            if (a7r3_display_cal_get_param(i) != host_presets[p][i]) {
                g_fails++; printf("FAIL preset_%d_param_%d\n", p, i);
            }
        g_checks++;
    }
    a7r3_display_cal_set_preset(6);
    check(a7r3_display_cal_get_preset() == 5, "invalid_preset_ignored");
    a7r3_display_cal_set_preset(99);
    check(a7r3_display_cal_get_preset() == 5, "invalid_preset_ignored_hi");

    /* --- legacy Apple P3 printout for the Python legacy-math oracle --- */
    a7r3_display_cal_set_preset(A7R3_DCAL_PRESET_APPLE_P3);
    a7r3_display_cal_set_enabled(1);
    tick60();
    printf("CCMAPPL");
    for (int i = 0; i < 6; i++)
        printf(" %08x", *(unsigned *)(const void *)(vph + 0x300 + i * 4));
    printf("\n");
    check(!vph_is_stock(0), "legacy_preset_changes_vph");

    /* --- reset returns to Apple P3, disabled, stock pixels --- */
    a7r3_display_cal_reset();
    check(a7r3_display_cal_get_enabled() == 0, "reset_disables");
    check(a7r3_display_cal_get_preset() == A7R3_DCAL_PRESET_APPLE_P3, "reset_preset");
    for (int i = 0; i < 9; i++)
        if (a7r3_display_cal_get_param(i) != host_presets[2][i]) {
            g_fails++; printf("FAIL reset_param_%d\n", i);
        }
    g_checks++;
    check(vph_is_stock(0), "reset_writes_stock");

    /* --- all-zero: target == stock; each new axis changes the CCM but not LUT --- */
    a7r3_display_cal_set_enabled(1);
    zero_params();
    tick60();
    check(a7r3_display_cal_get_preset() == A7R3_DCAL_PRESET_CUSTOM, "zero_is_custom");
    check(vph_is_stock(0), "zero_axes_target_equals_stock");

    unsigned ccm_hue[6], ccm_r[6], ccm_g[6], ccm_b[6];
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_HUE, 15);
    tick60();
    check(!vph_is_stock(0), "hue_changes_target");
    check(vph_lut_is_stock(0), "hue_keeps_1d_lut_stock");
    memcpy(ccm_hue, vph + 0x300, sizeof(ccm_hue));
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_HUE, 0);
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_RGAIN, 15);
    tick60();
    check(!vph_is_stock(0) && vph_lut_is_stock(0), "rgain_changes_only_ccm");
    memcpy(ccm_r, vph + 0x300, sizeof(ccm_r));
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_RGAIN, 0);
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_GGAIN, 15);
    tick60();
    check(!vph_is_stock(0) && vph_lut_is_stock(0), "ggain_changes_only_ccm");
    memcpy(ccm_g, vph + 0x300, sizeof(ccm_g));
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_GGAIN, 0);
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_BGAIN, 15);
    tick60();
    check(!vph_is_stock(0) && vph_lut_is_stock(0), "bgain_changes_only_ccm");
    memcpy(ccm_b, vph + 0x300, sizeof(ccm_b));
    check(memcmp(ccm_hue, ccm_r, sizeof(ccm_hue)) != 0 &&
          memcmp(ccm_r, ccm_g, sizeof(ccm_r)) != 0 &&
          memcmp(ccm_g, ccm_b, sizeof(ccm_g)) != 0, "four_new_axes_have_distinct_matrices");

    /* --- extremes: 11-bit CCM packing and 1D LUT values stay legal --- */
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_BGAIN, 0);
    set_all(30);
    tick60();
    check(vph_ccm_legal(), "extreme_plus_ccm_legal");
    check(vph_lut_legal(), "extreme_plus_lut_legal");
    check(!vph_lut_is_stock(0), "extremes_change_lut");
    set_all(-30);
    tick60();
    check(vph_ccm_legal(), "extreme_minus_ccm_legal");
    check(vph_lut_legal(), "extreme_minus_lut_legal");
    zero_params();
    a7r3_display_cal_set_enabled(0);
    tick60();
    check(vph_is_stock(0), "disable_zero_returns_stock");

    /* --- EVF mode: same verified mode_of backend, per-mode stock LUT --- */
    set_evf_mode();
    a7r3_display_cal_set_enabled(1);
    zero_params();
    tick60();
    check(vph_is_stock(1), "evf_zero_axes_uses_evf_stock");
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_TEMP, 10);
    tick60();
    check(!vph_is_stock(1) && vph_ccm_legal() && vph_lut_legal(), "evf_target_applied");
    set_lcd_mode();
    tick60();
    check(!vph_is_stock(0) && vph_lut_legal(), "mode_switch_reapplies_lcd_target");
    zero_params();
    a7r3_display_cal_set_enabled(0);
    tick60();
    check(vph_is_stock(0), "cleanup_back_to_stock_lcd");

    /* --- live sidebar: open from menu auto-enables, panel geometry/side --- */
    a7r3_display_cal_set_side(A7R3_DCAL_SIDE_RIGHT);
    int sets0 = g_panel_sets;
    a7r3_display_cal_request_open_from_menu();
    tick60();
    check(a7r3_display_cal_is_view_open() == 1, "menu_request_opens_view");
    check(a7r3_display_cal_get_enabled() == 1, "open_from_menu_autoenables");
    check(g_panel_sets > sets0 && g_panel_on, "panel_presented");
    check(g_panel_x == 472 && g_panel_y == 32 && g_panel_w == 168 && g_panel_h == 416,
          "panel_right_geometry");
    a7r3_display_cal_set_side(A7R3_DCAL_SIDE_LEFT);

    /* --- key navigation: RIGHT increments focused TEMP, MENU cancels -------- */
    check(host_key(A7R3_KEY_RIGHT, 1u) == 1, "view_right_press_consumed");
    tick60();
    (void)host_key(A7R3_KEY_RIGHT, 0u);
    tick60();
    check(a7r3_display_cal_get_param(A7R3_DCAL_PARAM_TEMP) == 1, "view_right_increments_temp");
    check(a7r3_display_cal_get_preset() == A7R3_DCAL_PRESET_CUSTOM, "view_edit_becomes_custom");
    (void)host_key(A7R3_KEY_MENU, 1u);
    tick60();
    (void)host_key(A7R3_KEY_MENU, 0u);
    tick60();
    check(a7r3_display_cal_is_view_open() == 0, "menu_closes_view");
    check(a7r3_display_cal_get_param(A7R3_DCAL_PARAM_TEMP) == 0, "cancel_restores_param_snapshot");
    check(a7r3_display_cal_get_enabled() == 0, "cancel_restores_enabled_snapshot");
    check(vph_is_stock(0), "cancel_restores_stock_pixels");

    /* --- Fn compare, confirm, side, ENTER -------------------------------- */
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_TEMP, 10);
    a7r3_display_cal_set_enabled(1);
    tick60();
    check(!vph_is_stock(0), "setup_target_before_compare");
    a7r3_display_cal_set_side(A7R3_DCAL_SIDE_RIGHT);
    a7r3_display_cal_request_open_from_menu();
    tick60();
    check(a7r3_display_cal_is_view_open() == 1 && g_panel_x == 472, "view_open_uses_right_side");
    (void)host_key(A7R3_KEY_FN, 1u); (void)host_key(A7R3_KEY_FN, 0u); tick60();
    check(vph_is_stock(0), "fn_compare_shows_stock");
    (void)host_key(A7R3_KEY_FN, 1u); (void)host_key(A7R3_KEY_FN, 0u); tick60();
    check(!vph_is_stock(0), "fn_compare_releases_to_target");
    check(vph_ccm_legal() && vph_lut_legal(), "compare_target_legal");
    (void)host_key(A7R3_KEY_ENTER, 1u); tick60();
    check(a7r3_display_cal_is_view_open() == 0, "enter_confirms_and_closes");
    (void)host_key(A7R3_KEY_ENTER, 0u); tick60();
    check(a7r3_display_cal_get_enabled() == 1 &&
          a7r3_display_cal_get_param(A7R3_DCAL_PARAM_TEMP) == 10, "confirm_keeps_edit");
    check(!vph_is_stock(0), "confirm_keeps_target_pixels");
    a7r3_display_cal_set_side(A7R3_DCAL_SIDE_LEFT);

    /* --- S1 exit toggle --------------------------------------------------- */
    a7r3_display_cal_request_open_from_menu();
    tick60();
    check(host_key(A7R3_KEY_S1, 1u) == 0, "s1_press_passthrough");
    tick60();
    check(a7r3_display_cal_is_view_open() == 0, "s1_exit_closes_view");
    (void)host_key(A7R3_KEY_S1, 0u);
    a7r3_display_cal_set_s1_exit(0);
    a7r3_display_cal_request_open_from_menu();
    tick60();
    check(a7r3_display_cal_is_view_open() == 1, "s1_exit_off_view_open");
    (void)host_key(A7R3_KEY_S1, 1u); tick60();
    check(a7r3_display_cal_is_view_open() == 1, "s1_exit_off_keeps_view_open");
    (void)host_key(A7R3_KEY_S1, 0u);
    key_press_release(A7R3_KEY_ENTER);
    check(a7r3_display_cal_is_view_open() == 0, "s1_exit_off_enter_closes");
    a7r3_display_cal_set_s1_exit(1);

    /* --- shortcut: short press reinjected, long press opens --------------- */
    a7r3_display_cal_set_enabled(0);
    tick60();
    a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_FN);
    int clicks0 = g_click_count;
    check(host_key(A7R3_KEY_FN, 1u) == 1, "shortcut_press_consumed");
    g_now += 100u;
    a7r3_display_cal_tick();
    check(a7r3_display_cal_is_view_open() == 0, "short_press_does_not_open");
    check(host_key(A7R3_KEY_FN, 0u) == 1, "shortcut_release_consumed");
    tick60();
    check(g_click_count == clicks0 + 1 && g_click_key == A7R3_KEY_FN && g_click_ms == 20u,
          "short_press_reinjected");
    check(a7r3_display_cal_is_view_open() == 0, "short_press_view_stays_closed");
    check(host_key(A7R3_KEY_FN, 1u) == 1, "long_press_start_consumed");
    g_now += 500u;
    a7r3_display_cal_tick();
    check(a7r3_display_cal_is_view_open() == 1, "long_press_opens_view");
    check(a7r3_display_cal_get_enabled() == 1, "long_press_open_autoenables");
    check(host_key(A7R3_KEY_FN, 0u) == 1, "long_press_release_swallowed");
    tick60();
    (void)host_key(A7R3_KEY_MENU, 1u);
    tick60();
    (void)host_key(A7R3_KEY_MENU, 0u);
    tick60();
    check(a7r3_display_cal_is_view_open() == 0 && a7r3_display_cal_get_enabled() == 0,
          "long_press_view_cancel_restores");
    a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_OFF);

    /* --- auto-yield: non-nav key closes (commit) without swallowing it ---- */
    a7r3_display_cal_request_open_from_menu();
    tick60();
    check(a7r3_display_cal_is_view_open() == 1, "view_open_before_yield");
    int hides0 = g_panel_hides;
    check(host_key(A7R3_KEY_C1, 1u) == 0, "yield_key_not_swallowed");
    tick60();
    check(a7r3_display_cal_is_view_open() == 0, "yield_closes_view");
    check(g_panel_hides > hides0 && !g_panel_on, "yield_hides_panel");
    (void)host_key(A7R3_KEY_C1, 0u);

    /* --- LUT sidebar exclusivity ------------------------------------------ */
    g_lut_open = 1;
    a7r3_display_cal_request_open_from_menu();
    tick60();
    check(a7r3_display_cal_is_view_open() == 0, "lut_view_open_blocks_dcal_open");
    check(host_key(A7R3_KEY_FN, 1u) == 0 && host_key(A7R3_KEY_FN, 0u) == 0,
          "dcal_shortcut_ignored_while_lut_open");
    g_lut_open = 0;

    /* --- P2: shortcut hold invalidated by an external menu / LUT sidebar ---
     * The key release is early-returned by dcal_panel_cb while one of those
     * owners is open; a stale g_hold_down must never survive to open dcal. */
    a7r3_display_cal_set_enabled(0);
    tick60();
    a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_FN);
    clicks0 = g_click_count;

    /* (a) hold -> native menu opens -> tick sees it -> release -> menu closes */
    check(host_key(A7R3_KEY_FN, 1u) == 1, "hold_menu_start");
    g_now += 100u;
    g_menu_open = 1;
    a7r3_display_cal_tick();          /* tick notices the menu, clears the hold */
    check(a7r3_display_cal_is_view_open() == 0, "hold_menu_not_open_yet");
    check(host_key(A7R3_KEY_FN, 0u) == 0, "hold_menu_release_early_return");
    g_menu_open = 0;
    g_now += 600u;
    a7r3_display_cal_tick();
    check(a7r3_display_cal_is_view_open() == 0, "hold_menu_release_does_not_autopen");
    check(g_click_count == clicks0, "hold_menu_cleared_without_reinject");

    /* (b) hold -> release while the menu is already open (no tick in between) */
    check(host_key(A7R3_KEY_FN, 1u) == 1, "hold_menu2_start");
    g_now += 100u;
    g_menu_open = 1;
    check(host_key(A7R3_KEY_FN, 0u) == 0, "hold_menu2_release_early_return");
    g_menu_open = 0;
    g_now += 600u;
    a7r3_display_cal_tick();
    check(a7r3_display_cal_is_view_open() == 0, "hold_menu2_no_autopen");
    check(a7r3_display_cal_get_enabled() == 0, "hold_menu2_no_autoenable");
    check(g_click_count == clicks0, "hold_menu2_cleared_without_reinject");

    /* (c) hold -> LUT sidebar opens -> tick clears -> LUT closes while held */
    check(host_key(A7R3_KEY_FN, 1u) == 1, "hold_lut_start");
    g_now += 100u;
    g_lut_open = 1;
    a7r3_display_cal_tick();
    check(a7r3_display_cal_is_view_open() == 0, "hold_lut_not_open_yet");
    g_lut_open = 0;
    g_now += 600u;
    a7r3_display_cal_tick();
    check(a7r3_display_cal_is_view_open() == 0, "hold_lut_closed_no_stale_open");
    check(host_key(A7R3_KEY_FN, 0u) == 0, "hold_lut_release_not_swallowed");
    check(g_click_count == clicks0, "hold_lut_cleared_without_reinject");

    /* (d) hold -> release while the LUT sidebar is open -> close -> no open */
    check(host_key(A7R3_KEY_FN, 1u) == 1, "hold_lut2_start");
    g_now += 100u;
    g_lut_open = 1;
    check(host_key(A7R3_KEY_FN, 0u) == 0, "hold_lut2_release_early_return");
    g_lut_open = 0;
    g_now += 600u;
    a7r3_display_cal_tick();
    check(a7r3_display_cal_is_view_open() == 0, "hold_lut2_no_stale_open");
    check(a7r3_display_cal_get_enabled() == 0, "hold_lut2_no_autoenable");
    check(g_click_count == clicks0, "hold_lut2_cleared_without_reinject");

    /* (e) no residue: an ordinary fresh hold still opens after the conflicts */
    check(host_key(A7R3_KEY_FN, 1u) == 1, "hold_after_conflict_press");
    g_now += 500u;
    a7r3_display_cal_tick();
    check(a7r3_display_cal_is_view_open() == 1, "fresh_hold_still_opens_after_conflict");
    check(host_key(A7R3_KEY_FN, 0u) == 1, "fresh_hold_release_swallowed");
    tick60();
    (void)host_key(A7R3_KEY_MENU, 1u);
    tick60();
    (void)host_key(A7R3_KEY_MENU, 0u);
    tick60();
    check(a7r3_display_cal_is_view_open() == 0, "hold_after_conflict_view_closed");
    a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_OFF);

    /* --- remove: restores stock, hides panel, clears input cb, no unmap --- */
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_HUE, 10);
    a7r3_display_cal_set_enabled(1);
    a7r3_display_cal_set_side(A7R3_DCAL_SIDE_LEFT);
    tick60();
    check(!vph_is_stock(0), "target_before_remove");
    a7r3_display_cal_request_open_from_menu();
    tick60();
    check(a7r3_display_cal_is_view_open() == 1, "view_open_before_remove");
    hides0 = g_panel_hides;
    a7r3_display_cal_remove();
    check(!a7r3_display_cal_is_ready(), "remove_not_ready");
    check(a7r3_display_cal_is_view_open() == 0, "remove_clears_view_flag");
    check(g_panel_hides > hides0 && !g_panel_on, "remove_hides_panel");
    check(vph_is_stock(0), "remove_restores_stock");
    check(g_munmaps == 0, "remove_keeps_vph_mapping");
    check(host_key(A7R3_KEY_UP, 1u) == 0, "remove_clears_input_callback");
    unsigned before[6];
    memcpy(before, vph + 0x300, sizeof(before));
    tick60();
    a7r3_display_cal_set_param(A7R3_DCAL_PARAM_HUE, 5);
    tick60();
    check(memcmp(before, vph + 0x300, sizeof(before)) == 0, "tick_after_remove_is_inert");
    a7r3_display_cal_remove();  /* second remove is harmless */

    /* --- reinstall after remove reuses the kept mapping -------------------- */
    check(a7r3_display_cal_install() == 0 && a7r3_display_cal_is_ready(),
          "reinstall_after_remove_ok");
    check(g_munmaps == 0, "reinstall_does_not_unmap");
    check(a7r3_display_cal_get_enabled() == 0, "reinstall_disabled");
    tick60();
    check(vph_is_stock(0), "reinstall_stock_untouched");
    a7r3_display_cal_remove();

    printf("SUMMARY checks=%d fails=%d munmaps=%d\n", g_checks, g_fails, g_munmaps);
    if (g_fails) return 1;
    printf("ALL PASS\n");
    return 0;
}
"""


class DcalHostHarness(unittest.TestCase):
    exe = None
    workdir = None

    @classmethod
    def setUpClass(cls):
        if os.name != "nt":
            raise unittest.SkipTest("host harness is built for x86-windows only")
        zig = _find_zig()
        if not zig:
            raise unittest.SkipTest("no zig compiler found (set ZIG_EXE to run the C harness)")
        override = os.environ.get("A7R3_HOST_TMP")
        base = (
            Path(override) / "agent-dcal"
            if override
            else ROOT / "build" / "agent-dcal" / "test-tmp"
        )
        d = base / "harness"
        d.mkdir(parents=True, exist_ok=True)
        (d / "fake").mkdir(exist_ok=True)
        files = {
            "a7r3_sys.h": _FAKE_SYS_H,
            "a7r3_input.h": _FAKE_INPUT_H,
            "a7r3_menu_touch.h": _FAKE_MENU_H,
            "a7r3_lut_view.h": _FAKE_LUTVIEW_H,
            "a7r3_fb.h": _FAKE_FB_H,
            "a7r3_draw.h": _FAKE_DRAW_H,
        }
        for name, text in files.items():
            (d / "fake" / name).write_text(text, encoding="utf-8")
        (d / "harness.c").write_text(_HARNESS_C, encoding="utf-8")

        env = dict(os.environ)
        (d / "zig-global").mkdir(exist_ok=True)
        (d / "zig-local").mkdir(exist_ok=True)
        env["ZIG_GLOBAL_CACHE_DIR"] = str(d / "zig-global")
        env["ZIG_LOCAL_CACHE_DIR"] = str(d / "zig-local")
        exe = d / "harness.exe"
        cmd = [
            zig, "cc", "-target", "x86-windows-gnu", "-std=c11", "-O0", "-w",
            "-I", str(d / "fake"),
            "-I", str(ROOT / "local" / "modules"),
            str(d / "harness.c"),
            str(ROOT / "local" / "modules" / "a7r3_display_cal.c"),
            "-o", str(exe),
        ]
        p = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=600)
        if p.returncode != 0:
            raise AssertionError("dcal host harness compile failed:\n" + p.stdout + p.stderr)
        cls.exe = str(exe)
        cls.workdir = str(d)

        run = subprocess.run([cls.exe], capture_output=True, text=True, timeout=120)
        cls.result = run
        cls.stdout = run.stdout

    @classmethod
    def tearDownClass(cls):
        cls.exe = None
        cls.workdir = None

    def test_host_scenarios_all_pass(self) -> None:
        p = self.result
        self.assertEqual(p.returncode, 0, "host harness failed:\n%s%s" % (p.stdout[-4000:], p.stderr))
        self.assertNotIn("FAIL", p.stdout)
        self.assertIn("ALL PASS", p.stdout)
        self.assertIn("SUMMARY checks=", p.stdout)

    def test_coverage_contains_key_scenarios(self) -> None:
        for token in ("zero_axes_target_equals_stock", "hue_changes_target",
                      "extreme_plus_ccm_legal", "extreme_minus_lut_legal",
                      "menu_request_opens_view", "fn_compare_shows_stock",
                      "cancel_restores_stock_pixels", "enter_confirms_and_closes",
                      "long_press_opens_view", "yield_closes_view",
                      "hold_menu_release_does_not_autopen", "hold_menu2_no_autopen",
                      "hold_lut_closed_no_stale_open", "hold_lut2_no_stale_open",
                      "fresh_hold_still_opens_after_conflict",
                      "remove_restores_stock", "tick_after_remove_is_inert"):
            self.assertIn("pass " + token, self.stdout)

    def test_apple_p3_output_matches_the_legacy_five_axis_math(self) -> None:
        m = re.search(r"^CCMAPPL((?: [0-9a-f]{8}){6})$", self.stdout, re.M)
        self.assertIsNotNone(m, "CCMAPPLE output missing")
        got = [int(x, 16) for x in m.group(1).split()]

        def c_round(v: float) -> int:
            return int(v + 0.5) if v >= 0 else -int(-v + 0.5)

        def old_ccm(temp: int, tint: int, satv: int) -> list[int]:
            # the pre-P1-1 local implementation (stock CCM is the identity)
            sat = 1.0 + satv * 0.025
            wr = 1.0 + temp * 0.011 + tint * 0.004
            wg = 1.0 - tint * 0.010
            wb = 1.0 - temp * 0.011 + tint * 0.004
            luma = 0.299 * wr + 0.587 * wg + 0.114 * wb
            corr = 1.0 / luma if luma > 0.01 else 1.0
            gains = (wr * corr, wg * corr, wb * corr)
            kw = (0.299, 0.587, 0.114)
            out = [[gains[r] * ((1.0 - sat) * kw[c] + (sat if r == c else 0.0))
                    for c in range(3)] for r in range(3)]
            words = [0] * 6
            for i in range(4):
                a = c_round(out[(i * 2) // 3][(i * 2) % 3] * 512.0)
                b = c_round(out[(i * 2 + 1) // 3][(i * 2 + 1) % 3] * 512.0)
                a = max(-1024, min(1023, a))
                b = max(-1024, min(1023, b))
                words[i] = ((a & 0x7FF) << 16) | (b & 0x7FF)
            c8 = c_round(out[2][2] * 512.0)
            c8 = max(-1024, min(1023, c8))
            words[4] = c8 & 0x7FF
            words[5] = 1
            return words

        self.assertEqual(got, old_ccm(10, 3, 5),
                         "P1-1 changed the legacy five-axis CCM result")


if __name__ == "__main__":
    unittest.main()
