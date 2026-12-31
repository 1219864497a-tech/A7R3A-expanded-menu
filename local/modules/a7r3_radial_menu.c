#include "a7r3_radial_menu.h"
#include "a7r3_radial_menu_font.h"
#include "a7r3_features.h"
#include "a7r3_sys.h"
#include "a7r3_fb.h"
#include "a7r3_draw.h"
#include "a7r3_input.h"
#include "a7r3_menu_touch.h"
#include "a7r3_pb_focus.h"
#include "a7r3_lut_view.h"
#include "a7r3_display_cal.h"
#include "a7r3_focus_bracket_view.h"
#include "a7r3_focus_bracket.h"
#include "a7r3_lv_wave.h"
#include "a7r3_double_exp.h"

/*
 * Circular quick menu (176x176 Sony Alpha glass ring):
 * Hold the configured shortcut key (>= 450 ms) to open.
 *
 *  index: 0 top, 1 top-right, 2 right, 3 bottom-right,
 *         4 bottom, 5 bottom-left, 6 left, 7 top-left
 *  0 top       = live LUT sidebar
 *  2 right     = display calibration sidebar
 *  4 bottom    = focus bracket sidebar (live when engine + view are ready)
 *  6 left      = live-view waveform toggle
 *
 * A2 scope: the V3.4 slot editor and the DEXP sector are intentionally not
 * provided.  Unavailable sectors stay dim and cannot execute.
 *
 * Input rules while open:
 *  - joystick (hat / d-pad): highlights matching sector (diagonals select slot 1);
 *  - wheel/dial: steps through available active sectors only (no dead slots);
 *  - releasing shortcut key executes the highlighted sector.
 */

#define RAD_W 176
#define RAD_H 176
#define RAD_X 232   /* (640-176)/2 : centre of the screen */
#define RAD_Y 152   /* (480-176)/2 */

#define RAD_LONG_MS 450u

/* Doubled coordinates (dx2 = 2*x - (W-1)): radius R -> squared threshold 4*R*R */
#define RAD_OUT2        (4 * 87 * 87)
#define RAD_ARC2        (4 * 83 * 83)
#define RAD_INNER2      (4 * 30 * 30)
#define RAD_GAP_OUT2    (4 * 27 * 27)
#define RAD_HUB_RIM2    (4 * 25 * 25)
#define RAD_HUB2        (4 * 23 * 23)

#define COL_TRANSPARENT A7R3_RGBA4444(0, 0, 0, 0)
#define COL_HUB         A7R3_RGBA4444(1, 1, 2, 0xf)
#define COL_HUB_RIM     A7R3_RGBA4444(5, 5, 6, 0xe)
#define COL_SEL         A7R3_RGBA4444(0xf, 0xa, 0x2, 0xf) /* Sony Alpha orange-amber */
#define COL_SEL_HI      A7R3_RGBA4444(0xf, 0xd, 0x6, 0xf)
#define COL_SEL_FILL_IN A7R3_RGBA4444(5, 3, 1, 0xf)
#define COL_SEL_FILL_OT A7R3_RGBA4444(6, 4, 1, 0xf)
#define COL_ACT_IN      A7R3_RGBA4444(2, 2, 3, 0xe)
#define COL_ACT_OT      A7R3_RGBA4444(3, 3, 4, 0xe)
#define COL_ACT_RIM     A7R3_RGBA4444(6, 6, 7, 0xd)
#define COL_EMPTY_FILL  A7R3_RGBA4444(1, 1, 2, 0x8)
#define COL_DIS_FILL    A7R3_RGBA4444(1, 1, 2, 0xa)
#define COL_TEXT        A7R3_RGBA4444(0xf, 0xf, 0xf, 0xf)
#define COL_TEXT_DIM    A7R3_RGBA4444(7, 7, 8, 0xc)
#define COL_TITLE       A7R3_RGBA4444(0xc, 0xc, 0xd, 0xf)
#define COL_DOT_ON      A7R3_RGBA4444(4, 15, 7, 0xf)
#define COL_DOT_AMBER   A7R3_RGBA4444(0xf, 0xb, 0x2, 0xf)
#define COL_DOT_CYAN    A7R3_RGBA4444(4, 13, 15, 0xf)
#define COL_DOT_OFF     A7R3_RGBA4444(5, 5, 6, 0xc)

