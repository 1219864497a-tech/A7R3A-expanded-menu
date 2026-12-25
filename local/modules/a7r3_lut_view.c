#include "a7r3_lut_view.h"
#include "a7r3_lut_view_font.h"
#include "a7r3_lut_view_zh_names_font.h"
#include "a7r3_lut.h"
#include "a7r3_menu_touch.h"
#include "a7r3_display_cal.h"
#include "a7r3_fb.h"
#include "a7r3_draw.h"
#include "a7r3_input.h"
#include "a7r3_sys.h"

/*
 * Live-view 1/4-screen opaque LUT sidebar overlay (168x416 at y=32..448).
 * Leaves 75% of live view unobstructed while exposing LUT selection, the six
 * fine-tuning parameters, and a DETAIL entry that opens a seven-row PP-Detail
 * subpage. Rendered into an offscreen RGBA4444 stage and composited onto
 * flipA/flipB/render by a7r3_fb_panel_*.
 */

#define LV_PANEL_W          168
#define LV_PANEL_H          416
#define LV_PANEL_Y          32
#define LV_SIDE_RIGHT_X     ((int)A7R3_FB_W - LV_PANEL_W)

#define LV_ROW_LUT          0
#define LV_ROW_STRENGTH     1
#define LV_ROW_CONTRAST     2
#define LV_ROW_SAT          3
#define LV_ROW_HIGHLIGHT    4
#define LV_ROW_SHADOW       5
#define LV_ROW_FADE         6
#define LV_ROW_DETAIL       7
#define LV_ROW_COUNT        8

/* Main-page geometry: the six existing rows shrink to 39px so DETAIL can sit
 * at y=345..384; the footer divider stays at y=389. */
#define LV_MAIN_PARAM_Y0    88
#define LV_MAIN_PARAM_STEP  43
#define LV_MAIN_PARAM_H     39
#define LV_MAIN_DETAIL_Y    345
#define LV_MAIN_DETAIL_H    39

/* DETAIL subpage rows (46px, 50px stride, same style as the old param rows). */
#define LV_DETAIL_PAGE_ROW_Y0    35
#define LV_DETAIL_PAGE_ROW_STEP  50
#define LV_DETAIL_PAGE_ROW_H     46
#define LV_DETAIL_ROW_LEVEL      0
#define LV_DETAIL_ROW_MODE       1
#define LV_DETAIL_ROW_VH         2
#define LV_DETAIL_ROW_BW         3
#define LV_DETAIL_ROW_LIMIT      4
#define LV_DETAIL_ROW_CRISP      5
#define LV_DETAIL_ROW_HI         6
#define LV_DETAIL_ROW_COUNT      7

/* Panel pages */
#define LV_PAGE_MAIN        0
#define LV_PAGE_DETAIL      1

#define LONG_PRESS_MS       450u
#define REP_DELAY_MS        320u
#define REP_INTERVAL_MS     90u

#define NAV_RING_SZ         16u /* power of 2 */

/* RGBA4444 sidebar palette */
#define COL_BG              A7R3_RGBA4444(1, 1, 2, 0xf)
#define COL_HDR_BG          A7R3_RGBA4444(2, 2, 3, 0xf)
#define COL_BORDER          A7R3_RGBA4444(4, 4, 5, 0xf)
#define COL_ROW_BG          A7R3_RGBA4444(2, 2, 3, 0xf)
#define COL_ROW_SEL         A7R3_RGBA4444(3, 3, 4, 0xf)
#define COL_ROW_DIS         A7R3_RGBA4444(1, 1, 2, 0xf)
#define COL_ACCENT          A7R3_RGBA4444(0xf, 0xb, 0x2, 0xf)
#define COL_ACCENT_DIM      A7R3_RGBA4444(7, 5, 1, 0xf)
#define COL_TRACK           A7R3_RGBA4444(4, 4, 5, 0xf)
#define COL_TRACK_DIS       A7R3_RGBA4444(2, 2, 3, 0xf)
#define COL_TICK            A7R3_RGBA4444(8, 8, 9, 0xf)
#define COL_TEXT            A7R3_RGBA4444(0xf, 0xf, 0xf, 0xf)
#define COL_DIM             A7R3_RGBA4444(9, 9, 0xa, 0xf)
#define COL_DIS             A7R3_RGBA4444(5, 5, 6, 0xf)
#define COL_FILL_MUTED      A7R3_RGBA4444(9, 9, 0xa, 0xf)

static int g_installed;
static int g_ready;
static volatile int g_open;

static int g_shortcut_mode = A7R3_LUTVIEW_SHORTCUT_FN; /* V1.50: default wake key */
static int g_side = A7R3_LUTVIEW_SIDE_LEFT;
static int g_s1_exit = 1;
static int g_dirty;

/* Active values */
static int g_focus;
static int g_cur_lut;
static int g_cur_str;
static int g_cur_con;
static int g_cur_sat;
static int g_cur_hi;
static int g_cur_sh;
static int g_cur_fade;
/* 1 = the selected look is monochrome: the A7R3A kernel forces saturation to 0,
 * so the SAT row is shown disabled instead of silently ignoring changes. */
static volatile int g_cur_mono;

/* LUT Detail (PP Detail group) values, UI option indices in both directions. */
static int g_cur_detail_level; /* 0..14 => -7..+7 */
static int g_cur_detail_mode;  /* 0=Auto 1=Manual */
static int g_cur_detail_vh;    /* 0..4 => -2..+2 */
static int g_cur_detail_bw;    /* 0..4 => Type1..Type5 */
static int g_cur_detail_limit; /* 0..7 */
static int g_cur_detail_crisp; /* 0..7 */
static int g_cur_detail_hi;    /* 0..4 */

/* 0 = main page, 1 = DETAIL subpage. */
static int g_page;
static int g_detail_focus;

/* Snapshot for MENU cancel-restore */
static int g_snap_lut;
static int g_snap_str;
static int g_snap_con;
static int g_snap_sat;
static int g_snap_hi;
static int g_snap_sh;
static int g_snap_fade;
static int g_snap_detail_level;
static int g_snap_detail_mode;
static int g_snap_detail_vh;
static int g_snap_detail_bw;
static int g_snap_detail_limit;
static int g_snap_detail_crisp;
static int g_snap_detail_hi;

/* Deferred launch from Tab 7 menu */
static struct a7r3_menu_exit_sm g_menu_exit;

/* Physical Fn/MENU hold state */
static volatile int g_hold_down;
static volatile int g_hold_fired;
static volatile unsigned g_hold_start_ms;
static volatile unsigned g_hold_key;
static volatile unsigned g_short_reinject_key;

/* Input SPSC nav ring & held repeat state when sidebar is open */
static volatile unsigned g_nav_ring[NAV_RING_SZ];
static volatile unsigned g_nav_head;
static volatile unsigned g_nav_tail;
static volatile int g_rep_down;
static volatile unsigned g_rep_key;
static volatile unsigned g_rep_next_ms;
static volatile int g_req_confirm_close;

static uint16_t g_stage[LV_PANEL_W * LV_PANEL_H];

static const char *const k_lvl_labels[13] = {
    "-6", "-5", "-4", "-3", "-2", "-1", "0", "+1", "+2", "+3", "+4", "+5", "+6"
};

