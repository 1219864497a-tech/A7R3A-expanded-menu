#include "a7r3_focus_bracket_view.h"
#include "a7r3_focus_bracket_font.h"
#include "a7r3_focus_bracket.h"
#include "a7r3_config.h"
#include "a7r3_input.h"
#include "a7r3_menu_touch.h"
#include "a7r3_lut_view.h"
#include "a7r3_display_cal.h"
#include "a7r3_fb.h"
#include "a7r3_draw.h"
#include "a7r3_sys.h"

/*
 * Focus-bracket live sidebar (1/4-screen opaque panel, same a7r3_fb_panel stack
 * as the LUT / display-calibration sidebars) + compact shot counter.
 *
 * Sidebar rows (4 only): START/STOP, SHOTS, STEP, DIRECTION.
 * While the sequence runs the panel shrinks to a small "done/total" counter.
 * With fb.hud enabled the counter is also auto-shown while the sequence runs
 * (even if started from the native menu) and keeps the final count afterwards.
 */

#define FBV_PANEL_W        168
#define FBV_PANEL_H        260
#define FBV_PANEL_X        0
#define FBV_PANEL_Y        32
#define FBV_HEADER_H       34
#define FBV_ROW_X          8
#define FBV_ROW_W          (FBV_PANEL_W - 16)
#define FBV_ROW_H          42
#define FBV_ROW_PITCH      50
#define FBV_ROW_Y0         40
#define FBV_ROW_COUNT      4
#define FBV_LABEL_X        18
#define FBV_VALUE_RIGHT    154
#define FBV_FOOTER_LINE_Y  236

#define FBV_COMPACT_W      112
#define FBV_COMPACT_H      52
#define FBV_COMPACT_X      ((FBV_PANEL_W - FBV_COMPACT_W) / 2)

#define LONG_PRESS_MS      450u
#define REP_DELAY_MS       320u
#define REP_INTERVAL_MS    90u
#define NAV_RING_SZ        16u /* power of 2 */

#define COL_BG             A7R3_RGBA4444(1, 1, 2, 0xf)
#define COL_HDR_BG         A7R3_RGBA4444(2, 2, 3, 0xf)
#define COL_BORDER         A7R3_RGBA4444(4, 4, 5, 0xf)
#define COL_ROW_BG         A7R3_RGBA4444(2, 2, 3, 0xf)
#define COL_ROW_SEL        A7R3_RGBA4444(3, 3, 4, 0xf)
#define COL_ACCENT         A7R3_RGBA4444(0xf, 0xb, 0x2, 0xf)
#define COL_ACCENT_DIM     A7R3_RGBA4444(7, 5, 1, 0xf)
#define COL_TEXT           A7R3_RGBA4444(0xf, 0xf, 0xf, 0xf)
#define COL_DIM            A7R3_RGBA4444(9, 9, 0xa, 0xf)
#define COL_DIS            A7R3_RGBA4444(5, 5, 6, 0xf)

enum {
    FBV_ROW_START = 0,
    FBV_ROW_SHOTS = 1,
    FBV_ROW_STEP = 2,
    FBV_ROW_DIR = 3
};

static int g_installed;
static int g_ready;
static volatile int g_open;
static volatile int g_compact;
static volatile int g_auto_compact;     /* auto-shown by fb.hud (not via sidebar) */
static volatile int g_manual_sidebar;   /* user explicitly raised sidebar while running */
static volatile int g_req_close;
static int g_focus = FBV_ROW_START;
static int g_shortcut_mode = A7R3_FBVIEW_SHORTCUT_OFF;
static int g_dirty;
static int g_last_running;
static int g_last_done = -1;
static int g_last_total = -1;
static volatile int g_user_hidden;      /* shortcut closed the window during this run */
static int g_prev_running;             /* for detecting a new sequence start */

