"""A1.1 playback delete-confirmation guard contracts (offline only).

Source port of V2 commit 2c4e082: while a native confirmation dialog suppresses
the playback focus reticle, UP must reach the dialog and the scope overlay must
stay hidden.  These checks do not connect to a camera or prove device behavior.
"""
from __future__ import annotations

from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
V2_COMMIT = "2c4e0826b4b460f90ac6d635cae5a53288277975"


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


class PlaybackDeleteGuardContract(unittest.TestCase):
    def test_v2_commit_is_pinned(self) -> None:
        self.assertEqual(V2_COMMIT, "2c4e0826b4b460f90ac6d635cae5a53288277975")

    def test_first_up_press_is_not_consumed_while_delete_dialog_is_active(self) -> None:
        pb = read("local/modules/a7r3_pb_wave.c")
        key_cb = pb.split("static int pb_wave_key_cb(unsigned code, unsigned status)", 1)[1]
        key_cb = key_cb.split("static int pb_wave_touch_cb", 1)[0]

        cond = key_cb.index("if (status == 1u && g_mode != 0")
        guard = key_cb.index("if (a7r3_fb_pb_box_is_suppressed())", cond)
        scope_open = key_cb.index("if (!g_scope_page)", cond)
        self.assertLess(guard, scope_open)
        self.assertNotIn("g_scope_page = 1;", key_cb[cond:guard])

        guard_block = key_cb[guard:scope_open]
        for token in ("g_up_swallow = 0;", "a7r3_dsb();", "return 0;"):
            self.assertIn(token, guard_block)
        self.assertNotIn("return 1;", guard_block)

    def test_scope_hides_immediately_while_dialog_suppression_is_active(self) -> None:
        pb = read("local/modules/a7r3_pb_wave.c")
        tick = pb.split("void a7r3_pb_wave_tick(void)", 1)[1]
        tick = tick.split("void a7r3_pb_wave_remove(void)", 1)[0]

        cond = tick.index("if (g_mode == 0 || !g_scope_page")
        hide = tick.index("wave_hide();", cond)
        early_exit = tick[cond:hide]
        self.assertIn("a7r3_fb_pb_box_is_suppressed()", early_exit)
        self.assertIn("return;", tick[hide:tick.index("if (g_shown)", hide)])
        self.assertLess(hide, tick.index("if (g_shown)", cond))
        self.assertLess(hide, tick.index("pb_render(", cond))

    def test_suppression_flags_come_from_existing_playback_focus_path(self) -> None:
        focus = read("local/modules/a7r3_pb_focus.c")
        fb = read("local/core/a7r3_fb.c")
        fb_h = read("local/core/a7r3_fb.h")
        pb = read("local/modules/a7r3_pb_wave.c")

        self.assertIn('#include "a7r3_fb.h"', pb)
        self.assertIn("int  a7r3_fb_pb_box_is_suppressed(void);", fb_h)
        self.assertIn("int a7r3_fb_pb_box_is_suppressed(void)", fb)
        self.assertIn("a7r3_fb_pb_box_suppress();", focus)
        cb = focus.split("static void pb_nonnative_key_cb(unsigned code)", 1)[1]
        cb = cb.split("static unsigned rd16", 1)[0]
        self.assertLess(cb.index("a7r3_fb_pb_box_is_active()"),
                        cb.index("a7r3_fb_pb_box_suppress();"))
        self.assertIn("a7r3_input_set_nonnative_cb(pb_nonnative_key_cb);", focus)


if __name__ == "__main__":
    unittest.main()
