"""EV hold is independent of the physical EV-dial shield (V2.10 semantics).

The host harness includes the real local module and executes the actual key
callback/tick against small stubs.  Fake sys/input headers replace only the
ARM-specific target layer, so this case also runs from a clean source checkout.
"""
from __future__ import annotations

import os
from pathlib import Path
import shutil
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
EV = ROOT / "local" / "modules" / "a7r3_ev_dial.c"


def find_zig():
    env = os.environ.get("ZIG_EXE")
    candidates = [Path(env)] if env else []
    which = shutil.which("zig")
    if which:
        candidates.append(Path(which))
    candidates += [
        ROOT / ".toolchain" / "ziglang" / "zig.exe",
        ROOT / ".toolchain" / "zig.exe",
    ]
    return next((str(p) for p in candidates if p.is_file()), None)


FAKE_SYS_H = r"""
#ifndef A7R3_SYS_H
#define A7R3_SYS_H
#include <stddef.h>
#include <stdint.h>
#define A7R3_KEY_AEL 101u
#define A7R3_KEY_VG_AEL 102u
#define A7R3_KEY_REC 103u
void a7r3_log_str(const char *text);
void a7r3_log_hex(const char *prefix, unsigned long v);
unsigned a7r3_now_ms(void);
unsigned long a7r3_mod_base(const char *needle);
int a7r3_pm_readable(const void *p, unsigned len);
static inline void a7r3_dsb(void) { }
void *memcpy(void *dst, const void *src, size_t n);
#endif
"""

FAKE_INPUT_H = r"""
#ifndef A7R3_INPUT_H
#define A7R3_INPUT_H
typedef int (*a7r3_key_raw_cb)(unsigned code, unsigned w1, unsigned w2);
#define A7R3_KEY_FN 201u
#define A7R3_KEY_MENU 202u
#define A7R3_KEY_C1 203u
#define A7R3_KEY_C2 204u
#define A7R3_KEY_C3 205u
#define A7R3_KEY_C4 206u
#define A7R3_KEY_VG_C1 207u
#define A7R3_KEY_KURU_LEFT 301u
#define A7R3_KEY_WHEEL_LEFT 302u
#define A7R3_KEY_KURU2_LEFT 303u
#define A7R3_KEY_RING_LEFT 304u
#define A7R3_KEY_WHEEL2_LEFT 305u
#define A7R3_KEY_VG_WHEEL_LEFT 306u
#define A7R3_KEY_VG_WHEEL2_LEFT 307u
#define A7R3_KEY_WHEEL3_LEFT 308u
#define A7R3_KEY_KURU_RIGHT 311u
#define A7R3_KEY_WHEEL_RIGHT 312u
#define A7R3_KEY_KURU2_RIGHT 313u
#define A7R3_KEY_RING_RIGHT 314u
#define A7R3_KEY_WHEEL2_RIGHT 315u
#define A7R3_KEY_VG_WHEEL_RIGHT 316u
#define A7R3_KEY_VG_WHEEL2_RIGHT 317u
#define A7R3_KEY_WHEEL3_RIGHT 318u
#define A7R3_KEY_RING 321u
#define A7R3_KEY_RING2 322u
#define A7R3_KEY_WHEEL 323u
#define A7R3_KEY_VG_WHEEL 324u
#define A7R3_KEY_WHEEL2 325u
#define A7R3_KEY_VG_WHEEL2 326u
#define A7R3_KEY_KURU 327u
#define A7R3_KEY_KURU2 328u
#define A7R3_KEY_WHEEL3 329u
static inline int a7r3_input_match_shortcut(int mode, unsigned code)
{
    if (mode == 1) return code == A7R3_KEY_FN;
    if (mode == 2) return code == A7R3_KEY_MENU;
    if (mode == 3) return code == A7R3_KEY_C1 || code == A7R3_KEY_VG_C1;
    if (mode == 4) return code == A7R3_KEY_C2;
    if (mode == 5) return code == A7R3_KEY_C3;
    if (mode == 6) return code == A7R3_KEY_C4;
    return 0;
}
void a7r3_input_set_ev_hold_cb(a7r3_key_raw_cb cb);
void a7r3_input_set_ev_dial_shield(int enable);
int a7r3_input_get_ev_dial_shield(void);
int a7r3_input_send_key_click_passthrough(unsigned key_code, unsigned hold_ms);
#endif
"""