/* Input callback / long-press tracking */
static volatile int g_hold_down;
static volatile int g_hold_fired;
static volatile unsigned g_hold_start_ms;
static volatile unsigned g_hold_key;
static volatile unsigned g_short_reinject_key;

/* SPSC nav ring & auto-repeat while the sidebar is open */
static volatile unsigned g_nav_ring[NAV_RING_SZ];
static volatile unsigned g_nav_head;
static volatile unsigned g_nav_tail;
static volatile int g_rep_down;
static volatile unsigned g_rep_key;
static volatile unsigned g_rep_next_ms;

static struct a7r3_menu_exit_sm g_menu_exit;

static uint16_t g_stage[FBV_PANEL_W * FBV_PANEL_H];

static int str_len_cap(const char *s, int limit)
{
    int n = 0;
    if (!s)
        return 0;
    while (s[n] && n < limit)
        n++;
    return n;
}

static char *append_uint_small(char *dst, int val)
{
    int tens = 0;
    if (val < 0)
        val = 0;
    while (val >= 10) {
        tens++;
        val -= 10;
    }
    if (tens > 0)
        *dst++ = (char)('0' + tens);
    *dst++ = (char)('0' + val);
    return dst;
}

static void draw_glyph_wh(int w, int h, int x, int y, const struct fbv_glyph *g,
                          uint16_t color)
{
    a7r3_draw_alpha4_s(g_stage, w, w, h, x, y, (int)g->w, (int)g->h, g->alpha4, color);
}

