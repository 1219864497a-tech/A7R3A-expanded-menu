"""A2 circular quick-menu contract and host behaviour tests (offline only).

The A2 port imports the V2.10 radial-menu core (commit 48ea637) with its
long-press multi-selector-centre trigger, but follows the approved A2 scope:

* fixed five-page menu, new entry only on page 2 row 6;
* eight shortcut options, including "长按多选择器中央";
* no V3.4 slot editor, no DEXP sector, no slot assignment state;
* A3 backfills the V2 focus-bracket sidebar, so slot 4 is live when both the
  engine and the view are ready (the fixed slot layout itself is unchanged).

The host harness includes the real local radial module and drives the actual
key/raw callbacks and tick against small stubs.  No camera access is involved.
"""
from __future__ import annotations

import os
from pathlib import Path
import re
import shutil
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
RADIAL_C = ROOT / "local" / "modules" / "a7r3_radial_menu.c"
RADIAL_H = ROOT / "local" / "modules" / "a7r3_radial_menu.h"
TAB7 = ROOT / "local" / "modules" / "a7r3_native_tab7.c"

V210_COMMIT = "48ea637f06a491c958b2825aab83631fdef39ee0"
V222_COMMIT = "782a94716180e4b265662dd375366b34ce529b10"


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


def block(text: str, start: str, end: str) -> str:
    body = text.split(start, 1)[1]
    return body.split(end, 1)[0]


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


FAKE_FEATURES_H = r"""
#ifndef A7R3_FEATURES_H
#define A7R3_FEATURES_H
#define A7R3_FEAT_LUT 1
#define A7R3_FEAT_DISPLAY_CAL 1
#define A7R3_FEAT_FOCUS_BRACKET 1
#define A7R3_FEAT_LV_WAVE 1
#define A7R3_FEAT_DOUBLE_EXP 1
#endif
"""

FAKE_SYS_H = r"""
#ifndef A7R3_SYS_H
#define A7R3_SYS_H
#include <stddef.h>
#include <stdint.h>
void a7r3_log_str(const char *text);
void a7r3_log_hex(const char *prefix, unsigned long v);
unsigned a7r3_now_ms(void);
static inline void a7r3_dsb(void) { }
#endif
"""

FAKE_FB_H = r"""
#ifndef A7R3_FB_H
#define A7R3_FB_H
#include <stdint.h>
void a7r3_fb_panel_set(int x0, int y0, int w, int h, const uint16_t *src_rgba4444);
void a7r3_fb_panel_hide(void);
int  a7r3_fb_panel_is_active(void);
void a7r3_fb_panel_pump(void);
#endif
"""

FAKE_DRAW_H = r"""
#ifndef A7R3_DRAW_H
#define A7R3_DRAW_H
#include <stdint.h>
#define A7R3_RGBA4444(r4, g4, b4, a4) \
    ((uint16_t)((((unsigned)(r4) & 0xfu) << 12) | \
                (((unsigned)(g4) & 0xfu) << 8)  | \
                (((unsigned)(b4) & 0xfu) << 4)  | \
                ((unsigned)(a4) & 0xfu)))
void a7r3_draw_alpha4_s(uint16_t *buf, int stride, int cw, int ch,
                        int dx, int dy, int w, int h, const uint8_t *alpha4, uint16_t fg);
#endif
"""

FAKE_INPUT_H = r"""
#ifndef A7R3_INPUT_H
#define A7R3_INPUT_H
#define A7R3_KEY_UP    0x003u
#define A7R3_KEY_DOWN  0x030u
#define A7R3_KEY_LEFT  0x015u
#define A7R3_KEY_RIGHT 0x1afu
#define A7R3_KEY_MULTI_SELECTOR_ENTER 0x70f8u
#define A7R3_KEY_FN    0x7095u
#define A7R3_KEY_MENU  0x1abu
#define A7R3_KEY_C1    0x0066u
#define A7R3_KEY_C2    0x70e7u
#define A7R3_KEY_C3    0x70ecu
#define A7R3_KEY_C4    0x01f8u
#define A7R3_KEY_VG_C1 0x70ddu
#define A7R3_KEY_KURU_LEFT       0x10000000u
#define A7R3_KEY_KURU_RIGHT      0x10000001u
#define A7R3_KEY_WHEEL_LEFT      0x10000003u
#define A7R3_KEY_WHEEL_RIGHT     0x10000004u
#define A7R3_KEY_KURU2_LEFT      0x10000005u
#define A7R3_KEY_KURU2_RIGHT     0x10000006u
#define A7R3_KEY_RING_LEFT       0x10000007u
#define A7R3_KEY_RING_RIGHT      0x10000008u
#define A7R3_KEY_WHEEL2_LEFT     0x10000009u
#define A7R3_KEY_WHEEL2_RIGHT    0x1000000au
#define A7R3_KEY_VG_WHEEL_LEFT   0x1000000bu
#define A7R3_KEY_VG_WHEEL_RIGHT  0x1000000cu
#define A7R3_KEY_VG_WHEEL2_LEFT  0x1000000du
#define A7R3_KEY_VG_WHEEL2_RIGHT 0x1000000eu
#define A7R3_KEY_WHEEL3_LEFT     0x1000000fu
#define A7R3_KEY_WHEEL3_RIGHT    0x10000010u
#define A7R3_KEY_KURU            0x10000011u
#define A7R3_KEY_KURU2           0x10000012u
#define A7R3_KEY_RING            0x10000013u
#define A7R3_KEY_VG_WHEEL        0x10000014u
#define A7R3_KEY_VG_WHEEL2       0x10000015u
#define A7R3_KEY_WHEEL           0x10000016u
#define A7R3_KEY_WHEEL2          0x10000017u
#define A7R3_KEY_WHEEL3          0x10000018u
#define A7R3_KEY_RING2           0x1000001bu
typedef int (*a7r3_key_intercept_cb)(unsigned code, unsigned status);
typedef int (*a7r3_key_raw_cb)(unsigned code, unsigned w1, unsigned w2);
static inline int a7r3_input_match_shortcut(int mode, unsigned code)
{
    switch (mode) {
    case 1: return code == A7R3_KEY_FN;
    case 2: return code == A7R3_KEY_MENU;
    case 3: return code == A7R3_KEY_C1 || code == A7R3_KEY_VG_C1;
    case 4: return code == A7R3_KEY_C2;
    case 5: return code == A7R3_KEY_C3;
    case 6: return code == A7R3_KEY_C4;
    case 7: return code == A7R3_KEY_MULTI_SELECTOR_ENTER;
    default: return 0;
    }
}
void a7r3_input_set_radial_key_cb(a7r3_key_intercept_cb cb);
void a7r3_input_set_radial_raw_cb(a7r3_key_raw_cb cb);
int a7r3_input_send_key_click_passthrough(unsigned key_code, unsigned hold_ms);
#endif
"""

