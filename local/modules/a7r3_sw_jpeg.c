#include "a7r3_sw_jpeg.h"

/* Standard JPEG zigzag order (natural index -> zigzag index, and inverse). */
static const uint8_t g_zigzag[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

/* Standard Annex K luminance and chrominance quantization tables (natural order). */
static const uint8_t g_std_luma_qt[64] = {
    16, 11, 10, 16,  24,  40,  51,  61,
    12, 12, 14, 19,  26,  58,  60,  55,
    14, 13, 16, 24,  40,  57,  69,  56,
    14, 17, 22, 29,  51,  87,  80,  62,
    18, 22, 37, 56,  68, 109, 103,  77,
    24, 35, 55, 64,  81, 104, 113,  92,
    49, 64, 78, 87, 103, 121, 120, 101,
    72, 92, 95, 98, 112, 100, 103,  99
};

static const uint8_t g_std_chroma_qt[64] = {
    17, 18, 24, 47, 99, 99, 99, 99,
    18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99,
    47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99
};

/* Standard Annex K Huffman tables */
static const uint8_t g_dc_luma_bits[16] = {
    0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0
};
static const uint8_t g_dc_luma_val[12] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11
};
static const uint8_t g_dc_chroma_bits[16] = {
    0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0
};
static const uint8_t g_dc_chroma_val[12] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11
};
static const uint8_t g_ac_luma_bits[16] = {
    0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d
};
static const uint8_t g_ac_luma_val[162] = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12,
    0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
    0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08,
    0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0,
    0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16,
    0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39,
    0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
    0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79,
    0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
    0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98,
    0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
    0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6,
    0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
    0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4,
    0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
    0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea,
    0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa
};
static const uint8_t g_ac_chroma_bits[16] = {
    0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77
};
static const uint8_t g_ac_chroma_val[162] = {
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21,
    0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71,
    0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91,
    0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0,
    0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34,
    0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26,
    0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38,
    0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
    0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,
    0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
    0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78,
    0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96,
    0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5,
    0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4,
    0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
    0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2,
    0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
    0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9,
    0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa
};

static inline uint8_t clamp_u8(int32_t v)
{
#if defined(__ARM_ARCH_7A__)
    uint32_t r;
    __asm__("usat %0, #8, %1" : "=r"(r) : "r"(v));
    return (uint8_t)r;
#else
    if ((uint32_t)v > 255u)
        return (v < 0) ? 0u : 255u;
    return (uint8_t)v;
#endif
}

static uint32_t swj_udiv(uint32_t n, uint32_t d)
{
    uint32_t q = 0u, r = 0u;
    int i;
    if (d == 0u) return 0u;
    for (i = 31; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1u);
        if (r >= d) { r -= d; q |= (1u << i); }
    }
    return q;
}

static void swj_zmem(void *p, uint32_t n)
{
    uint8_t *b = (uint8_t *)p;
    while (n > 0u && (((uintptr_t)b) & 3u) != 0u) {
        *b++ = 0u;
        n--;
    }
    if (n >= 4u) {
        uint32_t *w = (uint32_t *)b;
        while (n >= 16u) {
            w[0] = 0u;
            w[1] = 0u;
            w[2] = 0u;
            w[3] = 0u;
            w += 4;
            n -= 16u;
        }
        while (n >= 4u) {
            *w++ = 0u;
            n -= 4u;
        }
        b = (uint8_t *)w;
    }
    while (n > 0u) {
        *b++ = 0u;
        n--;
    }
}

static void swj_cmem(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (((((uintptr_t)d) | ((uintptr_t)s)) & 3u) == 0u && n >= 4u) {
        uint32_t *dw = (uint32_t *)d;
        const uint32_t *sw = (const uint32_t *)s;
        while (n >= 16u) {
            dw[0] = sw[0];
            dw[1] = sw[1];
            dw[2] = sw[2];
            dw[3] = sw[3];
            dw += 4;
            sw += 4;
            n -= 16u;
        }
        while (n >= 4u) {
            *dw++ = *sw++;
            n -= 4u;
        }
        d = (uint8_t *)dw;
        s = (const uint8_t *)sw;
    }
    while (n > 0u) {
        *d++ = *s++;
        n--;
    }
}

/* =========================================================================
 * Integer 8x8 IDCT (Loeffler/LLM, 13-bit fixed-point constants, zero float)
 *
 * Constants:
 *   FIX_0_298631336 = round(0.298631336 * 8192) = 2446
 *   FIX_0_390180644 = 3196
 *   FIX_0_541196100 = 4433
 *   FIX_0_765366865 = 6270
 *   FIX_0_899976223 = 7373
 *   FIX_1_175875602 = 9633
 *   FIX_1_501321110 = 12299
 *   FIX_1_847759065 = 15137
 *   FIX_1_961570560 = 16069
 *   FIX_2_053119869 = 16819
 *   FIX_2_562915447 = 20995
 *   FIX_3_072711026 = 25172
 * ========================================================================= */
#define IDCT_CONST_BITS  13
#define IDCT_PASS1_BITS  2

#define C_0_2986  2446
#define C_0_3902  3196
#define C_0_5412  4433
#define C_0_7654  6270
#define C_0_9000  7373
#define C_1_1759  9633
#define C_1_5013  12299
#define C_1_8478  15137
#define C_1_9616  16069
#define C_2_0531  16819
#define C_2_5629  20995
#define C_3_0727  25172

#define DESCALE(x, n) (((x) + (1 << ((n) - 1))) >> (n))

static void idct_8x8_int_clear(int32_t in[64], uint8_t col_mask, uint8_t *out, uint32_t stride)
{
    int32_t ws[64];
    int32_t *wp;
    int32_t *ip;
    int32_t x;
    uint32_t i;

    /* Pass 1: columns (clears non-zero entries in-place so caller skips 64-word memset) */
    ip = in;
    wp = ws;
    for (i = 0u; i < 8u; i++, ip++, wp++) {
        if (!(col_mask & (uint8_t)(1u << i))) {
            wp[0] = 0;  wp[8] = 0;  wp[16] = 0; wp[24] = 0;
            wp[32] = 0; wp[40] = 0; wp[48] = 0; wp[56] = 0;
            continue;
        }
        if ((ip[8] | ip[16] | ip[24] | ip[32] | ip[40] | ip[48] | ip[56]) == 0) {
            int32_t dc = ip[0] << IDCT_PASS1_BITS;
            ip[0] = 0;
            wp[0] = dc;  wp[8] = dc;  wp[16] = dc; wp[24] = dc;
            wp[32] = dc; wp[40] = dc; wp[48] = dc; wp[56] = dc;
            continue;
        }
        int32_t z2 = ip[16]; ip[16] = 0;
        int32_t z3 = ip[48]; ip[48] = 0;
        int32_t i0 = ip[0];  ip[0]  = 0;
        int32_t i32 = ip[32]; ip[32] = 0;
        int32_t z1 = (z2 + z3) * C_0_5412;
        int32_t t2 = z1 + z3 * (-C_1_8478);
        int32_t t3 = z1 + z2 * C_0_7654;
        int32_t t0 = (i0 + i32) << IDCT_CONST_BITS;
        int32_t t1 = (i0 - i32) << IDCT_CONST_BITS;
        int32_t t10 = t0 + t3;
        int32_t t13 = t0 - t3;
        int32_t t11 = t1 + t2;
        int32_t t12 = t1 - t2;

        t0 = ip[56]; ip[56] = 0;
        t1 = ip[40]; ip[40] = 0;
        t2 = ip[24]; ip[24] = 0;
        t3 = ip[8];  ip[8]  = 0;
        z1 = t0 + t3;
        z2 = t1 + t2;
        z3 = t0 + t2;
        int32_t z4 = t1 + t3;
        int32_t z5 = (z3 + z4) * C_1_1759;

        t0 *= C_0_2986;
        t1 *= C_2_0531;
        t2 *= C_3_0727;
        t3 *= C_1_5013;
        z1 *= (-C_0_9000);
        z2 *= (-C_2_5629);
        z3 *= (-C_1_9616);
        z4 *= (-C_0_3902);
        z3 += z5;
        z4 += z5;

        t0 += z1 + z3;
        t1 += z2 + z4;
        t2 += z2 + z3;
        t3 += z1 + z4;

        wp[0]  = DESCALE(t10 + t3, IDCT_CONST_BITS - IDCT_PASS1_BITS);
        wp[56] = DESCALE(t10 - t3, IDCT_CONST_BITS - IDCT_PASS1_BITS);
        wp[8]  = DESCALE(t11 + t2, IDCT_CONST_BITS - IDCT_PASS1_BITS);
        wp[48] = DESCALE(t11 - t2, IDCT_CONST_BITS - IDCT_PASS1_BITS);
        wp[16] = DESCALE(t12 + t1, IDCT_CONST_BITS - IDCT_PASS1_BITS);
        wp[40] = DESCALE(t12 - t1, IDCT_CONST_BITS - IDCT_PASS1_BITS);
        wp[24] = DESCALE(t13 + t0, IDCT_CONST_BITS - IDCT_PASS1_BITS);
        wp[32] = DESCALE(t13 - t0, IDCT_CONST_BITS - IDCT_PASS1_BITS);
    }

    /* Pass 2: rows */
    wp = ws;
    for (i = 0u; i < 8u; i++, wp += 8) {
        uint8_t *op = out + i * stride;
        if ((wp[1] | wp[2] | wp[3] | wp[4] | wp[5] | wp[6] | wp[7]) == 0) {
            uint8_t dc = clamp_u8(DESCALE(wp[0], IDCT_PASS1_BITS + 3) + 128);
            if (((((uintptr_t)op) | stride) & 3u) == 0u) {
                uint32_t w = (uint32_t)dc | ((uint32_t)dc << 8) |
                             ((uint32_t)dc << 16) | ((uint32_t)dc << 24);
                ((uint32_t *)op)[0] = w;
                ((uint32_t *)op)[1] = w;
            } else {
                op[0] = dc; op[1] = dc; op[2] = dc; op[3] = dc;
                op[4] = dc; op[5] = dc; op[6] = dc; op[7] = dc;
            }
            continue;
        }
        int32_t z2 = wp[2];
        int32_t z3 = wp[6];
        int32_t z1 = (z2 + z3) * C_0_5412;
        int32_t t2 = z1 + z3 * (-C_1_8478);
        int32_t t3 = z1 + z2 * C_0_7654;
        int32_t t0 = (wp[0] + wp[4]) << IDCT_CONST_BITS;
        int32_t t1 = (wp[0] - wp[4]) << IDCT_CONST_BITS;
        int32_t t10 = t0 + t3;
        int32_t t13 = t0 - t3;
        int32_t t11 = t1 + t2;
        int32_t t12 = t1 - t2;

        t0 = wp[7];
        t1 = wp[5];
        t2 = wp[3];
        t3 = wp[1];
        z1 = t0 + t3;
        z2 = t1 + t2;
        z3 = t0 + t2;
        int32_t z4 = t1 + t3;
        int32_t z5 = (z3 + z4) * C_1_1759;

        t0 *= C_0_2986;
        t1 *= C_2_0531;
        t2 *= C_3_0727;
        t3 *= C_1_5013;
        z1 *= (-C_0_9000);
        z2 *= (-C_2_5629);
        z3 *= (-C_1_9616);
        z4 *= (-C_0_3902);
        z3 += z5;
        z4 += z5;

        t0 += z1 + z3;
        t1 += z2 + z4;
        t2 += z2 + z3;
        t3 += z1 + z4;

        x = DESCALE(t10 + t3, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3) + 128; op[0] = clamp_u8(x);
        x = DESCALE(t10 - t3, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3) + 128; op[7] = clamp_u8(x);
        x = DESCALE(t11 + t2, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3) + 128; op[1] = clamp_u8(x);
        x = DESCALE(t11 - t2, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3) + 128; op[6] = clamp_u8(x);
        x = DESCALE(t12 + t1, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3) + 128; op[2] = clamp_u8(x);
        x = DESCALE(t12 - t1, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3) + 128; op[5] = clamp_u8(x);
        x = DESCALE(t13 + t0, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3) + 128; op[3] = clamp_u8(x);
        x = DESCALE(t13 - t0, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3) + 128; op[4] = clamp_u8(x);
    }
}