static void render_sidebar(void)
{
    const int W = FBV_PANEL_W, H = FBV_PANEL_H;
    int i, ry, running, n;
    char buf[8];
    char *p;

    running = a7r3_focus_bracket_is_running();

    a7r3_draw_fill_rect_s(g_stage, W, W, H, 0, 0, W, H, COL_BG);
    a7r3_draw_fill_rect_s(g_stage, W, W, H, 0, 0, W, FBV_HEADER_H, COL_HDR_BG);
    draw_glyph_wh(W, H, (W - (int)FBV_GLYPH_TITLE.w) / 2,
                  (FBV_HEADER_H - (int)FBV_GLYPH_TITLE.h) / 2,
                  &FBV_GLYPH_TITLE, COL_ACCENT);
    a7r3_draw_fill_rect_s(g_stage, W, W, H, 0, FBV_HEADER_H, W, 1, COL_BORDER);

    for (i = 0; i < FBV_ROW_COUNT; i++) {
        int sel = (i == g_focus);
        ry = FBV_ROW_Y0 + i * FBV_ROW_PITCH;
        a7r3_draw_fill_rect_s(g_stage, W, W, H, FBV_ROW_X, ry, FBV_ROW_W, FBV_ROW_H,
                              sel ? COL_ROW_SEL : COL_ROW_BG);
        if (sel)
            a7r3_draw_fill_rect_s(g_stage, W, W, H, FBV_ROW_X, ry, 3, FBV_ROW_H, COL_ACCENT);
        switch (i) {
        case FBV_ROW_START: {
            const struct fbv_glyph *g = running ? &FBV_GLYPH_STOP : &FBV_GLYPH_START;
            draw_glyph_wh(W, H, (W - (int)g->w) / 2,
                          ry + (FBV_ROW_H - (int)g->h) / 2,
                          g, sel ? COL_TEXT : COL_DIM);
            break;
        }
        case FBV_ROW_SHOTS:
            draw_glyph_wh(W, H, FBV_LABEL_X,
                          ry + (FBV_ROW_H - (int)FBV_GLYPH_SHOTS.h) / 2,
                          &FBV_GLYPH_SHOTS, COL_DIM);
            p = buf;
            p = append_uint_small(p, a7r3_focus_bracket_get_shots_count());
            *p = '\0';
            n = str_len_cap(buf, 8);
            a7r3_draw_text_ascii_s(g_stage, W, W, H, FBV_VALUE_RIGHT - n * 12,
                                   ry + (FBV_ROW_H - 14) / 2, buf, COL_TEXT, 2);
            break;
        case FBV_ROW_STEP:
            draw_glyph_wh(W, H, FBV_LABEL_X,
                          ry + (FBV_ROW_H - (int)FBV_GLYPH_STEP.h) / 2,
                          &FBV_GLYPH_STEP, COL_DIM);
            p = buf;
            p = append_uint_small(p, a7r3_focus_bracket_get_step_idx() + 1);
            *p = '\0';
            n = str_len_cap(buf, 8);
            a7r3_draw_text_ascii_s(g_stage, W, W, H, FBV_VALUE_RIGHT - n * 12,
                                   ry + (FBV_ROW_H - 14) / 2, buf, COL_TEXT, 2);
            break;
        case FBV_ROW_DIR: {
            int dcur = a7r3_focus_bracket_get_dir();
            const struct fbv_glyph *g = (dcur == A7R3_FB_DIR_FAR_NEAR)
                                            ? &FBV_GLYPH_FAR2NEAR
                                            : ((dcur == A7R3_FB_DIR_AROUND)
                                                   ? &FBV_GLYPH_AROUND
                                                   : &FBV_GLYPH_NEAR2FAR);
            draw_glyph_wh(W, H, FBV_LABEL_X,
                          ry + (FBV_ROW_H - (int)FBV_GLYPH_DIR.h) / 2,
                          &FBV_GLYPH_DIR, COL_DIM);
            draw_glyph_wh(W, H, FBV_VALUE_RIGHT - (int)g->w,
                          ry + (FBV_ROW_H - (int)g->h) / 2, g, COL_TEXT);
            break;
        }
        default:
            break;
        }
    }

    a7r3_draw_fill_rect_s(g_stage, W, W, H, 0, FBV_FOOTER_LINE_Y, W, 1, COL_BORDER);
    draw_glyph_wh(W, H, (W - (int)FBV_GLYPH_HINT.w) / 2, FBV_FOOTER_LINE_Y + 5,
                  &FBV_GLYPH_HINT, COL_DIM);
    a7r3_draw_stroke_rect_s(g_stage, W, W, H, 0, 0, W, H, 1, COL_BORDER);
    a7r3_draw_fill_rect_s(g_stage, W, W, H, 0, 0, 2, H, COL_ACCENT_DIM);

    a7r3_fb_panel_set(FBV_PANEL_X, FBV_PANEL_Y, W, H, g_stage);
    g_last_running = running;
}

static void render_compact(void)
{
    const int W = FBV_COMPACT_W, H = FBV_COMPACT_H;
    int done = a7r3_focus_bracket_get_done_count();
    int total = a7r3_focus_bracket_get_total_count();
    char buf[12];
    char *p;
    int n, tx, ty;
    const int scale = 3;

    if (done < 0)
        done = 0;
    if (total < done)
        total = done;
    p = buf;
    p = append_uint_small(p, done);
    *p++ = '/';
    p = append_uint_small(p, total);
    *p = '\0';
    n = str_len_cap(buf, 12);

    a7r3_draw_fill_rect_s(g_stage, W, W, H, 0, 0, W, H, COL_BG);
    a7r3_draw_stroke_rect_s(g_stage, W, W, H, 0, 0, W, H, 2, COL_ACCENT_DIM);
    a7r3_draw_fill_rect_s(g_stage, W, W, H, 0, 0, 2, H, COL_ACCENT);
    tx = (W - n * (6 * scale)) / 2;
    ty = (H - (7 * scale)) / 2;
    a7r3_draw_text_ascii_s(g_stage, W, W, H, tx, ty, buf, COL_TEXT, scale);

    a7r3_fb_panel_set(FBV_COMPACT_X, FBV_PANEL_Y, W, H, g_stage);
    g_last_done = done;
    g_last_total = total;
}

