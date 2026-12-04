/* Stage 2: Pure-RAM 4-pipeline Custom LUT kernel module for Sony A7R3 v3.10. */
#include <stdint.h>
#include "a7r3_fl4_abi.h"
#include "a7r3_fl4_data.h"

/* Verified A7R3 v3.10 av-cam.bin (base 0x635c6000) hook addresses */
#define COORD_VA      0x63d7dd12u
#define GRID_VA       0x63d80826u
#define PGAMMA_VA     0x63da8dccu
#define GAMMA_SITE_VA 0x63db22d8u
#define GAMMA_CAVE_VA 0x63db7984u

#define NR_WRITE      4u
#define FD_SEL        A7R3_LUT_FD_SEL
#define FD_MASK       A7R3_LUT_FD_MASK
#define FD_STAT       A7R3_LUT_FD_STAT
#define FD_ADJ        A7R3_LUT_FD_ADJ
#define FD_TONE       A7R3_LUT_FD_TONE

#define MAX_HOT_GRID_BANKS 8u
typedef uint32_t GridRow[10][405];

static A7r3LookSlotPacket catalog[A7R3_LUT_MAX_DYN_LOOKS];
static uint32_t catalog_count, catalog_digest, staging_count, staging_slots;
static A7r3LookAdjust adjust = { 0, 0, 0, 0, 0, 10 };

static GridRow boot_grids[A7R3_LUT_MAX_DYN_LOOKS] __attribute__((aligned(16)));
static GridRow *scaled_grids = boot_grids;
static GridRow *staged_grids;
static uint32_t hot_grid_banks, hot_staging, hot_selection, hot_prepared;
static A7r3LookAdjust hot_adjust;
static A7r3LookSlotPacket staged_catalog[A7R3_LUT_VISIBLE_LOOKS];
static uint16_t grid_ready[A7R3_LUT_MAX_DYN_LOOKS];

static volatile A7r3LiveSnapshot snapshots[2];
static volatile uint32_t generation;
static volatile uint32_t load_busy;
volatile uint32_t a7r3_last_sampled[A7R3_HOOK_COUNT];
volatile uint32_t a7r3_obs_preview_seg[9];
volatile uint32_t a7r3_obs_photo_seg[9];
volatile uint32_t a7r3_obs_preview_ok;
volatile uint32_t a7r3_obs_photo_ok;
volatile uint32_t a7r3_pp_active;
volatile uint32_t a7r3_gamma_applied[2];
volatile uint32_t a7r3_gamma_bypassed[2];
volatile uint32_t a7r3_obs_preview_native[96];
volatile uint32_t a7r3_obs_preview_nat_ok;

static void *(*fn_vmalloc)(unsigned long);
static void (*fn_vfree)(const void *);
static unsigned long (*fn_copy_from_user)(void *, const void *, unsigned long);
static int (*fn_capable)(int);

extern unsigned long kallsyms_lookup_name(const char *name);
extern int printk(const char *fmt, ...);
extern int stop_machine(int (*fn)(void *), void *data, const void *cpus);
extern void on_each_cpu(void (*func)(void *), void *info, int wait);

extern void stub_entry(void);
extern void photo_gamma_entry(void);
extern void preview_gamma_entry(void);
extern void grid_adapter_entry(uint8_t *dest, const uint8_t *compact);

static uint32_t *syscall_table;
static uint32_t orig_write;

static void k_copy(void *dst, const void *src, unsigned long n)
{
    volatile uint8_t *d = (volatile uint8_t *)dst;
    const volatile uint8_t *s = (const volatile uint8_t *)src;
    unsigned long i;
    for (i = 0; i < n; i++)
        d[i] = s[i];
}

