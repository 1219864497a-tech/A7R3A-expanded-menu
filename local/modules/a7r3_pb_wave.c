/* 见 a7r3_pb_wave.h。
 * 已验证（硬件，抓图）：回放缓冲 UYVY 1920x1080、行距 3840B、Y 在奇数字节、3:2 画面 1616 列靠左；VPH +0x500 ctrl bit1
 *   置位且 +0x520 为 0x3a800600 / 0x3ac00600 交替（翻页切换）；DISP=十字键上，布局对象 +0x118：信息页=0、直方图页=2、
 *   无UI=1；信息页的 OSD 只有顶栏和底部参数/日期，上半部为空。
 * 本文件的叠加显示与翻页刷新需硬件实测。 */
#include "a7r3_pb_wave.h"
#include "a7r3_sys.h"
#include "a7r3_fb.h"
#include "a7r3_draw.h"
#include "a7r3_pb_focus.h"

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

#define DISP_INFO       0                      /* 信息页（直方图页=2，无UI=1） */
#define LAYOUT_DISP_OFF 0x118u

#define WV_W            A7R3_FB_OVL_MAX_W      /* 256 列 */
#define WV_H            A7R3_FB_OVL_MAX_H      /* 128 级，每级 2 个 Y 值 */
#define WV_X            8
#define WV_Y            312                    /* 日期行顶部约 y=447，波形占 312..439，紧贴其上方 */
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
static unsigned g_seen_sig, g_seen_ms, g_rendered_sig, g_last_ms;
static const volatile uint8_t *g_rendered_buf;
static int g_rendered_color;
static unsigned g_logged_imgw;
static unsigned g_logged_seq = ~0u;
static int g_portrait;                 /* 当前缓冲是竖拍（见 pb_active_buf） */
static uint16_t g_cnt[WV_W][WV_H];
static uint16_t g_img[WV_W * WV_H];

void a7r3_pb_wave_set_mode(int mode)
{
    g_mode = (mode < 0 || mode >= A7R3_PB_WAVE_MODE_COUNT) ? 0 : mode;
    a7r3_dsb();
}

int a7r3_pb_wave_get_mode(void) { return g_mode; }

/* 同步撤掉叠加层：必须在原生界面开始绘制之前（原生用 GPU 混合画半透明层，会改写我们的像素，之后就清不干净）。 */
static void wave_force_hide(void)
{
    a7r3_fb_overlay_hide();
    a7r3_fb_overlay_pump();
}

