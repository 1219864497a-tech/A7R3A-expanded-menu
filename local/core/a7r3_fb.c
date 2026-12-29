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
typedef int (*set_entry_fn)(void *self, void *info);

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
/* Preserve the local V1.81 lifecycle guard: once the present hook has been
 * installed, the process may still be inside ioctl_hook_fn on a native
 * thread when close runs.  Keep the mappings until the next cold boot. */
static int g_ioctl_installed_once;
static ioctl_fn g_orig_ioctl;
static volatile unsigned long *g_vdf_got;
static set_entry_fn g_orig_set_entry;
static volatile unsigned g_vdf_last_ms;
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
    if (g_ioctl_installed_once) {
        g_guard_active = 0;
        a7r3_dsb();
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

static int ov_covers_px(unsigned x, unsigned y);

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
        if (ov_covers_px(x, y))
            continue;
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
    unsigned i0 = 0u, i1;
    unsigned off0, off1, mz0, mz1;
    uint16_t d0, d1, o0, o1;
    int intact = 1, overlay = 0, restored = 0;
    int buf;

    if (!g_fb_ok || !g_pb_box_active || n == 0u)
        return 0;
    while (i0 < n && ov_covers_px(g_pb_px[i0].x, g_pb_px[i0].y))
        i0++;
    if (i0 >= n)
        return 1;
    i1 = n - 1u;
    while (i1 > i0 && ov_covers_px(g_pb_px[i1].x, g_pb_px[i1].y))
        i1--;
    off0 = (unsigned)g_pb_px[i0].y * A7R3_FB_W + (unsigned)g_pb_px[i0].x;
    off1 = (unsigned)g_pb_px[i1].y * A7R3_FB_W + (unsigned)g_pb_px[i1].x;
    mz0 = a7r3_morton_index(g_pb_px[i0].x, g_pb_px[i0].y);
    mz1 = a7r3_morton_index(g_pb_px[i1].x, g_pb_px[i1].y);
    d0 = g_pb_px[i0].drawn;
    d1 = g_pb_px[i1].drawn;
    o0 = g_pb_px[i0].orig;
    o1 = g_pb_px[i1].orig;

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

static int ioctl_hook_fn(int fd, unsigned long req, unsigned long arg);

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
static uint16_t g_toast_under_b[TOAST_W * TOAST_H];
static uint16_t g_toast_under_m[TOAST_W * TOAST_H];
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

/* Write a TOAST_W x TOAST_H box to the fixed screen position. */
static void toast_write_box(const uint16_t *src, unsigned stride)
{
    fb_write_rect(TOAST_X, TOAST_Y, TOAST_W, TOAST_H, src, stride);
}

static void toast_restore(void)
{
    if (g_toast_painted) {
        unsigned y, x;
        for (y = 0u; y < TOAST_H; y++) {
            unsigned sy = TOAST_Y + y;
            for (x = 0u; x < TOAST_W; x++) {
                unsigned sx = TOAST_X + x;
                unsigned k = y * TOAST_W + x;
                g_flip_va[sy * A7R3_FB_W + sx] = g_toast_under[k];
                g_flip_vb[sy * A7R3_FB_W + sx] = g_toast_under_b[k];
                g_ren_va[a7r3_morton_index(sx, sy)] = g_toast_under_m[k];
            }
        }
        a7r3_dsb();
    }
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

static void pb_box_pre_flip(volatile uint16_t *surf)
{
    unsigned i, n;
    int st;

    if (!surf || !g_fb_ok || !g_pb_box_active || g_pb_updating)
        return;
    st = pb_box_sample_state();
    if (pb_suppress_hold(st))
        return;
    if (st != 1 && st != 2 && st != 3)
        return;
    n = g_pb_px_cnt;
    for (i = 0u; i < n; i++) {
        unsigned x, y, off;
        uint16_t drawn, cur;
        if ((i & 63u) == 0u && (!g_pb_box_active || g_pb_stamp_abort || g_pb_updating))
            return;
        x = g_pb_px[i].x;
        y = g_pb_px[i].y;
        if (ov_covers_px(x, y))
            continue;
        off = y * A7R3_FB_W + x;
        drawn = g_pb_px[i].drawn;
        cur = surf[off];
        if ((st == 2 || st == 3) && cur != drawn)
            g_pb_px[i].orig = cur;
        surf[off] = drawn;
    }
    a7r3_dsb();
}

static void fb_write_linear_rect(volatile uint16_t *surf,
                                 unsigned rx, unsigned ry, unsigned rw, unsigned rh,
                                 const uint16_t *src, unsigned stride)
{
    unsigned x, y;
    int aligned2 = (((rx | rw) & 1u) == 0u);

    if (!surf)
        return;
    for (y = 0u; y < rh; y++) {
        const uint16_t *srow = src + y * stride;
        unsigned base = (ry + y) * A7R3_FB_W + rx;
        if (aligned2) {
            volatile uint32_t *d32 = (volatile uint32_t *)(surf + base);
            for (x = 0u; x < rw; x += 2u)
                d32[x >> 1] = (uint32_t)srow[x] | ((uint32_t)srow[x + 1u] << 16);
        } else {
            for (x = 0u; x < rw; x++)
                surf[base + x] = srow[x];
        }
    }
    a7r3_dsb();
}

static void toast_tick_target(volatile uint16_t *pre_flip_surf)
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
        /* V3.3 pre-flip can target either linear surface; capture every surface's own
         * underlay so restore never writes one surface's pixels over another. */
        for (y = 0u; y < TOAST_H; y++) {
            for (x = 0u; x < TOAST_W; x++) {
                unsigned sx = TOAST_X + x;
                unsigned sy = TOAST_Y + y;
                unsigned k = y * TOAST_W + x;
                g_toast_under[k] = g_flip_va[sy * A7R3_FB_W + sx];
                g_toast_under_b[k] = g_flip_vb[sy * A7R3_FB_W + sx];
                g_toast_under_m[k] = g_ren_va[a7r3_morton_index(sx, sy)];
            }
        }
        toast_paint_stage();
        g_toast_painted = 1;
    }
    if (pre_flip_surf)
        fb_write_linear_rect(pre_flip_surf, TOAST_X, TOAST_Y, TOAST_W, TOAST_H,
                             g_toast_stage + TOAST_X, A7R3_FB_W);
    else
        toast_write_box(g_toast_stage + TOAST_X, A7R3_FB_W);
}

/* Called from the present ioctl hook only. */
static void toast_tick(void)
{
    toast_tick_target(NULL);
}

/* ---- persistent opaque panel overlay (1/4-screen sidebar) ---- */
#define PANEL_MAX_W 176u
#define PANEL_MAX_H 424u

static volatile int g_panel_req_on;
static volatile int g_panel_drop_req;
static volatile unsigned g_panel_req_seq;
static unsigned g_panel_req_x;
static unsigned g_panel_req_y;
static unsigned g_panel_req_w;
static unsigned g_panel_req_h;
static uint16_t g_panel_req_src[PANEL_MAX_W * PANEL_MAX_H];
static volatile int g_panel_lock;

static int g_panel_on;
static int g_panel_painted;
static unsigned g_panel_applied_seq;
static unsigned g_panel_x;
static unsigned g_panel_y;
static unsigned g_panel_w;
static unsigned g_panel_h;
static uint16_t g_panel_under[PANEL_MAX_W * PANEL_MAX_H];
static uint16_t g_panel_under_b[PANEL_MAX_W * PANEL_MAX_H];
static uint16_t g_panel_under_m[PANEL_MAX_W * PANEL_MAX_H];
static uint16_t g_panel_stage[PANEL_MAX_W * PANEL_MAX_H];

