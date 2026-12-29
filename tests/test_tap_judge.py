"""Tap-vs-swipe classification for the settings-menu touch ring.

The pure helper lives in local/modules/a7r3_touch_judge.h so it can be
compiled and exercised on the host without the camera libraries.
"""

from __future__ import annotations

import os
from pathlib import Path
import shutil
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "local" / "modules" / "a7r3_touch_judge.h"
TOUCH = ROOT / "local" / "modules" / "a7r3_menu_touch.c"


def _find_zig():
    cands = []
    env = os.environ.get("ZIG_EXE")
    if env:
        cands.append(Path(env))
    which = shutil.which("zig")
    if which:
        cands.append(Path(which))
    cands += [ROOT / ".toolchain" / "ziglang" / "zig.exe",
              ROOT / ".toolchain" / "zig.exe"]
    for c in cands:
        try:
            if c and c.is_file():
                return str(c)
        except OSError:
            pass
    return None


HARNESS = r"""
#include <stdio.h>
#include "a7r3_touch_judge.h"

static int fails;
static void check(int cond, const char *name)
{
    if (!cond) { fails++; printf("FAIL %s\n", name); }
}

int main(void)
{
    int dir = 0;
    check(a7r3_tap_travel_ok(100, 100, 100, 100), "still");
    check(a7r3_tap_travel_ok(100, 100, 110, 100), "edge_x_plus");
    check(a7r3_tap_travel_ok(100, 100, 90, 90), "edge_diag");
    check(!a7r3_tap_travel_ok(100, 100, 111, 100), "move_x_over");
    check(!a7r3_tap_travel_ok(100, 100, 100, 89), "move_y_over");
    check(!a7r3_tap_travel_ok(100, 100, 300, 101), "horizontal_swipe");
    check(!a7r3_tap_travel_ok(100, 100, 101, 260), "vertical_swipe");
    check(a7r3_tap_travel_ok(100, 100, 100, 100), "orphan_release_same_point");

    check(!a7r3_tap_is_vertical_popup_swipe(0, -39, &dir), "popup_too_short");
    check(a7r3_tap_is_vertical_popup_swipe(0, -40, &dir) && dir == 1, "popup_up");
    check(a7r3_tap_is_vertical_popup_swipe(5, 90, &dir) && dir == -1, "popup_down");
    check(!a7r3_tap_is_vertical_popup_swipe(30, 60, &dir), "popup_too_diagonal");
    check(!a7r3_tap_is_vertical_popup_swipe(0, 10, &dir), "not_popup");

    printf("taps_fails=%d\n", fails);
    return fails ? 1 : 0;
}
"""


class TapJudgeSource(unittest.TestCase):
    def test_threshold_is_in_the_agreed_8_to_12_px_range(self) -> None:
        src = HEADER.read_text(encoding="utf-8")
        self.assertIn("#define A7R3_TAP_MAX_TRAVEL_PX 10", src)

    def test_menu_touch_drops_moves_before_fn_and_tap_paths(self) -> None:
        src = TOUCH.read_text(encoding="utf-8")
        tick = src.split("void a7r3_menu_touch_tick(void)", 1)[1]
        self.assertIn('#include "a7r3_touch_judge.h"', src)
        self.assertIn("if (!a7r3_tap_travel_ok(x0, y0, x, y))", tick)
        self.assertIn("a7r3_tap_is_vertical_popup_swipe(sx, sy, &swipe_dir)", tick)
        drop = tick.index("if (!a7r3_tap_travel_ok(x0, y0, x, y))")
        fn = tick.index("handle_fn_tap(fn_vp, x, y)")
        tap = tick.index("process_one_tap(x, y)")
        self.assertLess(drop, fn)
        self.assertLess(fn, tap)
        # Preserved touchfix behavior.
        self.assertIn("y >= 65 && dx >= -4 && dx <= 4 && dy >= -4 && dy <= 4", tick)
        self.assertIn("< 350u", tick)
        self.assertIn("g_last_tap_x = x;", tick)
        # The old code still cast the swipe direction as a boolean page direction.
        self.assertNotIn("popup_scroll(vsm, popup, st, lv, sy < 0 ? 1 : -1, 6);", tick)

    def test_orphan_release_has_zero_travel(self) -> None:
        input_c = (ROOT / "local" / "core" / "a7r3_input.c").read_text(encoding="utf-8")
        block = input_c.split("/* touchfix candidate31: very short / debounced touches", 1)[1]
        block = block.split("g_tap_last_w1 = 0u;", 1)[0]
        self.assertIn("e->x0 = tx;", block)
        self.assertIn("e->y0 = ty;", block)


class TapJudgeHost(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        d = ROOT / "build" / "agent-tap" / "test-tmp"
        d.mkdir(parents=True, exist_ok=True)
        (d / "harness.c").write_text(HARNESS, encoding="utf-8")
        gcc = shutil.which("gcc")
        zig = _find_zig()
        if not gcc and not zig:
            raise unittest.SkipTest("no host C compiler found (gcc or zig)")
        env = dict(os.environ)
        exe = d / "harness.exe"
        if gcc:
            cmd = [gcc, "-std=c11", "-O0", "-w",
                   "-I", str(ROOT / "local" / "modules"),
                   str(d / "harness.c"), "-o", str(exe)]
        else:
            (d / "zig-global").mkdir(exist_ok=True)
            (d / "zig-local").mkdir(exist_ok=True)
            env["ZIG_GLOBAL_CACHE_DIR"] = str(d / "zig-global")
            env["ZIG_LOCAL_CACHE_DIR"] = str(d / "zig-local")
            cmd = [zig, "cc", "-target", "x86-windows-gnu" if os.name == "nt" else "x86_64-linux-gnu",
                   "-std=c11", "-O0", "-w",
                   "-I", str(ROOT / "local" / "modules"),
                   str(d / "harness.c"), "-o", str(exe)]
        p = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=600)
        if p.returncode != 0:
            raise AssertionError("tap judge harness compile failed:\n" + p.stdout + p.stderr)
        cls.result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)

    def test_boundaries(self) -> None:
        self.assertEqual(self.result.returncode, 0, self.result.stdout + self.result.stderr)
        self.assertIn("taps_fails=0", self.result.stdout)


if __name__ == "__main__":
    unittest.main()
