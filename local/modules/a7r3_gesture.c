#include "a7r3_gesture.h"
#include "a7r3_input.h"
#include "a7r3_pb_focus.h"
#include "a7r3_menu_touch.h"
#include "a7r3_lut_view.h"
#include "a7r3_display_cal.h"
#include "a7r3_sys.h"

#define SWIPE_MIN_DX            80
#define SWIPE_MAX_MS            400u
#define SWIPE_COOLDOWN_MS       300u

/* P1-3, adapted from R3 main 434d69e (src/modules/a7r3_gesture.c):
 *   live view bottom swipe up (dy < 0, start_y >= FN_OPEN_START_Y) -> open Fn
 *   swipe down while Fn is open (dy > 0)                           -> close Fn
 * Calibrated 640x480 touch coordinates, same space as FN_SWIPE_SPLIT_Y.
 * Every vertical verdict additionally requires FN_SWIPE_GATE_PATH (default
 * OFF).  With the gate absent the original A7R3A A5 paths below make the
 * same decisions: see fn_vertical_gate_open() call sites. */
#define FN_OPEN_START_Y         380
#define FN_SWIPE_MIN_DY         75
#define FN_SWIPE_MAX_MS         450u
#define FN_SWIPE_GATE_PATH      "/tmp_bt/addon_fnswipe"

#define PINCH_MIN_ANCHOR_PX     28
#define PINCH_STEP_PX           42
#define PINCH_FAR_PX            150
#define PINCH_COOLDOWN_MS       160u
#define PINCH_ENTER_COOLDOWN_MS 320u
#define FINGER_STALE_MS         1500u

#define TAP_MAX_MOVE_PX         36
#define TAP_MAX_MS              450u
#define TAP_COOLDOWN_MS         450u
#define PINCH_EXIT_GRP_COOLDOWN_MS 500u

/* A5 (V1.75): Fn belt upper-half horizontal swipe = rear dial. Values and
 * semantics are upstream v3.10 (2deb2b4); belt_open() means "the upper
 * option panel is already open" on this firmware (historical device note). */
#define FN_SWIPE_SPLIT_Y        304
#define FN_SWIPE_STEP_PX        46
#define FN_SWIPE_COOLDOWN_MS    55u

enum {
    GES_IDLE = 0,
    GES_ONE,
    GES_PINCH,
    GES_WAIT_ALL_UP,
    GES_FN_SWIPE
};

struct ges_finger {
    int active;
    unsigned char fid;
    int x, y;
    unsigned last_ms;
};

static int g_ges_installed;
static volatile int g_ges_enabled;
static int g_state;
static struct ges_finger g_slots[2];
static unsigned char g_one_fid;
static int g_start_x, g_start_y;
static int g_cur_x, g_cur_y;
static int g_max_move;
static unsigned g_start_ms;
static int g_pinch_anchor;
static int g_pinch_started_enlarged;
static unsigned g_last_ev_ms;
static unsigned g_last_swipe_ms;
static unsigned g_last_pinch_ms;
static unsigned g_last_tap_ms;
static unsigned g_pinch_cooldown_ms;
static volatile unsigned g_ges_swipes;
static volatile unsigned g_ges_pinches;
/* A5: Fn belt upper-half swipe state */
static unsigned char g_fn_fid;
static int g_fn_anchor_x;
static unsigned g_fn_last_step_ms;
static int g_fn_swiped;
static unsigned g_fn_steps;      /* A7R3A breadcrumb: accepted dial steps */

/* -------------------------------------------------------------------------
 * P1-3 vertical Fn gestures: explicit opt-in and core-query dependencies
 * -------------------------------------------------------------------------
 * R3 main (434d69e) fire_vertical_swipe() asks three context queries that the
 * current A7R3A menu_touch/pb_focus overrides do NOT export yet:
 *
 *   int a7r3_menu_touch_fn_open(void);   // any ViewFnMenu state: tile strip
 *                                        // (+0x360==1) as well as upper 2/3
 *   int a7r3_menu_touch_wb_open(void);   // WB view tracked by menu_touch
 *   int a7r3_pb_focus_is_liveview(void); // VU2 PB base mask==0 and no
 *                                        // overlay-hide/enlarge/movie flags
 *
 * Weak declarations keep this override linkable against today's core and
 * fail CLOSED while a helper is missing (never guess "live view" from
 * !in_playback()).  Once the owning modules export strong definitions the
 * same calls light up without editing this file.  We deliberately do not
 * edit menu_touch.c or pb_focus.c here.
 */