static void panel_tick_sync(int force_repaint);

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
    g_panel_drop_req = 0;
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
    a7r3_fb_panel_pump();
}

void a7r3_fb_panel_hide(void)
{
    g_panel_req_seq++;
    a7r3_dsb();
    g_panel_req_on = 0;
    a7r3_dsb();
    g_panel_req_seq++;
    a7r3_dsb();
    a7r3_fb_panel_pump();
}

void a7r3_fb_panel_drop(void)
{
    g_panel_drop_req = 1;
    g_panel_req_on = 0;
    a7r3_dsb();
}

int a7r3_fb_panel_is_active(void)
{
    if (g_panel_drop_req)
        return 0;
    return g_panel_req_on || g_panel_on;
}

static int panel_has_work(void)
{
    return g_panel_drop_req || g_panel_req_on || g_panel_on ||
           g_panel_req_seq != g_panel_applied_seq;
}

static void panel_write_linear(volatile uint16_t *surf, const uint16_t *src)
{
    unsigned y, x;
    int aligned2 = (((g_panel_x | g_panel_w) & 1u) == 0u);

    if (!surf)
        return;
    for (y = 0u; y < g_panel_h; y++) {
        const uint16_t *srow = src + y * g_panel_w;
        unsigned base = (g_panel_y + y) * A7R3_FB_W + g_panel_x;
        if (g_panel_drop_req)
            return;
        if (aligned2) {
            volatile uint32_t *d32 = (volatile uint32_t *)(surf + base);
            for (x = 0u; x < g_panel_w; x += 2u) {
                uint32_t pair = (uint32_t)srow[x] | ((uint32_t)srow[x + 1u] << 16);
                d32[x >> 1] = pair;
            }
        } else {
            for (x = 0u; x < g_panel_w; x++)
                surf[base + x] = srow[x];
        }
    }
    a7r3_dsb();
}

static void panel_write_morton(const uint16_t *src)
{
    unsigned y, x;
    int aligned2 = (((g_panel_x | g_panel_w) & 1u) == 0u);

    if (!g_ren_va)
        return;
    for (y = 0u; y < g_panel_h; y++) {
        const uint16_t *srow = src + y * g_panel_w;
        unsigned sy = g_panel_y + y;
        unsigned yy = (A7R3_FB_H - 1u) - sy;
        unsigned rowbase = (yy >> 3) * (A7R3_FB_W >> 3);
        unsigned zy = ((yy & 1u) << 1) | ((yy & 2u) << 2) | ((yy & 4u) << 3);
        if (g_panel_drop_req)
            return;
        if (aligned2) {
            for (x = 0u; x < g_panel_w; x += 2u) {
                unsigned sx = g_panel_x + x;
                unsigned mi = ((rowbase + (sx >> 3)) * 64u) +
                              (zy | ((sx & 2u) << 1) | ((sx & 4u) << 2));
                volatile uint32_t *d32 = (volatile uint32_t *)(g_ren_va + mi);
                uint32_t pair = (uint32_t)srow[x] | ((uint32_t)srow[x + 1u] << 16);
                *d32 = pair;
            }
        } else {
            for (x = 0u; x < g_panel_w; x++)
                g_ren_va[a7r3_morton_index(g_panel_x + x, sy)] = srow[x];
        }
    }
    a7r3_dsb();
}

static void panel_restore(void)
{
    if (g_panel_drop_req) {
        g_panel_painted = 0;
        g_panel_on = 0;
        return;
    }
    if (g_panel_painted && g_panel_w > 0u && g_panel_h > 0u) {
        panel_write_linear(g_flip_va, g_panel_under);
        panel_write_linear(g_flip_vb, g_panel_under_b);
        panel_write_morton(g_panel_under_m);
    }
    g_panel_painted = 0;
    g_panel_on = 0;
}

static void panel_tick_locked_target(int force_repaint, volatile uint16_t *pre_flip_surf)
{
    unsigned seq1;
    int need_paint = force_repaint;

    if (g_panel_drop_req) {
        g_panel_drop_req = 0;
        g_panel_painted = 0;
        g_panel_on = 0;
        g_panel_applied_seq = g_panel_req_seq;
        a7r3_dsb();
        return;
    }

    seq1 = g_panel_req_seq;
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
                need_paint = 1;
            }
        }
    }

    if (!g_panel_on || g_panel_drop_req)
        return;

    if (!g_panel_painted) {
        unsigned y, x;
        /* Capture all three surfaces independently; see toast_tick_target(). */
        for (y = 0u; y < g_panel_h; y++) {
            unsigned sy = g_panel_y + y;
            for (x = 0u; x < g_panel_w; x++) {
                unsigned sx = g_panel_x + x;
                unsigned k = y * g_panel_w + x;
                g_panel_under[k] = g_flip_va[sy * A7R3_FB_W + sx];
                g_panel_under_b[k] = g_flip_vb[sy * A7R3_FB_W + sx];
                g_panel_under_m[k] = g_ren_va[a7r3_morton_index(sx, sy)];
            }
        }
        g_panel_painted = 1;
        need_paint = 1;
    }
    if (!need_paint)
        return;
    if (pre_flip_surf) {
        if (!g_panel_drop_req)
            panel_write_linear(pre_flip_surf, g_panel_stage);
        return;
    }
    if (!g_panel_drop_req)
        panel_write_linear(g_flip_va, g_panel_stage);
    if (!g_panel_drop_req)
        panel_write_linear(g_flip_vb, g_panel_stage);
    if (!g_panel_drop_req)
        panel_write_morton(g_panel_stage);
}

static void panel_tick_locked(int force_repaint)
{
    panel_tick_locked_target(force_repaint, NULL);
}

static void panel_pre_flip(volatile uint16_t *surf)
{
    if (!g_fb_ok || !surf)
        return;
    if (__sync_lock_test_and_set(&g_panel_lock, 1))
        return;
    panel_tick_locked_target(1, surf);
    __sync_lock_release(&g_panel_lock);
}

static void panel_tick_sync(int force_repaint)
{
    if (!g_fb_ok)
        return;
    if (__sync_lock_test_and_set(&g_panel_lock, 1))
        return;
    panel_tick_locked(force_repaint);
    __sync_lock_release(&g_panel_lock);
}

void a7r3_fb_panel_pump(void)
{
    if (g_fb_ok && panel_has_work())
        panel_tick_sync(0);
}

/* ---- persistent bitmap overlays (waveform + secondary badge) ----
 * Worker threads stage a bitmap; the present ioctl hook (UI thread) or overlay_pump applies both slots. */
#define OV_MAX_PIXELS A7R3_FB_OVL_MAX_PIXELS
#define BG_MAX_PIXELS A7R3_FB_BADGE_MAX_PIXELS

typedef struct {
    volatile int req;                           /* 1 = new bitmap staged, 2 = hide requested */
    int req_x, req_y, req_w, req_h, req_scale;
    int req_fast;
    int req_has_zero;
    uint16_t *req_pix;
    int on;                                     /* UI thread only from here on */
    int painted;
    int x, y, w, h, scale;
    int fast;
    int has_zero;
    uint16_t *pix;
    uint16_t *old;                              /* previous bitmap (valid when old_valid) */
    int old_valid;
    uint16_t *under_a;                          /* per-surface underlay for clean hide */
    uint16_t *under_b;
    uint16_t *under_m;
    int under_valid;
    unsigned under_max_pixels;
    unsigned max_pixels;
    int max_scale;
} ov_slot_t;