/* =========================================================================
 * Integer 8x8 FDCT (Loeffler/LLM, matches IDCT constants exactly)
 * Output is scaled by 8 relative to orthonormal DCT, matching quantization.
 * ========================================================================= */
static void fdct_8x8_int(const uint8_t *in, uint32_t stride, int32_t out[64])
{
    int32_t *op = out;
    uint32_t i;

    /* Pass 1: rows (level shift -128) */
    for (i = 0u; i < 8u; i++, op += 8) {
        const uint8_t *p = in + i * stride;
        int32_t t0 = (int32_t)p[0] + (int32_t)p[7] - 256;
        int32_t t7 = (int32_t)p[0] - (int32_t)p[7];
        int32_t t1 = (int32_t)p[1] + (int32_t)p[6] - 256;
        int32_t t6 = (int32_t)p[1] - (int32_t)p[6];
        int32_t t2 = (int32_t)p[2] + (int32_t)p[5] - 256;
        int32_t t5 = (int32_t)p[2] - (int32_t)p[5];
        int32_t t3 = (int32_t)p[3] + (int32_t)p[4] - 256;
        int32_t t4 = (int32_t)p[3] - (int32_t)p[4];

        int32_t t10 = t0 + t3;
        int32_t t13 = t0 - t3;
        int32_t t11 = t1 + t2;
        int32_t t12 = t1 - t2;

        op[0] = (t10 + t11) << IDCT_PASS1_BITS;
        op[4] = (t10 - t11) << IDCT_PASS1_BITS;

        int32_t z1 = (t12 + t13) * C_0_5412;
        op[2] = DESCALE(z1 + t13 * C_0_7654, IDCT_CONST_BITS - IDCT_PASS1_BITS);
        op[6] = DESCALE(z1 + t12 * (-C_1_8478), IDCT_CONST_BITS - IDCT_PASS1_BITS);

        z1 = t4 + t7;
        int32_t z2 = t5 + t6;
        int32_t z3 = t4 + t6;
        int32_t z4 = t5 + t7;
        int32_t z5 = (z3 + z4) * C_1_1759;

        t4 *= C_0_2986;
        t5 *= C_2_0531;
        t6 *= C_3_0727;
        t7 *= C_1_5013;
        z1 *= (-C_0_9000);
        z2 *= (-C_2_5629);
        z3 *= (-C_1_9616);
        z4 *= (-C_0_3902);
        z3 += z5;
        z4 += z5;

        op[7] = DESCALE(t4 + z1 + z3, IDCT_CONST_BITS - IDCT_PASS1_BITS);
        op[5] = DESCALE(t5 + z2 + z4, IDCT_CONST_BITS - IDCT_PASS1_BITS);
        op[3] = DESCALE(t6 + z2 + z3, IDCT_CONST_BITS - IDCT_PASS1_BITS);
        op[1] = DESCALE(t7 + z1 + z4, IDCT_CONST_BITS - IDCT_PASS1_BITS);
    }

    /* Pass 2: columns */
    op = out;
    for (i = 0u; i < 8u; i++, op++) {
        int32_t t0 = op[0]  + op[56];
        int32_t t7 = op[0]  - op[56];
        int32_t t1 = op[8]  + op[48];
        int32_t t6 = op[8]  - op[48];
        int32_t t2 = op[16] + op[40];
        int32_t t5 = op[16] - op[40];
        int32_t t3 = op[24] + op[32];
        int32_t t4 = op[24] - op[32];

        int32_t t10 = t0 + t3;
        int32_t t13 = t0 - t3;
        int32_t t11 = t1 + t2;
        int32_t t12 = t1 - t2;

        op[0]  = DESCALE(t10 + t11, IDCT_PASS1_BITS + 3);
        op[32] = DESCALE(t10 - t11, IDCT_PASS1_BITS + 3);

        int32_t z1 = (t12 + t13) * C_0_5412;
        op[16] = DESCALE(z1 + t13 * C_0_7654, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3);
        op[48] = DESCALE(z1 + t12 * (-C_1_8478), IDCT_CONST_BITS + IDCT_PASS1_BITS + 3);

        z1 = t4 + t7;
        int32_t z2 = t5 + t6;
        int32_t z3 = t4 + t6;
        int32_t z4 = t5 + t7;
        int32_t z5 = (z3 + z4) * C_1_1759;

        t4 *= C_0_2986;
        t5 *= C_2_0531;
        t6 *= C_3_0727;
        t7 *= C_1_5013;
        z1 *= (-C_0_9000);
        z2 *= (-C_2_5629);
        z3 *= (-C_1_9616);
        z4 *= (-C_0_3902);
        z3 += z5;
        z4 += z5;

        op[56] = DESCALE(t4 + z1 + z3, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3);
        op[40] = DESCALE(t5 + z2 + z4, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3);
        op[24] = DESCALE(t6 + z2 + z3, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3);
        op[8]  = DESCALE(t7 + z1 + z4, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3);
    }
}

/* =========================================================================
 * Streaming Decoder State (all static .bss — zero malloc, zero stack bloat)
 * ========================================================================= */
#define HUFF_FAST_BITS 10
#define HUFF_FAST_SIZE (1 << HUFF_FAST_BITS)

struct swj_huff_dec {
    uint16_t fast_sym[HUFF_FAST_SIZE]; /* (len << 8) | sym, 0 if > 10 bits */
    int32_t  maxcode[17];              /* -1 if no codes of this length */
    int32_t  valoffset[17];
    uint8_t  huffval[256];
    uint8_t  valid;
};

struct swj_comp {
    uint8_t id;
    uint8_t h_samp;
    uint8_t v_samp;
    uint8_t q_idx;
    uint8_t dc_idx;
    uint8_t ac_idx;
    int32_t dc_pred;
};

struct swj_dec {
    swj_read_fn read_fn;
    void       *read_ctx;
    uint8_t     buf[SWJ_IO_BUF_BYTES];
    uint32_t    buf_pos;
    uint32_t    buf_len;
    int         eof;
    int         io_err;
    uint8_t     marker;     /* pending marker byte after 0xFF inside entropy */
    uint32_t    bit_buf;
    int         bit_cnt;

    uint32_t    width;
    uint32_t    height;
    uint8_t     num_comp;
    uint8_t     max_h;
    uint8_t     max_v;
    uint16_t    restart_interval;

    int32_t             qtab[4][64];
    uint8_t             qvalid[4];
    struct swj_huff_dec hdc[4];
    struct swj_huff_dec hac[4];
    struct swj_comp     comp[3];
    int32_t             blk[64];
    uint8_t             blk_dirty;
};