void *memcpy(void *dst, const void *src, size_t n)
{
    k_copy(dst, src, (unsigned long)n);
    return dst;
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

static inline void data_barrier(void)
{
    __asm__ volatile(".inst 0xf57ff05b" ::: "memory"); /* dmb ish */
}

static int try_lock_writer(void)
{
    uint32_t old, failed;
    do {
        __asm__ volatile(
            ".arch armv7-a\n"
            "ldrex %0, [%2]\n"
            "cmp %0, #0\n"
            "bne 1f\n"
            "strex %1, %3, [%2]\n"
            "b 2f\n"
            "1: clrex\n"
            "2:\n"
            ".arch armv5te\n"
            : "=&r"(old), "=&r"(failed)
            : "r"(&load_busy), "r"(1u)
            : "cc", "memory");
        if (old)
            return 0;
    } while (failed);
    data_barrier();
    return 1;
}

void a7r3_read_snapshot(A7r3LiveSnapshot *snapshot)
{
    uint32_t observed;
    uint8_t *dest = (uint8_t *)snapshot;
    do {
        const volatile uint8_t *source;
        unsigned int i;
        observed = generation;
        data_barrier();
        source = (const volatile uint8_t *)&snapshots[observed & 1u];
        for (i = 0; i < sizeof(*snapshot); i++)
            dest[i] = source[i];
        data_barrier();
    } while (observed != generation);
}

static void build_color(volatile A7r3LiveSnapshot *out, const A7r3LookSlotPacket *look,
                        int blend, int saturation)
{
    static const int16_t eye[9] = { 1024, 0, 0, 0, 1024, 0, 0, 0, 1024 };
    static const int weights[3] = { 306, 601, 117 };
    int matrix[9];
    int gain;
    unsigned int i, row, col, k;

    for (i = 0; i < 9u; i++)
        matrix[i] = eye[i] + (((look->matrix[i] - eye[i]) * blend + 512) >> 10);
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
    int blend = (int)((strength * 52429u + 256u) >> 9);
    int low = adjust.contrast - adjust.shadows;
    int high = adjust.contrast + adjust.highlights;
    unsigned int floor = (unsigned int)adjust.fade * 18u;
    uint32_t prev = 0u;
    unsigned int i;

    out->generation = next;
    out->sel = sel;
    out->mask = mask;
    out->tone_low = low;
    out->tone_high = high;
    out->fade_floor = floor;
    out->strength10 = strength;
    out->restore_grid = snapshots[generation & 1u].restore_grid;
    if (sel && (mask & 8u))
        out->restore_grid = next ? next : 1u;
    out->grid = A7R3_ZERO_GRID_1620;

    if (look) {
        build_color(out, look, blend, adjust.saturation);
        if (look->grid_enabled) {
            uint32_t *grid = scaled_grids[sel - 1u][strength - 1u];
            uint16_t bit = (uint16_t)(1u << (strength - 1u));
            if (!(grid_ready[sel - 1u] & bit)) {
                scale_grid(grid, look->grid1620, blend);
                grid_ready[sel - 1u] |= bit;
            }
            out->grid = grid;
        }
    }

    for (i = 0; i < 96u; i++) {
        int base = (int)A7R3_STOCK_GAMMA[i];
        int target = look ? (int)look->gamma96[i] : base;
        int x = base + (((target - base) * blend + 512) >> 10);
        uint32_t y = a7r3_lut_tone_ordinate(x, low, high, floor);
        if (y < prev)
            y = prev;
        out->gamma[i] = y;
        prev = y;
    }
    data_barrier();
    generation = next;
}

static long stage_look(const void *buf, unsigned long count)
{
    static A7r3LookSlotPacket packet;
    uint32_t slot;
    unsigned int i;

    if (!staging_count || hot_prepared || !buf || count != sizeof(packet))
        return -22;
    if ((uintptr_t)buf > UINTPTR_MAX - sizeof(packet) ||
        fn_copy_from_user(&packet, buf, sizeof(packet)))
        return -14;

    slot = packet.slot_idx;
    if (slot >= staging_count || packet.grid_enabled > 1u || packet.pad0)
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
        k_copy(&staged_catalog[slot], &packet, sizeof(packet));
    else
        k_copy(&catalog[slot], &packet, sizeof(packet));
    staging_slots |= (1u << slot);
    return 0;
}

static void clear_staging(void)
{
    if (staged_grids)
        fn_vfree(staged_grids);
    staged_grids = 0;
    staging_count = 0;
    staging_slots = 0;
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
        if (hot_prepared || staging_slots != (1u << staging_count) - 1u ||
            (arg >> 28) || !a7r3_lut_adjust_valid(a7r3_lut_unpack_adjust(arg)))
            return -22;
        for (i = 0; i < staging_count; i++) {
            if (!staged_catalog[i].grid_enabled)
                continue;
            if (hot_grid_banks >= MAX_HOT_GRID_BANKS || !fn_vmalloc || !fn_vfree)
                return -28;
            staged_grids = fn_vmalloc(staging_count * sizeof(GridRow));
            if (!staged_grids)
                return -12;
            break;
        }
        hot_selection = (uint32_t)(command - A7R3_LUT_CATALOG_HOT_SEL);
        hot_adjust = a7r3_lut_unpack_adjust(arg);
        hot_prepared = 1u;
        return 0;
    }
    if (command != A7R3_LUT_CATALOG_HOT_COMMIT || !hot_prepared)
        return -22;
    for (i = 0; i < staging_count; i++) {
        k_copy(&catalog[i], &staged_catalog[i], sizeof(catalog[i]));
        grid_ready[i] = 0u;
    }
    if (staged_grids) {
        scaled_grids = staged_grids;
        hot_grid_banks++;
    } else {
        scaled_grids = boot_grids;
    }
    staged_grids = 0;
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
    if (catalog_count)
        return -16;
    if (command == A7R3_LUT_CATALOG_ABORT) {
        staging_count = 0;
        staging_slots = 0;
        return 0;
    }
    if (command == A7R3_LUT_CATALOG_COMMIT) {
        if (!staging_count || staging_slots != (1u << staging_count) - 1u)
            return -22;
        catalog_count = staging_count;
        catalog_digest = digest;
        staging_count = 0;
        staging_slots = 0;
        return 0;
    }
    if (!command || command > A7R3_LUT_MAX_DYN_LOOKS)
        return -22;
    if (staging_count)
        return -16;
    staging_count = (uint32_t)command;
    staging_slots = 0;
    return 0;
}