static const char *const k_fade_labels[10] = {
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9"
};

static const char *const k_str_labels[20] = {
    "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%",
    "110%", "120%", "130%", "140%", "150%", "160%", "170%", "180%", "190%", "200%"
};

/* Precomputed pixel widths for 148px track (avoids __aeabi_uidiv). */
static const uint8_t k_str_w20[20] = {
    7u, 15u, 22u, 30u, 37u, 44u, 52u, 59u, 67u, 74u,
    81u, 89u, 96u, 104u, 111u, 118u, 126u, 133u, 141u, 148u
};

static const uint8_t k_str_w10[10] = {
    15u, 30u, 44u, 59u, 74u, 89u, 104u, 118u, 133u, 148u
};

static const uint8_t k_fade_w10[10] = {
    0u, 16u, 33u, 49u, 66u, 82u, 99u, 115u, 132u, 148u
};

/* Distances from the centre for the 13-step bipolar axes (A7R3A uses 0..12). */
static const uint8_t k_bip_off[7] = { 0u, 12u, 25u, 37u, 49u, 62u, 74u };

/* Detail subpage labels (Chinese glyphs, same 13px face as the other rows)
 * and value strings (ASCII, scale 2, same as the other rows). */
static const char *const k_detail_level_labels[15] = {
    "-7", "-6", "-5", "-4", "-3", "-2", "-1", "0",
    "+1", "+2", "+3", "+4", "+5", "+6", "+7"
};

static const char *const k_detail_mode_labels[2] = { "Auto", "Manual" };
static const char *const k_detail_vh_labels[5] = { "-2", "-1", "0", "+1", "+2" };
static const char *const k_detail_bw_labels[5] = {
    "Type1", "Type2", "Type3", "Type4", "Type5"
};
static const struct lv_glyph *const k_detail_row_glyphs[7] = {
    &LV_GLYPH_DET_LEVEL, &LV_GLYPH_DET_MODE, &LV_GLYPH_DET_VH,
    &LV_GLYPH_DET_BW, &LV_GLYPH_DET_LIMIT, &LV_GLYPH_DET_CRISP,
    &LV_GLYPH_DET_HI
};

/* Track geometry for the 15-step and 5-step bipolar Detail axes. */
static const uint8_t k_bip15_off[8] = { 0u, 11u, 21u, 32u, 42u, 53u, 63u, 74u };
static const uint8_t k_bip5_off[3] = { 0u, 37u, 74u };

/* Left-anchored track widths for 0..7, 0..4 and Auto/Manual (0..1). */
static const uint8_t k_lin8_w[8] = { 0u, 21u, 42u, 63u, 85u, 106u, 127u, 148u };
static const uint8_t k_lin5_w[5] = { 0u, 37u, 74u, 111u, 148u };
static const uint8_t k_lin2_w[2] = { 74u, 148u };

static int detail_ui_enabled(void)
{
    /* Kernel ABI gate + the default-off /tmp_bt/addon_lutdetail userland gate.
     * The detail rows stay disabled unless this returns true.
     * a7r3_lut_detail_available() also requires an installed/ready LUT. */
    return g_cur_lut > 0 && a7r3_lut_get_abi() >= 3 &&
           a7r3_lut_detail_available();
}

static char *append_str(char *dst, const char *src)
{
    while (*src)
        *dst++ = *src++;
    return dst;
}

static char *append_uint(char *dst, int val)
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

static char *append_2digits(char *dst, int val)
{
    int tens = 0;
    if (val < 0)
        val = 0;
    while (val >= 10) {
        tens++;
        val -= 10;
    }
    *dst++ = (char)('0' + tens);
    *dst++ = (char)('0' + val);
    return dst;
}

static int str_len_max(const char *s, int limit)
{
    int n = 0;
    if (!s)
        return 0;
    while (s[n] && n < limit)
        n++;
    return n;
}

static void read_current_lut_state(void)
{
    g_cur_lut  = a7r3_lut_get_selected();
    g_cur_str  = a7r3_lut_get_strength();
    g_cur_con  = a7r3_lut_get_contrast();
    g_cur_sat  = a7r3_lut_get_sat();
    g_cur_hi   = a7r3_lut_get_highlights();
    g_cur_sh   = a7r3_lut_get_shadows();
    g_cur_fade = a7r3_lut_get_fade();
    g_cur_mono = (g_cur_lut > 0) ? a7r3_lut_is_mono(g_cur_lut) : 0;
    g_cur_detail_level = a7r3_lut_detail_get_level();
    g_cur_detail_mode  = a7r3_lut_detail_get_mode();
    g_cur_detail_vh    = a7r3_lut_detail_get_vh();
    g_cur_detail_bw    = a7r3_lut_detail_get_bw();
    g_cur_detail_limit = a7r3_lut_detail_get_limit();
    g_cur_detail_crisp = a7r3_lut_detail_get_crisp();
    g_cur_detail_hi    = a7r3_lut_detail_get_hi();
}

static void save_lut_snapshot(void)
{
    read_current_lut_state();
    g_snap_lut  = g_cur_lut;
    g_snap_str  = g_cur_str;
    g_snap_con  = g_cur_con;
    g_snap_sat  = g_cur_sat;
    g_snap_hi   = g_cur_hi;
    g_snap_sh   = g_cur_sh;
    g_snap_fade = g_cur_fade;
    g_snap_detail_level = g_cur_detail_level;
    g_snap_detail_mode  = g_cur_detail_mode;
    g_snap_detail_vh    = g_cur_detail_vh;
    g_snap_detail_bw    = g_cur_detail_bw;
    g_snap_detail_limit = g_cur_detail_limit;
    g_snap_detail_crisp = g_cur_detail_crisp;
    g_snap_detail_hi    = g_cur_detail_hi;
}

static void restore_lut_snapshot(void)
{
    a7r3_lut_select(g_snap_lut);
    a7r3_lut_set_strength(g_snap_str);
    a7r3_lut_set_contrast(g_snap_con);
    a7r3_lut_set_sat(g_snap_sat);
    a7r3_lut_set_highlights(g_snap_hi);
    a7r3_lut_set_shadows(g_snap_sh);
    a7r3_lut_set_fade(g_snap_fade);
    a7r3_lut_detail_set_level(g_snap_detail_level);
    a7r3_lut_detail_set_mode(g_snap_detail_mode);
    a7r3_lut_detail_set_vh(g_snap_detail_vh);
    a7r3_lut_detail_set_bw(g_snap_detail_bw);
    a7r3_lut_detail_set_limit(g_snap_detail_limit);
    a7r3_lut_detail_set_crisp(g_snap_detail_crisp);
    a7r3_lut_detail_set_hi(g_snap_detail_hi);
    read_current_lut_state();
}

static void draw_glyph(int x, int y, const struct lv_glyph *g, uint16_t color)
{
    a7r3_draw_alpha4_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                       x, y, (int)g->w, (int)g->h, g->alpha4, color);
}

static void draw_text_ascii(int x, int y, const char *s, uint16_t color, int scale)
{
    a7r3_draw_text_ascii_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                           x, y, s, color, scale);
}

/* Decode one UTF-8 codepoint from the generated pure-Chinese name text.
 * Returns the byte count, or 0 for an invalid/truncated sequence. */
