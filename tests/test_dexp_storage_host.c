/*
 * Host integration check for the double-exposure storage/codec primitives:
 * encode JPEG -> SD stream write (fsync/unlock) -> SD stream read ->
 * SW JPEG decode, plus DEXP_IDX.TXT whole-file write/read round-trip.
 *
 * The real a7r3_sd_file.c and a7r3_sw_jpeg.c are linked against a tiny fake
 * filesystem backend; no camera code runs.
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "a7r3_sd_file.h"
#include "a7r3_sw_jpeg.h"

#define W 64u
#define H 32u
#define CW ((W + 1u) / 2u)

static uint8_t Y[W * H], CB[CW * H], CR[CW * H];
static uint8_t DY[W * H], DCB[CW * H], DCR[CW * H];
static uint8_t jpg[65536];
static uint32_t jpg_len;

static int jpg_writer(void *ctx, const uint8_t *p, uint32_t n)
{
    (void)ctx;
    if (n > sizeof(jpg) - jpg_len)
        return -1;
    memcpy(jpg + jpg_len, p, n);
    jpg_len += n;
    return (int)n;
}

static int jpg_reader(void *ctx, uint8_t *p, uint32_t max_n)
{
    struct a7r3_sd_stream *s = (struct a7r3_sd_stream *)ctx;
    return a7r3_sd_stream_read(s, p, max_n);
}

static int jpg_row_cb(void *ctx, uint32_t y_top, uint32_t rows, uint32_t width,
                      const uint8_t *yp, const uint8_t *cbp, const uint8_t *crp)
{
    uint32_t r, x;
    (void)ctx;
    if (width != W || y_top + rows > H)
        return 1;
    for (r = 0u; r < rows; r++) {
        for (x = 0u; x < W; x++)
            DY[(y_top + r) * W + x] = yp[r * W + x];
        for (x = 0u; x < CW; x++) {
            DCB[(y_top + r) * CW + x] = cbp[r * CW + x];
            DCR[(y_top + r) * CW + x] = crp[r * CW + x];
        }
    }
    return 0;
}

/* ---- tiny fake filesystem backend (PrFILE2-style single SD drive) ---- */
struct ffile {
    char path[96];
    uint8_t data[65536];
    unsigned len;
    unsigned pos;
    int active;
};
struct fdrive {
    char mount;
    char letter;
    char dev[16];
    struct ffile files[8];
    int nfiles;
    int locks;
};

static struct fdrive g_drv;
static int g_locks, g_unlocks, g_fsyncs, g_active;
static int g_fails;

static void check(int ok, const char *what)
{
    if (!ok) {
        g_fails++;
        printf("FAIL %s\n", what);
    }
}

static unsigned mock_mount_drives(void) { return 1u << (unsigned)(g_drv.mount - 'A'); }

static int mock_open_drive(char drive, struct a7r3_sd_drive *out)
{
    if (drive != g_drv.mount || g_drv.locks != 0)
        return -1;
    g_drv.locks = 1;
    g_locks++;
    memset(out, 0, sizeof(*out));
    strncpy(out->dev_name, g_drv.dev, sizeof(out->dev_name) - 1u);
    out->path_letter = g_drv.letter;
    out->fs_type = 0u;
    out->drv = &g_drv;
    out->mutex = 1;
    return 0;
}

static void mock_close_drive(struct a7r3_sd_drive *d)
{
    (void)d;
    if (g_drv.locks != 1) {
        g_fails++;
        return;
    }
    g_drv.locks = 0;
    g_unlocks++;
}

static struct ffile *find_file(const char *path)
{
    int i;
    for (i = 0; i < g_drv.nfiles; i++) {
        if (strcmp(g_drv.files[i].path, path) == 0)
            return &g_drv.files[i];
    }
    return NULL;
}