extern int a7r3_menu_touch_fn_open(void) __attribute__((weak));
extern int a7r3_menu_touch_wb_open(void) __attribute__((weak));
extern int a7r3_pb_focus_is_liveview(void) __attribute__((weak));

/* Explicit opt-in: read live on every vertical candidate so the gate can be
 * created/removed for A/B without re-injecting.  Absent -> the vertical
 * branch is never taken; A5 horizontal dial, 2x6 taps, touch-back and EV
 * hold see no state/cooldown/tap changes from this file. */
static int fn_vertical_gate_open(void)
{
    return a7r3_file_exists(FN_SWIPE_GATE_PATH) ? 1 : 0;
}

/* Present + true = the core can prove the context.  A missing weak helper
 * means "cannot prove", which must mean "do not inject Fn". */
static int fn_core_fn_open(void)
{
    return (a7r3_menu_touch_fn_open && a7r3_menu_touch_fn_open()) ? 1 : 0;
}

static int fn_core_wb_open(void)
{
    return (a7r3_menu_touch_wb_open && a7r3_menu_touch_wb_open()) ? 1 : 0;
}

static int fn_core_is_liveview(void)
{
    return (a7r3_pb_focus_is_liveview && a7r3_pb_focus_is_liveview()) ? 1 : 0;
}

static int fn_core_queries_present(void)
{
    return (a7r3_menu_touch_fn_open && a7r3_menu_touch_wb_open &&
            a7r3_pb_focus_is_liveview) ? 1 : 0;
}

static unsigned isqrt32(unsigned n)
{
    unsigned res = 0u;
    unsigned bit = 1u << 30;

    while (bit > n)
        bit >>= 2;
    while (bit != 0u) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

static void reset_gesture_state(void)
{
    g_state = GES_IDLE;
    g_slots[0].active = 0;
    g_slots[0].fid = 0u;
    g_slots[0].x = 0;
    g_slots[0].y = 0;
    g_slots[0].last_ms = 0u;
    g_slots[1].active = 0;
    g_slots[1].fid = 0u;
    g_slots[1].x = 0;
    g_slots[1].y = 0;
    g_slots[1].last_ms = 0u;
    g_one_fid = 0u;
    g_start_x = 0;
    g_start_y = 0;
    g_cur_x = 0;
    g_cur_y = 0;
    g_max_move = 0;
    g_start_ms = 0u;
    g_pinch_anchor = 0;
    g_pinch_started_enlarged = 0;
    g_fn_fid = 0u;
    g_fn_anchor_x = 0;
    g_fn_last_step_ms = 0u;
    g_fn_swiped = 0;
}

static int find_slot(unsigned char fid)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (g_slots[i].active && g_slots[i].fid == fid)
            return i;
    }
    return -1;
}

static void upsert_slot(unsigned char fid, int x, int y, unsigned ms)
{
    int idx = find_slot(fid);
    if (idx < 0) {
        int i;
        for (i = 0; i < 2; i++) {
            if (!g_slots[i].active) {
                idx = i;
                break;
            }
        }
    }
    if (idx < 0)
        return;
    g_slots[idx].active = 1;
    g_slots[idx].fid = fid;
    g_slots[idx].x = x;
    g_slots[idx].y = y;
    g_slots[idx].last_ms = ms;
}

static void clear_slot(unsigned char fid)
{
    int idx = find_slot(fid);
    if (idx >= 0) {
        g_slots[idx].active = 0;
        g_slots[idx].fid = 0u;
    }
}

static int active_slot_count(void)
{
    return (g_slots[0].active ? 1 : 0) + (g_slots[1].active ? 1 : 0);
}

static int two_finger_dist(void)
{
    int dx, dy;
    unsigned sq;
    if (!g_slots[0].active || !g_slots[1].active)
        return 0;
    dx = g_slots[1].x - g_slots[0].x;
    dy = g_slots[1].y - g_slots[0].y;
    sq = (unsigned)(dx * dx + dy * dy);
    return (int)isqrt32(sq);
}