/* =========================================================================
 * Open / close
 * ========================================================================= */

static void open_sidebar(void)
{
    if (!g_ready || g_open)
        return;
    if (a7r3_lut_view_is_open() || a7r3_display_cal_is_view_open() ||
        a7r3_fb_panel_is_active() || a7r3_menu_touch_menu_open())
        return;
    g_open = 1;
    g_compact = 0;
    g_auto_compact = 0;
    g_manual_sidebar = 0;
    g_user_hidden = 0;
    g_focus = FBV_ROW_START;
    g_nav_head = g_nav_tail;
    g_rep_down = 0;
    g_rep_key = 0u;
    g_req_close = 0;
    g_dirty = 1;
    a7r3_dsb();
    render_sidebar();
    a7r3_log_hex("SDK_FBVIEW_OPEN=", 1UL);
}

static void open_compact_auto(void)
{
    if (!g_ready || g_open)
        return;
    if (a7r3_lut_view_is_open() || a7r3_display_cal_is_view_open() ||
        a7r3_fb_panel_is_active() || a7r3_menu_touch_menu_open())
        return;
    g_open = 1;
    g_compact = 1;
    g_auto_compact = 1;
    g_manual_sidebar = 0;
    g_nav_head = g_nav_tail;
    g_rep_down = 0;
    g_rep_key = 0u;
    g_req_close = 0;
    g_last_done = -1;
    g_last_total = -1;
    g_dirty = 1;
    a7r3_dsb();
    a7r3_log_hex("SDK_FBVIEW_COMPACT=", 1UL);
}

static void close_view(void)
{
    if (!g_open)
        return;
    g_open = 0;
    g_compact = 0;
    g_auto_compact = 0;
    g_manual_sidebar = 0;
    g_dirty = 0;
    g_rep_down = 0;
    g_rep_key = 0u;
    g_req_close = 0;
    g_nav_head = g_nav_tail;
    g_last_done = -1;
    g_last_total = -1;
    a7r3_dsb();
    a7r3_fb_panel_hide();
    a7r3_log_hex("SDK_FBVIEW_CLOSE=", 1UL);
}

/* =========================================================================
 * Navigation / value editing
 * ========================================================================= */

static void push_nav_key(unsigned code)
{
    unsigned head = g_nav_head;
    unsigned next = (head + 1u) & (NAV_RING_SZ - 1u);
    if (next == g_nav_tail)
        return;
    g_nav_ring[head] = code;
    a7r3_dsb();
    g_nav_head = next;
    a7r3_dsb();
}

static void adjust_focused(int delta)
{
    int i, v;

    if (!g_open || g_compact || a7r3_focus_bracket_is_running())
        return;

    switch (g_focus) {
    case FBV_ROW_SHOTS:
        i = a7r3_focus_bracket_get_shots_idx() + delta;
        if (i < 0)
            i = A7R3_FB_SHOTS_COUNT - 1;
        else if (i >= A7R3_FB_SHOTS_COUNT)
            i = 0;
        a7r3_focus_bracket_set_shots_idx(i);
        a7r3_config_mark_dirty();
        g_dirty = 1;
        break;
    case FBV_ROW_STEP:
        i = a7r3_focus_bracket_get_step_idx() + delta;
        if (i < 0)
            i = A7R3_FB_STEP_COUNT - 1;
        else if (i >= A7R3_FB_STEP_COUNT)
            i = 0;
        a7r3_focus_bracket_set_step_idx(i);
        a7r3_config_mark_dirty();
        g_dirty = 1;
        break;
    case FBV_ROW_DIR:
        v = a7r3_focus_bracket_get_dir() + delta;
        if (v < 0)
            v = A7R3_FB_DIR_COUNT - 1;
        else if (v >= A7R3_FB_DIR_COUNT)
            v = 0;
        a7r3_focus_bracket_set_dir(v);
        a7r3_config_mark_dirty();
        g_dirty = 1;
        break;
    default:
        break;
    }
    a7r3_dsb();
}

