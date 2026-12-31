#ifndef A7R3_INPUT_H
#define A7R3_INPUT_H

/* Sony A7R3 physical button codes received on OSAL queue 0x007a0020 (I-InputMain) */
#define A7R3_KEY_UP    0x003u
#define A7R3_KEY_DOWN  0x030u
#define A7R3_KEY_LEFT  0x015u
#define A7R3_KEY_RIGHT 0x1afu
#define A7R3_KEY_ENTER 0x1acu
#define A7R3_KEY_MULTI_SELECTOR_ENTER 0x70f8u /* KEY_TACT_MULTI_SELECTOR_ENTER_WITH_5WAY_KEY */
#define A7R3_KEY_MENU  0x1abu
#define A7R3_KEY_FN    0x7095u
#define A7R3_KEY_C1    0x0066u /* KEY_TACT_CUSTOM */
#define A7R3_KEY_C2    0x70e7u /* KEY_TACT_CUSTOM2 */
#define A7R3_KEY_C3    0x70ecu /* KEY_TACT_CUSTOM3 */
#define A7R3_KEY_C4    0x01f8u /* KEY_TACT_DELETE (C4 / trash button) */
#define A7R3_KEY_AEL   0x7090u /* KEY_TACT_AEL */
#define A7R3_KEY_REC   0x01f0u /* KEY_TACT_STARTSTOP (Movie REC) */
#define A7R3_KEY_VG_C1 0x70ddu /* KEY_OTHER_VER_GRIP_CUSTOM1 */
#define A7R3_KEY_VG_C2 0x70edu /* KEY_OTHER_VER_GRIP_CUSTOM2 */
#define A7R3_KEY_VG_C3 0x70eeu /* KEY_OTHER_VER_GRIP_CUSTOM3 */
#define A7R3_KEY_VG_AEL 0x709bu /* KEY_OTHER_VER_GRIP_AEL */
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
#define A7R3_KEY_S1        0x01f1u     /* KEY_TACT_LOCK (half-press shutter) */
#define A7R3_KEY_S2        0x00a7u     /* KEY_TACT_CAP (full-press shutter) */
#define A7R3_KEY_REMOTE_S1 0x1a00000du /* KEY_REMOTE_S1 (InfraRemoteControlNet S1) */
#define A7R3_KEY_REMOTE_S2 0x1a00000eu /* KEY_REMOTE_S2 (InfraRemoteControlNet S2) */
#define A7R3_KEY_TELE  0x01f5u /* KEY_TACT_TELE -> 0x15010222 -> 0x150a0532 (enter enlarge / zoom in) */
#define A7R3_KEY_WIDE  0x01f3u /* KEY_TACT_WIDE -> 0x15010232 -> 0x150a0542 (zoom out / exit at min) */

/* Non-dismissing display / EVF / LCD-tilt events on QID_INPUT_MAIN */
#define A7R3_KEY_EYE_CONTACT  0x708bu /* KEY_OTHER_EYE_CONTACT (EVF eye sensor) */
#define A7R3_KEY_FINDER_LCD   0x708fu /* KEY_SLI_FINDER_LCD */
#define A7R3_KEY_EVF_OPEN     0x01d5u /* SLIKEY_EVF_OPEN */
#define A7R3_KEY_EVF_CLOSE    0x01d6u /* SLIKEY_EVF_CLOSE */
#define A7R3_KEY_PANEL_TILT   0x70efu /* KEY_PANEL_TILT_DET */

/* Physical EV compensation dial codes */
#define A7R3_KEY_EV_DIAL1     0x70d2u /* KEY_SLI_EV_COMPENSATION */
#define A7R3_KEY_EV_DIAL2     0x70d3u /* KEY_SLI_EV_COMPENSATION2 */
#define A7R3_EV_EVENT_ID1     0x15060030u /* InfraInput event for EV dial */
#define A7R3_EV_EVENT_ID2     0x15060040u /* InfraInput secondary event for EV dial */

