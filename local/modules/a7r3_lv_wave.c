/* Real-time Live-View Scope Suite (Luma Waveform / RGB Parade / Wave+Vector / False Color).
 * Verified on ILCE-7RM3 v3.10 hardware via /proc/udm/dmm_units + /dev/mem UYVY dump:
 *   DMM type 0x00030700 (ext 0008), 4-slot UYVY pyramid ring:
 *     0x240c5200, 0x24190a00, 0x243f3200, 0x244bea00 (0x000cb700 B per slot)
 *   Half-res pyramid starts at slot + 0x096000 (320 px wide, 640 B/row UYVY,
 *     even byte U/V, odd byte Y; active rows 213 in 3:2, 180 in 16:9, 240 in 4:3;
 *     trailing padding rows have U > 155 && V > 155). */
#include "a7r3_lv_wave.h"
#include "a7r3_sys.h"
#include "a7r3_fb.h"
#include "a7r3_draw.h"
#include "a7r3_pb_focus.h"
#include "a7r3_menu_touch.h"
#include "a7r3_lut_view.h"
#include "a7r3_display_cal.h"
#include "a7r3_dual_hud.h"
#include "a7r3_radial_menu.h"
#include "a7r3_focus_bracket_view.h"
#include "a7r3_v33_compat.h"

#define MAP_PHYS        0x240c5000UL
#define MAP_LEN         0x004c5000UL           /* covers 0x240c5200..0x2458a200 */
#define LV_FULL_OFF     0x000000u              /* full-res 640-wide UYVY pyramid level 0 */
#define LV_FULL_W       640u
#define LV_FULL_MAX_H   480u
#define LV_FULL_STRIDE  1280u
#define LV_HALF_OFF     0x096000u              /* half-res 320-wide UYVY pyramid offset */
#define LV_SRC_W        320u
#define LV_SRC_MAX_H    240u
#define LV_SRC_STRIDE   640u

#define LV_MAX_W        A7R3_FB_OVL_MAX_W      /* 640 */
#define LV_MAX_H        A7R3_FB_OVL_MAX_H      /* 320 */
#define LV_SM_W         256u
#define LV_SM_H         128u
#define LV_BG_W         640u
#define LV_BG_H         320u
#define LV_FC_BG_W      320u
#define LV_FC_BG_H      240u

#define LV_X_FLUSH      4                      /* flush left when left icon column is hidden */
#define LV_X_BAR        68                     /* shifted right clear of x=0..61 left icon column */
#define LV_Y            296                    /* bottom-left above shooting info bar (y=424..480) */
#define LV_BIG_Y        80
#define LV_REFRESH_MS   85u                    /* ~12 fps */
#define LV_UI_SETTLE_MS 400u                   /* let native UI transitions finish */
#define LV_TAP_MOVE     36
#define LV_TAP_MAX_MS   450u
#define LV_DBL_MS       320u

#define LV_BG_PX        A7R3_RGBA4444(0x0, 0x0, 0x0, 0xB)
#define LV_GRID_PX      A7R3_RGBA4444(0x6, 0x6, 0x6, 0xC)

#define LV_SLOT_COUNT   6u

#define MV_MAP_PHYS     0xFE060000UL
#define MV_MAP_LEN      0x00044000UL
#define MV_SLOT_STRIDE  0x0001FE00UL /* 17 bands * 240 cols * 16 rows * 2 B */
#define MV_BANDS        17u
#define MV_COLS         240u
#define MV_ROWS         272u
#define MV_OUT_H        180u         /* 320x180 16:9 linear UYVY staging */

static const unsigned long g_slot_off[LV_SLOT_COUNT] = {
    0x000200UL, /* 0x240c5200 (ext 003f) */
    0x0cba00UL, /* 0x24190a00 (ext 0040) */
    0x197200UL, /* 0x2425c200 (ext 0041) */
    0x262a00UL, /* 0x24327a00 (ext 0042) */
    0x32e200UL, /* 0x243f3200 (ext 0043) */
    0x3f9a00UL  /* 0x244bea00 (ext 0044) */
};

static volatile const uint8_t *g_lv;
static volatile const uint8_t *g_mv;
static volatile int g_mode;
static int g_shown;
static unsigned g_slot;
static unsigned g_slot_sig[LV_SLOT_COUNT];
static int g_sigs_init;
static unsigned g_full_active_h = 426u; /* 3:2 default; dynamically promotes to 480 or drops to 360 */
static unsigned g_full_band_sig[LV_SLOT_COUNT][3];
static unsigned g_full_band_init_mask;
static unsigned g_full_169_streak;
static unsigned g_full_32_streak;
static unsigned g_mv_slot;
static unsigned g_mv_sig[2];
static int g_mv_sigs_init;
static int g_use_mv;
static unsigned g_lv_last_chg_ms;
static unsigned g_last_ms;
static unsigned g_ui_settle_until_ms;
static uint8_t g_mv_lin[LV_SRC_STRIDE * MV_OUT_H];

static int g_tp_grab, g_tp_down_x, g_tp_down_y, g_tp_moved;
static unsigned g_tp_down_ms;
static volatile int g_tap_pending, g_dbl_tap_req, g_enlarged;
static volatile unsigned g_tap_ms;

static unsigned g_cur_w = LV_SM_W, g_cur_h = LV_SM_H;
static uint16_t g_cnt[LV_MAX_W][LV_MAX_H];
static uint16_t g_img[A7R3_FB_OVL_MAX_PIXELS];

static unsigned lv_udiv(unsigned num, unsigned den)
{
    unsigned q = 0u, bit = 1u;

    if (!den) return 0u;
    while ((den & 0x80000000u) == 0u && (den << 1) <= num) {
        den <<= 1;
        bit <<= 1;
    }
    while (bit) {
        if (num >= den) {
            num -= den;
            q |= bit;
        }
        den >>= 1;
        bit >>= 1;
    }
    return q;
}

static inline unsigned clamp255(int v)
{
    if (v < 0) return 0u;
    if (v > 255) return 255u;
    return (unsigned)v;
}

static void uyvy_to_rgb(int y, int u, int v, unsigned *r, unsigned *g, unsigned *b)
{
    int cb = u - 128;
    int cr = v - 128;

    *r = clamp255(y + ((403 * cr) >> 8));
    *g = clamp255(y - ((48 * cb + 120 * cr) >> 8));
    *b = clamp255(y + ((475 * cb) >> 8));
}