HARNESS = r"""
#include <stdint.h>
#include <stdio.h>
#include "a7r3_sys.h"
#include "a7r3_input.h"
#include "a7r3_lut_view.h"
#include "a7r3_menu_touch.h"
#include "a7r3_display_cal.h"
#include "a7r3_shoot_assist.h"

static int shield;
static int shield_calls;
static int lut_shortcut;
static int lut_shortcut_sets;
static int reinjected;
static int bias;
static int bias_sets;
static unsigned fake_now = 1000u;

unsigned a7r3_now_ms(void) { return fake_now; }
void a7r3_log_str(const char *text) { (void)text; }
void a7r3_log_hex(const char *prefix, unsigned long v) { (void)prefix; (void)v; }
unsigned long a7r3_mod_base(const char *needle) { (void)needle; return 0ul; }
int a7r3_pm_readable(const void *p, unsigned len) { (void)p; (void)len; return 0; }
uintptr_t a7r3_shoot_assist_find_symbol(const char *name) { (void)name; return 0u; }
int a7r3_menu_touch_menu_open(void) { return 0; }
int a7r3_lut_view_is_open(void) { return 0; }
int a7r3_lut_view_is_ready(void) { return 1; }
int a7r3_lut_view_get_shortcut(void) { return lut_shortcut; }
void a7r3_lut_view_set_shortcut(int mode) { lut_shortcut_sets++; lut_shortcut = mode; }
int a7r3_display_cal_is_view_open(void) { return 0; }
void a7r3_input_set_ev_hold_cb(a7r3_key_raw_cb cb) { (void)cb; }
int a7r3_input_send_key_click_passthrough(unsigned key_code, unsigned hold_ms)
{ (void)key_code; (void)hold_ms; reinjected++; return 1; }
int a7r3_input_get_ev_dial_shield(void) { return shield; }
void a7r3_input_set_ev_dial_shield(int enable)
{ shield_calls++; shield = enable ? 1 : 0; }
static void fake_get_bias(void) { }
static int fake_bias(void) { return bias; }
static int fake_step(void) { return 1; }
static void fake_set_bias(int b, int m, int a)
{ (void)m; (void)a; bias = b; bias_sets++; }

#include "a7r3_ev_dial.c"

static int fails;
static void check(int condition, const char *name)
{
    if (!condition) { fails++; printf("FAIL %s\n", name); }
}

int main(void)
{
    g_ready = 1;
    g_ev_get_bias = fake_bias;
    g_ev_get_step = fake_step;
    g_ev_set_bias = fake_set_bias;

    /* Selecting a hold key must not switch on the physical EV shield. */
    shield = 0;
    shield_calls = 0;
    a7r3_ev_dial_apply_hold_key(A7R3_EV_HOLD_AEL);
    check(g_hold_mode == A7R3_EV_HOLD_AEL, "hold_key_selected");
    check(shield == 0 && shield_calls == 0, "selection_does_not_touch_shield");

    /* Hold AEL, turn one dial click, release, and apply the queued EV click. */
    check(ev_hold_raw_cb(A7R3_KEY_AEL, 0u, 1u) == 1, "press_captured_without_shield");
    check(g_hold_down == 1, "hold_down_set");
    check(ev_hold_raw_cb(A7R3_KEY_WHEEL_RIGHT, 0u, 1u) == 1, "dial_captured");
    check(ev_hold_raw_cb(A7R3_KEY_AEL, 0u, 0u) == 1, "release_consumed");
    a7r3_ev_dial_tick();
    check(bias_sets == 1 && bias == 1, "ev_changed_without_shield");
    check(shield == 0 && shield_calls == 0, "ev_does_not_enable_shield");

    /* A short press without a dial click must still be reinjected. */
    bias_sets = 0;
    reinjected = 0;
    fake_now = 2000u;
    check(ev_hold_raw_cb(A7R3_KEY_AEL, 0u, 1u) == 1, "short_press_start");
    fake_now += 50u;
    check(ev_hold_raw_cb(A7R3_KEY_AEL, 0u, 0u) == 1, "short_press_end");
    a7r3_ev_dial_tick();
    check(reinjected == 1, "short_press_passthrough");
    check(bias_sets == 0, "short_press_does_not_change_ev");

    /* With hold off the raw path leaves the physical dial alone when unshielded. */
    a7r3_ev_dial_apply_hold_key(A7R3_EV_HOLD_OFF);
    shield = 0;
    check(ev_hold_raw_cb(A7R3_KEY_AEL, 0u, 1u) == 0, "hold_off_passthrough");
    check(g_hold_down == 0, "hold_off_not_captured");

    /* Enabling the shield by itself is still allowed and does not pick a key. */
    a7r3_input_set_ev_dial_shield(1);
    check(shield == 1 && g_hold_mode == A7R3_EV_HOLD_OFF, "shield_independent");

    /* Existing LUT shortcut conflict resolution remains intact. */
    shield = 0;
    shield_calls = 0;
    lut_shortcut = A7R3_EV_HOLD_FN;
    lut_shortcut_sets = 0;
    a7r3_ev_dial_apply_hold_key(A7R3_EV_HOLD_FN);
    check(lut_shortcut_sets == 1 && lut_shortcut == 0, "lut_conflict_cleared");
    check(shield_calls == 0, "lut_conflict_path_does_not_touch_shield");

    printf("ev_hold_fails=%d\n", fails);
    return fails ? 1 : 0;
}
"""


