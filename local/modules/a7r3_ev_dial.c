#include "a7r3_ev_dial.h"
#include "a7r3_display_cal.h"
#include "a7r3_input.h"
#include "a7r3_lut_view.h"
#include "a7r3_menu_touch.h"
#include "a7r3_sys.h"
#include "a7r3_shoot_assist.h"
#include <stdint.h>

/* A7R3A fw1.00 viewUnified2.so CmnViewModelWrpCameraExposureBias offsets.
 * Confirmed from the camera's libviewUnified2.so dynamic symbols (2026-12-20):
 * setExposureBias 0x2c0314, getExposureBias 0x2c03d0, getExposureBiasStep 0x2c04a8;
 * Thumb call addresses add 1.  R3 values (0x2c01f5 etc.) differ by 0x120. */
#define VU2_EV_SET_BIAS_REAL 0x002c0315UL /* Thumb: void setExposureBias(int bias, int mode, bool is_attr) */
#define VU2_EV_GET_BIAS_REAL 0x002c03d1UL /* Thumb: int  getExposureBias(void) */
#define VU2_EV_GET_STEP_REAL 0x002c04a9UL /* Thumb: int  getExposureBiasStep(void) */

#define EV_SHORT_PRESS_MS    320u
#define EV_STEP_RING_SZ      32u /* power of 2 */

typedef void (*ev_set_bias_fn)(int bias, int mode, int is_attr);
typedef int  (*ev_get_int_fn)(void);

static int g_installed;
static int g_ready;
static volatile int g_hold_mode = A7R3_EV_HOLD_OFF;

static ev_set_bias_fn g_ev_set_bias;
static ev_get_int_fn  g_ev_get_bias;
static ev_get_int_fn  g_ev_get_step;

/* Input-thread hold state */
static volatile int g_hold_down;
static volatile int g_ev_used;
static volatile unsigned g_hold_start_ms;
static volatile unsigned g_hold_key;
static volatile unsigned g_reinject_key;

/* SPSC ring: signed EV step clicks queued by input thread */
static volatile int8_t g_step_ring[EV_STEP_RING_SZ];
static volatile unsigned g_step_head;
static volatile unsigned g_step_tail;

static int match_ev_hold_key(int mode, unsigned code)
{
    if (mode >= A7R3_EV_HOLD_FN && mode <= A7R3_EV_HOLD_C4)
        return a7r3_input_match_shortcut(mode, code);
    if (mode == A7R3_EV_HOLD_AEL)
        return code == A7R3_KEY_AEL || code == A7R3_KEY_VG_AEL;
    if (mode == A7R3_EV_HOLD_REC)
        return code == A7R3_KEY_REC;
    return 0;
}

/* Convert Sony dial angle/tick magnitude to discrete EV clicks without division.
 * Verified on A7R3 v3.10: front=+/-24, rear_top=+/-30, control_wheel(RING)=+/-1080. */
static int axis_raw_to_clicks(int raw, unsigned unit)
{
    int sign;
    unsigned mag;
    int clicks = 0;

    if (raw == 0)
        return 0;
    sign = (raw > 0) ? 1 : -1;
    mag = (raw > 0) ? (unsigned)raw : ((unsigned)(-(raw + 1)) + 1u);
    if (mag <= unit + (unit >> 1))
        return sign;
    while (mag >= unit && clicks < 4) {
        clicks++;
        mag -= unit;
    }
    if (clicks == 0)
        clicks = 1;
    return sign * clicks;
}