struct a7r3_key_ev {
    unsigned code;
    unsigned status; /* 1 = press, 0 = release */
};

struct a7r3_touch_ev {
    int x;           /* calibrated 0..639 */
    int y;           /* calibrated 0..479 */
    int down;        /* 1 = touch press edge, 0 = release */
};

/* Install / remove atomic libObj.so osal_rcv_msg_tmo .got hook.
 * Always call a7r3_input_remove() on clean shutdown before exiting worker thread. */
int  a7r3_input_install(void);
void a7r3_input_remove(void);

/* Control whether physical keys and touches are swallowed from the native app
 * (e.g. set (0, 0) while add-on menu is closed, (1, 1) while open). */
void a7r3_input_set_swallow(int swallow_keys, int swallow_touch);
void a7r3_input_flush(void);

/* Poll next buffered key or touch event from SPSC ring (non-blocking, returns 1 if event). */
int  a7r3_input_poll_key(struct a7r3_key_ev *out);
int  a7r3_input_poll_touch(struct a7r3_touch_ev *out);

/* Synchronous callback invoked when any non-navigation event arrives while keys are swallowed.
 * Allows immediate auto-dismiss and native framebuffer restoration before returning event to im.elf. */
typedef void (*a7r3_ext_dismiss_cb)(unsigned code, unsigned status);
void a7r3_input_set_ext_dismiss_cb(a7r3_ext_dismiss_cb cb);
int  a7r3_input_take_ext_dismiss(unsigned *out_code, unsigned *out_status);
int  a7r3_input_take_disp_switch(unsigned *out_code, unsigned *out_status);

/* Synchronous observer for every non-navigation physical key, called on the input
 * thread before the native app consumes the message (used to pre-hide overlays). */
typedef void (*a7r3_nonnative_cb)(unsigned code);
void a7r3_input_set_nonnative_cb(a7r3_nonnative_cb cb);

/* Optional synchronous physical-key interceptor (return 1 to consume/drop event).
 * key_intercept runs first, then panel_cb and shortcut_cb (both skipped for keys
 * this plugin injected itself, so a forwarded key never loops back). */
typedef int (*a7r3_key_intercept_cb)(unsigned code, unsigned status);
void a7r3_input_set_key_intercept_cb(a7r3_key_intercept_cb cb);
void a7r3_input_set_shortcut_cb(a7r3_key_intercept_cb cb);
void a7r3_input_set_pbwave_key_cb(a7r3_key_intercept_cb cb);
void a7r3_input_set_panel_cb(a7r3_key_intercept_cb cb);
void a7r3_input_set_radial_key_cb(a7r3_key_intercept_cb cb);
/* V2 focus-bracket sidebar shortcut (runs after DEXP, before radial). */
void a7r3_input_set_fbview_cb(a7r3_key_intercept_cb cb);
/* V2.10 double exposure: passive display-switch tracking + key/touch
 * interception (browser entry/exit and hold-to-hide ghost).  Registered by
 * a7r3_dexp_install(); runs after the local EV-hold raw callback and before
 * touch swallowing so the mini browser can consume its own gestures. */
void a7r3_input_set_dexp_key_cb(a7r3_key_intercept_cb cb);
int  a7r3_input_is_display_switch(unsigned code);
/* Synchronous full touch stream (phase 1=down, 2=move, 0=up/cancel), called
 * before the local tap/gesture watchers.  Return 1 to consume the event. */
typedef int (*a7r3_touch_intercept_cb)(int x, int y, int phase, unsigned ms);
void a7r3_input_set_touch_intercept_cb(a7r3_touch_intercept_cb cb);
void a7r3_input_set_dexp_touch_cb(a7r3_touch_intercept_cb cb);
/* Optional synchronous 3-word OSAL key/dial interceptor for EV hold-key control.
 * Not called for keys this plugin injected itself. */