static uint16_t false_color_lut_a(unsigned lum, unsigned a)
{
    if (lum <= 5u)   return A7R3_RGBA4444(9,  0, 13, a); /* <2%:    Purple */
    if (lum <= 25u)  return A7R3_RGBA4444(0,  3, 14, a); /* 2-10%:  Blue */
    if (lum <= 51u)  return A7R3_RGBA4444(0, 10, 14, a); /* 10-20%: Cyan */
    if (lum <= 97u)  return A7R3_RGBA4444(4,  4,  4, a); /* 20-38%: Dark Gray */
    if (lum <= 115u) return A7R3_RGBA4444(2, 13,  3, a); /* 38-45%: Green (~41% IRE) */
    if (lum <= 133u) return A7R3_RGBA4444(8,  8,  8, a); /* 45-52%: Mid Gray */
    if (lum <= 153u) return A7R3_RGBA4444(15, 8, 10, a); /* 52-60%: Pink */
    if (lum <= 178u) return A7R3_RGBA4444(12, 12, 12, a);/* 60-70%: Light Gray */
    if (lum <= 209u) return A7R3_RGBA4444(15, 13,  1, a); /* 70-82%: Yellow */
    if (lum <= 240u) return A7R3_RGBA4444(15,  7,  1, a); /* 82-94%: Orange */
    return A7R3_RGBA4444(15, 1, 1, a);                   /* >94%:   Red */
}

static uint16_t false_color_lut(unsigned lum)
{
    return false_color_lut_a(lum, 0xFu);
}