static uint16_t g_ov_req_pix[OV_MAX_PIXELS];
static uint16_t g_ov_pix[OV_MAX_PIXELS];
static uint16_t g_ov_old[OV_MAX_PIXELS];
static uint16_t g_bg_req_pix[BG_MAX_PIXELS];
static uint16_t g_bg_pix[BG_MAX_PIXELS];
static uint16_t g_bg_old[BG_MAX_PIXELS];
static uint16_t g_ov_under_a[A7R3_FB_PIXELS];
static uint16_t g_ov_under_b[A7R3_FB_PIXELS];
static uint16_t g_ov_under_m[A7R3_FB_PIXELS];
static uint16_t g_bg_under_a[BG_MAX_PIXELS];
static uint16_t g_bg_under_b[BG_MAX_PIXELS];
static uint16_t g_bg_under_m[BG_MAX_PIXELS];

static ov_slot_t g_ov_slot = {
    .req_scale = 1, .scale = 1,
    .req_pix = g_ov_req_pix, .pix = g_ov_pix, .old = g_ov_old,
    .under_a = g_ov_under_a, .under_b = g_ov_under_b, .under_m = g_ov_under_m,
    .under_max_pixels = A7R3_FB_PIXELS,
    .max_pixels = OV_MAX_PIXELS, .max_scale = 2,
};

static ov_slot_t g_bg_slot = {
    .req_scale = 1, .scale = 1,
    .req_pix = g_bg_req_pix, .pix = g_bg_pix, .old = g_bg_old,
    .under_a = g_bg_under_a, .under_b = g_bg_under_b, .under_m = g_bg_under_m,
    .under_max_pixels = BG_MAX_PIXELS,
    .max_pixels = BG_MAX_PIXELS, .max_scale = 1,
};

static int ov_slot_covers(const ov_slot_t *s, unsigned x, unsigned y)
{
    int dw, dh;
    if (!s->on)
        return 0;
    dw = s->w * s->scale;
    dh = s->h * s->scale;
    return (int)x >= s->x && (int)x < s->x + dw &&
           (int)y >= s->y && (int)y < s->y + dh;
}

static int ov_covers_px(unsigned x, unsigned y)
{
    return ov_slot_covers(&g_ov_slot, x, y) || ov_slot_covers(&g_bg_slot, x, y);
}

static int ov_slot_set(ov_slot_t *s, int x, int y, int w, int h, int scale, int fast, const uint16_t *pix)
{
    unsigned i, n;
    int dw, dh;
    int hz = 0;

    if (!pix || w <= 0 || h <= 0 ||
        (unsigned)w > A7R3_FB_W || (unsigned)h > A7R3_FB_H ||
        scale < 1 || scale > s->max_scale)
        return -1;
    n = (unsigned)w * (unsigned)h;
    if (n > s->max_pixels)
        return -1;
    dw = w * scale;
    dh = h * scale;
    if (x < 0 || y < 0 || x + dw > (int)A7R3_FB_W || y + dh > (int)A7R3_FB_H)
        return -1;
    if ((unsigned)dw * (unsigned)dh > s->under_max_pixels)
        return -1;
    if (s->req == 1)
        return -1;                              /* previous bitmap not consumed yet */
    for (i = 0u; i < n; i++) {
        s->req_pix[i] = pix[i];
        if (pix[i] == 0u)
            hz = 1;
    }
    s->req_x = x; s->req_y = y; s->req_w = w; s->req_h = h;
    s->req_scale = scale;
    s->req_fast = fast;
    s->req_has_zero = hz;
    a7r3_dsb();
    s->req = 1;
    a7r3_dsb();
    return 0;
}

static void ov_slot_hide(ov_slot_t *s)
{
    a7r3_dsb();
    s->req = 2;
    a7r3_dsb();
}

int a7r3_fb_overlay_set_scaled(int x, int y, int w, int h, int scale, const uint16_t *pix)
{
    return ov_slot_set(&g_ov_slot, x, y, w, h, scale, 0, pix);
}

int a7r3_fb_overlay_set_fast(int x, int y, int w, int h, int scale, const uint16_t *pix)
{
    return ov_slot_set(&g_ov_slot, x, y, w, h, scale, 1, pix);
}

int a7r3_fb_overlay_set(int x, int y, int w, int h, const uint16_t *pix)
{
    return ov_slot_set(&g_ov_slot, x, y, w, h, 1, 0, pix);
}

void a7r3_fb_overlay_hide(void)
{
    ov_slot_hide(&g_ov_slot);
}

int a7r3_fb_badge_set(int x, int y, int w, int h, const uint16_t *pix)
{
    return ov_slot_set(&g_bg_slot, x, y, w, h, 1, 0, pix);
}

void a7r3_fb_badge_hide(void)
{
    ov_slot_hide(&g_bg_slot);
}

/* ---- dedicated 1:1 semi-transparent ghost preview (zero extra copy, 16-band partial repaint) ---- */
#define GHOST_BANDS 16u

static volatile int g_gh_req;          /* 1 = show/refresh, 2 = hide */
static volatile int g_gh_req_x, g_gh_req_y, g_gh_req_w, g_gh_req_h;
static const uint16_t *volatile g_gh_req_pix;
static volatile int g_gh_lock;

static int g_gh_on;
static int g_gh_painted;
static int g_gh_painted_a;
static int g_gh_painted_b;
static int g_gh_x, g_gh_y, g_gh_w, g_gh_h;
static const uint16_t *g_gh_pix;

int a7r3_fb_ghost_set(int x, int y, int w, int h, const uint16_t *pix)
{
    if (!pix || w <= 0 || h <= 0 ||
        x < 0 || y < 0 ||
        x + w > (int)A7R3_FB_W || y + h > (int)A7R3_FB_H)
        return -1;
    g_gh_req_x = x;
    g_gh_req_y = y;
    g_gh_req_w = w;
    g_gh_req_h = h;
    g_gh_req_pix = pix;
    a7r3_dsb();
    g_gh_req = 1;
    a7r3_dsb();
    return 0;
}

void a7r3_fb_ghost_hide(void)
{
    a7r3_dsb();
    g_gh_req = 2;
    a7r3_dsb();
}

int a7r3_fb_ghost_is_on(void)
{
    return g_gh_on || (g_gh_req == 1);
}

static int ghost_pending(void)
{
    return g_gh_req || g_gh_on;
}

static void ghost_write_linear_bands(volatile uint16_t *surf, unsigned band_mask)
{
    unsigned b;
    unsigned gh = (unsigned)g_gh_h;
    unsigned gw = (unsigned)g_gh_w;
    unsigned gx = (unsigned)g_gh_x;
    unsigned gy = (unsigned)g_gh_y;
    int aligned2 = (((gx | gw) & 1u) == 0u);
    const uint16_t *src = g_gh_pix;

    if (!surf || !src || !band_mask)
        return;
    for (b = 0u; b < GHOST_BANDS; b++) {
        unsigned y0, y1, y;
        if (!(band_mask & (1u << b)))
            continue;
        y0 = (b * gh) >> 4;
        y1 = ((b + 1u) * gh) >> 4;
        for (y = y0; y < y1; y++) {
            const uint16_t *srow = src + y * gw;
            volatile uint16_t *drow = surf + (gy + y) * A7R3_FB_W + gx;
            if (aligned2) {
                volatile uint32_t *d32 = (volatile uint32_t *)drow;
                unsigned x;
                for (x = 0u; x < gw; x += 2u) {
                    uint16_t p0 = srow[x], p1 = srow[x + 1u];
                    uint32_t c32;
                    if ((p0 | p1) == 0u)
                        continue;
                    c32 = d32[x >> 1];
                    if (c32 == 0u) {
                        d32[x >> 1] = (uint32_t)p0 | ((uint32_t)p1 << 16);
                    } else {
                        uint16_t c0 = (uint16_t)(c32 & 0xffffu);
                        uint16_t c1 = (uint16_t)(c32 >> 16);
                        int chg = 0;
                        if (c0 == 0u && p0 != 0u) { c0 = p0; chg = 1; }
                        if (c1 == 0u && p1 != 0u) { c1 = p1; chg = 1; }
                        if (chg)
                            d32[x >> 1] = (uint32_t)c0 | ((uint32_t)c1 << 16);
                    }
                }
            } else {
                unsigned x;
                for (x = 0u; x < gw; x++) {
                    uint16_t p = srow[x];
                    if (p != 0u && drow[x] == 0u)
                        drow[x] = p;
                }
            }
        }
    }
    a7r3_dsb();
}