static int g_installed;
static int g_ready;
static int g_shortcut_mode = A7R3_RADIAL_SHORTCUT_OFF;

static volatile int g_open;
static volatile int g_hold_down;
static volatile int g_hold_fired;
static volatile unsigned g_hold_key;
static volatile unsigned g_hold_start_ms;
static volatile unsigned g_short_reinject_key;
static volatile int g_sel = -1;      /* -1 = no highlight, 0..7 = sector */
static volatile int g_sel_src;        /* 0 none, 1 joystick, 2 wheel */
static volatile unsigned g_joy_mask;  /* held direction bits: up1 right2 down4 left8 */
static volatile int g_finish_req;
static volatile int g_finish_sel = -1;
static int g_dirty;
static int g_last_wave_mode = A7R3_LV_WAVE_LUMA;

static uint16_t g_img[RAD_W * RAD_H];

static int radial_sector_of(int dx2, int dy2)
{
    int ax = (dx2 < 0) ? -dx2 : dx2;
    int ay = (dy2 < 0) ? -dy2 : dy2;

    if (dy2 < 0) {
        if (dx2 >= 0) {
            if (ax * 1000 < ay * 414) return 0;
            if (ay * 1000 < ax * 414) return 2;
            return 1;
        }
        if (ax * 1000 < ay * 414) return 0;
        if (ay * 1000 < ax * 414) return 6;
        return 7;
    }
    if (dx2 >= 0) {
        if (ay * 1000 < ax * 414) return 2;
        if (ax * 1000 < ay * 414) return 4;
        return 3;
    }
    if (ay * 1000 < ax * 414) return 6;
    if (ax * 1000 < ay * 414) return 4;
    return 5;
}

static void radial_draw_glyph(int cx, int cy, const struct rad_glyph *g, uint16_t color)
{
    int x = cx - ((int)g->w) / 2;
    int y = cy - ((int)g->h) / 2;
    a7r3_draw_alpha4_s(g_img, RAD_W, RAD_W, RAD_H, x, y,
                       (int)g->w, (int)g->h, g->alpha4, color);
}

static int radial_sector_is_active_slot(int sec)
{
    return (sec == 0 || sec == 2 || sec == 4 || sec == 6);
}

static int radial_sector_ready(int sec)
{
    switch (sec) {
    case 0: return A7R3_FEAT_LUT ? a7r3_lut_view_is_ready() : 0;
    case 2: return A7R3_FEAT_DISPLAY_CAL ? a7r3_display_cal_is_ready() : 0;
    case 4: return (A7R3_FEAT_FOCUS_BRACKET &&
                    a7r3_focus_bracket_is_ready() &&
                    a7r3_focus_bracket_view_is_ready()) ? 1 : 0;
    case 6: return A7R3_FEAT_LV_WAVE ? 1 : 0;
    default: return 0;
    }
}

static int radial_sector_selectable(int sec)
{
    return sec >= 0 && radial_sector_is_active_slot(sec) && radial_sector_ready(sec);
}

static int radial_sector_on_state(int sec)
{
    switch (sec) {
    case 6: return (a7r3_lv_wave_get_mode() != 0) ? 1 : 0;
    default: return -1;
    }
}

static void radial_draw_dot(int cx, int cy, int r, uint16_t color)
{
    int dy, dx;
    int r2 = r * r;
    for (dy = -r; dy <= r; dy++) {
        int yy = cy + dy;
        if (yy < 0 || yy >= RAD_H) continue;
        for (dx = -r; dx <= r; dx++) {
            int xx = cx + dx;
            if (xx < 0 || xx >= RAD_W) continue;
            if (dx * dx + dy * dy <= r2)
                g_img[yy * RAD_W + xx] = color;
        }
    }
}

static const struct rad_glyph *radial_glyph_for(int sec)
{
    switch (sec) {
    case 0: return &RAD_GLYPH_LUT;
    case 2: return &RAD_GLYPH_CAL;
    case 4: return &RAD_GLYPH_FB;
    case 6: return &RAD_GLYPH_WAVE;
    default: return &RAD_GLYPH_TITLE;
    }
}