static void lv_glyph3x5_rows(char ch, unsigned char rows[5])
{
    static const unsigned char d[10][5] = {
        {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
        {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 2, 2, 2}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
    };
    unsigned r;

    if (ch >= '0' && ch <= '9') {
        for (r = 0u; r < 5u; r++) rows[r] = d[ch - '0'][r];
        return;
    }
    switch (ch) {
    case '.': rows[0]=0; rows[1]=0; rows[2]=0; rows[3]=0; rows[4]=2; break;
    case '%': rows[0]=5; rows[1]=1; rows[2]=2; rows[3]=4; rows[4]=5; break;
    case 'H': rows[0]=5; rows[1]=5; rows[2]=7; rows[3]=5; rows[4]=5; break;
    case 'L': rows[0]=4; rows[1]=4; rows[2]=4; rows[3]=4; rows[4]=7; break;
    case 'P': rows[0]=7; rows[1]=5; rows[2]=7; rows[3]=4; rows[4]=4; break;
    case 'R': rows[0]=6; rows[1]=5; rows[2]=6; rows[3]=5; rows[4]=5; break;
    case 'G': rows[0]=7; rows[1]=4; rows[2]=5; rows[3]=5; rows[4]=7; break;
    case 'B': rows[0]=6; rows[1]=5; rows[2]=6; rows[3]=5; rows[4]=6; break;
    case 'M': rows[0]=5; rows[1]=7; rows[2]=7; rows[3]=5; rows[4]=5; break;
    case 'C': rows[0]=7; rows[1]=4; rows[2]=4; rows[3]=4; rows[4]=7; break;
    case 'Y': rows[0]=5; rows[1]=5; rows[2]=2; rows[3]=2; rows[4]=2; break;
    default:  for (r = 0u; r < 5u; r++) rows[r] = 0; break;
    }
}

static void lv_draw_glyph_s(int x, int y, int sc, char ch, uint16_t fg)
{
    unsigned char rows[5];
    int r, c, dy, dx;
    int w = (int)g_cur_w, h = (int)g_cur_h;

    lv_glyph3x5_rows(ch, rows);
    for (r = 0; r < 5; r++) {
        for (c = 0; c < 3; c++) {
            if (!((rows[r] >> (2 - c)) & 1u))
                continue;
            for (dy = 0; dy < sc; dy++) {
                int yy = y + r * sc + dy;
                if (yy < 1 || yy >= h - 1) continue;
                for (dx = 0; dx < sc; dx++) {
                    int xx = x + c * sc + dx;
                    if (xx < 1 || xx >= w - 1) continue;
                    if (xx + 1 < w - 1 && yy + 1 < h - 1)
                        g_img[(unsigned)(yy + 1) * (unsigned)w + (unsigned)(xx + 1)] = A7R3_RGBA4444(0, 0, 0, 0xF);
                    g_img[(unsigned)yy * (unsigned)w + (unsigned)xx] = fg;
                }
            }
        }
    }
}

static int lv_str_s_width(const char *s, int sc)
{
    int w = 0;
    while (*s) {
        w += (sc == 1 && *s == '.') ? 3 : (4 * sc);
        s++;
    }
    return w > 0 ? w - sc : 0;
}

static int lv_draw_str_s(int x, int y, int sc, const char *s, uint16_t fg)
{
    while (*s) {
        if (sc == 1 && *s == '.') {
            lv_draw_glyph_s(x - 1, y, 1, '.', fg);
            x += 3;
        } else {
            lv_draw_glyph_s(x, y, sc, *s, fg);
            x += 4 * sc;
        }
        s++;
    }
    return x;
}

static void lv_format_pct1(char *out, char prefix, unsigned t10)
{
    unsigned pos = 0u, w = t10 / 10u, f = t10 % 10u;

    out[pos++] = prefix;
    if (w >= 100u) {
        out[pos++] = '1'; out[pos++] = '0'; out[pos++] = '0';
    } else if (w >= 10u) {
        out[pos++] = (char)('0' + (w / 10u));
        out[pos++] = (char)('0' + (w % 10u));
        out[pos++] = '.';
        out[pos++] = (char)('0' + f);
    } else {
        out[pos++] = (char)('0' + w);
        out[pos++] = '.';
        out[pos++] = (char)('0' + f);
    }
    out[pos++] = '%';
    out[pos] = '\0';
}

static void lv_format_uint(char *out, char prefix, unsigned v)
{
    unsigned pos = 0u;
    if (prefix) out[pos++] = prefix;
    if (v >= 100u) {
        out[pos++] = (char)('0' + (v / 100u) % 10u);
        out[pos++] = (char)('0' + (v / 10u) % 10u);
    } else if (v >= 10u) {
        out[pos++] = (char)('0' + (v / 10u));
    }
    out[pos++] = (char)('0' + (v % 10u));
    out[pos] = '\0';
}

static void lv_clear_cnt(unsigned w, unsigned h)
{
    unsigned c, r;
    for (c = 0u; c < w; c++)
        for (r = 0u; r < h; r++)
            g_cnt[c][r] = 0u;
}

static void lv_draw_border(uint16_t grid)
{
    unsigned c, r, w = g_cur_w, h = g_cur_h;
    for (c = 0u; c < w; c++) {
        g_img[c] = grid;
        g_img[(h - 1u) * w + c] = grid;
    }
    for (r = 0u; r < h; r++) {
        g_img[r * w] = grid;
        g_img[r * w + w - 1u] = grid;
    }
}

static void lv_draw_horiz_line_row(unsigned x0, unsigned x1, unsigned py,
                                   uint16_t bg, uint16_t col, unsigned step)
{
    unsigned c, w = g_cur_w;
    for (c = x0; c < x1; c += step) {
        if (g_img[py * w + c] == bg)
            g_img[py * w + c] = col;
    }
}

static void lv_draw_horiz_grid(unsigned x0, unsigned x1, uint16_t bg, uint16_t grid)
{
    unsigned k, h = g_cur_h;
    for (k = 0u; k < 5u; k++) {
        unsigned py = (k * (h - 1u)) >> 2;
        lv_draw_horiz_line_row(x0, x1, py, bg, grid, 2u);
    }
}

static void lv_build_x_edges(uint16_t *xs, unsigned src_w, unsigned ncols)
{
    unsigned step_fp = lv_udiv(src_w << 16, ncols);
    unsigned acc = 0u, i;

    for (i = 0u; i < ncols; i++) {
        xs[i] = (uint16_t)(acc >> 16);
        acc += step_fp;
    }
    xs[ncols] = (uint16_t)src_w;
}

static inline void lv_acc_lum_row(unsigned c, unsigned lum, int enlarged)
{
    if (enlarged) {
        unsigned r = (lum * 5u) >> 2;
        g_cnt[c][r]++;
        if ((lum & 3u) == 3u && r + 1u < g_cur_h)
            g_cnt[c][r + 1u]++;
    } else {
        g_cnt[c][lum >> 1]++;
    }
}

static const volatile uint8_t *lv_slot_full(unsigned idx)
{
    if (idx >= LV_SLOT_COUNT)
        idx = 0u;
    return g_lv + g_slot_off[idx] + LV_FULL_OFF;
}

static unsigned lv_slot_signature(const volatile uint8_t *buf)
{
    static const unsigned rows[4] = { 56u, 144u, 236u, 324u };
    static const unsigned cols[4] = { 96u, 240u, 400u, 544u };
    unsigned r, c, sig = 0x811c9dc5u;
    for (r = 0u; r < 4u; r++) {
        unsigned roff = rows[r] * LV_FULL_STRIDE;
        for (c = 0u; c < 4u; c++)
            sig = (sig ^ buf[roff + cols[c] * 2u + 1u]) * 16777619u;
    }
    return sig;
}

static unsigned lv_full_band_sig(const volatile uint8_t *buf, unsigned y0, unsigned y1)
{
    unsigned r, c, sig = 0x811c9dc5u;
    for (r = y0; r <= y1; r += 12u) {
        const volatile uint8_t *row = buf + r * LV_FULL_STRIDE;
        for (c = 64u; c < 580u; c += 64u)
            sig = (sig ^ row[c * 2u + 1u]) * 16777619u;
    }
    return sig;
}

static void lv_full_update_active_h(unsigned slot, const volatile uint8_t *buf)
{
    unsigned bit = 1u << (slot & 7u);
    unsigned s0 = lv_full_band_sig(buf, 220u, 328u);
    unsigned s1 = lv_full_band_sig(buf, 372u, 420u);
    unsigned s2 = lv_full_band_sig(buf, 434u, 470u);

    if (slot >= LV_SLOT_COUNT)
        return;
    if ((g_full_band_init_mask & bit) == 0u) {
        g_full_band_sig[slot][0] = s0;
        g_full_band_sig[slot][1] = s1;
        g_full_band_sig[slot][2] = s2;
        g_full_band_init_mask |= bit;
        return;
    }
    if (s2 != g_full_band_sig[slot][2]) {
        g_full_active_h = 480u;
        g_full_169_streak = 0u;
        g_full_32_streak = 0u;
    } else if (s1 != g_full_band_sig[slot][1]) {
        g_full_169_streak = 0u;
        if (g_full_active_h < 426u) {
            g_full_active_h = 426u;
        } else if (g_full_active_h > 426u) {
            if (++g_full_32_streak >= 4u) {
                g_full_active_h = 426u;
                g_full_32_streak = 0u;
            }
        }
    } else if (s0 != g_full_band_sig[slot][0]) {
        g_full_32_streak = 0u;
        if (++g_full_169_streak >= 5u) {
            g_full_active_h = 360u;
            g_full_169_streak = 0u;
        }
    }
    g_full_band_sig[slot][0] = s0;
    g_full_band_sig[slot][1] = s1;
    g_full_band_sig[slot][2] = s2;
}

static unsigned lv_detect_active_h(unsigned slot, const volatile uint8_t *buf, unsigned src_w,
                                   unsigned src_stride, unsigned max_h)
{
    int r;
    int min_r = (int)((max_h * 2u) / 3u);
    unsigned step_x = (src_w > 32u) ? ((src_w - 32u) >> 4) : 1u;
    unsigned pad_h = max_h;

    if (max_h == LV_FULL_MAX_H)
        lv_full_update_active_h(slot, buf);

    for (r = (int)max_h - 1; r >= min_r; r -= 2) {
        const volatile uint8_t *row = buf + (unsigned)r * src_stride;
        unsigned usum = 0u, vsum = 0u, i;
        for (i = 0u; i < 16u; i++) {
            unsigned col = (16u + i * step_x) & ~1u;
            usum += row[col * 2u];
            vsum += row[col * 2u + 2u];
        }
        if ((usum >> 4) <= 155u || (vsum >> 4) <= 155u) {
            pad_h = (unsigned)r + 1u;
            break;
        }
    }
    if (max_h == LV_FULL_MAX_H) {
        if (pad_h < g_full_active_h && pad_h >= 340u)
            return pad_h;
        return g_full_active_h;
    }
    return (pad_h > max_h) ? max_h : pad_h;
}

static void lv_render_luma(const volatile uint8_t *buf, unsigned src_w,
                           unsigned src_stride, unsigned src_h, int enlarged)
{
    static const uint16_t ire41_col = A7R3_RGBA4444(2,  9, 7, 0xD);
    static const uint16_t ire70_col = A7R3_RGBA4444(10, 7, 2, 0xD);
    static const uint16_t lbl_col   = A7R3_RGBA4444(11, 11, 11, 0xF);
    uint16_t xs[LV_BG_W + 1u];
    unsigned w = g_cur_w, h = g_cur_h;
    int is_full    = (src_w >= LV_FULL_W);
    unsigned rstep = is_full ? (enlarged ? 4u : 6u) : (enlarged ? 2u : 3u);
    unsigned gain  = is_full ? (enlarged ? 2u : 1u) : (enlarged ? 3u : 2u);
    int t_sc       = enlarged ? 2  : 1;
    unsigned c, r, y;
    unsigned total = 0u, hi_clip = 0u, lo_clip = 0u, max_lum = 0u;

    lv_build_x_edges(xs, src_w, w);
    lv_clear_cnt(w, h);
    for (y = 2u; y < src_h; y += rstep) {
        const volatile uint8_t *row = buf + (unsigned long)y * src_stride;
        for (c = 0u; c < w; c++) {
            unsigned x0 = xs[c];
            unsigned x1 = xs[c + 1u];
            unsigned x;
            if (x1 <= x0) x1 = (x0 + 1u <= src_w) ? (x0 + 1u) : x0;
            for (x = x0; x < x1; x++) {
                unsigned lum = row[x * 2u + 1u];
                lv_acc_lum_row(c, lum, enlarged);
                total++;
                if (lum > max_lum) max_lum = lum;
                if (lum >= 250u) hi_clip++;
                else if (lum <= 5u) lo_clip++;
            }
        }
    }

    for (r = 0u; r < h; r++) {
        unsigned py = h - 1u - r;
        for (c = 0u; c < w; c++) {
            unsigned n = g_cnt[c][r];
            uint16_t px = LV_BG_PX;
            if (n) {
                unsigned g = 4u + n * gain;
                if (g > 15u) g = 15u;
                px = A7R3_RGBA4444(g, g, g, 0xF);
            }
            g_img[py * w + c] = px;
        }
    }
    lv_draw_horiz_grid(0u, w, LV_BG_PX, LV_GRID_PX);
    lv_draw_horiz_line_row(1u, w - 1u, enlarged ? 188u : 75u, LV_BG_PX, ire41_col, 3u);
    lv_draw_horiz_line_row(1u, w - 1u, enlarged ?  96u : 38u, LV_BG_PX, ire70_col, 3u);
    lv_draw_border(LV_GRID_PX);

    if (enlarged) {
        lv_draw_str_s(6,   6, 2, "100", lbl_col);
        lv_draw_str_s(6,  90, 2, "70",  A7R3_RGBA4444(13, 10, 4, 0xF));
        lv_draw_str_s(6, 182, 2, "41",  A7R3_RGBA4444(5,  13, 10, 0xF));
        lv_draw_str_s(6, 304, 2, "0",   lbl_col);
    } else {
        lv_draw_str_s(3,   3, 1, "100", lbl_col);
        lv_draw_str_s(3,  35, 1, "70",  A7R3_RGBA4444(13, 10, 4, 0xF));
        lv_draw_str_s(3,  72, 1, "41",  A7R3_RGBA4444(5,  13, 10, 0xF));
        lv_draw_str_s(3, 120, 1, "0",   lbl_col);
    }

    if (total > 0u) {
        unsigned hi_t10 = lv_udiv(hi_clip * 1000u, total);
        unsigned lo_t10 = lv_udiv(lo_clip * 1000u, total);
        unsigned pk_ire = lv_udiv(max_lum * 100u + 127u, 255u);
        char s_hi[10], s_lo[10], s_pk[8];
        int rx = (int)w - (enlarged ? 6 : 3);
        int ty = enlarged ? 6 : 3;
        int gap = enlarged ? 8 : 4;
        uint16_t hi_col = (hi_t10 >= 10u) ? A7R3_RGBA4444(15, 4, 4, 0xF) : lbl_col;
        uint16_t lo_col = (lo_t10 >= 10u) ? A7R3_RGBA4444(4, 10, 15, 0xF) : lbl_col;

        lv_format_pct1(s_hi, 'H', hi_t10);
        lv_format_pct1(s_lo, 'L', lo_t10);
        lv_format_uint(s_pk, 'P', pk_ire);
        rx -= lv_str_s_width(s_pk, t_sc);
        lv_draw_str_s(rx, ty, t_sc, s_pk, A7R3_RGBA4444(15, 14, 10, 0xF));
        rx -= gap + lv_str_s_width(s_lo, t_sc);
        lv_draw_str_s(rx, ty, t_sc, s_lo, lo_col);
        rx -= gap + lv_str_s_width(s_hi, t_sc);
        lv_draw_str_s(rx, ty, t_sc, s_hi, hi_col);

        if (hi_clip * 100u > total) {
            for (c = 1u; c + 1u < w; c++)
                g_img[1u * w + c] = A7R3_RGBA4444(15, 2, 2, 0xF);
        }
        if (lo_clip * 100u > total) {
            for (c = 1u; c + 1u < w; c++)
                g_img[(h - 2u) * w + c] = A7R3_RGBA4444(2, 6, 15, 0xF);
        }
    }
}

static void lv_render_parade(const volatile uint8_t *buf, unsigned src_w,
                             unsigned src_stride, unsigned src_h, int enlarged)
{
    uint16_t xs[213];
    unsigned w = g_cur_w, h = g_cur_h;
    unsigned pw_panel = enlarged ? 212u : 84u;
    unsigned x_g0 = 1u + pw_panel + 1u;
    unsigned x_b0 = x_g0 + pw_panel + 1u;
    int is_full    = (src_w >= LV_FULL_W);
    unsigned rstep = is_full ? (enlarged ? 4u : 6u) : (enlarged ? 2u : 3u);
    unsigned gain  = is_full ? (enlarged ? 2u : 1u) : (enlarged ? 3u : 2u);
    int t_sc       = enlarged ? 2  : 1;
    unsigned i, y, r, c;

    lv_build_x_edges(xs, src_w, pw_panel);
    lv_clear_cnt(w, h);
    for (y = 2u; y < src_h; y += rstep) {
        const volatile uint8_t *row = buf + (unsigned long)y * src_stride;
        for (i = 0u; i < pw_panel; i++) {
            unsigned x0 = xs[i], x1 = xs[i + 1u], x;
            if (x1 <= x0) x1 = (x0 + 1u <= src_w) ? (x0 + 1u) : x0;
            for (x = x0; x < x1; x++) {
                unsigned xe = x & ~1u;
                unsigned lum = row[x * 2u + 1u];
                unsigned u = row[xe * 2u];
                unsigned v = row[xe * 2u + 2u];
                unsigned rv, gv, bv;
                uyvy_to_rgb((int)lum, (int)u, (int)v, &rv, &gv, &bv);
                lv_acc_lum_row(1u + i,   rv, enlarged);
                lv_acc_lum_row(x_g0 + i, gv, enlarged);
                lv_acc_lum_row(x_b0 + i, bv, enlarged);
            }
        }
    }

    for (r = 0u; r < h; r++) {
        unsigned py = h - 1u - r;
        for (c = 0u; c < w; c++) {
            unsigned n = g_cnt[c][r];
            uint16_t px = LV_BG_PX;
            if (n) {
                unsigned g = 4u + n * gain;
                unsigned hi;
                if (g > 15u) g = 15u;
                hi = (g > 11u) ? (g - 8u) : 1u;
                if (c < x_g0 - 1u)
                    px = A7R3_RGBA4444(g, hi, hi, 0xF);
                else if (c < x_b0 - 1u)
                    px = A7R3_RGBA4444(hi, g, hi, 0xF);
                else
                    px = A7R3_RGBA4444(hi, hi, g, 0xF);
            }
            g_img[py * w + c] = px;
        }
    }
    lv_draw_horiz_grid(1u, w - 1u, LV_BG_PX, LV_GRID_PX);
    lv_draw_horiz_line_row(1u, w - 1u, enlarged ? 188u : 75u, LV_BG_PX, A7R3_RGBA4444(2,  9, 7, 0xD), 3u);
    lv_draw_horiz_line_row(1u, w - 1u, enlarged ?  96u : 38u, LV_BG_PX, A7R3_RGBA4444(10, 7, 2, 0xD), 3u);
    for (r = 1u; r < h - 1u; r++) {
        g_img[r * w + x_g0 - 1u] = LV_GRID_PX;
        g_img[r * w + x_b0 - 1u] = LV_GRID_PX;
    }
    lv_draw_str_s(enlarged ? 6 : 3,               enlarged ? 6 : 3, t_sc, "R", A7R3_RGBA4444(15, 4, 4, 0xF));
    lv_draw_str_s((int)x_g0 + (enlarged ? 5 : 2), enlarged ? 6 : 3, t_sc, "G", A7R3_RGBA4444(4, 15, 4, 0xF));
    lv_draw_str_s((int)x_b0 + (enlarged ? 5 : 2), enlarged ? 6 : 3, t_sc, "B", A7R3_RGBA4444(5, 8, 15, 0xF));
    lv_draw_border(LV_GRID_PX);
}

static void lv_vec_box(int cx, int cy, int half_x, int rad_box, uint16_t px)
{
    int dy, dx, w = (int)g_cur_w, h = (int)g_cur_h;
    for (dy = -rad_box; dy <= rad_box; dy++) {
        int yy = cy + dy;
        if (yy <= 0 || yy >= h - 1) continue;
        for (dx = -rad_box; dx <= rad_box; dx++) {
            int xx = cx + dx;
            if (xx <= half_x || xx >= w - 1) continue;
            if (dx > -rad_box && dx < rad_box && dy > -rad_box && dy < rad_box) continue;
            g_img[(unsigned)yy * (unsigned)w + (unsigned)xx] = px;
        }
    }
}

static void lv_render_wave_vec(const volatile uint8_t *buf, unsigned src_w,
                               unsigned src_stride, unsigned src_h, int enlarged)
{
    static const struct { int dx; int dy; uint16_t col; } targets[6] = {
        { -12, -43, A7R3_RGBA4444(14,  3,  3, 0xF) },
        {  31, -34, A7R3_RGBA4444(13,  3, 13, 0xF) },
        {  43,   9, A7R3_RGBA4444( 3,  6, 15, 0xF) },
        {  12,  43, A7R3_RGBA4444( 3, 13, 14, 0xF) },
        { -31,  34, A7R3_RGBA4444( 3, 14,  3, 0xF) },
        { -43,  -9, A7R3_RGBA4444(14, 13,  2, 0xF) },
    };
    uint16_t xs[320];
    unsigned w = g_cur_w, h = g_cur_h;
    unsigned half = w >> 1;
    unsigned wf_cols = half - 1u;
    int vcx = (int)half + ((int)half >> 1);
    int vcy = (int)(h >> 1);
    int vscale = enlarged ? 290 : 116;
    int is_full    = (src_w >= LV_FULL_W);
    unsigned rstep = is_full ? (enlarged ? 4u : 6u) : (enlarged ? 2u : 3u);
    unsigned gain  = is_full ? (enlarged ? 2u : 1u) : (enlarged ? 3u : 2u);
    int t_sc       = enlarged ? 2  : 1;
    unsigned i, y, r, c;
    int k;

    lv_build_x_edges(xs, src_w, wf_cols);
    lv_clear_cnt(w, h);
    for (y = 2u; y < src_h; y += rstep) {
        const volatile uint8_t *row = buf + (unsigned long)y * src_stride;
        for (i = 0u; i < wf_cols; i++) {
            unsigned x0 = xs[i], x1 = xs[i + 1u], x;
            if (x1 <= x0) x1 = (x0 + 1u <= src_w) ? (x0 + 1u) : x0;
            for (x = x0; x < x1; x++) {
                unsigned xe = x & ~1u;
                unsigned lum = row[x * 2u + 1u];
                int cb = (int)row[xe * 2u] - 128;
                int cr = (int)row[xe * 2u + 2u] - 128;
                int vx = vcx + ((cb * vscale) >> 8);
                int vy = vcy - ((cr * vscale) >> 8);
                lv_acc_lum_row(1u + i, lum, enlarged);
                if (vx < (int)half + 1) vx = (int)half + 1;
                if (vx > (int)w - 2)    vx = (int)w - 2;
                if (vy < 1)             vy = 1;
                if (vy > (int)h - 2)    vy = (int)h - 2;
                g_cnt[(unsigned)vx][(unsigned)vy]++;
            }
        }
    }

    for (r = 0u; r < h; r++) {
        unsigned py = h - 1u - r;
        for (c = 0u; c < half; c++) {
            unsigned n = g_cnt[c][r];
            uint16_t px = LV_BG_PX;
            if (n) {
                unsigned g = 4u + n * gain;
                if (g > 15u) g = 15u;
                px = A7R3_RGBA4444(g, g, g, 0xF);
            }
            g_img[py * w + c] = px;
        }
    }
    lv_draw_horiz_grid(1u, half, LV_BG_PX, LV_GRID_PX);
    lv_draw_horiz_line_row(1u, half, enlarged ? 188u : 75u, LV_BG_PX, A7R3_RGBA4444(2,  9, 7, 0xD), 3u);
    lv_draw_horiz_line_row(1u, half, enlarged ?  96u : 38u, LV_BG_PX, A7R3_RGBA4444(10, 7, 2, 0xD), 3u);
    lv_draw_str_s(enlarged ? 6 : 3, enlarged ?  90 : 35, t_sc, "70", A7R3_RGBA4444(13, 10, 4, 0xF));
    lv_draw_str_s(enlarged ? 6 : 3, enlarged ? 182 : 72, t_sc, "41", A7R3_RGBA4444(5,  13, 10, 0xF));

    {
        int d2_min = enlarged ? 20592 : 3306;
        int d2_max = enlarged ? 21025 : 3422;
        for (r = 1u; r < h - 1u; r++) {
            int dy = (int)r - vcy;
            for (c = half + 1u; c < w - 1u; c++) {
                int dx = (int)c - vcx;
                int d2 = dx * dx + dy * dy;
                uint16_t px = LV_BG_PX;
                if (d2 >= d2_min && d2 <= d2_max)
                    px = LV_GRID_PX;
                else if ((dy == 0 && (c & 1u) == 0u) || (dx == 0 && (r & 1u) == 0u))
                    px = LV_GRID_PX;
                g_img[r * w + c] = px;
            }
        }
    }
    for (k = 2; k <= (enlarged ? 120 : 48); k += 2) {
        int sx = vcx - ((41 * k) >> 6);
        int sy = vcy - k;
        g_img[(unsigned)sy * w + (unsigned)sx] = A7R3_RGBA4444(13, 8, 2, 0xF);
    }
    for (k = 0; k < 6; k++) {
        int tx = enlarged ? ((targets[k].dx * 5) >> 1) : targets[k].dx;
        int ty = enlarged ? ((targets[k].dy * 5) >> 1) : targets[k].dy;
        lv_vec_box(vcx + tx, vcy + ty, (int)half, enlarged ? 2 : 1, targets[k].col);
    }
    if (enlarged) {
        lv_draw_glyph_s(436,  30, 2, 'R', targets[0].col);
        lv_draw_glyph_s(564,  52, 2, 'M', targets[1].col);
        lv_draw_glyph_s(596, 174, 2, 'B', targets[2].col);
        lv_draw_glyph_s(514, 268, 2, 'C', targets[3].col);
        lv_draw_glyph_s(386, 246, 2, 'G', targets[4].col);
        lv_draw_glyph_s(352, 126, 2, 'Y', targets[5].col);
    } else {
        lv_draw_glyph_s(175,  13, 1, 'R', targets[0].col);
        lv_draw_glyph_s(226,  22, 1, 'M', targets[1].col);
        lv_draw_glyph_s(239,  71, 1, 'B', targets[2].col);
        lv_draw_glyph_s(206, 108, 1, 'C', targets[3].col);
        lv_draw_glyph_s(155,  99, 1, 'G', targets[4].col);
        lv_draw_glyph_s(141,  51, 1, 'Y', targets[5].col);
    }

    for (r = 1u; r < h - 1u; r++) {
        int cr_px = vcy - (int)r;
        for (c = half + 1u; c < w - 1u; c++) {
            unsigned n = g_cnt[c][r];
            if (n) {
                int cb_px = (int)c - vcx;
                int cu = enlarged ? ((cb_px * 113) >> 7) : (cb_px * 2);
                int cv = enlarged ? ((cr_px * 113) >> 7) : (cr_px * 2);
                unsigned lum = 150u + n * 16u;
                unsigned rv, gv, bv;
                if (lum > 240u) lum = 240u;
                uyvy_to_rgb((int)lum, 128 + cu, 128 + cv, &rv, &gv, &bv);
                g_img[r * w + c] = A7R3_RGBA4444(rv >> 4, gv >> 4, bv >> 4, 0xF);
            }
        }
    }
    for (r = 1u; r < h - 1u; r++)
        g_img[r * w + half] = LV_GRID_PX;
    lv_draw_border(LV_GRID_PX);
}

static void lv_render_false_color(const volatile uint8_t *buf, unsigned src_w,
                                  unsigned src_stride, unsigned src_h, int enlarged)
{
    unsigned w = g_cur_w, h = g_cur_h;
    unsigned r, c, step_ire, acc, i;
    unsigned disp_h = (src_w >= LV_FULL_W) ? (src_h >> 1) : src_h;

    if (enlarged) {
        uint16_t sx_tbl[313];
        unsigned step_x = lv_udiv(src_w << 16, 313u);
        unsigned oy = 0u;

        acc = 0u;
        for (c = 0u; c < 313u; c++) {
            unsigned sx = acc >> 16;
            if (sx >= src_w) sx = src_w - 1u;
            sx_tbl[c] = (uint16_t)sx;
            acc += step_x;
        }
        for (r = 0u; r < h; r++) {
            uint16_t *dst = g_img + r * w;
            if (r >= oy && r < oy + disp_h) {
                unsigned sy = (src_w >= LV_FULL_W) ? ((r - oy) << 1) : (r - oy);
                const volatile uint8_t *row = buf + (unsigned long)sy * src_stride;
                for (c = 0u; c < 313u; c++)
                    dst[c] = false_color_lut_a(row[(unsigned)sx_tbl[c] * 2u + 1u], 0x9u);
            } else {
                for (c = 0u; c < 313u; c++)
                    dst[c] = 0u;
            }
            dst[313] = LV_GRID_PX;
            dst[319] = LV_GRID_PX;
        }
        step_ire = lv_udiv(255u << 16, 239u);
        acc = 0u;
        for (i = 0u; i < h; i++) {
            unsigned py = h - 1u - i;
            unsigned lum = acc >> 16;
            uint16_t fc;
            if (lum > 255u) lum = 255u;
            fc = false_color_lut_a(lum, 0xFu);
            for (c = 314u; c <= 318u; c++)
                g_img[py * w + c] = fc;
            acc += step_ire;
        }
        return;
    }

    {
        uint16_t sx_tbl[242];
        uint16_t sy_tbl[126];
        unsigned tw = lv_udiv(126u * src_w, src_h);
        unsigned tx0, step_x, step_y, tx, ty;

        if (tw < 32u) tw = 32u;
        if (tw > 242u) tw = 242u;
        tx0 = 1u + ((242u - tw) >> 1);
        for (r = 0u; r < h; r++)
            for (c = 0u; c < w; c++)
                g_img[r * w + c] = LV_BG_PX;

        step_x = lv_udiv(src_w << 16, tw);
        acc = 0u;
        for (tx = 0u; tx < tw; tx++) {
            unsigned sx = acc >> 16;
            if (sx >= src_w) sx = src_w - 1u;
            sx_tbl[tx] = (uint16_t)sx;
            acc += step_x;
        }
        step_y = lv_udiv(src_h << 16, 126u);
        acc = 0u;
        for (ty = 0u; ty < 126u; ty++) {
            unsigned sy = acc >> 16;
            if (sy >= src_h) sy = src_h - 1u;
            sy_tbl[ty] = (uint16_t)sy;
            acc += step_y;
        }
        for (ty = 0u; ty < 126u; ty++) {
            const volatile uint8_t *row = buf + (unsigned long)sy_tbl[ty] * src_stride;
            uint16_t *dst = g_img + (1u + ty) * w + tx0;
            for (tx = 0u; tx < tw; tx++)
                dst[tx] = false_color_lut(row[(unsigned)sx_tbl[tx] * 2u + 1u]);
        }
        step_ire = lv_udiv(255u << 16, 125u);
        acc = 0u;
        for (i = 0u; i < 126u; i++) {
            unsigned py = 126u - i;
            unsigned lum = acc >> 16;
            uint16_t fc;
            if (lum > 255u) lum = 255u;
            fc = false_color_lut(lum);
            for (c = 246u; c <= 253u; c++)
                g_img[py * w + c] = fc;
            acc += step_ire;
        }
        for (r = 1u; r < h - 1u; r++)
            g_img[r * w + 244u] = LV_GRID_PX;
        lv_draw_border(LV_GRID_PX);
    }
}

static void lv_render(unsigned slot, const volatile uint8_t *buf, unsigned src_w,
                      unsigned src_stride, unsigned max_h, unsigned fixed_src_h,
                      int mode, int enlarged)
{
    unsigned src_h = fixed_src_h ? fixed_src_h
                                 : lv_detect_active_h(slot, buf, src_w, src_stride, max_h);

    if (!enlarged) {
        g_cur_w = LV_SM_W;
        g_cur_h = LV_SM_H;
    } else if (mode == A7R3_LV_WAVE_FALSE) {
        g_cur_w = LV_FC_BG_W;
        g_cur_h = LV_FC_BG_H;
    } else {
        g_cur_w = LV_BG_W;
        g_cur_h = LV_BG_H;
    }

    switch (mode) {
    case A7R3_LV_WAVE_PARADE:
        lv_render_parade(buf, src_w, src_stride, src_h, enlarged);
        break;
    case A7R3_LV_WAVE_VEC:
        lv_render_wave_vec(buf, src_w, src_stride, src_h, enlarged);
        break;
    case A7R3_LV_WAVE_FALSE:
        lv_render_false_color(buf, src_w, src_stride, src_h, enlarged);
        break;
    default:
        lv_render_luma(buf, src_w, src_stride, src_h, enlarged);
        break;
    }
}

static void lv_reset_touch(void)
{
    g_tp_grab = 0;
    g_tap_pending = 0;
    g_dbl_tap_req = 0;
    g_enlarged = 0;
    a7r3_dsb();
}

static int g_shown_x = LV_X_BAR;

static int lv_wave_in_hit(int x, int y)
{
    if (g_enlarged)
        return 1;
    return x >= g_shown_x - 4 && x < g_shown_x + (int)LV_SM_W + 4 &&
           y >= LV_Y - 4 && y < LV_Y + (int)LV_SM_H + 4;
}

void a7r3_lv_wave_clear_grab(void)
{
    g_tp_grab = 0;
}

int a7r3_lv_wave_handle_touch(unsigned phase, int x, int y, unsigned ms)
{
    if (!g_shown || g_mode == 0) {
        g_tp_grab = 0;
        return 0;
    }
    if (phase == 1u) {
        if (!lv_wave_in_hit(x, y)) {
            g_tp_grab = 0;
            return 0;
        }
        g_tp_grab = 1;
        g_tp_down_x = x;
        g_tp_down_y = y;
        g_tp_down_ms = ms;
        g_tp_moved = 0;
        return 1;
    }
    if (!g_tp_grab)
        return 0;
    if (phase == 2u) {
        int dx = x - g_tp_down_x;
        int dy = y - g_tp_down_y;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx > LV_TAP_MOVE || dy > LV_TAP_MOVE)
            g_tp_moved = 1;
        return 1;
    }
    g_tp_grab = 0;
    if (!g_tp_moved && (unsigned)(ms - g_tp_down_ms) <= LV_TAP_MAX_MS) {
        if (g_tap_pending && (unsigned)(ms - g_tap_ms) <= LV_DBL_MS) {
            g_tap_pending = 0;
            g_dbl_tap_req = 1;
            a7r3_dsb();
        } else {
            g_tap_ms = ms;
            a7r3_dsb();
            g_tap_pending = 1;
            a7r3_dsb();
        }
    }
    return 1;
}

