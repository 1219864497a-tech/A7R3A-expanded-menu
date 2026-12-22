/* FL4 dynamic LUT ABI (0x7E57..0x7E5E) -- must stay byte-compatible with the
 * user-space side (a7r3_lut.c / a7r3_kmod.c) that already runs on the camera.
 *
 * Copyright (c) 2026 A7R3A FL4 port.  MIT.
 */
#ifndef FL4_ABI_H
#define FL4_ABI_H

#include <stddef.h>
#include <stdint.h>

#define A7R3_LUT_MAX_DYN_LOOKS  64
#define A7R3_LUT_VISIBLE_LOOKS  64u

/* ABI version reported by the kernel module (query with A7R3_LUT_FD_ABI).
 *   1 = legacy: strength 10 steps (10%..100%), ZVLOOK01 only
 *   2 = V1.50:  strength 20 steps (10%..200%), per-look matrix flags
 *   3 = LUT Detail transport (FD_DETAIL) + explicit ARM/DISARM            */
#define A7R3_FL4_ABI_VERSION    3u
#define A7R3_LUT_STRENGTH_MAX   20u

#define A7R3_LUT_FD_SEL         0x7E57u
#define A7R3_LUT_FD_MASK        0x7E58u
#define A7R3_LUT_FD_STAT        0x7E59u
#define A7R3_LUT_FD_ADJ         0x7E5Au
#define A7R3_LUT_FD_TONE        0x7E5Bu
#define A7R3_LUT_FD_LOAD        0x7E5Cu
#define A7R3_LUT_FD_APPLY       0x7E5Du
#define A7R3_LUT_FD_CATALOG     0x7E5Eu
#define A7R3_LUT_FD_ABI         0x7E5Fu /* returns A7R3_FL4_ABI_VERSION */
/* 14-bit BULB RAW enable/disable (writes a 96-byte av-cam block).
 *   count/mode: 0 = query (returns 0/1), 1 = enable, 2 = disable */
#define A7R3_LUT_FD_BULB14      0x7E60u
#define A7R3_BULB14_CMD_QUERY   0u
#define A7R3_BULB14_CMD_ON      1u
#define A7R3_BULB14_CMD_OFF     2u

/* LUT Detail (PP Detail group), ABI v3.  count = op, buf carries a packed
 * scalar (never dereferenced):
 *   0 SET     store a validated field word and re-apply the active LUT
 *   1 QUERY   return the stored field word (no PP/CS memory is touched)
 *   2 RESET   load a7r3_lut_detail_default() and re-apply the active LUT
 *   3 ARM     enable the Detail/CS override path (signature-gated)
 *   4 DISARM  restore the pre-LUT baseline, then clear the armed flag
 * Word nibbles low->high: level, mode, vh, bw, limit, crisp, hi; bits 28..31
 * must be zero.  level 0..14 => -7..+7; mode 0 Auto / 1 Manual; vh 0..4 => -2..+2;
 * bw 0..4 => Type1..Type5; limit 0..7; crisp 0..7; hi 0..4.
 *
 * SAFETY (this tree, not in the donor): FL4 starts DISARMED.  While disarmed
 * SET/QUERY/RESET fail with -13 (EACCES) and a SET/RESET never publishes,
 * reads or writes PP Detail/creative-style memory; the hot-path drift repair
 * is a no-op too.  ARM returns 0 only when BOTH the A7R3A fw1.00 Detail and
 * Creative-Style signatures match (otherwise -95 EOPNOTSUPP); ARM itself
 * never writes PP/CS.  ARM/DISARM return 0 on success.  DISARM returns -5 (EIO)
 * and stays armed when the baseline restore cannot be verified, so the caller
 * can retry; a clean DISARM clears the override and the armed flag.
 * An internal ldrex/strex owner lock serializes all PP/CS reads/writes with
 * the hot-path drift repair; DISARM clears the armed flag only while holding
 * it after a verified restore, so a 0 return means no in-flight hook/apply
 * can write PP/CS afterwards.  If that lock cannot be acquired within the
 * bounded wait the command returns -11 (EAGAIN) and changes nothing.
 * Only FD_DETAIL SET/RESET return -5 (EIO) when their PP/CS apply/restore
 * could not be verified (ownership is kept so retry/DISARM can still
 * restore).  Ordinary LUT/catalog commands (SEL/APPLY/ADJ/TONE/MASK,
 * HOT_COMMIT, CATALOG_RESET) are transactional in their own snapshot/catalog/
 * generation commit and return 0 once that commit happened, even if the
 * Detail side effect failed; the side-effect result is reported separately
 * as the STAT last_err field and owned by the hot-path retry / DISARM.
 * The -11 lock timeout still happens before any state change for every
 * command.  DISARM returns -5 when the restore cannot be verified and stays
 * armed.
 * A7R3_LUT_FD_ABI still only reports the version word. */