static int zh_name_utf8(const unsigned char *p, uint32_t *out)
{
    unsigned c = p[0];
    uint32_t cp;

    if (c < 0x80u) {
        *out = c;
        return 1;
    }
    if (c >= 0xc2u && c <= 0xdfu && p[1] && (p[1] & 0xc0u) == 0x80u) {
        *out = ((uint32_t)(c & 0x1fu) << 6) | (uint32_t)(p[1] & 0x3fu);
        return 2;
    }
    if (c >= 0xe0u && c <= 0xefu && p[1] && p[2] &&
        (p[1] & 0xc0u) == 0x80u && (p[2] & 0xc0u) == 0x80u) {
        cp = ((uint32_t)(c & 0x0fu) << 12) |
             ((uint32_t)(p[1] & 0x3fu) << 6) | (uint32_t)(p[2] & 0x3fu);
        if (cp >= 0x800u && (cp < 0xd800u || cp > 0xdfffu)) {
            *out = cp;
            return 3;
        }
    }
    return 0;
}

static const struct lv_zh_name_glyph *zh_name_find_glyph(uint32_t cp)
{
    int lo = 0;
    int hi = (int)(sizeof(g_lv_zh_name_glyphs) / sizeof(g_lv_zh_name_glyphs[0])) - 1;

    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint32_t v = g_lv_zh_name_glyphs[mid].codepoint;
        if (v == cp)
            return &g_lv_zh_name_glyphs[mid];
        if (v < cp)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return NULL;
}

/* Draw a generated pure-Chinese look name.  Validate the whole string first
 * so an unknown name never leaves a half-drawn row; caller then falls back
 * to the original ASCII renderer.  Return 0 when fully drawn. */
static int draw_text_zh_name(int x, int y, const char *s, uint16_t color)
{
    const unsigned char *p = (const unsigned char *)s;
    uint32_t cp;
    int n;

    while (*p) {
        n = zh_name_utf8(p, &cp);
        if (n == 0 || !zh_name_find_glyph(cp))
            return -1;
        p += n;
    }
    p = (const unsigned char *)s;
    while (*p) {
        const struct lv_zh_name_glyph *entry;
        n = zh_name_utf8(p, &cp);
        entry = zh_name_find_glyph(cp);
        draw_glyph(x, y, entry->glyph, color);
        x += (int)entry->glyph->w;
        p += n;
    }
    return 0;
}

static int str_is_ascii_only(const char *s)
{
    while (*s) {
        if ((unsigned char)*s >= 0x80u)
            return 0;
        s++;
    }
    return 1;
}

static void draw_right_ascii(int right_x, int y, const char *s, uint16_t color, int scale)
{
    int len = str_len_max(s, 32);
    int px_w = (len > 0) ? (len * 6 * scale - scale) : 0;
    draw_text_ascii(right_x - px_w, y, s, color, scale);
}

static void draw_center_ascii(int y, const char *s, uint16_t color, int scale)
{
    int len = str_len_max(s, 32);
    int px_w = (len > 0) ? (len * 6 * scale - scale) : 0;
    draw_text_ascii((LV_PANEL_W - px_w) >> 1, y, s, color, scale);
}

static void render_header(void)
{
    int total = a7r3_lut_count();
    int max_idx = (total > 1) ? (total - 1) : 0;
    char badge[12];
    char *p = badge;

    a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                          0, 0, LV_PANEL_W, 30, COL_HDR_BG);
    a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                          0, 30, LV_PANEL_W, 1, COL_BORDER);

    draw_glyph(10, 5, &LV_GLYPH_TITLE, COL_TEXT);

    if (g_page == LV_PAGE_DETAIL) {
        draw_glyph(LV_PANEL_W - 10 - (int)LV_GLYPH_LUT_DETAIL.w, 7,
                   &LV_GLYPH_LUT_DETAIL, COL_ACCENT);
    } else if (g_cur_lut <= 0 || max_idx <= 0) {
        p = append_str(p, "OFF");
        *p = '\0';
        draw_right_ascii(LV_PANEL_W - 10, 11, badge, COL_DIM, 1);
    } else {
        p = append_2digits(p, g_cur_lut);
        *p++ = '/';
        p = append_2digits(p, max_idx);
        *p = '\0';
        draw_right_ascii(LV_PANEL_W - 10, 11, badge, COL_ACCENT, 1);
    }
}

static void render_lut_row(void)
{
    const int rx = 6;
    const int ry = 35;
    const int rw = LV_PANEL_W - 12; /* 156 */
    const int rh = 48;
    int sel = (g_focus == LV_ROW_LUT);
    int total = a7r3_lut_count();
    int max_idx = (total > 1) ? (total - 1) : 0;
    uint16_t bg = sel ? COL_ROW_SEL : COL_ROW_BG;
    uint16_t label_col = sel ? COL_ACCENT : COL_TEXT;
    char idx_buf[16];
    char *p = idx_buf;

    a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                          rx, ry, rw, rh, bg);
    if (sel) {
        a7r3_draw_stroke_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                rx, ry, rw, rh, 1, COL_ACCENT);
        a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                              rx, ry, 3, rh, COL_ACCENT);
    } else {
        a7r3_draw_stroke_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                rx, ry, rw, rh, 1, COL_BORDER);
    }

    draw_glyph(rx + 6, ry + 5, &LV_GLYPH_LUT, label_col);

    *p++ = '<';
    *p++ = ' ';
    if (g_cur_lut <= 0) {
        p = append_str(p, "OFF");
    } else {
        p = append_uint(p, g_cur_lut);
        *p++ = '/';
        p = append_uint(p, max_idx);
    }
    *p++ = ' ';
    *p++ = '>';
    *p = '\0';
    draw_right_ascii(rx + rw - 6, ry + 10, idx_buf, sel ? COL_ACCENT : COL_DIM, 1);

    if (g_cur_lut <= 0) {
        draw_glyph(rx + 6, ry + 26, &LV_GLYPH_LUT_OFF, sel ? COL_TEXT : COL_DIM);
    } else {
        const char *name = a7r3_lut_get_name(g_cur_lut);
        int drew_zh = 0;
        if (a7r3_lut_get_name_lang() == A7R3_LUT_NAME_LANG_PURE_ZH) {
            const char *zh_name = a7r3_lut_get_menu_name(g_cur_lut);
            if (zh_name && zh_name[0] && !str_is_ascii_only(zh_name) &&
                draw_text_zh_name(rx + 6, ry + 27, zh_name, COL_TEXT) == 0)
                drew_zh = 1;
        }
        if (!drew_zh) {
            int len = str_len_max(name, 28);
            if (!name || len == 0)
                name = "LUT";
            if (len <= 12) {
                draw_text_ascii(rx + 6, ry + 27, name, COL_TEXT, 2);
            } else {
                char clipped[25];
                int i;
                for (i = 0; i < 24 && name[i]; i++)
                    clipped[i] = name[i];
                clipped[i] = '\0';
                draw_text_ascii(rx + 6, ry + 31, clipped, COL_TEXT, 1);
            }
        }
    }
}

