/* A7R3A "FL4" four-pipeline LUT kernel module.
 *
 * Ported from the A7R3 v3.10 design to ILCE-7RM3A fw 1.00 (build
 * 37161_01.2021032401).  Every patch site below was derived from the A7R3A
 * av-cam.bin (extracted from n3:/av-cam.bin), not by shifting A7R3 addresses:
 *
 *   hook         A7R3A VA      length  how it was found
 *   -----------  ------------  ------  -------------------------------------
 *   coord        0x63D8FBDE    12      A7R3 12-byte tail matched except the
 *                                      first bl displacement; the callee and
 *                                      the tail block are decoded from this
 *                                      image (0x63AD770C / 0x63D8FE04).
 *   grid         0x63D926F2    12      full prologue byte-identical; the whole
 *                                      function body is reproduced in C.
 *   preview gam  0x63DBACD2    14      14 bytes byte-identical; resumes at
 *                                      0x63DBACE4 (after the blx memcpy).
 *   photo gam A  0x63B7ABE2    12      copies [96x10-bit gamma][9-word axis]
 *                                      into ctx+0x1D7C (CAP parameter ctx).
 *   photo gam B  0x63B7CFF6    12      same copy idiom, other caller chain.
 *
 * Only DRAM is touched (the module itself is loaded from /tmp_bt tmpfs and
 * patches the loaded av-cam image).  A cold boot restores everything.
 *
 * Copyright (c) 2026 A7R3A FL4 port.  MIT.
 */

#include <stdint.h>
#include <stddef.h>

#include "fl4_abi.h"
#include "fl4_data.h"
#include "a7r3_staple_data.h"

/* ------------------------------------------------------------------ */
/* A7R3A av-cam.bin (base 0x635C6000) hook addresses                  */
/* ------------------------------------------------------------------ */
#define SITE_COORD   0x63D8FBDEu
#define SITE_GRID    0x63D926F2u
#define SITE_PGAMMA  0x63DBACD2u
#define SITE_PHOTOA  0x63B7ABE2u
#define SITE_PHOTOB  0x63B7CFF6u

#define SITE_COUNT   5u

#define NR_WRITE     4u          /* __NR_write on ARM EABI */

typedef uint32_t GridRow[A7R3_LUT_STRENGTH_MAX][405];

/* One publish_grid bank is A7R3_LUT_STRENGTH_MAX * 1620 B.  ABI v1 shipped
 * 10 strength steps; ABI v2 widened the range to 1..20, so the strength slot
 * count must follow the ABI or strength 11..20 overwrites the other bank. */
_Static_assert(sizeof(GridRow) == A7R3_LUT_STRENGTH_MAX * 405u * 4u,
               "publish_grid strength slot count");

/* ------------------------------------------------------------------ */
/* external kernel symbols                                            */
/* ------------------------------------------------------------------ */
extern unsigned long kallsyms_lookup_name(const char *name);
extern int printk(const char *fmt, ...);
extern int stop_machine(int (*fn)(void *), void *data, const void *cpus);
extern void on_each_cpu(void (*func)(void *), void *info, int wait);

/* stubs (fl4_stubs.S) */
extern void fl4_entry_coord(void);
extern void fl4_entry_pgamma(void);
extern void fl4_entry_photoa(void);
extern void fl4_entry_photob(void);

/* hook bodies */
void fl4_coord_apply(uint32_t c, uint32_t b);
void fl4_grid_adapter(uint8_t *dest, const uint8_t *compact);
void fl4_gamma_preview(uint32_t *dest, const uint32_t *native);
void fl4_gamma_photo_a(uint32_t *dest, const uint32_t *native);
void fl4_gamma_photo_b(uint32_t *dest, const uint32_t *native);

/* ------------------------------------------------------------------ */
/* live state                                                         */
/* ------------------------------------------------------------------ */
static A7r3LookSlotPacket catalog[A7R3_LUT_MAX_DYN_LOOKS];
static uint32_t catalog_count;
static uint32_t catalog_digest;
static uint32_t staging_count;
static uint32_t staged_n;
static uint8_t staged_seen[A7R3_LUT_MAX_DYN_LOOKS];
static A7r3LookAdjust adjust = { 0, 0, 0, 0, 0, 10 };

/* One scaled 5x9x9 grid per published generation (double buffered, indexed by
 * the generation parity) so a hook still copying the previous generation is
 * never overwritten.  Recomputing 20x405 words per publish is negligible and
 * keeps the module small: no per-look x per-strength cache any more. */
static GridRow publish_grid[2] __attribute__((aligned(16)));
static uint32_t hot_staging;
static uint32_t hot_selection;
static uint32_t hot_prepared;
static A7r3LookAdjust hot_adjust;
static A7r3LookSlotPacket staged_catalog[A7R3_LUT_VISIBLE_LOOKS];

static volatile A7r3LiveSnapshot snapshots[2];
static volatile uint32_t generation;
static volatile uint32_t load_busy;

static volatile uint32_t hook_hits[A7R3_HOOK_COUNT];
static volatile uint32_t hook_calls[A7R3_HOOK_COUNT];
static volatile uint32_t applied_count[2];
static volatile uint32_t bypass_count[2];
static volatile uint32_t obs_preview_seg[9];
static volatile uint32_t obs_photo_seg[9];
static volatile uint32_t obs_preview_ok;
static volatile uint32_t obs_photo_ok;
/* 1 = Picture Profile (S-Log/HLG) detected: every pipeline passes through. */
static volatile uint32_t pp_active;

/* Relative-matrix (.zplook) support: remember the stock matrix of the last
 * frame so the multiply does not feed on its own output. */
static int16_t rel_stock[9];
static int16_t rel_post[9];
static volatile uint32_t rel_blk;
static volatile int rel_valid;

static int same9_u16(const uint16_t *a, const int16_t *b)
{
    int i;

    for (i = 0; i < 9; i++)
        if ((int16_t)a[i] != b[i])
            return 0;
    return 1;
}

static int known_segments(const uint32_t *segment)
{
    unsigned r, i;
    unsigned rows = (unsigned)(sizeof(FL4_KNOWN_SEGS) / sizeof(FL4_KNOWN_SEGS[0]));

    if (!segment)
        return 0;
    for (r = 0u; r < rows; r++) {
        int match = 1;
        for (i = 0u; i < 9u; i++) {
            if (segment[i] != FL4_KNOWN_SEGS[r][i]) {
                match = 0;
                break;
            }
        }
        if (match)
            return 1;
    }
    return 0;
}

/* kernel functions resolved through kallsyms */
static unsigned long (*fn_copy_from_user)(void *, const void *, unsigned long);
static long (*fn_probe_kernel_write)(void *, const void *, unsigned long);
static long (*fn_probe_kernel_read)(void *, const void *, unsigned long);
static int (*fn_capable)(int);
static uint32_t *syscall_table;
static uint32_t orig_write;

/* ------------------------------------------------------------------ */
/* small kernel helpers                                               */
/* ------------------------------------------------------------------ */
void *memcpy(void *dst, const void *src, size_t n)
{
    volatile uint8_t *d = (volatile uint8_t *)dst;
    const volatile uint8_t *s = (const volatile uint8_t *)src;
    size_t i;
    for (i = 0; i < n; i++)
        d[i] = s[i];
    return dst;
}

static void *kmem_zero(void *dst, unsigned long n)
{
    volatile uint8_t *d = (volatile uint8_t *)dst;
    unsigned long i;
    for (i = 0; i < n; i++)
        d[i] = 0;
    return dst;
}

static inline void dmb_ish(void)
{
    __asm__ volatile("dmb ish" ::: "memory");
}

