/* 见 a7r3_pb_wave.h。
 * 已验证（硬件，抓图）：回放缓冲 UYVY 1920x1080、行距 3840B、Y 在奇数字节、3:2 画面 1616 列靠左；VPH +0x500 ctrl bit1
 *   置位且 +0x520 为 0x3a800600 / 0x3ac00600 交替（翻页切换）；DISP=十字键上，布局对象 +0x118：信息页=0、直方图页=2、
 *   无UI=1；信息页的 OSD 只有顶栏和底部参数/日期，上半部为空。
 * 本文件的叠加显示与翻页刷新需硬件实测。 */
#include "a7r3_pb_wave.h"
#include "a7r3_lv_wave.h"
#include "a7r3_sys.h"
#include "a7r3_fb.h"
#include "a7r3_draw.h"
#include "a7r3_pb_focus.h"
#include "a7r3_input.h"

#define MAP_PHYS        0x3a800000UL
#define MAP_LEN         0x01000000UL           /* 4MB 一块的回放缓冲环：已见 0x3a800000 / 0x3ac00000 / 0x3b000000 */
#define PB_STRIDE       3840u
#define PB_BUF_W        1920u
#define PB_PIC_W_DEF    1616u                  /* 检测失败时的默认：3:2 */
#define SPAN_BLK        16u                    /* 画面宽度检测：16 列一块，比较相邻像素差 */
#define SPAN_NOISE_T    25u                    /* 实测：画面块均值 <=6，垃圾带 >=39 */
#define SPAN_MIN_RUN    4u
#define SEAM_SUM_T      (20u * 360u)           /* 360 行 |差| 之和阈值，即均值 20：实测接缝 61~82，其余 <=3 */                     /* 两端连续 4 块(64列)以上才算垃圾带 */
#define PB_PIC_H        1080u
#define BUF_BYTES       (PB_STRIDE * PB_PIC_H)
#define VPH_PAGE_PA     0xF3441000UL
#define VPH_VID_CTRL    0x500u                 /* 回放平面描述符块（0x200 块是 OSD） */
#define VPH_VID_BASE    0x520u
#define VPH_VID_CTRL0   0x200u                 /* 竖拍时真正显示的块 */
#define VPH_VID_BASE0   0x220u
#define VPH_VID_W0      0x224u                 /* 竖拍标志：块 +0x200 的 +0x24 >= 0xc00（3:2/16:9/4:3 横拍实测 0x680/0x800/0xb80，竖拍 0xc00） */
#define PORTRAIT_W0_MIN 0xc00u
#define PORTRAIT_MIN_W  560u                   /* 竖拍最窄约 608（16:9），再窄的结果不可信 */

#define DISP_NO_INFO    1                      /* 无信息页（信息页=0，直方图页=2）；独立示波器页挂在无信息页后 */
#define LAYOUT_DISP_OFF 0x118u

#define WV_MAX_W        A7R3_FB_OVL_MAX_W      /* 640 */
#define WV_MAX_H        A7R3_FB_OVL_MAX_H      /* 320 */
#define WV_SM_W         256u                   /* 小窗 256x128 */
#define WV_SM_H         128u
#define WV_BG_W         640u                   /* 放大示波器原生 1:1 640x320 */
#define WV_BG_H         320u
#define FC_BG_W         320u                   /* 放大伪色 320x240 x2 -> 640x480 */
#define FC_BG_H         240u
#define SHP_W           136u                   /* 右下角独立清晰度评分牌 136x24 (1:1) */
#define SHP_H           24u
#define SHP_X           496
#define SHP_Y           448
#define WV_X            8
#define WV_Y            344                    /* 无信息页无原生底部文字，贴左下角 344..471 */
#define WV_BIG_Y        80                     /* 双击横向顶满 640x320 (1:1)，纵向居中 (80..399) */
#define WV_TAP_MOVE     36
#define WV_TAP_MAX_MS   450u
#define WV_DBL_MS       320u
#define ROW_STEP        6u
#define COL_STEP        2u
#define REFRESH_MS      3000u
#define SETTLE_MS       100u

static volatile const uint8_t  *g_pb;
static volatile const uint32_t *g_vph;
static volatile int g_mode;                    /* A7R3_PB_WAVE_* */
static void *volatile g_self;
static volatile int g_last_layout = -1;
static volatile int g_cover;                   /* 连拍组封面 */
static int g_last_disp_logged = -99;
static int g_shown;
static volatile int g_scope_page;
static int g_up_swallow;
static volatile int g_enlarged;
static int g_rendered_enlarged;
static unsigned g_seen_sig, g_seen_ms, g_rendered_sig, g_last_ms;
static const volatile uint8_t *g_rendered_buf;
static int g_rendered_color;
static unsigned g_logged_imgw;
static unsigned g_logged_seq = ~0u;
static int g_portrait;                 /* 当前缓冲是竖拍（见 pb_active_buf） */
static int g_tp_grab, g_tp_down_x, g_tp_down_y, g_tp_moved;
static unsigned g_tp_down_ms;
static volatile int g_tap_pending, g_dbl_tap_req;
static volatile unsigned g_tap_ms;
static unsigned g_cur_w = WV_SM_W, g_cur_h = WV_SM_H;
static uint16_t g_cnt[WV_MAX_W][WV_MAX_H];
static uint16_t g_img[A7R3_FB_OVL_MAX_PIXELS];
static uint16_t g_shp_img[SHP_W * SHP_H];
static int g_shp_shown;

static void wave_reset_touch_state(void)
{
    g_enlarged = 0;
    g_rendered_enlarged = 0;
    g_tp_grab = 0;
    g_tap_pending = 0;
    g_dbl_tap_req = 0;
    a7r3_dsb();
}

static int pb_wave_in_hit(int x, int y)
{
    if (g_enlarged)
        return 1;
    return x >= WV_X - 4 && x < WV_X + (int)WV_SM_W + 4 &&
           y >= WV_Y - 4 && y < WV_Y + (int)WV_SM_H + 4;
}

static int disp_now(void);

static int pb_wave_key_cb(unsigned code, unsigned status)
{
    if (code != A7R3_KEY_UP)
        return 0;
    if (status == 0u) {
        if (g_up_swallow) {
            g_up_swallow = 0;
            return 1;
        }
        return 0;
    }
    if (status == 1u && g_mode != 0 && a7r3_pb_focus_in_playback() &&
        !a7r3_pb_focus_in_group_cover() && !a7r3_pb_focus_is_movie() &&
        disp_now() == DISP_NO_INFO) {
        /*
         * A non-navigation key (for example the playback delete button) may
         * have opened a native confirmation dialog.  The focus module keeps
         * the reticle suppressed while that dialog covers the photo; do not
         * let the first UP press be consumed to open the scope page, otherwise
         * the dialog never receives the key and the waveform / focus / score
         * overlays pop up over the confirmation first.
         */
        if (a7r3_fb_pb_box_is_suppressed()) {
            g_up_swallow = 0;
            a7r3_dsb();
            return 0;
        }
        if (!g_scope_page) {
            g_scope_page = 1;
            g_up_swallow = 1;
            a7r3_dsb();
            return 1;
        }
        g_scope_page = 0;
        g_up_swallow = 0;
        a7r3_dsb();
        a7r3_fb_overlay_hide();
        a7r3_fb_badge_hide();
        g_shp_shown = 0;
        a7r3_fb_overlay_pump();
        wave_reset_touch_state();
        return 0;
    }
    return 0;
}

