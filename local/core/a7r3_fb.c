#include "a7r3_fb.h"
#include "a7r3_draw.h"
#include "a7r3_pb_focus.h"
#include "a7r3_sys.h"

#define BAND_COUNT   60u
#define BAND_BYTES   10240u
#define BAND_WORDS   2560u
#define BAND_SAMPLES 32u
#define BAND_STEP    79u

typedef int (*ioctl_fn)(int fd, unsigned long req, unsigned long arg);

static int g_mem_fd = -1;
static void *g_ren_map;
static void *g_flip_map;
static volatile uint16_t *g_ren_va;
static volatile uint16_t *g_flip_va;
static volatile uint16_t *g_flip_vb;
static int g_fb_ok;

static uint16_t g_pack_morton[A7R3_FB_PIXELS];
static uint16_t g_pack_linear[A7R3_FB_PIXELS];
static uint16_t g_saved_linear[A7R3_FB_PIXELS];
static uint16_t g_saved_morton[A7R3_FB_PIXELS];
static volatile int g_pack_ready;
static volatile int g_saved_ready;
static volatile int g_guard_active;

static volatile unsigned long *g_ioctl_got;
static ioctl_fn g_orig_ioctl;
static int g_ioctl_installed_once;
static volatile unsigned g_ioh_calls;
static volatile unsigned g_ioh_repairs;

#define PA_RING_SZ 16u
static volatile unsigned long g_pa_ring[PA_RING_SZ];
static volatile unsigned g_pa_head;
static volatile unsigned g_pa_tail;
static volatile unsigned g_pa_budget;

#define PB_PX_MAX 640u
#define PB_SUPPRESS_GRACE_MS 300u  /* keep the reticle hidden briefly after a key
                                    * press even when nothing was drawn over it */
struct pb_px {
    uint16_t x;
    uint16_t y;
    uint16_t orig;
    uint16_t drawn;
};

static struct pb_px g_pb_px[PB_PX_MAX];
static volatile unsigned g_pb_px_cnt;
static volatile int g_pb_box_active;
static volatile int g_pb_in_ioctl;
static volatile int g_pb_updating;
static volatile int g_pb_stamp_abort;   /* hide() asks in-flight stamp to stop */
static volatile int g_pb_suppress;      /* a non-nav key may open a native dialog */
static volatile unsigned g_pb_suppress_ms;
static int g_pb_cur_cx = -1;
static int g_pb_cur_cy = -1;
static int g_pb_cur_hw = -1;
static int g_pb_cur_hh = -1;
static int g_pb_cur_style = -1;

static void blit32(volatile void *dst_p, const void *src_p, unsigned bytes)
{
    volatile uint32_t *d = (volatile uint32_t *)dst_p;
    const uint32_t *s = (const uint32_t *)src_p;
    unsigned n = bytes >> 4;

    while (n--) {
        uint32_t w0 = s[0], w1 = s[1], w2 = s[2], w3 = s[3];
        d[0] = w0;
        d[1] = w1;
        d[2] = w2;
        d[3] = w3;
        s += 4;
        d += 4;
    }
    a7r3_dsb();
}

static unsigned repair_surface_bands(volatile void *dst_p, const void *src_p)
{
    volatile uint32_t *d = (volatile uint32_t *)dst_p;
    const uint32_t *s = (const uint32_t *)src_p;
    unsigned b, k, fixed = 0;

    if (!g_guard_active || !g_pack_ready || !dst_p)
        return 0;
    for (b = 0; b < BAND_COUNT; b++) {
        unsigned base = b * BAND_WORDS;
        unsigned col_off = (b * 13u) & 63u;
        int dirty = 0;
        for (k = 0; k < BAND_SAMPLES; k++) {
            unsigned idx = base + k * BAND_STEP + col_off;
            if (d[idx] != s[idx]) {
                dirty = 1;
                break;
            }
        }
        if (dirty) {
            if (!g_guard_active)
                return fixed;
            blit32((volatile void *)(d + base), (const void *)(s + base), BAND_BYTES);
            fixed++;
        }
    }
    return fixed;
}

static unsigned repair_band_exact(volatile void *dst_p, const void *src_p, unsigned b)
{
    volatile uint32_t *d = (volatile uint32_t *)dst_p + b * BAND_WORDS;
    const uint32_t *s = (const uint32_t *)src_p + b * BAND_WORDS;
    unsigned i;

    if (!g_guard_active || !g_pack_ready || !dst_p)
        return 0;
    for (i = 0; i < BAND_WORDS; i++) {
        if (d[i] != s[i]) {
            if (!g_guard_active)
                return 0;
            blit32((volatile void *)d, (const void *)s, BAND_BYTES);
            return 1;
        }
    }
    return 0;
}

int a7r3_fb_open(void)
{
    if (g_fb_ok)
        return 0;
    if (g_mem_fd < 0) {
        g_mem_fd = a7r3_open("/dev/mem", A7R3_O_RDWR_SYNC, 0);
        if (g_mem_fd < 0)
            return -1;
    }
    if (!g_ren_map) {
        g_ren_map = a7r3_mmap2(NULL, 0x98000, A7R3_PROT_READ | A7R3_PROT_WRITE,
                               A7R3_MAP_SHARED, g_mem_fd, A7R3_PA_RENDER >> 12);
        if (!g_ren_map)
            return -2;
        g_ren_va = (volatile uint16_t *)((uintptr_t)g_ren_map + (A7R3_PA_RENDER & 0xfffUL));
    }
    if (!g_flip_map) {
        g_flip_map = a7r3_mmap2(NULL, 0x200000, A7R3_PROT_READ | A7R3_PROT_WRITE,
                                A7R3_MAP_SHARED, g_mem_fd, 0x23A00000UL >> 12);
        if (!g_flip_map)
            return -3;
        g_flip_va = (volatile uint16_t *)((uintptr_t)g_flip_map + (A7R3_PA_FLIP_A - 0x23A00000UL));
        g_flip_vb = (volatile uint16_t *)((uintptr_t)g_flip_map + (A7R3_PA_FLIP_B - 0x23A00000UL));
    }
    g_fb_ok = 1;
    return 0;
}