static int bytes_equal(const unsigned char *a, const unsigned char *b, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

/* probe_kernel_write() faults safely instead of oopsing when the target page
 * is read-only, so a protected text/rodata page simply fails the gate. */
static int safe_write(void *dst, const void *src, unsigned int n)
{
    if (fn_probe_kernel_write)
        return (int)fn_probe_kernel_write(dst, src, (unsigned long)n);
    {
        volatile unsigned char *d = (volatile unsigned char *)dst;
        const unsigned char *s = (const unsigned char *)src;
        unsigned int i;
        for (i = 0; i < n; i++)
            d[i] = s[i];
    }
    return 0;
}

#ifdef FL4_DRYRUN
static int safe_read(void *dst, const void *src, unsigned int n)
{
    if (fn_probe_kernel_read)
        return (int)fn_probe_kernel_read(dst, src, (unsigned long)n);
    {
        volatile unsigned char *d = (volatile unsigned char *)dst;
        const unsigned char *s = (const unsigned char *)src;
        unsigned int i;
        for (i = 0; i < n; i++)
            d[i] = s[i];
    }
    return 0;
}
#endif

/* ------------------------------------------------------------------ */
/* snapshot (seqlock)                                                 */
/* ------------------------------------------------------------------ */
void fl4_read_snapshot(A7r3LiveSnapshot *snapshot)
{
    uint32_t observed;
    uint8_t *dest = (uint8_t *)snapshot;
    do {
        const volatile uint8_t *source;
        unsigned int i;
        observed = generation;
        dmb_ish();
        source = (const volatile uint8_t *)&snapshots[observed & 1u];
        for (i = 0; i < sizeof(*snapshot); i++)
            dest[i] = source[i];
        dmb_ish();
    } while (observed != generation);
}

static inline int scale_s7(int v, int s_q10)
{
    int mag = (v < 0) ? -v : v;
    int sc = (mag * s_q10 + 512) >> 10;
    int res = (v < 0) ? -sc : sc;
    if (res < -64)
        return -64;
    if (res > 63)
        return 63;
    return res;
}

static void scale_grid(uint32_t *dest, const uint32_t *src, int s_q10)
{
    int i;
    for (i = 0; i < 405; i++) {
        uint32_t w = src[i];
        int a = (int)((w >> 16) & 0x7Fu);
        int b = (int)((w >> 8) & 0x7Fu);
        int c = (int)(w & 0x7Fu);
        int as, bs, cs;
        if (a >= 64) a -= 128;
        if (b >= 64) b -= 128;
        if (c >= 64) c -= 128;
        as = scale_s7(a, s_q10);
        bs = scale_s7(b, s_q10);
        cs = scale_s7(c, s_q10);
        dest[i] = (((uint32_t)(as & 0x7Fu)) << 16) |
                  (((uint32_t)(bs & 0x7Fu)) << 8) |
                  ((uint32_t)(cs & 0x7Fu));
    }
}

static void build_color(volatile A7r3LiveSnapshot *out, const A7r3LookSlotPacket *look,
                        int blend, int mat_blend, int saturation)
{
    static const int16_t eye[9] = { 1024, 0, 0, 0, 1024, 0, 0, 0, 1024 };
    static const int weights[3] = { 306, 601, 117 };
    int matrix[9];
    int gain;
    unsigned int i, row, col, k;

    for (i = 0; i < 9u; i++) {
        int v = eye[i] + (((look->matrix[i] - eye[i]) * mat_blend + 512) >> 10);
        /* Keep extrapolated entries inside the box the loader validated, so a
         * relative look can never push the pipeline outside its range. */
        if (v < -4096)
            v = -4096;
        else if (v > 4096)
            v = 4096;
        matrix[i] = v;
    }
    gain = 1024 + saturation * 64;
    for (row = 0; row < 3u; row++) {
        for (col = 0; col < 3u; col++) {
            int acc = 0;
            for (k = 0; k < 3u; k++) {
                int mix = ((1024 - gain) * weights[k]) >> 10;
                if (row == k)
                    mix += gain;
                acc += mix * matrix[k * 3u + col];
            }
            out->matrix[row * 3u + col] = (int16_t)((acc + 512) >> 10);
        }
    }

    for (i = 0; i < 8u; i++) {
        int neutral = (i < 4u) ? 0 : 128;
        int value = neutral + (((look->coef[i] - neutral) * blend + 512) >> 10);
        if (i >= 4u)
            value = (value * (1024 + saturation * 48) + 512) >> 10;
        out->coef[i] = (int16_t)(value > 255 ? 255 : value);
    }
}

static void publish(uint32_t sel, uint32_t mask)
{
    uint32_t next = generation + 1u;
    volatile A7r3LiveSnapshot *out = &snapshots[next & 1u];
    const A7r3LookSlotPacket *look = sel ? &catalog[sel - 1u] : 0;
    unsigned int strength = adjust.strength10;
    int blend;
    int blend_soft;
    int mat_blend;
    int low = adjust.contrast - adjust.shadows;
    int high = adjust.contrast + adjust.highlights;
    unsigned int floor = (unsigned int)adjust.fade * 18u;
    uint32_t prev = 0u;
    unsigned int i;

    /* The strength index also reaches publish_grid[][strength - 1]; clamp a bad
     * packet here so no path can ever index outside the strength slots. */
    if (strength < 1u)
        strength = A7R3_LUT_STRENGTH_MAX / 2u;   /* 10 = 100% */
    else if (strength > A7R3_LUT_STRENGTH_MAX)
        strength = A7R3_LUT_STRENGTH_MAX;
    blend = (int)((strength * 52429u + 256u) >> 9);

    /* Above 100% the strength scales how far the look departs from stock.
     *   - relative (.zplook) matrix: the stored matrix is a delta that is
     *     multiplied by the stock matrix, so scaling it past 100% is exactly
     *     "the same grade, stronger" -- keep the full 1.0..2.0 range.
     *   - absolute (ZVLOOK01/.bin) matrix: the stored matrix *is* the target
     *     rendering, so 2M-I is no longer that look and can invert it (a
     *     monochrome look picks up a colour cast).  Hold those at the authored
     *     100% and let the grid delta + tone curve carry the extra strength.
     * The tone curve, the 8 coefficients and the 7-bit grid are deltas too, but
     * extrapolating them 2x lifts blacks and rails the grid, so the upper half
     * runs on a 3/8 knee: 200% -> 1.375x. */
    blend_soft = blend;
    mat_blend = blend;
    if (blend > 1024) {
        blend_soft = 1024 + ((blend - 1024) * 3) / 8;
        if (!look || !(look->flags & A7R3_LUT_SLOT_FLAG_MATRIX_MUL))
            mat_blend = 1024;
    }

    out->generation = next;
    out->sel = sel;
    out->mask = mask;
    out->tone_low = low;
    out->tone_high = high;
    out->fade_floor = floor;
    out->strength10 = strength;
    out->matrix_mul = (look && (look->flags & A7R3_LUT_SLOT_FLAG_MATRIX_MUL)) ? 1u : 0u;
    out->restore_grid = snapshots[generation & 1u].restore_grid;
    if (sel && (mask & 8u))
        out->restore_grid = next ? next : 1u;
    out->grid = FL4_ZERO_GRID_1620;

    if (look) {
        build_color(out, look, blend_soft, mat_blend, adjust.saturation);
        if (look->grid_enabled) {
            uint32_t *grid = publish_grid[next & 1u][strength - 1u];
            scale_grid(grid, look->grid1620, blend_soft);
            out->grid = grid;
        }
    }

    for (i = 0; i < 96u; i++) {
        int base = (int)FL4_STOCK_GAMMA[i];
        int target = look ? (int)look->gamma96[i] : base;
        int x = base + (((target - base) * blend_soft + 512) >> 10);
        uint32_t y = a7r3_lut_tone_ordinate(x, low, high, floor);
        if (y < prev)
            y = prev;
        out->gamma[i] = y;
        prev = y;
    }
    dmb_ish();
    generation = next;
}

/* ------------------------------------------------------------------ */
/* hook bodies                                                        */
/* ------------------------------------------------------------------ */

/* coord site: r0/r1 are (C, B); B+0x0C is the colour block, B+0/B+8 are
 * auxiliary pointers.  Offsets verified against the publish block that the
 * stub tails into (it uses B+0x0C, +8, +0x62, +0x63). */
void fl4_coord_apply(uint32_t c, uint32_t b)
{
    A7r3LiveSnapshot live;
    uint32_t mask, blk, aux, t;
    static const uint8_t tidx[9] = { 0, 3, 6, 1, 4, 7, 2, 5, 8 };
    int i;

    (void)c;
    if (!b)
        return;
    fl4_read_snapshot(&live);
    hook_calls[A7R3_HOOK_COORD]++;
    hook_hits[A7R3_HOOK_COORD] = live.generation;
    mask = live.mask;
    if (!live.sel || !mask)
        return;
    /* Picture Profile active: leave the native matrix/coef untouched. */
    if (pp_active)
        return;

    blk = *(volatile uint32_t *)(uintptr_t)(b + 0x0cu);
    if (!blk)
        return;

    if (mask & 1u) {
        volatile uint16_t *dst = (volatile uint16_t *)(uintptr_t)(blk + 0x50u);
        int16_t mat9[9];
        for (i = 0; i < 9; i++)
            mat9[i] = live.matrix[i];
        if (live.matrix_mul) {
            /* Relative matrix (.zplook): final = rel x stock. The stock matrix is
             * read back from the pipeline block; when the native code does not
             * rewrite it between frames the cached pre-write copy is used. */
            uint16_t cur[9];
            const int16_t *stock;
            int r, c, k;
            for (i = 0; i < 9; i++)
                cur[i] = dst[i];
            if (rel_valid && rel_blk == blk && same9_u16(cur, rel_post))
                stock = rel_stock;
            else {
                for (i = 0; i < 9; i++)
                    rel_stock[i] = (int16_t)cur[i];
                stock = rel_stock;
            }
            for (r = 0; r < 3; r++) {
                for (c = 0; c < 3; c++) {
                    int32_t sum = 0;
                    for (k = 0; k < 3; k++)
                        sum += (int32_t)live.matrix[r * 3 + k] * (int32_t)stock[k * 3 + c];
                    sum = (sum + 512) >> 10;
                    if (sum > 32767) sum = 32767;
                    else if (sum < -32768) sum = -32768;
                    mat9[r * 3 + c] = (int16_t)sum;
                }
            }
            for (i = 0; i < 9; i++)
                rel_post[i] = mat9[i];
            rel_blk = blk;
            rel_valid = 1;
            hook_hits[A7R3_HOOK_COORD] = live.generation;
        } else {
            rel_valid = 0;
        }
        for (i = 0; i < 9; i++)
            dst[i] = (uint16_t)mat9[i];
        aux = *(volatile uint32_t *)(uintptr_t)b;
        t = aux ? *(volatile uint32_t *)(uintptr_t)aux : 0u;
        if (t) {
            volatile uint16_t *dst2 = (volatile uint16_t *)(uintptr_t)(t + 0xaeu);
            for (i = 0; i < 9; i++)
                dst2[i] = (uint16_t)mat9[tidx[i]];
        }
    }

    if (mask & 2u) {
        volatile uint16_t *dst = (volatile uint16_t *)(uintptr_t)(blk + 0x36u);
        for (i = 0; i < 8; i++)
            dst[i] = (uint16_t)live.coef[i];
        aux = *(volatile uint32_t *)(uintptr_t)(b + 0x08u);
        if (aux) {
            volatile uint16_t *dst2 = (volatile uint16_t *)(uintptr_t)(aux + 0x6au);
            for (i = 0; i < 8; i++)
                dst2[i] = (uint16_t)live.coef[i];
        }
    }
}

/* grid site: the whole original function is
 *   push {r3,r4,r5,lr}; r4=r1; r5=r0; if (!r0) return;
 *   memcpy(r0, r1+0x99, 0x12);  dest[0x18] = src[0xB0];
 *   dest[0x14] = *(u32 *)(src+0xAC);
 */
void fl4_grid_adapter(uint8_t *dest, const uint8_t *compact)
{
    A7r3LiveSnapshot live;
    uint32_t native_ptr, pointer;
    uint8_t enabled;
    unsigned i;

    if (!dest || !compact)
        return;
    for (i = 0u; i < 18u; i++)
        dest[i] = compact[0x99u + i];

    fl4_read_snapshot(&live);
    hook_calls[A7R3_HOOK_GRID]++;
    hook_hits[A7R3_HOOK_GRID] = live.generation;
    native_ptr = (uint32_t)compact[0xac] |
                 ((uint32_t)compact[0xad] << 8) |
                 ((uint32_t)compact[0xae] << 16) |
                 ((uint32_t)compact[0xaf] << 24);
    pointer = native_ptr;
    enabled = compact[0xb0u];
    if (pp_active) {
        /* S-Log/HLG: keep the native 3D grid. */
    } else if (live.sel && (live.mask & 8u)) {
        pointer = (uint32_t)(uintptr_t)live.grid;
        enabled = 1u;
    } else if (live.restore_grid) {
        pointer = native_ptr ? native_ptr : (uint32_t)(uintptr_t)FL4_ZERO_GRID_1620;
        enabled = 1u;
    }
    *(volatile uint32_t *)(dest + 0x14u) = pointer;
    dest[0x18u] = enabled;
}

static void gamma_copy(uint32_t *dest, const uint32_t *native, int is_photo, int hook)
{
    A7r3LiveSnapshot live;
    const uint32_t *seg = native ? (native + 96) : 0;
    const uint32_t *src;
    unsigned i;
    int known = 1;

    if (!dest)
        return;
    if (seg) {
        volatile uint32_t *keep = is_photo ? obs_photo_seg : obs_preview_seg;
        for (i = 0u; i < 9u; i++)
            keep[i] = seg[i];
        if (is_photo)
            obs_photo_ok = 1u;
        else
            obs_preview_ok = 1u;
        /* Picture Profile (S-Log/HLG) uses a non-standard axis: bypass. */
        known = known_segments(seg);
        pp_active = known ? 0u : 1u;
        dmb_ish();
    }

    fl4_read_snapshot(&live);
    hook_calls[hook]++;
    hook_hits[hook] = live.generation;

    if (live.sel && (live.mask & 4u) && known) {
        src = live.gamma;
        applied_count[is_photo ? 1u : 0u]++;
    } else {
        src = native;
        bypass_count[is_photo ? 1u : 0u]++;
    }
    if (src) {
        for (i = 0u; i < 96u; i++)
            dest[i] = src[i];
    }
}

void fl4_gamma_preview(uint32_t *dest, const uint32_t *native)
{
    gamma_copy(dest, native, 0, A7R3_HOOK_PREVIEW_GAMMA);
}

void fl4_gamma_photo_a(uint32_t *dest, const uint32_t *native)
{
    gamma_copy(dest, native, 1, A7R3_HOOK_PHOTO_GAMMA_A);
}

void fl4_gamma_photo_b(uint32_t *dest, const uint32_t *native)
{
    gamma_copy(dest, native, 1, A7R3_HOOK_PHOTO_GAMMA_B);
}

/* ------------------------------------------------------------------ */
/* patch machinery                                                    */
/* ------------------------------------------------------------------ */
static const unsigned char orig_coord[12] = {
    0x47, 0xf5, 0x95, 0xfd, 0x28, 0x46, 0x21, 0x46, 0xbd, 0xe8, 0x70, 0x40
};
static const unsigned char orig_grid[12] = {
    0x38, 0xb5, 0x0c, 0x46, 0x05, 0x46, 0x50, 0xb1, 0x01, 0xf1, 0x99, 0x01
};
static const unsigned char orig_pgamma[14] = {
    0x21, 0x46, 0x4f, 0xf4, 0xc0, 0x72, 0xc7, 0xf8, 0x20, 0x04, 0x07, 0xf5, 0x1e, 0x70
};
static const unsigned char orig_photoa[12] = {
    0x04, 0xf5, 0xea, 0x50, 0x31, 0x46, 0x4f, 0xf4, 0xc0, 0x72, 0x3c, 0x30
};
static const unsigned char orig_photob[12] = {
    0x07, 0xf5, 0xea, 0x50, 0x21, 0x46, 0x4f, 0xf4, 0xc0, 0x72, 0x3c, 0x30
};

typedef struct {
    const char *name;
    uintptr_t address;
    const unsigned char *original;
    unsigned int length;
    uintptr_t entry;        /* module entry point (Thumb bit set) */
    int use_blx;
    unsigned char patch[14];
    int state;              /* 0 = pending, 1 = patched, -1 = gate failed */
} PatchSite;

static PatchSite sites[SITE_COUNT];

static void build_movwt_jump(unsigned char *out, uint32_t target, int use_blx)
{
    uint16_t lo = (uint16_t)target;
    uint16_t hi = (uint16_t)(target >> 16);
    unsigned imm4, i, imm3, imm8;
    uint16_t mw1, mw2, mt1, mt2, jmp, nop;

    imm4 = (lo >> 12) & 0xfu; i = (lo >> 11) & 1u; imm3 = (lo >> 8) & 7u; imm8 = lo & 0xffu;
    mw1 = (uint16_t)(0xf240u | (i << 10) | imm4);
    mw2 = (uint16_t)((imm3 << 12) | (12u << 8) | imm8);
    imm4 = (hi >> 12) & 0xfu; i = (hi >> 11) & 1u; imm3 = (hi >> 8) & 7u; imm8 = hi & 0xffu;
    mt1 = (uint16_t)(0xf2c0u | (i << 10) | imm4);
    mt2 = (uint16_t)((imm3 << 12) | (12u << 8) | imm8);
    jmp = use_blx ? 0x47e0u : 0x4760u;
    nop = 0xbf00u;

    out[0]  = (unsigned char)mw1; out[1]  = (unsigned char)(mw1 >> 8);
    out[2]  = (unsigned char)mw2; out[3]  = (unsigned char)(mw2 >> 8);
    out[4]  = (unsigned char)mt1; out[5]  = (unsigned char)(mt1 >> 8);
    out[6]  = (unsigned char)mt2; out[7]  = (unsigned char)(mt2 >> 8);
    out[8]  = (unsigned char)jmp; out[9]  = (unsigned char)(jmp >> 8);
    out[10] = (unsigned char)nop; out[11] = (unsigned char)(nop >> 8);
}

static void flush_line(unsigned long addr)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(addr) : "memory"); /* DCCMVAC */
}