static struct swj_dec g_dec;
/* MCU row planar 4:2:2 strip buffers (max 8192 x 16) */
static uint8_t g_row_y[SWJ_MAX_WIDTH * 16u];
static uint8_t g_row_cb[(SWJ_MAX_WIDTH / 2u) * 16u];
static uint8_t g_row_cr[(SWJ_MAX_WIDTH / 2u) * 16u];
/* Temp block output for 16x16 / 8x16 chroma upsample */
static uint8_t g_tmp_c[16u * 16u];

static int dec_refill(struct swj_dec *d)
{
    int n;
    if (d->eof)
        return -1;
    n = d->read_fn(d->read_ctx, d->buf, SWJ_IO_BUF_BYTES);
    if (n < 0) {
        d->io_err = 1;
        d->eof = 1;
        return -1;
    }
    if (n == 0) {
        d->eof = 1;
        return -1;
    }
    d->buf_pos = 0u;
    d->buf_len = (uint32_t)n;
    return 0;
}

static inline int dec_get_byte(struct swj_dec *d)
{
    if (d->buf_pos >= d->buf_len) {
        if (dec_refill(d) != 0)
            return -1;
    }
    return (int)d->buf[d->buf_pos++];
}

static int dec_read_be16(struct swj_dec *d)
{
    int hi = dec_get_byte(d);
    int lo = dec_get_byte(d);
    if (hi < 0 || lo < 0) return -1;
    return (hi << 8) | lo;
}

static int dec_skip(struct swj_dec *d, uint32_t n)
{
    while (n > 0u) {
        uint32_t avail = d->buf_len - d->buf_pos;
        if (avail == 0u) {
            if (dec_refill(d) != 0) return -1;
            avail = d->buf_len;
        }
        if (avail >= n) {
            d->buf_pos += n;
            return 0;
        }
        d->buf_pos += avail;
        n -= avail;
    }
    return 0;
}

static int dec_read_bytes(struct swj_dec *d, uint8_t *dst, uint32_t n)
{
    while (n > 0u) {
        uint32_t avail = d->buf_len - d->buf_pos;
        uint32_t take;
        if (avail == 0u) {
            if (dec_refill(d) != 0) return -1;
            avail = d->buf_len;
        }
        take = (avail < n) ? avail : n;
        if (dst) {
            swj_cmem(dst, d->buf + d->buf_pos, take);
            dst += take;
        }
        d->buf_pos += take;
        n -= take;
    }
    return 0;
}

static void dec_fill_bits(struct swj_dec *d)
{
    uint32_t bit_buf = d->bit_buf;
    int bit_cnt = d->bit_cnt;

    /* Fast path: consume non-0xFF bytes directly from input buffer */
    if (d->marker == 0u) {
        const uint8_t *p = d->buf + d->buf_pos;
        const uint8_t *end = d->buf + d->buf_len;
        while (bit_cnt <= 24 && p < end) {
            uint8_t b = *p;
            if (b == 0xffu)
                break;
            p++;
            bit_buf = (bit_buf << 8) | (uint32_t)b;
            bit_cnt += 8;
        }
        d->buf_pos = (uint32_t)(p - d->buf);
    }

    while (bit_cnt <= 24) {
        int c;
        if (d->marker != 0u) {
            /* Pad with zeros after marker until entropy restart clears it */
            bit_buf <<= 8;
            bit_cnt += 8;
            continue;
        }
        c = dec_get_byte(d);
        if (c < 0) {
            bit_buf <<= 8;
            bit_cnt += 8;
            continue;
        }
        if (c == 0xff) {
            int c2;
            do {
                c2 = dec_get_byte(d);
            } while (c2 == 0xff);
            if (c2 == 0x00) {
                /* Byte-stuffed 0xFF */
                bit_buf = (bit_buf << 8) | 0xffu;
                bit_cnt += 8;
            } else {
                d->marker = (c2 > 0) ? (uint8_t)c2 : 0xd9u;
                bit_buf <<= 8;
                bit_cnt += 8;
            }
        } else {
            bit_buf = (bit_buf << 8) | (uint32_t)c;
            bit_cnt += 8;
        }
    }
    d->bit_buf = bit_buf;
    d->bit_cnt = bit_cnt;
}

__attribute__((noinline))
static int dec_huff_slow(struct swj_dec *d, const struct swj_huff_dec *ht, uint32_t code)
{
    int len;
    for (len = HUFF_FAST_BITS + 1; len <= 16; len++) {
        if (d->bit_cnt < 1) dec_fill_bits(d);
        code = (code << 1) | ((d->bit_buf >> (--d->bit_cnt)) & 1u);
        if ((int32_t)code <= ht->maxcode[len])
            return (int)ht->huffval[ht->valoffset[len] + (int32_t)code];
    }
    return -1;
}

static __attribute__((always_inline)) inline void dec_refill_local(
    struct swj_dec *d, uint32_t *bit_buf, int *bit_cnt,
    const uint8_t **bp, const uint8_t *bp_end)
{
    uint32_t bb = *bit_buf;
    int bc = *bit_cnt;
    const uint8_t *p = *bp;

    if (!d->marker) {
        while (bc <= 24 && p < bp_end) {
            uint8_t b = *p;
            if (b == 0xffu)
                break;
            p++;
            bb = (bb << 8) | (uint32_t)b;
            bc += 8;
        }
        if (bc >= 16) {
            *bit_buf = bb;
            *bit_cnt = bc;
            *bp = p;
            return;
        }
    }
    d->bit_buf = bb;
    d->bit_cnt = bc;
    d->buf_pos = (uint32_t)(p - d->buf);
    dec_fill_bits(d);
    *bit_buf = d->bit_buf;
    *bit_cnt = d->bit_cnt;
    *bp = d->buf + d->buf_pos;
}

static __attribute__((always_inline)) inline int dec_huff_fast(
    struct swj_dec *d, const struct swj_huff_dec *ht,
    uint32_t *bit_buf, int *bit_cnt,
    const uint8_t **bp, const uint8_t *bp_end)
{
    uint32_t peek;
    uint16_t entry;
    if (*bit_cnt < 16)
        dec_refill_local(d, bit_buf, bit_cnt, bp, bp_end);
    peek = (*bit_buf >> (*bit_cnt - HUFF_FAST_BITS)) & (HUFF_FAST_SIZE - 1);
    entry = ht->fast_sym[peek];
    if (entry != 0u) {
        *bit_cnt -= (int)(entry >> 8);
        return (int)(entry & 0xffu);
    }
    *bit_cnt -= HUFF_FAST_BITS;
    d->bit_buf = *bit_buf;
    d->bit_cnt = *bit_cnt;
    d->buf_pos = (uint32_t)(*bp - d->buf);
    {
        int sym = dec_huff_slow(d, ht, peek);
        *bit_buf = d->bit_buf;
        *bit_cnt = d->bit_cnt;
        *bp = d->buf + d->buf_pos;
        return sym;
    }
}

static __attribute__((always_inline)) inline int32_t dec_ext_fast(
    struct swj_dec *d, int s,
    uint32_t *bit_buf, int *bit_cnt,
    const uint8_t **bp, const uint8_t *bp_end)
{
    uint32_t v;
    if (s == 0) return 0;
    if (*bit_cnt < s)
        dec_refill_local(d, bit_buf, bit_cnt, bp, bp_end);
    *bit_cnt -= s;
    v = (*bit_buf >> *bit_cnt) & ((1u << s) - 1u);
    if (v < (1u << (s - 1)))
        return (int32_t)v - ((1 << s) - 1);
    return (int32_t)v;
}

static int dec_build_huff(struct swj_huff_dec *ht, const uint8_t bits[16], const uint8_t *vals, uint32_t total)
{
    uint32_t code = 0u;
    uint32_t p = 0u;
    int len, j;

    swj_zmem(ht, sizeof(*ht));
    if (total > 256u) return -1;
    swj_cmem(ht->huffval, vals, total);

    for (len = 1; len <= 16; len++) {
        uint32_t cnt = bits[len - 1];
        if (cnt == 0u) {
            ht->valoffset[len] = 0;
            ht->maxcode[len] = -1;
        } else {
            ht->valoffset[len] = (int32_t)p - (int32_t)code;
            for (j = 0; j < (int)cnt; j++) {
                uint8_t sym = vals[p++];
                if (len <= HUFF_FAST_BITS) {
                    uint32_t shift = (uint32_t)(HUFF_FAST_BITS - len);
                    uint32_t start = code << shift;
                    uint32_t end = (code + 1u) << shift;
                    uint16_t entry = (uint16_t)(((uint32_t)len << 8) | sym);
                    uint32_t k;
                    for (k = start; k < end; k++)
                        ht->fast_sym[k] = entry;
                }
                code++;
            }
            ht->maxcode[len] = (int32_t)(code - 1u);
        }
        code <<= 1;
    }
    ht->valid = 1u;
    return 0;
}