#define A7R3_LUT_FD_DETAIL      0x7E61u
#define A7R3_DETAIL_CMD_SET     0u
#define A7R3_DETAIL_CMD_QUERY   1u
#define A7R3_DETAIL_CMD_RESET   2u
#define A7R3_DETAIL_CMD_ARM     3u
#define A7R3_DETAIL_CMD_DISARM  4u

typedef struct {
    int8_t  level;   /* -7..+7 */
    uint8_t mode;    /* 0=Auto, 1=Manual */
    int8_t  vh;      /* -2..+2 */
    uint8_t bw;      /* 0..4 => Type1..Type5 */
    uint8_t limit;   /* 0..7 */
    uint8_t crisp;   /* 0..7 */
    uint8_t hi;      /* 0..4 */
} A7r3Detail;

static inline uint32_t a7r3_lut_pack_detail(A7r3Detail d)
{
    return ((uint32_t)(d.level + 7) & 0x0fu) |
           (((uint32_t)d.mode & 0x0fu) << 4) |
           (((uint32_t)(d.vh + 2) & 0x0fu) << 8) |
           (((uint32_t)d.bw & 0x0fu) << 12) |
           (((uint32_t)d.limit & 0x0fu) << 16) |
           (((uint32_t)d.crisp & 0x0fu) << 20) |
           (((uint32_t)d.hi & 0x0fu) << 24);
}

static inline int a7r3_lut_detail_valid(uint32_t bits)
{
    return !(bits & 0xf0000000u) &&
           (bits & 0x0fu) <= 14u &&
           ((bits >> 4) & 0x0fu) <= 1u &&
           ((bits >> 8) & 0x0fu) <= 4u &&
           ((bits >> 12) & 0x0fu) <= 4u &&
           ((bits >> 16) & 0x0fu) <= 7u &&
           ((bits >> 20) & 0x0fu) <= 7u &&
           ((bits >> 24) & 0x0fu) <= 4u;
}

static inline A7r3Detail a7r3_lut_unpack_detail(uint32_t bits)
{
    A7r3Detail d;
    d.level = (int8_t)((int)(bits & 0x0fu) - 7);
    d.mode  = (uint8_t)((bits >> 4) & 0x0fu);
    d.vh    = (int8_t)((int)((bits >> 8) & 0x0fu) - 2);
    d.bw    = (uint8_t)((bits >> 12) & 0x0fu);
    d.limit = (uint8_t)((bits >> 16) & 0x0fu);
    d.crisp = (uint8_t)((bits >> 20) & 0x0fu);
    d.hi    = (uint8_t)((bits >> 24) & 0x0fu);
    return d;
}

/* Donor v2.3/v2.4.2 kernel RESET value: Level 0 / Auto / VH 0 / Type3 /
 * Limit 7 / Crisp 0 / Hi 0 (0x00072207).  The v2.4.1 "-7 / Manual / Limit 0"
 * default is a user-space choice sent as an explicit SET. */
static inline A7r3Detail a7r3_lut_detail_default(void)
{
    A7r3Detail d = { 0, 0, 0, 2, 7, 0, 0 };
    return d;
}

/* BT -> STAPLE 追踪 AF（纯 RAM）。count 传命令：
 *   0 = 关闭   1 = 开启   2 = 查询(返回 0/1)   3 = 读取累计命中数 */
#define A7R3_LUT_FD_STAPLE      0x7E63u
#define A7R3_STAPLE_CMD_OFF     0u
#define A7R3_STAPLE_CMD_ON      1u
#define A7R3_STAPLE_CMD_QUERY   2u
#define A7R3_STAPLE_CMD_HITS    3u

#define A7R3_LUT_CATALOG_COMMIT    0x100u
#define A7R3_LUT_CATALOG_ABORT     0x101u
#define A7R3_LUT_CATALOG_MATCH     0x102u
/* Drop the loaded catalog so the next CATALOG+LOAD+COMMIT is a plain cold
 * load.  Without it a rescan depends on knowing the active digest, and a lost
 * /tmp_bt/a7r3_lut.dig makes every hot reload fail with -16. */
#define A7R3_LUT_CATALOG_RESET     0x103u
#define A7R3_LUT_CATALOG_HOT_BEGIN 0x200u /* + entry count; buf arg = old digest */
#define A7R3_LUT_CATALOG_HOT_SEL   0x240u /* + new slot; buf arg = packed adjust */
/* The SEL range numerically overlaps these two opcodes: SEL+32 == COMMIT and
 * SEL+33 == ABORT.  The kernel resolves them by state: a SEL is accepted only
 * before preparation, COMMIT/ABORT only after it.  A client must therefore
 * send exactly Begin(+N) -> N x LOAD -> SEL(+slot) -> COMMIT/ABORT, and only
 * ABORT after a failed LOAD (before the SEL) or after a failed COMMIT. */
#define A7R3_LUT_CATALOG_HOT_COMMIT 0x260u
#define A7R3_LUT_CATALOG_HOT_ABORT  0x261u