static void clean_patch_dcache(void)
{
    unsigned int i;
    for (i = 0; i < SITE_COUNT; i++) {
        unsigned long a = (unsigned long)sites[i].address;
        flush_line(a);
        flush_line(a + sites[i].length - 1u);
    }
    __asm__ volatile("dsb" ::: "memory");
}

typedef struct {
    unsigned char *dst;
    const unsigned char *src;
    unsigned int n;
} CopyJob;

static int do_patch_all(void *arg)
{
    unsigned int i, n;
    (void)arg;

    /* 1. Gate every site: a mismatching site is skipped, never written. */
    n = 0;
    for (i = 0; i < SITE_COUNT; i++) {
        if (!sites[i].entry)
            continue;
        if (bytes_equal((const unsigned char *)sites[i].address,
                        sites[i].original, sites[i].length)) {
            sites[i].state = 0;
            n++;
        } else {
            sites[i].state = -1;
        }
    }

    /* 2. Build the jumptable patches from the module's own load addresses. */
    for (i = 0; i < SITE_COUNT; i++) {
        if (sites[i].state != 0)
            continue;
        build_movwt_jump(sites[i].patch, (uint32_t)sites[i].entry, sites[i].use_blx);
        if (sites[i].length > 12u) {
            sites[i].patch[12] = 0x00;   /* 16-bit Thumb NOP after the jump */
            sites[i].patch[13] = 0xbf;
        }
    }

    /* 3. Write and read-back-verify each site. */
    for (i = 0; i < SITE_COUNT; i++) {
        if (sites[i].state != 0)
            continue;
        if (safe_write((void *)sites[i].address, sites[i].patch, sites[i].length) != 0 ||
            !bytes_equal((const unsigned char *)sites[i].address,
                         sites[i].patch, sites[i].length)) {
            unsigned int j;
            /* roll back everything written in this pass */
            for (j = 0; j < SITE_COUNT; j++) {
                if (sites[j].state == 1) {
                    safe_write((void *)sites[j].address, sites[j].original,
                               sites[j].length);
                    sites[j].state = 0;
                }
            }
            return -5;
        }
        sites[i].state = 1;
    }
    clean_patch_dcache();
    return (int)n;
}