static void ghost_write_morton_all(void)
{
    unsigned y, x;
    unsigned gh = (unsigned)g_gh_h;
    unsigned gw = (unsigned)g_gh_w;
    unsigned gx = (unsigned)g_gh_x;
    unsigned gy = (unsigned)g_gh_y;
    const uint16_t *src = g_gh_pix;

    if (!g_ren_va || !src)
        return;
    for (y = 0u; y < gh; y++) {
        const uint16_t *srow = src + y * gw;
        unsigned sy = gy + y;
        unsigned yy = (A7R3_FB_H - 1u) - sy;
        unsigned rowbase = (yy >> 3) * (A7R3_FB_W >> 3);
        unsigned zy = ((yy & 1u) << 1) | ((yy & 2u) << 2) | ((yy & 4u) << 3);
        for (x = 0u; x < gw; x++) {
            uint16_t p = srow[x];
            if (p != 0u) {
                unsigned sx = gx + x;
                unsigned mi = ((rowbase + (sx >> 3)) * 64u) +
                              (zy | (sx & 1u) | ((sx & 2u) << 1) | ((sx & 4u) << 2));
                if (g_ren_va[mi] == 0u)
                    g_ren_va[mi] = p;
            }
        }
    }
    a7r3_dsb();
}

static void ghost_clear_all(void)
{
    unsigned y, x;
    unsigned gh = (unsigned)g_gh_h;
    unsigned gw = (unsigned)g_gh_w;
    unsigned gx = (unsigned)g_gh_x;
    unsigned gy = (unsigned)g_gh_y;
    const uint16_t *src = g_gh_pix;

    if (!g_gh_painted || !src)
        return;
    for (y = 0u; y < gh; y++) {
        const uint16_t *srow = src + y * gw;
        unsigned sy = gy + y;
        unsigned base = sy * A7R3_FB_W + gx;
        unsigned yy = (A7R3_FB_H - 1u) - sy;
        unsigned rowbase = (yy >> 3) * (A7R3_FB_W >> 3);
        unsigned zy = ((yy & 1u) << 1) | ((yy & 2u) << 2) | ((yy & 4u) << 3);
        for (x = 0u; x < gw; x++) {
            uint16_t p = srow[x];
            if (p != 0u) {
                unsigned io = base + x;
                unsigned sx = gx + x;
                unsigned mi = ((rowbase + (sx >> 3)) * 64u) +
                              (zy | (sx & 1u) | ((sx & 2u) << 1) | ((sx & 4u) << 2));
                if (g_flip_va && g_flip_va[io] == p) g_flip_va[io] = 0u;
                if (g_flip_vb && g_flip_vb[io] == p) g_flip_vb[io] = 0u;
                if (g_ren_va && g_ren_va[mi] == p)   g_ren_va[mi] = 0u;
            }
        }
    }
    a7r3_dsb();
    g_gh_painted = 0;
    g_gh_painted_a = 0;
    g_gh_painted_b = 0;
}

static unsigned ghost_dirty_bands(volatile uint16_t *surf)
{
    unsigned b, mask = 0u;
    unsigned gh = (unsigned)g_gh_h;
    unsigned gw = (unsigned)g_gh_w;
    unsigned gx = (unsigned)g_gh_x;
    unsigned gy = (unsigned)g_gh_y;
    const uint16_t *src = g_gh_pix;

    if (!surf || !src)
        return 0u;
    for (b = 0u; b < GHOST_BANDS; b++) {
        unsigned y0 = (b * gh) >> 4;
        unsigned y1 = ((b + 1u) * gh) >> 4;
        unsigned ys[3];
        unsigned r;
        int dirty = 0;
        if (y1 <= y0)
            continue;
        ys[0] = y0;
        ys[1] = (y0 + y1) >> 1;
        ys[2] = y1 - 1u;
        for (r = 0u; r < 3u && !dirty; r++) {
            unsigned yr = ys[r];
            unsigned k;
            for (k = 0u; k < 8u; k++) {
                unsigned x = ((2u * k + 1u) * gw) >> 4;
                uint16_t p = src[yr * gw + x];
                if (p == 0u)
                    continue;
                if (surf[(gy + yr) * A7R3_FB_W + gx + x] == 0u) {
                    dirty = 1;
                    break;
                }
            }
        }
        if (dirty)
            mask |= (1u << b);
    }
    return mask;
}

static void ghost_apply_req(void)
{
    int req = g_gh_req;
    if (req == 2) {
        ghost_clear_all();
        g_gh_on = 0;
        g_gh_pix = NULL;
        g_gh_req = 0;
        a7r3_dsb();
        return;
    }
    if (req == 1) {
        if (g_gh_on && g_gh_painted &&
            (g_gh_x != g_gh_req_x || g_gh_y != g_gh_req_y ||
             g_gh_w != g_gh_req_w || g_gh_h != g_gh_req_h ||
             g_gh_pix != g_gh_req_pix)) {
            ghost_clear_all();
        }
        g_gh_x = g_gh_req_x;
        g_gh_y = g_gh_req_y;
        g_gh_w = g_gh_req_w;
        g_gh_h = g_gh_req_h;
        g_gh_pix = g_gh_req_pix;
        g_gh_on = 1;
        g_gh_painted = 0;
        g_gh_painted_a = 0;
        g_gh_painted_b = 0;
        g_gh_req = 0;
        a7r3_dsb();
    }
}

static void ghost_pre_flip(volatile uint16_t *surf)
{
    unsigned dirty;
    int is_a;
    int *pflag;
    if (!surf || !ghost_pending())
        return;
    if (__sync_lock_test_and_set(&g_gh_lock, 1))
        return;
    ghost_apply_req();
    if (g_gh_on) {
        is_a = (surf == g_flip_va);
        pflag = is_a ? &g_gh_painted_a : &g_gh_painted_b;
        dirty = (*pflag) ? ghost_dirty_bands(surf) : 0xffffu;
        if (dirty) {
            ghost_write_linear_bands(surf, dirty);
            *pflag = 1;
            g_gh_painted = 1;
        }
    }
    __sync_lock_release(&g_gh_lock);
}

void a7r3_fb_ghost_pump(void)
{
    if (!g_fb_ok || !ghost_pending())
        return;
    if (__sync_lock_test_and_set(&g_gh_lock, 1))
        return;
    ghost_apply_req();
    if (g_gh_on && (!g_gh_painted_a || !g_gh_painted_b)) {
        ghost_write_linear_bands(g_flip_va, 0xffffu);
        ghost_write_linear_bands(g_flip_vb, 0xffffu);
        ghost_write_morton_all();
        g_gh_painted_a = 1;
        g_gh_painted_b = 1;
        g_gh_painted = 1;
    }
    __sync_lock_release(&g_gh_lock);
}

static int ov_pending(void)
{
    return g_ov_slot.req || g_ov_slot.on || g_bg_slot.req || g_bg_slot.on;
}

static void ov_slot_write_fast_linear(volatile uint16_t *surf, const ov_slot_t *s);
static void ov_slot_write_fast_morton(const ov_slot_t *s);