static void render_param_row(int row_idx, int ry, const struct lv_glyph *label,
                             const char *val_str, int val, int abi, int mode)
{
    /* mode: 0 = strength, 1 = bipolar (0..6, center=3), 2 = fade (0..9) */
    const int rx = 6;
    const int rw = LV_PANEL_W - 12; /* 156 */
    const int rh = LV_MAIN_PARAM_H;
    const int bar_x = 10;
    const int bar_w = 148;
    const int bar_y = ry + 28;
    const int bar_h = 8;
    int enabled = (g_cur_lut > 0) && !(row_idx == LV_ROW_SAT && g_cur_mono);
    int sel = (enabled && g_focus == row_idx);
    uint16_t bg = !enabled ? COL_ROW_DIS : (sel ? COL_ROW_SEL : COL_ROW_BG);
    uint16_t fg_lbl = !enabled ? COL_DIS : (sel ? COL_ACCENT : COL_TEXT);
    uint16_t fg_val = !enabled ? COL_DIS : (sel ? COL_ACCENT : COL_TEXT);
    uint16_t fill_col = !enabled ? COL_DIS : (sel ? COL_ACCENT : COL_FILL_MUTED);
    uint16_t trk_col = !enabled ? COL_TRACK_DIS : COL_TRACK;

    a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                          rx, ry, rw, rh, bg);
    if (sel) {
        a7r3_draw_stroke_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                rx, ry, rw, rh, 1, COL_ACCENT);
        a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                              rx, ry, 3, rh, COL_ACCENT);
    } else {
        a7r3_draw_stroke_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                rx, ry, rw, rh, 1, COL_BORDER);
    }

    draw_glyph(10, ry + 5, label, fg_lbl);
    draw_right_ascii(LV_PANEL_W - 10, ry + 6, val_str, fg_val, 2);

    a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                          bar_x, bar_y, bar_w, bar_h, trk_col);

    if (mode == 0) {
        int fw;
        if (abi == 1) {
            if (val < 0) val = 0;
            if (val > 9) val = 9;
            fw = (int)k_str_w10[val];
        } else {
            if (val < 0) val = 0;
            if (val > 19) val = 19;
            fw = (int)k_str_w20[val];
            /* Subtle tick at 100% midpoint */
            a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                  bar_x + 74, bar_y - 2, 1, bar_h + 4,
                                  enabled ? COL_TICK : COL_DIS);
        }
        if (fw > 0)
            a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                  bar_x, bar_y, fw, bar_h, fill_col);
    } else if (mode == 1) {
        /* A7R3A: 13 steps, 0..12, centre = 6. */
        int cx = bar_x + 74;
        if (val < 0) val = 0;
        if (val > 12) val = 12;
        if (val < 6) {
            int off = (int)k_bip_off[6 - val];
            a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                  cx - off, bar_y, off, bar_h, fill_col);
        } else if (val > 6) {
            int off = (int)k_bip_off[val - 6];
            a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                  cx, bar_y, off, bar_h, fill_col);
        } else {
            a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                  cx - 2, bar_y, 4, bar_h, fill_col);
        }
        a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                              cx - 1, bar_y - 2, 2, bar_h + 4,
                              enabled ? COL_TICK : COL_DIS);
    } else {
        int fw;
        if (val < 0) val = 0;
        if (val > 9) val = 9;
        fw = (int)k_fade_w10[val];
        if (fw > 0)
            a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                  bar_x, bar_y, fw, bar_h, fill_col);
    }
}

static void clamp_detail_values(void)
{
    if (g_cur_detail_level < 0) g_cur_detail_level = 0;
    else if (g_cur_detail_level > 14) g_cur_detail_level = 14;
    if (g_cur_detail_mode < 0) g_cur_detail_mode = 0;
    else if (g_cur_detail_mode > 1) g_cur_detail_mode = 1;
    if (g_cur_detail_vh < 0) g_cur_detail_vh = 0;
    else if (g_cur_detail_vh > 4) g_cur_detail_vh = 4;
    if (g_cur_detail_bw < 0) g_cur_detail_bw = 0;
    else if (g_cur_detail_bw > 4) g_cur_detail_bw = 4;
    if (g_cur_detail_limit < 0) g_cur_detail_limit = 0;
    else if (g_cur_detail_limit > 7) g_cur_detail_limit = 7;
    if (g_cur_detail_crisp < 0) g_cur_detail_crisp = 0;
    else if (g_cur_detail_crisp > 7) g_cur_detail_crisp = 7;
    if (g_cur_detail_hi < 0) g_cur_detail_hi = 0;
    else if (g_cur_detail_hi > 4) g_cur_detail_hi = 4;
}

/* Bipolar track: centre tick + fill from the centre for 15-step (LEVEL) and
 * 5-step (V/H BAL, B/W BAL) Detail axes. `offsets` has max_steps+1 entries. */
static void draw_detail_bipolar_track(int bar_y, int val, int center, int max_steps,
                                      const uint8_t *offsets, int enabled,
                                      uint16_t fill_col)
{
    const int bar_x = 10;
    const int bar_w = 148;
    const int bar_h = 8;
    int cx = bar_x + (bar_w >> 1);

    a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                          bar_x, bar_y, bar_w, bar_h,
                          enabled ? COL_TRACK : COL_TRACK_DIS);
    if (enabled) {
        if (val < 0)
            val = 0;
        if (val > center + max_steps)
            val = center + max_steps;
        if (val < center) {
            int off = (int)offsets[center - val];
            a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                  cx - off, bar_y, off, bar_h, fill_col);
        } else if (val > center) {
            int off = (int)offsets[val - center];
            a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                  cx, bar_y, off, bar_h, fill_col);
        } else {
            a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                  cx - 2, bar_y, 4, bar_h, fill_col);
        }
    }
    a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                          cx - 1, bar_y - 2, 2, bar_h + 4,
                          enabled ? COL_TICK : COL_DIS);
}

/* Left-anchored track for LIMIT/CRISPENING/HI DETAIL and Auto/Manual. */
static void draw_detail_linear_track(int bar_y, int val, int maxv,
                                     const uint8_t *widths, int enabled,
                                     uint16_t fill_col)
{
    const int bar_x = 10;
    const int bar_w = 148;
    const int bar_h = 8;
    int fw = 0;

    a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                          bar_x, bar_y, bar_w, bar_h,
                          enabled ? COL_TRACK : COL_TRACK_DIS);
    if (enabled) {
        if (val < 0)
            val = 0;
        if (val > maxv)
            val = maxv;
        fw = (int)widths[val];
        if (fw > 0)
            a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                  bar_x, bar_y, fw, bar_h, fill_col);
    }
}