void a7r3_fb_close(void)
{
    /* Do not unmap the display rings after the ioctl hook has ever been
     * installed.  Restoring the GOT does not prove that no native thread is
     * still inside ioctl_hook_fn; a short sleep is not a quiescence guarantee
     * and unmapping under such a caller would be a use-after-free.  The .so is
     * never unloaded before a cold boot, so keeping a few MiB mapped is the
     * safe choice.  Failed opens before any hook was installed still clean up. */
    if (g_ioctl_installed_once) {
        a7r3_log_str("SDK_FB_CLOSE_KEEPMAP=1\n");
        return;
    }
    g_guard_active = 0;
    g_pack_ready = 0;
    a7r3_dsb();
    if (g_ren_map) {
        a7r3_munmap(g_ren_map, 0x98000);
        g_ren_map = NULL;
        g_ren_va = NULL;
    }
    if (g_flip_map) {
        a7r3_munmap(g_flip_map, 0x200000);
        g_flip_map = NULL;
        g_flip_va = NULL;
        g_flip_vb = NULL;
    }
    if (g_mem_fd >= 0) {
        a7r3_close(g_mem_fd);
        g_mem_fd = -1;
    }
    g_fb_ok = 0;
}

void a7r3_fb_pack_frame(const uint16_t *lin_rgba4444)
{
    unsigned x, y;
    if (!lin_rgba4444)
        return;
    g_pack_ready = 0;
    a7r3_dsb();
    for (y = 0; y < A7R3_FB_H; y++) {
        unsigned yy = (A7R3_FB_H - 1u) - y;
        unsigned rowbase = (yy >> 3) * (A7R3_FB_W >> 3);
        const uint16_t *srow = &lin_rgba4444[y * A7R3_FB_W];
        uint16_t *drow = &g_pack_linear[y * A7R3_FB_W];
        for (x = 0; x < A7R3_FB_W; x++) {
            uint16_t px = srow[x];
            unsigned z = (x & 1u) | ((yy & 1u) << 1) | ((x & 2u) << 1) |
                         ((yy & 2u) << 2) | ((x & 4u) << 2) | ((yy & 4u) << 3);
            drow[x] = px;
            g_pack_morton[(rowbase + (x >> 3)) * 64u + z] = px;
        }
    }
    a7r3_dsb();
    g_pack_ready = 1;
}

void a7r3_fb_present_full(void)
{
    if (!g_pack_ready || a7r3_fb_open() != 0)
        return;
    blit32(g_flip_va, g_pack_linear, A7R3_FB_BYTES);
    blit32(g_flip_vb, g_pack_linear, A7R3_FB_BYTES);
    blit32(g_ren_va, g_pack_morton, A7R3_FB_BYTES);
}

void a7r3_fb_blit_rect(int x0, int y0, int w, int h,
                       const uint16_t *src_rgba4444, int src_stride)
{
    int x, y;
    int x1, y1;

    if (!src_rgba4444 || w <= 0 || h <= 0 || a7r3_fb_open() != 0)
        return;
    x1 = x0 + w;
    y1 = y0 + h;
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > (int)A7R3_FB_W)
        x1 = (int)A7R3_FB_W;
    if (y1 > (int)A7R3_FB_H)
        y1 = (int)A7R3_FB_H;

    for (y = y0; y < y1; y++) {
        const uint16_t *srow = src_rgba4444 + y * src_stride;
        unsigned dst_off = (unsigned)y * A7R3_FB_W;
        for (x = x0; x < x1; x++) {
            uint16_t px = srow[x];
            g_flip_va[dst_off + (unsigned)x] = px;
            g_flip_vb[dst_off + (unsigned)x] = px;
            g_ren_va[a7r3_morton_index((unsigned)x, (unsigned)y)] = px;
        }
    }
    a7r3_dsb();
}

int a7r3_fb_grab_native(uint16_t *dst_lin)
{
    unsigned i, sum = 0;
    if (!dst_lin || a7r3_fb_open() != 0)
        return -1;
    a7r3_dsb();
    for (i = 0; i < A7R3_FB_PIXELS; i++) {
        uint16_t px = g_flip_va[i];
        dst_lin[i] = px;
        sum += px;
    }
    return sum ? 0 : -2;
}

void a7r3_fb_restore_native(const uint16_t *src_lin)
{
    if (!src_lin)
        return;
    a7r3_fb_pack_frame(src_lin);
    a7r3_fb_present_full();
}

int a7r3_fb_save_native(uint16_t *dst_lin_opt)
{
    unsigned i, sum = 0, x, y;
    if (a7r3_fb_open() != 0)
        return -1;
    g_saved_ready = 0;
    a7r3_dsb();
    for (i = 0; i < A7R3_FB_PIXELS; i++) {
        uint16_t px = g_flip_va[i];
        g_saved_linear[i] = px;
        if (dst_lin_opt)
            dst_lin_opt[i] = px;
        sum += px;
    }
    if (!sum)
        return -2;
    for (y = 0; y < A7R3_FB_H; y++) {
        unsigned yy = (A7R3_FB_H - 1u) - y;
        unsigned rowbase = (yy >> 3) * (A7R3_FB_W >> 3);
        const uint16_t *srow = &g_saved_linear[y * A7R3_FB_W];
        for (x = 0; x < A7R3_FB_W; x++) {
            unsigned z = (x & 1u) | ((yy & 1u) << 1) | ((x & 2u) << 1) |
                         ((yy & 2u) << 2) | ((x & 4u) << 2) | ((yy & 4u) << 3);
            g_saved_morton[(rowbase + (x >> 3)) * 64u + z] = srow[x];
        }
    }
    a7r3_dsb();
    g_saved_ready = 1;
    a7r3_dsb();
    return 0;
}

void a7r3_fb_restore_saved(void)
{
    if (!g_saved_ready || !g_fb_ok)
        return;
    blit32(g_flip_va, g_saved_linear, A7R3_FB_BYTES);
    blit32(g_flip_vb, g_saved_linear, A7R3_FB_BYTES);
    blit32(g_ren_va, g_saved_morton, A7R3_FB_BYTES);
    g_saved_ready = 0;
    a7r3_dsb();
}

unsigned a7r3_fb_repair_tick(void)
{
    static unsigned exact_b;
    unsigned fixed = 0, step;

    if (!g_guard_active || !g_fb_ok || !g_pack_ready)
        return 0;
    fixed += repair_surface_bands(g_ren_va, g_pack_morton);
    fixed += repair_surface_bands(g_flip_va, g_pack_linear);
    fixed += repair_surface_bands(g_flip_vb, g_pack_linear);
    for (step = 0; step < 2u; step++) {
        unsigned b = exact_b;
        exact_b = (exact_b + 1u >= BAND_COUNT) ? 0u : exact_b + 1u;
        fixed += repair_band_exact(g_ren_va, g_pack_morton, b);
        fixed += repair_band_exact(g_flip_va, g_pack_linear, b);
        fixed += repair_band_exact(g_flip_vb, g_pack_linear, b);
    }
    return fixed;
}