void a7r3_lv_wave_set_mode(int mode)
{
    g_mode = (mode < 0 || mode >= A7R3_LV_WAVE_MODE_COUNT) ? 0 : mode;
    a7r3_dsb();
}

int a7r3_lv_wave_get_mode(void) { return g_mode; }

static void lv_hide(void)
{
    if (g_shown) {
        a7r3_fb_overlay_hide();
        a7r3_fb_overlay_pump();
        g_shown = 0;
    }
    lv_reset_touch();
}

static unsigned mv_slot_signature(const volatile uint8_t *slot)
{
    static const unsigned bands[4] = { 2u, 6u, 10u, 14u };
    static const unsigned cols[4]  = { 40u, 100u, 150u, 200u };
    unsigned b, c, sig = 0x811c9dc5u;
    for (b = 0u; b < 4u; b++) {
        unsigned bbase = bands[b] * MV_COLS;
        for (c = 0u; c < 4u; c++)
            sig = (sig ^ slot[(bbase + cols[c]) * 32u + 15u]) * 16777619u;
    }
    return sig;
}

static unsigned mv_pick_fresh_slot(int *changed_out)
{
    unsigned i;
    int chg = 0;

    if (!g_mv_sigs_init) {
        g_mv_sig[0] = mv_slot_signature(g_mv);
        g_mv_sig[1] = mv_slot_signature(g_mv + MV_SLOT_STRIDE);
        g_mv_sigs_init = 1;
        g_mv_slot = 0u;
        *changed_out = 0;
        return g_mv_slot;
    }

    for (i = 0u; i < 2u; i++) {
        unsigned idx = (g_mv_slot + 1u + i) & 1u;
        unsigned sig = mv_slot_signature(g_mv + (idx ? MV_SLOT_STRIDE : 0UL));
        if (sig != g_mv_sig[idx]) {
            if (!chg) {
                g_mv_slot = idx;
                chg = 1;
            }
            g_mv_sig[idx] = sig;
        }
    }
    *changed_out = chg;
    return g_mv_slot;
}