/* Decode any physical dial/wheel event; returns 1 if event is a dial packet to swallow. */
static int decode_dial_event(unsigned code, unsigned w1, unsigned w2, int *out_delta)
{
    int delta = 0;
    int raw = (w1 != 0u) ? (int)w1 : (int)w2;

    switch (code) {
    case A7R3_KEY_KURU_LEFT:
    case A7R3_KEY_WHEEL_LEFT:
    case A7R3_KEY_KURU2_LEFT:
    case A7R3_KEY_RING_LEFT:
    case A7R3_KEY_WHEEL2_LEFT:
    case A7R3_KEY_VG_WHEEL_LEFT:
    case A7R3_KEY_VG_WHEEL2_LEFT:
    case A7R3_KEY_WHEEL3_LEFT:
        delta = (w2 != 0u) ? -1 : 0;
        break;

    case A7R3_KEY_KURU_RIGHT:
    case A7R3_KEY_WHEEL_RIGHT:
    case A7R3_KEY_KURU2_RIGHT:
    case A7R3_KEY_RING_RIGHT:
    case A7R3_KEY_WHEEL2_RIGHT:
    case A7R3_KEY_VG_WHEEL_RIGHT:
    case A7R3_KEY_VG_WHEEL2_RIGHT:
    case A7R3_KEY_WHEEL3_RIGHT:
        delta = (w2 != 0u) ? 1 : 0;
        break;

    case A7R3_KEY_RING:
    case A7R3_KEY_RING2:
        delta = axis_raw_to_clicks(raw, 1080u);
        break;

    case A7R3_KEY_WHEEL:
    case A7R3_KEY_VG_WHEEL:
        delta = axis_raw_to_clicks(raw, 24u);
        break;

    case A7R3_KEY_WHEEL2:
    case A7R3_KEY_VG_WHEEL2:
    case A7R3_KEY_KURU:
    case A7R3_KEY_KURU2:
    case A7R3_KEY_WHEEL3:
        delta = axis_raw_to_clicks(raw, 30u);
        break;

    default:
        return 0;
    }

    if (out_delta)
        *out_delta = delta;
    return 1;
}

static void push_step(int delta)
{
    unsigned head = g_step_head;
    unsigned next = (head + 1u) & (EV_STEP_RING_SZ - 1u);

    if (next == g_step_tail)
        return;
    if (delta > 16)
        delta = 16;
    else if (delta < -16)
        delta = -16;
    g_step_ring[head] = (int8_t)delta;
    a7r3_dsb();
    g_step_head = next;
    a7r3_dsb();
}

static int ev_hold_raw_cb(unsigned code, unsigned w1, unsigned w2)
{
    if (!g_ready)
        return 0;

    if (g_hold_down) {
        int delta = 0;

        if (!a7r3_input_get_ev_dial_shield() || g_hold_mode == A7R3_EV_HOLD_OFF) {
            unsigned hk = g_hold_key;
            g_hold_down = 0;
            g_ev_used = 0;
            a7r3_dsb();
            return (code == hk && w2 == 0u) ? 1 : 0;
        }

        if (code == g_hold_key) {
            if (w2 == 0u) {
                unsigned elapsed = (unsigned)(a7r3_now_ms() - g_hold_start_ms);
                int used = g_ev_used;
                unsigned rk = g_hold_key;

                g_hold_down = 0;
                g_ev_used = 0;
                a7r3_dsb();
                if (!used && elapsed < EV_SHORT_PRESS_MS) {
                    g_reinject_key = rk;
                    a7r3_dsb();
                }
            }
            return 1;
        }

        if (decode_dial_event(code, w1, w2, &delta)) {
            g_ev_used = 1;
            a7r3_dsb();
            if (delta != 0)
                push_step(delta);
            return 1;
        }

        return 0;
    }

    if (!a7r3_input_get_ev_dial_shield() || g_hold_mode == A7R3_EV_HOLD_OFF)
        return 0;

    if (a7r3_menu_touch_menu_open() || a7r3_lut_view_is_open() || a7r3_display_cal_is_view_open())
        return 0;

    if (match_ev_hold_key(g_hold_mode, code) && w2 == 1u) {
        g_hold_start_ms = a7r3_now_ms();
        g_hold_key = code;
        g_ev_used = 0;
        a7r3_dsb();
        g_hold_down = 1;
        a7r3_dsb();
        return 1;
    }

    return 0;
}