static void record_pa(unsigned long pa)
{
    unsigned h, t, i, n;
    if (pa < 0x20000000UL || pa >= 0x28000000UL || (pa & 0xffUL) != 0UL)
        return;
    h = g_pa_head;
    t = g_pa_tail;
    n = h - t;
    if (n > PA_RING_SZ)
        n = PA_RING_SZ;
    for (i = 0; i < n; i++) {
        if (g_pa_ring[(t + i) & (PA_RING_SZ - 1u)] == pa)
            return;
    }
    if ((h - t) < PA_RING_SZ) {
        g_pa_ring[h & (PA_RING_SZ - 1u)] = pa;
        a7r3_dsb();
        g_pa_head = h + 1u;
    }
}

static void sniff_gpu_ioctl(unsigned long req, unsigned long arg)
{
    unsigned long w1;
    const unsigned long *buf;
    unsigned i;

    if (!g_pa_budget)
        return;
    if (req != 0xc0048211UL && req != 0xc0048212UL)
        return;
    if (arg <= 0x10000UL || !a7r3_pm_readable((const void *)arg, 16u))
        return;
    g_pa_budget--;
    w1 = ((const unsigned long *)arg)[1];
    if (w1 <= 0x10000UL || !a7r3_pm_readable((const void *)w1, 256u))
        return;
    buf = (const unsigned long *)w1;
    for (i = 0; i < 64u; i++)
        record_pa(buf[i]);
}

static void pb_set_px(int x, int y, uint16_t color)
{
    unsigned i, n = g_pb_px_cnt;
    if (x < 0 || x >= (int)A7R3_FB_W || y < 0 || y >= (int)A7R3_FB_H)
        return;
    for (i = 0u; i < n; i++) {
        if ((int)g_pb_px[i].x == x && (int)g_pb_px[i].y == y) {
            g_pb_px[i].drawn = color;
            return;
        }
    }
    if (n < PB_PX_MAX) {
        g_pb_px[n].x = (uint16_t)x;
        g_pb_px[n].y = (uint16_t)y;
        g_pb_px[n].orig = 0u;
        g_pb_px[n].drawn = color;
        g_pb_px_cnt = n + 1u;
    }
}

static void pb_fill_rect_list(int x0, int y0, int w, int h, uint16_t color)
{
    int dx, dy;
    for (dy = 0; dy < h; dy++)
        for (dx = 0; dx < w; dx++)
            pb_set_px(x0 + dx, y0 + dy, color);
}

static void pb_build_reticle(int cx, int cy, int hw, int hh, int style)
{
    uint16_t col_fg = A7R3_RGBA4444(2, 15, 4, 15);
    uint16_t col_bg = A7R3_RGBA4444(0, 0, 0, 14);
    int x0 = cx - hw, y0 = cy - hh;
    int x1 = cx + hw, y1 = cy + hh;
    int arm = 9;
    int t = 2;

    if (arm > hw)
        arm = hw;
    if (arm > hh)
        arm = hh;
    g_pb_px_cnt = 0u;

    if (style == 1) {
        /* Small plain full frame, no center dot. */
        int w = 2 * hw + 1;
        int h = 2 * hh + 1;

        pb_fill_rect_list(x0 - 1, y0 - 1, w + 2, t + 2, col_bg);
        pb_fill_rect_list(x0 - 1, y1 - 2, w + 2, t + 2, col_bg);
        pb_fill_rect_list(x0 - 1, y0 - 1, t + 2, h + 2, col_bg);
        pb_fill_rect_list(x1 - 2, y0 - 1, t + 2, h + 2, col_bg);

        pb_fill_rect_list(x0, y0, w, t, col_fg);
        pb_fill_rect_list(x0, y1 - 1, w, t, col_fg);
        pb_fill_rect_list(x0, y0, t, h, col_fg);
        pb_fill_rect_list(x1 - 1, y0, t, h, col_fg);
        return;
    }

    /* 1px dark outline around 4 corner brackets & center dot */
    pb_fill_rect_list(x0 - 1, y0 - 1, arm + 2, t + 2, col_bg);
    pb_fill_rect_list(x0 - 1, y0 - 1, t + 2, arm + 2, col_bg);

    pb_fill_rect_list(x1 - arm, y0 - 1, arm + 2, t + 2, col_bg);
    pb_fill_rect_list(x1 - 1, y0 - 1, t + 2, arm + 2, col_bg);

    pb_fill_rect_list(x0 - 1, y1 - 1, arm + 2, t + 2, col_bg);
    pb_fill_rect_list(x0 - 1, y1 - arm, t + 2, arm + 2, col_bg);

    pb_fill_rect_list(x1 - arm, y1 - 1, arm + 2, t + 2, col_bg);
    pb_fill_rect_list(x1 - 1, y1 - arm, t + 2, arm + 2, col_bg);

    pb_fill_rect_list(cx - 2, cy - 2, 4, 4, col_bg);

    /* Bright green 2px corner brackets & 2x2 center dot */
    pb_fill_rect_list(x0, y0, arm, t, col_fg);
    pb_fill_rect_list(x0, y0, t, arm, col_fg);

    pb_fill_rect_list(x1 - arm + 1, y0, arm, t, col_fg);
    pb_fill_rect_list(x1 - 1, y0, t, arm, col_fg);

    pb_fill_rect_list(x0, y1 - 1, arm, t, col_fg);
    pb_fill_rect_list(x0, y1 - arm + 1, t, arm, col_fg);

    pb_fill_rect_list(x1 - arm + 1, y1 - 1, arm, t, col_fg);
    pb_fill_rect_list(x1 - 1, y1 - arm + 1, t, arm, col_fg);

    pb_fill_rect_list(cx - 1, cy - 1, 2, 2, col_fg);
}

static void pb_stamp_pixels(int refresh_orig)
{
    unsigned i, n = g_pb_px_cnt;
    if (!g_fb_ok || !n)
        return;
    for (i = 0u; i < n; i++) {
        if ((i & 63u) == 0u && g_pb_stamp_abort) {
            a7r3_dsb();
            return;
        }
        unsigned x = g_pb_px[i].x;
        unsigned y = g_pb_px[i].y;
        unsigned off = y * A7R3_FB_W + x;
        uint16_t cur = g_flip_va[off];
        uint16_t curb = g_flip_vb[off];
        uint16_t drawn = g_pb_px[i].drawn;
        if (refresh_orig) {
            if (curb != drawn)
                g_pb_px[i].orig = curb;
            else if (cur != drawn)
                g_pb_px[i].orig = cur;
        }
        g_flip_va[off] = drawn;
        g_flip_vb[off] = drawn;
        g_ren_va[a7r3_morton_index(x, y)] = drawn;
    }
    a7r3_dsb();
}

/* Compare two RGBA4444 pixels nibble-wise; small tolerance covers a re-rendered
 * photo that is not bit-identical to the pixels captured before the overlay. */
