/* Plain C SHA-256 (FIPS 180-4).  Fixed state, no allocation, no libc. */
#include "sha256.h"

static const uint32_t a7r3p_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static uint32_t a7r3p_rotr(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32u - n));
}

static uint32_t a7r3p_rd32be(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void a7r3p_wr32be(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void a7r3p_block(a7r3p_sha256_ctx *ctx, const uint8_t block[64])
{
    uint32_t w[64];
    uint32_t a, b, c, d, e, f, g, h;
    unsigned i;

    for (i = 0; i < 16u; i++)
        w[i] = a7r3p_rd32be(block + 4u * i);
    for (i = 16u; i < 64u; i++) {
        uint32_t s0 = a7r3p_rotr(w[i - 15], 7) ^ a7r3p_rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = a7r3p_rotr(w[i - 2], 17) ^ a7r3p_rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    a = ctx->h[0]; b = ctx->h[1]; c = ctx->h[2]; d = ctx->h[3];
    e = ctx->h[4]; f = ctx->h[5]; g = ctx->h[6]; h = ctx->h[7];

    for (i = 0; i < 64u; i++) {
        uint32_t s1 = a7r3p_rotr(e, 6) ^ a7r3p_rotr(e, 11) ^ a7r3p_rotr(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + s1 + ch + a7r3p_k[i] + w[i];
        uint32_t s0 = a7r3p_rotr(a, 2) ^ a7r3p_rotr(a, 13) ^ a7r3p_rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }

    ctx->h[0] += a; ctx->h[1] += b; ctx->h[2] += c; ctx->h[3] += d;
    ctx->h[4] += e; ctx->h[5] += f; ctx->h[6] += g; ctx->h[7] += h;
}

void a7r3p_sha256_init(a7r3p_sha256_ctx *ctx)
{
    ctx->h[0] = 0x6a09e667u; ctx->h[1] = 0xbb67ae85u;
    ctx->h[2] = 0x3c6ef372u; ctx->h[3] = 0xa54ff53au;
    ctx->h[4] = 0x510e527fu; ctx->h[5] = 0x9b05688cu;
    ctx->h[6] = 0x1f83d9abu; ctx->h[7] = 0x5be0cd19u;
    ctx->total_bytes = 0u;
    ctx->used = 0u;
}

void a7r3p_sha256_update(a7r3p_sha256_ctx *ctx, const uint8_t *data, size_t len)
{
    ctx->total_bytes += (uint64_t)len;
    while (len > 0u) {
        uint32_t room = 64u - ctx->used;
        size_t take = (len < (size_t)room) ? len : (size_t)room;
        size_t i;
        for (i = 0; i < take; i++)
            ctx->buf[ctx->used + (uint32_t)i] = data[i];
        ctx->used += (uint32_t)take;
        data += take;
        len -= take;
        if (ctx->used == 64u) {
            a7r3p_block(ctx, ctx->buf);
            ctx->used = 0u;
        }
    }
}

void a7r3p_sha256_final(a7r3p_sha256_ctx *ctx, uint8_t out[32])
{
    uint64_t bits = ctx->total_bytes << 3;
    uint32_t used = ctx->used;
    unsigned i;

    ctx->buf[used++] = 0x80u;
    if (used > 56u) {
        while (used < 64u)
            ctx->buf[used++] = 0u;
        a7r3p_block(ctx, ctx->buf);
        used = 0u;
    }
    while (used < 56u)
        ctx->buf[used++] = 0u;
    for (i = 0; i < 8u; i++)
        ctx->buf[56u + i] = (uint8_t)(bits >> (56u - 8u * i));
    a7r3p_block(ctx, ctx->buf);

    for (i = 0; i < 8u; i++)
        a7r3p_wr32be(out + 4u * i, ctx->h[i]);
}

void a7r3p_sha256(const uint8_t *data, size_t len, uint8_t out[32])
{
    a7r3p_sha256_ctx ctx;
    a7r3p_sha256_init(&ctx);
    a7r3p_sha256_update(&ctx, data, len);
    a7r3p_sha256_final(&ctx, out);
}