class EvHoldContract(unittest.TestCase):
    def test_module_has_no_implicit_or_required_shield_gate(self) -> None:
        src = EV.read_text(encoding="utf-8")
        self.assertNotIn("a7r3_input_get_ev_dial_shield()", src)
        self.assertNotIn("a7r3_input_set_ev_dial_shield(", src)
        tick = src.split("void a7r3_ev_dial_tick(void)", 1)[1]
        self.assertIn("g_hold_mode != A7R3_EV_HOLD_OFF", tick)
        self.assertIn("if (match_ev_hold_key(g_hold_mode, code) && w2 == 1u)", src)

    def test_menu_does_not_disable_hold_when_shield_is_off(self) -> None:
        tab = (ROOT / "local" / "modules" / "a7r3_native_tab7.c").read_text(
            encoding="utf-8"
        )
        self.assertIn(
            "if (proc_id == PROC_ID_EXT_EV_HOLD_KEY)\n        return !a7r3_ev_dial_is_ready();",
            tab,
        )


class EvHoldHost(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        zig = find_zig()
        if not zig:
            raise unittest.SkipTest("no Zig compiler found (set ZIG_EXE to run C harness)")
        override = os.environ.get("A7R3_HOST_TMP")
        d = (
            Path(override) / "agent-ev-hold"
            if override
            else ROOT / "build" / "agent-ev-hold" / "test-tmp"
        )
        d.mkdir(parents=True, exist_ok=True)
        fake = d / "fake"
        fake.mkdir(exist_ok=True)
        (fake / "a7r3_sys.h").write_text(FAKE_SYS_H, encoding="utf-8")
        (fake / "a7r3_input.h").write_text(FAKE_INPUT_H, encoding="utf-8")
        (d / "harness.c").write_text(HARNESS, encoding="utf-8")
        env = dict(os.environ)
        (d / "zig-global").mkdir(exist_ok=True)
        (d / "zig-local").mkdir(exist_ok=True)
        env.setdefault("ZIG_GLOBAL_CACHE_DIR", str(d / "zig-global"))
        env.setdefault("ZIG_LOCAL_CACHE_DIR", str(d / "zig-local"))
        exe = d / "harness.exe"
        cmd = [
            zig, "cc", "-target", "x86-windows-gnu" if os.name == "nt" else "x86_64-linux-gnu",
            "-std=c11", "-O0", "-w",
            "-I", str(fake),
            "-I", str(ROOT / "local" / "modules"),
            str(d / "harness.c"), "-o", str(exe),
        ]
        compiled = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=600)
        if compiled.returncode != 0:
            raise AssertionError(
                "EV hold harness compile failed:\n" + compiled.stdout + compiled.stderr
            )
        cls.result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)

    def test_actual_callback_and_tick_are_independent(self) -> None:
        self.assertEqual(
            self.result.returncode, 0, self.result.stdout + self.result.stderr
        )
        self.assertIn("ev_hold_fails=0", self.result.stdout)


if __name__ == "__main__":
    unittest.main()