/* Snapshot the native pixels under the current overlay rectangle on all three surfaces.  The
 * surfaces can diverge (flipA, flipB and the Morton render target), so restoring all of them from
 * one surface snapshot leaves foreign/black pixels.  Called only when the overlay first appears or
 * changes rectangle, never while its own pixels are already on screen. */
static void ov_slot_under_capture(ov_slot_t *s)
{
    int dx, dy;
    int sc = s->scale;
    int dw = s->w * sc;
    int dh = s->h * sc;
    unsigned di = 0u;

    s->under_valid = 0;
    if (!g_flip_va || !g_flip_vb || !g_ren_va ||
        !s->under_a || !s->under_b || !s->under_m)
        return;
    if ((unsigned)dw * (unsigned)dh > s->under_max_pixels)
        return;
    for (dy = 0; dy < dh; dy++) {
        unsigned sy = (unsigned)(s->y + dy);
        for (dx = 0; dx < dw; dx++, di++) {
            unsigned sx = (unsigned)(s->x + dx);
            s->under_a[di] = g_flip_va[sy * A7R3_FB_W + sx];
            s->under_b[di] = g_flip_vb[sy * A7R3_FB_W + sx];
            s->under_m[di] = g_ren_va[a7r3_morton_index(sx, sy)];
        }
    }
    s->under_valid = 1;
}

/* A floating scope owns its whole rectangle: replace every pixel on every surface rather than
 * compositing over transparent pixels only.  The old conditional paint left pixels from earlier
 * bitmaps on screen when the scope content or size changed, which is the black residue users see. */
static void ov_slot_write(const ov_slot_t *s)
{
    ov_slot_write_fast_linear(g_flip_va, s);
    ov_slot_write_fast_linear(g_flip_vb, s);
    ov_slot_write_fast_morton(s);
}

/* Hide: for each surface, restore its own underlay only where the pixel still holds our current bitmap.
 * Native UI pixels painted over us in the meantime are left intact.  If the underlay was unavailable,
 * fall back to the old transparent-0 clear. */
static void ov_slot_restore(ov_slot_t *s)
{
    int dx, dy;
    int sc = s->scale;
    int dw = s->w * sc;
    int dh = s->h * sc;
    unsigned di = 0u;

    if (s->painted) {
        for (dy = 0; dy < dh; dy++) {
            int y = (sc == 2) ? (dy >> 1) : dy;
            unsigned sy = (unsigned)(s->y + dy);
            for (dx = 0; dx < dw; dx++) {
                int x = (sc == 2) ? (dx >> 1) : dx;
                uint16_t px = s->pix[y * s->w + x];
                unsigned sx = (unsigned)(s->x + dx);
                unsigned io = sy * A7R3_FB_W + sx;
                unsigned mi = a7r3_morton_index(sx, sy);
                if (px == 0u) {
                    di++;
                    continue;
                }
                if (s->under_valid) {
                    if (g_flip_va[io] == px) g_flip_va[io] = s->under_a[di];
                    if (g_flip_vb[io] == px) g_flip_vb[io] = s->under_b[di];
                    if (g_ren_va[mi] == px)  g_ren_va[mi] = s->under_m[di];
                } else {
                    if (g_flip_va[io] == px) g_flip_va[io] = 0;
                    if (g_flip_vb[io] == px) g_flip_vb[io] = 0;
                    if (g_ren_va[mi] == px)  g_ren_va[mi] = 0;
                }
                di++;
            }
        }
        a7r3_dsb();
    }
    s->painted = 0;
    s->on = 0;
    s->old_valid = 0;
    s->under_valid = 0;
}

/* True unless a sampled non-transparent overlay pixel was cleared to 0 on a flip surface (native full clear). */
static int ov_slot_intact(const ov_slot_t *s)
{
    unsigned k;
    unsigned dw = (unsigned)(s->w * s->scale);
    unsigned dh = (unsigned)(s->h * s->scale);
    int sc = s->scale;

    for (k = 0u; k < 64u; k++) {            /* 64 个散点；除数均为常数，避免 __aeabi_uidiv */
        unsigned dx = (((2u * k + 1u) * dw) / 128u);
        unsigned dy = ((((k * 7u + 3u) % 64u) * dh) / 64u);
        unsigned x = (sc == 2) ? (dx >> 1) : dx;
        unsigned y = (sc == 2) ? (dy >> 1) : dy;
        unsigned sx, sy;
        uint16_t px = s->pix[y * (unsigned)s->w + x];
        if (px == 0u)
            continue;
        sx = (unsigned)s->x + dx;
        sy = (unsigned)s->y + dy;
        if (g_flip_va[sy * A7R3_FB_W + sx] != px ||
            g_flip_vb[sy * A7R3_FB_W + sx] != px ||
            g_ren_va[a7r3_morton_index(sx, sy)] != px)
            return 0;                   /* native composite overwrote us: repaint on top */
    }
    return 1;
}

static volatile int g_ov_lock;
static volatile unsigned g_ov_last_ioctl_ms;

unsigned a7r3_fb_last_ioctl_ms(void)
{
    return g_ov_last_ioctl_ms;
}

static void ov_slot_write_fast_linear(volatile uint16_t *surf, const ov_slot_t *s)
{
    unsigned y, x;
    unsigned sw = (unsigned)s->w, sh = (unsigned)s->h;
    unsigned sx0 = (unsigned)s->x, sy0 = (unsigned)s->y;
    int sc = s->scale;

    if (!surf)
        return;
    if (sc == 2) {
        int even_x = ((sx0 & 1u) == 0u);
        for (y = 0u; y < sh; y++) {
            const uint16_t *srow = s->pix + y * sw;
            unsigned base0 = (sy0 + (y << 1)) * A7R3_FB_W + sx0;
            unsigned base1 = base0 + A7R3_FB_W;
            if (even_x) {
                volatile uint32_t *d0 = (volatile uint32_t *)(surf + base0);
                volatile uint32_t *d1 = (volatile uint32_t *)(surf + base1);
                for (x = 0u; x < sw; x++) {
                    uint32_t pair = (uint32_t)srow[x] | ((uint32_t)srow[x] << 16);
                    d0[x] = pair;
                    d1[x] = pair;
                }
            } else {
                for (x = 0u; x < sw; x++) {
                    uint16_t px = srow[x];
                    unsigned dx = x << 1;
                    surf[base0 + dx] = px; surf[base0 + dx + 1u] = px;
                    surf[base1 + dx] = px; surf[base1 + dx + 1u] = px;
                }
            }
        }
    } else {
        int aligned2 = (((sx0 | sw) & 1u) == 0u);
        for (y = 0u; y < sh; y++) {
            const uint16_t *srow = s->pix + y * sw;
            unsigned base = (sy0 + y) * A7R3_FB_W + sx0;
            if (aligned2) {
                volatile uint32_t *d32 = (volatile uint32_t *)(surf + base);
                for (x = 0u; x < sw; x += 2u)
                    d32[x >> 1] = (uint32_t)srow[x] | ((uint32_t)srow[x + 1u] << 16);
            } else {
                for (x = 0u; x < sw; x++)
                    surf[base + x] = srow[x];
            }
        }
    }
    a7r3_dsb();
}