/* Main page row 7: "LUT细节" + right-aligned Level label + 15-step track. */
static void render_detail_entry_row(void)
{
    const int rx = 6;
    const int ry = LV_MAIN_DETAIL_Y;
    const int rw = LV_PANEL_W - 12;
    const int rh = LV_MAIN_DETAIL_H;
    const int bar_y = ry + 28;
    int enabled = detail_ui_enabled();
    int sel = enabled && (g_focus == LV_ROW_DETAIL);
    int lvl = g_cur_detail_level;
    uint16_t bg = !enabled ? COL_ROW_DIS : (sel ? COL_ROW_SEL : COL_ROW_BG);
    uint16_t fg = !enabled ? COL_DIS : (sel ? COL_ACCENT : COL_TEXT);
    uint16_t fill_col = !enabled ? COL_DIS : (sel ? COL_ACCENT : COL_FILL_MUTED);

    if (lvl < 0)
        lvl = 0;
    else if (lvl > 14)
        lvl = 14;

    a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                          rx, ry, rw, rh, bg);
    if (sel) {
        a7r3_draw_stroke_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                rx, ry, rw, rh, 1, COL_ACCENT);
        a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                              rx, ry, 3, rh, COL_ACCENT);
    } else {
        a7r3_draw_stroke_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                rx, ry, rw, rh, 1, COL_BORDER);
    }

    draw_glyph(10, ry + 5, &LV_GLYPH_LUT_DETAIL, fg);
    draw_text_ascii(10 + (int)LV_GLYPH_LUT_DETAIL.w + 4, ry + 6, ">", fg, 2);
    draw_right_ascii(LV_PANEL_W - 10, ry + 6, k_detail_level_labels[lvl], fg, 2);
    draw_detail_bipolar_track(bar_y, lvl, 7, 7, k_bip15_off, enabled, fill_col);
}

/* LUT细节 subpage row: same 13px Chinese glyph labels / scale-2 values as the
 * main panel, plus a track matched to the row kind. Row 0 also appears on the
 * main page. */
static void render_detail_param_row(int row, int ry)
{
    const int rx = 6;
    const int rw = LV_PANEL_W - 12;
    const int rh = LV_DETAIL_PAGE_ROW_H;
    const int bar_y = ry + 30;
    int enabled = detail_ui_enabled();
    int sel = enabled && (g_detail_focus == row);
    uint16_t bg = !enabled ? COL_ROW_DIS : (sel ? COL_ROW_SEL : COL_ROW_BG);
    uint16_t fg = !enabled ? COL_DIS : (sel ? COL_ACCENT : COL_TEXT);
    uint16_t fill_col = !enabled ? COL_DIS : (sel ? COL_ACCENT : COL_FILL_MUTED);
    const struct lv_glyph *label = k_detail_row_glyphs[row];
    const char *val_str = "";
    int val = 0;
    int maxv = 0;
    int track = 0; /* 1 = 15-step bipolar, 2 = 5-step bipolar, 3 = linear */

    switch (row) {
    case LV_DETAIL_ROW_LEVEL:
        val_str = k_detail_level_labels[g_cur_detail_level];
        val = g_cur_detail_level;
        maxv = 14;
        track = 1;
        break;
    case LV_DETAIL_ROW_MODE:
        val_str = k_detail_mode_labels[g_cur_detail_mode];
        val = g_cur_detail_mode;
        maxv = 1;
        track = 3;
        break;
    case LV_DETAIL_ROW_VH:
        val_str = k_detail_vh_labels[g_cur_detail_vh];
        val = g_cur_detail_vh;
        maxv = 4;
        track = 2;
        break;
    case LV_DETAIL_ROW_BW:
        val_str = k_detail_bw_labels[g_cur_detail_bw];
        val = g_cur_detail_bw;
        maxv = 4;
        track = 2;
        break;
    case LV_DETAIL_ROW_LIMIT:
        val_str = k_fade_labels[g_cur_detail_limit];
        val = g_cur_detail_limit;
        maxv = 7;
        track = 3;
        break;
    case LV_DETAIL_ROW_CRISP:
        val_str = k_fade_labels[g_cur_detail_crisp];
        val = g_cur_detail_crisp;
        maxv = 7;
        track = 3;
        break;
    case LV_DETAIL_ROW_HI:
        val_str = k_fade_labels[g_cur_detail_hi];
        val = g_cur_detail_hi;
        maxv = 4;
        track = 3;
        break;
    default:
        break;
    }

    a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                          rx, ry, rw, rh, bg);
    if (sel) {
        a7r3_draw_stroke_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                rx, ry, rw, rh, 1, COL_ACCENT);
        a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                              rx, ry, 3, rh, COL_ACCENT);
    } else {
        a7r3_draw_stroke_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                                rx, ry, rw, rh, 1, COL_BORDER);
    }

    draw_glyph(10, ry + 5, label, fg);
    draw_right_ascii(LV_PANEL_W - 10, ry + 6, val_str, fg, 2);

    if (track == 1) {
        draw_detail_bipolar_track(bar_y, val, 7, 7, k_bip15_off, enabled, fill_col);
    } else if (track == 2) {
        draw_detail_bipolar_track(bar_y, val, 2, 2, k_bip5_off, enabled, fill_col);
    } else {
        if (row == LV_DETAIL_ROW_MODE)
            draw_detail_linear_track(bar_y, val, maxv, k_lin2_w, enabled, fill_col);
        else if (row == LV_DETAIL_ROW_HI)
            draw_detail_linear_track(bar_y, val, maxv, k_lin5_w, enabled, fill_col);
        else
            draw_detail_linear_track(bar_y, val, maxv, k_lin8_w, enabled, fill_col);
    }
}