static void handle_nav_key(unsigned code)
{
    if (!g_open || g_compact)
        return;
    if (a7r3_menu_touch_menu_open())
        return;

    switch (code) {
    case A7R3_KEY_UP:
        g_focus = (g_focus <= 0) ? (FBV_ROW_COUNT - 1) : (g_focus - 1);
        g_dirty = 1;
        break;
    case A7R3_KEY_DOWN:
        g_focus = (g_focus + 1 >= FBV_ROW_COUNT) ? 0 : (g_focus + 1);
        g_dirty = 1;
        break;
    case A7R3_KEY_LEFT:
        adjust_focused(-1);
        break;
    case A7R3_KEY_RIGHT:
        adjust_focused(1);
        break;
    case A7R3_KEY_ENTER:
        if (g_focus == FBV_ROW_START) {
            if (!a7r3_focus_bracket_is_running()) {
                /* user-initiated start: hand over to the compact counter */
                g_manual_sidebar = 0;
                g_auto_compact = 0;
            }
            a7r3_focus_bracket_start_or_stop();
            g_dirty = 1;
        } else {
            adjust_focused(1);
        }
        break;
    case A7R3_KEY_MENU:
        close_view();
        break;
    default:
        break;
    }
    a7r3_dsb();
}

/* =========================================================================
 * Input callback (runs on the Sony input thread; keep non-blocking)
 * ========================================================================= */

static int fbview_shortcut_cb(unsigned code, unsigned status)
{
    if (!g_ready)
        return 0;

    /* Release of the key we started a hold on (open or closed). */
    if (g_hold_down && code == g_hold_key) {
        if (status == 0u) {
            int fired = g_hold_fired;
            g_hold_down = 0;
            g_hold_fired = 0;
            if (!fired && !g_open)
                g_short_reinject_key = g_hold_key;
            a7r3_dsb();
        }
        return 1;
    }

    if (a7r3_input_match_shortcut(g_shortcut_mode, code)) {
        if (status == 1u && !g_hold_down) {
            if (!g_open && (a7r3_menu_touch_menu_open() ||
                            a7r3_fb_panel_is_active() ||
                            a7r3_lut_view_is_open() ||
                            a7r3_display_cal_is_view_open()))
                return 0;
            g_hold_start_ms = a7r3_now_ms();
            g_hold_fired = 0;
            g_hold_key = code;
            g_hold_down = 1;
            a7r3_dsb();
            return 1;
        }
        return 0;
    }

    if (!g_open)
        return 0;

    if (code == A7R3_KEY_S1 || code == A7R3_KEY_REMOTE_S1 ||
        code == A7R3_KEY_S2 || code == A7R3_KEY_REMOTE_S2)
        return 0; /* always pass shutter through */

    if (a7r3_input_is_passive_sensor(code) ||
        code == A7R3_KEY_EV_DIAL1 || code == A7R3_KEY_EV_DIAL2)
        return 0;

    if (g_compact) {
        if (!a7r3_focus_bracket_is_running() && status == 1u) {
            g_req_close = 1;
            return (code == A7R3_KEY_MENU || code == A7R3_KEY_ENTER) ? 1 : 0;
        }
        return 0;
    }

    if (code == A7R3_KEY_UP || code == A7R3_KEY_DOWN ||
        code == A7R3_KEY_LEFT || code == A7R3_KEY_RIGHT ||
        code == A7R3_KEY_ENTER || code == A7R3_KEY_MENU) {
        if (status == 1u) {
            push_nav_key(code);
            if (code == A7R3_KEY_LEFT || code == A7R3_KEY_RIGHT) {
                g_rep_key = code;
                g_rep_next_ms = a7r3_now_ms() + REP_DELAY_MS;
                g_rep_down = 1;
                a7r3_dsb();
            }
        } else if (status == 0u && code == g_rep_key) {
            g_rep_down = 0;
            g_rep_key = 0u;
            a7r3_dsb();
        }
        return 1;
    }

    return 0; /* other keys pass to native while the sidebar stays open */
}