static int pb_px_nibble_close(uint16_t a, uint16_t b, int tol)
{
    unsigned shift;

    for (shift = 0u; shift < 16u; shift += 4u) {
        int d = (int)((a >> shift) & 0x0fu) - (int)((b >> shift) & 0x0fu);
        if (d < 0)
            d = -d;
        if (d > tol)
            return 0;
    }
    return 1;
}

/*
 * Sample the two reticle pixels that the native UI always draws over first
 * (outer corner + centre dot) in all three scanout buffers. The A7R3 keeps
 * flipA and flipB/render at different pipeline stages: a native popup may be
 * present in only one of them, so a single-buffer probe misses it.
 *   0 = nothing to sample
 *   1 = reticle intact in every buffer
 *   2 = no buffer carries an overlay and the photo is back (dialog dismissed)
 *   3 = at least one buffer has something native painted over the reticle
 */
static int pb_box_sample_state(void)
{
    unsigned n = g_pb_px_cnt;
    unsigned off0, off1, mz0, mz1;
    uint16_t d0, d1, o0, o1;
    int intact = 1, overlay = 0, restored = 0;
    int buf;

    if (!g_fb_ok || !g_pb_box_active || n == 0u)
        return 0;
    off0 = (unsigned)g_pb_px[0].y * A7R3_FB_W + (unsigned)g_pb_px[0].x;
    off1 = (unsigned)g_pb_px[n - 1u].y * A7R3_FB_W + (unsigned)g_pb_px[n - 1u].x;
    mz0 = a7r3_morton_index(g_pb_px[0].x, g_pb_px[0].y);
    mz1 = a7r3_morton_index(g_pb_px[n - 1u].x, g_pb_px[n - 1u].y);
    d0 = g_pb_px[0].drawn;
    d1 = g_pb_px[n - 1u].drawn;
    o0 = g_pb_px[0].orig;
    o1 = g_pb_px[n - 1u].orig;

    for (buf = 0; buf < 3; buf++) {
        uint16_t c0, c1;
        if (buf == 0) {
            c0 = g_flip_va[off0];
            c1 = g_flip_va[off1];
        } else if (buf == 1) {
            c0 = g_flip_vb[off0];
            c1 = g_flip_vb[off1];
        } else {
            c0 = g_ren_va[mz0];
            c1 = g_ren_va[mz1];
        }
        if (c0 == d0 && c1 == d1)
            continue;
        intact = 0;
        if (pb_px_nibble_close(c0, o0, 1) && pb_px_nibble_close(c1, o1, 1)) {
            restored = 1;
            continue;
        }
        overlay = 1;
    }
    if (intact)
        return 1;
    if (overlay)
        return 3;
    if (restored)
        return 2;
    return 3;
}

static int pb_suppress_hold(int st)
{
    if (!g_pb_suppress)
        return 0;
    if ((unsigned)(a7r3_now_ms() - g_pb_suppress_ms) < PB_SUPPRESS_GRACE_MS)
        return 1;
    if (st == 1 || st == 2) {
        /* The key did not paint over the reticle, or the dialog closed and the
         * photo is back: resume normal reticle handling. */
        g_pb_suppress = 0;
        a7r3_dsb();
        return 0;
    }
    return 1;
}

void a7r3_fb_pb_box_suppress(void)
{
    if (!g_fb_ok || !g_pb_box_active)
        return;
    g_pb_suppress = 1;
    g_pb_suppress_ms = a7r3_now_ms();
    a7r3_dsb();
}

int a7r3_fb_pb_box_is_suppressed(void)
{
    return g_pb_suppress;
}

int a7r3_fb_pb_box_is_active(void)
{
    return g_pb_box_active;
}

void a7r3_fb_pb_box_native_draw(void)
{
    int st;

    if (!g_fb_ok || !g_pb_box_active || g_pb_updating)
        return;
    st = pb_box_sample_state();
    if (pb_suppress_hold(st))
        return;               /* pending dialog: keep the reticle off the screen */
    if (st == 2 || st == 3)
        pb_stamp_pixels(1);
    else if (st == 1)
        pb_stamp_pixels(0);
    a7r3_dsb();
}

void a7r3_fb_pb_box_hide(void)
{
    unsigned i, n;
    int spin, pass;

    if (!g_pb_box_active && g_pb_px_cnt == 0u)
        return;
    g_pb_suppress = 0;
    g_pb_stamp_abort = 1;
    g_pb_updating = 1;
    g_pb_box_active = 0;
    a7r3_dsb();
    /* Ask any in-flight ioctl stamp to abort (checks every 64 px), then wait
     * for it to finish. 500ms cap covers worst-case decode preemption. */
    for (spin = 0; spin < 500 && g_pb_in_ioctl; spin++)
        a7r3_nanosleep_ms(1u);

    n = g_pb_px_cnt;
    if (g_fb_ok && n) {
        for (pass = 0; pass < 3; pass++) {
            int dirty = 0;
            for (i = 0u; i < n; i++) {
                unsigned x = g_pb_px[i].x;
                unsigned y = g_pb_px[i].y;
                unsigned off = y * A7R3_FB_W + x;
                unsigned mz = a7r3_morton_index(x, y);
                uint16_t drawn = g_pb_px[i].drawn;
                uint16_t orig = g_pb_px[i].orig;
                if (g_flip_va[off] == drawn) {
                    g_flip_va[off] = orig;
                    dirty = 1;
                }
                if (g_flip_vb[off] == drawn) {
                    g_flip_vb[off] = orig;
                    dirty = 1;
                }
                if (g_ren_va[mz] == drawn) {
                    g_ren_va[mz] = orig;
                    dirty = 1;
                }
            }
            a7r3_dsb();
            if (!dirty)
                break;
            a7r3_nanosleep_ms(1u);
        }
        /* Re-check after a short settle: a stamp that was preempted may resume
         * and write up to 63 px before seeing the abort flag. Catch those. */
        a7r3_nanosleep_ms(2u);
        for (i = 0u; i < n; i++) {
            unsigned x = g_pb_px[i].x;
            unsigned y = g_pb_px[i].y;
            unsigned off = y * A7R3_FB_W + x;
            unsigned mz = a7r3_morton_index(x, y);
            uint16_t drawn = g_pb_px[i].drawn;
            uint16_t orig = g_pb_px[i].orig;
            if (g_flip_va[off] == drawn)
                g_flip_va[off] = orig;
            if (g_flip_vb[off] == drawn)
                g_flip_vb[off] = orig;
            if (g_ren_va[mz] == drawn)
                g_ren_va[mz] = orig;
        }
        a7r3_dsb();
    }
    g_pb_px_cnt = 0u;
    g_pb_cur_cx = -1;
    g_pb_cur_cy = -1;
    g_pb_cur_hw = -1;
    g_pb_cur_hh = -1;
    g_pb_cur_style = -1;
    a7r3_dsb();
    g_pb_stamp_abort = 0;
    g_pb_updating = 0;
    a7r3_dsb();
}