static uint16_t radial_pixel_color(int dx2, int dy2, int sel, int src)
{
    int d2 = dx2 * dx2 + dy2 * dy2;
    int has_sel = (src != 0 && sel >= 0 && radial_sector_is_active_slot(sel));

    if (d2 > RAD_OUT2)
        return COL_TRANSPARENT;

    /* Center glass hub */
    if (d2 <= RAD_HUB2)
        return COL_HUB;
    if (d2 <= RAD_HUB_RIM2)
        return has_sel ? COL_SEL : COL_HUB_RIM;
    if (d2 < RAD_INNER2)
        return COL_TRANSPARENT;

    /* Floating donut-pill sector with 3 px clean radial gap */
    {
        int sec = radial_sector_of(dx2, dy2);
        int is_act = radial_sector_is_active_slot(sec);
        int is_sel = (has_sel && sec == sel);
        int is_rdy = is_act ? radial_sector_ready(sec) : 0;

        /* Carve crisp divider between neighboring sectors */
        if (radial_sector_of(dx2 + 3, dy2) != sec ||
            radial_sector_of(dx2 - 3, dy2) != sec ||
            radial_sector_of(dx2, dy2 + 3) != sec ||
            radial_sector_of(dx2, dy2 - 3) != sec)
            return COL_TRANSPARENT;

        if (!is_act) {
            /* Subtle recessed dark-glass spacer for empty diagonal slots */
            return (d2 > RAD_ARC2) ? A7R3_RGBA4444(3, 3, 4, 0x9) : COL_EMPTY_FILL;
        }

        if (is_sel) {
            if (d2 > RAD_ARC2)
                return COL_SEL;
            /* Thin bright rim on the inner/divider border */
            if (d2 < RAD_INNER2 + 4 * 2 * 30 ||
                radial_sector_of(dx2 + 5, dy2) != sec ||
                radial_sector_of(dx2 - 5, dy2) != sec ||
                radial_sector_of(dx2, dy2 + 5) != sec ||
                radial_sector_of(dx2, dy2 - 5) != sec)
                return COL_SEL_HI;
            return (d2 > 4 * 36 * 36) ? COL_SEL_FILL_OT : COL_SEL_FILL_IN;
        }

        if (!is_rdy)
            return (d2 > RAD_ARC2) ? A7R3_RGBA4444(3, 3, 4, 0xa) : COL_DIS_FILL;

        if (d2 > RAD_ARC2)
            return COL_ACT_RIM;
        return (d2 > 4 * 36 * 36) ? COL_ACT_OT : COL_ACT_IN;
    }
}

static uint16_t radial_blend_aa4(uint16_t c0, uint16_t c1, uint16_t c2, uint16_t c3)
{
    /* Exact ceil(65536 / a) for a in 1..60 (0 errors for x <= 16*a). Avoids __aeabi_uidiv. */
    static const uint32_t k_inv[61] = {
        0u, 65536u, 32768u, 21846u, 16384u, 13108u, 10923u, 9363u, 8192u, 7282u,
        6554u, 5958u, 5462u, 5042u, 4682u, 4370u, 4096u, 3856u, 3641u, 3450u,
        3277u, 3121u, 2979u, 2850u, 2731u, 2622u, 2521u, 2428u, 2341u, 2260u,
        2185u, 2115u, 2048u, 1986u, 1928u, 1873u, 1821u, 1772u, 1725u, 1681u,
        1639u, 1599u, 1561u, 1525u, 1490u, 1457u, 1425u, 1395u, 1366u, 1338u,
        1311u, 1286u, 1261u, 1237u, 1214u, 1192u, 1171u, 1150u, 1130u, 1111u,
        1093u,
    };
    unsigned r = 0u, g = 0u, b = 0u, a = 0u;
    uint16_t cs[4] = { c0, c1, c2, c3 };
    int i;
    for (i = 0; i < 4; i++) {
        unsigned ai = cs[i] & 0xfu;
        a += ai;
        r += ((cs[i] >> 12) & 0xfu) * ai;
        g += ((cs[i] >> 8)  & 0xfu) * ai;
        b += ((cs[i] >> 4)  & 0xfu) * ai;
    }
    if (a == 0u)
        return COL_TRANSPARENT;
    if (a > 60u)
        a = 60u;
    /* Integer average using premultiplied alpha */
    {
        unsigned half = a >> 1;
        uint32_t inv = k_inv[a];
        r = ((r + half) * inv) >> 16;
        g = ((g + half) * inv) >> 16;
        b = ((b + half) * inv) >> 16;
    }
    a = (a + 2u) >> 2;
    if (r > 15u) r = 15u;
    if (g > 15u) g = 15u;
    if (b > 15u) b = 15u;
    if (a > 15u) a = 15u;
    return A7R3_RGBA4444(r, g, b, a);
}