static void *mock_fopen(struct a7r3_sd_drive *d, const char *path, const char *mode)
{
    struct ffile *f;
    (void)d;
    if (mode[0] == 'w') {
        f = find_file(path);
        if (!f) {
            if (g_drv.nfiles >= 8)
                return NULL;
            f = &g_drv.files[g_drv.nfiles++];
            memset(f, 0, sizeof(*f));
            strncpy(f->path, path, sizeof(f->path) - 1u);
        }
        f->len = 0u;
        f->pos = 0u;
    } else {
        f = find_file(path);
        if (!f)
            return NULL;
        f->pos = 0u;
    }
    f->active = 1;
    g_active++;
    return f;
}

static int mock_fread(void *fp, uint8_t *buf, uint32_t max_len, unsigned char tntfs)
{
    struct ffile *f = (struct ffile *)fp;
    unsigned n;
    (void)tntfs;
    if (!f || !f->active)
        return -1;
    n = f->len - f->pos;
    if (n > max_len)
        n = max_len;
    memcpy(buf, f->data + f->pos, n);
    f->pos += n;
    return (int)n;
}

static int mock_fwrite(void *fp, const uint8_t *buf, uint32_t len, unsigned char tntfs)
{
    struct ffile *f = (struct ffile *)fp;
    (void)tntfs;
    if (!f || !f->active || f->pos + len > sizeof(f->data))
        return -1;
    memcpy(f->data + f->pos, buf, len);
    f->pos += len;
    if (f->pos > f->len)
        f->len = f->pos;
    return (int)len;
}

static int mock_fseek(void *fp, uint32_t off, unsigned char tntfs)
{
    struct ffile *f = (struct ffile *)fp;
    (void)tntfs;
    if (!f || !f->active || off > f->len)
        return -1;
    f->pos = off;
    return 0;
}

static int mock_fclose(void *fp, unsigned char tntfs)
{
    struct ffile *f = (struct ffile *)fp;
    (void)tntfs;
    if (!f || !f->active)
        return -1;
    f->active = 0;
    f->pos = 0u;
    g_active--;
    return 0;
}

static int mock_fsync(void *fp, unsigned char tntfs)
{
    struct ffile *f = (struct ffile *)fp;
    (void)tntfs;
    if (!f || !f->active)
        return -1;
    g_fsyncs++;
    return 0;
}

static int mock_mkdir(struct a7r3_sd_drive *d, const char *path)
{
    (void)d;
    (void)path;
    return 0;
}

static const struct a7r3_sd_ops g_ops = {
    mock_mount_drives, mock_open_drive, mock_close_drive, mock_fopen,
    mock_fread, mock_fwrite, mock_fseek, mock_fclose, mock_fsync, mock_mkdir,
};