void a7r3_fb_pb_box_show(int cx, int cy, int half_w, int half_h, int style)
{
    int spin;

    if (cx < 0)
        cx = 0;
    else if (cx >= (int)A7R3_FB_W)
        cx = (int)A7R3_FB_W - 1;
    if (cy < 0)
        cy = 0;
    else if (cy >= (int)A7R3_FB_H)
        cy = (int)A7R3_FB_H - 1;
    if (half_w < 4)
        half_w = 4;
    if (half_h < 4)
        half_h = 4;
    if (g_guard_active || a7r3_fb_open() != 0)
        return;

    if (g_pb_suppress &&
        (g_pb_cur_cx != cx || g_pb_cur_cy != cy ||
         g_pb_cur_hw != half_w || g_pb_cur_hh != half_h ||
         g_pb_cur_style != style)) {
        /* The focus point moved: a new still image replaced the dialog. */
        g_pb_suppress = 0;
        a7r3_dsb();
    }

    if (g_pb_box_active &&
        g_pb_cur_cx == cx && g_pb_cur_cy == cy &&
        g_pb_cur_hw == half_w && g_pb_cur_hh == half_h &&
        g_pb_cur_style == style) {
        int st = pb_box_sample_state();
        if (pb_suppress_hold(st))
            return;
        if (st == 1)
            return;
        /* st == 2: photo restored after the dialog closed.
         * st == 3: normal native frame update replaced the reticle. */
        g_pb_updating = 1;
        a7r3_dsb();
        for (spin = 0; spin < 20 && g_pb_in_ioctl; spin++)
            a7r3_nanosleep_ms(1u);
        pb_stamp_pixels(1);
        g_pb_updating = 0;
        a7r3_dsb();
        return;
    }

    a7r3_fb_pb_box_hide();
    g_pb_updating = 1;
    a7r3_dsb();
    for (spin = 0; spin < 20 && g_pb_in_ioctl; spin++)
        a7r3_nanosleep_ms(1u);
    pb_build_reticle(cx, cy, half_w, half_h, style);
    pb_stamp_pixels(1);
    g_pb_cur_cx = cx;
    g_pb_cur_cy = cy;
    g_pb_cur_hw = half_w;
    g_pb_cur_hh = half_h;
    g_pb_cur_style = style;
    a7r3_dsb();
    g_pb_box_active = 1;
    a7r3_dsb();
    g_pb_updating = 0;
    a7r3_dsb();
}

/* ---- 1/4-screen panel overlay + optional status toast (upstream v3.1) ---- */
/* 2026-12-27: A7R3A build had this at 0 (saves 136 KB BSS) so every
 * a7r3_fb_toast_show() call was a no-op.  Focus-bracket per-shot hints
 * (SHOT n/N  FOCUS #n) need it compiled in. */
#ifndef A7R3_FB_ENABLE_TOAST
#define A7R3_FB_ENABLE_TOAST 1
#endif

#if A7R3_FB_ENABLE_TOAST
#define TOAST_PENDING() toast_pending()
#define TOAST_TICK() do { if (toast_pending()) toast_tick(); } while (0)
/* ---- transient status box (plugin feedback) ----
 * Solid box painted on flipA, flipB and render after each GPU present while active. The native
 * pixels under it are saved on the first paint and written back on expiry. The paint runs only in
 * the present ioctl hook (UI thread); a7r3_fb_toast_show() may come from any thread. */
#define TOAST_W          360u
#define TOAST_H          68u
#define TOAST_X          ((A7R3_FB_W - TOAST_W) / 2u)
#define TOAST_Y          ((A7R3_FB_H - TOAST_H) / 2u)
#define TOAST_TXT_MAX    64u
#define TOAST_DEFAULT_MS 2000u

static volatile int g_toast_req;                /* set by show(), cleared by the UI thread */
static volatile int g_toast_hide_req;           /* set by hide(), cleared by the UI thread */
static volatile unsigned g_toast_req_ms;
static char g_toast_req_txt[TOAST_TXT_MAX];
static int g_toast_on;                          /* UI thread only from here on */
static int g_toast_painted;
static unsigned g_toast_until;
static char g_toast_txt[TOAST_TXT_MAX];
static uint16_t g_toast_under[TOAST_W * TOAST_H];        /* native pixels, TOAST_W stride */
static uint16_t g_toast_stage[A7R3_FB_W * TOAST_H];      /* a7r3_draw_* layout: 640 stride, absolute x, local y */

void a7r3_fb_toast_show(const char *text, unsigned ms)
{
    unsigned i = 0u;

    if (!text)
        return;
    while (text[i] && i + 1u < TOAST_TXT_MAX) {
        g_toast_req_txt[i] = text[i];
        i++;
    }
    g_toast_req_txt[i] = '\0';
    g_toast_req_ms = ms ? ms : TOAST_DEFAULT_MS;
    g_toast_hide_req = 0;
    a7r3_dsb();
    g_toast_req = 1;
    a7r3_dsb();
}

void a7r3_fb_toast_hide(void)
{
    g_toast_req = 0;
    g_toast_hide_req = 1;
    a7r3_dsb();
}

static int toast_pending(void)
{
    return g_toast_req || g_toast_hide_req || g_toast_on;
}
#else
#define TOAST_PENDING() 0
#define TOAST_TICK() do { } while (0)
void a7r3_fb_toast_show(const char *text, unsigned ms)
{
    (void)text;
    (void)ms;
}

void a7r3_fb_toast_hide(void)
{
}
#endif

/* Write a rw x rh box (src points at top-left pixel, row stride in uint16) to the three display surfaces. */
static void fb_write_rect(unsigned rx, unsigned ry, unsigned rw, unsigned rh,
                          const uint16_t *src, unsigned stride)
{
    unsigned x, y;

    for (y = 0u; y < rh; y++) {
        const uint16_t *srow = src + y * stride;
        unsigned sy = ry + y;
        for (x = 0u; x < rw; x++) {
            uint16_t px = srow[x];
            unsigned sx = rx + x;
            g_flip_va[sy * A7R3_FB_W + sx] = px;
            g_flip_vb[sy * A7R3_FB_W + sx] = px;
            g_ren_va[a7r3_morton_index(sx, sy)] = px;
        }
    }
    a7r3_dsb();
}

#if A7R3_FB_ENABLE_TOAST
/* Write a TOAST_W x TOAST_H box to the fixed screen position. */
static void toast_write_box(const uint16_t *src, unsigned stride)
{
    fb_write_rect(TOAST_X, TOAST_Y, TOAST_W, TOAST_H, src, stride);
}