static void render_and_present(void)
{
    int abi = a7r3_lut_get_abi();
    int str_idx = g_cur_str;
    int con_idx = g_cur_con;
    int sat_idx = g_cur_sat;
    int hi_idx  = g_cur_hi;
    int sh_idx  = g_cur_sh;
    int fad_idx = g_cur_fade;
    int px_x;

    if (str_idx < 0) str_idx = 0;
    if (abi == 1 && str_idx > 9) str_idx = 9;
    if (str_idx > 19) str_idx = 19;
    if (con_idx < 0) con_idx = 0;
    if (con_idx > 12) con_idx = 12;
    if (sat_idx < 0) sat_idx = 0;
    if (sat_idx > 12) sat_idx = 12;
    if (hi_idx < 0) hi_idx = 0;
    if (hi_idx > 12) hi_idx = 12;
    if (sh_idx < 0) sh_idx = 0;
    if (sh_idx > 12) sh_idx = 12;
    if (fad_idx < 0) fad_idx = 0;
    if (fad_idx > 9) fad_idx = 9;
    clamp_detail_values();

    if (g_cur_lut <= 0)
        g_focus = LV_ROW_LUT;
    if (!detail_ui_enabled() && g_focus == LV_ROW_DETAIL)
        g_focus = LV_ROW_LUT;

    a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                          0, 0, LV_PANEL_W, LV_PANEL_H, COL_BG);

    render_header();

    if (g_page == LV_PAGE_DETAIL) {
        int i;
        for (i = 0; i < LV_DETAIL_ROW_COUNT; i++)
            render_detail_param_row(i, LV_DETAIL_PAGE_ROW_Y0 +
                                        i * LV_DETAIL_PAGE_ROW_STEP);
    } else {
        render_lut_row();

        render_param_row(LV_ROW_STRENGTH,  LV_MAIN_PARAM_Y0,
                         &LV_GLYPH_STRENGTH,  k_str_labels[str_idx],  str_idx, abi, 0);
        render_param_row(LV_ROW_CONTRAST,  LV_MAIN_PARAM_Y0 + LV_MAIN_PARAM_STEP,
                         &LV_GLYPH_CONTRAST,  k_lvl_labels[con_idx],  con_idx, abi, 1);
        render_param_row(LV_ROW_SAT,       LV_MAIN_PARAM_Y0 + 2 * LV_MAIN_PARAM_STEP,
                         &LV_GLYPH_SAT,       g_cur_mono ? "MONO" : k_lvl_labels[sat_idx],
                         sat_idx, abi, 1);
        render_param_row(LV_ROW_HIGHLIGHT, LV_MAIN_PARAM_Y0 + 3 * LV_MAIN_PARAM_STEP,
                         &LV_GLYPH_HIGHLIGHT, k_lvl_labels[hi_idx],   hi_idx,  abi, 1);
        render_param_row(LV_ROW_SHADOW,    LV_MAIN_PARAM_Y0 + 4 * LV_MAIN_PARAM_STEP,
                         &LV_GLYPH_SHADOW,    k_lvl_labels[sh_idx],   sh_idx,  abi, 1);
        render_param_row(LV_ROW_FADE,      LV_MAIN_PARAM_Y0 + 5 * LV_MAIN_PARAM_STEP,
                         &LV_GLYPH_FADE,      k_fade_labels[fad_idx], fad_idx, abi, 2);

        render_detail_entry_row();
    }

    /* Footer hint */
    a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                          0, 389, LV_PANEL_W, 1, COL_BORDER);
    if (g_page == LV_PAGE_DETAIL) {
        draw_glyph((LV_PANEL_W - (int)LV_GLYPH_DET_HINT.w) >> 1, 395,
                   &LV_GLYPH_DET_HINT, COL_DIM);
    } else {
        draw_glyph((LV_PANEL_W - (int)LV_GLYPH_HINT.w) >> 1, 395, &LV_GLYPH_HINT, COL_DIM);
    }

    /* Outer border & live-view side gold accent edge */
    a7r3_draw_stroke_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                            0, 0, LV_PANEL_W, LV_PANEL_H, 1, COL_BORDER);
    if (g_side == A7R3_LUTVIEW_SIDE_RIGHT) {
        a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                              0, 0, 2, LV_PANEL_H, COL_ACCENT_DIM);
        px_x = LV_SIDE_RIGHT_X;
    } else {
        a7r3_draw_fill_rect_s(g_stage, LV_PANEL_W, LV_PANEL_W, LV_PANEL_H,
                              LV_PANEL_W - 2, 0, 2, LV_PANEL_H, COL_ACCENT_DIM);
        px_x = 0;
    }

    a7r3_fb_panel_set(px_x, LV_PANEL_Y, LV_PANEL_W, LV_PANEL_H, g_stage);
}

static void open_panel(void)
{
    if (!g_ready || g_open || !a7r3_lut_is_ready() || a7r3_display_cal_is_view_open())
        return;

    save_lut_snapshot();
    g_focus = LV_ROW_LUT;
    g_page = LV_PAGE_MAIN;
    g_detail_focus = LV_DETAIL_ROW_LEVEL;
    g_nav_head = g_nav_tail;
    g_rep_down = 0;
    g_rep_key = 0u;
    g_rep_next_ms = 0u;
    g_req_confirm_close = 0;
    g_dirty = 0;
    g_open = 1;
    a7r3_dsb();

    render_and_present();
    a7r3_log_hex("SDK_LUTVIEW_OPEN=", (unsigned long)g_cur_lut);
}

static void close_panel(int commit)
{
    if (!g_open)
        return;

    if (!commit) {
        restore_lut_snapshot();
        a7r3_log_hex("SDK_LUTVIEW_CANCEL=", (unsigned long)g_snap_lut);
    } else {
        a7r3_log_hex("SDK_LUTVIEW_OK=", (unsigned long)g_cur_lut);
    }

    g_open = 0;
    g_page = LV_PAGE_MAIN;
    g_detail_focus = LV_DETAIL_ROW_LEVEL;
    g_rep_down = 0;
    g_rep_key = 0u;
    g_rep_next_ms = 0u;
    g_req_confirm_close = 0;
    g_dirty = 0;
    g_nav_head = g_nav_tail;
    a7r3_dsb();

    a7r3_fb_panel_hide();
}

static void adjust_focused(int delta)
{
    int total, abi, max_str, nv;

    switch (g_focus) {
    case LV_ROW_LUT:
        total = a7r3_lut_count();
        if (total <= 1)
            return;
        nv = g_cur_lut + delta;
        if (nv < 0)
            nv = total - 1;
        else if (nv >= total)
            nv = 0;
        a7r3_lut_select(nv);
        read_current_lut_state();
        g_dirty = 1;
        break;

    case LV_ROW_STRENGTH:
        if (g_cur_lut <= 0)
            return;
        abi = a7r3_lut_get_abi();
        max_str = (abi == 1) ? 9 : 19;
        nv = g_cur_str + delta;
        if (nv < 0) nv = 0;
        if (nv > max_str) nv = max_str;
        if (nv != g_cur_str) {
            a7r3_lut_set_strength(nv);
            g_cur_str = a7r3_lut_get_strength();
            g_dirty = 1;
        }
        break;

    case LV_ROW_CONTRAST:
        if (g_cur_lut <= 0)
            return;
        nv = g_cur_con + delta;
        if (nv < 0) nv = 0;
        if (nv > 12) nv = 12;
        if (nv != g_cur_con) {
            a7r3_lut_set_contrast(nv);
            g_cur_con = a7r3_lut_get_contrast();
            g_dirty = 1;
        }
        break;

    case LV_ROW_SAT:
        if (g_cur_lut <= 0 || g_cur_mono)
            return;
        nv = g_cur_sat + delta;
        if (nv < 0) nv = 0;
        if (nv > 12) nv = 12;
        if (nv != g_cur_sat) {
            a7r3_lut_set_sat(nv);
            g_cur_sat = a7r3_lut_get_sat();
            g_dirty = 1;
        }
        break;

    case LV_ROW_HIGHLIGHT:
        if (g_cur_lut <= 0)
            return;
        nv = g_cur_hi + delta;
        if (nv < 0) nv = 0;
        if (nv > 12) nv = 12;
        if (nv != g_cur_hi) {
            a7r3_lut_set_highlights(nv);
            g_cur_hi = a7r3_lut_get_highlights();
            g_dirty = 1;
        }
        break;

    case LV_ROW_SHADOW:
        if (g_cur_lut <= 0)
            return;
        nv = g_cur_sh + delta;
        if (nv < 0) nv = 0;
        if (nv > 12) nv = 12;
        if (nv != g_cur_sh) {
            a7r3_lut_set_shadows(nv);
            g_cur_sh = a7r3_lut_get_shadows();
            g_dirty = 1;
        }
        break;

    case LV_ROW_FADE:
        if (g_cur_lut <= 0)
            return;
        nv = g_cur_fade + delta;
        if (nv < 0) nv = 0;
        if (nv > 9) nv = 9;
        if (nv != g_cur_fade) {
            a7r3_lut_set_fade(nv);
            g_cur_fade = a7r3_lut_get_fade();
            g_dirty = 1;
        }
        break;

    case LV_ROW_DETAIL:
        if (!detail_ui_enabled())
            return;
        nv = g_cur_detail_level + delta;
        if (nv < 0) nv = 0;
        if (nv > 14) nv = 14;
        if (nv != g_cur_detail_level) {
            a7r3_lut_detail_set_level(nv);
            g_cur_detail_level = a7r3_lut_detail_get_level();
            g_dirty = 1;
        }
        break;

    default:
        break;
    }
}

