/* A7R3A screen-only display calibration (opt-in: /tmp_bt/addon_dcal).
 *
 * Ported from A7R3A-customized local/modules/a7r3_display_cal.c (GPL-3.0):
 * updates only the VPH CCM A and 3x33 1D LUT blocks of the active rear LCD
 * or EVF.  It does not touch Flash or Backup, and is display-response
 * calibration rather than a colorimeter measurement.
 *
 * P1-1 upgrade (V1.83 offline candidate), keeping the verified A7R3A backend:
 *   - the five legacy axes and six legacy presets are unchanged (indices,
 *     -30..+30 range, CONFIG.CFG keys and preset values all stay compatible);
 *   - four new axes: hue and per-channel R/G/B gain.  They are composed into
 *     the same A7R3A VPH CCM (Q2.9 3x3 words at 0x300) that the old code wrote;
 *     the 1D LUT blocks at 0x400 remain the legacy gamma/contrast curves;
 *   - a 1/4-screen live sidebar (168x416, left or right) ported from the R3
 *     donor UI, but driven entirely by the local worker tick:
 *       A7R3_DCAL_PARAM_* order is TEMP,TINT,SAT,CONTRAST,GAMMA,HUE,RGAIN,
 *       GGAIN,BGAIN.  Page 1 shows the legacy five, page 2 the new four.
 *       UP/DOWN move focus (wrapping across the two pages), LEFT/RIGHT adjust,
 *       ENTER confirm, MENU cancel, Fn compare stock, S1 (optional) confirm.
 *     No new thread is created: a7r3_display_cal_tick() runs the view state
 *     machine as well as the 50 ms VPH reconcile.  The input callback only
 *     enqueues keys / sets request flags (it never writes VPH itself).
 *
 * Physical display-mode detection and the VPH mapping are exactly the
 * A7R3A-verified ones from the old fork (mode_of, 0xF3445000).  The donor R3
 * device-detection addresses are NOT used.
 */
#include "a7r3_sys.h"
#include "a7r3_display_cal.h"
#include "a7r3_display_cal_data.h"
#include "a7r3_display_cal_font.h"
#include "a7r3_lut_view.h"
#include "a7r3_menu_touch.h"
#include "a7r3_fb.h"
#include "a7r3_draw.h"
#include "a7r3_input.h"

#define VPH_PA       0x00F3445000UL
#define VPH_LEN      4096u
static volatile unsigned char *g_p;
static int g_fd = -1;
static volatile int g_ready, g_enabled;
static int g_preset = A7R3_DCAL_PRESET_APPLE_P3;
static int g_params[A7R3_DCAL_PARAM_COUNT] = { 10, 3, 5, 4, 4, 0, 0, 0, 0 };
static volatile int g_mode = -1;
static volatile int g_target_valid;
static volatile int g_need_apply;
static unsigned g_target_ccm[6];
static unsigned g_target_lut[2][51];
static unsigned g_last_tick;
static const unsigned g_stock_ccm[6] = {
    0x02000000u, 0u, 0x02000000u, 0u, 0x200u, 1u
};
static volatile unsigned g_lock;

/* Menu hooks can run on the native UI thread while the port worker ticks. */
static void dcal_lock(void)
{
    while (__sync_lock_test_and_set(&g_lock, 1u))
        a7r3_nanosleep_ms(1u);
}
static void dcal_unlock(void) { __sync_lock_release(&g_lock); }

static double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }
static int round_i(double v) { return (int)(v >= 0.0 ? v + 0.5 : v - 0.5); }
static double d_exp(double x)
{
    static const double k_ln2 = 0.69314718055994530942;
    int k; double r, term, sum;
    if (x < -20.0) return 0.0;
    if (x > 20.0) x = 20.0;
    k = round_i(x / k_ln2);
    r = x - (double)k * k_ln2;
    term = 1.0; sum = 1.0;
    for (int n = 1; n <= 12; n++) { term *= r / (double)n; sum += term; }
    while (k > 0) { sum *= 2.0; k--; }
    while (k < 0) { sum *= 0.5; k++; }
    return sum;
}
static double d_ln(double x)
{
    static const double k_ln2 = 0.69314718055994530942;
    int e = 0; double u, u2, pw, sum;
    if (x <= 0.0) return -20.0;
    while (x >= 1.4142135623730951) { x *= 0.5; e++; }
    while (x < 0.7071067811865475) { x *= 2.0; e--; }
    u = (x - 1.0) / (x + 1.0); u2 = u * u; pw = u; sum = 0.0;
    for (int n = 1; n <= 15; n += 2) { sum += pw / (double)n; pw *= u2; }
    return 2.0 * sum + (double)e * k_ln2;
}
static double d_pow(double base, double e)
{
    if (base <= 0.0) return 0.0;
    if (base == 1.0 || e == 0.0) return 1.0;
    return d_exp(e * d_ln(base));
}
static int mode_of(const volatile unsigned char *p)
{
    unsigned a = *(const volatile unsigned *)(p + 0x100);
    unsigned b = *(const volatile unsigned *)(p + 0x5c);
    if (a == 0x00008010u && b == 0x02ff02ffu) return 0;
    if (a == 0x0000a010u && b == 0x03bf03bfu) return 1;
    return -1;
}
static int eq_stock(const volatile unsigned char *p, int mode)
{
    const unsigned *l = mode == 0 ? g_stock_lut_lcd : g_stock_lut_evf;
    if (mode < 0) return 0;
    for (int i = 0; i < 6; i++)
        if (*(const volatile unsigned *)(p + 0x300 + i * 4) != g_stock_ccm[i]) return 0;
    for (int ch = 0; ch < 3; ch++) for (int i = 0; i < 17; i++)
        if (*(const volatile unsigned *)(p + 0x400 + ch * 0x50 + i * 4) != l[ch * 17 + i]) return 0;
    return 1;
}
static int eq_target(const volatile unsigned char *p, int mode)
{
    if (mode < 0) return 0;
    for (int i = 0; i < 6; i++)
        if (*(const volatile unsigned *)(p + 0x300 + i * 4) != g_target_ccm[i]) return 0;
    for (int ch = 0; ch < 3; ch++) for (int i = 0; i < 17; i++)
        if (*(const volatile unsigned *)(p + 0x400 + ch * 0x50 + i * 4) != g_target_lut[mode][ch * 17 + i]) return 0;
    return 1;
}
static unsigned pack_lut_word(unsigned a, unsigned b)
{
    return (a & 0x7ffu) | ((b & 0x7ffu) << 16);
}