static int dec_parse_dht(struct swj_dec *d)
{
    int len = dec_read_be16(d);
    if (len < 2) return SWJ_ERR_FORMAT;
    len -= 2;
    while (len > 0) {
        int info = dec_get_byte(d);
        uint8_t bits[16];
        uint8_t vals[256];
        uint32_t total = 0u;
        int i, tc, th;
        struct swj_huff_dec *ht;
        if (info < 0) return SWJ_ERR_FORMAT;
        len--;
        tc = (info >> 4) & 1;
        th = info & 0x0f;
        if (th >= 4 || len < 16) return SWJ_ERR_FORMAT;
        if (dec_read_bytes(d, bits, 16u) != 0) return SWJ_ERR_FORMAT;
        len -= 16;
        for (i = 0; i < 16; i++) total += bits[i];
        if (total > 256u || (int)total > len) return SWJ_ERR_FORMAT;
        if (dec_read_bytes(d, vals, total) != 0) return SWJ_ERR_FORMAT;
        len -= (int)total;
        ht = tc ? &d->hac[th] : &d->hdc[th];
        if (dec_build_huff(ht, bits, vals, total) != 0) return SWJ_ERR_FORMAT;
    }
    return SWJ_OK;
}

static int dec_parse_dqt(struct swj_dec *d)
{
    int len = dec_read_be16(d);
    if (len < 2) return SWJ_ERR_FORMAT;
    len -= 2;
    while (len > 0) {
        int info = dec_get_byte(d);
        int prec, id, i;
        if (info < 0) return SWJ_ERR_FORMAT;
        len--;
        prec = (info >> 4) & 0x0f;
        id = info & 0x0f;
        if (id >= 4) return SWJ_ERR_FORMAT;
        if (prec == 0) {
            uint8_t tmp[64];
            if (len < 64 || dec_read_bytes(d, tmp, 64u) != 0) return SWJ_ERR_FORMAT;
            len -= 64;
            for (i = 0; i < 64; i++) d->qtab[id][g_zigzag[i]] = (int32_t)tmp[i];
        } else if (prec == 1) {
            uint8_t tmp[128];
            if (len < 128 || dec_read_bytes(d, tmp, 128u) != 0) return SWJ_ERR_FORMAT;
            len -= 128;
            for (i = 0; i < 64; i++)
                d->qtab[id][g_zigzag[i]] = (int32_t)(((uint32_t)tmp[i * 2] << 8) | tmp[i * 2 + 1]);
        } else {
            return SWJ_ERR_FORMAT;
        }
        d->qvalid[id] = 1u;
    }
    return SWJ_OK;
}

static int dec_parse_sof(struct swj_dec *d)
{
    int len = dec_read_be16(d);
    int prec, h, w, nc, i;
    if (len < 8) return SWJ_ERR_FORMAT;
    prec = dec_get_byte(d);
    h = dec_read_be16(d);
    w = dec_read_be16(d);
    nc = dec_get_byte(d);
    if (prec != 8) return SWJ_ERR_UNSUP;
    if (w <= 0 || h <= 0 || (uint32_t)w > SWJ_MAX_WIDTH || (uint32_t)h > SWJ_MAX_HEIGHT)
        return SWJ_ERR_DIM;
    if ((uint32_t)w * (uint32_t)h > 44000000u)
        return SWJ_ERR_DIM;
    if (nc != 1 && nc != 3) return SWJ_ERR_UNSUP;
    if (len != 8 + nc * 3) return SWJ_ERR_FORMAT;

    d->width = (uint32_t)w;
    d->height = (uint32_t)h;
    d->num_comp = (uint8_t)nc;
    d->max_h = 1u;
    d->max_v = 1u;

    for (i = 0; i < nc; i++) {
        int id = dec_get_byte(d);
        int sf = dec_get_byte(d);
        int qt = dec_get_byte(d);
        uint8_t hs, vs;
        if (id < 0 || sf < 0 || qt < 0 || qt >= 4) return SWJ_ERR_FORMAT;
        hs = (uint8_t)((sf >> 4) & 0x0f);
        vs = (uint8_t)(sf & 0x0f);
        if (hs == 0u || vs == 0u || hs > 2u || vs > 2u) return SWJ_ERR_UNSUP;
        if (i > 0 && (hs != 1u || vs != 1u)) return SWJ_ERR_UNSUP;
        d->comp[i].id = (uint8_t)id;
        d->comp[i].h_samp = hs;
        d->comp[i].v_samp = vs;
        d->comp[i].q_idx = (uint8_t)qt;
        if (hs > d->max_h) d->max_h = hs;
        if (vs > d->max_v) d->max_v = vs;
    }
    return SWJ_OK;
}

static int dec_parse_sos(struct swj_dec *d)
{
    int len = dec_read_be16(d);
    int ns, i, ss, se, ah_al;
    if (len < 6) return SWJ_ERR_FORMAT;
    ns = dec_get_byte(d);
    if (ns != (int)d->num_comp || len != 6 + ns * 2) return SWJ_ERR_UNSUP;
    for (i = 0; i < ns; i++) {
        int id = dec_get_byte(d);
        int td_ta = dec_get_byte(d);
        int c, td, ta;
        if (id < 0 || td_ta < 0) return SWJ_ERR_FORMAT;
        td = (td_ta >> 4) & 0x0f;
        ta = td_ta & 0x0f;
        if (td >= 4 || ta >= 4) return SWJ_ERR_FORMAT;
        for (c = 0; c < (int)d->num_comp; c++) {
            if (d->comp[c].id == (uint8_t)id) {
                d->comp[c].dc_idx = (uint8_t)td;
                d->comp[c].ac_idx = (uint8_t)ta;
                break;
            }
        }
    }
    ss = dec_get_byte(d);
    se = dec_get_byte(d);
    ah_al = dec_get_byte(d);
    if (ss != 0 || se != 63 || ah_al != 0) return SWJ_ERR_UNSUP;
    return SWJ_OK;
}

static int dec_decode_block(struct swj_dec *d, int comp_idx, uint8_t *out, uint32_t stride)
{
    struct swj_comp *c = &d->comp[comp_idx];
    const struct swj_huff_dec *hdc = &d->hdc[c->dc_idx];
    const struct swj_huff_dec *hac = &d->hac[c->ac_idx];
    const int32_t *qt = d->qtab[c->q_idx];
    int32_t *blk = d->blk;
    uint32_t bit_buf = d->bit_buf;
    int bit_cnt = d->bit_cnt;
    const uint8_t *bp = d->buf + d->buf_pos;
    const uint8_t *bp_end = d->buf + d->buf_len;
    uint8_t col_mask = 1u;
    int32_t dc_val;
    int s, rs, k;

    s = dec_huff_fast(d, hdc, &bit_buf, &bit_cnt, &bp, bp_end);
    if (s < 0 || s > 11) return SWJ_ERR_FORMAT;
    c->dc_pred += dec_ext_fast(d, s, &bit_buf, &bit_cnt, &bp, bp_end);
    dc_val = c->dc_pred * qt[0];

    /* Peek first AC symbol: DC-only blocks skip IDCT completely */
    rs = dec_huff_fast(d, hac, &bit_buf, &bit_cnt, &bp, bp_end);
    if (rs < 0) return SWJ_ERR_FORMAT;
    if (rs == 0) {
        uint8_t dc = clamp_u8(DESCALE(dc_val, 3) + 128);
        uint32_t i;
        d->bit_buf = bit_buf;
        d->bit_cnt = bit_cnt;
        d->buf_pos = (uint32_t)(bp - d->buf);
        if (((((uintptr_t)out) | stride) & 3u) == 0u) {
            uint32_t w = (uint32_t)dc | ((uint32_t)dc << 8) |
                         ((uint32_t)dc << 16) | ((uint32_t)dc << 24);
            for (i = 0u; i < 8u; i++, out += stride) {
                uint32_t *op = (uint32_t *)out;
                op[0] = w;
                op[1] = w;
            }
        } else {
            for (i = 0u; i < 8u; i++, out += stride) {
                out[0] = dc; out[1] = dc; out[2] = dc; out[3] = dc;
                out[4] = dc; out[5] = dc; out[6] = dc; out[7] = dc;
            }
        }
        return SWJ_OK;
    }

    blk[0] = dc_val;
    k = 1;
    for (;;) {
        int run = (rs >> 4) & 0x0f;
        int sz  = rs & 0x0f;
        if (sz == 0) {
            if (run == 15) {
                k += 16;
            } else {
                break;
            }
        } else {
            k += run;
            if (k >= 64) return SWJ_ERR_FORMAT;
            {
                int pos = g_zigzag[k];
                blk[pos] = dec_ext_fast(d, sz, &bit_buf, &bit_cnt, &bp, bp_end) * qt[pos];
                col_mask |= (uint8_t)(1u << (pos & 7));
            }
            k++;
        }
        if (k >= 64) break;
        rs = dec_huff_fast(d, hac, &bit_buf, &bit_cnt, &bp, bp_end);
        if (rs < 0) return SWJ_ERR_FORMAT;
        if (rs == 0) break; /* EOB */
    }

    d->bit_buf = bit_buf;
    d->bit_cnt = bit_cnt;
    d->buf_pos = (uint32_t)(bp - d->buf);
    /* idct_8x8_int_clear zeroes every column marked in col_mask so blk stays all-zero! */
    idct_8x8_int_clear(blk, col_mask, out, stride);
    return SWJ_OK;
}

static void dec_handle_restart(struct swj_dec *d)
{
    int i;
    d->bit_buf = 0u;
    d->bit_cnt = 0;
    for (i = 0; i < 3; i++) d->comp[i].dc_pred = 0;

    if (d->marker >= 0xd0u && d->marker <= 0xd7u) {
        d->marker = 0u;
        return;
    }
    if (d->marker != 0u)
        return;
    /* Advance to next RST marker if decoder stopped just before 0xFF 0xDn */
    for (;;) {
        int c = dec_get_byte(d);
        if (c < 0) return;
        if (c == 0xff) {
            int c2;
            do {
                c2 = dec_get_byte(d);
            } while (c2 == 0xff);
            if (c2 >= 0xd0 && c2 <= 0xd7)
                return;
            if (c2 == 0xd9) {
                d->marker = 0xd9u;
                return;
            }
        }
    }
}