typedef struct {
    uint32_t slot_idx;      /* 0..N-1 (maps to sel 1..N) */
    uint32_t grid_enabled;  /* 0 = identity zero grid, 1 = use grid1620 */
    int16_t  matrix[9];
    int16_t  coef[8];
    uint16_t flags;         /* A7R3_LUT_SLOT_FLAG_MATRIX_MUL: matrix is relative */
    uint32_t gamma96[96];
    uint32_t grid1620[405];
} A7r3LookSlotPacket;

/* The packet's `flags` word used to be padding (pad0); it carries the per-look
 * matrix semantics since ABI v2 and must stay 0 for absolute (ZVLOOK01) looks. */
#define A7R3_LUT_SLOT_FLAG_MATRIX_MUL  (1u << 1)

typedef struct {
    int8_t  contrast;
    int8_t  saturation;
    int8_t  highlights;
    int8_t  shadows;
    uint8_t fade;
    uint8_t strength10;
} A7r3LookAdjust;

typedef struct {
    uint32_t generation;
    uint32_t sel;
    uint32_t mask;
    uint32_t strength10;
    uint32_t restore_grid;
    int32_t  tone_low;
    int32_t  tone_high;
    uint32_t fade_floor;
    uint32_t matrix_mul;    /* 1 = multiply the relative matrix by the stock one */
    int16_t  matrix[9];
    int16_t  coef[8];
    uint16_t pad;
    uint32_t gamma[96];
    const uint32_t *grid;
    A7r3Detail detail;      /* ABI v3: last published PP Detail group */
} A7r3LiveSnapshot;

enum A7r3Fl4Hook {
    A7R3_HOOK_COORD = 0,
    A7R3_HOOK_PHOTO_GAMMA_A,
    A7R3_HOOK_PREVIEW_GAMMA,
    A7R3_HOOK_GRID,
    A7R3_HOOK_PHOTO_GAMMA_B,
    A7R3_HOOK_COUNT
};

static inline int a7r3_lut_adjust_valid(A7r3LookAdjust a)
{
    return a.contrast >= -9 && a.contrast <= 9 &&
           a.saturation >= -9 && a.saturation <= 9 &&
           a.highlights >= -9 && a.highlights <= 9 &&
           a.shadows >= -9 && a.shadows <= 9 &&
           a.fade <= 9 && a.strength10 >= 1 && a.strength10 <= A7R3_LUT_STRENGTH_MAX;
}

/* Packed scalar in the write buf argument; kernel never dereferences it for FD_APPLY.
 * strength10 is 5 bits (1..20) since ABI v2; bits 29..31 stay zero. */
static inline uint32_t a7r3_lut_pack_adjust(A7r3LookAdjust a)
{
    return (uint32_t)(a.contrast + 9) |
           ((uint32_t)(a.saturation + 9) << 5) |
           ((uint32_t)(a.highlights + 9) << 10) |
           ((uint32_t)(a.shadows + 9) << 15) |
           ((uint32_t)a.fade << 20) |
           ((uint32_t)a.strength10 << 24);
}

static inline A7r3LookAdjust a7r3_lut_unpack_adjust(uint32_t bits)
{
    A7r3LookAdjust a;
    a.contrast   = (int8_t)((int)(bits & 31u) - 9);
    a.saturation = (int8_t)((int)((bits >> 5) & 31u) - 9);
    a.highlights = (int8_t)((int)((bits >> 10) & 31u) - 9);
    a.shadows    = (int8_t)((int)((bits >> 15) & 31u) - 9);
    a.fade       = (uint8_t)((bits >> 20) & 15u);
    a.strength10 = (uint8_t)((bits >> 24) & 31u);
    return a;
}

/* Alter 10-bit output ordinates without changing the native 9-segment input axis. */
static inline uint32_t a7r3_lut_tone_ordinate(int x, int low, int high, uint32_t floor)
{
    int y = (x < 471) ? (x - ((low * ((x * (471 - x)) >> 8)) >> 4))
                      : (x + ((high * (((x - 471) * (1023 - x)) >> 8)) >> 4));
    uint32_t n;
    if (y < 0)
        y = 0;
    else if (y > 1023)
        y = 1023;
    n = (uint32_t)y * (1023u - floor) + 511u;
    /* Exact division by 1023 over this numerator range */
    return floor + ((n + 1u + (n >> 10)) >> 10);
}

_Static_assert(sizeof(A7r3LookSlotPacket) == 2048, "slot packet size");
_Static_assert(offsetof(A7r3LookSlotPacket, coef) == 26, "slot coef offset");
_Static_assert(offsetof(A7r3LookSlotPacket, gamma96) == 44, "slot gamma offset");
_Static_assert(offsetof(A7r3LookSlotPacket, grid1620) == 428, "slot grid offset");
_Static_assert(sizeof(A7r3LookAdjust) == 6, "adjust layout");
_Static_assert(sizeof(A7r3Detail) == 7, "detail layout");
_Static_assert(offsetof(A7r3LiveSnapshot, detail) == 460, "snapshot detail offset");
_Static_assert(sizeof(A7r3LiveSnapshot) == 468, "snapshot size");

#endif /* FL4_ABI_H */