static void invalidate_instructions(void *arg)
{
    (void)arg;
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 0" :: "r"(0) : "memory"); /* ICIALLU */
    __asm__ volatile("dsb\n\tisb" ::: "memory");
}

/* If a later init step fails the kernel frees this module's memory, so every
 * patched av-cam site must be restored before init_module() returns an error. */
static int do_unpatch_all(void *arg)
{
    unsigned int i;
    (void)arg;
    for (i = 0; i < SITE_COUNT; i++) {
        if (sites[i].state != 1)
            continue;
        if (safe_write((void *)sites[i].address, sites[i].original,
                       sites[i].length) != 0)
            return -5;
        sites[i].state = 0;
    }
    clean_patch_dcache();
    return 0;
}

static void unpatch_all(void)
{
    stop_machine(do_unpatch_all, 0, 0);
    on_each_cpu(invalidate_instructions, 0, 1);
}

/* ------------------------------------------------------------------ */
/* write() hook                                                       */
/* ------------------------------------------------------------------ */
static int try_lock_writer(void)
{
    uint32_t old, failed;
    do {
        __asm__ volatile(
            "ldrex %0, [%2]\n"
            "cmp   %0, #0\n"
            "bne   1f\n"
            "strex %1, %3, [%2]\n"
            "b     2f\n"
            "1: clrex\n"
            "2:\n"
            : "=&r"(old), "=&r"(failed)
            : "r"(&load_busy), "r"(1u)
            : "cc", "memory");
        if (old)
            return 0;
    } while (failed);
    dmb_ish();
    return 1;
}

static long stage_look(const void *buf, unsigned long count)
{
    static A7r3LookSlotPacket packet;
    uint32_t slot;
    unsigned int i;

    if (!staging_count || hot_prepared || !buf || count != sizeof(packet))
        return -22;
    if ((uintptr_t)buf > (uintptr_t)-sizeof(packet) ||
        fn_copy_from_user(&packet, buf, sizeof(packet)))
        return -14;

    slot = packet.slot_idx;
    if (slot >= staging_count || packet.grid_enabled > 1u ||
        (packet.flags & ~(uint16_t)A7R3_LUT_SLOT_FLAG_MATRIX_MUL))
        return -22;
    for (i = 0; i < 9u; i++)
        if (packet.matrix[i] < -4096 || packet.matrix[i] > 4096)
            return -22;
    for (i = 0; i < 8u; i++)
        if (packet.coef[i] < (i < 4u ? -256 : 0) || packet.coef[i] > 255)
            return -22;
    for (i = 0; i < 96u; i++)
        if (packet.gamma96[i] > 1023u || (i && packet.gamma96[i] < packet.gamma96[i - 1u]))
            return -22;
    for (i = 0; i < 405u; i++)
        packet.grid1620[i] &= 0x007F7F7Fu;

    if (hot_staging)
        memcpy(&staged_catalog[slot], &packet, sizeof(packet));
    else
        memcpy(&catalog[slot], &packet, sizeof(packet));
    if (!staged_seen[slot]) {
        staged_seen[slot] = 1u;
        staged_n++;
    }
    return 0;
}

static void clear_staging(void)
{
    kmem_zero((void *)staged_seen, sizeof(staged_seen));
    staged_n = 0;
    staging_count = 0;
    hot_staging = 0;
    hot_prepared = 0;
}

static long hot_catalog_control(unsigned long command, uint32_t arg)
{
    unsigned int i;

    if (command > A7R3_LUT_CATALOG_HOT_BEGIN &&
        command <= A7R3_LUT_CATALOG_HOT_BEGIN + A7R3_LUT_VISIBLE_LOOKS) {
        if (staging_count)
            return -16;
        if (!catalog_count || catalog_digest != arg)
            return -22;
        if (generation == UINT32_MAX)
            return -75;
        staging_count = (uint32_t)(command - A7R3_LUT_CATALOG_HOT_BEGIN);
        hot_staging = 1u;
        return 0;
    }
    if (!hot_staging)
        return -22;
    if (command == A7R3_LUT_CATALOG_HOT_ABORT) {
        clear_staging();
        return 0;
    }
    if (command >= A7R3_LUT_CATALOG_HOT_SEL &&
        command <= A7R3_LUT_CATALOG_HOT_SEL + staging_count) {
        if (hot_prepared || staged_n != staging_count ||
            (arg >> 28) || !a7r3_lut_adjust_valid(a7r3_lut_unpack_adjust(arg)))
            return -22;
        hot_selection = (uint32_t)(command - A7R3_LUT_CATALOG_HOT_SEL);
        hot_adjust = a7r3_lut_unpack_adjust(arg);
        hot_prepared = 1u;
        return 0;
    }
    if (command != A7R3_LUT_CATALOG_HOT_COMMIT || !hot_prepared)
        return -22;
    for (i = 0; i < staging_count; i++)
        memcpy(&catalog[i], &staged_catalog[i], sizeof(catalog[i]));
    catalog_count = staging_count;
    catalog_digest = arg;
    adjust = hot_adjust;
    publish(hot_selection, snapshots[generation & 1u].mask);
    clear_staging();
    return 0;
}