int swj_decode_stream(swj_read_fn read_fn, void *read_ctx,
                      swj_row_cb_fn row_cb, void *row_ctx,
                      uint8_t *exif_buf, uint32_t exif_cap,
                      struct swj_dec_info *out_info)
{
    struct swj_dec *d = &g_dec;
    uint32_t mcu_w, mcu_h, mcus_x, mcus_y, c_stride;
    uint32_t mx, my, mcu_cnt = 0u;
    uint32_t exif_len = 0u;
    int got_sof = 0, got_sos = 0, rc = SWJ_OK;
    int b1, b2;

    if (!read_fn || !row_cb) return SWJ_ERR_FORMAT;
    swj_zmem(d, sizeof(*d));
    d->read_fn = read_fn;
    d->read_ctx = read_ctx;

    b1 = dec_get_byte(d);
    b2 = dec_get_byte(d);
    if (b1 != 0xff || b2 != 0xd8) return SWJ_ERR_FORMAT;

    /* Header marker loop */
    while (!got_sos) {
        int m;
        do {
            m = dec_get_byte(d);
            if (m < 0) return d->io_err ? SWJ_ERR_IO : SWJ_ERR_FORMAT;
        } while (m != 0xff);
        do {
            m = dec_get_byte(d);
            if (m < 0) return d->io_err ? SWJ_ERR_IO : SWJ_ERR_FORMAT;
        } while (m == 0xff);

        if (m == 0xd9) return SWJ_ERR_FORMAT;
        if (m == 0x01 || (m >= 0xd0 && m <= 0xd7)) continue;

        if (m == 0xc0 || m == 0xc1) {
            rc = dec_parse_sof(d);
            if (rc != SWJ_OK) return rc;
            got_sof = 1;
        } else if (m == 0xc4) {
            rc = dec_parse_dht(d);
            if (rc != SWJ_OK) return rc;
        } else if (m == 0xdb) {
            rc = dec_parse_dqt(d);
            if (rc != SWJ_OK) return rc;
        } else if (m == 0xdd) {
            int len = dec_read_be16(d);
            int dri = dec_read_be16(d);
            if (len != 4 || dri < 0) return SWJ_ERR_FORMAT;
            d->restart_interval = (uint16_t)dri;
        } else if (m == 0xda) {
            if (!got_sof) return SWJ_ERR_FORMAT;
            rc = dec_parse_sos(d);
            if (rc != SWJ_OK) return rc;
            got_sos = 1;
        } else if (m == 0xe1 && exif_buf && exif_cap > 0u && exif_len == 0u) {
            int len = dec_read_be16(d);
            if (len < 2) return SWJ_ERR_FORMAT;
            uint32_t plen = (uint32_t)(len - 2);
            if (plen >= 6u && plen <= exif_cap) {
                if (dec_read_bytes(d, exif_buf, plen) != 0) return SWJ_ERR_IO;
                if (exif_buf[0] == 'E' && exif_buf[1] == 'x' && exif_buf[2] == 'i' &&
                    exif_buf[3] == 'f' && exif_buf[4] == 0u && exif_buf[5] == 0u) {
                    exif_len = plen;
                }
            } else {
                if (dec_skip(d, plen) != 0) return SWJ_ERR_IO;
            }
        } else if (m == 0xc2) {
            return SWJ_ERR_UNSUP; /* Progressive JPEG not supported */
        } else {
            int len = dec_read_be16(d);
            if (len < 2) return SWJ_ERR_FORMAT;
            if (dec_skip(d, (uint32_t)(len - 2)) != 0) return SWJ_ERR_IO;
        }
    }

    /* Validate referenced tables */
    {
        uint32_t c;
        for (c = 0u; c < d->num_comp; c++) {
            if (!d->qvalid[d->comp[c].q_idx] ||
                !d->hdc[d->comp[c].dc_idx].valid ||
                !d->hac[d->comp[c].ac_idx].valid)
                return SWJ_ERR_FORMAT;
        }
    }

    mcu_w = (uint32_t)d->max_h * 8u;
    mcu_h = (uint32_t)d->max_v * 8u;
    mcus_x = (d->width + mcu_w - 1u) >> ((d->max_h == 2u) ? 4u : 3u);
    mcus_y = (d->height + mcu_h - 1u) >> ((d->max_v == 2u) ? 4u : 3u);
    c_stride = (d->width + 1u) >> 1;

    if (out_info) {
        out_info->width = d->width;
        out_info->height = d->height;
        out_info->num_comp = d->num_comp;
        out_info->h_samp0 = d->comp[0].h_samp;
        out_info->v_samp0 = d->comp[0].v_samp;
        out_info->pad = 0u;
        out_info->exif_len = exif_len;
        out_info->dri = d->restart_interval;
        out_info->pad2 = 0u;
    }

    uint32_t rst_left = d->restart_interval;
    for (my = 0u; my < mcus_y; my++) {
        uint32_t y_top = my * mcu_h;
        uint32_t rows = d->height - y_top;
        if (rows > mcu_h) rows = mcu_h;

        for (mx = 0u; mx < mcus_x; mx++) {
            uint32_t x_base = mx * mcu_w;
            uint32_t cx_base = x_base >> 1;
            uint32_t bx, by;

            if (d->restart_interval > 0u) {
                if (rst_left == 0u) {
                    dec_handle_restart(d);
                    rst_left = d->restart_interval;
                }
                rst_left--;
            }
            (void)mcu_cnt;

            /* Decode luminance blocks into g_row_y */
            for (by = 0u; by < d->comp[0].v_samp; by++) {
                for (bx = 0u; bx < d->comp[0].h_samp; bx++) {
                    uint32_t px = x_base + bx * 8u;
                    uint32_t py = by * 8u;
                    if (px + 8u <= SWJ_MAX_WIDTH) {
                        rc = dec_decode_block(d, 0, g_row_y + py * d->width + px, d->width);
                    } else {
                        rc = dec_decode_block(d, 0, g_tmp_c, 8u);
                        if (rc == SWJ_OK && px < d->width) {
                            uint32_t rr, cc, cw = d->width - px;
                            for (rr = 0u; rr < 8u; rr++)
                                for (cc = 0u; cc < cw; cc++)
                                    g_row_y[(py + rr) * d->width + px + cc] = g_tmp_c[rr * 8u + cc];
                        }
                    }
                    if (rc != SWJ_OK) return rc;
                }
            }

            if (d->num_comp == 1u) {
                /* Grayscale -> neutral chroma 128 */
                uint32_t rr, cc, cw = (d->width > x_base) ? ((d->width - x_base < mcu_w) ? (d->width - x_base) : mcu_w) : 0u;
                uint32_t hcw = (cw + 1u) >> 1;
                for (rr = 0u; rr < rows; rr++) {
                    uint8_t *cb = g_row_cb + rr * c_stride + cx_base;
                    uint8_t *cr = g_row_cr + rr * c_stride + cx_base;
                    for (cc = 0u; cc < hcw; cc++) { cb[cc] = 128u; cr[cc] = 128u; }
                }
            } else {
                uint32_t ci;
                for (ci = 1u; ci <= 2u; ci++) {
                    uint8_t *dst_c = (ci == 1u) ? g_row_cb : g_row_cr;
                    if (d->max_h == 2u && d->max_v == 1u) {
                        /* Native 4:2:2: 8x8 chroma block maps 1:1 into 4:2:2 strip */
                        if (cx_base + 8u <= c_stride) {
                            rc = dec_decode_block(d, (int)ci, dst_c + cx_base, c_stride);
                        } else {
                            rc = dec_decode_block(d, (int)ci, g_tmp_c, 8u);
                            if (rc == SWJ_OK && cx_base < c_stride) {
                                uint32_t rr, cc, cw = c_stride - cx_base;
                                for (rr = 0u; rr < 8u; rr++)
                                    for (cc = 0u; cc < cw; cc++)
                                        dst_c[rr * c_stride + cx_base + cc] = g_tmp_c[rr * 8u + cc];
                            }
                        }
                        if (rc != SWJ_OK) return rc;
                    } else if (d->max_h == 2u && d->max_v == 2u) {
                        /* 4:2:0 -> duplicate each chroma row vertically to 4:2:2 */
                        uint32_t rr, cc, cw = (cx_base + 8u <= c_stride) ? 8u : (c_stride > cx_base ? c_stride - cx_base : 0u);
                        rc = dec_decode_block(d, (int)ci, g_tmp_c, 8u);
                        if (rc != SWJ_OK) return rc;
                        for (rr = 0u; rr < 8u; rr++) {
                            uint8_t *r0 = dst_c + (rr * 2u) * c_stride + cx_base;
                            uint8_t *r1 = r0 + c_stride;
                            const uint8_t *s = g_tmp_c + rr * 8u;
                            for (cc = 0u; cc < cw; cc++) {
                                uint8_t v = s[cc];
                                r0[cc] = v;
                                r1[cc] = v;
                            }
                        }
                    } else if (d->max_h == 1u && d->max_v == 1u) {
                        /* 4:4:4 -> average horizontal pairs to 4:2:2 */
                        uint32_t rr, cc;
                        rc = dec_decode_block(d, (int)ci, g_tmp_c, 8u);
                        if (rc != SWJ_OK) return rc;
                        for (rr = 0u; rr < 8u; rr++) {
                            uint8_t *r0 = dst_c + rr * c_stride + cx_base;
                            const uint8_t *s = g_tmp_c + rr * 8u;
                            for (cc = 0u; cc < 4u && cx_base + cc < c_stride; cc++)
                                r0[cc] = (uint8_t)(((uint32_t)s[cc * 2u] + (uint32_t)s[cc * 2u + 1u] + 1u) >> 1);
                        }
                    } else {
                        return SWJ_ERR_UNSUP;
                    }
                }
            }
        }

        rc = row_cb(row_ctx, y_top, rows, d->width, g_row_y, g_row_cb, g_row_cr);
        if (rc != 0) return SWJ_ERR_ABORT;
    }