/* Resolve setExposureBias / getExposureBias / getExposureBiasStep:
 * dynamic ELF symbol lookup first, then A7R3A fw1.00 viewUnified2.so verified
 * offsets with first-halfword instruction checks. */
static int ev_bias_resolve(void)
{
    uintptr_t set_a, get_a, step_a;
    unsigned long vu2;

    set_a = a7r3_shoot_assist_find_symbol(
        "_ZN33CmnViewModelWrpCameraExposureBias15setExposureBiasEiib");
    get_a = a7r3_shoot_assist_find_symbol(
        "_ZN33CmnViewModelWrpCameraExposureBias15getExposureBiasEv");
    step_a = a7r3_shoot_assist_find_symbol(
        "_ZN33CmnViewModelWrpCameraExposureBias19getExposureBiasStepEv");

    vu2 = a7r3_mod_base("/viewUnified2.so");
    if (vu2) {
        if (!set_a) {
            const uint16_t *p = (const uint16_t *)(vu2 + (VU2_EV_SET_BIAS_REAL & ~1UL));
            if (a7r3_pm_readable(p, 4u) && *p == 0xe92du)
                set_a = vu2 + VU2_EV_SET_BIAS_REAL;
        }
        if (!get_a) {
            const uint16_t *p = (const uint16_t *)(vu2 + (VU2_EV_GET_BIAS_REAL & ~1UL));
            if (a7r3_pm_readable(p, 4u) && *p == 0xb590u)
                get_a = vu2 + VU2_EV_GET_BIAS_REAL;
        }
        if (!step_a) {
            const uint16_t *p = (const uint16_t *)(vu2 + (VU2_EV_GET_STEP_REAL & ~1UL));
            if (a7r3_pm_readable(p, 4u) && *p == 0xb590u)
                step_a = vu2 + VU2_EV_GET_STEP_REAL;
        }
    }

    g_ev_set_bias = (ev_set_bias_fn)set_a;
    g_ev_get_bias = (ev_get_int_fn)get_a;
    g_ev_get_step = (ev_get_int_fn)step_a;
    return (set_a && get_a && step_a) ? 0 : -1;
}

int a7r3_ev_dial_install(void)
{
    if (g_installed)
        return g_ready ? 0 : -1;
    g_installed = 1;
    g_ready = 0;
    g_hold_down = 0;
    g_ev_used = 0;
    g_hold_key = 0u;
    g_reinject_key = 0u;
    g_step_head = 0u;
    g_step_tail = 0u;

    if (ev_bias_resolve() != 0) {
        g_ev_set_bias = NULL;
        g_ev_get_bias = NULL;
        g_ev_get_step = NULL;
        a7r3_log_hex("SDK_EVDIAL_READY=", 0UL);
        return -2;
    }
    a7r3_dsb();

    a7r3_input_set_ev_hold_cb(ev_hold_raw_cb);
    g_ready = 1;
    a7r3_dsb();
    a7r3_log_hex("SDK_EVDIAL_READY=", 1UL);
    return 0;
}

void a7r3_ev_dial_remove(void)
{
    if (!g_installed)
        return;

    a7r3_input_set_ev_hold_cb(NULL);
    g_ready = 0;
    g_hold_mode = A7R3_EV_HOLD_OFF;
    g_hold_down = 0;
    g_ev_used = 0;
    g_hold_key = 0u;
    g_reinject_key = 0u;
    g_step_head = g_step_tail;
    g_ev_set_bias = NULL;
    g_ev_get_bias = NULL;
    g_ev_get_step = NULL;
    a7r3_dsb();
    g_installed = 0;
    a7r3_log_str("SDK_EVDIAL_REMOVED=1\n");
}

int a7r3_ev_dial_is_ready(void)
{
    return g_ready;
}