static long catalog_control(unsigned long command, uint32_t digest)
{
    if (command > A7R3_LUT_CATALOG_HOT_BEGIN)
        return hot_catalog_control(command, digest);
    if (command == A7R3_LUT_CATALOG_MATCH)
        return (catalog_count && catalog_digest == digest) ? 0 : -22;
    /* Forced cold reload: drop whatever is loaded (and any staging in flight)
     * so the caller can upload a fresh catalog without knowing the old digest.
     * Selection is cleared so no hook can index past the now-empty catalog. */
    if (command == A7R3_LUT_CATALOG_RESET) {
        clear_staging();
        staging_count = 0;
        staged_n = 0;
        kmem_zero((void *)staged_seen, sizeof(staged_seen));
        catalog_count = 0;
        catalog_digest = 0;
        if (generation != UINT32_MAX)
            publish(0u, snapshots[generation & 1u].mask);
        return 0;
    }
    if (catalog_count)
        return -16;
    if (command == A7R3_LUT_CATALOG_ABORT) {
        staging_count = 0;
        staged_n = 0;
        kmem_zero((void *)staged_seen, sizeof(staged_seen));
        return 0;
    }
    if (command == A7R3_LUT_CATALOG_COMMIT) {
        if (!staging_count || staged_n != staging_count)
            return -22;
        catalog_count = staging_count;
        catalog_digest = digest;
        staging_count = 0;
        staged_n = 0;
        kmem_zero((void *)staged_seen, sizeof(staged_seen));
        return 0;
    }
    if (!command || command > A7R3_LUT_MAX_DYN_LOOKS)
        return -22;
    if (staging_count)
        return -16;
    staging_count = (uint32_t)command;
    staged_n = 0;
    kmem_zero((void *)staged_seen, sizeof(staged_seen));
    return 0;
}

/* ------------------------------------------------------------------ */
/* 14-bit BULB RAW (C1: runtime-gated 96-byte code patch)             */
/* ------------------------------------------------------------------ */
/* Verified against the A7R3A fw1.00 av-cam image: the 96 bytes at this
 * address are byte-identical to the A7R3 v3.10 block upstream patches. */
#define BULB14_VA      0x6391A56Eu
#define BULB14_LEN     96u

static const unsigned char bulb14_orig[BULB14_LEN] = {
    0x2a, 0xd0, 0x90, 0xf8, 0x78, 0x30, 0x13, 0xf0,
    0x40, 0x0f, 0x29, 0xd0, 0x24, 0xe0, 0x04, 0xf5,
    0xc6, 0x43, 0xd3, 0xf8, 0x90, 0x30, 0x1b, 0xbb,
    0xd4, 0xf8, 0xf4, 0x34, 0x4e, 0x2b, 0x0a, 0xd0,
    0x04, 0xdc, 0x0b, 0x2b, 0x05, 0xd0, 0x35, 0x2b,
    0x1a, 0xd1, 0x06, 0xe0, 0x4f, 0x2b, 0x17, 0xd1,
    0x05, 0xe0, 0x37, 0x23, 0x04, 0xe0, 0x50, 0x23,
    0x02, 0xe0, 0x38, 0x23, 0x00, 0xe0, 0x51, 0x23,
    0xc4, 0xf8, 0xf4, 0x34, 0xd4, 0xf8, 0xf4, 0x04,
    0xc7, 0xf7, 0xcb, 0xfe, 0x01, 0x23, 0xc4, 0xf8,
    0xac, 0x39, 0xc4, 0xf8, 0x6c, 0x07, 0x70, 0xbd,
    0x94, 0xf8, 0xf6, 0x37, 0x00, 0x2b, 0xd6, 0xd0,
};

static const unsigned char bulb14_patch[BULB14_LEN] = {
    0x05, 0xd0, 0x90, 0xf8, 0x78, 0x30, 0x13, 0xf0,
    0x40, 0x0f, 0x29, 0xd0, 0x00, 0xbf, 0x04, 0xf5,
    0xc6, 0x43, 0xd3, 0xf8, 0x90, 0x30, 0xfb, 0xb9,
    0xd4, 0xf8, 0xf4, 0x34, 0x4e, 0x2b, 0x0a, 0xd0,
    0x04, 0xdc, 0x0b, 0x2b, 0x05, 0xd0, 0x35, 0x2b,
    0x1a, 0xd1, 0x06, 0xe0, 0x4f, 0x2b, 0x17, 0xd1,
    0x05, 0xe0, 0x37, 0x23, 0x04, 0xe0, 0x50, 0x23,
    0x02, 0xe0, 0x38, 0x23, 0x00, 0xe0, 0x51, 0x23,
    0xc4, 0xf8, 0xf4, 0x34, 0xd4, 0xf8, 0xf4, 0x04,
    0xc7, 0xf7, 0xcb, 0xfe, 0x01, 0x23, 0xc4, 0xf8,
    0xac, 0x39, 0xc4, 0xf8, 0x6c, 0x07, 0x70, 0xbd,
    0xd4, 0xf8, 0xb8, 0x31, 0x00, 0x2b, 0xdb, 0xd0,
};

/* The six halfwords that differ between the two blocks. */
static const struct {
    unsigned short off;
    unsigned short on;
    unsigned short off_val;
} bulb14_words[6] = {
    {  0u, 0xd005u, 0xd02au },
    { 12u, 0xbf00u, 0xe024u },
    { 22u, 0xb9fbu, 0xbb1bu },
    { 88u, 0xf8d4u, 0xf894u },
    { 90u, 0x31b8u, 0x37f6u },
    { 94u, 0xd0dbu, 0xd0d6u },
};

static volatile int bulb14_state;    /* -1 unknown, 0 off, 1 on */
static volatile int bulb14_seen;     /* bit0: ORIG seen, bit1: PATCH seen */

static void bulb14_note_state(void)
{
    const unsigned char *live = (const unsigned char *)BULB14_VA;
    int seen = 0;

    if (bytes_equal(live, bulb14_orig, BULB14_LEN))
        seen |= 1;
    if (bytes_equal(live, bulb14_patch, BULB14_LEN))
        seen |= 2;
    bulb14_seen = seen;
    if (seen == 1)
        bulb14_state = 0;
    else if (seen == 2)
        bulb14_state = 1;
    else
        bulb14_state = -1;
}

static void bulb14_write_words(int on)
{
    unsigned int i;
    for (i = 0; i < 6u; i++) {
        unsigned short v = on ? bulb14_words[i].on : bulb14_words[i].off_val;
        safe_write((void *)(BULB14_VA + bulb14_words[i].off), &v, 2u);
    }
    flush_line(BULB14_VA);
    flush_line(BULB14_VA + BULB14_LEN - 1u);
    __asm__ volatile("dsb" ::: "memory");
}

struct bulb14_job { int on; };

static int do_bulb14_switch(void *arg)
{
    struct bulb14_job *job = (struct bulb14_job *)arg;
    const unsigned char *want = job->on ? bulb14_patch : bulb14_orig;

    if (bytes_equal((const unsigned char *)BULB14_VA, want, BULB14_LEN))
        return 0;
    /* Only ever move between the two known states. */
    if (!bytes_equal((const unsigned char *)BULB14_VA,
                     job->on ? bulb14_orig : bulb14_patch, BULB14_LEN))
        return -22;
    bulb14_write_words(job->on);
    if (!bytes_equal((const unsigned char *)BULB14_VA, want, BULB14_LEN))
        return -5;
    return 0;
}

static int bulb14_apply(int on)
{
    struct bulb14_job job;
    int rc;

    if ((BULB14_VA & 1u) != 0u)
        return -22;
    job.on = on ? 1 : 0;
    rc = stop_machine(do_bulb14_switch, &job, 0);
    if (rc == 0) {
        on_each_cpu(invalidate_instructions, 0, 1);
        bulb14_state = job.on;
        printk("a7r3_fl4: bulb14 %s\n", job.on ? "on" : "off");
    }
    return rc;
}