    return SWJ_OK;
}

/* =========================================================================
 * Streaming Encoder State (SOF0 YCbCr 4:2:2, fixed-point reciprocal quant)
 * ========================================================================= */
struct swj_huff_enc {
    uint16_t code[256];
    uint8_t  size[256];
};

struct swj_enc {
    swj_write_fn write_fn;
    void        *write_ctx;
    uint8_t      buf[SWJ_IO_BUF_BYTES];
    uint32_t     buf_pos;
    int          io_err;
    uint32_t     bit_buf;
    int          bit_cnt;

    uint8_t  q_luma[64];
    uint8_t  q_chroma[64];
    uint32_t q_luma_recip[64];    /* fixed-point: round((1<<15) / q) */
    uint32_t q_chroma_recip[64];
    struct swj_huff_enc dc_y, ac_y, dc_c, ac_c;
    int32_t  dc_pred[3];
    int32_t  blk[64];
    uint8_t  pad_blk[64];
};

static struct swj_enc g_enc;

static void enc_flush(struct swj_enc *e)
{
    if (e->buf_pos == 0u || e->io_err) return;
    if (e->write_fn(e->write_ctx, e->buf, e->buf_pos) != (int)e->buf_pos)
        e->io_err = 1;
    e->buf_pos = 0u;
}

static inline void enc_put_byte(struct swj_enc *e, uint8_t b)
{
    e->buf[e->buf_pos++] = b;
    if (e->buf_pos == SWJ_IO_BUF_BYTES)
        enc_flush(e);
}

static void enc_put_bytes(struct swj_enc *e, const uint8_t *src, uint32_t n)
{
    while (n > 0u && !e->io_err) {
        uint32_t space = SWJ_IO_BUF_BYTES - e->buf_pos;
        uint32_t take = (n < space) ? n : space;
        swj_cmem(e->buf + e->buf_pos, src, take);
        e->buf_pos += take;
        src += take;
        n -= take;
        if (e->buf_pos == SWJ_IO_BUF_BYTES)
            enc_flush(e);
    }
}

static inline void enc_put_be16(struct swj_enc *e, uint16_t v)
{
    enc_put_byte(e, (uint8_t)(v >> 8));
    enc_put_byte(e, (uint8_t)(v & 0xffu));
}

static inline void enc_put_bits(struct swj_enc *e, uint32_t bits, int n)
{
    e->bit_buf = (e->bit_buf << n) | (bits & ((1u << n) - 1u));
    e->bit_cnt += n;
    while (e->bit_cnt >= 8) {
        uint8_t b = (uint8_t)(e->bit_buf >> (e->bit_cnt - 8));
        e->bit_cnt -= 8;
        enc_put_byte(e, b);
        if (b == 0xffu)
            enc_put_byte(e, 0x00u);
    }
}

static void enc_flush_bits(struct swj_enc *e)
{
    if (e->bit_cnt > 0) {
        int pad = 8 - e->bit_cnt;
        enc_put_bits(e, (1u << pad) - 1u, pad);
    }
    e->bit_buf = 0u;
    e->bit_cnt = 0;
}

static void enc_build_huff(struct swj_huff_enc *ht, const uint8_t bits[16], const uint8_t *vals)
{
    uint32_t code = 0u, p = 0u;
    int len, j;
    swj_zmem(ht, sizeof(*ht));
    for (len = 1; len <= 16; len++) {
        for (j = 0; j < (int)bits[len - 1]; j++) {
            uint8_t sym = vals[p++];
            ht->code[sym] = (uint16_t)code;
            ht->size[sym] = (uint8_t)len;
            code++;
        }
        code <<= 1;
    }
}

static inline int bit_size_u(uint32_t v)
{
    return v ? (32 - __builtin_clz(v)) : 0;
}

static void enc_encode_block(struct swj_enc *e, const uint8_t *src, uint32_t stride,
                             int comp_idx, const uint32_t *q_recip,
                             const struct swj_huff_enc *hdc,
                             const struct swj_huff_enc *hac)
{
    int32_t *blk = e->blk;
    int32_t qval[64];
    int32_t dc, diff, last_nz = 0, i, run;

    fdct_8x8_int(src, stride, blk);

    /* Fixed-point signed rounding division by q: (|x| * recip + (1<<14)) >> 15 */
    for (i = 0; i < 64; i++) {
        int32_t x = blk[g_zigzag[i]];
        int32_t ax = (x < 0) ? -x : x;
        int32_t q = (int32_t)(((uint32_t)ax * q_recip[i] + 16384u) >> 15);
        qval[i] = (x < 0) ? -q : q;
    }

    dc = qval[0];
    diff = dc - e->dc_pred[comp_idx];
    e->dc_pred[comp_idx] = dc;
    if (diff == 0) {
        enc_put_bits(e, hdc->code[0], hdc->size[0]);
    } else {
        int32_t ad = (diff < 0) ? -diff : diff;
        int s = bit_size_u((uint32_t)ad);
        uint32_t bits = (diff < 0) ? (uint32_t)(diff - 1) : (uint32_t)diff;
        enc_put_bits(e, hdc->code[s], hdc->size[s]);
        enc_put_bits(e, bits, s);
    }

    for (i = 63; i > 0; i--) {
        if (qval[i] != 0) { last_nz = i; break; }
    }

    run = 0;
    for (i = 1; i <= last_nz; i++) {
        int32_t v = qval[i];
        if (v == 0) {
            run++;
        } else {
            while (run >= 16) {
                enc_put_bits(e, hac->code[0xf0], hac->size[0xf0]);
                run -= 16;
            }
            {
                int32_t av = (v < 0) ? -v : v;
                int s = bit_size_u((uint32_t)av);
                uint8_t rs = (uint8_t)((run << 4) | s);
                uint32_t bits = (v < 0) ? (uint32_t)(v - 1) : (uint32_t)v;
                enc_put_bits(e, hac->code[rs], hac->size[rs]);
                enc_put_bits(e, bits, s);
                run = 0;
            }
        }
    }
    if (last_nz < 63)
        enc_put_bits(e, hac->code[0x00], hac->size[0x00]);
}

static void enc_make_qtable(uint8_t out_zz[64], uint32_t out_recip[64],
                            const uint8_t base_nat[64], int quality)
{
    uint32_t scale;
    int i;
    if (quality < 1) quality = 1;
    if (quality > 100) quality = 100;
    scale = (quality < 50) ? swj_udiv(5000u, (uint32_t)quality) : (uint32_t)(200 - quality * 2);
    for (i = 0; i < 64; i++) {
        uint32_t q = swj_udiv((uint32_t)base_nat[g_zigzag[i]] * scale + 50u, 100u);
        if (q < 1u) q = 1u;
        if (q > 255u) q = 255u;
        out_zz[i] = (uint8_t)q;
        out_recip[i] = swj_udiv(32768u + (q >> 1), q);
    }
}

static void enc_write_dht(struct swj_enc *e, uint8_t tc_th,
                          const uint8_t bits[16], const uint8_t *vals, uint16_t nvals)
{
    enc_put_be16(e, 0xffc4u);
    enc_put_be16(e, (uint16_t)(2u + 1u + 16u + nvals));
    enc_put_byte(e, tc_th);
    enc_put_bytes(e, bits, 16u);
    enc_put_bytes(e, vals, nvals);
}

static void enc_extract_block_padded(uint8_t out[64], const uint8_t *plane,
                                     uint32_t w, uint32_t h, uint32_t stride,
                                     uint32_t x0, uint32_t y0)
{
    uint32_t r, c;
    for (r = 0u; r < 8u; r++) {
        uint32_t ry = y0 + r;
        const uint8_t *row;
        if (ry >= h) ry = h - 1u;
        row = plane + ry * stride;
        for (c = 0u; c < 8u; c++) {
            uint32_t rx = x0 + c;
            if (rx >= w) rx = w - 1u;
            out[r * 8u + c] = row[rx];
        }
    }
}