static int radial_render(void)
{
    int x, y;
    int sel = g_sel;
    int src = g_sel_src;
    int has_sel = (src != 0 && sel >= 0 && radial_sector_is_active_slot(sel));

    for (y = 0; y < RAD_H; y++) {
        int dy2 = y * 2 - (RAD_H - 1);
        for (x = 0; x < RAD_W; x++) {
            int dx2 = x * 2 - (RAD_W - 1);
            int d2 = dx2 * dx2 + dy2 * dy2;
            if (d2 > (4 * 89 * 89)) {
                g_img[y * RAD_W + x] = COL_TRANSPARENT;
                continue;
            }
            /* 2x2 sub-pixel anti-aliasing across the full ring (runs only when dirty) */
            if (d2 > (4 * 21 * 21)) {
                uint16_t c0 = radial_pixel_color(dx2 - 1, dy2 - 1, sel, src);
                uint16_t c1 = radial_pixel_color(dx2 + 1, dy2 - 1, sel, src);
                uint16_t c2 = radial_pixel_color(dx2 - 1, dy2 + 1, sel, src);
                uint16_t c3 = radial_pixel_color(dx2 + 1, dy2 + 1, sel, src);
                g_img[y * RAD_W + x] = radial_blend_aa4(c0, c1, c2, c3);
            } else {
                g_img[y * RAD_W + x] = COL_HUB;
            }
        }
    }

    /* Sector labels (exact R=56.5 px ring midline) + subtle active-state LED dots */
    radial_draw_glyph(88, 30, &RAD_GLYPH_LUT,
                      radial_sector_ready(0) ? COL_TEXT : COL_TEXT_DIM);

    radial_draw_glyph(145, 88, &RAD_GLYPH_CAL,
                      radial_sector_ready(2) ? COL_TEXT : COL_TEXT_DIM);

    radial_draw_glyph(88, 146, &RAD_GLYPH_FB,
                      radial_sector_ready(4) ? COL_TEXT : COL_TEXT_DIM);

    radial_draw_glyph(31, 85, &RAD_GLYPH_WAVE,
                      radial_sector_ready(6) ? COL_TEXT : COL_TEXT_DIM);
    radial_draw_dot(31, 98, 2,
                    (a7r3_lv_wave_get_mode() != 0) ? COL_DOT_CYAN : COL_DOT_OFF);

    /* Center hub: dynamic selected name + ON/OFF state, or idle "快捷" */
    if (has_sel) {
        int st = radial_sector_on_state(sel);
        if (st >= 0) {
            radial_draw_glyph(88, 82, radial_glyph_for(sel), COL_SEL_HI);
            radial_draw_glyph(88, 96, st ? &RAD_GLYPH_ON : &RAD_GLYPH_OFF,
                              st ? COL_DOT_ON : COL_TEXT_DIM);
        } else {
            radial_draw_glyph(88, 88, radial_glyph_for(sel), COL_SEL_HI);
        }
    } else {
        radial_draw_glyph(88, 88, &RAD_GLYPH_TITLE, COL_TITLE);
    }

    a7r3_fb_panel_set(RAD_X, RAD_Y, RAD_W, RAD_H, g_img);
    return 0;
}