FAKE_MENU_TOUCH_H = r"""
#ifndef A7R3_MENU_TOUCH_H
#define A7R3_MENU_TOUCH_H
int a7r3_menu_touch_menu_open(void);
int a7r3_menu_touch_fn_open(void);
int a7r3_menu_touch_wb_open(void);
#endif
"""

FAKE_PB_FOCUS_H = r"""
#ifndef A7R3_PB_FOCUS_H
#define A7R3_PB_FOCUS_H
int a7r3_pb_focus_is_liveview(void);
#endif
"""

FAKE_LUT_VIEW_H = r"""
#ifndef A7R3_LUT_VIEW_H
#define A7R3_LUT_VIEW_H
int a7r3_lut_view_is_ready(void);
int a7r3_lut_view_is_open(void);
void a7r3_lut_view_request_open_from_menu(void);
#endif
"""

FAKE_DISPLAY_CAL_H = r"""
#ifndef A7R3_DISPLAY_CAL_H
#define A7R3_DISPLAY_CAL_H
int a7r3_display_cal_is_ready(void);
int a7r3_display_cal_is_view_open(void);
void a7r3_display_cal_request_open_from_menu(void);
#endif
"""

FAKE_FOCUS_BRACKET_VIEW_H = r"""
#ifndef A7R3_FOCUS_BRACKET_VIEW_H
#define A7R3_FOCUS_BRACKET_VIEW_H
int a7r3_focus_bracket_view_is_ready(void);
int a7r3_focus_bracket_view_is_open(void);
void a7r3_focus_bracket_view_request_open_from_menu(void);
#endif
"""

FAKE_FOCUS_BRACKET_H = r"""
#ifndef A7R3_FOCUS_BRACKET_H
#define A7R3_FOCUS_BRACKET_H
int a7r3_focus_bracket_is_ready(void);
int a7r3_focus_bracket_is_running(void);
#endif
"""

FAKE_LV_WAVE_H = r"""
#ifndef A7R3_LV_WAVE_H
#define A7R3_LV_WAVE_H
#define A7R3_LV_WAVE_OFF        0
#define A7R3_LV_WAVE_LUMA       1
#define A7R3_LV_WAVE_PARADE     2
#define A7R3_LV_WAVE_VEC        3
#define A7R3_LV_WAVE_FALSE      4
#define A7R3_LV_WAVE_MODE_COUNT 5
void a7r3_lv_wave_set_mode(int mode);
int  a7r3_lv_wave_get_mode(void);
#endif
"""

FAKE_DOUBLE_EXP_H = r"""
#ifndef A7R3_DOUBLE_EXP_H
#define A7R3_DOUBLE_EXP_H
int a7r3_dexp_browser_is_open(void);
#endif
"""