static void mv_unpack_to_linear(const volatile uint8_t *slot)
{
    unsigned dy, dx;
    for (dy = 0u; dy < MV_OUT_H; dy++) {
        unsigned sy = (dy * 3u) >> 1;
        unsigned band = sy >> 4;
        unsigned ly = sy & 15u;
        unsigned ly_uv = (ly & ~1u) << 1;
        unsigned ly_y = (ly << 1) + 1u;
        unsigned bbase = band * MV_COLS;
        uint8_t *dst = g_mv_lin + dy * LV_SRC_STRIDE;
        for (dx = 0u; dx < LV_SRC_W; dx += 2u) {
            unsigned sx0 = (dx * 3u) >> 2;
            unsigned sx1 = ((dx + 1u) * 3u) >> 2;
            const volatile uint8_t *p0 = slot + (bbase + sx0) * 32u;
            const volatile uint8_t *p1 = slot + (bbase + sx1) * 32u;
            dst[dx * 2u + 0u] = p0[ly_uv];
            dst[dx * 2u + 1u] = p0[ly_y];
            dst[dx * 2u + 2u] = p0[ly_uv + 2u];
            dst[dx * 2u + 3u] = p1[ly_y];
        }
    }
}

static unsigned lv_pick_fresh_slot(int *changed_out)
{
    unsigned i, idx, chosen = g_slot;
    int found = 0;

    if (!g_sigs_init) {
        for (i = 0u; i < LV_SLOT_COUNT; i++)
            g_slot_sig[i] = lv_slot_signature(lv_slot_full(i));
        g_sigs_init = 1;
        if (g_slot >= LV_SLOT_COUNT)
            g_slot = 0u;
        *changed_out = 0;
        return g_slot;
    }

    idx = g_slot + 1u;
    if (idx >= LV_SLOT_COUNT)
        idx = 0u;
    for (i = 0u; i < LV_SLOT_COUNT; i++) {
        unsigned sig = lv_slot_signature(lv_slot_full(idx));
        if (sig != g_slot_sig[idx]) {
            if (!found) {
                chosen = idx;
                found = 1;
            }
            g_slot_sig[idx] = sig;
        }
        idx++;
        if (idx >= LV_SLOT_COUNT)
            idx = 0u;
    }
    if (found)
        g_slot = chosen;
    *changed_out = found;
    return g_slot;
}