static void toast_restore(void)
{
    if (g_toast_painted)
        toast_write_box(g_toast_under, TOAST_W);
    g_toast_painted = 0;
    g_toast_on = 0;
}

/* Draw the box into the staging buffer. Coordinates are absolute x with local y, as the a7r3_draw_*
 * helpers expect (they clip to 640x480 and index rows with a 640 stride). */
static void toast_paint_stage(void)
{
    static const uint16_t bg = A7R3_RGBA4444(1, 1, 2, 0xf);
    static const uint16_t edge = A7R3_RGBA4444(0xf, 0xb, 0x2, 0xf);
    static const uint16_t fg = A7R3_RGBA4444(0xf, 0xf, 0xf, 0xf);
    static const uint16_t fg2 = A7R3_RGBA4444(0xf, 0xd, 0x6, 0xf);
    int split = -1;
    unsigned i;

    a7r3_draw_fill_rect(g_toast_stage, (int)TOAST_X, 0, (int)TOAST_W, (int)TOAST_H, bg);
    a7r3_draw_stroke_rect(g_toast_stage, (int)TOAST_X, 0, (int)TOAST_W, (int)TOAST_H, 2, edge);

    for (i = 0u; g_toast_txt[i]; i++) {
        if (g_toast_txt[i] == '\n') {
            split = (int)i;
            break;
        }
    }

    if (split < 0) {
        unsigned n = 0u;
        int tx, ty;
        while (g_toast_txt[n])
            n++;
        tx = (int)TOAST_X + ((int)TOAST_W - (int)(n * 12u)) / 2;   /* 5x7 glyphs at scale 2: 12 px per char */
        ty = ((int)TOAST_H - 14) / 2;
        a7r3_draw_text_ascii(g_toast_stage, tx, ty, g_toast_txt, fg, 2);
    } else {
        char l1[32];
        char l2[32];
        unsigned n1 = 0u, n2 = 0u, j;
        int tx1, tx2;
        for (j = 0u; j < (unsigned)split && n1 + 1u < (unsigned)sizeof(l1); j++)
            l1[n1++] = g_toast_txt[j];
        l1[n1] = '\0';
        for (j = (unsigned)split + 1u; g_toast_txt[j] && n2 + 1u < (unsigned)sizeof(l2); j++)
            l2[n2++] = g_toast_txt[j];
        l2[n2] = '\0';
        tx1 = (int)TOAST_X + ((int)TOAST_W - (int)(n1 * 12u)) / 2;
        tx2 = (int)TOAST_X + ((int)TOAST_W - (int)(n2 * 12u)) / 2;
        a7r3_draw_text_ascii(g_toast_stage, tx1, 14, l1, fg, 2);
        a7r3_draw_text_ascii(g_toast_stage, tx2, 40, l2, fg2, 2);
    }
}

/* Called from the present ioctl hook only. */
static void toast_tick(void)
{
    unsigned now, y, x;

    if (g_toast_hide_req) {
        g_toast_hide_req = 0;
        if (g_toast_on)
            toast_restore();
    }
    if (g_toast_req) {
        unsigned i;

        if (g_toast_on)
            toast_restore();
        for (i = 0u; i < TOAST_TXT_MAX; i++) {
            g_toast_txt[i] = g_toast_req_txt[i];
            if (!g_toast_txt[i])
                break;
        }
        g_toast_on = 1;
        g_toast_painted = 0;
        g_toast_until = a7r3_now_ms() + g_toast_req_ms;
        g_toast_req = 0;
        a7r3_dsb();
    }
    if (!g_toast_on)
        return;

    now = a7r3_now_ms();
    if ((int)(now - g_toast_until) >= 0) {
        toast_restore();
        return;
    }
    if (!g_toast_painted) {
        for (y = 0u; y < TOAST_H; y++)
            for (x = 0u; x < TOAST_W; x++)
                g_toast_under[y * TOAST_W + x] =
                    g_flip_va[(TOAST_Y + y) * A7R3_FB_W + TOAST_X + x];
        toast_paint_stage();
        g_toast_painted = 1;
    }
    toast_write_box(g_toast_stage + TOAST_X, A7R3_FB_W);
}
#endif

/* ---- persistent opaque panel overlay (1/4-screen sidebar) ---- */
#define PANEL_MAX_W 176u
#define PANEL_MAX_H 424u

static volatile int g_panel_req_on;
static volatile unsigned g_panel_req_seq;
static unsigned g_panel_req_x;
static unsigned g_panel_req_y;
static unsigned g_panel_req_w;
static unsigned g_panel_req_h;
static uint16_t g_panel_req_src[PANEL_MAX_W * PANEL_MAX_H];

static int g_panel_on;
static int g_panel_painted;
static unsigned g_panel_applied_seq;
static unsigned g_panel_x;
static unsigned g_panel_y;
static unsigned g_panel_w;
static unsigned g_panel_h;
static uint16_t g_panel_under[PANEL_MAX_W * PANEL_MAX_H];
static uint16_t g_panel_stage[PANEL_MAX_W * PANEL_MAX_H];

void a7r3_fb_panel_set(int x0, int y0, int w, int h, const uint16_t *src_rgba4444)
{
    unsigned i, total;

    if (!src_rgba4444 || w <= 0 || h <= 0)
        return;
    if ((unsigned)w > PANEL_MAX_W || (unsigned)h > PANEL_MAX_H)
        return;
    if (x0 < 0 || y0 < 0 ||
        (unsigned)(x0 + w) > A7R3_FB_W || (unsigned)(y0 + h) > A7R3_FB_H)
        return;

    total = (unsigned)w * (unsigned)h;
    g_panel_req_seq++;
    a7r3_dsb();
    g_panel_req_x = (unsigned)x0;
    g_panel_req_y = (unsigned)y0;
    g_panel_req_w = (unsigned)w;
    g_panel_req_h = (unsigned)h;
    for (i = 0u; i < total; i++)
        g_panel_req_src[i] = src_rgba4444[i];
    g_panel_req_on = 1;
    a7r3_dsb();
    g_panel_req_seq++;
    a7r3_dsb();
}

void a7r3_fb_panel_hide(void)
{
    g_panel_req_seq++;
    a7r3_dsb();
    g_panel_req_on = 0;
    a7r3_dsb();
    g_panel_req_seq++;
    a7r3_dsb();
}

int a7r3_fb_panel_is_active(void)
{
    return g_panel_req_on || g_panel_on;
}

static int panel_pending(void)
{
    return g_panel_req_on || g_panel_on;
}