/* ------------------------------------------------------------------ */
/* BT -> STAPLE tracking AF (pure RAM)                                 */
/*                                                                     */
/* 站点表/地址换算与安全逻辑来自 C:\dsh workspace\staple：              */
/*   P0 离线校验 PASS，P1 只读探针真机逐字节一致，                      */
/*   P2/P3 实机启用：human=70 animal=1216，人⇄动物切换不崩，rmmod 可还原。 */
/* 宿主是固件自己的静态对象（guard/face/animal），不是我们分配的内存。  */
/* ------------------------------------------------------------------ */
long (*a7r3_staple_pw)(void *, const void *, unsigned long);

static unsigned char staple_feat_patch[A7R3_STAPLE_FEAT_LEN];
static volatile uint32_t staple_human_hits;
static volatile uint32_t staple_animal_hits;
static volatile int staple_state;      /* -1 unknown, 0 off, 1 on */

void fl4_staple_feat_c(uint32_t fc_top, uint32_t msg)
{
    a7r3_staple_bind_feature_c(fc_top, msg, &staple_human_hits, &staple_animal_hits);
}

/* 16 字节补丁跳到这里；恢复点 = 钩子口 + 0x10 | 1（Thumb）。 */
__attribute__((naked, noinline)) void fl4_staple_feat_entry(void)
{
    __asm__ volatile(
        "push {r0-r3, r12, lr}\n"
        "mov  r0, r5\n"
        "mov  r1, r4\n"
        "bl   fl4_staple_feat_c\n"
        "pop  {r0-r3, r12, lr}\n"
        "mov  r0, sp\n"
        "ldr  r12, =0x63b12b35\n"
        "bx   r12\n"
        ".ltorg\n"
    );
}

struct staple_job { int on; };

static int do_staple_switch(void *arg)
{
    struct staple_job *job = (struct staple_job *)arg;
    int cur = a7r3_staple_probe_all(staple_feat_patch);
    int want = job->on ? 1 : 0;

    if (cur < 0)
        return -22;
    if (cur == want)
        return 0;

    a7r3_staple_write_all_raw(staple_feat_patch, want);
    a7r3_staple_flush_caches();
    if (a7r3_staple_probe_all(staple_feat_patch) != want) {
        a7r3_staple_write_all_raw(staple_feat_patch, cur);
        a7r3_staple_flush_caches();
        return -5;
    }
    return 0;
}

/* 每次操作前刷新：钩子地址依赖模块加载地址，必须在运行时生成。
 * 与上游一致，这里**不**检查宿主对象是否已构造 —— guard 只在钩子里用于惰性构造。 */
static int staple_prepare(void)
{
    a7r3_staple_pw =
        (long (*)(void *, const void *, unsigned long))(uintptr_t)fn_probe_kernel_write;
    a7r3_staple_build_feat_patch(staple_feat_patch,
                                 (uint32_t)(uintptr_t)&fl4_staple_feat_entry);
    return 0;
}

static int staple_apply(int on)
{
    struct staple_job job;
    int rc;

    staple_prepare();
    job.on = on ? 1 : 0;
    rc = stop_machine(do_staple_switch, &job, 0);
    if (rc == 0) {
        on_each_cpu(invalidate_instructions, 0, 1);
        staple_state = job.on;
        printk("a7r3_fl4: staple %s (human=%u animal=%u)\n",
               job.on ? "on" : "off", staple_human_hits, staple_animal_hits);
    }
    return rc;
}

static long staple_control(unsigned long cmd)
{
    int st;

    if (cmd == A7R3_STAPLE_CMD_HITS)
        return (long)(staple_human_hits + staple_animal_hits);
    staple_prepare();
    st = a7r3_staple_probe_all(staple_feat_patch);
    if (st < 0)
        return -22;                       /* 运行镜像与站点表不符：拒绝 */
    staple_state = st;
    if (cmd == A7R3_STAPLE_CMD_QUERY)
        return (long)st;
    if (cmd == A7R3_STAPLE_CMD_ON)
        return (long)staple_apply(1);
    if (cmd == A7R3_STAPLE_CMD_OFF)
        return (long)staple_apply(0);
    return -22;
}

/* ------------------------------------------------------------------ */
/* Video enhancement (V1.80): encoder-entry site only                 */
/*                                                                     */
/* The A7R3 v3.10 design patches five 12-byte prologues in av-cam.     */
/* This build ships ONLY the encoder entry: it rewrites the param      */
/* block the encoder fills in (tar/nal/cpb rate words, level, GOP N/M) */
/* which is what "150M / 200M / 250M + short GOP" needs.               */
/*                                                                     */
/* Not shipped: the three DM (sensor-readout) sites for 1080p          */
/* oversampling, and the cfg site for H.265 - the latter needs         */
/* a7r3_hevc_mux, whose seven xavcIfo_* addresses are not exported by  */
/* this firmware's libmpr.  See docs/VIDEO-R3A.md.                     */
/* ------------------------------------------------------------------ */
#define VID_ENC_VA      0x639F04B8u   /* A7R3: 0x639E1A4C, +0xEA6C */
#define VID_ENC_LEN     12u

/* push {r4,r5,r6,r7,r8,lr} ; mov r5,r0 ; ldrb.w r3,[r0,#0x804] ; sub sp,#0x20
 * Byte-identical to the A7R3 block upstream patches (verified in av-cam.bin
 * at file offset 0x42A4B8). */
static const unsigned char vid_enc_orig[VID_ENC_LEN] = {
    0x2d, 0xe9, 0xf0, 0x41, 0x05, 0x46, 0x90, 0xf8, 0x04, 0x38, 0x88, 0xb0
};

/* Declared in fl4_stubs.S: replays the 12 replaced bytes and continues at
 * site+12, so the encoder's own epilogue returns into our C wrapper. */
extern int fl4_entry_videnc_body(void *enc_obj, void *start_param);

static volatile A7r3VideoConfig video_cfg;
static volatile uint32_t vid_hits;
static volatile uint32_t vid_applied;
static volatile int vid_state;          /* -1 unknown, 0 unpatched, 1 patched */
static unsigned char vid_enc_patch[VID_ENC_LEN];

static int video_probe_live(void)
{
    const unsigned char *live = (const unsigned char *)VID_ENC_VA;
    int seen = 0;

    if (bytes_equal(live, vid_enc_orig, VID_ENC_LEN))
        seen |= 1;
    if (bytes_equal(live, vid_enc_patch, VID_ENC_LEN))
        seen |= 2;
    if (seen == 1)
        return 0;
    if (seen == 2)
        return 1;
    return -1;                          /* neither known state: refuse */
}

struct vid_job { int on; };

static int do_video_switch(void *arg)
{
    struct vid_job *job = (struct vid_job *)arg;
    const unsigned char *want = job->on ? vid_enc_patch : vid_enc_orig;
    const unsigned char *other = job->on ? vid_enc_orig : vid_enc_patch;

    if (bytes_equal((const unsigned char *)VID_ENC_VA, want, VID_ENC_LEN))
        return 0;
    if (!bytes_equal((const unsigned char *)VID_ENC_VA, other, VID_ENC_LEN))
        return -22;                     /* only move between the two states */
    if (safe_write((void *)VID_ENC_VA, want, VID_ENC_LEN) != 0)
        return -5;
    flush_line(VID_ENC_VA);
    flush_line(VID_ENC_VA + VID_ENC_LEN - 1u);
    __asm__ volatile("dsb" ::: "memory");
    if (!bytes_equal((const unsigned char *)VID_ENC_VA, want, VID_ENC_LEN))
        return -5;
    return 0;
}

static int video_apply(int on)
{
    struct vid_job job;
    int rc;

    job.on = on ? 1 : 0;
    rc = stop_machine(do_video_switch, &job, 0);
    if (rc == 0) {
        on_each_cpu(invalidate_instructions, 0, 1);
        vid_state = job.on;
        printk("a7r3_fl4: video %s\n", job.on ? "hooked" : "unhooked");
    }
    return rc;
}