static int pb_wave_touch_cb(int x, int y, int phase, unsigned ms)
{
    if (!a7r3_pb_focus_in_playback()) {
        g_tp_grab = 0;
        return a7r3_lv_wave_handle_touch((unsigned)phase, x, y, ms);
    }
    a7r3_lv_wave_clear_grab();
    if (!g_shown || g_mode == 0 || g_cover) {
        g_tp_grab = 0;
        return 0;
    }
    if (phase == 1) {
        if (!pb_wave_in_hit(x, y)) {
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
    if (phase == 2) {
        int dx = x - g_tp_down_x;
        int dy = y - g_tp_down_y;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx > WV_TAP_MOVE || dy > WV_TAP_MOVE)
            g_tp_moved = 1;
        return 1;
    }
    /* phase == 0: touch up/cancel */
    g_tp_grab = 0;
    if (!g_tp_moved && (unsigned)(ms - g_tp_down_ms) <= WV_TAP_MAX_MS) {
        if (g_tap_pending && (unsigned)(ms - g_tap_ms) <= WV_DBL_MS) {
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

void a7r3_pb_wave_set_mode(int mode)
{
    g_mode = (mode < 0 || mode >= A7R3_PB_WAVE_MODE_COUNT) ? 0 : mode;
    a7r3_dsb();
}

int a7r3_pb_wave_get_mode(void) { return g_mode; }

int a7r3_pb_wave_is_enlarged(void)
{
    return (g_shown && g_enlarged) ? 1 : 0;
}

/* 同步撤掉叠加层：必须在原生界面开始绘制之前（原生用 GPU 混合画半透明层，会改写我们的像素，之后就清不干净）。 */
static void wave_force_hide(void)
{
    a7r3_fb_overlay_hide();
    a7r3_fb_overlay_pump();
    wave_reset_touch_state();
}

void a7r3_pb_wave_note_layout(void *self, int dev, int mode)
{
    if (dev == 2) {
        g_self = self;
        g_last_layout = mode;
        if (mode != DISP_NO_INFO) {
            g_scope_page = 0;
            wave_force_hide();                  /* 正在切到信息页/直方图页：先撤 */
        }
    }
}

/* 在 GetDispType 钩子里转发：2 = 连拍组封面 */
void a7r3_pb_wave_note_group_type(int t)
{
    if (t == 2) {
        g_cover = 1;
        wave_force_hide();
    } else {
        g_cover = 0;
    }
}

/* 当前回放 DISP 档（布局对象 +0x118 实时值，拿不到时用最后一次钩子值）。 */
static int disp_now(void)
{
    void *s = g_self;
    if (s && a7r3_pm_readable((const char *)s + LAYOUT_DISP_OFF, 4))
        return *(const volatile int *)((const char *)s + LAYOUT_DISP_OFF);
    return g_last_layout;
}

/* 回放平面当前显示的缓冲（映射内的指针），不是回放缓冲则 NULL。
 * 回放图可能出现在 VPH 块 +0x200 或 +0x500：横拍时两者指向同一缓冲；竖拍（机身横持）时 +0x200 指向真正显示的缓冲
 * （实测 0x3b000180），+0x500 仍留着旧缓冲。所以优先取 +0x200（须在缓冲环内），否则取 +0x500。
 * 信息页以外（直方图页）+0x200 是 640x480 的 UI 平面，不在缓冲环内，自然落到 +0x500。 */
static const volatile uint8_t *pb_buf_from_block(unsigned ctrl_off, unsigned base_off)
{
    unsigned ctrl = g_vph[ctrl_off / 4u];
    unsigned base = g_vph[base_off / 4u];
    unsigned long start = (unsigned long)(base & ~0xfffu);   /* base 低 12 位随画幅变，数据从页对齐的缓冲起点开始 */

    if (!(ctrl & 2u))
        return NULL;
    if (start < MAP_PHYS || start + BUF_BYTES > MAP_PHYS + MAP_LEN)
        return NULL;
    return g_pb + (start - MAP_PHYS);
}

static const volatile uint8_t *pb_active_buf(void)
{
    const volatile uint8_t *p;

    if (!g_vph || !g_pb)
        return NULL;
    p = pb_buf_from_block(VPH_VID_CTRL0, VPH_VID_BASE0);
    if (p) {
        g_portrait = g_vph[VPH_VID_W0 / 4u] >= PORTRAIT_W0_MIN;
        return p;
    }
    g_portrait = 0;
    return pb_buf_from_block(VPH_VID_CTRL, VPH_VID_BASE);
}

/* 128 个稀疏点的哈希，用于判断照片是否换了 / 解码是否还在变。 */
static unsigned pb_signature(const volatile uint8_t *buf)
{
    unsigned k, sig = 0;
    for (k = 0; k < 128u; k++) {
        unsigned y = (k * 131u + 17u) % PB_PIC_H;
        unsigned x = (k * 397u + 31u) % 1080u;      /* 各画幅都包含的左 1080 列 */
        sig = sig * 31u + buf[(unsigned long)y * PB_STRIDE + x * 2u + 1u];
    }
    return sig;
}

/* 画面所在列区间 [*x0,*x1)：回放缓冲 1920 列里，画面外的列是残留垃圾（可能是随机噪声，也可能是逐行相同的横条纹）。
 * 画面块的「水平相邻像素差」和「上下相邻行差」均值都很小（实测 <=6），垃圾块至少一个方向很大（实测 >=39），
 * 所以任一方向 > SPAN_NOISE_T 就算垃圾块；两端连续 >= SPAN_MIN_RUN 块才算垃圾带。
 * 16:9=1920、4:3=1440、3:2=1616、1:1=1080 列靠左（3:2 已在两帧上验证；其余比例按同样规则，需实测）。 */
/* 画面所在列区间 [*x0,*x1)。回放缓冲 1920 列里，画面只占一部分：
 *  - 横拍 3:2/4:3：靠左（1616/1440 列），其右是垃圾或上一张的残图；
 *  - 竖拍（机身横持）：居中放在 4:3 画框 [240,1680) 里，照片 720 列居中，两侧是纯黑边，画框外是垃圾（抓图确认）。
 * 步骤：(1) 两端连续 >=SPAN_MIN_RUN 块「垃圾块」（上下行差或水平差均值>SPAN_NOISE_T，画面块实测<=6，垃圾>=39）
 * 去掉，得到画框；(2) 画框两端都没垃圾时，看候选宽度 1080/1440/1616 处有没有贯穿全高的强接缝（实测 61~109，其余<=3）；
 * (3) 仅竖拍（寄存器判定，见 PORTRAIT_W0_MIN；横拍的黑天空和黑边无法区分，绝不做这一步）：在整行里找两侧等宽的一对纯黑段（采样全 0），夹在中间的部分按列精修，得到照片本体。
 * 显示管线里与画幅相关的寄存器不能用来推宽度（4:3 照片的缓冲实测也是整幅 1920 列）。 */
static unsigned pb_seam_strength(const volatile uint8_t *buf, unsigned c)
{
    unsigned long sum = 0;
    unsigned y;

    for (y = 0; y < PB_PIC_H; y += 3u) {        /* 恒 360 行 */
        const volatile uint8_t *row = buf + (unsigned long)y * PB_STRIDE;
        int d = (int)row[(c - 1u) * 2u + 1u] - (int)row[c * 2u + 1u];
        sum += (unsigned long)(d < 0 ? -d : d);
    }
    return (unsigned)sum;                       /* 360 行之和，阈值见 SEAM_SUM_T */
}

/* 单列是否纯黑（24 个采样行：最大-最小<=1 且均值<=2，实测黑边是精确的 0）。 */
static int pb_col_is_bar(const volatile uint8_t *buf, unsigned x)
{
    unsigned sum = 0, y;
    int mn = 255, mx = 0;

    for (y = 10; y < PB_PIC_H; y += 45u) {
        int v = buf[(unsigned long)y * PB_STRIDE + x * 2u + 1u];
        sum += (unsigned)v;
        if (v < mn) mn = v;
        if (v > mx) mx = v;
    }
    return (mx - mn) <= 1 && sum <= 2u * 24u;
}

static void pb_detect_span_img(const volatile uint8_t *buf, unsigned *x0, unsigned *x1)
{
    static const unsigned cand[3] = { 1080u, 1440u, 1616u };
    unsigned char noisy[PB_BUF_W / SPAN_BLK], bar[PB_BUF_W / SPAN_BLK];
    unsigned b, lo, hi, fx0, fx1, best = 0, best_s = 0, k;

    for (b = 0; b < PB_BUF_W / SPAN_BLK; b++) {
        unsigned long sx = 0, sy = 0, sum = 0;
        unsigned nx = 0, ny = 0, n = 0, y, x;
        int mn = 255, mx = 0;
        for (y = 10; y + 1u < PB_PIC_H; y += 45u) {
            const volatile uint8_t *row = buf + (unsigned long)y * PB_STRIDE;
            const volatile uint8_t *row2 = row + PB_STRIDE;
            for (x = b * SPAN_BLK; x < (b + 1u) * SPAN_BLK; x++) {
                int v = row[x * 2u + 1u];
                int d = v - (int)row2[x * 2u + 1u];
                sy += (unsigned long)(d < 0 ? -d : d);
                ny++;
                sum += (unsigned long)v;
                n++;
                if (v < mn) mn = v;
                if (v > mx) mx = v;
                if (x + 1u < (b + 1u) * SPAN_BLK) {
                    d = v - (int)row[(x + 1u) * 2u + 1u];
                    sx += (unsigned long)(d < 0 ? -d : d);
                    nx++;
                }
            }
        }
        noisy[b] = (nx && sx > (unsigned long)SPAN_NOISE_T * nx) || (ny && sy > (unsigned long)SPAN_NOISE_T * ny);
        bar[b] = (mx - mn) <= 1 && sum <= 2ul * n;
    }

    /* (1) 去掉两端垃圾带 */
    lo = 0;
    while (lo < PB_BUF_W / SPAN_BLK && noisy[lo])
        lo++;
    hi = PB_BUF_W / SPAN_BLK;
    while (hi > lo && noisy[hi - 1u])
        hi--;
    fx0 = (lo >= SPAN_MIN_RUN) ? lo * SPAN_BLK : 0u;
    fx1 = ((PB_BUF_W / SPAN_BLK - hi) >= SPAN_MIN_RUN) ? hi * SPAN_BLK : PB_BUF_W;
    if (lo >= PB_BUF_W / SPAN_BLK || fx1 <= fx0 + 160u) {   /* 全是垃圾或太窄：不可信，用默认 3:2 */
        *x0 = 0;
        *x1 = PB_PIC_W_DEF;
        return;
    }

    /* (2) 两端都没垃圾带：找画面/残图接缝 */
    if (fx0 == 0u && fx1 == PB_BUF_W) {
        for (k = 0; k < 3u; k++) {
            unsigned sv = pb_seam_strength(buf, cand[k]);
            if (sv > best_s) { best_s = sv; best = cand[k]; }
        }
        if (best_s >= SEAM_SUM_T)
            fx1 = best;
    }

    /* (3) 竖拍的纯黑边：找「居中的一对」连续纯黑块段，夹在中间的就是照片本体。
     * 纯黑 = 采样点全为 0（实测黑边是精确的 0）。画框外可能是上一张的残图（不一定是噪点），
     * 所以不能只在画框内找；条件：每段 >=8 块，照片宽 160..1100，两侧黑边等宽（差<=64，画框位置会变，不一定居中于 960）。 */
    if (g_portrait) {
        unsigned rs[8], re[8], nr = 0, i, bb = 0;
        int found = 0;

        while (bb < PB_BUF_W / SPAN_BLK && nr < 8u) {
            if (bar[bb]) {
                unsigned e = bb;
                while (e < PB_BUF_W / SPAN_BLK && bar[e])
                    e++;
                if (e - bb >= 8u) {
                    rs[nr] = bb;
                    re[nr] = e;
                    nr++;
                }
                bb = e;
            } else {
                bb++;
            }
        }
        for (i = 0; i + 1u < nr; i++) {
            unsigned c0 = re[i] * SPAN_BLK;             /* 照片首块起点 */
            unsigned c1 = rs[i + 1u] * SPAN_BLK;        /* 右黑边首块起点 */
            unsigned lw = c0 - rs[i] * SPAN_BLK;        /* 左黑边宽 */
            unsigned rw = re[i + 1u] * SPAN_BLK - c1;   /* 右黑边宽 */
            unsigned x;

            if (c1 < c0 + 160u || c1 > c0 + 1100u)
                continue;
            if (lw + 64u < rw || rw + 64u < lw)         /* 照片在画框里居中：两侧黑边应等宽 */
                continue;
            x = c0;                                     /* 左：首个非黑列 */
            while (x < c0 + SPAN_BLK && pb_col_is_bar(buf, x))
                x++;
            fx0 = x;
            x = c1;                                     /* 右：最后一个非黑列之后 */
            while (x > c1 - SPAN_BLK && pb_col_is_bar(buf, x - 1u))
                x--;
            fx1 = x;
            found = 1;
            break;
        }
        if (!found || fx1 < fx0 + PORTRAIT_MIN_W) {     /* 找不到（照片太黑，黑边和天空分不开）：用实测的常见位置 */
            fx0 = 592u;
            fx1 = 1328u;
        }
    }
    *x0 = fx0;
    *x1 = fx1;
    {
        unsigned mw, mh, mr, mo, sq;
        sq = a7r3_pb_focus_main_info(&mw, &mh, &mr, &mo);
        if (fx1 - fx0 != g_logged_imgw || sq != g_logged_seq) {
            g_logged_imgw = fx1 - fx0;
            g_logged_seq = sq;
            a7r3_log_hex("SDK_PBWAVE_CB_SEQ=", sq);
            a7r3_log_hex("SDK_PBWAVE_CB_W=", mw);
            a7r3_log_hex("SDK_PBWAVE_CB_H=", mh);
            a7r3_log_hex("SDK_PBWAVE_CB_ROT=", mr);
            a7r3_log_hex("SDK_PBWAVE_CB_ORIENT=", mo);
            a7r3_log_hex("SDK_PBWAVE_PORTRAIT=", (unsigned)g_portrait);
            a7r3_log_hex("SDK_PBWAVE_PICX0=", fx0);
            a7r3_log_hex("SDK_PBWAVE_PICW=", fx1 - fx0);
            a7r3_log_hex("SDK_PBWAVE_SEAM=", best_s / 360u);
        }
    }
}

/* 无符号除法（无 libgcc，不用 __aeabi_uidiv）；一次渲染调用一次，32 步移位相减足够。 */
static unsigned wave_udiv(unsigned num, unsigned den)
{
    unsigned q = 0u, r = 0u;
    int b;

    if (den == 0u)
        return 0u;
    for (b = 31; b >= 0; b--) {
        r = (r << 1) | ((num >> (unsigned)b) & 1u);
        if (r >= den) {
            r -= den;
            q |= 1u << (unsigned)b;
        }
    }
    return q;
}

/* 画面所在列区间：优先用回放回调给的照片真实像素尺寸和旋转（实测 3:2=7952x5304，16:9=7952x4472，
 * APS-C 3:2=5168x3448，4:3=7072x5304；竖拍 rot=3 且尺寸不变），按 1080 行高等比算宽度，
 * 横拍靠左，竖拍在 1920 列里居中。取不到可信尺寸才退回画面内容判断（该判断在黑天空等照片上会错）。 */
static int pb_span_from_cb(unsigned *x0, unsigned *x1)
{
    unsigned mw, mh, mr, mo, n, d, w;
    int portrait;

    (void)a7r3_pb_focus_main_info(&mw, &mh, &mr, &mo);
    if (mw < 1000u || mh < 1000u || mw > 20000u || mh > 20000u)
        return 0;
    portrait = (mr & 1u) != 0u;                 /* rot 1/3 = 竖拍（实测 3） */
    n = portrait ? mh : mw;
    d = portrait ? mw : mh;
    w = wave_udiv(PB_PIC_H * n, d);
    if (w > PB_BUF_W)
        w = PB_BUF_W;
    w &= ~7u;
    if (w < 160u)
        return 0;
    *x0 = portrait ? ((PB_BUF_W - w) >> 1) : 0u;
    *x1 = *x0 + w;
    return 1;
}

static void pb_detect_span(const volatile uint8_t *buf, unsigned *x0, unsigned *x1)
{
    if (pb_span_from_cb(x0, x1)) {
        unsigned mw, mh, mr, mo, sq = a7r3_pb_focus_main_info(&mw, &mh, &mr, &mo);
        if (sq != g_logged_seq || *x1 - *x0 != g_logged_imgw) {
            g_logged_seq = sq;
            g_logged_imgw = *x1 - *x0;
            a7r3_log_hex("SDK_PBWAVE_CBSPAN_ROT=", mr);
            a7r3_log_hex("SDK_PBWAVE_CBSPAN_X0=", *x0);
            a7r3_log_hex("SDK_PBWAVE_CBSPAN_W=", *x1 - *x0);
        }
        return;
    }
    pb_detect_span_img(buf, x0, x1);
}

#define PB_BG_PX    A7R3_RGBA4444(0x0, 0x0, 0x0, 0xB)
#define PB_GRID_PX  A7R3_RGBA4444(0x6, 0x6, 0x6, 0xC)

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
    if (lum <= 13u)  return A7R3_RGBA4444(9,  0, 13, a); /* 0-5%:   Purple (deep crush) */
    if (lum <= 38u)  return A7R3_RGBA4444(0,  3, 14, a); /* 5-15%:  Deep Blue */
    if (lum <= 64u)  return A7R3_RGBA4444(0, 10, 14, a); /* 15-25%: Cyan-Blue */
    if (lum <= 97u)  return A7R3_RGBA4444(4,  4,  4, a); /* 25-38%: Dark Gray */
    if (lum <= 117u) return A7R3_RGBA4444(2, 13,  3, a); /* 38-46%: Green (18% / SL3 41% mid-gray) */
    if (lum <= 138u) return A7R3_RGBA4444(8,  8,  8, a); /* 46-54%: Mid Gray */
    if (lum <= 168u) return A7R3_RGBA4444(15, 8, 10, a); /* 54-66%: Pink (skin tone 55-65% IRE) */
    if (lum <= 204u) return A7R3_RGBA4444(12, 12, 12, a); /* 66-80%: Light Gray */
    if (lum <= 235u) return A7R3_RGBA4444(15, 13,  1, a); /* 80-92%: Yellow (highlight warn) */
    return A7R3_RGBA4444(15, 1, 1, a);                   /* 92-100%: Red (clipping) */
}

static uint16_t false_color_lut(unsigned lum)
{
    return false_color_lut_a(lum, 0xFu);
}

static void pb_clear_cnt(unsigned w, unsigned h)
{
    unsigned c, r;

    for (c = 0; c < w; c++)
        for (r = 0; r < h; r++)
            g_cnt[c][r] = 0;
}

static void pb_draw_border(uint16_t grid)
{
    unsigned c, r;
    unsigned w = g_cur_w, h = g_cur_h;

    for (c = 0; c < w; c++) {
        g_img[c] = grid;
        g_img[(h - 1u) * w + c] = grid;
    }
    for (r = 0; r < h; r++) {
        g_img[r * w] = grid;
        g_img[r * w + w - 1u] = grid;
    }
}

static void pb_draw_horiz_line_row(unsigned x_start, unsigned x_end, unsigned py,
                                   uint16_t bg, uint16_t col, unsigned step)
{
    unsigned c;
    unsigned w = g_cur_w;

    for (c = x_start; c < x_end; c += step) {
        if (g_img[py * w + c] == bg)
            g_img[py * w + c] = col;
    }
}

static void pb_draw_horiz_grid(unsigned x_start, unsigned x_end, uint16_t bg, uint16_t grid)
{
    unsigned k;
    unsigned h = g_cur_h;

    for (k = 0; k < 5u; k++) {
        unsigned py = (k * (h - 1u)) >> 2;
        pb_draw_horiz_line_row(x_start, x_end, py, bg, grid, 2u);
    }
}

static void pb_build_x_edges(uint16_t *xs, unsigned px0, unsigned pw, unsigned ncols)
{
    unsigned step_fp = wave_udiv(pw << 16, ncols);
    unsigned acc = 0u;
    unsigned i;

    for (i = 0u; i < ncols; i++) {
        xs[i] = (uint16_t)(px0 + (acc >> 16));
        acc += step_fp;
    }
    xs[ncols] = (uint16_t)(px0 + pw);
}

static inline void pb_acc_lum_row(unsigned c, unsigned lum, int enlarged)
{
    if (enlarged) {
        unsigned r = (lum * 5u) >> 2;          /* 0..255 -> 0..318，每 4 级补 1 行消除横条空隙 */
        g_cnt[c][r]++;
        if ((lum & 3u) == 3u && r + 1u < g_cur_h)
            g_cnt[c][r + 1u]++;
    } else {
        g_cnt[c][lum >> 1]++;
    }
}

/* 3x5 微型点阵字体：每行低 3 位（bit2=左, bit0=右） */
static void pb_glyph3x5_rows(char ch, unsigned char rows[5])
{
    static const unsigned char d[10][5] = {
        {7, 5, 5, 5, 7}, /* 0 */
        {2, 6, 2, 2, 7}, /* 1 */
        {7, 1, 7, 4, 7}, /* 2 */
        {7, 1, 7, 1, 7}, /* 3 */
        {5, 5, 7, 1, 1}, /* 4 */
        {7, 4, 7, 1, 7}, /* 5 */
        {7, 4, 7, 5, 7}, /* 6 */
        {7, 1, 2, 2, 2}, /* 7 */
        {7, 5, 7, 5, 7}, /* 8 */
        {7, 5, 7, 1, 7}, /* 9 */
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
    case 'S': rows[0]=7; rows[1]=4; rows[2]=7; rows[3]=1; rows[4]=7; break;
    default:  for (r = 0u; r < 5u; r++) rows[r] = 0; break;
    }
}

static unsigned pb_isqrt32(unsigned n)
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

static void pb_photo_osd_rect(unsigned pw, unsigned *ox, unsigned *oy, unsigned *dw, unsigned *dh)
{
    if (pw * A7R3_FB_H >= PB_PIC_H * A7R3_FB_W) {
        *dw = A7R3_FB_W;
        *dh = wave_udiv(A7R3_FB_W * PB_PIC_H, pw);
        if (*dh < 1u) *dh = 1u;
        if (*dh > A7R3_FB_H) *dh = A7R3_FB_H;
        *ox = 0u;
        *oy = (A7R3_FB_H - *dh) >> 1;
    } else {
        *dh = A7R3_FB_H;
        *dw = wave_udiv(A7R3_FB_H * pw, PB_PIC_H);
        if (*dw < 1u) *dw = 1u;
        if (*dw > A7R3_FB_W) *dw = A7R3_FB_W;
        *ox = (A7R3_FB_W - *dw) >> 1;
        *oy = 0u;
    }
}

static int pb_calc_focus_sharpness(const volatile uint8_t *buf, unsigned px0, unsigned pw)
{
    int fx, fy;
    unsigned ox, oy, dw, dh;
    unsigned ux, uy, sum_sq = 0u, rms, score;
    int dx, dy;

    if (!a7r3_pb_focus_get_point(&fx, &fy))
        return -1;
    pb_photo_osd_rect(pw, &ox, &oy, &dw, &dh);
    if (fx < (int)ox) fx = (int)ox;
    else if (fx >= (int)(ox + dw)) fx = (int)(ox + dw - 1u);
    if (fy < (int)oy) fy = (int)oy;
    else if (fy >= (int)(oy + dh)) fy = (int)(oy + dh - 1u);

    ux = px0 + wave_udiv((unsigned)(fx - (int)ox) * pw, dw);
    uy = wave_udiv((unsigned)(fy - (int)oy) * PB_PIC_H, dh);
    if (ux < px0 + 34u) ux = px0 + 34u;
    if (ux + 34u >= px0 + pw) ux = px0 + pw - 35u;
    if (uy < 34u) uy = 34u;
    if (uy + 34u >= PB_PIC_H) uy = PB_PIC_H - 35u;
    if (ux < px0 + 2u || uy < 2u || ux + 2u >= px0 + pw || uy + 2u >= PB_PIC_H)
        return -1;

    for (dy = -32; dy < 32; dy += 2) {
        unsigned ry = (unsigned)((int)uy + dy);
        const volatile uint8_t *rm = buf + (unsigned long)(ry - 1u) * PB_STRIDE;
        const volatile uint8_t *r0 = buf + (unsigned long)ry * PB_STRIDE;
        const volatile uint8_t *rp = buf + (unsigned long)(ry + 1u) * PB_STRIDE;
        for (dx = -32; dx < 32; dx += 2) {
            unsigned rx = (unsigned)((int)ux + dx);
            int gx = (int)r0[(rx + 1u) * 2u + 1u] - (int)r0[(rx - 1u) * 2u + 1u];
            int gy = (int)rp[rx * 2u + 1u] - (int)rm[rx * 2u + 1u];
            sum_sq += (unsigned)(gx * gx + gy * gy);
        }
    }
    rms = pb_isqrt32(sum_sq >> 10);
    score = rms * 2u;
    if (score > 99u) score = 99u;
    return (int)score;
}

static void pb_draw_glyph_buf(uint16_t *dst, int w, int h, int x, int y, int sc, char ch, uint16_t fg)
{
    unsigned char rows[5];
    int r, c, dy, dx;

    pb_glyph3x5_rows(ch, rows);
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
                        dst[(unsigned)(yy + 1) * (unsigned)w + (unsigned)(xx + 1)] = A7R3_RGBA4444(0, 0, 0, 0xF);
                    dst[(unsigned)yy * (unsigned)w + (unsigned)xx] = fg;
                }
            }
        }
    }
}