static long control(unsigned int fd, const void *buf, unsigned long count)
{
    uint32_t sel = snapshots[generation & 1u].sel;
    uint32_t mask = snapshots[generation & 1u].mask;
    uint32_t packed = (uint32_t)(uintptr_t)buf;
    A7r3LookAdjust next = adjust;

    if (fd == A7R3_LUT_FD_LOAD || fd == A7R3_LUT_FD_CATALOG) {
        if (!fn_capable(21)) /* CAP_SYS_ADMIN */
            return -1;
        return (fd == A7R3_LUT_FD_LOAD) ? stage_look(buf, count)
                                        : catalog_control(count, packed);
    }
    if (hot_staging && fd != FD_STAT)
        return -16;

    switch (fd) {
    case A7R3_LUT_FD_APPLY:
        if ((packed >> 28) || count > catalog_count)
            return -22;
        next = a7r3_lut_unpack_adjust(packed);
        sel = (uint32_t)count;
        break;
    case FD_SEL:
        if (count > catalog_count)
            return -22;
        sel = (uint32_t)count;
        break;
    case FD_ADJ:
        if ((count >> 16) ||
            (count & 255u) < 7u || (count & 255u) > 25u ||
            ((count >> 8) & 255u) < 7u || ((count >> 8) & 255u) > 25u)
            return -22;
        next.contrast = (int8_t)((int)(count & 255u) - 16);
        next.saturation = (int8_t)((int)((count >> 8) & 255u) - 16);
        break;
    case FD_TONE:
        if ((count & 255u) < 7u || (count & 255u) > 25u ||
            ((count >> 8) & 255u) < 7u || ((count >> 8) & 255u) > 25u)
            return -22;
        next.highlights = (int8_t)((int)(count & 255u) - 16);
        next.shadows = (int8_t)((int)((count >> 8) & 255u) - 16);
        next.fade = (uint8_t)((count >> 16) & 255u);
        next.strength10 = (uint8_t)((count >> 24) & 255u);
        break;
    case FD_MASK:
        if (count > 15u)
            return -22;
        mask = (uint32_t)count;
        break;
    case FD_STAT:
        printk("a7r3_fl4: gen=%u sel=%u mask=%x str=%u cat=%u hooks=%u,%u,%u,%u pp=%u gappl=%u,%u gbyp=%u,%u\n",
               generation, sel, mask, (unsigned int)adjust.strength10, catalog_count,
               a7r3_last_sampled[A7R3_HOOK_COORD],
               a7r3_last_sampled[A7R3_HOOK_PHOTO_GAMMA],
               a7r3_last_sampled[A7R3_HOOK_PREVIEW_GAMMA],
               a7r3_last_sampled[A7R3_HOOK_GRID],
               a7r3_pp_active,
               a7r3_gamma_applied[0], a7r3_gamma_applied[1],
               a7r3_gamma_bypassed[0], a7r3_gamma_bypassed[1]);
        if (a7r3_obs_preview_ok) {
            printk("a7r3_fl4: pseg=%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
                   a7r3_obs_preview_seg[0], a7r3_obs_preview_seg[1], a7r3_obs_preview_seg[2],
                   a7r3_obs_preview_seg[3], a7r3_obs_preview_seg[4], a7r3_obs_preview_seg[5],
                   a7r3_obs_preview_seg[6], a7r3_obs_preview_seg[7], a7r3_obs_preview_seg[8]);
        }
        if (a7r3_obs_photo_ok) {
            printk("a7r3_fl4: cseg=%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
                   a7r3_obs_photo_seg[0], a7r3_obs_photo_seg[1], a7r3_obs_photo_seg[2],
                   a7r3_obs_photo_seg[3], a7r3_obs_photo_seg[4], a7r3_obs_photo_seg[5],
                   a7r3_obs_photo_seg[6], a7r3_obs_photo_seg[7], a7r3_obs_photo_seg[8]);
        }
        if (a7r3_obs_preview_nat_ok) {
            printk("a7r3_fl4: pnat=0:%u,31:%u,47:%u,63:%u,71:%u,75:%u,79:%u,80:%u,87:%u,95:%u\n",
                   a7r3_obs_preview_native[0], a7r3_obs_preview_native[31],
                   a7r3_obs_preview_native[47], a7r3_obs_preview_native[63],
                   a7r3_obs_preview_native[71], a7r3_obs_preview_native[75],
                   a7r3_obs_preview_native[79], a7r3_obs_preview_native[80],
                   a7r3_obs_preview_native[87], a7r3_obs_preview_native[95]);
        }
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

long a7r3_write_hook(unsigned int fd, const void *buf, unsigned long count)
{
    long result;

    if (fd < FD_SEL || fd > A7R3_LUT_FD_CATALOG)
        return ((long (*)(unsigned int, const void *, unsigned long))(uintptr_t)orig_write)(fd, buf, count);
    if (!try_lock_writer())
        return -16;
    result = control(fd, buf, count);
    data_barrier();
    load_busy = 0u;
    return result;
}

/* Exact verified A7R3 v3.10 av-cam.bin original instruction bytes */
static const unsigned char coord_orig[12] = {
    0x4a, 0xf5, 0x51, 0xfd, 0x28, 0x46, 0x21, 0x46, 0xbd, 0xe8, 0x70, 0x40
};
static const unsigned char grid_orig[12] = {
    0x38, 0xb5, 0x0c, 0x46, 0x05, 0x46, 0x50, 0xb1, 0x01, 0xf1, 0x99, 0x01
};
static const unsigned char cave_orig[12] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};
static const unsigned char pgamma_orig[14] = {
    0x21, 0x46, 0x4f, 0xf4, 0xc0, 0x72, 0xc7, 0xf8, 0x20, 0x04, 0x07, 0xf5, 0x1e, 0x70
};
static const uint32_t gamma_site_orig  = 0xb9f8f61du; /* 1d f6 f8 b9 = b.w 0x6096cc */
static const uint32_t gamma_site_patch = 0xbb54f005u; /* 05 f0 54 bb = b.w 0x63db7984 */

static unsigned char coord_patch[12];
static unsigned char grid_patch[12];
static unsigned char cave_patch[12];
static unsigned char pgamma_patch[14];

static int bytes_equal(const unsigned char *a, const unsigned char *b, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static void build_movwt_jump(unsigned char out[12], uint32_t target, int use_blx)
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

static void build_all_patches(void)
{
    uint32_t pe = (uint32_t)(uintptr_t)&photo_gamma_entry;
    build_movwt_jump(coord_patch,  (uint32_t)(uintptr_t)&stub_entry, 1);
    build_movwt_jump(grid_patch,   (uint32_t)(uintptr_t)&grid_adapter_entry, 0);
    build_movwt_jump(pgamma_patch, (uint32_t)(uintptr_t)&preview_gamma_entry, 0);
    pgamma_patch[12] = 0x00;
    pgamma_patch[13] = 0xbf;
    /* cave at GAMMA_CAVE_VA: ldr.w r12, [pc, #4]; bx r12; nop; .word photo_gamma_entry */
    cave_patch[0]  = 0xdf; cave_patch[1]  = 0xf8; cave_patch[2]  = 0x04; cave_patch[3]  = 0xc0;
    cave_patch[4]  = 0x60; cave_patch[5]  = 0x47; cave_patch[6]  = 0x00; cave_patch[7]  = 0xbf;
    cave_patch[8]  = (unsigned char)(pe);
    cave_patch[9]  = (unsigned char)(pe >> 8);
    cave_patch[10] = (unsigned char)(pe >> 16);
    cave_patch[11] = (unsigned char)(pe >> 24);
}

typedef struct {
    uintptr_t address;
    const unsigned char *original;
    const unsigned char *patch;
    unsigned int length;
} PatchSite;

static void flush_line(unsigned long addr)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(addr) : "memory");
}