HARNESS = r"""
#include <stdint.h>
#include <stdio.h>
#include "a7r3_features.h"
#include "a7r3_sys.h"
#include "a7r3_input.h"
#include "a7r3_lut_view.h"
#include "a7r3_menu_touch.h"
#include "a7r3_display_cal.h"
#include "a7r3_pb_focus.h"
#include "a7r3_lv_wave.h"
#include "a7r3_focus_bracket.h"
#include "a7r3_focus_bracket_view.h"
#include "a7r3_double_exp.h"

static int liveview = 1;
static int menu_open, fn_open, wb_open;
static int lut_ready = 1, lut_open, lut_req;
static int dcal_ready = 1, dcal_open, dcal_req;
static int fbv_ready, fbv_open, fbv_req;
static int fb_ready = 1, fb_running, dexp_browser, fb_panel_active;
static int lv_mode, lv_sets;
static unsigned fake_now = 1000u;
static int panel_sets, panel_hides, reinject_calls, reinject_code;
static int draw_calls;
static a7r3_key_intercept_cb reg_key;
static a7r3_key_raw_cb reg_raw;

unsigned a7r3_now_ms(void) { return fake_now; }
void a7r3_log_str(const char *text) { (void)text; }
void a7r3_log_hex(const char *prefix, unsigned long v) { (void)prefix; (void)v; }
int a7r3_menu_touch_menu_open(void) { return menu_open; }
int a7r3_menu_touch_fn_open(void) { return fn_open; }
int a7r3_menu_touch_wb_open(void) { return wb_open; }
int a7r3_pb_focus_is_liveview(void) { return liveview; }
int a7r3_lut_view_is_ready(void) { return lut_ready; }
int a7r3_lut_view_is_open(void) { return lut_open; }
void a7r3_lut_view_request_open_from_menu(void) { lut_req++; }
int a7r3_display_cal_is_ready(void) { return dcal_ready; }
int a7r3_display_cal_is_view_open(void) { return dcal_open; }
void a7r3_display_cal_request_open_from_menu(void) { dcal_req++; }
int a7r3_focus_bracket_view_is_ready(void) { return fbv_ready; }
int a7r3_focus_bracket_view_is_open(void) { return fbv_open; }
void a7r3_focus_bracket_view_request_open_from_menu(void) { fbv_req++; }
int a7r3_focus_bracket_is_ready(void) { return fb_ready; }
int a7r3_focus_bracket_is_running(void) { return fb_running; }
int a7r3_lv_wave_get_mode(void) { return lv_mode; }
void a7r3_lv_wave_set_mode(int mode) { lv_sets++; lv_mode = mode; }
int a7r3_dexp_browser_is_open(void) { return dexp_browser; }
void a7r3_fb_panel_set(int x0, int y0, int w, int h, const uint16_t *src)
{
    (void)x0; (void)y0; (void)w; (void)h; (void)src;
    panel_sets++;
    fb_panel_active = 1;
}
void a7r3_fb_panel_hide(void) { panel_hides++; fb_panel_active = 0; }
int a7r3_fb_panel_is_active(void) { return fb_panel_active; }
void a7r3_fb_panel_pump(void) { }
void a7r3_draw_alpha4_s(uint16_t *buf, int stride, int cw, int ch,
                        int dx, int dy, int w, int h, const uint8_t *alpha4, uint16_t fg)
{
    (void)buf; (void)stride; (void)cw; (void)ch; (void)dx; (void)dy;
    (void)w; (void)h; (void)alpha4; (void)fg;
    draw_calls++;
}
void a7r3_input_set_radial_key_cb(a7r3_key_intercept_cb cb) { reg_key = cb; }
void a7r3_input_set_radial_raw_cb(a7r3_key_raw_cb cb) { reg_raw = cb; }
int a7r3_input_send_key_click_passthrough(unsigned key_code, unsigned hold_ms)
{
    (void)hold_ms;
    reinject_calls++;
    reinject_code = (int)key_code;
    return 1;
}

#include "RADIAL_SOURCE"

static int fails;
static void check(int cond, const char *name)
{
    if (!cond) {
        fails++;
        printf("FAIL %s\n", name);
    }
}
static int press(unsigned code, unsigned status)
{
    return reg_key ? reg_key(code, status) : 0;
}
static int raw(unsigned code, unsigned w1, unsigned w2)
{
    return reg_raw ? reg_raw(code, w1, w2) : 0;
}
static void tick(unsigned t)
{
    fake_now = t;
    a7r3_radial_menu_tick();
}
static void reset_state(void)
{
    liveview = 1;
    menu_open = fn_open = wb_open = 0;
    lut_ready = 1;
    dcal_ready = 1;
    fbv_ready = 0;
    fb_ready = 1;
    lut_open = dcal_open = fbv_open = 0;
    fb_running = dexp_browser = fb_panel_active = 0;
    lv_mode = 0;
}
static int open_fn(unsigned t)
{
    fake_now = t;
    if (!press(A7R3_KEY_FN, 1u))
        return 0;
    tick(t);
    tick(t + 449u);
    if (a7r3_radial_menu_is_open())
        return 0;
    tick(t + 450u);
    return a7r3_radial_menu_is_open();
}

int main(void)
{
    reset_state();
    check(a7r3_radial_menu_install() == 0, "install_ok");
    check(a7r3_radial_menu_is_ready() == 1, "ready_after_install");
    check(reg_key != 0 && reg_raw != 0, "callbacks_registered");
    a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_FN);

    /* 1) Normal Fn long-press opens at 450 ms and executes the LUT sidebar. */
    check(open_fn(1000u) == 1, "fn_open_after_450ms");
    check(panel_sets > 0 && draw_calls > 0, "rendered_on_open");
    check(press(A7R3_KEY_UP, 1u) == 1, "up_captured");
    check(g_sel == 0 && g_sel_src == 1, "up_selects_lut_slot");
    check(press(A7R3_KEY_FN, 0u) == 1, "fn_release_captured");
    tick(1500u);
    check(!a7r3_radial_menu_is_open(), "closed_after_release");
    check(lut_req == 1 && !fb_panel_active, "lut_executed_panel_hidden");

    /* 2) Wheel steps over the four selectable slots (0/2/4/6): no DEXP(1).
     * A3 restores slot 4, so it is now visited between 2 and 6. */
    reset_state();
    fbv_ready = 1; fb_ready = 1;
    lv_sets = 0; lut_req = 0; dcal_req = 0; fbv_req = 0;
    check(open_fn(2000u) == 1, "fn_open_for_wheel");
    check(raw(A7R3_KEY_KURU_RIGHT, 0u, 1u) == 1, "wheel_captured");
    check(g_sel == 0, "wheel_starts_top");
    check(raw(A7R3_KEY_KURU_RIGHT, 0u, 1u) == 1, "wheel_tick2");
    check(g_sel == 2, "wheel_skips_dexp_slot1");
    check(raw(A7R3_KEY_KURU_RIGHT, 0u, 1u) == 1, "wheel_tick3");
    check(g_sel == 4, "wheel_selects_focus_bracket_slot4");
    check(raw(A7R3_KEY_KURU_RIGHT, 0u, 1u) == 1, "wheel_tick4");
    check(g_sel == 6, "wheel_reaches_wave_slot6");
    check(raw(A7R3_KEY_KURU_RIGHT, 0u, 1u) == 1, "wheel_tick5");
    check(g_sel == 0, "wheel_wraps_to_lut");
    check(raw(A7R3_KEY_KURU_LEFT, 0u, 1u) == 1, "wheel_left_captured");
    check(g_sel == 6, "wheel_left_wraps_to_wave");
    check(press(A7R3_KEY_FN, 0u) == 1, "fn_release_with_wheel_sel");
    tick(2500u);
    check(!a7r3_radial_menu_is_open(), "wheel_close");
    check(lv_sets == 1 && lv_mode == A7R3_LV_WAVE_LUMA, "wave_toggled_on");
    check(dcal_req == 0 && fbv_req == 0 && lut_req == 0, "only_wave_executed");

    /* 3) A3: focus-bracket slot 4 is live when engine and view are ready. */
    reset_state();
    fbv_ready = 1; fb_ready = 1;
    lv_sets = 0; lut_req = 0; dcal_req = 0; fbv_req = 0;
    check(open_fn(3000u) == 1, "fn_open_for_slot4");
    check(press(A7R3_KEY_DOWN, 1u) == 1, "down_captured");
    check(g_sel == 4, "ready_slot4_selected");
    check(press(A7R3_KEY_FN, 0u) == 1, "fn_release_slot4");
    tick(3500u);
    check(!a7r3_radial_menu_is_open(), "slot4_closed");
    check(fbv_req == 1 && dcal_req == 0 && lut_req == 0 && lv_sets == 0,
          "focus_bracket_executed");

    /* 3b) Slot 4 requires BOTH the engine and the view. */
    reset_state();
    fbv_ready = 1; fb_ready = 0;
    check(radial_sector_ready(4) == 0, "engine_not_ready_slot4_unavailable");
    radial_execute(4);
    check(fbv_req == 1, "engine_not_ready_execute_noop");
    fbv_ready = 0; fb_ready = 1;
    check(radial_sector_ready(4) == 0, "view_not_ready_slot4_unavailable");
    radial_execute(4);
    check(fbv_req == 1, "view_not_ready_execute_noop");
    fbv_ready = 1; fb_ready = 1;
    radial_execute(4);
    radial_execute(1);
    radial_execute(3);
    check(fbv_req == 2 && dcal_req == 0 && lut_req == 0 && lv_sets == 0,
          "available_slot4_executes_unavailable_slots_noop");

    /* 4) Long-press multi-selector centre: release keeps the wheel open; a
     * joystick release then executes the highlighted sector. */
    reset_state();
    lv_sets = 0; lut_req = 0; dcal_req = 0; fbv_req = 0;
    a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_CENTER_LONG);
    fake_now = 4000u;
    check(press(A7R3_KEY_MULTI_SELECTOR_ENTER, 1u) == 1, "center_hold_captured");
    tick(4000u);
    tick(4449u);
    check(!a7r3_radial_menu_is_open(), "center_not_early");
    tick(4450u);
    check(a7r3_radial_menu_is_open(), "center_open_at_450ms");
    check(press(A7R3_KEY_MULTI_SELECTOR_ENTER, 0u) == 1, "center_release_captured");
    tick(4500u);
    check(a7r3_radial_menu_is_open(), "center_release_keeps_wheel_open");
    check(press(A7R3_KEY_RIGHT, 1u) == 1, "center_right_captured");
    check(g_sel == 2, "center_right_selects_dcal");
    check(press(A7R3_KEY_RIGHT, 0u) == 1, "center_right_release");
    tick(4600u);
    check(!a7r3_radial_menu_is_open(), "center_joystick_release_closes");
    check(dcal_req == 1, "center_executes_dcal");

    /* Centre click with no highlight closes without executing anything. */
    fake_now = 5000u;
    check(press(A7R3_KEY_MULTI_SELECTOR_ENTER, 1u) == 1, "center2_hold");
    tick(5000u);
    tick(5449u);
    check(!a7r3_radial_menu_is_open(), "center2_not_early");
    tick(5450u);
    check(a7r3_radial_menu_is_open(), "center2_open");
    check(press(A7R3_KEY_MULTI_SELECTOR_ENTER, 0u) == 1, "center2_release");
    tick(5460u);
    check(a7r3_radial_menu_is_open(), "center2_stays_open");
    check(press(A7R3_KEY_MULTI_SELECTOR_ENTER, 1u) == 1, "center2_click_down");
    check(press(A7R3_KEY_MULTI_SELECTOR_ENTER, 0u) == 1, "center2_click_up");
    tick(5470u);
    check(!a7r3_radial_menu_is_open(), "center2_closes_without_selection");
    check(dcal_req == 1, "center2_no_execute");

    /* Wheel preselection while centre is held uses release-to-execute. */
    fake_now = 6000u;
    check(press(A7R3_KEY_MULTI_SELECTOR_ENTER, 1u) == 1, "center3_hold");
    tick(6000u);
    tick(6449u);
    check(!a7r3_radial_menu_is_open(), "center3_not_early");
    tick(6450u);
    check(a7r3_radial_menu_is_open(), "center3_open");
    check(raw(A7R3_KEY_KURU_RIGHT, 0u, 1u) == 1, "center3_wheel");
    check(g_sel == 0, "center3_wheel_select");
    check(press(A7R3_KEY_MULTI_SELECTOR_ENTER, 0u) == 1, "center3_release");
    tick(6460u);
    check(!a7r3_radial_menu_is_open(), "center3_closed_on_center_release");
    check(lut_req == 1, "center3_lut_executed");

    /* 5) A short press is passed through unchanged. */
    reset_state();
    a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_FN);
    reinject_calls = 0;
    reinject_code = 0;
    fake_now = 7000u;
    check(press(A7R3_KEY_FN, 1u) == 1, "short_down");
    check(press(A7R3_KEY_FN, 0u) == 1, "short_up");
    tick(7000u);
    check(!a7r3_radial_menu_is_open(), "short_not_open");
    check(reinject_calls == 1 && reinject_code == A7R3_KEY_FN, "short_reinjected");

    /* 6) Non-live-view or competing UIs leave the shortcut untouched. */
    reset_state();
    liveview = 0;
    check(press(A7R3_KEY_FN, 1u) == 0, "not_liveview_passthrough");
    check(g_hold_down == 0, "not_liveview_not_captured");
    liveview = 1;
    menu_open = 1;
    check(press(A7R3_KEY_FN, 1u) == 0, "menu_open_passthrough");
    menu_open = 0;
    lut_open = 1;
    check(press(A7R3_KEY_FN, 1u) == 0, "lut_open_passthrough");
    lut_open = 0;
    dexp_browser = 1;
    check(press(A7R3_KEY_FN, 1u) == 0, "dexp_browser_passthrough");
    dexp_browser = 0;
    fb_running = 1;
    check(press(A7R3_KEY_FN, 1u) == 0, "fb_running_passthrough");
    fb_running = 0;
    fbv_open = 1;
    check(press(A7R3_KEY_FN, 1u) == 0, "fb_view_open_passthrough");
    fbv_open = 0;
    check(g_hold_down == 0, "blocked_not_captured");

    /* 7) Shortcut value validation and reset. */
    a7r3_radial_menu_set_shortcut(99);
    check(a7r3_radial_menu_get_shortcut() == A7R3_RADIAL_SHORTCUT_OFF, "invalid_goes_off");
    a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_CENTER_LONG);
    check(a7r3_radial_menu_get_shortcut() == A7R3_RADIAL_SHORTCUT_CENTER_LONG,
          "center_shortcut_stored");
    a7r3_radial_menu_reset();
    check(a7r3_radial_menu_get_shortcut() == A7R3_RADIAL_SHORTCUT_OFF, "reset_off");

    /* 8) Remove clears callbacks, state and a still-open panel. */
    reset_state();
    a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_FN);
    check(open_fn(8000u) == 1, "open_before_remove");
    panel_hides = 0;
    a7r3_radial_menu_remove();
    check(a7r3_radial_menu_is_ready() == 0, "removed_not_ready");
    check(a7r3_radial_menu_is_open() == 0, "removed_closed");
    check(reg_key == 0 && reg_raw == 0, "removed_callbacks_cleared");
    check(panel_hides >= 1 && !fb_panel_active, "removed_panel_hidden");
    check(a7r3_radial_menu_get_shortcut() == 0, "removed_shortcut_off");
    check(press(A7R3_KEY_FN, 1u) == 0, "removed_no_capture");

    printf("radial_fails=%d\n", fails);
    return fails ? 1 : 0;
}
"""