static void pb_draw_glyph_s(int x, int y, int sc, char ch, uint16_t fg)
{
    pb_draw_glyph_buf(g_img, (int)g_cur_w, (int)g_cur_h, x, y, sc, ch, fg);
}

static int pb_str_s_width(const char *s, int sc)
{
    int w = 0;
    while (*s) {
        if (sc == 1 && *s == '.')
            w += 3;
        else
            w += 4 * sc;
        s++;
    }
    return w > 0 ? w - sc : 0;
}

static int pb_draw_str_buf(uint16_t *dst, int w, int h, int x, int y, int sc, const char *s, uint16_t fg)
{
    while (*s) {
        if (sc == 1 && *s == '.') {
            pb_draw_glyph_buf(dst, w, h, x - 1, y, 1, '.', fg);
            x += 3;
        } else {
            pb_draw_glyph_buf(dst, w, h, x, y, sc, *s, fg);
            x += 4 * sc;
        }
        s++;
    }
    return x;
}

static int pb_draw_str_s(int x, int y, int sc, const char *s, uint16_t fg)
{
    return pb_draw_str_buf(g_img, (int)g_cur_w, (int)g_cur_h, x, y, sc, s, fg);
}

static void pb_format_pct1(char *out, char prefix, unsigned t10)
{
    unsigned pos = 0u;
    unsigned w = t10 / 10u;
    unsigned f = t10 % 10u;

    out[pos++] = prefix;
    if (w >= 100u) {
        out[pos++] = '1';
        out[pos++] = '0';
        out[pos++] = '0';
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

static void pb_format_uint(char *out, char prefix, unsigned v)
{
    unsigned pos = 0u;

    if (prefix)
        out[pos++] = prefix;
    if (v >= 100u) {
        out[pos++] = (char)('0' + (v / 100u) % 10u);
        out[pos++] = (char)('0' + (v / 10u) % 10u);
    } else if (v >= 10u) {
        out[pos++] = (char)('0' + (v / 10u));
    }
    out[pos++] = (char)('0' + (v % 10u));
    out[pos] = '\0';
}

static void pb_render_luma(const volatile uint8_t *buf, unsigned px0, unsigned pw, int enlarged)
{
    static const uint16_t ire41_col = A7R3_RGBA4444(2,  9, 7, 0xD);
    static const uint16_t ire70_col = A7R3_RGBA4444(10, 7, 2, 0xD);
    static const uint16_t lbl_col   = A7R3_RGBA4444(11, 11, 11, 0xF);
    uint16_t xs[WV_BG_W + 1u];
    unsigned w = g_cur_w, h = g_cur_h;
    unsigned rstep = enlarged ? 4u : ROW_STEP;
    unsigned cstep = enlarged ? 1u : COL_STEP;
    unsigned gain  = enlarged ? 3u : 2u;
    int t_sc       = enlarged ? 2  : 1;
    unsigned c, r, y;
    unsigned total = 0, hi_clip = 0, lo_clip = 0, max_lum = 0;

    pb_build_x_edges(xs, px0, pw, w);
    pb_clear_cnt(w, h);
    for (y = 3; y < PB_PIC_H; y += rstep) {
        const volatile uint8_t *row = buf + (unsigned long)y * PB_STRIDE;
        for (c = 0; c < w; c++) {
            unsigned x0 = xs[c];
            unsigned x1 = xs[c + 1u];
            unsigned x;
            for (x = x0; x < x1; x += cstep) {
                unsigned lum = row[x * 2u + 1u];
                pb_acc_lum_row(c, lum, enlarged);
                total++;
                if (lum > max_lum) max_lum = lum;
                if (lum >= 250u) hi_clip++;
                else if (lum <= 5u) lo_clip++;
            }
        }
    }

    for (r = 0; r < h; r++) {
        unsigned py = h - 1u - r;
        for (c = 0; c < w; c++) {
            unsigned n = g_cnt[c][r];
            uint16_t px = PB_BG_PX;
            if (n) {
                unsigned g = 4u + n * gain;
                if (g > 15u) g = 15u;
                px = A7R3_RGBA4444(g, g, g, 0xF);
            }
            g_img[py * w + c] = px;
        }
    }
    pb_draw_horiz_grid(0u, w, PB_BG_PX, PB_GRID_PX);
    /* 41% (S-Log3 中灰) 与 70% (肤色高光) 参考虚线 */
    pb_draw_horiz_line_row(1u, w - 1u, enlarged ? 188u : 75u, PB_BG_PX, ire41_col, 3u);
    pb_draw_horiz_line_row(1u, w - 1u, enlarged ?  96u : 38u, PB_BG_PX, ire70_col, 3u);
    pb_draw_border(PB_GRID_PX);

    /* 左侧 IRE 刻度数字 */
    if (enlarged) {
        pb_draw_str_s(6,   6, 2, "100", lbl_col);
        pb_draw_str_s(6,  90, 2, "70",  A7R3_RGBA4444(13, 10, 4, 0xF));
        pb_draw_str_s(6, 182, 2, "41",  A7R3_RGBA4444(5,  13, 10, 0xF));
        pb_draw_str_s(6, 304, 2, "0",   lbl_col);
    } else {
        pb_draw_str_s(3,   3, 1, "100", lbl_col);
        pb_draw_str_s(3,  35, 1, "70",  A7R3_RGBA4444(13, 10, 4, 0xF));
        pb_draw_str_s(3,  72, 1, "41",  A7R3_RGBA4444(5,  13, 10, 0xF));
        pb_draw_str_s(3, 120, 1, "0",   lbl_col);
    }

    if (total > 0u) {
        unsigned hi_t10 = wave_udiv(hi_clip * 1000u, total);
        unsigned lo_t10 = wave_udiv(lo_clip * 1000u, total);
        unsigned pk_ire = wave_udiv(max_lum * 100u + 127u, 255u);
        char s_hi[10], s_lo[10], s_pk[8];
        int rx = (int)w - (enlarged ? 6 : 3);
        int ty = enlarged ? 6 : 3;
        int gap = enlarged ? 8 : 4;
        uint16_t hi_col = (hi_t10 >= 10u) ? A7R3_RGBA4444(15, 4, 4, 0xF) : lbl_col;
        uint16_t lo_col = (lo_t10 >= 10u) ? A7R3_RGBA4444(4, 10, 15, 0xF) : lbl_col;

        pb_format_pct1(s_hi, 'H', hi_t10);
        pb_format_pct1(s_lo, 'L', lo_t10);
        pb_format_uint(s_pk, 'P', pk_ire);
        rx -= pb_str_s_width(s_pk, t_sc);
        pb_draw_str_s(rx, ty, t_sc, s_pk, A7R3_RGBA4444(15, 14, 10, 0xF));
        rx -= gap + pb_str_s_width(s_lo, t_sc);
        pb_draw_str_s(rx, ty, t_sc, s_lo, lo_col);
        rx -= gap + pb_str_s_width(s_hi, t_sc);
        pb_draw_str_s(rx, ty, t_sc, s_hi, hi_col);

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

static void pb_render_parade(const volatile uint8_t *buf, unsigned px0, unsigned pw, int enlarged)
{
    uint16_t xs[213];
    unsigned w = g_cur_w, h = g_cur_h;
    unsigned pw_panel = enlarged ? 212u : 84u;
    unsigned x_g0 = 1u + pw_panel + 1u;
    unsigned x_b0 = x_g0 + pw_panel + 1u;
    unsigned rstep = enlarged ? 4u : ROW_STEP;
    unsigned cstep = enlarged ? 1u : COL_STEP;
    unsigned gain  = enlarged ? 3u : 2u;
    int t_sc       = enlarged ? 2  : 1;
    unsigned i, y, r, c;

    pb_build_x_edges(xs, px0, pw, pw_panel);
    pb_clear_cnt(w, h);
    for (y = 3; y < PB_PIC_H; y += rstep) {
        const volatile uint8_t *row = buf + (unsigned long)y * PB_STRIDE;
        for (i = 0u; i < pw_panel; i++) {
            unsigned x0 = xs[i];
            unsigned x1 = xs[i + 1u];
            unsigned x;
            for (x = x0; x < x1; x += cstep) {
                unsigned xe = x & ~1u;
                unsigned lum = row[x * 2u + 1u];
                unsigned u = row[xe * 2u];
                unsigned v = row[xe * 2u + 2u];
                unsigned rv, gv, bv;
                uyvy_to_rgb((int)lum, (int)u, (int)v, &rv, &gv, &bv);
                pb_acc_lum_row(1u + i,   rv, enlarged);
                pb_acc_lum_row(x_g0 + i, gv, enlarged);
                pb_acc_lum_row(x_b0 + i, bv, enlarged);
            }
        }
    }

    for (r = 0; r < h; r++) {
        unsigned py = h - 1u - r;
        for (c = 0; c < w; c++) {
            unsigned n = g_cnt[c][r];
            uint16_t px = PB_BG_PX;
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
    pb_draw_horiz_grid(1u, w - 1u, PB_BG_PX, PB_GRID_PX);
    for (r = 1u; r < h - 1u; r++) {
        g_img[r * w + x_g0 - 1u] = PB_GRID_PX;
        g_img[r * w + x_b0 - 1u] = PB_GRID_PX;
    }
    pb_draw_str_s(enlarged ? 6 : 3,                     enlarged ? 6 : 3, t_sc, "R", A7R3_RGBA4444(15, 4, 4, 0xF));
    pb_draw_str_s((int)x_g0 + (enlarged ? 5 : 2),       enlarged ? 6 : 3, t_sc, "G", A7R3_RGBA4444(4, 15, 4, 0xF));
    pb_draw_str_s((int)x_b0 + (enlarged ? 5 : 2),       enlarged ? 6 : 3, t_sc, "B", A7R3_RGBA4444(5, 8, 15, 0xF));
    pb_draw_border(PB_GRID_PX);
}

static void pb_vec_box(int cx, int cy, int half_x, int rad_box, uint16_t px)
{
    int dy, dx;
    int w = (int)g_cur_w, h = (int)g_cur_h;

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

static void pb_render_wave_vec(const volatile uint8_t *buf, unsigned px0, unsigned pw, int enlarged)
{
    static const struct { int dx; int dy; uint16_t col; } targets[6] = {
        { -12, -43, A7R3_RGBA4444(14,  3,  3, 0xF) }, /* R  */
        {  31, -34, A7R3_RGBA4444(13,  3, 13, 0xF) }, /* Mg */
        {  43,   9, A7R3_RGBA4444( 3,  6, 15, 0xF) }, /* B  */
        {  12,  43, A7R3_RGBA4444( 3, 13, 14, 0xF) }, /* Cy */
        { -31,  34, A7R3_RGBA4444( 3, 14,  3, 0xF) }, /* G  */
        { -43,  -9, A7R3_RGBA4444(14, 13,  2, 0xF) }, /* Yl */
    };
    uint16_t xs[320];
    unsigned w = g_cur_w, h = g_cur_h;
    unsigned half = w >> 1;                    /* 128 or 320 */
    unsigned wf_cols = half - 1u;              /* 127 or 319 */
    int vcx = (int)half + ((int)half >> 1);    /* 192 or 480 */
    int vcy = (int)(h >> 1);                   /* 64  or 160 */
    int vscale = enlarged ? 290 : 116;         /* 290/256 ~= 2.5 * 116/256 */
    unsigned rstep = enlarged ? 4u : ROW_STEP;
    unsigned cstep = enlarged ? 1u : COL_STEP;
    unsigned gain  = enlarged ? 3u : 2u;
    int t_sc       = enlarged ? 2  : 1;
    unsigned i, y, r, c;
    int k;

    pb_build_x_edges(xs, px0, pw, wf_cols);
    pb_clear_cnt(w, h);
    for (y = 3; y < PB_PIC_H; y += rstep) {
        const volatile uint8_t *row = buf + (unsigned long)y * PB_STRIDE;
        for (i = 0u; i < wf_cols; i++) {
            unsigned x0 = xs[i];
            unsigned x1 = xs[i + 1u];
            unsigned x;
            for (x = x0; x < x1; x += cstep) {
                unsigned xe = x & ~1u;
                unsigned lum = row[x * 2u + 1u];
                int cb = (int)row[xe * 2u] - 128;
                int cr = (int)row[xe * 2u + 2u] - 128;
                int vx = vcx + ((cb * vscale) >> 8);
                int vy = vcy - ((cr * vscale) >> 8);
                pb_acc_lum_row(1u + i, lum, enlarged);
                if (vx < (int)half + 1) vx = (int)half + 1;
                if (vx > (int)w - 2)    vx = (int)w - 2;
                if (vy < 1)             vy = 1;
                if (vy > (int)h - 2)    vy = (int)h - 2;
                g_cnt[(unsigned)vx][(unsigned)vy]++;
            }
        }
    }

    /* Left half: Luma Waveform (white) */
    for (r = 0; r < h; r++) {
        unsigned py = h - 1u - r;
        for (c = 0; c < half; c++) {
            unsigned n = g_cnt[c][r];
            uint16_t px = PB_BG_PX;
            if (n) {
                unsigned g = 4u + n * gain;
                if (g > 15u) g = 15u;
                px = A7R3_RGBA4444(g, g, g, 0xF);
            }
            g_img[py * w + c] = px;
        }
    }
    pb_draw_horiz_grid(1u, half, PB_BG_PX, PB_GRID_PX);
    pb_draw_horiz_line_row(1u, half, enlarged ? 188u : 75u, PB_BG_PX, A7R3_RGBA4444(2,  9, 7, 0xD), 3u);
    pb_draw_horiz_line_row(1u, half, enlarged ?  96u : 38u, PB_BG_PX, A7R3_RGBA4444(10, 7, 2, 0xD), 3u);
    pb_draw_str_s(enlarged ? 6 : 3, enlarged ?  90 : 35, t_sc, "70", A7R3_RGBA4444(13, 10, 4, 0xF));
    pb_draw_str_s(enlarged ? 6 : 3, enlarged ? 182 : 72, t_sc, "41", A7R3_RGBA4444(5,  13, 10, 0xF));

    /* Right half: Vectorscope graticule + skin line + targets + trace */
    {
        int d2_min = enlarged ? 20592 : 3306;  /* r=144 (20736) vs r=58 (3364) */
        int d2_max = enlarged ? 21025 : 3422;
        for (r = 1u; r < h - 1u; r++) {
            int dy = (int)r - vcy;
            for (c = half + 1u; c < w - 1u; c++) {
                int dx = (int)c - vcx;
                int d2 = dx * dx + dy * dy;
                uint16_t px = PB_BG_PX;
                if (d2 >= d2_min && d2 <= d2_max)
                    px = PB_GRID_PX;
                else if ((dy == 0 && (c & 1u) == 0u) || (dx == 0 && (r & 1u) == 0u))
                    px = PB_GRID_PX;
                g_img[r * w + c] = px;
            }
        }
    }
    /* Skin-tone I-line */
    for (k = 2; k <= (enlarged ? 120 : 48); k += 2) {
        int sx = vcx - ((41 * k) >> 6);
        int sy = vcy - k;
        g_img[(unsigned)sy * w + (unsigned)sx] = A7R3_RGBA4444(13, 8, 2, 0xF);
    }
    for (k = 0; k < 6; k++) {
        int tx = enlarged ? ((targets[k].dx * 5) >> 1) : targets[k].dx;
        int ty = enlarged ? ((targets[k].dy * 5) >> 1) : targets[k].dy;
        pb_vec_box(vcx + tx, vcy + ty, (int)half, enlarged ? 2 : 1, targets[k].col);
    }
    if (enlarged) {
        pb_draw_glyph_s(436,  30, 2, 'R', targets[0].col);
        pb_draw_glyph_s(564,  52, 2, 'M', targets[1].col);
        pb_draw_glyph_s(596, 174, 2, 'B', targets[2].col);
        pb_draw_glyph_s(514, 268, 2, 'C', targets[3].col);
        pb_draw_glyph_s(386, 246, 2, 'G', targets[4].col);
        pb_draw_glyph_s(352, 126, 2, 'Y', targets[5].col);
    } else {
        pb_draw_glyph_s(175,  13, 1, 'R', targets[0].col);
        pb_draw_glyph_s(226,  22, 1, 'M', targets[1].col);
        pb_draw_glyph_s(239,  71, 1, 'B', targets[2].col);
        pb_draw_glyph_s(206, 108, 1, 'C', targets[3].col);
        pb_draw_glyph_s(155,  99, 1, 'G', targets[4].col);
        pb_draw_glyph_s(141,  51, 1, 'Y', targets[5].col);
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
        g_img[r * w + half] = PB_GRID_PX;
    pb_draw_border(PB_GRID_PX);
}

static void pb_render_false_color(const volatile uint8_t *buf, unsigned px0, unsigned pw)
{
    uint16_t sx_tbl[242];
    uint16_t sy_tbl[126];
    unsigned w = g_cur_w, h = g_cur_h;
    unsigned tw = wave_udiv(126u * pw, PB_PIC_H);
    unsigned tx0, step_x, step_y, step_ire, acc, i, tx, ty, r, c;

    if (tw < 32u) tw = 32u;
    if (tw > 242u) tw = 242u;
    tx0 = 1u + ((242u - tw) >> 1);

    for (r = 0u; r < h; r++)
        for (c = 0u; c < w; c++)
            g_img[r * w + c] = PB_BG_PX;

    step_x = wave_udiv(pw << 16, tw);
    acc = 0u;
    for (tx = 0u; tx < tw; tx++) {
        unsigned sx = px0 + (acc >> 16);
        if (sx >= px0 + pw) sx = px0 + pw - 1u;
        sx_tbl[tx] = (uint16_t)sx;
        acc += step_x;
    }

    step_y = wave_udiv(PB_PIC_H << 16, 126u);
    acc = 0u;
    for (ty = 0u; ty < 126u; ty++) {
        unsigned sy = acc >> 16;
        if (sy >= PB_PIC_H) sy = PB_PIC_H - 1u;
        sy_tbl[ty] = (uint16_t)sy;
        acc += step_y;
    }

    for (ty = 0u; ty < 126u; ty++) {
        const volatile uint8_t *row = buf + (unsigned long)sy_tbl[ty] * PB_STRIDE;
        uint16_t *dst = g_img + (1u + ty) * w + tx0;
        for (tx = 0u; tx < tw; tx++) {
            unsigned lum = row[(unsigned)sx_tbl[tx] * 2u + 1u];
            dst[tx] = false_color_lut(lum);
        }
    }

    /* Right-side IRE legend bar (c = 246..253) */
    step_ire = wave_udiv(255u << 16, 125u);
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
        g_img[r * w + 244u] = PB_GRID_PX;
    pb_draw_border(PB_GRID_PX);
}

static void pb_render_false_color_aligned(const volatile uint8_t *buf, unsigned px0, unsigned pw)
{
    uint16_t sx_tbl[313];
    uint16_t sy_tbl[240];
    unsigned w = g_cur_w, h = g_cur_h;     /* 320x240 -> scale=2 -> 640x480 */
    unsigned ox, oy, dw, dh, c, r, i, step_ire, acc;

    pb_photo_osd_rect(pw, &ox, &oy, &dw, &dh);

    for (c = 0u; c < 313u; c++) {
        unsigned osd_x = c * 2u;
        if (osd_x >= ox && osd_x < ox + dw) {
            unsigned sx = px0 + wave_udiv((osd_x - ox) * pw, dw);
            if (sx >= px0 + pw) sx = px0 + pw - 1u;
            sx_tbl[c] = (uint16_t)sx;
        } else {
            sx_tbl[c] = 0xffffu;
        }
    }
    for (r = 0u; r < h; r++) {
        unsigned osd_y = r * 2u;
        if (osd_y >= oy && osd_y < oy + dh) {
            unsigned sy = wave_udiv((osd_y - oy) * PB_PIC_H, dh);
            if (sy >= PB_PIC_H) sy = PB_PIC_H - 1u;
            sy_tbl[r] = (uint16_t)sy;
        } else {
            sy_tbl[r] = 0xffffu;
        }
    }

    for (r = 0u; r < h; r++) {
        uint16_t *dst = g_img + r * w;
        if (sy_tbl[r] == 0xffffu) {
            for (c = 0u; c < 313u; c++)
                dst[c] = 0u;
        } else {
            const volatile uint8_t *row = buf + (unsigned long)sy_tbl[r] * PB_STRIDE;
            for (c = 0u; c < 313u; c++) {
                if (sx_tbl[c] == 0xffffu)
                    dst[c] = 0u;
                else
                    dst[c] = false_color_lut_a(row[(unsigned)sx_tbl[c] * 2u + 1u], 0x9u);
            }
        }
        dst[313] = PB_GRID_PX;
        dst[319] = PB_GRID_PX;
    }

    step_ire = wave_udiv(255u << 16, 239u);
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
}

static void pb_update_sharpness_badge(const volatile uint8_t *buf, unsigned px0, unsigned pw, int hide_only)
{
    int shp, sw, sx, fill, r, c;
    char s_shp[8];
    uint16_t scol;

    if (hide_only) {
        if (g_shp_shown) {
            a7r3_fb_badge_hide();
            g_shp_shown = 0;
        }
        return;
    }

    shp = pb_calc_focus_sharpness(buf, px0, pw);
    if (shp < 0) {
        if (g_shp_shown) {
            a7r3_fb_badge_hide();
            g_shp_shown = 0;
        }
        return;
    }

    for (r = 0; r < (int)SHP_H; r++) {
        for (c = 0; c < (int)SHP_W; c++) {
            int border = (r == 0 || r == (int)SHP_H - 1 || c == 0 || c == (int)SHP_W - 1);
            g_shp_img[(unsigned)r * SHP_W + (unsigned)c] =
                border ? PB_GRID_PX : A7R3_RGBA4444(0, 0, 0, 0xD);
        }
    }

    scol = (shp < 20) ? A7R3_RGBA4444(15, 4, 4, 0xF) :
           (shp < 50) ? A7R3_RGBA4444(15, 13, 2, 0xF) :
                        A7R3_RGBA4444(4, 15, 5, 0xF);
    pb_format_uint(s_shp, 'S', (unsigned)shp);
    sw = pb_str_s_width(s_shp, 3);
    sx = 129 - sw;
    pb_draw_str_buf(g_shp_img, (int)SHP_W, (int)SHP_H, sx, 4, 3, s_shp, scol);

    fill = (shp * 72) / 99;
    for (r = 7; r <= 16; r++) {
        for (c = 0; c < 72; c++) {
            g_shp_img[(unsigned)r * SHP_W + (unsigned)(7 + c)] =
                (c < fill) ? scol : A7R3_RGBA4444(4, 4, 4, 0xF);
        }
    }

    if (a7r3_fb_badge_set(SHP_X, SHP_Y, (int)SHP_W, (int)SHP_H, g_shp_img) == 0)
        g_shp_shown = 1;
}

static void pb_render(const volatile uint8_t *buf, int mode, int enlarged)
{
    unsigned px0, px1, pw;

    if (!enlarged) {
        g_cur_w = WV_SM_W;
        g_cur_h = WV_SM_H;
    } else if (mode == A7R3_PB_WAVE_FALSE_COLOR) {
        g_cur_w = FC_BG_W;
        g_cur_h = FC_BG_H;
    } else {
        g_cur_w = WV_BG_W;
        g_cur_h = WV_BG_H;
    }

    pb_detect_span(buf, &px0, &px1);
    pw = px1 - px0;
    switch (mode) {
    case A7R3_PB_WAVE_PARADE:
        pb_render_parade(buf, px0, pw, enlarged);
        break;
    case A7R3_PB_WAVE_WAVE_VEC:
        pb_render_wave_vec(buf, px0, pw, enlarged);
        break;
    case A7R3_PB_WAVE_FALSE_COLOR:
        if (enlarged)
            pb_render_false_color_aligned(buf, px0, pw);
        else
            pb_render_false_color(buf, px0, pw);
        break;
    default:
        pb_render_luma(buf, px0, pw, enlarged);
        break;
    }
    pb_update_sharpness_badge(buf, px0, pw, (enlarged && mode == A7R3_PB_WAVE_FALSE_COLOR));
}

int a7r3_pb_wave_install(void)
{
    int fd;
    void *m;

    if (g_pb)
        return 0;
    fd = a7r3_open("/dev/mem", A7R3_O_RDONLY, 0);
    if (fd < 0) {
        a7r3_log_str("SDK_PBWAVE=NO_DEVMEM\n");
        return -1;
    }
    m = a7r3_mmap2(NULL, MAP_LEN, A7R3_PROT_READ, A7R3_MAP_SHARED, fd, MAP_PHYS >> 12);
    g_pb = ((unsigned long)m >= 0xfffff000UL || !m) ? NULL : (const uint8_t *)m;
    m = a7r3_mmap2(NULL, 0x1000, A7R3_PROT_READ, A7R3_MAP_SHARED, fd, VPH_PAGE_PA >> 12);
    g_vph = ((unsigned long)m >= 0xfffff000UL || !m) ? NULL : (const uint32_t *)m;
    a7r3_close(fd);
    if (!g_pb || !g_vph) {
        a7r3_log_str("SDK_PBWAVE=MMAP_FAIL\n");
        if (g_pb)  a7r3_munmap((void *)g_pb, MAP_LEN);
        if (g_vph) a7r3_munmap((void *)g_vph, 0x1000);
        g_pb = NULL;
        g_vph = NULL;
        return -2;
    }
    a7r3_input_set_touch_intercept_cb(pb_wave_touch_cb);
    a7r3_input_set_pbwave_key_cb(pb_wave_key_cb);
    a7r3_log_str("SDK_PBWAVE_OK\n");
    return 0;
}

int a7r3_pb_wave_is_ready(void)
{
    return g_pb != NULL && g_vph != NULL;
}

static void wave_hide(void)
{
    if (g_shown || g_shp_shown) {
        a7r3_fb_overlay_hide();
        a7r3_fb_badge_hide();
        a7r3_fb_overlay_pump();
        g_shown = 0;
        g_shp_shown = 0;
        a7r3_log_str("SDK_PBWAVE_HIDE\n");
    }
    wave_reset_touch_state();
}

void a7r3_pb_wave_tick(void)
{
    unsigned now, sig;
    const volatile uint8_t *buf;
    int dn, cur_mode, cur_enl;

    if (!g_pb)
        return;
    a7r3_fb_overlay_pump();
    now = a7r3_now_ms();
    dn = disp_now();
    if (dn != g_last_disp_logged) {
        g_last_disp_logged = dn;
        a7r3_log_hex("SDK_PBWAVE_DISP=", (unsigned)dn);
    }

    if (!a7r3_pb_focus_in_playback())
        g_scope_page = 0;

    buf = pb_active_buf();
    /* 只在：开启 + 独立示波器页(DISP_NO_INFO 后一档) + 单张回放 + 非连拍封面 + 非视频 时显示；否则撤掉 */
    if (g_mode == 0 || !g_scope_page || g_cover || buf == NULL || dn != DISP_NO_INFO ||
        !a7r3_pb_focus_in_playback() || a7r3_pb_focus_in_group_cover() ||
        a7r3_pb_focus_is_movie() || a7r3_fb_pb_box_is_suppressed()) {
        wave_hide();
        return;
    }

    if (g_shown) {
        if (g_dbl_tap_req) {
            g_dbl_tap_req = 0;
            g_tap_pending = 0;
            g_enlarged = !g_enlarged;
            a7r3_dsb();
        } else if (g_tap_pending && (unsigned)(now - g_tap_ms) >= WV_DBL_MS) {
            int next_m = g_mode + 1;
            g_tap_pending = 0;
            if (next_m >= A7R3_PB_WAVE_MODE_COUNT)
                next_m = 1;
            g_mode = next_m;
            a7r3_dsb();
        }
    } else {
        g_tap_pending = 0;
        g_dbl_tap_req = 0;
    }

    cur_mode = g_mode;
    cur_enl = g_enlarged;
    {
        unsigned mw, mh, mr, mo;
        sig = pb_signature(buf) ^ (a7r3_pb_focus_main_info(&mw, &mh, &mr, &mo) * 2654435761u);   /* 回调序号变（换图）也要重画 */
    }
    if (sig != g_seen_sig || buf != g_rendered_buf) {
        if (sig != g_seen_sig)
            g_seen_ms = now;
        g_seen_sig = sig;
    }
    if (g_shown && sig == g_rendered_sig && buf == g_rendered_buf &&
        g_rendered_color == cur_mode && g_rendered_enlarged == cur_enl &&
        (unsigned)(now - g_last_ms) < REFRESH_MS)
        return;
    if ((unsigned)(now - g_seen_ms) < SETTLE_MS)
        return;                                 /* 画面还在变（翻页/解码中），等稳定再画 */

    pb_render(buf, cur_mode, cur_enl);
    if (g_cover || a7r3_pb_focus_is_movie())
        return;                                 /* 渲染期间切到了封面或视频 */
    if ((cur_enl || !g_shown) && a7r3_fb_pb_box_is_active())
        a7r3_fb_pb_box_hide();                  /* 放大隐藏焦点框；初次出现先撤掉焦点框再画叠加层 */
    {
        int is_fc_big = (cur_enl && cur_mode == A7R3_PB_WAVE_FALSE_COLOR);
        int ox = cur_enl ? 0 : WV_X;
        int oy = is_fc_big ? 0 : (cur_enl ? WV_BIG_Y : WV_Y);
        int sc = is_fc_big ? 2 : 1;
        if (a7r3_fb_overlay_set_scaled(ox, oy, (int)g_cur_w, (int)g_cur_h, sc, g_img) == 0) {
            if (!g_shown)
                a7r3_log_hex("SDK_PBWAVE_SHOW ms=", a7r3_now_ms() - now);
            g_shown = 1;
            g_rendered_sig = sig;
            g_rendered_buf = buf;
            g_rendered_color = cur_mode;
            g_rendered_enlarged = cur_enl;
            g_last_ms = now;
            a7r3_fb_overlay_pump();
        }
    }
}

void a7r3_pb_wave_remove(void)
{
    a7r3_input_set_pbwave_key_cb(NULL);
    a7r3_input_set_touch_intercept_cb(NULL);
    a7r3_fb_overlay_hide();
    a7r3_fb_badge_hide();
    a7r3_fb_overlay_pump();
    g_shown = 0;
    g_shp_shown = 0;
    wave_reset_touch_state();
    a7r3_nanosleep_ms(300);
    if (g_pb)  a7r3_munmap((void *)g_pb, MAP_LEN);
    if (g_vph) a7r3_munmap((void *)g_vph, 0x1000);
    g_pb = NULL;
    g_vph = NULL;
}
