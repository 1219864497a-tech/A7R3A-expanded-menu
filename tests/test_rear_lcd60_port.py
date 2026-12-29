"""Contract checks for the V2.10 rear-LCD 60fps port (source/host only)."""
from __future__ import annotations

import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


class RearLcd60Contract(unittest.TestCase):
    def test_runtime_symbols_are_in_the_verified_map(self) -> None:
        module = read("local/modules/a7r3_rear_lcd60.c")
        approved = set(json.loads(read("tools/rt_map.json")))
        for key in ("LIBOBJ_BKUP_READ_REAL", "VU2_BKUP_READ_GOT_OFF",
                    "VU2_SET_EE_FPS_NOADP"):
            self.assertIn(key, approved)
        self.assertIn('a7r3_rt_got("viewUnified2.so"', module)
        self.assertIn('a7r3_rt_func("libObj.so"', module)
        self.assertIn('a7r3_rt_func("viewUnified2.so"', module)
        self.assertNotIn("0x008cb9fcUL", module.lower())

    def test_install_is_fail_closed_and_never_aborts_other_features(self) -> None:
        module = read("local/modules/a7r3_rear_lcd60.c")
        entry = read("local/a7r3a_entry.c")
        self.assertIn("if (!bkup_read_off || !set_ee_fps_off)", module)
        self.assertIn("if (rc != 0 || !a7r3_rear_lcd60_is_ready())", entry)
        self.assertIn("live &= ~A7R3A_LIFE_REAR_LCD60;", entry)
        self.assertIn("if ((uintptr_t)map >= (uintptr_t)-4096)", module)
        self.assertIn("if (g_set_ee_fps)\n            g_set_ee_fps(1);", module)
        self.assertIn("*g_got_slot == (unsigned long)(uintptr_t)&rlcd60_bkup_read_hook",
                      module)
        # The GOT slot must be checked against the resolved A7R3A target and only
        # written after all checks pass.
        check = module.index("*got_slot != (obj_base + bkup_read_off)")
        write = module.index("*got_slot = (unsigned long)(uintptr_t)&rlcd60_bkup_read_hook")
        self.assertLess(check, write)

    def test_preference_is_off_by_default_live_on_user_toggle_and_reset(self) -> None:
        menu = read("local/modules/a7r3_native_tab7.c")
        cfg = read("local/modules/a7r3_config.c")
        self.assertIn("case PROC_ID_EXT_REAR_LCD60:", menu)
        self.assertIn("a7r3_rear_lcd60_get_enabled() ? 0 : 1", menu)
        self.assertIn("a7r3_rear_lcd60_set_enabled(val == 0 ? 1 : 0, 1)", menu)
        self.assertEqual(menu.count("if (proc_id == PROC_ID_EXT_REAR_LCD60)"), 2)
        self.assertIn("a7r3_rear_lcd60_reset();", menu)
        self.assertIn('{ "rear_lcd60", 0, 1, r_one, a7r3_rear_lcd60_get_enabled, cfg_rear_lcd60_set }', cfg)
        self.assertIn("a7r3_rear_lcd60_set_enabled(v, 0);", cfg)

    def test_new_hook_has_one_lifecycle_bit_and_is_torn_down_before_ui(self) -> None:
        lifecycle = read("local/a7r3a_lifecycle.h")
        entry = read("local/a7r3a_entry.c")
        self.assertIn("A7R3A_LIFE_REAR_LCD60 = 1u << 20", lifecycle)
        self.assertIn("#define A7R3A_LIFE_ALL 0x7fffffu", lifecycle)
        self.assertIn("A7R3A_LIFE_REAR_LCD60,\n    A7R3A_LIFE_DUAL,", lifecycle)
        self.assertIn("case A7R3A_LIFE_REAR_LCD60:", entry)
        self.assertLess(lifecycle.index("A7R3A_LIFE_TAB7,"),
                        lifecycle.index("A7R3A_LIFE_REAR_LCD60,"))
        self.assertIn('"modules\\a7r3_rear_lcd60.c"', read("build.ps1"))


if __name__ == "__main__":
    unittest.main()