static void clear_repeat_state(void)
{
    g_rep_down = 0;
    g_rep_key = 0u;
    g_rep_next_ms = 0u;
    a7r3_dsb();
}

static void open_detail_page(void)
{
    if (!detail_ui_enabled())
        return;
    g_page = LV_PAGE_DETAIL;
    g_detail_focus = LV_DETAIL_ROW_LEVEL;
    clear_repeat_state();
    g_dirty = 1;
}

static void detail_back_to_main(void)
{
    g_page = LV_PAGE_MAIN;
    g_focus = LV_ROW_DETAIL;
    g_detail_focus = LV_DETAIL_ROW_LEVEL;
    clear_repeat_state();
    g_dirty = 1;
}

static void adjust_detail_focused(int delta)
{
    int nv;

    if (!detail_ui_enabled())
        return;

    switch (g_detail_focus) {
    case LV_DETAIL_ROW_LEVEL:
        nv = g_cur_detail_level + delta;
        if (nv < 0) nv = 0;
        if (nv > 14) nv = 14;
        if (nv != g_cur_detail_level) {
            a7r3_lut_detail_set_level(nv);
            g_cur_detail_level = a7r3_lut_detail_get_level();
            g_dirty = 1;
        }
        break;

    case LV_DETAIL_ROW_MODE:
        nv = g_cur_detail_mode + delta;
        if (nv < 0) nv = 0;
        if (nv > 1) nv = 1;
        if (nv != g_cur_detail_mode) {
            a7r3_lut_detail_set_mode(nv);
            g_cur_detail_mode = a7r3_lut_detail_get_mode();
            g_dirty = 1;
        }
        break;

    case LV_DETAIL_ROW_VH:
        nv = g_cur_detail_vh + delta;
        if (nv < 0) nv = 0;
        if (nv > 4) nv = 4;
        if (nv != g_cur_detail_vh) {
            a7r3_lut_detail_set_vh(nv);
            g_cur_detail_vh = a7r3_lut_detail_get_vh();
            g_dirty = 1;
        }
        break;

    case LV_DETAIL_ROW_BW:
        nv = g_cur_detail_bw + delta;
        if (nv < 0) nv = 0;
        if (nv > 4) nv = 4;
        if (nv != g_cur_detail_bw) {
            a7r3_lut_detail_set_bw(nv);
            g_cur_detail_bw = a7r3_lut_detail_get_bw();
            g_dirty = 1;
        }
        break;

    case LV_DETAIL_ROW_LIMIT:
        nv = g_cur_detail_limit + delta;
        if (nv < 0) nv = 0;
        if (nv > 7) nv = 7;
        if (nv != g_cur_detail_limit) {
            a7r3_lut_detail_set_limit(nv);
            g_cur_detail_limit = a7r3_lut_detail_get_limit();
            g_dirty = 1;
        }
        break;

    case LV_DETAIL_ROW_CRISP:
        nv = g_cur_detail_crisp + delta;
        if (nv < 0) nv = 0;
        if (nv > 7) nv = 7;
        if (nv != g_cur_detail_crisp) {
            a7r3_lut_detail_set_crisp(nv);
            g_cur_detail_crisp = a7r3_lut_detail_get_crisp();
            g_dirty = 1;
        }
        break;

    case LV_DETAIL_ROW_HI:
        nv = g_cur_detail_hi + delta;
        if (nv < 0) nv = 0;
        if (nv > 4) nv = 4;
        if (nv != g_cur_detail_hi) {
            a7r3_lut_detail_set_hi(nv);
            g_cur_detail_hi = a7r3_lut_detail_get_hi();
            g_dirty = 1;
        }
        break;

    default:
        break;
    }
}

static void handle_nav_key(unsigned code)
{
    if (!g_open)
        return;

    if (g_page == LV_PAGE_DETAIL && !detail_ui_enabled()) {
        g_page = LV_PAGE_MAIN;
        g_focus = LV_ROW_LUT;
        g_dirty = 1;
        return;
    }

    if (g_page == LV_PAGE_DETAIL) {
        switch (code) {
        case A7R3_KEY_UP:
            if (g_cur_lut > 0) {
                g_detail_focus = (g_detail_focus <= 0)
                                     ? (LV_DETAIL_ROW_COUNT - 1)
                                     : (g_detail_focus - 1);
                g_dirty = 1;
            }
            break;

        case A7R3_KEY_DOWN:
            if (g_cur_lut > 0) {
                g_detail_focus = (g_detail_focus + 1 >= LV_DETAIL_ROW_COUNT)
                                     ? 0
                                     : (g_detail_focus + 1);
                g_dirty = 1;
            }
            break;

        case A7R3_KEY_LEFT:
            adjust_detail_focused(-1);
            break;

        case A7R3_KEY_RIGHT:
            adjust_detail_focused(1);
            break;

        case A7R3_KEY_ENTER:
            close_panel(1);
            break;

        case A7R3_KEY_MENU:
            detail_back_to_main();
            break;

        default:
            break;
        }
        return;
    }

    switch (code) {
    case A7R3_KEY_UP:
        if (g_cur_lut > 0) {
            g_focus = (g_focus <= 0)
                          ? (detail_ui_enabled() ? (LV_ROW_COUNT - 1) : (LV_ROW_COUNT - 2))
                          : (g_focus - 1);
            g_dirty = 1;
        }
        break;

    case A7R3_KEY_DOWN:
        if (g_cur_lut > 0) {
            g_focus = (g_focus + 1 >= LV_ROW_COUNT) ? 0 : (g_focus + 1);
            if (g_focus == LV_ROW_DETAIL && !detail_ui_enabled())
                g_focus = 0;
            g_dirty = 1;
        }
        break;

    case A7R3_KEY_LEFT:
        adjust_focused(-1);
        break;

    case A7R3_KEY_RIGHT:
        adjust_focused(1);
        break;

    case A7R3_KEY_ENTER:
        if (g_focus == LV_ROW_DETAIL && detail_ui_enabled())
            open_detail_page();
        else
            close_panel(1);
        break;

    case A7R3_KEY_MENU:
        close_panel(0);
        break;

    default:
        break;
    }
}