static void radial_execute(int sel)
{
    if (!radial_sector_selectable(sel)) {
        a7r3_log_hex("SDK_RADIAL_UNAVAILABLE=", (unsigned long)(unsigned)sel);
        return;
    }
    a7r3_log_hex("SDK_RADIAL_EXEC=", (unsigned long)(unsigned)sel);
    switch (sel) {
    case 0:
        a7r3_lut_view_request_open_from_menu();
        break;
    case 2:
        a7r3_display_cal_request_open_from_menu();
        break;
    case 4:
        a7r3_focus_bracket_view_request_open_from_menu();
        break;
    case 6: {
        int cur = a7r3_lv_wave_get_mode();
        if (cur == 0) {
            int m = g_last_wave_mode;
            if (m < 1 || m >= A7R3_LV_WAVE_MODE_COUNT)
                m = A7R3_LV_WAVE_LUMA;
            a7r3_lv_wave_set_mode(m);
        } else {
            g_last_wave_mode = cur;
            a7r3_lv_wave_set_mode(0);
        }
        break;
    }
    default:
        break;
    }
}

static int radial_blocked(void)
{
    if (!a7r3_pb_focus_is_liveview())
        return 1;
    if (a7r3_menu_touch_menu_open() || a7r3_menu_touch_fn_open() ||
        a7r3_menu_touch_wb_open())
        return 1;
    if (a7r3_lut_view_is_open() || a7r3_display_cal_is_view_open() ||
        a7r3_focus_bracket_view_is_open() || a7r3_focus_bracket_is_running() ||
        a7r3_dexp_browser_is_open() || a7r3_fb_panel_is_active())
        return 1;
    return 0;
}

static unsigned radial_dir_bit(unsigned code)
{
    switch (code) {
    case A7R3_KEY_UP:    return 1u;
    case A7R3_KEY_RIGHT: return 2u;
    case A7R3_KEY_DOWN:  return 4u;
    case A7R3_KEY_LEFT:  return 8u;
    default:             return 0u;
    }
}

/* Hardware joystick hat status bit order is up(1), down(2), left(4), right(8);
 * convert it to our canonical mask up(1), right(2), down(4), left(8). */
static unsigned radial_hat_to_mask(unsigned hw)
{
    unsigned m = 0u;
    if (hw & 1u) m |= 1u; /* up */
    if (hw & 2u) m |= 4u; /* down */
    if (hw & 4u) m |= 8u; /* left */
    if (hw & 8u) m |= 2u; /* right */
    return m;
}

static int radial_joy_sel(unsigned mask)
{
    switch (mask & 0xfu) {
    case 1u:  return 0; /* up */
    case 3u:  return 1; /* up-right */
    case 2u:  return 2; /* right */
    case 6u:  return 3; /* right-down */
    case 4u:  return 4; /* down */
    case 12u: return 5; /* down-left */
    case 8u:  return 6; /* left */
    case 9u:  return 7; /* up-left */
    default:  return -1;
    }
}

/* Wheel / dial codes: copy of the physical wheel families used by a7r3_ev_dial. */
static int radial_decode_wheel(unsigned code, unsigned w1, unsigned w2, int *out_delta)
{
    int delta = 0;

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
    case A7R3_KEY_WHEEL:
    case A7R3_KEY_VG_WHEEL:
    case A7R3_KEY_WHEEL2:
    case A7R3_KEY_VG_WHEEL2:
    case A7R3_KEY_KURU:
    case A7R3_KEY_KURU2:
    case A7R3_KEY_WHEEL3:
        {
            int raw = (w1 != 0u) ? (int)w1 : (int)w2;
            if (raw > 0)
                delta = 1;
            else if (raw < 0)
                delta = -1;
        }
        break;
    default:
        return 0;
    }
    if (out_delta)
        *out_delta = delta;
    return 1;
}

static void radial_open(void)
{
    g_open = 1;
    g_sel = -1;
    g_sel_src = 0;
    g_joy_mask = 0u;
    g_dirty = 1;
    a7r3_dsb();
    a7r3_log_hex("SDK_RADIAL_OPEN=", 1UL);
}