void a7r3_gesture_install(void)
{
    g_ges_installed = 1;
    g_ges_enabled = 0;
    g_pinch_cooldown_ms = 0u;
    g_last_tap_ms = 0u;
    reset_gesture_state();
    a7r3_log_hex("SDK_GESTURE_EN=", 0UL);
}

void a7r3_gesture_remove(void)
{
    a7r3_input_set_gesture_watch(0);
    g_ges_enabled = 0;
    g_ges_installed = 0;
    reset_gesture_state();
}

void a7r3_gesture_set_enabled(int enable)
{
    int on = enable ? 1 : 0;
    if (on == g_ges_enabled)
        return;
    g_ges_enabled = on;
    a7r3_input_set_gesture_watch(on);
    reset_gesture_state();
    a7r3_log_hex("SDK_GESTURE_EN=", (unsigned long)on);
}

int a7r3_gesture_get_enabled(void)
{
    return g_ges_enabled;
}

static void fire_swipe(int dx)
{
    unsigned key;
    unsigned now = a7r3_now_ms();

    if ((unsigned)(now - g_last_swipe_ms) < SWIPE_COOLDOWN_MS)
        return;

    if (a7r3_menu_touch_menu_open()) {
        key = (dx > 0) ? A7R3_KEY_LEFT : A7R3_KEY_RIGHT;
        a7r3_log_hex("SDK_GES_CTX=", 1UL);
    } else if (a7r3_pb_focus_in_playback()) {
        key = (dx > 0) ? A7R3_KEY_LEFT : A7R3_KEY_RIGHT;
        a7r3_log_hex("SDK_GES_CTX=", 2UL);
    } else {
        a7r3_log_hex("SDK_GES_CTX=", 0UL);
        return;
    }

    a7r3_input_drain_taps();
    a7r3_input_send_key_click(key, 20u);
    g_last_swipe_ms = now;
    g_ges_swipes++;
    a7r3_log_hex("SDK_GESTURE_SWIPE=", (unsigned long)(dx > 0 ? 1u : 0u));
}

/* P1-3 (R3 main 434d69e): dy > 0 = finger moved down, dy < 0 = moved up.
 *   up   : only from a clean live view, starting in the bottom band -> opens Fn
 *   down : only while Fn is really open -> closes Fn
 * Injection is the passthrough FN click exactly like R3 (tagged so the
 * plugin's own key interceptors skip it and native Fn handling runs).
 * Gate OFF -> return before cooldown/log/bookkeeping: zero observable change. */
static void fire_vertical_swipe(int dy, int start_y)
{
    unsigned now = a7r3_now_ms();

    if (!fn_vertical_gate_open())
        return;
    if ((unsigned)(now - g_last_swipe_ms) < SWIPE_COOLDOWN_MS)
        return;

    if (dy > 0) {
        if (!fn_core_fn_open())
            return;
        a7r3_input_drain_taps();
        (void)a7r3_input_send_key_click_passthrough(A7R3_KEY_FN, 20u);
        g_last_swipe_ms = now;
        g_ges_swipes++;
        a7r3_log_hex("SDK_GES_FN=", 0UL);
    } else if (dy < 0) {
        /* Clean liveview only: menu, Fn, WB, LUT sidebar and DisplayCal must
         * all be closed, the start must be in the bottom band, and the Fn/WB/
         * liveview queries must exist in this core. */
        if (!fn_core_queries_present() ||
            start_y < FN_OPEN_START_Y || !fn_core_is_liveview() ||
            a7r3_menu_touch_menu_open() || fn_core_fn_open() ||
            fn_core_wb_open() || a7r3_lut_view_is_open() ||
            a7r3_display_cal_is_view_open())
            return;
        a7r3_input_drain_taps();
        (void)a7r3_input_send_key_click_passthrough(A7R3_KEY_FN, 20u);
        g_last_swipe_ms = now;
        g_ges_swipes++;
        a7r3_log_hex("SDK_GES_FN=", 1UL);
    }
}