static void flush_patch_data(void)
{
    flush_line(COORD_VA);
    flush_line(COORD_VA + 11u);
    flush_line(GRID_VA);
    flush_line(GRID_VA + 11u);
    flush_line(GAMMA_CAVE_VA);
    flush_line(GAMMA_CAVE_VA + 11u);
    flush_line(GAMMA_SITE_VA);
    flush_line(PGAMMA_VA);
    flush_line(PGAMMA_VA + 13u);
    __asm__ volatile(".inst 0xf57ff04f" ::: "memory");
    __asm__ volatile("mcr p15, 0, %0, c7, c1, 0" :: "r"(0) : "memory");
    __asm__ volatile(".inst 0xf57ff04f\n\t.inst 0xf57ff06f" ::: "memory");
}

static void write_site(const PatchSite *site, const unsigned char *data)
{
    volatile unsigned char *dest = (volatile unsigned char *)site->address;
    unsigned int i;
    if (site->address == GAMMA_SITE_VA) {
        *(volatile uint32_t *)dest = *(const uint32_t *)data;
        return;
    }
    for (i = 0; i < site->length; i++)
        dest[i] = data[i];
}

static int do_patch_all(void *arg)
{
    static const PatchSite sites[5] = {
        { GAMMA_CAVE_VA, cave_orig, cave_patch, (unsigned int)sizeof(cave_orig) },
        { COORD_VA,      coord_orig, coord_patch, (unsigned int)sizeof(coord_orig) },
        { GRID_VA,       grid_orig, grid_patch, (unsigned int)sizeof(grid_orig) },
        { PGAMMA_VA,     pgamma_orig, pgamma_patch, (unsigned int)sizeof(pgamma_orig) },
        { GAMMA_SITE_VA, (const unsigned char *)&gamma_site_orig,
          (const unsigned char *)&gamma_site_patch, (unsigned int)sizeof(gamma_site_orig) },
    };
    const unsigned int count = 5u;
    unsigned int i, j;

    (void)arg;
    for (i = 0; i < count; i++) {
        if (!bytes_equal((const unsigned char *)sites[i].address, sites[i].original, sites[i].length))
            return -22;
    }

    for (i = 0; i < count; i++) {
        write_site(&sites[i], sites[i].patch);
        if (bytes_equal((const unsigned char *)sites[i].address, sites[i].patch, sites[i].length))
            continue;
        do {
            write_site(&sites[i], sites[i].original);
        } while (i-- != 0u);
        flush_patch_data();
        for (j = 0; j < count; j++) {
            if (!bytes_equal((const unsigned char *)sites[j].address, sites[j].original, sites[j].length))
                return 1;
        }
        return -5;
    }
    flush_patch_data();
    return 0;
}