/* R3 donor's Q2.9 hue-rotation basis.  At hue 0 it is exactly the identity
 * (lum[c] + bmat[r][c]/512 == (r==c)), at +/-10 degrees it is R3's table. */
static const int16_t g_hue_lum[3] = { 109, 366, 37 };
static const int16_t g_hue_bmat[9] = {
     403, -366,  -37,
    -109,  146,  -37,
    -109, -366,  475
};
static const int16_t g_hue_cmat[9] = {
    -109, -366,  475,
      73,   72, -145,
    -403,  366,   37
};
/* R3 donor k_hue_cos/sin for -10..+10 degrees, index = deg + 10. */
static const int16_t k_hue_cos[21] = {
    504, 506, 507, 508, 509, 510, 511, 511, 512, 512,
    512,
    512, 512, 511, 511, 510, 509, 508, 507, 506, 504
};
static const int16_t k_hue_sin[21] = {
    -89, -80, -71, -62, -54, -45, -36, -27, -18, -9,
      0,
      9, 18, 27, 36, 45, 54, 62, 71, 80, 89
};

/* -30..+30 slider -> rounded +/-10 degrees. */
static int hue_deg_of(int hue)
{
    if (hue < 0) return -(((-hue) * A7R3_DCAL_HUE_MAX_DEG + 15) / 30);
    return (hue * A7R3_DCAL_HUE_MAX_DEG + 15) / 30;
}

static int params_all_zero(void)
{
    for (int i = 0; i < A7R3_DCAL_PARAM_COUNT; i++)
        if (g_params[i] != 0) return 0;
    return 1;
}

static void build_targets(void)
{
    if (params_all_zero()) {
        for (int i = 0; i < 6; i++) g_target_ccm[i] = g_stock_ccm[i];
        for (int mode = 0; mode < 2; mode++) {
            const unsigned *src = mode == 0 ? g_stock_lut_lcd : g_stock_lut_evf;
            for (int i = 0; i < 51; i++) g_target_lut[mode][i] = src[i];
        }
        g_target_valid = 1;
        return;
    }
    /* Legacy tone curves: identical to the old fork (gamma + contrast). */
    double gamma_exp = d_pow(2.0, -(double)g_params[A7R3_DCAL_PARAM_GAMMA] * 0.015);
    double ck = (double)g_params[A7R3_DCAL_PARAM_CONTRAST] * 0.035;
    for (int mode = 0; mode < 2; mode++) {
        const unsigned *stock = mode == 0 ? g_stock_lut_lcd : g_stock_lut_evf;
        for (int ch = 0; ch < 3; ch++) {
            unsigned v[33];
            for (int i = 0; i < 33; i++)
                v[i] = (stock[ch * 17 + (i >> 1)] >> ((i & 1) * 16)) & 0x7ffu;
            for (int i = 0; i < 33; i++) {
                double x = (double)v[i] / 2047.0;
                double y = d_pow(x, gamma_exp);
                if (ck >= 0.0) y += ck * 4.0 * y * (1.0 - y) * (y - 0.5);
                else { double blend = -ck / 1.575; y = y * (1.0 - blend) + 0.5 * blend; }
                y = clamp01(y);
                v[i] = (unsigned)round_i(y * 2047.0);
                if (v[i] > 2047u) v[i] = 2047u;
            }
            for (int i = 0; i < 16; i++) g_target_lut[mode][ch * 17 + i] = pack_lut_word(v[2*i], v[2*i+1]);
            g_target_lut[mode][ch * 17 + 16] = v[32];
        }
    }
    /* Legacy RGB matrix: user gains from temp/tint and saturation, composed
     * on the stock CCM A exactly as before. */
    double temp = (double)g_params[A7R3_DCAL_PARAM_TEMP];
    double tint = (double)g_params[A7R3_DCAL_PARAM_TINT];
    double sat = 1.0 + (double)g_params[A7R3_DCAL_PARAM_SAT] * 0.025;
    double wr = 1.0 + temp * 0.011 + tint * 0.004;
    double wg = 1.0 - tint * 0.010;
    double wb = 1.0 - temp * 0.011 + tint * 0.004;
    double luma = 0.299 * wr + 0.587 * wg + 0.114 * wb;
    double corr = luma > 0.01 ? 1.0 / luma : 1.0;
    double gains[3] = { wr * corr, wg * corr, wb * corr };
    double kw[3] = { 0.299, 0.587, 0.114 };
    double user[3][3], orig[3][3], out[3][3];
    for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++)
        user[r][c] = gains[r] * ((1.0 - sat) * kw[c] + (r == c ? sat : 0.0));
    for (int i = 0; i < 9; i++) {
        unsigned u = (i == 8) ? (g_stock_ccm[4] & 0x7ffu)
                              : ((g_stock_ccm[i >> 1] >> ((i & 1) ? 0 : 16)) & 0x7ffu);
        orig[i / 3][i % 3] = (double)((int)u - ((u & 0x400u) ? 0x800 : 0)) / 512.0;
    }
    /* P1-1: left-multiply by the hue rotation and the per-channel RGB gain
     * diagonal.  With hue=0 and rgain=ggain=bgain=0 both are the exact
     * identity in double, so the legacy five-axis result is bit-identical. */
    int hdeg = hue_deg_of(g_params[A7R3_DCAL_PARAM_HUE]);
    if (hdeg < -A7R3_DCAL_HUE_MAX_DEG) hdeg = -A7R3_DCAL_HUE_MAX_DEG;
    if (hdeg > A7R3_DCAL_HUE_MAX_DEG) hdeg = A7R3_DCAL_HUE_MAX_DEG;
    double hc = (double)k_hue_cos[hdeg + A7R3_DCAL_HUE_MAX_DEG] / 512.0;
    double hs = (double)k_hue_sin[hdeg + A7R3_DCAL_HUE_MAX_DEG] / 512.0;
    double hue_m[3][3];
    for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) {
        int k = r * 3 + c;
        hue_m[r][c] = (double)g_hue_lum[c] / 512.0
                    + hc * (double)g_hue_bmat[k] / 512.0
                    + hs * (double)g_hue_cmat[k] / 512.0;
    }
    double rg = 1.0 + (double)g_params[A7R3_DCAL_PARAM_RGAIN] * 0.02;
    double gg = 1.0 + (double)g_params[A7R3_DCAL_PARAM_GGAIN] * 0.02;
    double bg = 1.0 + (double)g_params[A7R3_DCAL_PARAM_BGAIN] * 0.02;
    double rgain[3] = { rg, gg, bg };
    double tmp[3][3];
    for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) {
        double s = 0.0;
        for (int k = 0; k < 3; k++) s += hue_m[r][k] * user[k][c];
        tmp[r][c] = rgain[r] * s;
    }
    for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) {
        out[r][c] = 0.0;
        for (int k = 0; k < 3; k++) out[r][c] += tmp[r][k] * orig[k][c];
    }
    for (int i = 0; i < 4; i++) {
        int a = round_i(out[(i*2)/3][(i*2)%3] * 512.0);
        int b = round_i(out[(i*2+1)/3][(i*2+1)%3] * 512.0);
        if (a < -1024) a = -1024; if (a > 1023) a = 1023;
        if (b < -1024) b = -1024; if (b > 1023) b = 1023;
        g_target_ccm[i] = (((unsigned)a & 0x7ffu) << 16) | ((unsigned)b & 0x7ffu);
    }
    {
        int a = round_i(out[2][2] * 512.0);
        if (a < -1024) a = -1024; if (a > 1023) a = 1023;
        g_target_ccm[4] = (g_stock_ccm[4] & ~0x7ffu) | ((unsigned)a & 0x7ffu); /* c8 low, c9=0 */
    }
    g_target_ccm[5] = g_stock_ccm[5];
    g_target_valid = 1;
}
static void write_target(int mode)
{
    for (int i = 0; i < 6; i++) *(volatile unsigned *)(g_p + 0x300 + i * 4) = g_target_ccm[i];
    for (int ch = 0; ch < 3; ch++) for (int i = 0; i < 17; i++)
        *(volatile unsigned *)(g_p + 0x400 + ch * 0x50 + i * 4) = g_target_lut[mode][ch * 17 + i];
}
static void write_stock(int mode)
{
    const unsigned *l = mode == 0 ? g_stock_lut_lcd : g_stock_lut_evf;
    for (int i = 0; i < 6; i++) *(volatile unsigned *)(g_p + 0x300 + i * 4) = g_stock_ccm[i];
    for (int ch = 0; ch < 3; ch++) for (int i = 0; i < 17; i++)
        *(volatile unsigned *)(g_p + 0x400 + ch * 0x50 + i * 4) = l[ch * 17 + i];
}
static void log_state(const char *tag)
{
    a7r3_log_str(tag);
    a7r3_log_hex("SDK_DCAL_MODE=", (unsigned long)(long)g_mode);
    a7r3_log_hex("SDK_DCAL_ON=", (unsigned long)g_enabled);
    a7r3_log_hex("SDK_DCAL_PRESET=", (unsigned long)g_preset);
    for (int i = 0; i < A7R3_DCAL_PARAM_COUNT; i++)
        a7r3_log_hex("SDK_DCAL_PARAM=", (unsigned long)(unsigned)(g_params[i] + 100));
    a7r3_log_hex("SDK_DCAL_EQ_STOCK=", (unsigned long)eq_stock(g_p, g_mode));
    a7r3_log_hex("SDK_DCAL_EQ_TARGET=", (unsigned long)(g_target_valid && eq_target(g_p, g_mode)));
}
/* Old five entries keep their old numeric values; new four are 0 (neutral),
 * so every legacy preset produces the same pixels as before the upgrade. */
