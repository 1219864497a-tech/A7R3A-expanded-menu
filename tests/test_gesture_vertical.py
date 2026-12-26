"""Static checks for the A7R3A Fn vertical gesture port (P1-3).

Pure Python text analysis: no camera/USB access, no build, no shared artefacts
touched.  The contract inspected here lives in
``local/modules/a7r3_gesture.c`` (A7R3A A5 baseline + R3 main 434d69e vertical
Fn logic behind the explicit ``/tmp_bt/addon_fnswipe`` gate).
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GESTURE = ROOT / "local" / "modules" / "a7r3_gesture.c"


def _strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", " ", text)
    return text


def _squash(text: str) -> str:
    return " ".join(text.split())


def _matching_brace(code: str, open_index: int) -> int:
    depth = 0
    for index in range(open_index, len(code)):
        char = code[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return index
    raise AssertionError("unbalanced braces in gesture source")


class GestureVerticalStaticTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = GESTURE.read_text(encoding="utf-8")
        cls.code = _strip_comments(cls.raw)
        cls.flat = _squash(cls.code)

    # -- helpers ---------------------------------------------------------
    def _braced(self, pattern: str) -> str:
        match = re.search(pattern, self.code)
        if not match:
            self.fail(f"pattern not found in gesture source: {pattern}")
        open_index = self.code.find("{", match.end())
        self.assertGreaterEqual(open_index, 0, pattern)
        close_index = _matching_brace(self.code, open_index)
        return self.code[open_index + 1:close_index]

    def _function(self, name: str) -> str:
        return _squash(
            self._braced(r"\bstatic\s+\w[\w\s\*]*\b" + re.escape(name) + r"\s*\([^;{}]*\)\s*")
        )

    # -- what was ported -------------------------------------------------
    def test_vertical_r3_thresholds_are_present(self):
        for snippet in (
            "#define FN_OPEN_START_Y 380",
            "#define FN_SWIPE_MIN_DY 75",
            "#define FN_SWIPE_MAX_MS 450u",
        ):
            self.assertIn(snippet, self.flat, snippet)

    def test_fire_vertical_swipe_has_up_open_and_down_close_branches(self):
        body = self._function("fire_vertical_swipe")
        self.assertIn("if (dy > 0) {", body)
        self.assertIn("} else if (dy < 0) {", body)
        injection = "a7r3_input_send_key_click_passthrough(A7R3_KEY_FN, 20u)"
        self.assertEqual(body.count(injection), 2)
        self.assertIn('a7r3_log_hex("SDK_GES_FN=", 0UL);', body)
        self.assertIn('a7r3_log_hex("SDK_GES_FN=", 1UL);', body)
        # R3 injects with the passthrough-tagged helper, never the plain click.
        self.assertNotIn("a7r3_input_send_key_click(A7R3_KEY_FN", self.flat)

    # -- explicit, default-OFF opt-in ------------------------------------
    def test_gate_is_a_live_opt_in_file_and_not_created_here(self):
        self.assertIn('#define FN_SWIPE_GATE_PATH "/tmp_bt/addon_fnswipe"', self.flat)
        gate = _squash(self._braced(r"\bstatic\s+int\s+fn_vertical_gate_open\s*\(\s*void\s*\)\s*"))
        self.assertEqual(gate, "return a7r3_file_exists(FN_SWIPE_GATE_PATH) ? 1 : 0;")
        # Only the #define and the a7r3_file_exists() probe mention the path.
        self.assertEqual(self.code.count("FN_SWIPE_GATE_PATH"), 2)
        # The gesture module never creates the gate or hides another default.
        self.assertNotIn("O_CREAT", self.code)
        self.assertNotIn("a7r3_open", self.code)

    def test_fire_vertical_swipe_returns_before_cooldown_injection_or_logging_when_gate_off(self):
        body = self._function("fire_vertical_swipe")
        self.assertTrue(body.startswith("unsigned now = a7r3_now_ms(); if (!fn_vertical_gate_open()) return;"))
        self.assertLess(body.index("if (!fn_vertical_gate_open()) return;"), body.index("SWIPE_COOLDOWN_MS"))
        self.assertLess(body.index("SWIPE_COOLDOWN_MS"), body.index("a7r3_input_drain_taps()"))
        self.assertLess(body.index("a7r3_input_drain_taps()"), body.index("g_last_swipe_ms = now"))

    def test_all_vertical_entry_points_are_gate_guarded(self):
        # Definition + one call in eval_swipe() + one call in the GES_FN_SWIPE release.
        self.assertEqual(self.flat.count("fire_vertical_swipe("), 3)

        eval_body = self._function("eval_swipe")
        self.assertIn(
            "else if (fn_vertical_gate_open() && ady >= FN_SWIPE_MIN_DY "
            "&& ady >= 2 * adx && dur <= FN_SWIPE_MAX_MS) fire_vertical_swipe(dy, g_start_y);",
            eval_body,
        )

        swap_body = self._function("get_swipe_vec")
        self.assertIn("if (fn_vertical_gate_open()) {", swap_body)

        release = _squash(
            self._braced(r"\}\s*else\s+if\s*\(\s*g_state\s*==\s*GES_FN_SWIPE\s*\)\s*")
        )
        self.assertIn("else if (ev.fid == g_fn_fid && fn_vertical_gate_open()) {", release)

    # -- gate OFF keeps the A7R3A baseline decisions ---------------------
    def test_eval_swipe_gate_off_keeps_horizontal_then_tap_order(self):
        body = self._function("eval_swipe")
        horizontal = (
            "if (adx >= SWIPE_MIN_DX && adx >= 2 * ady && dur <= SWIPE_MAX_MS) "
            "fire_swipe(dx);"
        )
        vertical = (
            "else if (fn_vertical_gate_open() && ady >= FN_SWIPE_MIN_DY "
            "&& ady >= 2 * adx && dur <= FN_SWIPE_MAX_MS) fire_vertical_swipe(dy, g_start_y);"
        )
        tap = (
            "else if (g_max_move <= TAP_MAX_MOVE_PX && adx <= TAP_MAX_MOVE_PX "
            "&& ady <= TAP_MAX_MOVE_PX && dur <= TAP_MAX_MS) fire_group_tap(dur);"
        )
        for snippet in (horizontal, vertical, tap):
            self.assertIn(snippet, body, snippet)
        self.assertLess(body.index(horizontal), body.index(vertical))
        self.assertLess(body.index(vertical), body.index(tap))

    def test_get_swipe_vec_uses_r3_fallback_only_when_gate_open(self):
        body = self._function("get_swipe_vec")
        self.assertIn(
            "if (fn_vertical_gate_open()) { if (adx < SWIPE_MIN_DX && ady < FN_SWIPE_MIN_DY "
            "&& (g_cur_x != g_start_x || g_cur_y != g_start_y)) {",
            body,
        )
        baseline_else = "} else if (adx < SWIPE_MIN_DX && g_cur_x != g_start_x) {"
        self.assertIn(baseline_else, body)
        # The baseline fallback is the same body as before the port.
        fallback = body[body.index(baseline_else):]
        for snippet in (
            "dx = g_cur_x - g_start_x;",
            "dy = g_cur_y - g_start_y;",
            "adx = dx < 0 ? -dx : dx;",
            "ady = dy < 0 ? -dy : dy;",
            "*out_dx = dx;",
            "*out_dy = dy;",
            "*out_adx = adx;",
            "*out_ady = ady;",
            "*out_dur = ev->ms - g_start_ms;",
        ):
            self.assertIn(snippet, fallback, snippet)

    # -- context safety: clean liveview only for open, Fn open only for close
    def test_up_swipe_requires_bottom_band_clean_liveview_and_proven_queries(self):
        body = self._function("fire_vertical_swipe")
        up = body[body.index("} else if (dy < 0) {"):]
        up = up[up.index("{") + 1:]
        injection = "a7r3_input_send_key_click_passthrough(A7R3_KEY_FN, 20u)"
        reject = up[:up.index("a7r3_input_drain_taps()")]
        self.assertTrue(reject.lstrip().startswith("if ("))
        self.assertIn(") return;", reject)
        for token in (
            "!fn_core_queries_present()",
            "start_y < FN_OPEN_START_Y",
            "!fn_core_is_liveview()",
            "a7r3_menu_touch_menu_open()",
            "fn_core_fn_open()",
            "fn_core_wb_open()",
            "a7r3_lut_view_is_open()",
            "a7r3_display_cal_is_view_open()",
        ):
            self.assertIn(token, reject, token)
        # Reject must precede the only injection in the up branch.
        self.assertEqual(up.count(injection), 1)
        self.assertLess(up.index(injection), up.index("g_last_swipe_ms = now"))
        # A missing / false liveview query is never replaced by "not playback".
        self.assertNotIn("in_playback", body)
        self.assertNotIn("in_enlarge", body)
        self.assertNotIn("in_group", body)

    def test_down_swipe_requires_fn_open_before_injection(self):
        body = self._function("fire_vertical_swipe")
        down = body[body.index("if (dy > 0) {"):body.index("} else if (dy < 0) {")]
        injection = "a7r3_input_send_key_click_passthrough(A7R3_KEY_FN, 20u)"
        self.assertIn("if (!fn_core_fn_open()) return;", down)
        self.assertEqual(down.count(injection), 1)
        self.assertLess(down.index("if (!fn_core_fn_open()) return;"), down.index(injection))
        self.assertIn('a7r3_log_hex("SDK_GES_FN=", 0UL);', down)

    # -- weak helpers: linkable today, fail closed while missing ---------
    def test_missing_core_queries_are_weak_externs_and_fail_closed(self):
        for decl in (
            "extern int a7r3_menu_touch_fn_open(void) __attribute__((weak));",
            "extern int a7r3_menu_touch_wb_open(void) __attribute__((weak));",
            "extern int a7r3_pb_focus_is_liveview(void) __attribute__((weak));",
        ):
            self.assertIn(decl, self.flat)
        # No strong local definition may shadow the owning core modules.
        for name in (
            "a7r3_menu_touch_fn_open",
            "a7r3_menu_touch_wb_open",
            "a7r3_pb_focus_is_liveview",
        ):
            self.assertIsNone(
                re.search(r"\bint\s+" + name + r"\s*\([^;{}]*\)\s*\{", self.code),
                f"{name} must stay owned by menu_touch/pb_focus",
            )

        self.assertEqual(
            self._function("fn_core_fn_open"),
            "return (a7r3_menu_touch_fn_open && a7r3_menu_touch_fn_open()) ? 1 : 0;",
        )
        self.assertEqual(
            self._function("fn_core_wb_open"),
            "return (a7r3_menu_touch_wb_open && a7r3_menu_touch_wb_open()) ? 1 : 0;",
        )
        self.assertEqual(
            self._function("fn_core_is_liveview"),
            "return (a7r3_pb_focus_is_liveview && a7r3_pb_focus_is_liveview()) ? 1 : 0;",
        )
        self.assertEqual(
            self._function("fn_core_queries_present"),
            "return (a7r3_menu_touch_fn_open && a7r3_menu_touch_wb_open "
            "&& a7r3_pb_focus_is_liveview) ? 1 : 0;",
        )

    # -- existing A7R3A A5 gesture / state machine is preserved -----------
    def test_a5_horizontal_fn_belt_gesture_is_still_present(self):
        for snippet in (
            "#define FN_SWIPE_SPLIT_Y 304",
            "#define FN_SWIPE_STEP_PX 46",
            "#define FN_SWIPE_COOLDOWN_MS 55u",
            "#define SWIPE_MIN_DX 80",
            "#define SWIPE_MAX_MS 400u",
            "#define SWIPE_COOLDOWN_MS 300u",
            "GES_IDLE = 0, GES_ONE, GES_PINCH, GES_WAIT_ALL_UP, GES_FN_SWIPE",
            "a7r3_menu_touch_fn_belt_open()",
            "a7r3_menu_touch_fn_dial_step((dx > 0) ? +1 : -1)",
            "g_fn_steps++",
            'a7r3_log_hex("SDK_GES_FNSTEP=", (unsigned long)g_fn_steps);',
            'a7r3_log_hex("SDK_GESTURE_SWIPE=", (unsigned long)(dx > 0 ? 1u : 0u));',
            "fire_pinch(+1, d_cur)",
            "fire_pinch(-1, d_cur)",
            "fire_group_tap(dur)",
            "void a7r3_gesture_install(void)",
            "void a7r3_gesture_remove(void)",
            "void a7r3_gesture_set_enabled(int enable)",
            "int a7r3_gesture_get_enabled(void)",
            "void a7r3_gesture_tick(void)",
        ):
            self.assertIn(snippet, self.flat, snippet)
        self.assertEqual(self.flat.count("a7r3_menu_touch_fn_belt_open()"), 2)

    def test_fn_belt_touch_down_still_opens_a5_state_and_records_start_sample(self):
        entry = _squash(
            self._braced(
                r"if\s*\(\s*ev\.phase\s*==\s*1\s*&&\s*ev\.y\s*<\s*FN_SWIPE_SPLIT_Y"
                r"\s*&&\s*a7r3_menu_touch_fn_belt_open\(\)\s*\)\s*"
            )
        )
        for snippet in (
            "g_state = GES_FN_SWIPE;",
            "g_fn_fid = ev.fid;",
            "g_fn_anchor_x = ev.x;",
            "g_fn_last_step_ms = 0u;",
            "g_fn_swiped = 0;",
            # R3 434d69e: touch-down sample for the release-time vector check.
            "g_start_x = ev.x;",
            "g_start_y = ev.y;",
            "g_cur_x = ev.x;",
            "g_cur_y = ev.y;",
            "g_start_ms = ev.ms;",
        ):
            self.assertIn(snippet, entry, snippet)

    def test_a5_dial_step_branch_is_unchanged_and_tracks_current_point(self):
        start = self.code.index("case GES_FN_SWIPE:")
        end = self.code.index("case GES_ONE:", start)
        move = _squash(self.code[start:end])
        for snippet in (
            "if (active_slot_count() != 1 || !a7r3_menu_touch_fn_belt_open()) "
            "{ g_state = GES_WAIT_ALL_UP; }",
            "else if (ev.fid == g_fn_fid) { int dx = ev.x - g_fn_anchor_x; "
            "g_cur_x = ev.x; g_cur_y = ev.y;",
            "if ((dx >= FN_SWIPE_STEP_PX || dx <= -FN_SWIPE_STEP_PX) && "
            "(unsigned)(ev.ms - g_fn_last_step_ms) >= FN_SWIPE_COOLDOWN_MS) {",
            "(void)a7r3_menu_touch_fn_dial_step((dx > 0) ? +1 : -1);",
            "g_fn_anchor_x = ev.x;",
            "g_fn_last_step_ms = ev.ms;",
            "g_fn_swiped = 1;",
            "g_fn_steps++;",
            'a7r3_log_hex("SDK_GES_FNSTEP=", (unsigned long)g_fn_steps);',
            "a7r3_input_drain_taps();",
        ):
            self.assertIn(snippet, move, snippet)

    def test_fn_swipe_release_keeps_dial_first_then_gated_vertical_fallback(self):
        release = _squash(
            self._braced(r"\}\s*else\s+if\s*\(\s*g_state\s*==\s*GES_FN_SWIPE\s*\)\s*")
        )
        self.assertTrue(
            release.startswith(
                "if (g_fn_swiped) { a7r3_input_drain_taps(); } "
                "else if (ev.fid == g_fn_fid && fn_vertical_gate_open()) {"
            )
        )
        for snippet in (
            "int dx, dy, adx, ady;",
            "unsigned dur;",
            "get_swipe_vec(&ev, &dx, &dy, &adx, &ady, &dur);",
            "if (dy >= FN_SWIPE_MIN_DY && ady >= 2 * adx && dur <= FN_SWIPE_MAX_MS) "
            "fire_vertical_swipe(dy, g_start_y);",
            "g_fn_swiped = 0;",
            "g_state = (active_slot_count() == 0) ? GES_IDLE : GES_WAIT_ALL_UP;",
        ):
            self.assertIn(snippet, release, snippet)
        # A horizontal dial step (g_fn_swiped) suppresses the vertical fallback.
        self.assertLess(release.index("if (g_fn_swiped)"), release.index("fn_vertical_gate_open()"))


class GestureCoreQueriesIntegrationTests(unittest.TestCase):
    """The weak queries are now supplied by menu_touch and pb_focus."""

    def test_menu_touch_exports_fn_and_wb_queries(self):
        touch = (ROOT / "local" / "modules" / "a7r3_menu_touch.c").read_text(encoding="utf-8")
        touch_h = (ROOT / "local" / "modules" / "a7r3_menu_touch.h").read_text(encoding="utf-8")
        self.assertIn("int a7r3_menu_touch_fn_open(void)", touch)
        self.assertIn("int a7r3_menu_touch_wb_open(void)", touch)
        self.assertIn("int  a7r3_menu_touch_fn_open(void);", touch_h)
        self.assertIn("int  a7r3_menu_touch_wb_open(void);", touch_h)
        self.assertIn("return fn_view_valid(&fn);", touch)
        self.assertIn("return (g_wb_hooked && g_cur_wb_view != NULL) ? 1 : 0;", touch)

    def test_pb_focus_context_helpers_work_with_pb_focus_disabled(self):
        focus = (ROOT / "local" / "modules" / "a7r3_pb_focus.c").read_text(encoding="utf-8")
        focus_h = (ROOT / "local" / "modules" / "a7r3_pb_focus.h").read_text(encoding="utf-8")
        self.assertIn("int  a7r3_pb_focus_is_liveview(void);", focus_h)

        # The persistent/no-gate configuration installs gesture but deliberately
        # skips pb_focus, leaving g_pb_installed=0 and g_vu2_base=0.  The shared
        # read-only flag reader used by playback/enlarge/liveview queries must
        # therefore resolve viewUnified2 itself, with a readability check before
        # dereferencing it.
        start = focus.index("static int read_pb_flags(")
        end = focus.index("int a7r3_pb_focus_in_playback(void)", start)
        helper = _strip_comments(focus[start:end])
        self.assertIn('base = a7r3_mod_base("/viewUnified2.so");', helper)
        self.assertIn("a7r3_pm_readable((const void *)(base + VU2_CUR_PB_BASE_OFF), 0x30u)", helper)
        self.assertIn("*(const volatile unsigned *)(base + VU2_CUR_PB_BASE_OFF)", helper)
        self.assertIn("*(const volatile uint8_t *)(base + VU2_ENLARGE_OPEN_OFF)", helper)
        self.assertIn("*(const volatile uint8_t *)(base + VU2_MOVIE_PB_OFF)", helper)
        self.assertNotIn("g_pb_installed", helper)
        self.assertNotIn("g_pb_enabled", helper)

        # All three gesture context queries must go through that fallback.
        slices = (
            ("a7r3_pb_focus_in_playback", "a7r3_pb_focus_is_liveview"),
            ("a7r3_pb_focus_is_liveview", "a7r3_pb_focus_in_enlarge"),
            ("a7r3_pb_focus_in_enlarge", "a7r3_pb_focus_in_group_cover"),
        )
        for name, next_name in slices:
            start = focus.index(f"int {name}(void)")
            end = focus.index(f"int {next_name}(void)", start)
            body = _squash(_strip_comments(focus[start:end]))
            self.assertIn("if (!read_pb_flags(&st, &enl, &mov)) return 0;", body, name)
            self.assertNotIn("g_pb_installed", body, name)
            self.assertNotIn("g_pb_enabled", body, name)

        # The pb_focus hooks themselves remain opt-in; only the read-only
        # gesture queries gained the fallback.
        install = focus[focus.index("int a7r3_pb_focus_install(void)"):]
        self.assertIn("g_vu2_base = vu2_base;", install)
        self.assertIn("g_pb_installed = 1;", install)

    def test_playback_swipe_and_pinch_use_the_installed_gesture_queries(self):
        gesture = _strip_comments(GESTURE.read_text(encoding="utf-8"))
        swipe = gesture[gesture.index("static void fire_swipe("):
                         gesture.index("static void fire_vertical_swipe(",
                                       gesture.index("static void fire_swipe("))]
        self.assertIn("else if (a7r3_pb_focus_in_playback()) {", swipe)
        self.assertIn("key = (dx > 0) ? A7R3_KEY_LEFT : A7R3_KEY_RIGHT;", swipe)
        self.assertIn("a7r3_input_send_key_click(key, 20u);", swipe)

        pinch = gesture[gesture.index("static int fire_pinch("):
                        gesture.index("static void enter_pinch(", gesture.index("static int fire_pinch("))]
        self.assertIn("in_enl = a7r3_pb_focus_in_enlarge();", pinch)
        self.assertIn("in_pb  = a7r3_pb_focus_in_playback();", pinch)
        self.assertIn("key = A7R3_KEY_TELE;", pinch)
        self.assertIn("key = A7R3_KEY_WIDE;", pinch)


if __name__ == "__main__":
    unittest.main()