static int radial_key_cb(unsigned code, unsigned status)
{
    unsigned bit;

    if (!g_ready)
        return 0;

    if (g_finish_req)
        return 1;

    if (g_open) {
        a7r3_log_hex("SDK_RADIAL_KEY=",
                     ((unsigned long)(code & 0xffffffu) << 8) |
                     (unsigned long)(status & 0xffu));
        if (code == g_hold_key) {
            /* The 5-way joystick cannot report tilt while its centre is
             * pressed.  In centre-long mode the opening press only wakes the
             * wheel: releasing it keeps the wheel open so the joystick can
             * select.  A later centre click confirms the selection, or closes
             * the wheel when no sector is highlighted. */
            if (g_shortcut_mode == A7R3_RADIAL_SHORTCUT_CENTER_LONG) {
                if (g_hold_down) {
                    if (status == 0u) {
                        g_hold_down = 0;
                        g_hold_fired = 0;
                        /* If a sector was already highlighted (for example
                         * with the control wheel while centre was held),
                         * keep the traditional release-to-execute path. */
                        if (g_sel >= 0) {
                            g_finish_sel = g_sel;
                            g_finish_req = 1;
                        }
                        a7r3_dsb();
                    }
                    return 1;
                }
            }
            if (status == 0u) {
                g_hold_down = 0;
                g_hold_fired = 0;
                g_finish_sel = g_sel;
                g_finish_req = 1;
                a7r3_dsb();
            }
            return 1;
        }
        if (code == 0x70f7u) {
            /* Joystick hat switch: a single key code whose status is the
             * direction bit mask (hardware bits: up=1, down=2, left=4, right=8;
             * adjacent bits held together yield the diagonal sectors). */
            unsigned m = radial_hat_to_mask(status & 0xfu);
            g_joy_mask = m;
            if (m != 0u) {
                int s = radial_joy_sel(m);
                if (radial_sector_selectable(s)) {
                    g_sel = s;
                    g_sel_src = 1;
                    g_dirty = 1;
                } else if (g_sel_src == 1) {
                    g_sel = -1;
                    g_sel_src = 0;
                    g_dirty = 1;
                }
            } else if (g_sel_src == 1) {
                if (g_shortcut_mode == A7R3_RADIAL_SHORTCUT_CENTER_LONG && g_sel >= 0) {
                    g_finish_sel = g_sel;
                    g_finish_req = 1;
                } else {
                    g_sel = -1;
                    g_sel_src = 0;
                    g_dirty = 1;
                }
            }
            a7r3_dsb();
            return 1;
        }
        bit = radial_dir_bit(code);
        if (bit != 0u) {
            if (status != 0u)
                g_joy_mask |= bit;
            else
                g_joy_mask &= ~bit;
            if (g_joy_mask != 0u) {
                int s = radial_joy_sel(g_joy_mask);
                if (radial_sector_selectable(s)) {
                    g_sel = s;
                    g_sel_src = 1;
                    g_dirty = 1;
                }
            } else if (g_sel_src == 1) {
                if (g_shortcut_mode == A7R3_RADIAL_SHORTCUT_CENTER_LONG && g_sel >= 0) {
                    g_finish_sel = g_sel;
                    g_finish_req = 1;
                } else {
                    g_sel = -1;
                    g_sel_src = 0;
                    g_dirty = 1;
                }
            }
            a7r3_dsb();
            return 1;
        }
        return 1; /* modal while open: swallow other buttons */
    }

    if (g_hold_down && code == g_hold_key) {
        if (status == 0u) {
            int fired = g_hold_fired;
            g_hold_down = 0;
            g_hold_fired = 0;
            if (!fired)
                g_short_reinject_key = g_hold_key;
            a7r3_dsb();
        }
        return 1;
    }

    if (a7r3_input_match_shortcut(g_shortcut_mode, code)) {
        if (status == 1u && !g_hold_down) {
            if (radial_blocked())
                return 0;
            g_hold_start_ms = a7r3_now_ms();
            g_hold_key = code;
            g_hold_fired = 0;
            g_hold_down = 1;
            a7r3_dsb();
            return 1;
        }
        return 0;
    }
    return 0;
}