static const int g_preset_params[A7R3_DCAL_PRESET_COUNT][A7R3_DCAL_PARAM_COUNT] = {
    { 0, 0, 0, 0, 0,   0, 0, 0, 0 },
    { 6, 2, 0, 2, 0,   0, 0, 0, 0 },
    { 10, 3, 5, 4, 4,  0, 0, 0, 0 },
    { -8, 0, 4, 6, 2,  0, 0, 0, 0 },
    { 2, 0, 6, 12, 5,  0, 0, 0, 0 },
    { 0, 0, -14, 2, 0, 0, 0, 0, 0 }
};
static int clamp_param(int v) { return v < A7R3_DCAL_SLIDER_MIN ? A7R3_DCAL_SLIDER_MIN : (v > A7R3_DCAL_SLIDER_MAX ? A7R3_DCAL_SLIDER_MAX : v); }

/* =========================================================================
 * Live 1/4-screen sidebar state (worker-thread owned unless volatile)
 * ========================================================================= */
#define DC_PANEL_W          168
#define DC_PANEL_H          416
#define DC_PANEL_Y          32
#define DC_SIDE_RIGHT_X     ((int)A7R3_FB_W - DC_PANEL_W)
#define DC_ROWS_PER_PAGE    5
#define DC_ROW_Y0           34
#define DC_ROW_STEP         70
#define DC_ROW_H            64
#define DC_BAR_Y_OFF        46
#define DC_BAR_X            10
#define DC_BAR_W            148
#define DC_BAR_H            8
#define DC_BAR_CX           (DC_BAR_X + (DC_BAR_W / 2))

#define LONG_PRESS_MS       450u
#define REP_DELAY_MS        320u
#define REP_INTERVAL_MS     90u
#define NAV_RING_SZ         16u /* power of 2 */