static void panel_restore(void)
{
    if (g_panel_painted && g_panel_w > 0u && g_panel_h > 0u)
        fb_write_rect(g_panel_x, g_panel_y, g_panel_w, g_panel_h,
                      g_panel_under, g_panel_w);
    g_panel_painted = 0;
    g_panel_on = 0;
}

static void panel_tick(void)
{
    unsigned seq1 = g_panel_req_seq;

    if ((seq1 & 1u) == 0u) {
        int req_on = g_panel_req_on;
        if (!req_on) {
            if (g_panel_on)
                panel_restore();
            g_panel_applied_seq = seq1;
            return;
        }
        if (!g_panel_on || seq1 != g_panel_applied_seq) {
            unsigned nx = g_panel_req_x;
            unsigned ny = g_panel_req_y;
            unsigned nw = g_panel_req_w;
            unsigned nh = g_panel_req_h;
            unsigned total = nw * nh;
            unsigned i;
            a7r3_dsb();
            if (g_panel_req_seq == seq1) {
                if (g_panel_painted &&
                    (nx != g_panel_x || ny != g_panel_y ||
                     nw != g_panel_w || nh != g_panel_h)) {
                    panel_restore();
                }
                g_panel_x = nx;
                g_panel_y = ny;
                g_panel_w = nw;
                g_panel_h = nh;
                for (i = 0u; i < total; i++)
                    g_panel_stage[i] = g_panel_req_src[i];
                g_panel_on = 1;
                g_panel_applied_seq = seq1;
            }
        }
    }

    if (!g_panel_on)
        return;

    if (!g_panel_painted) {
        unsigned y, x;
        for (y = 0u; y < g_panel_h; y++)
            for (x = 0u; x < g_panel_w; x++)
                g_panel_under[y * g_panel_w + x] =
                    g_flip_va[(g_panel_y + y) * A7R3_FB_W + g_panel_x + x];
        g_panel_painted = 1;
    }
    fb_write_rect(g_panel_x, g_panel_y, g_panel_w, g_panel_h,
                  g_panel_stage, g_panel_w);
}
/* ---- persistent bitmap overlay (waveform) ----
 * Worker threads stage a bitmap with a7r3_fb_overlay_set(); the present ioctl hook (UI thread) applies it. */
#define OV_MAX_W  A7R3_FB_OVL_MAX_W
#define OV_MAX_H  A7R3_FB_OVL_MAX_H

static volatile int g_ov_req;                   /* 1 = new bitmap staged, 2 = hide requested */
static int g_ov_req_x, g_ov_req_y, g_ov_req_w, g_ov_req_h;
static uint16_t g_ov_req_pix[OV_MAX_W * OV_MAX_H];
static int g_ov_on;                             /* UI thread only from here on */
static int g_ov_painted;
static int g_ov_x, g_ov_y, g_ov_w, g_ov_h;
static uint16_t g_ov_pix[OV_MAX_W * OV_MAX_H];
static uint16_t g_ov_old[OV_MAX_W * OV_MAX_H];  /* previous bitmap (valid when g_ov_old_valid) */
static int g_ov_old_valid;

int a7r3_fb_overlay_set(int x, int y, int w, int h, const uint16_t *pix)
{
    unsigned i, n;

    if (!pix || w <= 0 || h <= 0 || w > (int)OV_MAX_W || h > (int)OV_MAX_H ||
        x < 0 || y < 0 || x + w > (int)A7R3_FB_W || y + h > (int)A7R3_FB_H)
        return -1;
    if (g_ov_req == 1)
        return -1;                              /* previous bitmap not consumed yet */
    n = (unsigned)(w * h);
    for (i = 0u; i < n; i++)
        g_ov_req_pix[i] = pix[i];
    g_ov_req_x = x; g_ov_req_y = y; g_ov_req_w = w; g_ov_req_h = h;
    a7r3_dsb();
    g_ov_req = 1;
    a7r3_dsb();
    return 0;
}

void a7r3_fb_overlay_hide(void)
{
    a7r3_dsb();
    g_ov_req = 2;
    a7r3_dsb();
}

static int ov_pending(void)
{
    return g_ov_req || g_ov_on;
}

/* Paint the bitmap, but only into pixels that are transparent (0), already ours (new or previous bitmap).
 * Anything else was drawn by the native UI meanwhile and is left untouched, so we never cut holes into it. */
static void ov_write(const uint16_t *src)
{
    int x, y;

    for (y = 0; y < g_ov_h; y++) {
        unsigned sy = (unsigned)(g_ov_y + y);
        for (x = 0; x < g_ov_w; x++) {
            unsigned k = (unsigned)(y * g_ov_w + x);
            uint16_t px = src[k];
            uint16_t ob = g_ov_old_valid ? g_ov_old[k] : 0;
            unsigned sx = (unsigned)(g_ov_x + x);
            unsigned io = sy * A7R3_FB_W + sx;
            unsigned mi = a7r3_morton_index(sx, sy);
            uint16_t c;

            c = g_flip_va[io];
            if (c == 0 || c == px || c == ob) g_flip_va[io] = px;
            c = g_flip_vb[io];
            if (c == 0 || c == px || c == ob) g_flip_vb[io] = px;
            c = g_ren_va[mi];
            if (c == 0 || c == px || c == ob) g_ren_va[mi] = px;
        }
    }
    a7r3_dsb();
}

/* Hide: clear (transparent 0) only the pixels that still hold our bitmap, per surface. Pixels the native UI
 * has repainted meanwhile (a popup, a page redraw) are left alone, so no stale snapshot is written back and
 * no hole is cut into a menu. The overlay is meant for a clean (no-UI) playback OSD, where 0 is the base. */
static void ov_restore(void)
{
    int x, y;

    if (g_ov_painted) {
        for (y = 0; y < g_ov_h; y++) {
            unsigned sy = (unsigned)(g_ov_y + y);
            for (x = 0; x < g_ov_w; x++) {
                uint16_t px = g_ov_pix[y * g_ov_w + x];
                unsigned sx = (unsigned)(g_ov_x + x);
                unsigned io = sy * A7R3_FB_W + sx;
                unsigned mi = a7r3_morton_index(sx, sy);
                if (g_flip_va[io] == px) g_flip_va[io] = 0;
                if (g_flip_vb[io] == px) g_flip_vb[io] = 0;
                if (g_ren_va[mi] == px)  g_ren_va[mi] = 0;
            }
        }
        a7r3_dsb();
    }
    g_ov_painted = 0;
    g_ov_on = 0;
    g_ov_old_valid = 0;
}