/* ---- called from the patched encoder entry ----------------------- */
int fl4_video_enc_entry(void *enc_obj, void *start_param)
{
    int ret = fl4_entry_videnc_body(enc_obj, start_param);
    uint8_t *sp = (uint8_t *)start_param;
    uint8_t *eo = (uint8_t *)enc_obj;
    uint32_t flags, mbps, gop_mode, stype;
    int modified = 0;

    if (!ret || !enc_obj || !start_param)
        return ret;

    stype = *(const volatile uint32_t *)(uintptr_t)(eo + 0x6F8u);
    vid_hits++;
    flags = video_cfg.flags;
    mbps = video_cfg.bitrate_mbps;
    gop_mode = video_cfg.gop_mode;

    /* stype 4 = XAVC S 4K; the param block layout below was confirmed by
     * disassembling this very function on the A7R3A image. */
    if ((flags & A7R3_VID_FLAG_ENABLED) && stype == 4u) {
        if (mbps > 0u) {
            uint32_t tar_bps, nal_bps, cpb_bits, tar_v1, nal_v1, cpb_v1;
            uint8_t cur_lvl, new_lvl;

            if (mbps < 60u)
                mbps = 60u;
            else if (mbps > 260u)
                mbps = 260u;

            tar_bps = (mbps - 3u) * 1000000u;
            tar_v1 = (tar_bps >> 6) - 1u;
            nal_bps = mbps * 1000000u;
            nal_v1 = (nal_bps >> 13) - 1u;
            cpb_bits = (mbps + 4u) * 1000000u;
            if (cpb_bits > 192000000u)
                cpb_bits = 192000000u;
            cpb_v1 = (cpb_bits >> 9) - 1u;

            *(volatile uint32_t *)(uintptr_t)(sp + 0xACu) = (tar_v1 << 8);
            *(volatile uint32_t *)(uintptr_t)(sp + 0xB0u) = (nal_v1 << 8) | 7u;
            *(volatile uint32_t *)(uintptr_t)(sp + 0xB4u) = (cpb_v1 << 8) | 5u;

            cur_lvl = *(const volatile uint8_t *)(uintptr_t)(sp + 0xA0u);
            new_lvl = cur_lvl;
            if (mbps > 240u && new_lvl < 52u)
                new_lvl = 52u;
            else if (mbps > 62u && new_lvl < 51u)
                new_lvl = 51u;
            *(volatile uint8_t *)(uintptr_t)(sp + 0xA0u) = new_lvl;
            modified = 1;
        }
        if (gop_mode == A7R3_VID_GOP_SHORT || gop_mode == A7R3_VID_GOP_ULTRA) {
            uint16_t orig_n = *(const volatile uint16_t *)(uintptr_t)(sp + 0x98u);
            uint16_t orig_m = *(const volatile uint16_t *)(uintptr_t)(sp + 0x9Au);

            if (orig_n >= 8u) {
                uint16_t new_n = (gop_mode == A7R3_VID_GOP_ULTRA)
                               ? 6u : (uint16_t)(orig_n >> 1);
                if (new_n < 6u)
                    new_n = 6u;
                *(volatile uint16_t *)(uintptr_t)(sp + 0x98u) = new_n;
                if (orig_m >= orig_n) {
                    *(volatile uint16_t *)(uintptr_t)(sp + 0x9Au) =
                        (orig_m == orig_n) ? new_n : (uint16_t)(new_n * 2u);
                }
                modified = 1;
            }
        }
        if (modified)
            vid_applied++;
    }
    return ret;
}

static long video_control(const void *buf, unsigned long count)
{
    A7r3VideoConfig cfg;
    int want_on;

    if (count == A7R3_VID_CMD_HITS)
        return (long)vid_hits;
    if (count == A7R3_VID_CMD_APPLIED)
        return (long)vid_applied;
    if (count == A7R3_VID_CMD_QUERY)
        return (long)((vid_state >= 0) ? vid_state : -22);
    if (count == A7R3_VID_CMD_UNHOOK) {
        video_cfg.flags = 0u;
        video_cfg.magic = A7R3_VID_MAGIC;
        dmb_ish();
        if (video_probe_live() < 0)
            return -22;
        return video_apply(0);
    }
    if (count != (unsigned long)sizeof(cfg) || !buf)
        return -22;
    {
        const uint8_t *src = (const uint8_t *)buf;
        unsigned int i;
        for (i = 0u; i < sizeof(cfg); i++)
            ((uint8_t *)&cfg)[i] = src[i];
    }
    if (cfg.magic != A7R3_VID_MAGIC)
        return -22;

    video_cfg.flags = cfg.flags;
    video_cfg.bitrate_mbps = cfg.bitrate_mbps;
    video_cfg.gop_mode = cfg.gop_mode;
    video_cfg.oversample = 0u;
    video_cfg.magic = A7R3_VID_MAGIC;
    dmb_ish();

    want_on = (cfg.flags & A7R3_VID_FLAG_ENABLED) ? 1 : 0;
    if (video_probe_live() < 0)
        return -22;                     /* running image differs: refuse */
    return video_apply(want_on);
}

static long control(unsigned int fd, const void *buf, unsigned long count)
{
    uint32_t sel = snapshots[generation & 1u].sel;
    uint32_t mask = snapshots[generation & 1u].mask;
    uint32_t packed = (uint32_t)(uintptr_t)buf;
    A7r3LookAdjust next = adjust;

    if (fd == A7R3_LUT_FD_LOAD || fd == A7R3_LUT_FD_CATALOG) {
        if (!fn_capable || !fn_capable(21)) /* CAP_SYS_ADMIN */
            return -1;
        return (fd == A7R3_LUT_FD_LOAD) ? stage_look(buf, count)
                                        : catalog_control(count, packed);
    }
    if (fd == A7R3_LUT_FD_VIDEO)
        return video_control(buf, count);
    if (fd == A7R3_LUT_FD_BULB14) {
        long rc;
        bulb14_note_state();
        if (count == A7R3_BULB14_CMD_QUERY)
            return (bulb14_state >= 0) ? (long)bulb14_state : -22;
        if (bulb14_state < 0)
            return -22;                       /* running image differs: refuse */
        if (count == A7R3_BULB14_CMD_ON)
            rc = bulb14_apply(1);
        else if (count == A7R3_BULB14_CMD_OFF)
            rc = bulb14_apply(0);
        else
            return -22;
        return rc;
    }
    if (fd == A7R3_LUT_FD_STAPLE)
        return staple_control(count);
    if (hot_staging && fd != A7R3_LUT_FD_STAT)
        return -16;

    switch (fd) {
    case A7R3_LUT_FD_ABI:
        return (long)A7R3_FL4_ABI_VERSION;
    case A7R3_LUT_FD_APPLY:
        if ((packed >> 29) || count > catalog_count)
            return -22;
        next = a7r3_lut_unpack_adjust(packed);
        sel = (uint32_t)count;
        break;
    case A7R3_LUT_FD_SEL:
        if (count > catalog_count)
            return -22;
        sel = (uint32_t)count;
        break;
    case A7R3_LUT_FD_ADJ:
        if ((count >> 16) ||
            (count & 255u) < 7u || (count & 255u) > 25u ||
            ((count >> 8) & 255u) < 7u || ((count >> 8) & 255u) > 25u)
            return -22;
        next.contrast = (int8_t)((int)(count & 255u) - 16);
        next.saturation = (int8_t)((int)((count >> 8) & 255u) - 16);
        break;
    case A7R3_LUT_FD_TONE:
        if ((count & 255u) < 7u || (count & 255u) > 25u ||
            ((count >> 8) & 255u) < 7u || ((count >> 8) & 255u) > 25u)
            return -22;
        next.highlights = (int8_t)((int)(count & 255u) - 16);
        next.shadows = (int8_t)((int)((count >> 8) & 255u) - 16);
        next.fade = (uint8_t)((count >> 16) & 255u);
        next.strength10 = (uint8_t)((count >> 24) & 255u);
        break;
    case A7R3_LUT_FD_MASK:
        if (count > 15u)
            return -22;
        mask = (uint32_t)count;
        break;
    case A7R3_LUT_FD_STAT:
        bulb14_note_state();
        printk("a7r3_fl4: gen=%u sel=%u mask=%x str=%u cat=%u en=%d%d%d%d%d app=%u,%u byp=%u,%u pp=%u bulb=%d staple=%d hits=%u,%u\n",
               generation, sel, mask, (unsigned int)adjust.strength10, catalog_count,
               sites[0].state == 1, sites[1].state == 1, sites[2].state == 1,
               sites[3].state == 1, sites[4].state == 1,
               applied_count[0], applied_count[1],
               bypass_count[0], bypass_count[1], pp_active, bulb14_state,
               staple_state, staple_human_hits, staple_animal_hits);
        printk("a7r3_fl4: calls=%u,%u,%u,%u,%u (coord,photoA,preview,grid,photoB) gen=%u,%u,%u,%u,%u\n",
               hook_calls[A7R3_HOOK_COORD], hook_calls[A7R3_HOOK_PHOTO_GAMMA_A],
               hook_calls[A7R3_HOOK_PREVIEW_GAMMA], hook_calls[A7R3_HOOK_GRID],
               hook_calls[A7R3_HOOK_PHOTO_GAMMA_B],
               hook_hits[A7R3_HOOK_COORD], hook_hits[A7R3_HOOK_PHOTO_GAMMA_A],
               hook_hits[A7R3_HOOK_PREVIEW_GAMMA], hook_hits[A7R3_HOOK_GRID],
               hook_hits[A7R3_HOOK_PHOTO_GAMMA_B]);
        if (obs_preview_ok)
            printk("a7r3_fl4: pseg=%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
                   obs_preview_seg[0], obs_preview_seg[1], obs_preview_seg[2],
                   obs_preview_seg[3], obs_preview_seg[4], obs_preview_seg[5],
                   obs_preview_seg[6], obs_preview_seg[7], obs_preview_seg[8]);
        if (obs_photo_ok)
            printk("a7r3_fl4: cseg=%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
                   obs_photo_seg[0], obs_photo_seg[1], obs_photo_seg[2],
                   obs_photo_seg[3], obs_photo_seg[4], obs_photo_seg[5],
                   obs_photo_seg[6], obs_photo_seg[7], obs_photo_seg[8]);
        return 0;
    default:
        return -22;
    }

    if (!a7r3_lut_adjust_valid(next))
        return -22;
    if (generation == UINT32_MAX)
        return -75;
    adjust = next;
    publish(sel, mask);
    return 0;
}