/* =========================================================================
 * Lifecycle & settings API
 * ========================================================================= */

int a7r3_focus_bracket_view_install(void)
{
    if (g_installed)
        return 0;
    g_installed = 1;
    g_ready = 0;
    g_open = 0;
    g_compact = 0;
    g_auto_compact = 0;
    g_manual_sidebar = 0;
    g_focus = FBV_ROW_START;
    a7r3_menu_exit_cancel(&g_menu_exit);
    g_hold_down = 0;
    g_hold_fired = 0;
    g_short_reinject_key = 0u;
    g_nav_head = 0u;
    g_nav_tail = 0u;
    g_rep_down = 0;
    g_rep_key = 0u;
    g_req_close = 0;
    g_last_done = -1;
    g_last_total = -1;
    g_user_hidden = 0;
    g_prev_running = 0;

    if (a7r3_fb_open() < 0)
        a7r3_log_str("SDK_FBVIEW_FB_WARN=1\n");
    if (a7r3_fb_install_ioctl_hook() < 0) {
        a7r3_log_str("SDK_FBVIEW_READY=0 (ioctl)\n");
        return -1;
    }

    a7r3_input_set_fbview_cb(fbview_shortcut_cb);
    g_ready = 1;
    a7r3_log_hex("SDK_FBVIEW_READY=", 1UL);
    return 0;
}

void a7r3_focus_bracket_view_remove(void)
{
    if (!g_installed)
        return;
    a7r3_input_set_fbview_cb(NULL);
    g_shortcut_mode = A7R3_FBVIEW_SHORTCUT_OFF;
    g_hold_down = 0;
    g_hold_fired = 0;
    g_short_reinject_key = 0u;
    a7r3_menu_exit_cancel(&g_menu_exit);

    if (g_open) {
        g_open = 0;
        a7r3_fb_panel_hide();
        a7r3_nanosleep_ms(60u);
    }
    g_ready = 0;
    g_rep_down = 0;
    g_rep_key = 0u;
    g_req_close = 0;
    g_compact = 0;
    g_auto_compact = 0;
    g_manual_sidebar = 0;
    g_user_hidden = 0;
    g_prev_running = 0;
    g_focus = FBV_ROW_START;
    a7r3_dsb();
    g_installed = 0;
    a7r3_log_str("SDK_FBVIEW_REMOVED=1\n");
}

int a7r3_focus_bracket_view_is_ready(void)
{
    return g_ready;
}

int a7r3_focus_bracket_view_is_open(void)
{
    return g_open;
}

void a7r3_focus_bracket_view_request_open_from_menu(void)
{
    if (!g_ready || g_open)
        return;
    if (a7r3_lut_view_is_open() || a7r3_display_cal_is_view_open() ||
        a7r3_fb_panel_is_active())
        return;
    a7r3_menu_exit_begin(&g_menu_exit);
}

void a7r3_focus_bracket_view_force_close(int save_cfg)
{
    (void)save_cfg;
    a7r3_menu_exit_cancel(&g_menu_exit);
    g_hold_down = 0;
    g_hold_fired = 0;
    g_req_close = 0;
    if (g_open)
        close_view();
}

int a7r3_focus_bracket_view_get_shortcut(void)
{
    return g_shortcut_mode;
}

void a7r3_focus_bracket_view_set_shortcut(int mode)
{
    if (mode < 0 || mode >= A7R3_FBVIEW_SHORTCUT_COUNT)
        mode = A7R3_FBVIEW_SHORTCUT_OFF;
    g_shortcut_mode = mode;
    g_hold_down = 0;
    g_hold_fired = 0;
    a7r3_dsb();
    a7r3_log_hex("SDK_FBVIEW_KEY=", (unsigned long)mode);
}

