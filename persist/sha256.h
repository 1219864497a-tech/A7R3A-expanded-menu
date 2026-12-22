/* Minimal freestanding SHA-256 for the offline persistence prototype.
 * No malloc, no libc, no platform headers beyond stdint/stddef.
 * Not constant-time; this is integrity against corruption, not a signature.
 */
#ifndef A7R3P_SHA256_H
#define A7R3P_SHA256_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t h[8];
    uint64_t total_bytes;
    uint32_t used;
    uint8_t  buf[64];
} a7r3p_sha256_ctx;

void a7r3p_sha256_init(a7r3p_sha256_ctx *ctx);
void a7r3p_sha256_update(a7r3p_sha256_ctx *ctx, const uint8_t *data, size_t len);
void a7r3p_sha256_final(a7r3p_sha256_ctx *ctx, uint8_t out[32]);
void a7r3p_sha256(const uint8_t *data, size_t len, uint8_t out[32]);

#ifdef __cplusplus
}
#endif

#endif /* A7R3P_SHA256_H */