class RadialMenuContract(unittest.TestCase):
    def test_v210_core_and_a2_scope(self) -> None:
        self.assertEqual(V210_COMMIT, "48ea637f06a491c958b2825aab83631fdef39ee0")
        self.assertEqual(V222_COMMIT, "782a94716180e4b265662dd375366b34ce529b10")
        src = RADIAL_C.read_text(encoding="utf-8")
        hdr = RADIAL_H.read_text(encoding="utf-8")
        self.assertIn("A7R3_RADIAL_SHORTCUT_CENTER_LONG 7", hdr)
        self.assertIn("A7R3_RADIAL_SHORTCUT_COUNT 8", hdr)
        self.assertIn("#define RAD_LONG_MS 450u", src)
        self.assertIn("A7R3_RADIAL_SHORTCUT_CENTER_LONG", src)
        self.assertIn("SDK_RADIAL_UNAVAILABLE=", src)
        self.assertIn("SDK_RADIAL_EXEC=", src)
        self.assertIn("SDK_RADIAL_OPEN=", src)
        self.assertIn("a7r3_radial_menu_font.h", src)
        self.assertIn("Auto-generated by tools/gen_radial_menu_font.py",
                      read("local/modules/a7r3_radial_menu_font.h"))
        # A2 scope: no DEXP slot and no V3.4 slot editor / action table.
        self.assertNotIn("a7r3_dexp_set_enabled", src)
        self.assertNotIn("a7r3_dexp_get_enabled", src)
        self.assertNotIn("RAD_GLYPH_DEXP", src)
        self.assertEqual(src.count("a7r3_dexp_browser_is_open"), 1)
        for forbidden in ("radial_menu_is_cfg_open", "radial_menu_set_slot",
                          "radial_menu_get_slot", "RAD_ACT", "g_slots", "g_cfg_open"):
            with self.subTest(forbidden=forbidden):
                self.assertNotIn(forbidden, src)
        active = block(src, "static int radial_sector_is_active_slot(int sec)",
                       "static int radial_sector_ready(int sec)")
        self.assertIn("sec == 0 || sec == 2 || sec == 4 || sec == 6", active)
        self.assertNotIn("sec == 1", active)
        ready = block(src, "static int radial_sector_ready(int sec)",
                      "static int radial_sector_selectable(int sec)")
        self.assertNotIn("case 1:", ready)
        self.assertIn("case 4: return (A7R3_FEAT_FOCUS_BRACKET &&\n"
                      "                    a7r3_focus_bracket_is_ready() &&\n"
                      "                    a7r3_focus_bracket_view_is_ready()) ? 1 : 0;", ready)
        selectable = block(src, "static int radial_sector_selectable(int sec)",
                           "static int radial_sector_on_state(int sec)")
        self.assertIn("sec >= 0 && radial_sector_is_active_slot(sec) && "
                      "radial_sector_ready(sec)", selectable)
        execute = block(src, "static void radial_execute(int sel)", "static int radial_blocked(void)")
        self.assertIn("if (!radial_sector_selectable(sel))", execute)
        self.assertNotIn("case 1:", execute)
        self.assertNotIn("a7r3_dexp", execute)
        for case in ("case 0:", "case 2:", "case 4:", "case 6:"):
            self.assertIn(case, execute)
        # A3: the V2 focus-bracket sidebar is a real module with weak fallbacks
        # for Core/Release, installed after the engine and ticked by the worker.
        self.assertTrue((ROOT / "local/modules/a7r3_focus_bracket_view.h").is_file())
        view_c = ROOT / "local/modules/a7r3_focus_bracket_view.c"
        self.assertTrue(view_c.is_file())
        view_src = view_c.read_text(encoding="utf-8")
        self.assertIn("int a7r3_focus_bracket_view_install(void)", view_src)
        self.assertIn("a7r3_input_set_fbview_cb(fbview_shortcut_cb);", view_src)
        self.assertIn("int a7r3_focus_bracket_view_is_ready(void)", view_src)
        stubs = read("local/a7r3a_stubs.c")
        for fn in ("install", "remove", "is_ready", "is_open",
                   "request_open_from_menu", "force_close", "get_shortcut",
                   "set_shortcut", "reset", "tick"):
            with self.subTest(view_stub=fn):
                self.assertRegex(stubs, rf"WEAK\s+[a-z ]+\s+a7r3_focus_bracket_view_{fn}\s*\(")
        self.assertIn("WEAK int  a7r3_focus_bracket_view_install(void) { return -1; }", stubs)
        entry = read("local/a7r3a_entry.c")
        self.assertIn("rc = a7r3_focus_bracket_view_install();", entry)
        self.assertIn("if (live & A7R3A_LIFE_FB_VIEW)", entry)
        self.assertIn("a7r3_focus_bracket_view_tick();", entry)
        self.assertIn("case A7R3A_LIFE_FB_VIEW:  a7r3_focus_bracket_view_remove(); break;", entry)
        life = read("local/a7r3a_lifecycle.h")
        self.assertRegex(life, r"A7R3A_LIFE_FB_VIEW\s*=\s*1u << 27")
        order = life.split("static const unsigned A7R3A_TEARDOWN_ORDER[] = {", 1)[1]
        self.assertLess(order.index("A7R3A_LIFE_FB_VIEW"),
                        order.index("A7R3A_LIFE_FOCUS_BRACKET"))
        self.assertLess(order.index("A7R3A_LIFE_FB_VIEW"),
                        order.index("A7R3A_LIFE_INPUT"))
        self.assertLess(order.index("A7R3A_LIFE_FB_VIEW"),
                        order.index("A7R3A_LIFE_FB_HOOK"))
        self.assertIn('"modules\\a7r3_focus_bracket_view.c"', read("build.ps1"))

    def test_input_mode7_and_callback_order(self) -> None:
        hdr = read("local/core/a7r3_input.h")
        inp = read("local/core/a7r3_input.c")
        self.assertIn("#define A7R3_KEY_MULTI_SELECTOR_ENTER 0x70f8u", hdr)
        self.assertIn("case 7: return code == A7R3_KEY_MULTI_SELECTOR_ENTER;", hdr)
        self.assertIn("void a7r3_input_set_radial_key_cb(a7r3_key_intercept_cb cb)", hdr)
        self.assertIn("void a7r3_input_set_radial_raw_cb(a7r3_key_raw_cb cb)", hdr)
        self.assertIn("void a7r3_input_set_radial_key_cb(a7r3_key_intercept_cb cb)", inp)
        self.assertIn("void a7r3_input_set_radial_raw_cb(a7r3_key_raw_cb cb)", inp)
        self.assertIn("if (!is_pass && g_radial_raw_cb)", inp)
        self.assertIn("if (!is_pass && g_radial_cb)", inp)
        # Match the V2.22 order: shortcut -> radial_raw -> ev_hold -> dexp -> radial.
        seq = [
            "if (!is_pass && g_shortcut_cb)",
            "if (!is_pass && g_radial_raw_cb)",
            "if (!is_pass && g_ev_hold_cb)",
            "if (!is_pass && g_dexp_key_cb)",
            "if (!is_pass && g_radial_cb)",
        ]
        for earlier, later in zip(seq, seq[1:]):
            self.assertLess(inp.index(earlier), inp.index(later))
        remove = inp.split("void a7r3_input_remove(void)", 1)[1].split(
            "void a7r3_input_set_ev_dial_shield", 1)[0]
        self.assertIn("g_radial_raw_cb = NULL;", remove)
        self.assertIn("g_radial_cb = NULL;", remove)
        rad = RADIAL_C.read_text(encoding="utf-8")
        self.assertIn("a7r3_input_set_radial_key_cb(radial_key_cb);", rad)
        self.assertIn("a7r3_input_set_radial_raw_cb(radial_raw_cb);", rad)
        self.assertIn("a7r3_input_set_radial_key_cb(NULL);", rad)
        self.assertIn("a7r3_input_set_radial_raw_cb(NULL);", rad)

    def test_page2_row6_entry_with_eight_options(self) -> None:
        tab = TAB7.read_text(encoding="utf-8")
        for needle in (
            '#include "a7r3_radial_menu.h"',
            "#define PROC_ID_EXT_RADIAL_SHORTCUT  0x7f7c",
            "#define PROC_ID_EXT_MAX               0x7f7f",
            "DECL_TOGGLE_ITEM(g_p2_radial_key, STR_SYN_RADIAL_SHORTCUT_T, STR_SYN_RADIAL_SHORTCUT_G,",
            "PROC_ID_EXT_RADIAL_SHORTCUT)",
            "static struct cmn_setting_node g_p2_nodes[6];",
            "static void *g_p2_ptrs[6] = {",
            "zero_node(&g_p2_nodes[5], node_vptr, g_radial_key_ptrs,",
            "A7R3_RADIAL_SHORTCUT_COUNT, &g_p2_radial_key_props);",
            "zero_node(&g_page_nodes[1], node_vptr, g_p2_ptrs, 6, &g_page2_props);",
            "zero_node(&g_tab7_node, node_vptr, g_tab7_page_ptrs, 5, &g_tab7_props);",
            "static struct cmn_setting_prop_rec g_radial_key_recs[A7R3_RADIAL_SHORTCUT_COUNT][8];",
            "init_seq_opt_table(node_vptr, g_radial_key_recs, g_radial_key_props,",
            "A7R3_RADIAL_SHORTCUT_COUNT, STR_SYN_LUTVIEW_KEY_BASE,",
            "STR_SYN_RADIAL_SHORTCUT_G);",
            'case STR_SYN_LUTVIEW_KEY_BASE + 7u: return "长按多选择器中央";',
            'case STR_SYN_RADIAL_SHORTCUT_T: return "圆盘菜单快捷键";',
            "*out_val = a7r3_radial_menu_get_shortcut();",
            "a7r3_radial_menu_set_shortcut(val);",
            "a7r3_radial_menu_reset();",
        ):
            with self.subTest(needle=needle):
                self.assertIn(needle, tab)
        guide = block(tab, "case STR_SYN_RADIAL_SHORTCUT_G:", "/* V2.10 机内双重曝光")
        # Keep the V2.10 wording verbatim.
        self.assertIn(
            "设置在取景器长按哪个按键呼出圆盘菜单"
            "（Fn/MENU/C1~C4/多选择器中央，长按 0.45s）",
            guide,
        )
        self.assertEqual(tab.count("if (proc_id == PROC_ID_EXT_RADIAL_SHORTCUT)"), 2)
        self.assertGreaterEqual(tab.count("return !a7r3_radial_menu_is_ready();"), 2)
        self.assertEqual(tab.count("DECL_TOGGLE_ITEM(g_p2_radial_key,"), 1)
        # Existing DEXP ids/rows are not disturbed by the appended opcode.
        self.assertIn("#define PROC_ID_EXT_DEXP_SUBMENU     0x7f74", tab)
        self.assertIn("#define PROC_ID_EXT_DEXP_HIDEKEY     0x7f7b", tab)
        self.assertIn("a7r3_dexp_set_enabled(0);", block(tab, "static void do_reset_all(void)",
                                                           "mgr_exec_hook"))

    def test_radial_string_ids_are_unique_and_in_range(self) -> None:
        tab = TAB7.read_text(encoding="utf-8")
        ids = {}
        for m in re.finditer(r"#define\s+(STR_SYN_[A-Z0-9_]+)\s+(0x[0-9a-fA-F]+)u?", tab):
            ids[m.group(1)] = int(m.group(2), 16)
        self.assertEqual(ids["STR_SYN_RADIAL_SHORTCUT_T"], 0x7F0104E0)
        self.assertEqual(ids["STR_SYN_RADIAL_SHORTCUT_G"], 0x7F0104E1)
        for name in ("STR_SYN_RADIAL_SHORTCUT_T", "STR_SYN_RADIAL_SHORTCUT_G"):
            with self.subTest(name=name):
                self.assertEqual(list(ids.values()).count(ids[name]), 1)
                self.assertFalse(0x7F010500 <= ids[name] <= 0x7F01053F)
        # The shared 8th label is implicit base+7 and must not collide with a
        # separately allocated synthetic id.
        self.assertNotIn(0x7F01016F, ids.values())
        self.assertIn("STR_SYN_LUTVIEW_KEY_BASE  0x7f010168u", tab)

    def test_config_persists_and_resolves_cross_interlock(self) -> None:
        cfg = read("local/modules/a7r3_config.c")
        tab = TAB7.read_text(encoding="utf-8")
        self.assertIn('#include "a7r3_radial_menu.h"', cfg)
        self.assertIn("static int r_radial(void) { return a7r3_radial_menu_is_ready(); }", cfg)
        self.assertIn(
            '{ "radial.shortcut", 0, A7R3_RADIAL_SHORTCUT_COUNT - 1, r_radial, '
            "a7r3_radial_menu_get_shortcut, cfg_radial_shortcut_set }",
            cfg,
        )
        self.assertIn("static void cfg_radial_shortcut_set(int v)", cfg)
        # Radial applies after the other key-pool entries, matching V2.10 order.
        self.assertLess(cfg.index('{ "lut.shortcut"'), cfg.index('{ "radial.shortcut"'))
        self.assertLess(cfg.index('{ "ev.hold_key"'), cfg.index('{ "radial.shortcut"'))
        self.assertLess(cfg.index('{ "dcal.shortcut"'), cfg.index('{ "radial.shortcut"'))
        self.assertIn("SDK_CFG_RADIAL_CONFLICT_FIX=", cfg)
        # EV hold AEL(7)/REC(8) are distinct physical keys: post-load conflict
        # repair must only compare the shared Fn..C4 modes 1..6 with radial.
        self.assertIn("if (eh >= 1 && eh <= 6 && a7r3_radial_menu_is_ready() &&", cfg)
        self.assertNotIn("if (a7r3_radial_menu_is_ready() &&\n"
                         "                    a7r3_radial_menu_get_shortcut() == eh)", cfg)
        for fn in ("cfg_dcal_shortcut_set", "cfg_ev_hold_set", "cfg_lut_shortcut_set"):
            with self.subTest(fn=fn):
                body = cfg.split("static void " + fn + "(int v)", 1)[1].split("\n}", 1)[0]
                self.assertIn("a7r3_radial_menu_get_shortcut() == v", body)
                self.assertIn("a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF)", body)
        radial_set = cfg.split("static void cfg_radial_shortcut_set(int v)", 1)[1].split(
            "\n}", 1)[0]
        for callee in ("a7r3_lut_view_set_shortcut(A7R3_LUTVIEW_SHORTCUT_OFF)",
                       "a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_OFF)",
                       "a7r3_ev_dial_set_hold_key(A7R3_EV_HOLD_OFF)",
                       "a7r3_radial_menu_set_shortcut(v)"):
            self.assertIn(callee, radial_set)
        # Menu setters clear a colliding radial mode in both directions.
        # Each opcode has a getter and a setter case; use the setter occurrence.
        lut_parts = tab.split("case PROC_ID_EXT_LUTVIEW_KEY:")
        self.assertEqual(len(lut_parts), 3)
        lut_set = lut_parts[2].split("case PROC_ID_EXT_LUTVIEW_SIDE:", 1)[0]
        self.assertIn("a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF)", lut_set)
        ev_parts = tab.split("case PROC_ID_EXT_EV_HOLD_KEY:")
        self.assertEqual(len(ev_parts), 3)
        ev_set = ev_parts[2].split("case PROC_ID_EXT_RADIAL_SHORTCUT:", 1)[0]
        self.assertIn("a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF)", ev_set)
        dcal_parts = tab.split("case PROC_ID_EXT_DCAL_SHORTCUT:")
        self.assertEqual(len(dcal_parts), 3)
        dcal_set = dcal_parts[2].split("case PROC_ID_EXT_DCAL_SIDE:", 1)[0]
        self.assertIn("a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF)", dcal_set)
        radial_parts = tab.split("case PROC_ID_EXT_RADIAL_SHORTCUT:")
        self.assertEqual(len(radial_parts), 3)
        radial_set_case = radial_parts[2].split("case PROC_ID_EXT_CFG_AUTOSAVE:", 1)[0]
        for callee in ("a7r3_lut_view_set_shortcut(A7R3_LUTVIEW_SHORTCUT_OFF)",
                       "a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_OFF)",
                       "a7r3_ev_dial_set_hold_key(A7R3_EV_HOLD_OFF)",
                       "a7r3_radial_menu_set_shortcut(val)"):
            self.assertIn(callee, radial_set_case)
        # LUT, EV hold, DCAL and A3's focus-bracket shortcut setters all clear
        # a colliding radial mode.
        self.assertEqual(
            tab.count("a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF)"), 4)
        fb_parts = tab.split("case PROC_ID_EXT_FB_SHORTCUT:")
        self.assertEqual(len(fb_parts), 3)
        fb_set = fb_parts[2].split("case PROC_ID_EXT_LUTVIEW_KEY:", 1)[0]
        for callee in ("a7r3_lut_view_set_shortcut(A7R3_LUTVIEW_SHORTCUT_OFF)",
                       "a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_OFF)",
                       "a7r3_ev_dial_set_hold_key(A7R3_EV_HOLD_OFF)",
                       "a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF)",
                       "a7r3_focus_bracket_view_set_shortcut(val)"):
            self.assertIn(callee, fb_set)

    def test_lifecycle_entry_stubs_and_build_wiring(self) -> None:
        life = read("local/a7r3a_lifecycle.h")
        entry = read("local/a7r3a_entry.c")
        stubs = read("local/a7r3a_stubs.c")
        self.assertRegex(life, r"A7R3A_LIFE_RADIAL\s*=\s*1u << 26")
        self.assertIn("#define A7R3A_LIFE_ALL 0xfffffffu", life)
        order = life.split("static const unsigned A7R3A_TEARDOWN_ORDER[] = {", 1)[1]
        self.assertIn("A7R3A_LIFE_RADIAL", order)
        self.assertLess(order.index("A7R3A_LIFE_TAB7"), order.index("A7R3A_LIFE_RADIAL"))
        self.assertLess(order.index("A7R3A_LIFE_RADIAL"), order.index("A7R3A_LIFE_INPUT"))
        self.assertLess(order.index("A7R3A_LIFE_RADIAL"), order.index("A7R3A_LIFE_FB_HOOK"))
        self.assertIn("case A7R3A_LIFE_RADIAL:   a7r3_radial_menu_remove();", entry)
        self.assertIn('#include "a7r3_radial_menu.h"', entry)
        self.assertLess(entry.index("rc = a7r3_dexp_install();"),
                        entry.index("rc = a7r3_radial_menu_install();"))
        block_install = entry.split("/* V2.10 circular quick menu.", 1)[1].split(
            "if (want_grid)", 1)[0]
        self.assertIn("if (full_features) {", block_install)
        self.assertIn("rc = a7r3_radial_menu_install();", block_install)
        self.assertIn("!a7r3_radial_menu_is_ready()", block_install)
        self.assertIn("a7r3_radial_menu_remove();", block_install)
        self.assertIn("live |= A7R3A_LIFE_RADIAL;", block_install)
        self.assertIn("live &= ~A7R3A_LIFE_RADIAL;", block_install)
        self.assertNotIn("abort_init", block_install)
        self.assertIn("if (live & A7R3A_LIFE_RADIAL)", entry)
        self.assertIn("a7r3_radial_menu_tick();", entry)
        for fn in ("install", "remove", "is_ready", "is_open", "get_shortcut",
                   "set_shortcut", "reset", "tick"):
            with self.subTest(fn=fn):
                self.assertRegex(stubs, rf"WEAK\s+[a-z ]+\s+a7r3_radial_menu_{fn}\s*\(")
        self.assertIn("WEAK int  a7r3_radial_menu_install(void) { return -1; }", stubs)
        build = read("build.ps1")
        self.assertIn('"modules\\a7r3_radial_menu.c"', build)
        self.assertIn('#include "a7r3_radial_menu.h"', read("local/modules/a7r3_lv_wave.c"))
        self.assertNotIn("a7r3_radial_menu_is_open", read("local/modules/a7r3_v33_compat.c"))