void a7r3_focus_bracket_view_reset(void)
{
    a7r3_focus_bracket_view_set_shortcut(A7R3_FBVIEW_SHORTCUT_OFF);
}

void a7r3_focus_bracket_view_tick(void)
{
    unsigned now;
    int budget = 16;
    int running;

    if (!g_ready)
        return;

    a7r3_fb_panel_pump();
    now = a7r3_now_ms();

    if (g_short_reinject_key != 0u) {
        unsigned k = g_short_reinject_key;
        g_short_reinject_key = 0u;
        a7r3_dsb();
        (void)a7r3_input_send_key_click_passthrough(k, 20u);
    }

    if (a7r3_menu_exit_step(&g_menu_exit, now)) {
        if (!g_open) {
            open_sidebar();
            if (g_open && a7r3_focus_bracket_is_running()) {
                g_manual_sidebar = 1;
                g_dirty = 1;
            }
        }
    }

    if (g_hold_down && !g_hold_fired &&
        (unsigned)(now - g_hold_start_ms) >= LONG_PRESS_MS) {
        int was_running = a7r3_focus_bracket_is_running();
        g_hold_fired = 1;
        a7r3_dsb();
        if (!g_open) {
            /* long press on a closed window: open the full sidebar */
            open_sidebar();
            if (g_open && was_running) {
                g_manual_sidebar = 1;
                g_dirty = 1;
            }
        } else {
            /* long press on any open window (sidebar / compact): close it */
            close_view();
            if (was_running)
                g_user_hidden = 1;
        }
    }

    running = a7r3_focus_bracket_is_running();
    if (running && !g_prev_running)
        g_user_hidden = 0; /* a new sequence re-enables the automatic counter */
    g_prev_running = running;

    if (running) {
        if (!g_open) {
            if (a7r3_focus_bracket_get_hud_sticky() && !g_user_hidden &&
                !a7r3_menu_touch_menu_open())
                open_compact_auto();
        } else if (!g_compact && !g_manual_sidebar) {
            g_compact = 1;
            g_auto_compact = 0;
            g_dirty = 1;
            g_last_done = -1;
            g_last_total = -1;
        }
    } else if (g_open && g_compact) {
        if (g_auto_compact) {
            if (!a7r3_focus_bracket_get_hud_sticky())
                close_view();
            /* else: keep the final count (fb.hud "always on") */
        } else {
            g_compact = 0;
            g_dirty = 1;
        }
    }

    if (g_open && a7r3_menu_touch_menu_open())
        close_view();

    if (g_req_close) {
        g_req_close = 0;
        close_view();
    }

    if (g_open && !g_compact) {
        while (g_nav_tail != g_nav_head && budget > 0) {
            unsigned tail = g_nav_tail;
            unsigned code = g_nav_ring[tail];
            a7r3_dsb();
            g_nav_tail = (tail + 1u) & (NAV_RING_SZ - 1u);
            a7r3_dsb();
            handle_nav_key(code);
            budget--;
        }
        if (g_open && g_rep_down && (int)(now - g_rep_next_ms) >= 0) {
            unsigned rk = g_rep_key;
            g_rep_next_ms = now + REP_INTERVAL_MS;
            a7r3_dsb();
            handle_nav_key(rk);
        }
    }

    if (g_open && g_compact) {
        int done = a7r3_focus_bracket_get_done_count();
        int total = a7r3_focus_bracket_get_total_count();
        if (done < 0)
            done = 0;
        if (total < done)
            total = done;
        if (g_dirty || done != g_last_done || total != g_last_total) {
            g_dirty = 0;
            render_compact();
        }
    } else if (g_open && !g_compact) {
        if (g_dirty || running != g_last_running) {
            g_dirty = 0;
            render_sidebar();
        }
    }
}