typedef int (*a7r3_key_raw_cb)(unsigned code, unsigned w1, unsigned w2);
void a7r3_input_set_ev_hold_cb(a7r3_key_raw_cb cb);
void a7r3_input_set_radial_raw_cb(a7r3_key_raw_cb cb);

/* Passive sensor events (digital level, illuminance, touch-panel internals)
 * must not be treated as user shortcut presses by V2 UI callbacks. */
static inline int a7r3_input_is_passive_sensor(unsigned code)
{
    return code == 0x18000001u || /* KEY_DIGITALLEVEL_ANGLE */
           code == 0x17000001u || code == 0x17000002u || code == 0x17000003u || /* KEY_ILLUMI_LEVEL_* */
           code == 0x06000001u || code == 0x06000002u || code == 0x06000081u;   /* KEY_TP_* */
}

/* Match physical key code against shared shortcut modes:
 *   0 = off, 1 = Fn, 2 = MENU, 3 = C1, 4 = C2, 5 = C3, 6 = C4,
 *   7 = long-press multi-selector centre (radial menu only). */
static inline int a7r3_input_match_shortcut(int mode, unsigned code)
{
    switch (mode) {
    case 1: return code == A7R3_KEY_FN;
    case 2: return code == A7R3_KEY_MENU;
    case 3: return code == A7R3_KEY_C1 || code == A7R3_KEY_VG_C1;
    case 4: return code == A7R3_KEY_C2 || code == A7R3_KEY_VG_C2;
    case 5: return code == A7R3_KEY_C3 || code == A7R3_KEY_VG_C3;
    case 6: return code == A7R3_KEY_C4;
    case 7: return code == A7R3_KEY_MULTI_SELECTOR_ENTER;
    default: return 0;
    }
}

/* Shield physical EV compensation dial (0x70d2/0x70d3) so firmware always sees 0. */
void a7r3_input_set_ev_dial_shield(int enable);
int  a7r3_input_get_ev_dial_shield(void);
void a7r3_input_on_shutdown(void);
void a7r3_input_on_suspend(void);
void a7r3_input_on_resume(void);
int  a7r3_input_take_ev_raw(unsigned *out_code, unsigned *out_w1, unsigned *out_w2);
unsigned a7r3_input_native_activity_seq(void);

/* Inject native key press/release via OSAL input queue and snoop touch taps. */
int  a7r3_input_send_key_click(unsigned key_code, unsigned hold_ms);
/* Same, but tagged so the plugin's own interceptors skip it (used by the menu
 * exit state machine and by panels that forward keys to Sony). */
int  a7r3_input_send_key_click_passthrough(unsigned key_code, unsigned hold_ms);
int  a7r3_input_send_key_state(unsigned key_code, unsigned status);
void a7r3_input_set_touch_tap_watch(int enable);
/* 2026-12-28 touchfix candidate31: while the extension settings menu is open
 * the original touch events are consumed here after the tap ring has captured
 * them, so the native UI never receives the same touch a second time. */
void a7r3_input_set_menu_touch_swallow(int swallow);
int  a7r3_input_poll_touch_tap(int *out_x, int *out_y);

/* Same tap stream plus the first press point, so a caller can tell a tap from
 * a one-finger swipe (menu popup paging).  out_x0/out_y0 may be NULL. */
int  a7r3_input_poll_touch_tap_ex(int *out_x, int *out_y, int *out_x0, int *out_y0);

/* Full touch stream (down/move/up) with timestamps for gesture recognition. */
struct a7r3_gesture_raw {
    int x, y;          /* calibrated 0..639, 0..479 */
    int phase;         /* 1=down, 2=move, 0=up/cancel */
    unsigned char fid; /* finger id from w[3] & 0x0Fu */
    unsigned ms;       /* a7r3_now_ms() at capture */
};
void a7r3_input_set_gesture_watch(int enable);
int  a7r3_input_poll_gesture_raw(struct a7r3_gesture_raw *out);
void a7r3_input_drain_taps(void);

#endif /* A7R3_INPUT_H */