/* RGBA4444 sidebar palette (same look as the LUT sidebar / R3 donor). */
#define COL_BG              A7R3_RGBA4444(1, 1, 2, 0xf)
#define COL_HDR_BG          A7R3_RGBA4444(2, 2, 3, 0xf)
#define COL_BORDER          A7R3_RGBA4444(4, 4, 5, 0xf)
#define COL_ROW_BG          A7R3_RGBA4444(2, 2, 3, 0xf)
#define COL_ROW_SEL         A7R3_RGBA4444(3, 3, 4, 0xf)
#define COL_ACCENT          A7R3_RGBA4444(0xf, 0xb, 0x2, 0xf)
#define COL_ACCENT_DIM      A7R3_RGBA4444(7, 5, 1, 0xf)
#define COL_ORIG_BADGE      A7R3_RGBA4444(4, 0xd, 0xf, 0xf)
#define COL_TRACK           A7R3_RGBA4444(4, 4, 5, 0xf)
#define COL_TICK            A7R3_RGBA4444(8, 8, 9, 0xf)
#define COL_TEXT            A7R3_RGBA4444(0xf, 0xf, 0xf, 0xf)
#define COL_DIM             A7R3_RGBA4444(9, 9, 0xa, 0xf)
#define COL_FILL_MUTED      A7R3_RGBA4444(9, 9, 0xa, 0xf)

static volatile int g_view_open;
static int g_shortcut_mode = A7R3_DCAL_SHORTCUT_OFF;
static int g_side = A7R3_DCAL_SIDE_LEFT;
static int g_s1_exit = 1;
static int g_view_focus;
static int g_view_dirty;
static int g_compare_stock;
static int g_snap_preset;
static int g_snap_enabled;
static int g_snap_params[A7R3_DCAL_PARAM_COUNT];
static struct a7r3_menu_exit_sm g_menu_exit;
static volatile int g_hold_down;
static volatile int g_hold_fired;
static volatile unsigned g_hold_start_ms;
static volatile unsigned g_hold_key;
static volatile unsigned g_short_reinject_key;
static volatile int g_req_s1_close;
static volatile int g_req_yield_close;
static volatile int g_yield_save_cfg;
static volatile unsigned g_yield_code;
static volatile unsigned g_nav_ring[NAV_RING_SZ];
static volatile unsigned g_nav_head;
static volatile unsigned g_nav_tail;
static volatile int g_rep_down;
static volatile unsigned g_rep_key;
static volatile unsigned g_rep_next_ms;

static uint16_t g_stage[DC_PANEL_W * DC_PANEL_H];

static const struct dc_glyph *const k_row_glyphs[A7R3_DCAL_PARAM_COUNT] = {
    &DC_GLYPH_TEMP, &DC_GLYPH_TINT, &DC_GLYPH_SAT, &DC_GLYPH_CONTRAST,
    &DC_GLYPH_GAMMA, &DC_GLYPH_HUE, &DC_GLYPH_RGAIN, &DC_GLYPH_GGAIN,
    &DC_GLYPH_BGAIN
};

static const char *const k_lvl_labels[A7R3_DCAL_SLIDER_STEPS] = {
    "-30", "-29", "-28", "-27", "-26", "-25", "-24", "-23", "-22", "-21",
    "-20", "-19", "-18", "-17", "-16", "-15", "-14", "-13", "-12", "-11",
    "-10", "-9", "-8", "-7", "-6", "-5", "-4", "-3", "-2", "-1",
    "+0", "+1", "+2", "+3", "+4", "+5", "+6", "+7", "+8", "+9",
    "+10", "+11", "+12", "+13", "+14", "+15", "+16", "+17", "+18", "+19",
    "+20", "+21", "+22", "+23", "+24", "+25", "+26", "+27", "+28", "+29",
    "+30"
};

/* Round(i * 74 / 30): distance from the centre on the 148 px track. */
static const uint8_t k_bip30_off[31] = {
    0u, 2u, 5u, 7u, 10u, 12u, 15u, 17u, 20u, 22u, 25u,
    27u, 30u, 32u, 35u, 37u, 39u, 42u, 44u, 47u, 49u, 52u,
    54u, 57u, 59u, 62u, 64u, 67u, 69u, 72u, 74u
};

static int str_len_max(const char *s, int limit)
{
    int n = 0;
    if (!s) return 0;
    while (s[n] && n < limit) n++;
    return n;
}

static void draw_glyph(int x, int y, const struct dc_glyph *g, uint16_t color)
{
    static uint8_t alpha[1778]; /* 127*14 hint is the largest glyph */
    unsigned i, n;
    if (!g || !g->hex || !g->w || !g->h) return;
    n = (unsigned)g->w * (unsigned)g->h;
    if (n > (unsigned)sizeof(alpha)) return;
    for (i = 0u; i < n; i++) {
        char c = g->hex[i];
        if (c >= '0' && c <= '9') alpha[i] = (uint8_t)(c - '0');
        else if (c >= 'a' && c <= 'f') alpha[i] = (uint8_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') alpha[i] = (uint8_t)(c - 'A' + 10);
        else alpha[i] = 0u;
    }
    a7r3_draw_alpha4_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                       x, y, (int)g->w, (int)g->h, alpha, color);
}

static void draw_right_ascii(int right_x, int y, const char *s, uint16_t color, int scale)
{
    int len = str_len_max(s, 32);
    int px_w = (len > 0) ? (len * 6 * scale - scale) : 0;
    a7r3_draw_text_ascii_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                           right_x - px_w, y, s, color, scale);
}