/* =========================================================================
 * OSAL Input Callback (runs on Sony input thread; keep non-blocking!)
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

static int lutview_shortcut_cb(unsigned code, unsigned status)
{
    if (!g_ready)
        return 0;

    if (g_open) {
        /* Swallow release of the shortcut key that triggered open */
        if (g_hold_down && code == g_hold_key && status == 0u) {
            g_hold_down = 0;
            g_hold_fired = 0;
            a7r3_dsb();
            return 1;
        }

        if (code == A7R3_KEY_S1 || code == A7R3_KEY_REMOTE_S1) {
            if (status == 1u && g_s1_exit) {
                g_req_confirm_close = 1;
                a7r3_dsb();
            }
            return 0; /* always pass shutter half-press through to Sony */
        }

        if (code == A7R3_KEY_UP || code == A7R3_KEY_DOWN ||
            code == A7R3_KEY_LEFT || code == A7R3_KEY_RIGHT ||
            code == A7R3_KEY_ENTER || code == A7R3_KEY_MENU) {
            if (status == 1u) {
                push_nav_key(code);
                if (code != A7R3_KEY_ENTER && code != A7R3_KEY_MENU) {
                    unsigned now = a7r3_now_ms();
                    g_rep_key = code;
                    g_rep_next_ms = now + REP_DELAY_MS;
                    a7r3_dsb();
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
        return 0;
    }

    if (!a7r3_lut_is_ready() || a7r3_display_cal_is_view_open() || a7r3_menu_touch_menu_open())
        return 0;

    if (!a7r3_input_match_shortcut(g_shortcut_mode, code))
        return 0;

    if (status == 1u) {
        if (!g_hold_down) {
            g_hold_start_ms = a7r3_now_ms();
            g_hold_fired = 0;
            g_hold_key = code;
            a7r3_dsb();
            g_hold_down = 1;
            a7r3_dsb();
        }
        return 1;
    }

    if (status == 0u && g_hold_down && code == g_hold_key) {
        g_hold_down = 0;
        a7r3_dsb();
        if (!g_hold_fired) {
            g_short_reinject_key = g_hold_key;
            a7r3_dsb();
        }
        return 1;
    }

    return 0;
}

/* =========================================================================
 * Public Lifecycle & Settings API
 * ========================================================================= */

int a7r3_lut_view_install(void)
{
    if (g_installed)
        return 0;
    g_installed = 1;
    g_ready = 0;
    g_open = 0;
    g_focus = LV_ROW_LUT;
    g_page = LV_PAGE_MAIN;
    g_detail_focus = LV_DETAIL_ROW_LEVEL;
    a7r3_menu_exit_cancel(&g_menu_exit);
    g_hold_down = 0;
    g_hold_fired = 0;
    g_short_reinject_key = 0u;
    g_nav_head = 0u;
    g_nav_tail = 0u;
    g_rep_down = 0;
    g_rep_key = 0u;
    g_req_confirm_close = 0;

    if (a7r3_fb_open() < 0)
        a7r3_log_str("SDK_LUTVIEW_FB_WARN=1\n");
    {
        int ioctl_rc = a7r3_fb_install_ioctl_hook();
        a7r3_log_hex("SDK_LUTVIEW_IOCTL=",
                     (ioctl_rc >= 0) ? 1UL : (unsigned long)(-ioctl_rc));
        if (ioctl_rc < 0) {
            a7r3_log_str("SDK_LUTVIEW_READY=0 (ioctl)\n");
            return -1;
        }
    }

    a7r3_input_set_shortcut_cb(lutview_shortcut_cb);
    g_ready = 1;
    a7r3_log_hex("SDK_LUTVIEW_READY=", 1UL);
    return 0;
}

void a7r3_lut_view_remove(void)
{
    if (!g_installed)
        return;

    a7r3_input_set_shortcut_cb(NULL);
    g_shortcut_mode = A7R3_LUTVIEW_SHORTCUT_OFF;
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
    g_req_confirm_close = 0;
    g_focus = LV_ROW_LUT;
    g_page = LV_PAGE_MAIN;
    g_detail_focus = LV_DETAIL_ROW_LEVEL;
    a7r3_dsb();
    g_installed = 0;
    a7r3_log_str("SDK_LUTVIEW_REMOVED=1\n");
}

int a7r3_lut_view_is_ready(void)
{
    return g_ready;
}

int a7r3_lut_view_is_open(void)
{
    return g_open;
}

void a7r3_lut_view_request_open_from_menu(void)
{
    if (!g_ready || !a7r3_lut_is_ready() || g_open || a7r3_display_cal_is_view_open())
        return;
    a7r3_menu_exit_begin(&g_menu_exit);
}

int a7r3_lut_view_get_shortcut(void)
{
    return g_shortcut_mode;
}

void a7r3_lut_view_set_shortcut(int mode)
{
    if (mode < 0 || mode >= A7R3_LUTVIEW_SHORTCUT_COUNT)
        mode = A7R3_LUTVIEW_SHORTCUT_OFF;
    g_shortcut_mode = mode;
    g_hold_down = 0;
    g_hold_fired = 0;
    a7r3_dsb();
    a7r3_log_hex("SDK_LUTVIEW_KEY=", (unsigned long)mode);
}

int a7r3_lut_view_get_side(void)
{
    return g_side;
}

void a7r3_lut_view_set_side(int side)
{
    if (side < 0 || side >= A7R3_LUTVIEW_SIDE_COUNT)
        side = A7R3_LUTVIEW_SIDE_LEFT;
    g_side = side;
    if (g_open)
        g_dirty = 1;
    a7r3_dsb();
    a7r3_log_hex("SDK_LUTVIEW_SIDE=", (unsigned long)side);
}

int a7r3_lut_view_get_s1_exit(void)
{
    return g_s1_exit;
}

void a7r3_lut_view_set_s1_exit(int enable)
{
    g_s1_exit = enable ? 1 : 0;
    a7r3_dsb();
    a7r3_log_hex("SDK_LUTVIEW_S1EXIT=", (unsigned long)g_s1_exit);
}

void a7r3_lut_view_reset(void)
{
    /* Default state: long-press Fn opens the sidebar. */
    a7r3_lut_view_set_shortcut(A7R3_LUTVIEW_SHORTCUT_FN);
    a7r3_lut_view_set_side(A7R3_LUTVIEW_SIDE_LEFT);
    a7r3_lut_view_set_s1_exit(1);
}

void a7r3_lut_view_tick(void)
{
    unsigned now;
    int budget = 16;

    if (!g_ready)
        return;

    now = a7r3_now_ms();

    if (g_short_reinject_key != 0u) {
        unsigned k = g_short_reinject_key;
        g_short_reinject_key = 0u;
        a7r3_dsb();
        (void)a7r3_input_send_key_click_passthrough(k, 20u);
    }

    if (!g_open && g_hold_down && !g_hold_fired &&
        (unsigned)(now - g_hold_start_ms) >= LONG_PRESS_MS) {
        g_hold_fired = 1;
        a7r3_dsb();
        open_panel();
        return;
    }

    if (a7r3_menu_exit_step(&g_menu_exit, now)) {
        open_panel();
        return;
    }

    if (!g_open)
        return;

    /* Detail gate/ABI/armed/applied loss (e.g. /tmp_bt/addon_lutdetail was
     * removed while this panel is open): do not keep showing an apparently
     * adjustable detail page.  Fall back to the main page at once and mark it
     * dirty so the next tick redraws the disabled row. */
    if (!detail_ui_enabled()) {
        if (g_page == LV_PAGE_DETAIL) {
            g_page = LV_PAGE_MAIN;
            g_detail_focus = LV_DETAIL_ROW_LEVEL;
            clear_repeat_state();
            g_dirty = 1;
        }
        if (g_focus == LV_ROW_DETAIL) {
            g_focus = LV_ROW_LUT;
            g_dirty = 1;
        }
    }

    if (g_req_confirm_close) {
        g_req_confirm_close = 0;
        a7r3_dsb();
        close_panel(1);
        return;
    }

    while (g_open && budget > 0 && g_nav_tail != g_nav_head) {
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

    if (g_open && g_dirty) {
        g_dirty = 0;
        render_and_present();
    }
}