static void invalidate_instructions(void *arg)
{
    (void)arg;
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 0" :: "r"(0) : "memory");
    __asm__ volatile(".inst 0xf57ff04f\n\t.inst 0xf57ff06f" ::: "memory");
}

int init_module(void)
{
    int ret;

    fn_copy_from_user = (void *)kallsyms_lookup_name("arm_copy_from_user");
    if (!fn_copy_from_user)
        fn_copy_from_user = (void *)kallsyms_lookup_name("__copy_from_user");
    fn_capable    = (void *)kallsyms_lookup_name("capable");
    fn_vmalloc    = (void *)kallsyms_lookup_name("vmalloc");
    fn_vfree      = (void *)kallsyms_lookup_name("vfree");
    syscall_table = (uint32_t *)kallsyms_lookup_name("sys_call_table");
    if (!fn_capable || !fn_copy_from_user || !syscall_table || !syscall_table[NR_WRITE])
        return -38;

    orig_write = syscall_table[NR_WRITE];
    publish(0u, 15u);
    build_all_patches();
    ret = stop_machine(do_patch_all, 0, 0);
    on_each_cpu(invalidate_instructions, 0, 1);
    if (ret) {
        printk("a7r3_fl4: patch or rollback failed: %d\n", ret);
        return (ret < 0) ? ret : 0;
    }

    data_barrier();
    syscall_table[NR_WRITE] = (uint32_t)(uintptr_t)&a7r3_write_hook;
    flush_line((unsigned long)(uintptr_t)&syscall_table[NR_WRITE]);
    data_barrier();
    printk("a7r3_fl4: installed 4-pipeline hooks (orig_write=%08x)\n", orig_write);
    return 0;
}