int a7r3_lv_wave_install(void)
{
    int fd;
    void *m, *mv;

    if (g_lv)
        return 0;
    fd = a7r3_open("/dev/mem", A7R3_O_RDONLY, 0);
    if (fd < 0) {
        a7r3_log_str("SDK_LVWAVE=NO_DEVMEM\n");
        return -1;
    }
    m = a7r3_mmap2(NULL, MAP_LEN, A7R3_PROT_READ, A7R3_MAP_SHARED, fd, MAP_PHYS >> 12);
    mv = a7r3_mmap2(NULL, MV_MAP_LEN, A7R3_PROT_READ, A7R3_MAP_SHARED, fd, MV_MAP_PHYS >> 12);
    a7r3_close(fd);
    g_lv = ((unsigned long)m >= 0xfffff000UL || !m) ? NULL : (const uint8_t *)m;
    g_mv = ((unsigned long)mv >= 0xfffff000UL || !mv) ? NULL : (const uint8_t *)mv;
    if (!g_lv) {
        if (g_mv) {
            a7r3_munmap((void *)g_mv, MV_MAP_LEN);
            g_mv = NULL;
        }
        a7r3_log_str("SDK_LVWAVE=MMAP_FAIL\n");
        return -2;
    }
    g_sigs_init = 0;
    g_full_band_init_mask = 0u;
    g_full_active_h = 426u;
    g_full_169_streak = 0u;
    g_full_32_streak = 0u;
    g_mv_sigs_init = 0;
    g_use_mv = 0;
    g_lv_last_chg_ms = 0u;
    g_ui_settle_until_ms = 0u;
    g_shown = 0;
    lv_reset_touch();
    a7r3_log_str("SDK_LVWAVE_OK\n");
    return 0;
}