static int radial_raw_cb(unsigned code, unsigned w1, unsigned w2)
{
    int delta = 0;

    if (!g_ready || !g_open)
        return 0;
    a7r3_log_hex("SDK_RADIAL_RAW=",
                 ((unsigned long)(code & 0xffu) << 24) |
                 ((unsigned long)(w1 & 0xfffu) << 12) |
                 (unsigned long)(w2 & 0xfffu));
    if (!radial_decode_wheel(code, w1, w2, &delta))
        return 0;

    if (delta != 0) {
        int step = (delta > 0) ? 1 : -1;
        if (g_sel_src != 2) {
            /* First wheel tick: highlight top active slot. */
            int s = 0, tries;
            for (tries = 0; tries < 8; tries++) {
                if (radial_sector_selectable(s))
                    break;
                s = (s + 1) & 7;
            }
            g_sel = s;
            g_sel_src = 2;
            g_dirty = 1;
        } else {
            int s = g_sel, tries;
            for (tries = 0; tries < 8; tries++) {
                s = (s + step) & 7;
                if (radial_sector_selectable(s))
                    break;
            }
            g_sel = s;
            g_dirty = 1;
        }
        a7r3_dsb();
    }
    return 1;
}

int a7r3_radial_menu_install(void)
{
    if (g_installed)
        return 0;
    g_installed = 1;
    g_ready = 0;
    g_open = 0;
    g_hold_down = 0;
    g_hold_fired = 0;
    g_hold_key = 0u;
    g_short_reinject_key = 0u;
    g_sel = -1;
    g_sel_src = 0;
    g_joy_mask = 0u;
    g_finish_req = 0;
    g_finish_sel = -1;
    g_dirty = 0;
    g_shortcut_mode = A7R3_RADIAL_SHORTCUT_OFF;

    a7r3_input_set_radial_key_cb(radial_key_cb);
    a7r3_input_set_radial_raw_cb(radial_raw_cb);
    g_ready = 1;
    a7r3_log_hex("SDK_RADIAL_READY=", 1UL);
    return 0;
}

void a7r3_radial_menu_remove(void)
{
    if (!g_installed)
        return;
    a7r3_input_set_radial_key_cb(NULL);
    a7r3_input_set_radial_raw_cb(NULL);
    if (g_open)
        a7r3_fb_panel_hide();
    g_ready = 0;
    g_open = 0;
    g_hold_down = 0;
    g_hold_fired = 0;
    g_short_reinject_key = 0u;
    g_finish_req = 0;
    g_finish_sel = -1;
    g_shortcut_mode = A7R3_RADIAL_SHORTCUT_OFF;
    g_installed = 0;
    a7r3_dsb();
    a7r3_log_str("SDK_RADIAL_REMOVED=1\n");
}

int a7r3_radial_menu_is_ready(void)
{
    return g_ready;
}

int a7r3_radial_menu_is_open(void)
{
    return g_open;
}

int a7r3_radial_menu_get_shortcut(void)
{
    return g_shortcut_mode;
}

void a7r3_radial_menu_set_shortcut(int mode)
{
    if (mode < 0 || mode >= A7R3_RADIAL_SHORTCUT_COUNT)
        mode = A7R3_RADIAL_SHORTCUT_OFF;
    g_shortcut_mode = mode;
    a7r3_dsb();
}

void a7r3_radial_menu_reset(void)
{
    a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF);
}

void a7r3_radial_menu_tick(void)
{
    unsigned now;

    if (!g_ready)
        return;
    now = a7r3_now_ms();

    if (g_short_reinject_key != 0u) {
        unsigned k = g_short_reinject_key;
        g_short_reinject_key = 0u;
        a7r3_dsb();
        (void)a7r3_input_send_key_click_passthrough(k, 20u);
    }

    if (g_finish_req) {
        int sel;
        g_finish_req = 0;
        sel = g_finish_sel;
        g_finish_sel = -1;
        g_open = 0;
        g_sel = -1;
        g_sel_src = 0;
        g_joy_mask = 0u;
        g_dirty = 0;
        g_hold_down = 0;
        g_hold_fired = 0;
        a7r3_fb_panel_hide();
        a7r3_fb_panel_pump();
        a7r3_log_hex("SDK_RADIAL_CLOSE=",
                     (sel >= 0) ? ((unsigned long)sel | 0x100UL) : 0UL);
        if (sel >= 0)
            radial_execute(sel);
        return;
    }

    if (!g_open && g_hold_down && !g_hold_fired &&
        (unsigned)(now - g_hold_start_ms) >= RAD_LONG_MS) {
        g_hold_fired = 1;
        a7r3_dsb();
        radial_open();
    }

    if (g_open) {
        if (g_dirty) {
            radial_render();
            g_dirty = 0;
        }
        a7r3_fb_panel_pump();
    }
}
