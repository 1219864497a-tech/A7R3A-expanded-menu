"""Static safety checks for the opt-in A7R3A focus-bracket core port.

This is an offline source check: the port is default-OFF (/tmp_bt/addon_focus),
has no device test yet, and must never be enabled without explicit approval.
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8", errors="replace")


FB_C = read("local/modules/a7r3_focus_bracket.c")
FB_H = read("local/modules/a7r3_focus_bracket.h")
ENTRY = read("local/a7r3a_entry.c")
LIFE = read("local/a7r3a_lifecycle.h")
STUBS = read("local/a7r3a_stubs.c")
SFX_C = read("local/modules/a7r3_shutter_sfx.c")
SFX_H = read("local/modules/a7r3_shutter_sfx.h")
BUILD = read("build.ps1")
OFFSETS_H = read("include/a7r3a_offsets.h")


class FocusBracketR3APort(unittest.TestCase):
    def test_every_used_r3_offset_is_replaced_by_a7r3a_value(self) -> None:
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
            "LIBMPR_PREREG_DCF_REAL": 0x00872BC1,
            "LIBMPR_END_GROUP_REAL": 0x0086D609,
            "LIBMPR_WRITE_STILL_REAL": 0x0086D56B,
        }
        for name, value in expected.items():
            with self.subTest(name=name):
                m = re.search(rf"#define\s+{name}\s+(0x[0-9a-fA-F]+)UL", FB_C)
                self.assertIsNotNone(m, name)
                self.assertEqual(int(m.group(1), 16), value, name)
        # R3 v3.10 old values must not survive in the A7R3A override.
        for old in ("0x002e8ded", "0x003d19ad", "0x003d190d", "0x003d1c25",
                    "0x003ce3f1", "0x003ce43f", "0x003ce579", "0x003ce6e1",
                    "0x003ce731", "0x000fc3dc", "0x0121b5a8", "0x0121bc9c",
                    "0x0121c1dc", "0x00882059", "0x0087caa1", "0x0087ca03"):
            self.assertNotIn(old, FB_C.lower(), old)
        # The constants that are not exported symbols on A7R3A were intentionally
        # dropped from code (their names may appear in the explanatory comment).
        code = re.sub(r"/\*.*?\*/", "", FB_C, flags=re.S)
        self.assertNotIn("VU2_STEP_FOCUS_NEAR", code)
        self.assertNotIn("VU2_STEP_FOCUS_FAR", code)
        self.assertRegex(OFFSETS_H, r"#define\s+LIBOBJ_PLT0_OFF\s+0x000FC450u")

    def test_no_r3_double_exp_long_exp_or_native_helpers_in_v31_core(self) -> None:
        # v3.1 core is self-contained on top of existing local APIs; later main-only
        # hooks are intentionally not present in this first opt-in port.
        for token in ("a7r3_dexp_", "a7r3_long_exp_", "a7r3_native_tab7_",
                      "a7r3_focus_bracket_view_"):
            self.assertNotIn(token, FB_C)
        # MPR hooks still present exactly as the R3 grouping feature.
        self.assertIn("static void install_mpr_group_hooks(void)", FB_C)
        self.assertIn("static void remove_mpr_group_hooks(void)", FB_C)
        # A7R3A first opt-in version defaults the unverified MPR grouping OFF.
        self.assertIn("static volatile int g_cfg_group_photos = 0;", FB_C)

    def test_optional_gate_is_default_off_and_lifecycle_managed(self) -> None:
        self.assertIn('#define GATE_FOCUS "/tmp_bt/addon_focus"', ENTRY)
        self.assertIn("want_focus   = full_features && a7r3_file_exists(GATE_FOCUS);", ENTRY)
        block = ENTRY.split("if (want_focus) {", 1)[1].split("if (want_grid) {", 1)[0]
        self.assertIn("rc = a7r3_focus_bracket_install();", block)
        self.assertIn("live |= A7R3A_LIFE_FOCUS_BRACKET;", block)
        self.assertIn("a7r3_focus_bracket_remove();", block)
        self.assertIn("live &= ~A7R3A_LIFE_FOCUS_BRACKET;", block)
        self.assertIn("if (rc != 0 || !a7r3_focus_bracket_is_ready())", block)
        # No unconditional installation: it only occurs inside the gated block.
        self.assertEqual(ENTRY.count("a7r3_focus_bracket_install()"), 1)
        self.assertEqual(ENTRY.count("a7r3_focus_bracket_remove()"), 2)  # switch + fail cleanup
        self.assertIn("A7R3A_LIFE_FOCUS_BRACKET = 1u << 21", LIFE)
        self.assertIn("#define A7R3A_LIFE_ALL 0x3fffffu", LIFE)
        order = LIFE.split("static const unsigned A7R3A_TEARDOWN_ORDER[] = {", 1)[1]
        self.assertIn("A7R3A_LIFE_FOCUS_BRACKET", order)
        self.assertIn("case A7R3A_LIFE_FOCUS_BRACKET: a7r3_focus_bracket_remove(); break;", ENTRY)

    def test_full_build_includes_module_and_weak_stubs_cover_all_exports(self) -> None:
        self.assertIn('(Join-Path $src "modules\\a7r3_focus_bracket.c")', BUILD)
        for fn in ("install", "remove", "reset", "is_ready", "is_running",
                   "start_or_stop", "get_shots_idx", "set_shots_idx",
                   "get_step_idx", "set_step_idx", "get_dir", "set_dir",
                   "get_auto_return", "set_auto_return", "get_group_photos",
                   "set_group_photos"):
            with self.subTest(fn=fn):
                self.assertRegex(STUBS, rf"WEAK\s+[^\n]*a7r3_focus_bracket_{fn}\s*\(")
                self.assertRegex(FB_H + FB_C, rf"a7r3_focus_bracket_{fn}\s*\(")

    def test_focus_bracket_worker_uses_unconditional_shot_sequence(self) -> None:
        self.assertIn("a7r3_shutter_sfx_get_shot_seq()", FB_C)
        self.assertIn("unsigned a7r3_shutter_sfx_get_shot_seq(void);", SFX_H)
        self.assertIn("unsigned a7r3_shutter_sfx_get_shot_seq(void)\n{", SFX_C)
        hook = SFX_C.split("static int parse_reccnt_hook(void *self, void *msg)", 1)[1].split(
            "static void refresh_eshutter_state(void)", 1
        )[0]
        self.assertIn("g_shot_event_seq++;", hook)
        # Counter increments before the SFX-mode gate; SFX OFF must still count shots.
        self.assertLess(hook.index("g_shot_event_seq++;"), hook.index("if (mode != A7R3_SFX_MODE_OFF)"))
        self.assertIn("return g_shot_event_seq;", SFX_C)
        # v2.2 trigger snapshot still exists and is now inside the mode gate.
        self.assertIn("g_trigger_state = ((uint32_t)(unsigned)mode << 8)", hook)
        self.assertIn("g_trigger_seq++;", hook)

    def test_default_no_gate_does_not_install_or_touch_camera(self) -> None:
        # The module is opt-in and the only install call is the gated block above.
        self.assertIn("want_focus   = full_features && a7r3_file_exists(GATE_FOCUS);", ENTRY)
        # Camera-side code still never calls rmmod/Flash/Backup paths in this module.
        self.assertNotIn("rmmod", FB_C)
        self.assertNotIn("/dev/nflash", FB_C)
        self.assertNotIn("Backup_", FB_C)

    def test_tab7_page4_submenu_is_wired_to_all_focus_bracket_procs(self) -> None:
        tab = read("local/modules/a7r3_native_tab7.c")
        ids = {
            "PROC_ID_EXT_FB_SUBMENU": 0x7F4A,
            "PROC_ID_EXT_FB_START": 0x7F4B,
            "PROC_ID_EXT_FB_SHOTS": 0x7F4C,
            "PROC_ID_EXT_FB_STEP": 0x7F4D,
            "PROC_ID_EXT_FB_DIR": 0x7F4E,
            "PROC_ID_EXT_FB_RETURN": 0x7F4F,
            "PROC_ID_EXT_FB_GROUP": 0x7F50,
            "PROC_ID_EXT_MAX": 0x7F50,
        }
        for name, value in ids.items():
            with self.subTest(name=name):
                m = re.search(rf"#define\s+{name}\s+(0x[0-9a-fA-F]+)", tab)
                self.assertIsNotNone(m, name)
                self.assertEqual(int(m.group(1), 16), value, name)
        # New menu strings occupy only the free 0x1d4..0x1ff window.
        strings = {m.group(1): int(m.group(2), 16)
                   for m in re.finditer(r"#define\s+(STR_SYN_FB_[A-Z0-9_]+)\s+(0x7f01[0-9a-fA-F]+)", tab)}
        self.assertTrue(strings)
        self.assertGreaterEqual(min(strings.values()), 0x7F0101D4)
        self.assertLessEqual(max(strings.values()), 0x7F0101FF)
        self.assertIn("g_sub_fb_root", tab)
        self.assertIn("static void *g_p4_ptrs[2] = { &g_sub_lut_detail_root, &g_sub_fb_root };", tab)
        self.assertIn("zero_node(&g_page_nodes[3], node_vptr, g_p4_ptrs, 2, &g_page4_props);", tab)
        self.assertIn("zero_node(&g_sub_fb_p1_nodes[0], node_vptr, NULL,", tab)
        self.assertIn("zero_node(&g_sub_fb_root, node_vptr, g_sub_fb_page_ptrs, 1, &g_sub_fb_root_props);", tab)
        self.assertIn("is_fb_proc(proc_id) && !a7r3_focus_bracket_is_ready()", tab)
        self.assertEqual(tab.count("is_fb_proc(proc_id) && !a7r3_focus_bracket_is_ready()"), 2)
        # get / set / exec / reset plumbing exists.
        self.assertIn("case PROC_ID_EXT_FB_SHOTS:\n            *out_val = a7r3_focus_bracket_get_shots_idx();", tab)
        self.assertIn("case PROC_ID_EXT_FB_STEP:\n            a7r3_focus_bracket_set_step_idx(val);", tab)
        self.assertIn("case PROC_ID_EXT_FB_START:\n            a7r3_focus_bracket_start_or_stop();", tab)
        self.assertIn("a7r3_focus_bracket_reset();", tab)
        # Default OFF: no-gate install branch remains the only a7r3_focus_bracket_install call.
        self.assertEqual(ENTRY.count("a7r3_focus_bracket_install()"), 1)


if __name__ == "__main__":
    unittest.main()