long fl4_write_hook(unsigned int fd, const void *buf, unsigned long count)
{
    long result;

    if (fd < A7R3_LUT_FD_SEL || (fd > A7R3_LUT_FD_STAPLE && fd != A7R3_LUT_FD_ABI))
        return ((long (*)(unsigned int, const void *, unsigned long))(uintptr_t)orig_write)(fd, buf, count);
    if (!try_lock_writer())
        return -16;
    result = control(fd, buf, count);
    dmb_ish();
    load_busy = 0u;
    return result;
}

/* ------------------------------------------------------------------ */
/* init                                                               */
/* ------------------------------------------------------------------ */
static void setup_sites(void)
{
    sites[0].name = "coord";
    sites[0].address = SITE_COORD;
    sites[0].original = orig_coord;
    sites[0].length = 12;
    sites[0].entry = (uintptr_t)&fl4_entry_coord;
    sites[0].use_blx = 1;

    sites[1].name = "grid";
    sites[1].address = SITE_GRID;
    sites[1].original = orig_grid;
    sites[1].length = 12;
    sites[1].entry = (uintptr_t)&fl4_grid_adapter;
    sites[1].use_blx = 0;

    sites[2].name = "pgamma";
    sites[2].address = SITE_PGAMMA;
    sites[2].original = orig_pgamma;
    sites[2].length = 14;
    sites[2].entry = (uintptr_t)&fl4_entry_pgamma;
    sites[2].use_blx = 0;

    sites[3].name = "photoa";
    sites[3].address = SITE_PHOTOA;
    sites[3].original = orig_photoa;
    sites[3].length = 12;
    sites[3].entry = (uintptr_t)&fl4_entry_photoa;
    sites[3].use_blx = 0;

    sites[4].name = "photob";
    sites[4].address = SITE_PHOTOB;
    sites[4].original = orig_photob;
    sites[4].length = 12;
    sites[4].entry = (uintptr_t)&fl4_entry_photob;
    sites[4].use_blx = 0;
}

int init_module(void)
{
    int ret;
    unsigned int i, ok = 0;

    fn_copy_from_user = (void *)kallsyms_lookup_name("arm_copy_from_user");
    if (!fn_copy_from_user)
        fn_copy_from_user = (void *)kallsyms_lookup_name("__copy_from_user");
    fn_probe_kernel_write = (void *)kallsyms_lookup_name("probe_kernel_write");
    fn_probe_kernel_read = (void *)kallsyms_lookup_name("probe_kernel_read");
    fn_capable    = (void *)kallsyms_lookup_name("capable");
    syscall_table = (uint32_t *)kallsyms_lookup_name("sys_call_table");
    if (!fn_capable || !fn_copy_from_user || !syscall_table || !syscall_table[NR_WRITE])
        return -38;

    kmem_zero((void *)catalog, sizeof(catalog));
    kmem_zero((void *)&snapshots[0], sizeof(snapshots));
    snapshots[0].grid = FL4_ZERO_GRID_1620;
    snapshots[1].grid = FL4_ZERO_GRID_1620;
    publish(0u, 15u);

    setup_sites();

    /* Video: build the jump patch up front so a later SET only has to swap
     * bytes.  vid_state reflects what the running image looks like now. */
    build_movwt_jump(vid_enc_patch, (uint32_t)(uintptr_t)&fl4_video_enc_entry, 0);
    vid_state = video_probe_live();
    vid_hits = 0u;
    vid_applied = 0u;
    video_cfg.magic = A7R3_VID_MAGIC;
    video_cfg.flags = 0u;
    dmb_ish();

#ifdef FL4_DRYRUN
    /* Read-only probe build: report what the *running* av-cam looks like and
     * unload again without writing a single byte. */
    {
        unsigned int matched = 0;
        for (i = 0; i < SITE_COUNT; i++) {
            unsigned char cur[14];
            int good;
            if (safe_read(cur, (const void *)sites[i].address, sites[i].length) != 0 ||
                !bytes_equal(cur, sites[i].original, sites[i].length))
                good = 0;
            else
                good = 1;
            printk("a7r3_fl4: probe %s @%08x %s\n", sites[i].name,
                   (unsigned int)sites[i].address, good ? "MATCH" : "MISMATCH");
            if (good)
                matched++;
        }
        printk("a7r3_fl4: probe done %u/%u matched, nothing written (dry run)\n",
               matched, SITE_COUNT);
        return -22;   /* unload cleanly, no state left behind */
    }
#endif

    ret = stop_machine(do_patch_all, 0, 0);
    on_each_cpu(invalidate_instructions, 0, 1);
    if (ret < 0) {
        printk("a7r3_fl4: patch write/verify failed: %d (rolled back)\n", ret);
        return ret;
    }
    for (i = 0; i < SITE_COUNT; i++) {
        if (sites[i].state == 1) {
            ok++;
            printk("a7r3_fl4: site %s @%08x patched -> %08x\n",
                   sites[i].name, (unsigned int)sites[i].address,
                   (unsigned int)sites[i].entry);
        } else {
            printk("a7r3_fl4: site %s @%08x gate FAILED (not patched)\n",
                   sites[i].name, (unsigned int)sites[i].address);
        }
    }
    if (!ok) {
        printk("a7r3_fl4: no hook matched this av-cam build; refusing to install\n");
        return -22;
    }

    orig_write = syscall_table[NR_WRITE];
    {
        uint32_t hook = (uint32_t)(uintptr_t)&fl4_write_hook;
        dmb_ish();
        if (safe_write(&syscall_table[NR_WRITE], &hook, 4) != 0 ||
            syscall_table[NR_WRITE] != hook) {
            printk("a7r3_fl4: sys_call_table[%u] is not writable (was %08x); "
                   "restoring the av-cam sites\n", (unsigned)NR_WRITE, orig_write);
            unpatch_all();
            return -5;
        }
        flush_line((unsigned long)(uintptr_t)&syscall_table[NR_WRITE]);
        dmb_ish();
    }
    printk("a7r3_fl4: installed %u/%u hooks, write hook via %s (orig_write=%08x)\n",
           ok, SITE_COUNT,
           fn_probe_kernel_write ? "probe_kernel_write" : "direct store", orig_write);
    return 0;
}