/* True unless a sampled overlay pixel was cleared to 0 on a flip surface (native full clear). */
static int ov_intact(void)
{
    unsigned k;

    for (k = 0u; k < 24u; k++) {            /* 24 个散点；除数均为常数，避免 __aeabi_uidiv */
        unsigned sx = (unsigned)g_ov_x + (((2u * k + 1u) * (unsigned)g_ov_w) / 48u);
        unsigned sy = (unsigned)g_ov_y + ((((k * 7u + 3u) % 24u) * (unsigned)g_ov_h) / 24u);
        if (g_flip_va[sy * A7R3_FB_W + sx] == 0 || g_flip_vb[sy * A7R3_FB_W + sx] == 0)
            return 0;                   /* native cleared the OSD under us: repaint (non-zero foreign pixels are left alone) */
    }
    return 1;
}

static volatile int g_ov_lock;

static void ov_tick_locked(void);

/* Present ioctl hook and the worker (a7r3_fb_overlay_pump) both apply the overlay; whoever gets the lock
 * does it, the other skips (the next present / pump retries). */
static void ov_tick(void)
{
    if (__sync_lock_test_and_set(&g_ov_lock, 1))
        return;
    ov_tick_locked();
    __sync_lock_release(&g_ov_lock);
}

/* Worker thread: apply staged changes even when the UI is static and no present ioctl comes. */
void a7r3_fb_overlay_pump(void)
{
    if (g_fb_ok && ov_pending())
        ov_tick();
}

static void ov_tick_locked(void)
{
    int req = g_ov_req;

    if (req == 2) {
        ov_restore();
        g_ov_req = 0;
        return;
    }
    if (req == 1) {
        unsigned i, n = (unsigned)(g_ov_req_w * g_ov_req_h);
        int same = g_ov_on && g_ov_painted && g_ov_x == g_ov_req_x && g_ov_y == g_ov_req_y &&
                   g_ov_w == g_ov_req_w && g_ov_h == g_ov_req_h;

        if (g_ov_on && !same)
            ov_restore();               /* clears with the OLD pix/rect, so do it before replacing them */
        g_ov_x = g_ov_req_x; g_ov_y = g_ov_req_y; g_ov_w = g_ov_req_w; g_ov_h = g_ov_req_h;
        g_ov_old_valid = 0;
        if (g_ov_painted && same) {
            for (i = 0u; i < n; i++)
                g_ov_old[i] = g_ov_pix[i];
            g_ov_old_valid = 1;
        }
        for (i = 0u; i < n; i++)
            g_ov_pix[i] = g_ov_req_pix[i];
        g_ov_on = 1;
        g_ov_painted = 0;                       /* (re)paint with the new pixels below */
        g_ov_req = 0;
        a7r3_dsb();
    }
    if (!g_ov_on)
        return;
    if (g_ov_painted == 1 && ov_intact())
        return;
    ov_write(g_ov_pix);
    g_ov_painted = 1;
}

static int ioctl_hook_fn(int fd, unsigned long req, unsigned long arg)
{
    int rc;
    int guard = (g_guard_active && g_pack_ready);
    int pb_box = (!g_guard_active && g_pb_box_active);

    if (!g_fb_ok || (req & 0xff00u) != 0x8200u ||
        (!guard && !pb_box && !panel_pending() && !TOAST_PENDING() &&
         !ov_pending()))
        return g_orig_ioctl(fd, req, arg);

    g_ioh_calls++;
    sniff_gpu_ioctl(req, arg);
    if (guard && req == 0xc0048211UL)
        g_ioh_repairs += repair_surface_bands(g_ren_va, g_pack_morton);
    rc = g_orig_ioctl(fd, req, arg);
    if (req == 0xc0048211UL || req == 0xc0048212UL) {
        if (panel_pending())
            panel_tick();
        TOAST_TICK();
        if (ov_pending())
            ov_tick();
    }
    if (req == 0xc0048211UL || req == 0xc0048212UL) {
        if (guard && g_guard_active) {
            g_ioh_repairs += repair_surface_bands(g_flip_va, g_pack_linear);
            g_ioh_repairs += repair_surface_bands(g_flip_vb, g_pack_linear);
        } else if (!g_guard_active) {
            if (g_pb_box_active && !g_pb_updating &&
                a7r3_pb_focus_allow_stamp()) {
                g_pb_in_ioctl = 1;
                a7r3_dsb();
                if (!g_guard_active && g_pb_box_active && !g_pb_updating &&
                    a7r3_pb_focus_allow_stamp())
                    a7r3_fb_pb_box_native_draw();
                g_pb_in_ioctl = 0;
                a7r3_dsb();
            }
        }
    }
    return rc;
}

int a7r3_fb_install_ioctl_hook(void)
{
    unsigned long obj_base, libc_lo, orig;
    volatile unsigned long *slot;

    if (g_ioctl_got)
        return 0;
    obj_base = a7r3_mod_base("/libObj.so");
    libc_lo = a7r3_mod_base("/libc-2.11.2.so");
    if (!obj_base || !libc_lo)
        return -1;
    slot = (volatile unsigned long *)(obj_base + A7R3_LIBOBJ_IOCTL_GOT);
    if (!a7r3_pm_writable((const void *)slot, 4))
        return -2;
    orig = *slot;
    if (orig < libc_lo || orig > libc_lo + 0x200000UL)
        return -3;
    g_orig_ioctl = (ioctl_fn)orig;
    g_ioctl_installed_once = 1;
    a7r3_dsb();
    *slot = (unsigned long)(uintptr_t)&ioctl_hook_fn;
    a7r3_dsb();
    g_ioctl_got = slot;
    a7r3_log_hex("SDK_IOCTL_HOOK=", (unsigned long)slot);
    a7r3_log_hex("SDK_IOCTL_ORIG=", orig);
    return 0;
}

void a7r3_fb_remove_ioctl_hook(void)
{
    g_guard_active = 0;
    a7r3_dsb();
    if (!g_ioctl_got || !g_orig_ioctl)
        return;
    *g_ioctl_got = (unsigned long)(uintptr_t)g_orig_ioctl;
    a7r3_dsb();
    a7r3_nanosleep_ms(50);
    a7r3_log_hex("SDK_IOCTL_RESTORED=", (unsigned long)g_ioctl_got);
    g_ioctl_got = NULL;
}

void a7r3_fb_set_guard_active(int active)
{
    g_guard_active = active ? 1 : 0;
    a7r3_dsb();
}

void a7r3_fb_arm_pa_probe(unsigned budget)
{
    g_pa_budget = budget;
    a7r3_dsb();
}

int a7r3_fb_pop_probed_pa(unsigned long *out_pa)
{
    unsigned t = g_pa_tail;
    if (t == g_pa_head)
        return 0;
    if (out_pa)
        *out_pa = g_pa_ring[t & (PA_RING_SZ - 1u)];
    a7r3_dsb();
    g_pa_tail = t + 1u;
    return 1;
}