static int fire_pinch(int dir, int cur_dist)
{
    unsigned now = a7r3_now_ms();
    int in_enl, in_pb;
    int steps = (cur_dist >= PINCH_FAR_PX) ? 2 : 1;
    int i;
    unsigned key;

    if ((unsigned)(now - g_last_pinch_ms) < g_pinch_cooldown_ms)
        return 0;
    if (a7r3_menu_touch_menu_open())
        return 0;

    in_enl = a7r3_pb_focus_in_enlarge();
    in_pb  = a7r3_pb_focus_in_playback();

    if (!in_enl && a7r3_pb_focus_in_group_cover())
        return 0;

    if (dir > 0) {
        if (!in_enl && !in_pb)
            return 0;
        key = A7R3_KEY_TELE;
        g_pinch_cooldown_ms = in_enl ? PINCH_COOLDOWN_MS : PINCH_ENTER_COOLDOWN_MS;
    } else {
        if (!in_enl && !g_pinch_started_enlarged && a7r3_pb_focus_in_group_inside()) {
            a7r3_input_drain_taps();
            a7r3_input_send_key_click(A7R3_KEY_ENTER, 20u);
            g_pinch_cooldown_ms = PINCH_EXIT_GRP_COOLDOWN_MS;
            g_last_pinch_ms = now;
            g_last_tap_ms = now;
            g_ges_pinches++;
            g_state = GES_WAIT_ALL_UP;
            a7r3_log_hex("SDK_GES_GRP_EXIT=", (unsigned long)(unsigned)cur_dist & 0xffffu);
            return 1;
        }
        if (!in_enl)
            return 0;
        key = A7R3_KEY_WIDE;
        g_pinch_cooldown_ms = PINCH_COOLDOWN_MS;
    }

    a7r3_input_drain_taps();
    for (i = 0; i < steps; i++)
        a7r3_input_send_key_click(key, 20u);
    g_last_pinch_ms = now;
    g_ges_pinches++;
    a7r3_log_hex("SDK_GES_PINCH=",
        ((unsigned long)(dir > 0 ? 1u : 2u) << 24) |
        ((unsigned long)(in_enl ? 1u : 0u) << 16) |
        ((unsigned long)(unsigned)steps << 20) |
        ((unsigned long)(unsigned)cur_dist & 0xffffu));
    return 1;
}

static void enter_pinch(void)
{
    int d0 = two_finger_dist();
    g_state = GES_PINCH;
    g_pinch_anchor = (d0 >= PINCH_MIN_ANCHOR_PX) ? d0 : 0;
    g_pinch_started_enlarged = a7r3_pb_focus_in_enlarge();
    a7r3_input_drain_taps();
    a7r3_log_hex("SDK_GES_PINCH_START=",
        ((unsigned long)g_slots[0].fid << 24) |
        ((unsigned long)g_slots[1].fid << 16) |
        ((unsigned long)(unsigned)d0 & 0xffffu));
}

static void step_pinch(void)
{
    int d_cur, delta;

    if (g_state != GES_PINCH || active_slot_count() != 2)
        return;
    d_cur = two_finger_dist();
    if (g_pinch_anchor == 0) {
        if (d_cur >= PINCH_MIN_ANCHOR_PX)
            g_pinch_anchor = d_cur;
        return;
    }
    delta = d_cur - g_pinch_anchor;
    if (delta >= PINCH_STEP_PX) {
        if (fire_pinch(+1, d_cur))
            g_pinch_anchor = d_cur;
    } else if (delta <= -PINCH_STEP_PX) {
        if (fire_pinch(-1, d_cur))
            g_pinch_anchor = d_cur;
    }
}

static void fire_group_tap(unsigned dur)
{
    unsigned now = a7r3_now_ms();

    if ((unsigned)(now - g_last_tap_ms) < TAP_COOLDOWN_MS)
        return;
    if (a7r3_menu_touch_menu_open() || !a7r3_pb_focus_in_group_cover())
        return;

    a7r3_input_drain_taps();
    a7r3_input_send_key_click(A7R3_KEY_ENTER, 20u);
    g_last_tap_ms = now;
    a7r3_log_hex("SDK_GES_GRP_ENTER=", (unsigned long)dur);
}