class RadialMenuHost(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        zig = find_zig()
        if not zig:
            raise unittest.SkipTest("no Zig compiler found (set ZIG_EXE to run C harness)")
        override = os.environ.get("A7R3_HOST_TMP")
        d = (
            Path(override) / "agent-radial"
            if override
            else ROOT / "build" / "agent-radial" / "test-tmp"
        )
        d.mkdir(parents=True, exist_ok=True)
        fake = d / "fake"
        fake.mkdir(exist_ok=True)
        headers = {
            "a7r3_features.h": FAKE_FEATURES_H,
            "a7r3_sys.h": FAKE_SYS_H,
            "a7r3_fb.h": FAKE_FB_H,
            "a7r3_draw.h": FAKE_DRAW_H,
            "a7r3_input.h": FAKE_INPUT_H,
            "a7r3_menu_touch.h": FAKE_MENU_TOUCH_H,
            "a7r3_pb_focus.h": FAKE_PB_FOCUS_H,
            "a7r3_lut_view.h": FAKE_LUT_VIEW_H,
            "a7r3_display_cal.h": FAKE_DISPLAY_CAL_H,
            "a7r3_focus_bracket_view.h": FAKE_FOCUS_BRACKET_VIEW_H,
            "a7r3_focus_bracket.h": FAKE_FOCUS_BRACKET_H,
            "a7r3_lv_wave.h": FAKE_LV_WAVE_H,
            "a7r3_double_exp.h": FAKE_DOUBLE_EXP_H,
        }
        for name, text in headers.items():
            (fake / name).write_text(text, encoding="utf-8")
        harness = HARNESS.replace("RADIAL_SOURCE", RADIAL_C.as_posix())
        (d / "harness.c").write_text(harness, encoding="utf-8")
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
            "-I", str(ROOT / "local" / "core"),
            str(d / "harness.c"), "-o", str(exe),
        ]
        compiled = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=600)
        if compiled.returncode != 0:
            raise AssertionError(
                "radial harness compile failed:\n" + compiled.stdout + compiled.stderr
            )
        cls.result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)

    def test_actual_callbacks_and_tick(self) -> None:
        self.assertEqual(
            self.result.returncode, 0, self.result.stdout + self.result.stderr
        )
        self.assertIn("radial_fails=0", self.result.stdout)


if __name__ == "__main__":
    unittest.main()