static void render_and_present(void)
{
    int i, first, last, px_x;
    const char *badge;
    uint16_t badge_col;
    int focus = g_view_focus;

    if (focus < 0 || focus >= A7R3_DCAL_PARAM_COUNT) focus = 0;
    first = (focus / DC_ROWS_PER_PAGE) * DC_ROWS_PER_PAGE;
    last = first + DC_ROWS_PER_PAGE;
    if (last > A7R3_DCAL_PARAM_COUNT) last = A7R3_DCAL_PARAM_COUNT;

    a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                          0, 0, DC_PANEL_W, DC_PANEL_H, COL_BG);

    /* Header */
    a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                          0, 0, DC_PANEL_W, 30, COL_HDR_BG);
    a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                          0, 30, DC_PANEL_W, 1, COL_BORDER);
    draw_glyph(10, 5, &DC_GLYPH_TITLE, COL_TEXT);

    if (g_compare_stock) {
        badge = "ORIG";
        badge_col = COL_ORIG_BADGE;
    } else if (g_preset == A7R3_DCAL_PRESET_CUSTOM) {
        badge = "CUSTOM";
        badge_col = COL_ACCENT;
    } else {
        badge = "PRESET";
        badge_col = COL_ACCENT;
    }
    draw_right_ascii(DC_PANEL_W - 10, 11, badge, badge_col, 1);

    /* 4 or 5 visible axis rows (page 0 = legacy five, page 1 = new four). */
    for (i = first; i < last; i++) {
        const int row = i - first;
        const int rx = 6;
        const int rw = DC_PANEL_W - 12; /* 156 */
        const int rh = DC_ROW_H;
        const int ry = DC_ROW_Y0 + row * DC_ROW_STEP;
        const int bar_y = ry + DC_BAR_Y_OFF;
        const int sel = (focus == i);
        int val = g_params[i];
        uint16_t bg = sel ? COL_ROW_SEL : COL_ROW_BG;
        uint16_t fg = sel ? COL_ACCENT : COL_TEXT;
        uint16_t fill_col = sel ? COL_ACCENT : COL_FILL_MUTED;

        val = clamp_param(val);
        a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                              rx, ry, rw, rh, bg);
        if (sel) {
            a7r3_draw_stroke_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                                    rx, ry, rw, rh, 1, COL_ACCENT);
            a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                                  rx, ry, 3, rh, COL_ACCENT);
        } else {
            a7r3_draw_stroke_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                                    rx, ry, rw, rh, 1, COL_BORDER);
        }

        draw_glyph(10, ry + 5, k_row_glyphs[i], fg);
        draw_right_ascii(DC_PANEL_W - 10, ry + 6, k_lvl_labels[val + 30], fg, 2);

        a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                              DC_BAR_X, bar_y, DC_BAR_W, DC_BAR_H, COL_TRACK);
        if (val < 0) {
            int off = (int)k_bip30_off[-val];
            a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                                  DC_BAR_CX - off, bar_y, off, DC_BAR_H, fill_col);
        } else if (val > 0) {
            int off = (int)k_bip30_off[val];
            a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                                  DC_BAR_CX, bar_y, off, DC_BAR_H, fill_col);
        } else {
            a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                                  DC_BAR_CX - 2, bar_y, 4, DC_BAR_H, fill_col);
        }
        a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                              DC_BAR_CX - 1, bar_y - 2, 2, DC_BAR_H + 4, COL_TICK);
    }

    /* Footer hint */
    a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                          0, 389, DC_PANEL_W, 1, COL_BORDER);
    draw_glyph((DC_PANEL_W - (int)DC_GLYPH_HINT.w) >> 1, 396,
               &DC_GLYPH_HINT, COL_DIM);

    /* Outer border & live-view side gold accent edge */
    a7r3_draw_stroke_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                            0, 0, DC_PANEL_W, DC_PANEL_H, 1, COL_BORDER);
    if (g_side == A7R3_DCAL_SIDE_RIGHT) {
        a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                              0, 0, 2, DC_PANEL_H, COL_ACCENT_DIM);
        px_x = DC_SIDE_RIGHT_X;
    } else {
        a7r3_draw_fill_rect_s(g_stage, DC_PANEL_W, DC_PANEL_W, DC_PANEL_H,
                              DC_PANEL_W - 2, 0, 2, DC_PANEL_H, COL_ACCENT_DIM);
        px_x = 0;
    }

    a7r3_fb_panel_set(px_x, DC_PANEL_Y, DC_PANEL_W, DC_PANEL_H, g_stage);
}

/* =========================================================================
 * Input callback (Sony input thread: non-blocking, enqueue only)
 * ========================================================================= */
static int dcal_is_passive_code(unsigned code)
{
    return code == 0x18000001u || /* KEY_DIGITALLEVEL_ANGLE */
           code == 0x17000001u || code == 0x17000002u || code == 0x17000003u ||
           code == 0x06000001u || code == 0x06000002u || code == 0x06000081u;
}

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

static void view_clear_repeat(void);
static void view_clear_hold(void);

