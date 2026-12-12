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
 *   2 = V1.50:  strength 20 steps (10%..200%), per-look matrix flags        */
#define A7R3_FL4_ABI_VERSION    2u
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

/* BT -> STAPLE 追踪 AF（纯 RAM）。count 传命令：
 *   0 = 关闭   1 = 开启   2 = 查询(返回 0/1)   3 = 读取累计命中数 */
#define A7R3_LUT_FD_STAPLE      0x7E63u
#define A7R3_STAPLE_CMD_OFF     0u
#define A7R3_STAPLE_CMD_ON      1u
#define A7R3_STAPLE_CMD_QUERY   2u
#define A7R3_STAPLE_CMD_HITS    3u

/* 视频增强（V1.80，纯 RAM）。count 传命令，SET 时 buf 指向 A7r3VideoConfig：
 *   0 = 查询（返回 1 = 站点已就绪/已挂载，0 = 未挂载，<0 = 运行镜像不匹配）
 *   1 = 下发配置（同时按需挂载/卸载编码器入口站点）
 *   2 = 卸载站点并清配置
 *   3 = 读累计命中数（编码器入口被调用的次数）
 *   4 = 读累计改参数次数
 * 只有码率/GOP/level 这一半（编码器入口站点）；1080p 超采与 HEVC 不在本版。 */
#define A7R3_LUT_FD_VIDEO       0x7E62u
#define A7R3_VID_CMD_QUERY      0u
#define A7R3_VID_CMD_SET        1u
#define A7R3_VID_CMD_UNHOOK     2u
#define A7R3_VID_CMD_HITS       3u
#define A7R3_VID_CMD_APPLIED    4u

#define A7R3_VID_MAGIC          0x56494431u   /* 'VID1' */
#define A7R3_VID_FLAG_ENABLED   (1u << 0)
/* 'oversample' is accepted but ignored: the three DM (sensor readout) sites are
 * not patched in this build. */
#define A7R3_VID_GOP_STOCK      0u
#define A7R3_VID_GOP_SHORT      1u
#define A7R3_VID_GOP_ULTRA      2u

typedef struct {
    uint32_t magic;          /* A7R3_VID_MAGIC */
    uint32_t flags;          /* bit0 = ENABLED */
    uint32_t bitrate_mbps;   /* 0 = leave the stock rate untouched */
    uint8_t  oversample;     /* reserved, ignored by this build */
    uint8_t  gop_mode;       /* A7R3_VID_GOP_* */
    uint8_t  reserved[2];
} A7r3VideoConfig;

_Static_assert(sizeof(A7r3VideoConfig) == 16, "video config size");

#define A7R3_LUT_CATALOG_COMMIT    0x100u
#define A7R3_LUT_CATALOG_ABORT     0x101u
#define A7R3_LUT_CATALOG_MATCH     0x102u
/* Drop the loaded catalog so the next CATALOG+LOAD+COMMIT is a plain cold
 * load.  Without it a rescan depends on knowing the active digest, and a lost
 * /tmp_bt/a7r3_lut.dig makes every hot reload fail with -16. */
#define A7R3_LUT_CATALOG_RESET     0x103u
#define A7R3_LUT_CATALOG_HOT_BEGIN 0x200u /* + entry count; buf arg = old digest */
#define A7R3_LUT_CATALOG_HOT_SEL   0x240u /* + new slot; buf arg = packed adjust */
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

#endif /* FL4_ABI_H */