void a7r3_lv_wave_tick(void)
{
    unsigned now, slot;
    int cur_mode, cur_enl, force_redraw = 0, lv_chg = 0, mv_chg = 0;

    if (!g_lv)
        return;

    now = a7r3_now_ms();

    /* The circular quick menu is a fb_panel overlay that would be covered by the
     * waveform overlay (painted later in the present hook).  Native menus and
     * side views keep their previous pixels on screen during their close
     * transition; if the waveform reappears immediately it snapshots that old
     * UI as its underlay and later uncovers it when hidden (for example when
     * the radial menu opens).  Hide while those views are open and keep the
     * overlay hidden for a short settle period after they close. */
    if (a7r3_radial_menu_is_open() ||
        a7r3_menu_touch_menu_open() || a7r3_menu_touch_fn_open() ||
        a7r3_menu_touch_wb_open() || a7r3_lut_view_is_open() ||
        a7r3_display_cal_is_view_open() || a7r3_dexp_browser_is_open() ||
        a7r3_focus_bracket_view_is_open()) {
        g_ui_settle_until_ms = now + LV_UI_SETTLE_MS;
        lv_hide();
        return;
    }

    if (g_mode == 0 || !a7r3_pb_focus_is_liveview() ||
        (!g_use_mv && a7r3_dual_hud_get_lcd_mode() == 6)) {
        lv_hide();
        return;
    }

    if (g_ui_settle_until_ms &&
        (int)(now - g_ui_settle_until_ms) < 0) {
        lv_hide();
        return;
    }

    if (g_shown && (unsigned)(now - a7r3_fb_last_ioctl_ms()) >= 120u)
        a7r3_fb_overlay_pump();

    if (g_shown) {
        if (g_dbl_tap_req) {
            g_dbl_tap_req = 0;
            g_tap_pending = 0;
            g_enlarged = !g_enlarged;
            a7r3_dsb();
            force_redraw = 1;
        } else if (g_tap_pending && (unsigned)(now - g_tap_ms) >= LV_DBL_MS) {
            int next_m = g_mode + 1;
            g_tap_pending = 0;
            if (next_m >= A7R3_LV_WAVE_MODE_COUNT)
                next_m = 1;
            g_mode = next_m;
            a7r3_dsb();
            force_redraw = 1;
        }
    } else {
        g_tap_pending = 0;
        g_dbl_tap_req = 0;
    }

    if (g_shown && !force_redraw && (unsigned)(now - g_last_ms) < LV_REFRESH_MS)
        return;

    cur_mode = g_mode;
    cur_enl = g_enlarged;
    slot = lv_pick_fresh_slot(&lv_chg);
    if (lv_chg) {
        g_lv_last_chg_ms = now;
        g_use_mv = 0;
    } else if (g_mv) {
        (void)mv_pick_fresh_slot(&mv_chg);
        if (mv_chg && (unsigned)(now - g_lv_last_chg_ms) >= 180u)
            g_use_mv = 1;
    }

    if (g_use_mv && g_mv) {
        const volatile uint8_t *mv_buf = g_mv + (g_mv_slot ? MV_SLOT_STRIDE : 0UL);
        mv_unpack_to_linear(mv_buf);
        lv_render(slot, g_mv_lin, LV_SRC_W, LV_SRC_STRIDE, LV_SRC_MAX_H, MV_OUT_H, cur_mode, cur_enl);
    } else {
        lv_render(slot, lv_slot_full(slot), LV_FULL_W, LV_FULL_STRIDE, LV_FULL_MAX_H, 0u, cur_mode, cur_enl);
    }

    {
        int is_fc_big = (cur_enl && cur_mode == A7R3_LV_WAVE_FALSE);
        int ox = cur_enl ? 0 : ((g_use_mv || a7r3_disp_has_left_bar()) ? LV_X_BAR : LV_X_FLUSH);
        int oy = is_fc_big ? 0 : (cur_enl ? LV_BIG_Y : LV_Y);
        int sc = is_fc_big ? 2 : 1;
        int was_shown = g_shown;
        if (was_shown && ox != g_shown_x) {
            a7r3_fb_overlay_hide();
            a7r3_fb_overlay_pump();
            was_shown = 0;
        }
        if (a7r3_fb_overlay_set_scaled(ox, oy, (int)g_cur_w, (int)g_cur_h, sc, g_img) == 0) {
            g_shown = 1;
            g_shown_x = ox;
            g_last_ms = now;
            if (!was_shown || force_redraw ||
                (unsigned)(now - a7r3_fb_last_ioctl_ms()) >= 120u)
                a7r3_fb_overlay_pump();
        }
    }
}

int a7r3_lv_wave_is_ready(void)
{
    return g_lv != NULL;
}

void a7r3_lv_wave_remove(void)
{
    lv_hide();
    if (g_mv) {
        a7r3_munmap((void *)g_mv, MV_MAP_LEN);
        g_mv = NULL;
    }
    if (g_lv) {
        a7r3_munmap((void *)g_lv, MAP_LEN);
        g_lv = NULL;
    }
}