static int dcal_panel_cb(unsigned code, unsigned status)
{
    if (!g_ready)
        return 0;

    if (g_view_open) {
        /* Swallow the release of the shortcut key that triggered open. */
        if (g_hold_down && code == g_hold_key && status == 0u) {
            view_clear_hold();
            return 1;
        }

        if (code == A7R3_KEY_S1 || code == A7R3_KEY_REMOTE_S1 ||
            code == A7R3_KEY_S2 || code == A7R3_KEY_REMOTE_S2) {
            if (status == 1u && g_s1_exit) {
                g_req_s1_close = 1;
                a7r3_dsb();
            }
            return 0; /* always pass shutter press/release through to Sony */
        }

        if (code == A7R3_KEY_UP || code == A7R3_KEY_DOWN ||
            code == A7R3_KEY_LEFT || code == A7R3_KEY_RIGHT ||
            code == A7R3_KEY_ENTER || code == A7R3_KEY_MENU ||
            code == A7R3_KEY_FN) {
            if (status == 1u) {
                push_nav_key(code);
                if (code == A7R3_KEY_UP || code == A7R3_KEY_DOWN ||
                    code == A7R3_KEY_LEFT || code == A7R3_KEY_RIGHT) {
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

        if (dcal_is_passive_code(code) ||
            code == A7R3_KEY_EV_DIAL1 || code == A7R3_KEY_EV_DIAL2)
            return 0;

        /* Auto-yield on display switch, power, mode dial, playback, etc.
         * The worker tick performs the close (commit) and hides the panel. */
        view_clear_repeat();
        g_yield_code = code;
        g_yield_save_cfg = 1;
        g_req_yield_close = 1;
        a7r3_dsb();
        return 0;
    }

    /* Never compete with the LUT sidebar or an open native menu.  Drop any
     * half-finished shortcut hold: its release may be swallowed here, so a
     * stale g_hold_down must not survive to fire after the menu/LUT closes. */
    if (a7r3_lut_view_is_open() || a7r3_menu_touch_menu_open()) {
        view_clear_hold();
        view_clear_repeat();
        return 0;
    }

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

static void view_clear_repeat(void)
{
    g_rep_down = 0;
    g_rep_key = 0u;
    g_rep_next_ms = 0u;
    a7r3_dsb();
}

static void view_clear_hold(void)
{
    g_hold_down = 0;
    g_hold_fired = 0;
    g_hold_key = 0u;
    g_hold_start_ms = 0u;
    a7r3_dsb();
}

static void open_view(void)
{
    /* Re-check every external owner at the last moment: a shortcut hold may
     * have started before a native menu or the LUT sidebar opened. */
    if (!g_ready || g_view_open || a7r3_lut_view_is_open() ||
        a7r3_menu_touch_menu_open())
        return;

    dcal_lock();
    g_snap_preset = g_preset;
    g_snap_enabled = g_enabled;
    for (int i = 0; i < A7R3_DCAL_PARAM_COUNT; i++)
        g_snap_params[i] = g_params[i];
    g_compare_stock = 0;
    if (!g_enabled) {
        /* Opening the live sidebar is an explicit calibration request: make
         * the effect visible.  Cancel (MENU) restores enabled to 0 below. */
        g_enabled = 1;
        g_need_apply = 1;
        a7r3_log_str("SDK_DCAL_ON\n");
    }
    dcal_unlock();

    g_view_focus = 0;
    g_nav_head = g_nav_tail;
    view_clear_repeat();
    g_req_s1_close = 0;
    g_req_yield_close = 0;
    g_yield_code = 0u;
    g_view_dirty = 0;
    g_view_open = 1;
    a7r3_dsb();

    render_and_present();
    a7r3_log_hex("SDK_DCAL_VIEW_OPEN=", (unsigned long)g_preset);
}

static void close_view(int commit)
{
    if (!g_view_open)
        return;

    g_view_open = 0;
    view_clear_repeat();
    g_req_s1_close = 0;
    g_req_yield_close = 0;
    g_yield_code = 0u;
    g_view_dirty = 0;
    g_nav_head = g_nav_tail;
    a7r3_dsb();

    a7r3_fb_panel_hide();

    dcal_lock();
    g_compare_stock = 0;
    if (!commit) {
        g_preset = g_snap_preset;
        for (int i = 0; i < A7R3_DCAL_PARAM_COUNT; i++)
            g_params[i] = g_snap_params[i];
        g_enabled = g_snap_enabled ? 1 : 0;
        g_target_valid = 0;
        if (!g_enabled) {
            if (g_mode >= 0) write_stock(g_mode);
            g_need_apply = 0;
        } else {
            g_need_apply = 1;
        }
    } else {
        g_need_apply = 1;
    }
    dcal_unlock();

    a7r3_log_hex(commit ? "SDK_DCAL_VIEW_OK=" : "SDK_DCAL_VIEW_CANCEL=",
                 (unsigned long)g_preset);
}

static void handle_view_key(unsigned code)
{
    int nv;

    if (!g_view_open)
        return;

    switch (code) {
    case A7R3_KEY_UP:
        g_view_focus = (g_view_focus <= 0)
                           ? (A7R3_DCAL_PARAM_COUNT - 1)
                           : (g_view_focus - 1);
        g_view_dirty = 1;
        break;

    case A7R3_KEY_DOWN:
        g_view_focus = (g_view_focus + 1 >= A7R3_DCAL_PARAM_COUNT)
                           ? 0
                           : (g_view_focus + 1);
        g_view_dirty = 1;
        break;

    case A7R3_KEY_LEFT:
    case A7R3_KEY_RIGHT:
        nv = a7r3_display_cal_get_param(g_view_focus) +
             (code == A7R3_KEY_RIGHT ? 1 : -1);
        nv = clamp_param(nv);
        if (nv != a7r3_display_cal_get_param(g_view_focus)) {
            a7r3_display_cal_set_param(g_view_focus, nv);
            g_view_dirty = 1;
        }
        break;

    case A7R3_KEY_FN:
        g_compare_stock = g_compare_stock ? 0 : 1;
        g_need_apply = 1;
        g_view_dirty = 1;
        a7r3_log_hex("SDK_DCAL_COMPARE=", (unsigned long)g_compare_stock);
        break;

    case A7R3_KEY_ENTER:
        close_view(1);
        break;

    case A7R3_KEY_MENU:
        close_view(0);
        break;

    default:
        break;
    }
}

/* Runs on the port worker thread from a7r3_display_cal_tick(). */
static void dcal_view_tick(unsigned now)
{
    int budget = 16;

    if (g_short_reinject_key != 0u) {
        unsigned k = g_short_reinject_key;
        g_short_reinject_key = 0u;
        a7r3_dsb();
        (void)a7r3_input_send_key_click_passthrough(k, 20u);
    }

    /* The native menu or the LUT sidebar may open while the dcal shortcut is
     * held (another key/owner).  Their open state invalidates the pending
     * hold; clearing it here matters because the key release is early-returned
     * by dcal_panel_cb while those owners are open. */
    if (!g_view_open &&
        (a7r3_menu_touch_menu_open() || a7r3_lut_view_is_open())) {
        if (g_hold_down || g_hold_fired ||
            g_rep_down || g_rep_key || g_rep_next_ms) {
            view_clear_hold();
            view_clear_repeat();
        }
    }

    if (!g_view_open && g_hold_down && !g_hold_fired &&
        (unsigned)(now - g_hold_start_ms) >= LONG_PRESS_MS) {
        /* Re-check at the moment the hold would fire; never open over the
         * native menu / LUT sidebar.  A failed attempt must not leave a
         * stale hold that could fire later. */
        if (!g_ready || a7r3_lut_view_is_open() ||
            a7r3_menu_touch_menu_open()) {
            view_clear_hold();
            view_clear_repeat();
            return;
        }
        g_hold_fired = 1;
        a7r3_dsb();
        open_view();
        if (!g_view_open) {
            view_clear_hold();
            view_clear_repeat();
        }
        return;
    }

    if (a7r3_menu_exit_step(&g_menu_exit, now)) {
        /* Opening from the menu is not a shortcut hold; drop any stale hold
         * so it cannot later consume a release or re-trigger. */
        view_clear_hold();
        view_clear_repeat();
        if (!g_view_open)
            open_view();
        return;
    }

    if (g_req_yield_close) {
        unsigned yc = g_yield_code;
        int commit = g_yield_save_cfg;
        g_req_yield_close = 0;
        g_yield_code = 0u;
        view_clear_repeat();
        a7r3_dsb();
        if (g_view_open) {
            close_view(commit ? 1 : 0);
            a7r3_log_hex("SDK_DCAL_VIEW_YIELD=", (unsigned long)yc);
        }
        return;
    }

    if (!g_view_open)
        return;

    if (g_req_s1_close) {
        g_req_s1_close = 0;
        a7r3_dsb();
        close_view(1);
        return;
    }

    while (g_view_open && budget > 0 && g_nav_tail != g_nav_head) {
        unsigned tail = g_nav_tail;
        unsigned code = g_nav_ring[tail];
        a7r3_dsb();
        g_nav_tail = (tail + 1u) & (NAV_RING_SZ - 1u);
        a7r3_dsb();
        handle_view_key(code);
        budget--;
    }

    if (g_view_open && g_rep_down && (int)(now - g_rep_next_ms) >= 0) {
        unsigned rk = g_rep_key;
        g_rep_next_ms = now + REP_INTERVAL_MS;
        a7r3_dsb();
        handle_view_key(rk);
    }

    if (g_view_open && g_view_dirty) {
        g_view_dirty = 0;
        render_and_present();
    }
}

/* =========================================================================
 * Public API
 * ========================================================================= */
int a7r3_display_cal_install(void)
{
    if (g_ready) return 0;

    if (!g_p) {
        g_fd = a7r3_open("/dev/mem", A7R3_O_RDWR | A7R3_O_SYNC, 0);
        if (g_fd < 0) g_fd = a7r3_open("/dev/mem", A7R3_O_RDWR, 0);
        if (g_fd < 0) { a7r3_log_hex("SDK_DCAL_FD=", 0); return -1; }
        g_p = (volatile unsigned char *)a7r3_mmap2(0, VPH_LEN,
                A7R3_PROT_READ | A7R3_PROT_WRITE, A7R3_MAP_SHARED, g_fd, VPH_PA >> 12);
        if ((long)g_p < 0 || !g_p) {
            a7r3_log_str("SDK_DCAL_MAP_FAIL\n");
            g_p = (volatile unsigned char *)0;
            a7r3_close(g_fd);
            g_fd = -1;
            return -1;
        }
    }
    g_mode = mode_of(g_p);
    if (g_mode < 0) {
        a7r3_log_str("SDK_DCAL_MODE_UNKNOWN\n");
        /* Only tear the mapping down while it is still private to install.
         * Once g_ready has ever been set, remove() keeps the mapping. */
        a7r3_munmap((void *)g_p, VPH_LEN);
        g_p = (volatile unsigned char *)0;
        if (g_fd >= 0) { a7r3_close(g_fd); g_fd = -1; }
        return -1;
    }

    /* Keep preset/params/sidebar settings across a re-install, matching the
     * old module: the static initialisers supply the first-boot defaults and
     * CONFIG.CFG is applied by a7r3_config_install() after this returns. */
    g_enabled = 0;
    g_target_valid = 0;
    g_need_apply = 0;
    g_compare_stock = 0;
    g_view_open = 0;
    g_view_focus = 0;
    g_view_dirty = 0;
    a7r3_menu_exit_cancel(&g_menu_exit);
    g_hold_down = 0;
    g_hold_fired = 0;
    g_short_reinject_key = 0u;
    g_req_s1_close = 0;
    g_req_yield_close = 0;
    g_yield_save_cfg = 0;
    g_yield_code = 0u;
    g_rep_down = 0;
    g_rep_key = 0u;
    g_rep_next_ms = 0u;
    g_nav_head = 0u;
    g_nav_tail = 0u;
    g_last_tick = a7r3_now_ms();

    /* The sidebar shares the LUT sidebar's framebuffer panel compositor.  The
     * entry point normally installed this hook already; these calls are
     * idempotent and, like a7r3_lut_view_install(), never remove the hook on
     * module teardown (the entry owns A7R3A_LIFE_FB_HOOK). */
    if (a7r3_fb_open() < 0)
        a7r3_log_str("SDK_DCAL_FB_WARN=1\n");
    {
        int ioctl_rc = a7r3_fb_install_ioctl_hook();
        a7r3_log_hex("SDK_DCAL_IOCTL=",
                     (ioctl_rc >= 0) ? 1UL : (unsigned long)(-ioctl_rc));
        if (ioctl_rc < 0) {
            a7r3_log_str("SDK_DCAL_READY=0 (fb)\n");
            a7r3_munmap((void *)g_p, VPH_LEN);
            g_p = (volatile unsigned char *)0;
            if (g_fd >= 0) { a7r3_close(g_fd); g_fd = -1; }
            return -1;
        }
    }

    a7r3_input_set_panel_cb(dcal_panel_cb);
    g_ready = 1;
    a7r3_log_str("SDK_DCAL_READY\n");
    log_state("SDK_DCAL_INSTALL\n");
    return 0;
}

void a7r3_display_cal_remove(void)
{
    int hide = 0;

    a7r3_input_set_panel_cb(NULL);
    a7r3_menu_exit_cancel(&g_menu_exit);
    g_hold_down = 0;
    g_hold_fired = 0;
    g_short_reinject_key = 0u;
    g_req_s1_close = 0;
    g_req_yield_close = 0;
    g_yield_code = 0u;
    view_clear_repeat();
    g_nav_head = g_nav_tail;

    dcal_lock();
    if (!g_ready) { dcal_unlock(); return; }
    g_ready = 0;                       /* stop tick before touching the mapping */
    if (g_view_open) { g_view_open = 0; hide = 1; }
    if (g_enabled && g_mode >= 0) write_stock(g_mode);
    g_need_apply = 0;
    g_enabled = 0;
    g_compare_stock = 0;
    g_view_dirty = 0;
    /* Do not munmap here: leaving the 4 KB mapping until process exit avoids
     * any unmap race with a late menu callback, matching the FB hardening. */
    dcal_unlock();

    if (hide) {
        a7r3_fb_panel_hide();
        a7r3_nanosleep_ms(60u);
    }
    a7r3_log_str("SDK_DCAL_REMOVED=1\n");
}

int a7r3_display_cal_is_ready(void) { return g_ready; }
int a7r3_display_cal_get_enabled(void) { return g_enabled; }
void a7r3_display_cal_set_enabled(int enable)
{
    if (!g_ready) return;
    enable = enable ? 1 : 0;
    dcal_lock();
    if (enable != g_enabled) {
        g_enabled = enable;
        g_compare_stock = 0;
        if (!enable) {
            if (g_mode >= 0) write_stock(g_mode);
            a7r3_log_str("SDK_DCAL_OFF\n");
            log_state("SDK_DCAL_OFF_STATE\n");
        } else {
            a7r3_log_str("SDK_DCAL_ON\n");
            g_target_valid = 0;
            g_need_apply = 1;
        }
    }
    dcal_unlock();
}
int a7r3_display_cal_get_preset(void) { return g_preset; }
void a7r3_display_cal_set_preset(int preset)
{
    if (!g_ready || preset < 0 || preset >= A7R3_DCAL_PRESET_COUNT) return;
    dcal_lock();
    g_preset = preset;
    for (int i = 0; i < A7R3_DCAL_PARAM_COUNT; i++) g_params[i] = g_preset_params[preset][i];
    g_target_valid = 0; g_need_apply = 1;
    g_compare_stock = 0;
    a7r3_log_hex("SDK_DCAL_SET_PRESET=", (unsigned long)preset);
    dcal_unlock();
}
int a7r3_display_cal_get_param(int param)
{
    if (param < 0 || param >= A7R3_DCAL_PARAM_COUNT) return 0;
    return g_params[param];
}
void a7r3_display_cal_set_param(int param, int val)
{
    if (!g_ready || param < 0 || param >= A7R3_DCAL_PARAM_COUNT) return;
    val = clamp_param(val);
    dcal_lock();
    if (g_params[param] != val) {
        g_params[param] = val; g_preset = A7R3_DCAL_PRESET_CUSTOM;
        g_target_valid = 0; g_need_apply = 1;
        g_compare_stock = 0;           /* editing always leaves compare mode */
        a7r3_log_hex("SDK_DCAL_SET_PARAM=", ((unsigned long)param << 16) | (unsigned long)(val + 100));
    }
    dcal_unlock();
}
void a7r3_display_cal_reset(void)
{
    if (!g_ready) return;
    dcal_lock();
    g_preset = A7R3_DCAL_PRESET_APPLE_P3;
    for (int i = 0; i < A7R3_DCAL_PARAM_COUNT; i++) g_params[i] = g_preset_params[g_preset][i];
    g_target_valid = 0;
    g_compare_stock = 0;
    if (g_enabled) { g_enabled = 0; if (g_mode >= 0) write_stock(g_mode); }
    g_need_apply = 0;
    a7r3_log_str("SDK_DCAL_RESET\n");
    dcal_unlock();
}
int a7r3_display_cal_is_view_open(void) { return g_view_open; }

int a7r3_display_cal_get_shortcut(void) { return g_shortcut_mode; }
void a7r3_display_cal_set_shortcut(int mode)
{
    if (mode < 0 || mode >= A7R3_DCAL_SHORTCUT_COUNT)
        mode = A7R3_DCAL_SHORTCUT_OFF;
    g_shortcut_mode = mode;
    g_hold_down = 0;
    g_hold_fired = 0;
    a7r3_dsb();
    a7r3_log_hex("SDK_DCAL_KEY=", (unsigned long)mode);
}
int a7r3_display_cal_get_side(void) { return g_side; }
void a7r3_display_cal_set_side(int side)
{
    if (side < 0 || side >= A7R3_DCAL_SIDE_COUNT)
        side = A7R3_DCAL_SIDE_LEFT;
    g_side = side;
    if (g_view_open)
        g_view_dirty = 1;
    a7r3_dsb();
    a7r3_log_hex("SDK_DCAL_SIDE=", (unsigned long)side);
}
int a7r3_display_cal_get_s1_exit(void) { return g_s1_exit; }
void a7r3_display_cal_set_s1_exit(int enable)
{
    g_s1_exit = enable ? 1 : 0;
    a7r3_dsb();
    a7r3_log_hex("SDK_DCAL_S1EXIT=", (unsigned long)g_s1_exit);
}
void a7r3_display_cal_request_open_from_menu(void)
{
    if (!g_ready || g_view_open || a7r3_lut_view_is_open())
        return;
    a7r3_menu_exit_begin(&g_menu_exit);
    a7r3_dsb();
}
void a7r3_display_cal_view_force_close(int save_cfg)
{
    if (!g_view_open)
        return;
    g_yield_save_cfg = save_cfg ? 1 : 0;
    a7r3_dsb();
    g_req_yield_close = 1;
    a7r3_dsb();
}

void a7r3_display_cal_tick(void)
{
    unsigned now;
    int m;
    if (!g_ready || !g_p) return;
    now = a7r3_now_ms();

    /* Sidebar state machine: hold-to-open, menu-exit, keys, render. */
    dcal_view_tick(now);

    if ((unsigned)(now - g_last_tick) < 50u) return;
    g_last_tick = now;
    dcal_lock();
    if (!g_ready) { dcal_unlock(); return; }
    m = mode_of(g_p);
    if (m != g_mode) {
        int old = g_mode; g_mode = m;
        g_need_apply = g_enabled ? 1 : 0;
        a7r3_log_hex("SDK_DCAL_MODE_FROM=", (unsigned long)(long)old);
        log_state("SDK_DCAL_MODE_CHANGE\n");
    }
    if (g_enabled && g_mode >= 0) {
        if (g_compare_stock) {
            /* Fn compare: show the untouched stock LUT/CCM for the active
             * mode; keep need_apply so releasing compare re-writes target. */
            if (!eq_stock(g_p, g_mode)) {
                write_stock(g_mode);
                g_need_apply = 1;
                a7r3_log_hex("SDK_DCAL_COMPARE_STOCK=", (unsigned long)g_mode);
            }
        } else {
            if (!g_target_valid) build_targets();
            if (g_need_apply || (eq_stock(g_p, g_mode) && !eq_target(g_p, g_mode))) {
                write_target(g_mode);
                g_need_apply = 0;
                a7r3_log_hex("SDK_DCAL_APPLY_MODE=", (unsigned long)g_mode);
                log_state("SDK_DCAL_APPLY\n");
            }
        }
    }
    dcal_unlock();
}