/* R3 main 434d69e get_swipe_vec().  The fallback to the last MOVE sample is
 * what lets a fast swipe whose UP point snapped back still dispatch.  With
 * the gate closed the selection rule is kept exactly as A7R3A baseline
 * (adx < SWIPE_MIN_DX && g_cur_x != g_start_x); with the gate open it is the
 * R3 rule (also require ady < FN_SWIPE_MIN_DY and allow a pure-y move). */
static void get_swipe_vec(const struct a7r3_gesture_raw *ev,
                          int *out_dx, int *out_dy,
                          int *out_adx, int *out_ady, unsigned *out_dur)
{
    int dx = ev->x - g_start_x;
    int dy = ev->y - g_start_y;
    int adx = dx < 0 ? -dx : dx;
    int ady = dy < 0 ? -dy : dy;

    if (fn_vertical_gate_open()) {
        if (adx < SWIPE_MIN_DX && ady < FN_SWIPE_MIN_DY &&
            (g_cur_x != g_start_x || g_cur_y != g_start_y)) {
            dx = g_cur_x - g_start_x;
            dy = g_cur_y - g_start_y;
            adx = dx < 0 ? -dx : dx;
            ady = dy < 0 ? -dy : dy;
        }
    } else if (adx < SWIPE_MIN_DX && g_cur_x != g_start_x) {
        /* A7R3A baseline fallback, unchanged when the gate is absent. */
        dx = g_cur_x - g_start_x;
        dy = g_cur_y - g_start_y;
        adx = dx < 0 ? -dx : dx;
        ady = dy < 0 ? -dy : dy;
    }

    *out_dx = dx;
    *out_dy = dy;
    *out_adx = adx;
    *out_ady = ady;
    *out_dur = ev->ms - g_start_ms;
}

static void eval_swipe(const struct a7r3_gesture_raw *ev)
{
    int dx, dy, adx, ady;
    unsigned dur;

    get_swipe_vec(ev, &dx, &dy, &adx, &ady, &dur);
    if (adx >= SWIPE_MIN_DX && adx >= 2 * ady && dur <= SWIPE_MAX_MS)
        fire_swipe(dx);
    else if (fn_vertical_gate_open() &&
             ady >= FN_SWIPE_MIN_DY && ady >= 2 * adx && dur <= FN_SWIPE_MAX_MS)
        fire_vertical_swipe(dy, g_start_y);
    else if (g_max_move <= TAP_MAX_MOVE_PX && adx <= TAP_MAX_MOVE_PX &&
             ady <= TAP_MAX_MOVE_PX && dur <= TAP_MAX_MS)
        fire_group_tap(dur);

    a7r3_log_hex("SDK_GES_EVAL=",
        (((unsigned long)(unsigned)(dx + 500) & 0xffffu) << 16) |
        ((unsigned long)(unsigned)(dy + 500) & 0xffffu));
    a7r3_log_hex("SDK_GES_DUR=", (unsigned long)dur);
}