static void enc_emit_header(struct swj_enc *e, uint32_t width, uint32_t height,
                            uint16_t dri_mcus,
                            const uint8_t *exif_buf, uint32_t exif_len)
{
    /* SOI */
    enc_put_be16(e, 0xffd8u);

    /* APP1 EXIF or minimal JFIF APP0 */
    if (exif_buf && exif_len >= 6u && exif_len <= 65533u) {
        enc_put_be16(e, 0xffe1u);
        enc_put_be16(e, (uint16_t)(exif_len + 2u));
        enc_put_bytes(e, exif_buf, exif_len);
    } else {
        static const uint8_t jfif[18] = {
            0xff, 0xe0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0x00,
            0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00
        };
        enc_put_bytes(e, jfif, sizeof(jfif));
    }

    /* DQT */
    enc_put_be16(e, 0xffdbu);
    enc_put_be16(e, 67u);
    enc_put_byte(e, 0x00u);
    enc_put_bytes(e, e->q_luma, 64u);

    enc_put_be16(e, 0xffdbu);
    enc_put_be16(e, 67u);
    enc_put_byte(e, 0x01u);
    enc_put_bytes(e, e->q_chroma, 64u);

    /* Optional DRI (used for dual-core parallel RST0 split encoding) */
    if (dri_mcus > 0u) {
        enc_put_be16(e, 0xffddu);
        enc_put_be16(e, 4u);
        enc_put_be16(e, dri_mcus);
    }

    /* SOF0: 8-bit baseline YCbCr 4:2:2 (Y:2x1, Cb:1x1, Cr:1x1) */
    enc_put_be16(e, 0xffc0u);
    enc_put_be16(e, 17u);
    enc_put_byte(e, 8u);
    enc_put_be16(e, (uint16_t)height);
    enc_put_be16(e, (uint16_t)width);
    enc_put_byte(e, 3u);
    enc_put_byte(e, 1u); enc_put_byte(e, 0x21u); enc_put_byte(e, 0u);
    enc_put_byte(e, 2u); enc_put_byte(e, 0x11u); enc_put_byte(e, 1u);
    enc_put_byte(e, 3u); enc_put_byte(e, 0x11u); enc_put_byte(e, 1u);

    /* DHT */
    enc_write_dht(e, 0x00u, g_dc_luma_bits,   g_dc_luma_val,   sizeof(g_dc_luma_val));
    enc_write_dht(e, 0x10u, g_ac_luma_bits,   g_ac_luma_val,   sizeof(g_ac_luma_val));
    enc_write_dht(e, 0x01u, g_dc_chroma_bits, g_dc_chroma_val, sizeof(g_dc_chroma_val));
    enc_write_dht(e, 0x11u, g_ac_chroma_bits, g_ac_chroma_val, sizeof(g_ac_chroma_val));

    /* SOS */
    enc_put_be16(e, 0xffdau);
    enc_put_be16(e, 12u);
    enc_put_byte(e, 3u);
    enc_put_byte(e, 1u); enc_put_byte(e, 0x00u);
    enc_put_byte(e, 2u); enc_put_byte(e, 0x11u);
    enc_put_byte(e, 3u); enc_put_byte(e, 0x11u);
    enc_put_byte(e, 0u); enc_put_byte(e, 63u); enc_put_byte(e, 0u);
}

static void enc_init_ctx(struct swj_enc *e, int quality, swj_write_fn write_fn, void *write_ctx)
{
    swj_zmem(e, sizeof(*e));
    e->write_fn = write_fn;
    e->write_ctx = write_ctx;
    enc_make_qtable(e->q_luma, e->q_luma_recip, g_std_luma_qt, quality);
    enc_make_qtable(e->q_chroma, e->q_chroma_recip, g_std_chroma_qt, quality);
    enc_build_huff(&e->dc_y, g_dc_luma_bits, g_dc_luma_val);
    enc_build_huff(&e->ac_y, g_ac_luma_bits, g_ac_luma_val);
    enc_build_huff(&e->dc_c, g_dc_chroma_bits, g_dc_chroma_val);
    enc_build_huff(&e->ac_c, g_ac_chroma_bits, g_ac_chroma_val);
}

int swj_enc_write_header(uint32_t width, uint32_t height, int quality,
                         uint16_t dri_mcus,
                         const uint8_t *exif_buf, uint32_t exif_len,
                         swj_write_fn write_fn, void *write_ctx)
{
    struct swj_enc *e = &g_enc;
    if (!write_fn || width == 0u || height == 0u ||
        width > SWJ_MAX_WIDTH || height > SWJ_MAX_HEIGHT)
        return SWJ_ERR_DIM;
    enc_init_ctx(e, quality, write_fn, write_ctx);
    enc_emit_header(e, width, height, dri_mcus, exif_buf, exif_len);
    enc_flush(e);
    return e->io_err ? SWJ_ERR_IO : SWJ_OK;
}

int swj_enc_encode_rows(struct swj_enc_slot *slot,
                        uint32_t width, uint32_t height,
                        uint32_t my_start, uint32_t my_end,
                        const uint8_t *y_plane, uint32_t y_stride,
                        const uint8_t *cb_plane, const uint8_t *cr_plane, uint32_t c_stride,
                        int quality,
                        uint32_t dri_rows, uint32_t rst_phase, int emit_eoi,
                        swj_write_fn write_fn, void *write_ctx)
{
    struct swj_enc *e = (struct swj_enc *)slot;
    uint32_t cw = (width + 1u) >> 1;
    uint32_t mcus_x = (width + 15u) >> 4;
    uint32_t mcus_y = (height + 7u) >> 3;
    uint32_t mx, my;
    uint32_t rows_in_rst = 0u;

    typedef char _swj_enc_size_chk[(sizeof(struct swj_enc) <= sizeof(struct swj_enc_slot)) ? 1 : -1];
    (void)sizeof(_swj_enc_size_chk);

    if (!e || !y_plane || !cb_plane || !cr_plane || !write_fn) return SWJ_ERR_FORMAT;
    if (width == 0u || height == 0u || width > SWJ_MAX_WIDTH || height > SWJ_MAX_HEIGHT)
        return SWJ_ERR_DIM;
    if (y_stride < width || c_stride < cw || my_start > my_end || my_end > mcus_y)
        return SWJ_ERR_FORMAT;

    enc_init_ctx(e, quality, write_fn, write_ctx);
    for (my = my_start; my < my_end; my++) {
        uint32_t y0 = my * 8u;
        int full_y = (y0 + 8u <= height);
        for (mx = 0u; mx < mcus_x; mx++) {
            uint32_t x0 = mx * 16u;
            uint32_t cx0 = mx * 8u;
            int full_x = (x0 + 16u <= width) && (cx0 + 8u <= cw);

            if (full_y && full_x) {
                enc_encode_block(e, y_plane + y0 * y_stride + x0,       y_stride, 0, e->q_luma_recip,   &e->dc_y, &e->ac_y);
                enc_encode_block(e, y_plane + y0 * y_stride + x0 + 8u,  y_stride, 0, e->q_luma_recip,   &e->dc_y, &e->ac_y);
                enc_encode_block(e, cb_plane + y0 * c_stride + cx0,     c_stride, 1, e->q_chroma_recip, &e->dc_c, &e->ac_c);
                enc_encode_block(e, cr_plane + y0 * c_stride + cx0,     c_stride, 2, e->q_chroma_recip, &e->dc_c, &e->ac_c);
            } else {
                enc_extract_block_padded(e->pad_blk, y_plane, width, height, y_stride, x0, y0);
                enc_encode_block(e, e->pad_blk, 8u, 0, e->q_luma_recip, &e->dc_y, &e->ac_y);
                enc_extract_block_padded(e->pad_blk, y_plane, width, height, y_stride, x0 + 8u, y0);
                enc_encode_block(e, e->pad_blk, 8u, 0, e->q_luma_recip, &e->dc_y, &e->ac_y);
                enc_extract_block_padded(e->pad_blk, cb_plane, cw, height, c_stride, cx0, y0);
                enc_encode_block(e, e->pad_blk, 8u, 1, e->q_chroma_recip, &e->dc_c, &e->ac_c);
                enc_extract_block_padded(e->pad_blk, cr_plane, cw, height, c_stride, cx0, y0);
                enc_encode_block(e, e->pad_blk, 8u, 2, e->q_chroma_recip, &e->dc_c, &e->ac_c);
            }
            if (e->io_err) return SWJ_ERR_IO;
        }
        rows_in_rst++;
        if (dri_rows > 0u && rows_in_rst == dri_rows && my + 1u < mcus_y) {
            enc_flush_bits(e);
            enc_put_be16(e, (uint16_t)(0xffd0u | (rst_phase & 7u)));
            rst_phase++;
            e->dc_pred[0] = 0;
            e->dc_pred[1] = 0;
            e->dc_pred[2] = 0;
            rows_in_rst = 0u;
        }
    }
    enc_flush_bits(e);
    if (emit_eoi)
        enc_put_be16(e, 0xffd9u);
    enc_flush(e);
    return e->io_err ? SWJ_ERR_IO : SWJ_OK;
}

