#include "a7r3_gesture.h"
#include "a7r3_input.h"
#include "a7r3_pb_focus.h"
#include "a7r3_menu_touch.h"
#include "a7r3_sys.h"

#define SWIPE_MIN_DX            80
#define SWIPE_MAX_MS            400u
#define SWIPE_COOLDOWN_MS       300u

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

enum {
    GES_IDLE = 0,
    GES_ONE,
    GES_PINCH,
    GES_WAIT_ALL_UP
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

static void eval_swipe(const struct a7r3_gesture_raw *ev)
{
    int dx = ev->x - g_start_x;
    int dy = ev->y - g_start_y;
    int adx = dx < 0 ? -dx : dx;
    int ady = dy < 0 ? -dy : dy;
    unsigned dur = ev->ms - g_start_ms;

    if (adx < SWIPE_MIN_DX && g_cur_x != g_start_x) {
        dx = g_cur_x - g_start_x;
        dy = g_cur_y - g_start_y;
        adx = dx < 0 ? -dx : dx;
        ady = dy < 0 ? -dy : dy;
    }
    if (adx >= SWIPE_MIN_DX && adx >= 2 * ady && dur <= SWIPE_MAX_MS)
        fire_swipe(dx);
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
                    g_state = GES_ONE;
                    g_one_fid = ev.fid;
                    g_start_x = ev.x;
                    g_start_y = ev.y;
                    g_cur_x = ev.x;
                    g_cur_y = ev.y;
                    g_max_move = 0;
                    g_start_ms = ev.ms;
                } else if (active_slot_count() == 2) {
                    enter_pinch();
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