static void ov_slot_write_fast_morton(const ov_slot_t *s)
{
    unsigned sw = (unsigned)s->w, sh = (unsigned)s->h;
    unsigned sx0 = (unsigned)s->x, sy0 = (unsigned)s->y;
    int sc = s->scale;
    unsigned dw = sw * (unsigned)sc;
    unsigned dh = sh * (unsigned)sc;

    if (!g_ren_va)
        return;
    if (((sx0 | sy0 | dw | dh) & 7u) == 0u) {
        unsigned tiles_x = dw >> 3, tiles_y = dh >> 3;
        unsigned base_tx = sx0 >> 3;
        unsigned ty, tx;
        for (ty = 0u; ty < tiles_y; ty++) {
            unsigned yy_tile = ((A7R3_FB_H - 1u) - (sy0 + (ty << 3))) >> 3;
            unsigned row_tile_base = yy_tile * (A7R3_FB_W >> 3);
            for (tx = 0u; tx < tiles_x; tx++) {
                uint32_t tile32[32];
                unsigned ly, lx2;
                unsigned tile_off = (row_tile_base + base_tx + tx) * 64u;
                volatile uint32_t *dst = (volatile uint32_t *)(g_ren_va + tile_off);
                for (ly = 0u; ly < 8u; ly++) {
                    unsigned yy_in = 7u - ly;
                    unsigned zy_half = (yy_in & 1u) | ((yy_in & 2u) << 1) | ((yy_in & 4u) << 2);
                    const uint16_t *srow = (sc == 2)
                        ? (s->pix + ((ty << 2) + (ly >> 1)) * sw + (tx << 2))
                        : (s->pix + ((ty << 3) + ly) * sw + (tx << 3));
                    for (lx2 = 0u; lx2 < 8u; lx2 += 2u) {
                        unsigned z_half = zy_half | (lx2 & 2u) | ((lx2 & 4u) << 1);
                        if (sc == 2) {
                            uint16_t px = srow[lx2 >> 1];
                            tile32[z_half] = (uint32_t)px | ((uint32_t)px << 16);
                        } else {
                            tile32[z_half] = (uint32_t)srow[lx2] | ((uint32_t)srow[lx2 + 1u] << 16);
                        }
                    }
                }
                {
                    unsigned k;
                    for (k = 0u; k < 32u; k += 4u) {
                        uint32_t w0 = tile32[k], w1 = tile32[k + 1u],
                                 w2 = tile32[k + 2u], w3 = tile32[k + 3u];
                        dst[k] = w0;
                        dst[k + 1u] = w1;
                        dst[k + 2u] = w2;
                        dst[k + 3u] = w3;
                    }
                }
            }
        }
    } else {
        unsigned dy, dx;
        for (dy = 0u; dy < dh; dy++) {
            unsigned y = (sc == 2) ? (dy >> 1) : dy;
            unsigned sy = sy0 + dy;
            const uint16_t *srow = s->pix + y * sw;
            for (dx = 0u; dx < dw; dx++) {
                unsigned x = (sc == 2) ? (dx >> 1) : dx;
                g_ren_va[a7r3_morton_index(sx0 + dx, sy)] = srow[x];
            }
        }
    }
    a7r3_dsb();
}

/* A scope bitmap may use 0 as a transparent hole (false colour only covers the photo/live image,
 * playback false colour leaves the surrounding UI alone).  Rewrite every non-zero pixel so no old
 * scope content survives, but never paint a transparent 0 over native UI.  If a zero pixel was
 * non-zero in the previous frame, restore the per-surface underlay there instead. */
static void ov_slot_write_transparent(ov_slot_t *s)
{
    int dx, dy;
    int sc = s->scale;
    int dw = s->w * sc;
    int dh = s->h * sc;
    unsigned di = 0u;

    if (!g_flip_va || !g_flip_vb || !g_ren_va)
        return;
    for (dy = 0; dy < dh; dy++) {
        int y = (sc == 2) ? (dy >> 1) : dy;
        unsigned sy = (unsigned)(s->y + dy);
        for (dx = 0; dx < dw; dx++, di++) {
            int x = (sc == 2) ? (dx >> 1) : dx;
            unsigned k = (unsigned)(y * s->w + x);
            unsigned sx = (unsigned)(s->x + dx);
            unsigned io = sy * A7R3_FB_W + sx;
            unsigned mi = a7r3_morton_index(sx, sy);
            uint16_t px = s->pix[k];

            if (px != 0u) {
                g_flip_va[io] = px;
                g_flip_vb[io] = px;
                g_ren_va[mi] = px;
            } else if (s->old_valid) {
                uint16_t ob = s->old[k];
                if (ob != 0u) {
                    if (s->under_valid) {
                        if (g_flip_va[io] == ob) g_flip_va[io] = s->under_a[di];
                        if (g_flip_vb[io] == ob) g_flip_vb[io] = s->under_b[di];
                        if (g_ren_va[mi] == ob)  g_ren_va[mi] = s->under_m[di];
                    } else {
                        if (g_flip_va[io] == ob) g_flip_va[io] = 0;
                        if (g_flip_vb[io] == ob) g_flip_vb[io] = 0;
                        if (g_ren_va[mi] == ob)  g_ren_va[mi] = 0;
                    }
                }
            }
        }
    }
    a7r3_dsb();
}

static int ov_fast_morton_intact(const ov_slot_t *s)
{
    unsigned sw = (unsigned)s->w, sh = (unsigned)s->h;
    unsigned sx0 = (unsigned)s->x, sy0 = (unsigned)s->y;
    unsigned sc = (unsigned)s->scale;
    unsigned cx = sw >> 1, cy = sh >> 1;

    if (!g_ren_va || sw == 0u || sh == 0u)
        return 1;
    if (g_ren_va[a7r3_morton_index(sx0, sy0)] != s->pix[0])
        return 0;
    if (g_ren_va[a7r3_morton_index(sx0 + (sw - 1u) * sc, sy0)] != s->pix[sw - 1u])
        return 0;
    if (g_ren_va[a7r3_morton_index(sx0, sy0 + (sh - 1u) * sc)] != s->pix[(sh - 1u) * sw])
        return 0;
    if (g_ren_va[a7r3_morton_index(sx0 + cx * sc, sy0 + cy * sc)] != s->pix[cy * sw + cx])
        return 0;
    return 1;
}

static void ov_slot_apply_req(ov_slot_t *s)
{
    int req = s->req;

    if (req == 2) {
        ov_slot_restore(s);
        s->req = 0;
        return;
    }
    if (req == 1) {
        unsigned i, n = (unsigned)(s->req_w * s->req_h);
        int same = s->on && s->painted && s->x == s->req_x && s->y == s->req_y &&
                   s->w == s->req_w && s->h == s->req_h && s->scale == s->req_scale;

        if (s->on && !same)
            ov_slot_restore(s);         /* clears with the OLD pix/rect, so do it before replacing them */
        s->x = s->req_x; s->y = s->req_y; s->w = s->req_w; s->h = s->req_h;
        s->scale = s->req_scale;
        s->fast = s->req_fast;
        s->has_zero = s->req_has_zero;
        s->old_valid = 0;
        if (s->painted && same) {
            for (i = 0u; i < n; i++)
                s->old[i] = s->pix[i];
            s->old_valid = 1;
        }
        if (!same)
            ov_slot_under_capture(s);
        for (i = 0u; i < n; i++)
            s->pix[i] = s->req_pix[i];
        s->on = 1;
        s->painted = 0;                         /* (re)paint with the new pixels below */
        s->req = 0;
        a7r3_dsb();
    }
}

static void ov_slot_tick_locked(ov_slot_t *s, int from_ioctl)
{
    if (s->fast && from_ioctl) {
        if (s->req == 2)
            ov_slot_apply_req(s);
        return;
    }
    ov_slot_apply_req(s);
    if (!s->on)
        return;
    if (s->fast) {
        if (!s->painted) {
            if (s->has_zero) {
                ov_slot_write_transparent(s);
            } else {
                ov_slot_write_fast_linear(g_flip_va, s);
                ov_slot_write_fast_linear(g_flip_vb, s);
                ov_slot_write_fast_morton(s);
            }
            s->painted = 1;
        }
        return;
    }
    if (s->painted == 1 && ov_slot_intact(s))
        return;
    if (s->has_zero)
        ov_slot_write_transparent(s);
    else
        ov_slot_write(s);
    s->painted = 1;
}

