#ifndef A7R3_SW_JPEG_H
#define A7R3_SW_JPEG_H

#include <stdint.h>

/*
 * Pure-C, integer-only, freestanding streaming baseline JPEG codec & SWAR blender.
 *
 * Design constraints for Sony ILCE-7RM3 (CXD90045, -march=armv7-a -mfloat-abi=soft):
 *   - Zero NEON, zero float/double, zero libc/malloc dependency.
 *   - Streaming 64 KB read/write callbacks handle arbitrary JPEG sizes (36 MB+).
 *   - Outputs/consumes planar YCbCr 4:2:2 directly (no RGB round-trip overhead).
 *   - Captures APP1 (EXIF) segment up to 64 KB for metadata preservation.
 *   - Supports baseline SOF0/SOF1 8-bit 4:2:2, 4:2:0, 4:4:4, and grayscale input,
 *     including DRI/RST0..RST7 restart markers.
 */

#define SWJ_MAX_WIDTH       8192u
#define SWJ_MAX_HEIGHT      6144u
#define SWJ_EXIF_MAX_BYTES  65536u
#define SWJ_IO_BUF_BYTES    65536u

#define SWJ_OK              0
#define SWJ_ERR_IO         -1
#define SWJ_ERR_FORMAT     -2
#define SWJ_ERR_UNSUP      -3
#define SWJ_ERR_DIM        -4
#define SWJ_ERR_ABORT      -5

enum swj_blend_mode {
    SWJ_BLEND_AVERAGE = 0,
    SWJ_BLEND_ADD     = 1,
    SWJ_BLEND_SCREEN  = 2,
    SWJ_BLEND_LIGHTEN = 3,
    SWJ_BLEND_DARKEN  = 4,
    SWJ_BLEND_COUNT   = 5
};

typedef int (*swj_read_fn)(void *ctx, uint8_t *buf, uint32_t max_len);
typedef int (*swj_write_fn)(void *ctx, const uint8_t *buf, uint32_t len);

/*
 * Called once per MCU row (8 rows for 4:2:2/4:4:4/gray, 16 rows for 4:2:0).
 *   y_top    : first pixel row index (0..height-1)
 *   rows     : valid pixel rows in this strip (<= 16, clipped at image height)
 *   width    : image width in pixels
 *   y_plane  : rows * width bytes
 *   cb_plane : rows * ((width + 1) >> 1) bytes (4:2:2 planar)
 *   cr_plane : rows * ((width + 1) >> 1) bytes (4:2:2 planar)
 * Return 0 to continue, non-zero to abort decoding.
 */
typedef int (*swj_row_cb_fn)(void *ctx, uint32_t y_top, uint32_t rows, uint32_t width,
                             const uint8_t *y_plane,
                             const uint8_t *cb_plane,
                             const uint8_t *cr_plane);

struct swj_dec_info {
    uint32_t width;
    uint32_t height;
    uint8_t  num_comp;
    uint8_t  h_samp0;
    uint8_t  v_samp0;
    uint8_t  pad;
    uint32_t exif_len;
    uint16_t dri;
    uint16_t pad2;
};

/*
 * Decode a JPEG stream row-by-row into planar YCbCr 4:2:2 strips.
 * If exif_buf != NULL && exif_cap > 0, copies the first APP1 EXIF segment found.
 * Scratch buffers are kept static inside a7r3_sw_jpeg.c; NOT re-entrant (single worker).
 */
int swj_decode_stream(swj_read_fn read_fn, void *read_ctx,
                      swj_row_cb_fn row_cb, void *row_ctx,
                      uint8_t *exif_buf, uint32_t exif_cap,
                      struct swj_dec_info *out_info);

/*
 * Encode a planar YCbCr 4:2:2 image directly to a baseline SOF0 4:2:2 JPEG stream.
 *   y_plane, cb_plane, cr_plane : full planar buffers
 *   y_stride  : bytes per Y row (>= width)
 *   c_stride  : bytes per Cb/Cr row (>= (width + 1) >> 1)
 *   quality   : 1..100 (recommended: 85, 92, 96)
 *   exif_buf  : optional raw APP1 payload (starts with "Exif\0\0"), or NULL
 */
int swj_encode_422_stream(uint32_t width, uint32_t height,
                          const uint8_t *y_plane, uint32_t y_stride,
                          const uint8_t *cb_plane, const uint8_t *cr_plane, uint32_t c_stride,
                          int quality,
                          const uint8_t *exif_buf, uint32_t exif_len,
                          swj_write_fn write_fn, void *write_ctx);

/*
 * Dual-core friendly split-encode API (uses standard JPEG DRI + RST0..RST7):
 *   Write header (with dri_mcus > 0), encode two disjoint MCU-row ranges in parallel
 *   on separate encoder contexts, emit RST0 between halves, and finish with EOI.
 */
#define SWJ_ENC_CTX_WORDS 18000u /* holds struct swj_enc cleanly in .bss */
struct swj_enc_slot {
    uint32_t data[SWJ_ENC_CTX_WORDS];
};

int swj_enc_write_header(uint32_t width, uint32_t height, int quality,
                         uint16_t dri_mcus,
                         const uint8_t *exif_buf, uint32_t exif_len,
                         swj_write_fn write_fn, void *write_ctx);

int swj_enc_encode_rows(struct swj_enc_slot *slot,
                        uint32_t width, uint32_t height,
                        uint32_t my_start, uint32_t my_end,
                        const uint8_t *y_plane, uint32_t y_stride,
                        const uint8_t *cb_plane, const uint8_t *cr_plane, uint32_t c_stride,
                        int quality,
                        uint32_t dri_rows, uint32_t rst_phase, int emit_eoi,
                        swj_write_fn write_fn, void *write_ctx);

/*
 * Pure 32-bit integer SWAR in-place blend (no NEON, no float).
 * Blends src[0..len-1] into dst[0..len-1].
 * weight_a (0..256) is only used by SWJ_BLEND_AVERAGE (128 = exact 50/50 SWAR fast path).
 */
void swj_blend_plane_swar(uint8_t *dst, const uint8_t *src, uint32_t len,
                          int mode, uint32_t weight_a);

#endif /* A7R3_SW_JPEG_H */