int swj_encode_422_stream(uint32_t width, uint32_t height,
                          const uint8_t *y_plane, uint32_t y_stride,
                          const uint8_t *cb_plane, const uint8_t *cr_plane, uint32_t c_stride,
                          int quality,
                          const uint8_t *exif_buf, uint32_t exif_len,
                          swj_write_fn write_fn, void *write_ctx)
{
    struct swj_enc *e = &g_enc;
    uint32_t cw = (width + 1u) >> 1;
    uint32_t mcus_x = (width + 15u) >> 4;
    uint32_t mcus_y = (height + 7u) >> 3;
    uint32_t mx, my;

    if (!y_plane || !cb_plane || !cr_plane || !write_fn) return SWJ_ERR_FORMAT;
    if (width == 0u || height == 0u || width > SWJ_MAX_WIDTH || height > SWJ_MAX_HEIGHT)
        return SWJ_ERR_DIM;
    if (y_stride < width || c_stride < cw) return SWJ_ERR_FORMAT;

    enc_init_ctx(e, quality, write_fn, write_ctx);
    enc_emit_header(e, width, height, 0u, exif_buf, exif_len);
    if (e->io_err) return SWJ_ERR_IO;

    for (my = 0u; my < mcus_y; my++) {
        uint32_t y0 = my * 8u;
        int full_y = (y0 + 8u <= height);
        for (mx = 0u; mx < mcus_x; mx++) {
            uint32_t x0 = mx * 16u;
            uint32_t cx0 = mx * 8u;
            int full_x = (x0 + 16u <= width) && (cx0 + 8u <= cw);

            if (full_y && full_x) {
                enc_encode_block(e, y_plane + y0 * y_stride + x0,       y_stride, 0, e->q_luma_recip,   &e->dc_y, &e->ac_y);
                enc_encode_block(e, y_plane + y0 * y_stride + x0 + 8u,  y_stride, 0, e->q_luma_recip,   &e->dc_y, &e->ac_y);
                enc_encode_block(e, cb_plane + y0 * c_stride + cx0,     c_stride, 1, e->q_chroma_recip, &e->dc_c, &e->ac_c);
                enc_encode_block(e, cr_plane + y0 * c_stride + cx0,     c_stride, 2, e->q_chroma_recip, &e->dc_c, &e->ac_c);
            } else {
                enc_extract_block_padded(e->pad_blk, y_plane, width, height, y_stride, x0, y0);
                enc_encode_block(e, e->pad_blk, 8u, 0, e->q_luma_recip, &e->dc_y, &e->ac_y);
                enc_extract_block_padded(e->pad_blk, y_plane, width, height, y_stride, x0 + 8u, y0);
                enc_encode_block(e, e->pad_blk, 8u, 0, e->q_luma_recip, &e->dc_y, &e->ac_y);
                enc_extract_block_padded(e->pad_blk, cb_plane, cw, height, c_stride, cx0, y0);
                enc_encode_block(e, e->pad_blk, 8u, 1, e->q_chroma_recip, &e->dc_c, &e->ac_c);
                enc_extract_block_padded(e->pad_blk, cr_plane, cw, height, c_stride, cx0, y0);
                enc_encode_block(e, e->pad_blk, 8u, 2, e->q_chroma_recip, &e->dc_c, &e->ac_c);
            }
            if (e->io_err) return SWJ_ERR_IO;
        }
    }

    enc_flush_bits(e);
    enc_put_be16(e, 0xffd9u);
    enc_flush(e);
    return e->io_err ? SWJ_ERR_IO : SWJ_OK;
}

/* =========================================================================
 * Pure 32-bit Integer SWAR Plane Blend (NO NEON, NO float)
 * ========================================================================= */
#if !defined(__ARM_ARCH_7A__)
static inline uint32_t swar_add_sat_u8(uint32_t a, uint32_t b)
{
    uint32_t s = (a & 0x7f7f7f7fu) + (b & 0x7f7f7f7fu);
    uint32_t c = ((a & b) | ((a | b) & s)) & 0x80808080u;
    uint32_t sum = s ^ ((a ^ b) & 0x80808080u);
    uint32_t mask = (c >> 7) * 0xffu;
    return sum | mask;
}
#endif

void swj_blend_plane_swar(uint8_t *dst, const uint8_t *src, uint32_t len,
                          int mode, uint32_t weight_a)
{
    uint32_t i = 0u;

    /* Align dst to 4 bytes if needed */
    while (i < len && (((uintptr_t)(dst + i)) & 3u) != 0u) {
        uint32_t a = dst[i], b = src[i], r;
        switch (mode) {
        case SWJ_BLEND_ADD:     r = a + b; if (r > 255u) r = 255u; break;
        case SWJ_BLEND_SCREEN:  { uint32_t ia = 255u - a, ib = 255u - b, p = ia * ib; r = 255u - ((p + (p >> 8) + 1u) >> 8); break; }
        case SWJ_BLEND_LIGHTEN: r = (a > b) ? a : b; break;
        case SWJ_BLEND_DARKEN:  r = (a < b) ? a : b; break;
        default:                r = (weight_a == 128u) ? ((a + b + 1u) >> 1) : ((a * weight_a + b * (256u - weight_a) + 128u) >> 8); break;
        }
        dst[i] = (uint8_t)r;
        i++;
    }

    if (mode == SWJ_BLEND_AVERAGE && weight_a == 128u && (((uintptr_t)(src + i)) & 3u) == 0u) {
        /* 4-pixel-per-word average: 1-cycle ARMv7 uhadd8, or exact SWAR fallback */
        for (; i + 4u <= len; i += 4u) {
            uint32_t a = *(const uint32_t *)(dst + i);
            uint32_t b = *(const uint32_t *)(src + i);
#if defined(__ARM_ARCH_7A__)
            uint32_t res;
            __asm__("uhadd8 %0, %1, %2" : "=r"(res) : "r"(a), "r"(b));
            *(uint32_t *)(dst + i) = res;
#else
            *(uint32_t *)(dst + i) = (a & b) + (((a ^ b) & 0xfefefefeu) >> 1);
#endif
        }
    } else if (mode == SWJ_BLEND_ADD && (((uintptr_t)(src + i)) & 3u) == 0u) {
        for (; i + 4u <= len; i += 4u) {
            uint32_t a = *(const uint32_t *)(dst + i);
            uint32_t b = *(const uint32_t *)(src + i);
#if defined(__ARM_ARCH_7A__)
            uint32_t res;
            __asm__("uqadd8 %0, %1, %2" : "=r"(res) : "r"(a), "r"(b));
            *(uint32_t *)(dst + i) = res;
#else
            *(uint32_t *)(dst + i) = swar_add_sat_u8(a, b);
#endif
        }
    } else if (mode == SWJ_BLEND_LIGHTEN && (((uintptr_t)(src + i)) & 3u) == 0u) {
        for (; i + 4u <= len; i += 4u) {
            uint32_t a = *(const uint32_t *)(dst + i);
            uint32_t b = *(const uint32_t *)(src + i);
#if defined(__ARM_ARCH_7A__)
            uint32_t tmp, res;
            __asm__("usub8 %0, %2, %3\n\t"
                    "sel   %1, %2, %3"
                    : "=&r"(tmp), "=r"(res) : "r"(a), "r"(b) : "cc");
            *(uint32_t *)(dst + i) = res;
#else
            uint32_t a0 = a & 0xffu, b0 = b & 0xffu;
            uint32_t a1 = (a >> 8) & 0xffu, b1 = (b >> 8) & 0xffu;
            uint32_t a2 = (a >> 16) & 0xffu, b2 = (b >> 16) & 0xffu;
            uint32_t a3 = (a >> 24), b3 = (b >> 24);
            *(uint32_t *)(dst + i) =
                ((a0 > b0) ? a0 : b0) |
                (((a1 > b1) ? a1 : b1) << 8) |
                (((a2 > b2) ? a2 : b2) << 16) |
                (((a3 > b3) ? a3 : b3) << 24);
#endif
        }
    } else if (mode == SWJ_BLEND_DARKEN && (((uintptr_t)(src + i)) & 3u) == 0u) {
        for (; i + 4u <= len; i += 4u) {
            uint32_t a = *(const uint32_t *)(dst + i);
            uint32_t b = *(const uint32_t *)(src + i);
#if defined(__ARM_ARCH_7A__)
            uint32_t tmp, res;
            __asm__("usub8 %0, %2, %3\n\t"
                    "sel   %1, %3, %2"
                    : "=&r"(tmp), "=r"(res) : "r"(a), "r"(b) : "cc");
            *(uint32_t *)(dst + i) = res;
#else
            uint32_t a0 = a & 0xffu, b0 = b & 0xffu;
            uint32_t a1 = (a >> 8) & 0xffu, b1 = (b >> 8) & 0xffu;
            uint32_t a2 = (a >> 16) & 0xffu, b2 = (b >> 16) & 0xffu;
            uint32_t a3 = (a >> 24), b3 = (b >> 24);
            *(uint32_t *)(dst + i) =
                ((a0 < b0) ? a0 : b0) |
                (((a1 < b1) ? a1 : b1) << 8) |
                (((a2 < b2) ? a2 : b2) << 16) |
                (((a3 < b3) ? a3 : b3) << 24);
#endif
        }
    } else if (mode == SWJ_BLEND_SCREEN) {
        for (; i < len; i++) {
            uint32_t ia = 255u - dst[i];
            uint32_t ib = 255u - src[i];
            uint32_t p = ia * ib;
            dst[i] = (uint8_t)(255u - ((p + (p >> 8) + 1u) >> 8));
        }
        return;
    } else {
        uint32_t wb = 256u - weight_a;
        for (; i < len; i++)
            dst[i] = (uint8_t)(((uint32_t)dst[i] * weight_a + (uint32_t)src[i] * wb + 128u) >> 8);
        return;
    }

    /* Scalar tail */
    for (; i < len; i++) {
        uint32_t a = dst[i], b = src[i], r;
        switch (mode) {
        case SWJ_BLEND_ADD:     r = a + b; if (r > 255u) r = 255u; break;
        case SWJ_BLEND_LIGHTEN: r = (a > b) ? a : b; break;
        case SWJ_BLEND_DARKEN:  r = (a < b) ? a : b; break;
        default:                r = (a + b + 1u) >> 1; break;
        }
        dst[i] = (uint8_t)r;
    }
}