static void ov_pre_ioctl(unsigned long req)
{
    int new_fast;

    if (req != 0xc0048211UL)
        return;
    if (!((g_ov_slot.on && g_ov_slot.fast) ||
          (g_ov_slot.req == 1 && g_ov_slot.req_fast) ||
          (g_ov_slot.req == 2 && g_ov_slot.fast)))
        return;
    if (__sync_lock_test_and_set(&g_ov_lock, 1))
        return;
    if (g_ov_slot.req == 2) {
        ov_slot_apply_req(&g_ov_slot);
        __sync_lock_release(&g_ov_lock);
        return;
    }
    new_fast = (g_ov_slot.req == 1 && g_ov_slot.req_fast);
    if (new_fast)
        ov_slot_apply_req(&g_ov_slot);
    if (g_ov_slot.on && g_ov_slot.fast) {
    if (new_fast) {
        /* A new live-view frame must reach all three surfaces, not only Morton: when the UI
             * later presents flipA/flipB they would otherwise keep an older scope bitmap (or a
             * cleared hole) until the next pump.  New frames are staged at the scope refresh rate,
             * not at 60 Hz, so this remains much cheaper than repainting on every present. */
            if (g_ov_slot.has_zero) {
                ov_slot_write_transparent(&g_ov_slot);
            } else {
                ov_slot_write_fast_linear(g_flip_va, &g_ov_slot);
                ov_slot_write_fast_linear(g_flip_vb, &g_ov_slot);
                ov_slot_write_fast_morton(&g_ov_slot);
            }
            g_ov_slot.painted = 1;
        } else if (!g_ov_slot.painted || !ov_fast_morton_intact(&g_ov_slot)) {
            if (g_ov_slot.has_zero)
                ov_slot_write_transparent(&g_ov_slot);
            else
                ov_slot_write_fast_morton(&g_ov_slot);
            g_ov_slot.painted = 1;
        }
    }
    __sync_lock_release(&g_ov_lock);
}

/* Present ioctl hook and the worker (a7r3_fb_overlay_pump) both apply the overlays; whoever gets the lock
 * does it, the other skips (the next present / pump retries). */
static void ov_tick(int from_ioctl)
{
    if (__sync_lock_test_and_set(&g_ov_lock, 1))
        return;
    ov_slot_tick_locked(&g_ov_slot, from_ioctl);
    ov_slot_tick_locked(&g_bg_slot, from_ioctl);
    __sync_lock_release(&g_ov_lock);
}

/* Worker thread: apply staged changes even when the UI is static and no present ioctl comes. */
void a7r3_fb_overlay_pump(void)
{
    if (g_fb_ok && ov_pending())
        ov_tick(0);
}

static void ov_slot_write_linear(volatile uint16_t *surf, const ov_slot_t *s)
{
    int dx, dy;
    int sc = s->scale;
    int dw = s->w * sc;
    int dh = s->h * sc;

    if (!surf)
        return;
    for (dy = 0; dy < dh; dy++) {
        int y = (sc == 2) ? (dy >> 1) : dy;
        unsigned sy = (unsigned)(s->y + dy);
        for (dx = 0; dx < dw; dx++) {
            int x = (sc == 2) ? (dx >> 1) : dx;
            unsigned k = (unsigned)(y * s->w + x);
            uint16_t px = s->pix[k];
            uint16_t ob = s->old_valid ? s->old[k] : 0;
            unsigned sx = (unsigned)(s->x + dx);
            unsigned io = sy * A7R3_FB_W + sx;
            uint16_t c = surf[io];
            if (c == 0 || c == px || c == ob)
                surf[io] = px;
        }
    }
    a7r3_dsb();
}

static void ov_pre_flip_slot_locked(ov_slot_t *s, volatile uint16_t *surf)
{
    ov_slot_apply_req(s);
    if (!s->on)
        return;
    if (s->fast)
        ov_slot_write_fast_linear(surf, s);
    else
        ov_slot_write_linear(surf, s);
    s->painted = 1;
}

static void ov_pre_flip(volatile uint16_t *surf)
{
    if (!surf || !ov_pending())
        return;
    if (__sync_lock_test_and_set(&g_ov_lock, 1))
        return;
    ov_pre_flip_slot_locked(&g_ov_slot, surf);
    ov_pre_flip_slot_locked(&g_bg_slot, surf);
    __sync_lock_release(&g_ov_lock);
}

static uint32_t g_vdf_sigs[16];
static unsigned g_vdf_sig_cnt;

static void vdf_note_sig(uint32_t num, uint32_t sel, uint16_t w, uint16_t h, uint32_t pa0)
{
    uint32_t pa_tag = (pa0 == A7R3_PA_FLIP_A) ? 1u :
                      (pa0 == A7R3_PA_FLIP_B) ? 2u : 3u;
    uint32_t sig = ((num & 0xfu) << 28) | ((sel & 0xfu) << 24) |
                   ((pa_tag & 0x3u) << 22) | (((uint32_t)w & 0x7ffu) << 11) |
                   ((uint32_t)h & 0x7ffu);
    unsigned i;
    if (g_vdf_sig_cnt >= 16u)
        return;
    for (i = 0u; i < g_vdf_sig_cnt; i++) {
        if (g_vdf_sigs[i] == sig)
            return;
    }
    g_vdf_sigs[g_vdf_sig_cnt++] = sig;
    a7r3_log_hex("SDK_VDF_SIG=", (unsigned long)sig);
    if (pa_tag == 3u)
        a7r3_log_hex("SDK_VDF_PA0=", (unsigned long)pa0);
}

static int vdf_set_entry_hook(void *self, void *info)
{
    if (g_fb_ok && info && a7r3_pm_readable(info, 0x30u)) {
        const uint8_t *p = (const uint8_t *)info;
        uint32_t num = *(const uint32_t *)(p + 0x14u);
        uint32_t pa0 = *(const uint32_t *)(p + 0x18u);
        uint16_t w   = *(const uint16_t *)(p + 0x1cu);
        uint16_t h   = *(const uint16_t *)(p + 0x1eu);
        uint32_t sel = *(const uint32_t *)(p + 0x28u);

        if (ghost_pending())
            vdf_note_sig(num, sel, w, h, pa0);

        if (num >= 1u && sel == 0u && w == A7R3_FB_W && h == A7R3_FB_H &&
            (pa0 == A7R3_PA_FLIP_A || pa0 == A7R3_PA_FLIP_B)) {
            volatile uint16_t *surf = (pa0 == A7R3_PA_FLIP_A) ? g_flip_va : g_flip_vb;
            int guard = (g_guard_active && g_pack_ready);

            g_vdf_last_ms = a7r3_now_ms();
            g_ov_last_ioctl_ms = g_vdf_last_ms;
            if (guard) {
                g_ioh_repairs += repair_surface_bands(surf, g_pack_linear);
            } else {
                if (g_pb_box_active && !g_pb_updating && a7r3_pb_focus_allow_stamp()) {
                    g_pb_in_ioctl = 1;
                    a7r3_dsb();
                    if (!g_guard_active && g_pb_box_active && !g_pb_updating &&
                        a7r3_pb_focus_allow_stamp())
                        pb_box_pre_flip(surf);
                    g_pb_in_ioctl = 0;
                    a7r3_dsb();
                }
                if (ghost_pending())
                    ghost_pre_flip(surf);
                if (panel_has_work())
                    panel_pre_flip(surf);
                if (toast_pending())
                    toast_tick_target(surf);
            }
        }
    }
    return g_orig_set_entry(self, info);
}