/* Retry symbol resolution lazily if cold-boot module visibility was delayed. */
void a7r3_ev_dial_retry_symbols(void)
{
    if (g_installed && !g_ready && ev_bias_resolve() == 0) {
        a7r3_dsb();
        a7r3_input_set_ev_hold_cb(ev_hold_raw_cb);
        g_ready = 1;
        a7r3_dsb();
        a7r3_log_hex("SDK_EVDIAL_RETRY_OK=", 1UL);
    }
}

int a7r3_ev_dial_get_hold_key(void)
{
    return g_hold_mode;
}

void a7r3_ev_dial_set_hold_key(int mode)
{
    if (mode < 0 || mode >= A7R3_EV_HOLD_COUNT)
        mode = A7R3_EV_HOLD_OFF;
    g_hold_mode = mode;
    g_hold_down = 0;
    g_ev_used = 0;
    g_hold_key = 0u;
    g_step_tail = g_step_head;
    a7r3_dsb();
    a7r3_log_hex("SDK_EVDIAL_KEY=", (unsigned long)mode);
}

void a7r3_ev_dial_apply_hold_key(int mode)
{
    if (mode < 0 || mode >= A7R3_EV_HOLD_COUNT)
        mode = A7R3_EV_HOLD_OFF;
    if (mode >= 1 && mode <= 6 && a7r3_lut_view_is_ready() &&
        a7r3_lut_view_get_shortcut() == mode) {
        a7r3_lut_view_set_shortcut(A7R3_LUTVIEW_SHORTCUT_OFF);
        a7r3_log_hex("SDK_EVDIAL_CLR_LUT=", (unsigned long)mode);
    }
    if (mode != A7R3_EV_HOLD_OFF && !a7r3_input_get_ev_dial_shield())
        a7r3_input_set_ev_dial_shield(1);
    a7r3_ev_dial_set_hold_key(mode);
}

void a7r3_ev_dial_reset(void)
{
    a7r3_ev_dial_set_hold_key(A7R3_EV_HOLD_OFF);
}

void a7r3_ev_dial_tick(void)
{
    int total_delta = 0;

    if (!g_ready)
        return;

    if (g_reinject_key != 0u) {
        unsigned k = g_reinject_key;
        g_reinject_key = 0u;
        a7r3_dsb();
        (void)a7r3_input_send_key_click_passthrough(k, 20u);
    }

    while (g_step_tail != g_step_head) {
        unsigned tail = g_step_tail;
        int d = (int)g_step_ring[tail];
        a7r3_dsb();
        g_step_tail = (tail + 1u) & (EV_STEP_RING_SZ - 1u);
        a7r3_dsb();
        total_delta += d;
    }

    if (total_delta != 0 &&
        a7r3_input_get_ev_dial_shield() &&
        g_hold_mode != A7R3_EV_HOLD_OFF &&
        !a7r3_menu_touch_menu_open() &&
        !a7r3_lut_view_is_open() &&
        !a7r3_display_cal_is_view_open() &&
        g_ev_get_bias && g_ev_get_step && g_ev_set_bias) {
        int cur = g_ev_get_bias();
        int step_type = g_ev_get_step();
        int lim = (step_type == 3) ? 10 : 15; /* 3 = 1/2 EV (-5.0..+5.0 -> -10..+10); default 1/3 EV (-15..+15) */
        int nxt;

        if (cur < -lim || cur > lim)
            cur = 0;
        nxt = cur + total_delta;
        if (nxt < -lim)
            nxt = -lim;
        else if (nxt > lim)
            nxt = lim;
        if (nxt != cur) {
            g_ev_set_bias(nxt, 2, 0);
            a7r3_log_hex("SDK_EVDIAL_SET=",
                         (((unsigned long)(unsigned)(cur & 0xff)) << 16) |
                         (((unsigned long)(unsigned)(nxt & 0xff)) << 8) |
                         ((unsigned long)(unsigned)(step_type & 0xff)));
        }
    }
}