int main(void)
{
    struct a7r3_sd_stream s;
    struct swj_dec_info info;
    uint8_t out[256], idx[128];
    struct ffile *f;
    uint32_t x, y, i;
    unsigned long long err = 0;
    static const char *idx_text =
        "E:\\DCIM\\100MSDCF\\DXP_0001.JPG\n"
        "E:\\DCIM\\100MSDCF\\DXP_0002.JPG\n";
    int n, rc;

    memset(&g_drv, 0, sizeof(g_drv));
    g_drv.mount = 'C';
    g_drv.letter = 'C';
    strcpy(g_drv.dev, "/dev/mmcblk0");
    a7r3_sd_file_bind_ops(&g_ops);
    check(a7r3_sd_file_init() == 0, "bind_ops");

    /* Deterministic 64x32 planar 4:2:2 image. */
    for (y = 0u; y < H; y++) {
        for (x = 0u; x < W; x++) {
            Y[y * W + x] = (uint8_t)(24u + x * 3u + y);
            if ((x & 1u) == 0u) {
                CB[y * CW + x / 2u] = (uint8_t)(112u + y);
                CR[y * CW + x / 2u] = (uint8_t)(146u - y / 2u);
            }
        }
    }
    jpg_len = 0u;
    rc = swj_encode_422_stream(W, H, Y, W, CB, CR, CW, 92, 0, 0,
                               jpg_writer, 0);
    check(rc == SWJ_OK, "encode_ok");
    check(jpg_len > 100u && jpg[0] == 0xffu && jpg[1] == 0xd8u &&
          jpg[jpg_len - 2u] == 0xffu && jpg[jpg_len - 1u] == 0xd9u,
          "jpeg_soi_eoi");

    /* Stream write to a new DCIM file in chunks, close (fsync), then read back. */
    memset(&s, 0, sizeof(s));
    check(a7r3_sd_stream_open_write(&s, 'C',
                                    "C:\\DCIM\\100MSDCF\\DXP_0001.JPG",
                                    NULL) == 0, "stream_open_write");
    for (i = 0u; i < jpg_len; i += 113u) {
        uint32_t chunk = jpg_len - i;
        if (chunk > 113u)
            chunk = 113u;
        check(a7r3_sd_stream_write(&s, jpg + i, chunk) == (int)chunk,
              "stream_write_chunk");
    }
    a7r3_sd_stream_close(&s);
    check(g_drv.locks == 0 && g_active == 0, "write_balanced");
    check(g_fsyncs == 1, "write_fsync");
    f = find_file("C:\\DCIM\\100MSDCF\\DXP_0001.JPG");
    check(f != NULL && f->len == jpg_len &&
          memcmp(f->data, jpg, jpg_len) == 0, "written_bytes_match");

    memset(&s, 0, sizeof(s));
    check(a7r3_sd_stream_open_read(&s, 'C',
                                   "C:\\DCIM\\100MSDCF\\DXP_0001.JPG") == 0,
          "stream_open_read");
    memset(DY, 0, sizeof(DY));
    memset(DCB, 0, sizeof(DCB));
    memset(DCR, 0, sizeof(DCR));
    memset(&info, 0, sizeof(info));
    rc = swj_decode_stream(jpg_reader, &s, jpg_row_cb, NULL, NULL, 0u, &info);
    a7r3_sd_stream_close(&s);
    check(rc == SWJ_OK, "decode_from_sd_stream");
    check(info.width == W && info.height == H && info.num_comp == 3u,
          "decode_dims");
    check(g_drv.locks == 0 && g_active == 0, "read_balanced");
    for (i = 0u; i < W * H; i++) {
        int d = (int)DY[i] - (int)Y[i];
        if (d < 0) d = -d;
        err += (unsigned)d;
    }
    for (i = 0u; i < CW * H; i++) {
        int d = (int)DCB[i] - (int)CB[i];
        if (d < 0) d = -d;
        err += (unsigned)d;
        d = (int)DCR[i] - (int)CR[i];
        if (d < 0) d = -d;
        err += (unsigned)d;
    }
    check(err / (W * H + 2u * CW * H) <= 8u, "decode_mean_error");

    /* DEXP_IDX.TXT whole-file write/read round-trip. */
    n = a7r3_sd_file_write("A7R3EXT", "A7R3EXT\\DEXP_IDX.TXT",
                           (const uint8_t *)idx_text,
                           (unsigned)strlen(idx_text));
    check(n == (int)strlen(idx_text), "idx_write");
    memset(idx, 0, sizeof(idx));
    n = a7r3_sd_file_read("A7R3EXT\\DEXP_IDX.TXT", idx, sizeof(idx) - 1u);
    check(n == (int)strlen(idx_text), "idx_read_len");
    check(memcmp(idx, idx_text, strlen(idx_text)) == 0, "idx_bytes");
    check(g_drv.locks == 0 && g_active == 0, "idx_balanced");
    check(g_fsyncs == 2, "idx_fsync");

    memset(&s, 0, sizeof(s));
    check(a7r3_sd_stream_open_read(&s, 'C',
                                   "C:\\DCIM\\100MSDCF\\MISSING.JPG") == -1,
          "missing_open_fail");
    check(g_drv.locks == 0 && g_active == 0, "missing_balanced");
    check(a7r3_sd_file_read("A7R3EXT\\MISSING.TXT", out, sizeof(out)) == -1,
          "missing_read_fail");

    printf("dexp_storage_host checks_done fails=%d jpg_len=%u mean_err=%llu\n",
           g_fails, jpg_len, err / (W * H + 2u * CW * H));
    return g_fails == 0 ? 0 : 1;
}