static int ov_fast_linear_intact(const ov_slot_t *s)
{
    unsigned sw = (unsigned)s->w, sh = (unsigned)s->h;
    unsigned sx0 = (unsigned)s->x, sy0 = (unsigned)s->y;
    unsigned sc = (unsigned)s->scale;
    unsigned cx = sw >> 1, cy = sh >> 1;
    unsigned i0 = sy0 * A7R3_FB_W + sx0;
    unsigned i1 = sy0 * A7R3_FB_W + sx0 + (sw - 1u) * sc;
    unsigned i2 = (sy0 + (sh - 1u) * sc) * A7R3_FB_W + sx0;
    unsigned i3 = (sy0 + cy * sc) * A7R3_FB_W + sx0 + cx * sc;
    uint16_t p0 = s->pix[0], p1 = s->pix[sw - 1u];
    uint16_t p2 = s->pix[(sh - 1u) * sw], p3 = s->pix[cy * sw + cx];

    if (!g_flip_va || !g_flip_vb || sw == 0u || sh == 0u)
        return 1;
    if (g_flip_va[i0] != p0 || g_flip_vb[i0] != p0) return 0;
    if (g_flip_va[i1] != p1 || g_flip_vb[i1] != p1) return 0;
    if (g_flip_va[i2] != p2 || g_flip_vb[i2] != p2) return 0;
    if (g_flip_va[i3] != p3 || g_flip_vb[i3] != p3) return 0;
    return 1;
}

static void ov_fallback_post_blit(void)
{
    if (!ov_pending())
        return;
    if (__sync_lock_test_and_set(&g_ov_lock, 1))
        return;
    if (g_ov_slot.req == 2) {
        ov_slot_apply_req(&g_ov_slot);
    } else if (g_ov_slot.req == 1 || (g_ov_slot.on && g_ov_slot.fast && !ov_fast_linear_intact(&g_ov_slot))) {
        if (g_ov_slot.req == 1)
            ov_slot_apply_req(&g_ov_slot);
        if (g_ov_slot.on && g_ov_slot.fast) {
            ov_slot_write_fast_linear(g_flip_va, &g_ov_slot);
            ov_slot_write_fast_linear(g_flip_vb, &g_ov_slot);
            g_ov_slot.painted = 1;
        }
    } else if (g_ov_slot.on && !g_ov_slot.fast && (!g_ov_slot.painted || !ov_slot_intact(&g_ov_slot))) {
        ov_slot_write_linear(g_flip_va, &g_ov_slot);
        ov_slot_write_linear(g_flip_vb, &g_ov_slot);
        g_ov_slot.painted = 1;
    }
    if (g_bg_slot.req == 2) {
        ov_slot_apply_req(&g_bg_slot);
    } else if (g_bg_slot.req == 1) {
        ov_slot_apply_req(&g_bg_slot);
        if (g_bg_slot.on) {
            ov_slot_write_linear(g_flip_va, &g_bg_slot);
            ov_slot_write_linear(g_flip_vb, &g_bg_slot);
            g_bg_slot.painted = 1;
        }
    }
    __sync_lock_release(&g_ov_lock);
}

static int panel_intact(void)
{
    unsigned cx, cy, off;
    uint16_t p0, p1;

    if (!g_panel_on || !g_panel_painted || g_panel_w == 0u || g_panel_h == 0u)
        return 0;
    if (!g_flip_va || !g_flip_vb)
        return 1;
    cx = g_panel_w >> 1;
    cy = g_panel_h >> 1;
    off = (g_panel_y + cy) * A7R3_FB_W + (g_panel_x + cx);
    p0 = g_panel_stage[cy * g_panel_w + cx];
    p1 = g_panel_stage[0];
    if (g_flip_va[off] != p0 || g_flip_vb[off] != p0) return 0;
    off = g_panel_y * A7R3_FB_W + g_panel_x;
    if (g_flip_va[off] != p1 || g_flip_vb[off] != p1) return 0;
    return 1;
}

static int ioctl_hook_fn(int fd, unsigned long req, unsigned long arg)
{
    int rc;
    int guard = (g_guard_active && g_pack_ready);
    int pb_box = (!g_guard_active && g_pb_box_active);
    unsigned now;
    int vdf_hot;

    if (!g_fb_ok || (req & 0xff00u) != 0x8200u ||
        (!guard && !pb_box && !toast_pending() && !panel_has_work() && !ov_pending()))
        return g_orig_ioctl(fd, req, arg);

    g_ioh_calls++;
    sniff_gpu_ioctl(req, arg);
    now = a7r3_now_ms();
    vdf_hot = (g_vdf_got != NULL && g_vdf_last_ms != 0u &&
               (unsigned)(now - g_vdf_last_ms) < 150u);
    if (req == 0xc0048211UL && ov_pending())
        ov_pre_ioctl(req);
    if (guard && req == 0xc0048211UL)
        g_ioh_repairs += repair_surface_bands(g_ren_va, g_pack_morton);
    rc = g_orig_ioctl(fd, req, arg);
    if (vdf_hot) {
        if ((req == 0xc0048211UL || req == 0xc0048212UL) && ov_pending()) {
            g_ov_last_ioctl_ms = now;
            ov_tick(1);
        }
        return rc;
    }
    if (req == 0xc0048211UL) {
        if (panel_has_work()) {
            if (!panel_intact() || g_panel_req_seq != g_panel_applied_seq || !g_panel_req_on)
                panel_tick_sync(1);
        }
        if (toast_pending())
            toast_tick();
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
        if (ov_pending()) {
            g_ov_last_ioctl_ms = now;
            ov_tick(1);
        }
    }
    if (req == 0xc0048212UL && ov_pending()) {
        g_ov_last_ioctl_ms = now;
        ov_tick(1);
    }
    return rc;
}

int a7r3_fb_install_ioctl_hook(void)
{
    unsigned long obj_base, libc_lo, orig;
    volatile unsigned long *slot, *vdf_slot;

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
    a7r3_dsb();
    *slot = (unsigned long)(uintptr_t)&ioctl_hook_fn;
    a7r3_dsb();
    g_ioctl_got = slot;
    g_ioctl_installed_once = 1;
    a7r3_log_hex("SDK_IOCTL_HOOK=", (unsigned long)slot);
    a7r3_log_hex("SDK_IOCTL_ORIG=", orig);

    vdf_slot = (volatile unsigned long *)(obj_base + A7R3_LIBOBJ_SET_ENTRY_GOT);
    if (a7r3_pm_writable((const void *)vdf_slot, 4)) {
        unsigned long vorig = *vdf_slot;
        if (vorig && vorig != (unsigned long)(uintptr_t)&vdf_set_entry_hook) {
            g_orig_set_entry = (set_entry_fn)vorig;
            a7r3_dsb();
            *vdf_slot = (unsigned long)(uintptr_t)&vdf_set_entry_hook;
            a7r3_dsb();
            g_vdf_got = vdf_slot;
            a7r3_log_hex("SDK_VDF_HOOK=", (unsigned long)vdf_slot);
            a7r3_log_hex("SDK_VDF_ORIG=", vorig);
        }
    }
    return 0;
}

void a7r3_fb_remove_ioctl_hook(void)
{
    g_guard_active = 0;
    a7r3_dsb();
    if (g_vdf_got && g_orig_set_entry) {
        *g_vdf_got = (unsigned long)(uintptr_t)g_orig_set_entry;
        a7r3_dsb();
        a7r3_log_hex("SDK_VDF_RESTORED=", (unsigned long)g_vdf_got);
        g_vdf_got = NULL;
    }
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