void a7r3_gesture_tick(void)
{
    struct a7r3_gesture_raw ev;

    if (!g_ges_installed || !g_ges_enabled)
        return;

    while (a7r3_input_poll_gesture_raw(&ev)) {
        g_last_ev_ms = ev.ms;

        if (ev.phase == 1 || ev.phase == 2) {
            upsert_slot(ev.fid, ev.x, ev.y, ev.ms);

            switch (g_state) {
            case GES_IDLE:
                if (active_slot_count() == 1) {
                    /* A5: Fn upper panel open + a fresh touch in the upper
                     * half -> this finger drives the rear dial. */
                    if (ev.phase == 1 && ev.y < FN_SWIPE_SPLIT_Y &&
                        a7r3_menu_touch_fn_belt_open()) {
                        g_state = GES_FN_SWIPE;
                        g_fn_fid = ev.fid;
                        g_fn_anchor_x = ev.x;
                        g_fn_last_step_ms = 0u;
                        g_fn_swiped = 0;
                        /* R3 434d69e: keep the touch-down sample too, so a
                         * release without a dial step can be checked as the
                         * swipe-down-to-close gesture. */
                        g_start_x = ev.x;
                        g_start_y = ev.y;
                        g_cur_x = ev.x;
                        g_cur_y = ev.y;
                        g_start_ms = ev.ms;
                    } else {
                        g_state = GES_ONE;
                        g_one_fid = ev.fid;
                        g_start_x = ev.x;
                        g_start_y = ev.y;
                        g_cur_x = ev.x;
                        g_cur_y = ev.y;
                        g_max_move = 0;
                        g_start_ms = ev.ms;
                    }
                } else if (active_slot_count() == 2) {
                    enter_pinch();
                }
                break;

            case GES_FN_SWIPE:
                if (active_slot_count() != 1 || !a7r3_menu_touch_fn_belt_open()) {
                    g_state = GES_WAIT_ALL_UP;
                } else if (ev.fid == g_fn_fid) {
                    int dx = ev.x - g_fn_anchor_x;
                    g_cur_x = ev.x;
                    g_cur_y = ev.y;
                    if ((dx >= FN_SWIPE_STEP_PX || dx <= -FN_SWIPE_STEP_PX) &&
                        (unsigned)(ev.ms - g_fn_last_step_ms) >= FN_SWIPE_COOLDOWN_MS) {
                        (void)a7r3_menu_touch_fn_dial_step((dx > 0) ? +1 : -1);
                        g_fn_anchor_x = ev.x;
                        g_fn_last_step_ms = ev.ms;
                        g_fn_swiped = 1;
                        g_fn_steps++;
                        a7r3_log_hex("SDK_GES_FNSTEP=", (unsigned long)g_fn_steps);
                        a7r3_input_drain_taps();
                    }
                }
                break;

            case GES_ONE:
                if (active_slot_count() == 2) {
                    enter_pinch();
                } else if (ev.fid == g_one_fid) {
                    int mx = ev.x - g_start_x;
                    int my = ev.y - g_start_y;
                    if (mx < 0) mx = -mx;
                    if (my < 0) my = -my;
                    if (mx > g_max_move) g_max_move = mx;
                    if (my > g_max_move) g_max_move = my;
                    g_cur_x = ev.x;
                    g_cur_y = ev.y;
                }
                break;

            case GES_PINCH:
                step_pinch();
                break;

            case GES_WAIT_ALL_UP:
                if (active_slot_count() == 2)
                    enter_pinch();
                break;
            }
        } else {
            clear_slot(ev.fid);

            if (g_state == GES_ONE) {
                if (ev.fid == g_one_fid)
                    eval_swipe(&ev);
                g_state = (active_slot_count() == 0) ? GES_IDLE : GES_WAIT_ALL_UP;
            } else if (g_state == GES_FN_SWIPE) {
                if (g_fn_swiped) {
                    a7r3_input_drain_taps();
                } else if (ev.fid == g_fn_fid && fn_vertical_gate_open()) {
                    /* R3 434d69e: touch on the upper Fn panel that never
                     * stepped the dial may still be swipe-down-to-close.
                     * fire_vertical_swipe() re-checks fn_open() itself. */
                    int dx, dy, adx, ady;
                    unsigned dur;
                    get_swipe_vec(&ev, &dx, &dy, &adx, &ady, &dur);
                    if (dy >= FN_SWIPE_MIN_DY && ady >= 2 * adx &&
                        dur <= FN_SWIPE_MAX_MS)
                        fire_vertical_swipe(dy, g_start_y);
                }
                g_fn_swiped = 0;
                g_state = (active_slot_count() == 0) ? GES_IDLE : GES_WAIT_ALL_UP;
            } else if (g_state == GES_PINCH) {
                a7r3_input_drain_taps();
                g_pinch_anchor = 0;
                g_state = (active_slot_count() == 0) ? GES_IDLE : GES_WAIT_ALL_UP;
            } else if (g_state == GES_WAIT_ALL_UP) {
                if (active_slot_count() == 0)
                    g_state = GES_IDLE;
            } else {
                g_state = GES_IDLE;
            }
        }
    }

    if (g_state != GES_IDLE &&
        (unsigned)(a7r3_now_ms() - g_last_ev_ms) >= FINGER_STALE_MS) {
        reset_gesture_state();
    }
}