void a7r3_pb_wave_note_layout(void *self, int dev, int mode)
{
    if (dev == 2) {
        g_self = self;
        g_last_layout = mode;
        if (mode != DISP_INFO)
            wave_force_hide();                  /* 正在切到直方图页/无UI：先撤 */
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

static void pb_render(const volatile uint8_t *buf, int color)
{
    unsigned px0, px1, pw;

    static const uint16_t bg   = A7R3_RGBA4444(0, 0, 0, 0xB);
    static const uint16_t grid = A7R3_RGBA4444(0x6, 0x6, 0x6, 0xC);
    unsigned c, r, y, k;

    pb_detect_span(buf, &px0, &px1);
    pw = px1 - px0;
    for (c = 0; c < WV_W; c++)
        for (r = 0; r < WV_H; r++)
            g_cnt[c][r] = 0;

    for (y = 3; y < PB_PIC_H; y += ROW_STEP) {
        const volatile uint8_t *row = buf + (unsigned long)y * PB_STRIDE;
        for (c = 0; c < WV_W; c++) {
            unsigned x0 = px0 + (c * pw) / WV_W;
            unsigned x1 = px0 + ((c + 1u) * pw) / WV_W;
            unsigned x;
            for (x = x0; x < x1; x += COL_STEP) {
                unsigned lum = row[x * 2u + 1u];
                g_cnt[c][lum >> 1]++;
            }
        }
    }

    for (r = 0; r < WV_H; r++) {
        unsigned py = WV_H - 1u - r;            /* 亮在上 */
        for (c = 0; c < WV_W; c++) {
            unsigned n = g_cnt[c][r];
            uint16_t px = bg;
            if (n) {
                unsigned g = 4u + n * 2u;
                if (g > 15u) g = 15u;
                if (color == A7R3_PB_WAVE_WHITE)
                    px = A7R3_RGBA4444(g, g, g, 0xF);
                else
                    px = A7R3_RGBA4444(g > 11u ? g - 8u : 1u, g, g > 11u ? g - 6u : 2u, 0xF);
            }
            g_img[py * WV_W + c] = px;
        }
    }
    /* 刻度线：0 / 25% / 50% / 75% / 100% 亮度，只画在空位上 */
    for (k = 0; k < 5u; k++) {
        unsigned py = (k * (WV_H - 1u)) / 4u;
        for (c = 0; c < WV_W; c += 2u)
            if (g_img[py * WV_W + c] == bg)
                g_img[py * WV_W + c] = grid;
    }
    /* 外框 */
    for (c = 0; c < WV_W; c++) {
        g_img[c] = grid;
        g_img[(WV_H - 1u) * WV_W + c] = grid;
    }
    for (r = 0; r < WV_H; r++) {
        g_img[r * WV_W] = grid;
        g_img[r * WV_W + WV_W - 1u] = grid;
    }
}

int a7r3_pb_wave_install(void)
{
    int fd;
    void *m;

    if (g_pb)
        return 0;
    fd = a7r3_open("/dev/mem", A7R3_O_RDONLY | A7R3_O_SYNC, 0);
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
    a7r3_log_str("SDK_PBWAVE_OK\n");
    return 0;
}

static void wave_hide(void)
{
    if (g_shown) {
        a7r3_fb_overlay_hide();
        a7r3_fb_overlay_pump();
        g_shown = 0;
        a7r3_log_str("SDK_PBWAVE_HIDE\n");
    }
}

void a7r3_pb_wave_tick(void)
{
    unsigned now, sig;
    const volatile uint8_t *buf;
    int dn;

    if (!g_pb)
        return;
    a7r3_fb_overlay_pump();
    now = a7r3_now_ms();
    dn = disp_now();
    if (dn != g_last_disp_logged) {
        g_last_disp_logged = dn;
        a7r3_log_hex("SDK_PBWAVE_DISP=", (unsigned)dn);
    }

    buf = pb_active_buf();
    /* 只在：开启 + 单张回放（无菜单/放大）+ 信息页 时显示；否则撤掉 */
    if (g_mode == 0 || g_cover || buf == NULL || dn != DISP_INFO || !a7r3_pb_focus_in_playback() ||
        a7r3_pb_focus_in_group_cover()) {
        wave_hide();
        return;
    }

    {
        unsigned mw, mh, mr, mo;
        sig = pb_signature(buf) ^ (a7r3_pb_focus_main_info(&mw, &mh, &mr, &mo) * 2654435761u);   /* 回调序号变（换图）也要重画 */
    }
    if (sig != g_seen_sig || buf != g_rendered_buf) {
        if (sig != g_seen_sig)
            g_seen_ms = now;
        g_seen_sig = sig;
    }
    if (g_shown && sig == g_rendered_sig && buf == g_rendered_buf && g_rendered_color == g_mode &&
        (unsigned)(now - g_last_ms) < REFRESH_MS)
        return;
    if ((unsigned)(now - g_seen_ms) < SETTLE_MS)
        return;                                 /* 画面还在变（翻页/解码中），等稳定再画 */

    pb_render(buf, g_mode);
    if (g_cover)
        return;                                 /* 渲染期间切到了封面 */
    if (a7r3_fb_overlay_set(WV_X, WV_Y, (int)WV_W, (int)WV_H, g_img) == 0) {
        if (!g_shown)
            a7r3_log_hex("SDK_PBWAVE_SHOW ms=", a7r3_now_ms() - now);
        g_shown = 1;
        g_rendered_sig = sig;
        g_rendered_buf = buf;
        g_rendered_color = g_mode;
        g_last_ms = now;
        a7r3_fb_overlay_pump();
    }
}

void a7r3_pb_wave_remove(void)
{
    a7r3_fb_overlay_hide();
    a7r3_fb_overlay_pump();
    g_shown = 0;
    a7r3_nanosleep_ms(300);
    if (g_pb)  a7r3_munmap((void *)g_pb, MAP_LEN);
    if (g_vph) a7r3_munmap((void *)g_vph, 0x1000);
    g_pb = NULL;
    g_vph = NULL;
}
