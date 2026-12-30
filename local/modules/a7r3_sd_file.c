#include "a7r3_sd_file.h"
#include <stddef.h>

#ifndef A7R3_SD_HOST_TEST
#include "a7r3_sys.h"
#endif

/*
 * SD read/write closure for the A7R3A port.
 *
 * Adapted from:
 *   V2.10 tag 48ea637 a7r3_shutter_sfx.c:
 *     a7r3_shutter_sfx_read_sd_file / a7r3_shutter_sfx_write_sd_file
 *     (whole-file read, dual-card update preference, A7R3EXT anchor
 *      preference, first-writable-card fallback)
 *   V2.10 tag 48ea637 a7r3_double_exp.c:
 *     streaming open/read/write/seek/close over libInfraFsys PrFILE2 and
 *     libInfraMediaCommon TNTFS.
 *
 * The helpers were extracted into a standalone, host-testable module instead
 * of replacing the locally verified shutter-sound module.  Only MMC/SD
 * drives are accepted; the internal nflash device is rejected before any
 * file operation.  Every drive open is paired with exactly one unlock.
 *
 * A7R3A fw1.00 (ILCE-7RM3A, build 37161_01.2021032401) symbol evidence:
 *   /lib/libInfraFsys.so
 *     SHA-256 0CC7CD1F4CCE3CBCC4359B3BE9781BFB361F8CF828EC53CB703BEE4A943E77C9
 *     dynsym st_value:
 *       fsys_GetDriveInfoFromPath 0x00016AF1, fsys_GetDeviceMutexId 0x00016A11,
 *       fsysDep_UnlockDevice 0x00024F09, fsysDep_SetContext 0x0002501D,
 *       Fsys_GetMountDrives 0x00017D71,
 *       pf2_fopen 0x0002CB85, pf2_fread 0x0002CC31, pf2_fwrite 0x0002CD75,
 *       pf2_fseek 0x0002CC49, pf2_fsync 0x0002CD55, pf2_mkdir 0x0002CF71,
 *       pf2_fclose 0x0002C9F9.
 *     .rel.plt JUMP_SLOT (fallback when libInfraMediaCommon is absent):
 *       mcmn_drv_tntfs_fopen 0x0006B698, mcmn_drv_tntfs_fread 0x0006B8B8,
 *       mcmn_drv_tntfs_fwrite 0x0006B9D0, mcmn_drv_tntfs_fseek 0x0006B7F4,
 *       mcmn_drv_tntfs_fclose 0x0006B7E4, mcmn_drv_tntfs_fsync_stream 0x0006BD90,
 *       mcmn_drv_tntfs_mkdir 0x0006BF34; PLT0 0x0000F920.
 *   /lib/libInfraMediaCommon.so (same n15 rootfs dump)
 *     SHA-256 B026875863016AE595844CC89F27BCCC709EFDABDDC60B413251CD9B402C79F1
 *     dynsym st_value (Thumb bit included):
 *       mcmn_drv_tntfs_fopen 0x0001AA89, mcmn_drv_tntfs_fread 0x0001AC6D,
 *       mcmn_drv_tntfs_fwrite 0x0001AD51, mcmn_drv_tntfs_fseek 0x0001AFE1,
 *       mcmn_drv_tntfs_fclose 0x0001ABB1, mcmn_drv_tntfs_fsync_stream 0x0001AEF5,
 *       mcmn_drv_tntfs_mkdir 0x0001A0A1.
 */

static void sd_zero(void *dst, unsigned n)
{
    uint8_t *p = (uint8_t *)dst;
    unsigned i;
    for (i = 0u; i < n; i++)
        p[i] = 0u;
}

static unsigned sd_strlen(const char *s)
{
    unsigned n = 0u;
    if (!s)
        return 0u;
    while (s[n])
        n++;
    return n;
}

static void sd_copy_cap(char *dst, const char *src, unsigned cap)
{
    unsigned i = 0u;
    if (!cap)
        return;
    while (i + 1u < cap && src && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int sd_mem_eq(const char *a, const char *b, unsigned n)
{
    unsigned i;
    for (i = 0u; i < n; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

static const struct a7r3_sd_ops *g_ops;

#define SD_FS_TNTFS_HW 0x10u

/* ---------------------------------------------------------------- production */

#ifndef A7R3_SD_HOST_TEST

/* A7R3A fw1.00 verified static offsets (see file header for ELF evidence). */
#define FSYS_GET_DRV_FROM_PATH   0x00016AF1UL
#define FSYS_GET_DEV_MUTEX_ID    0x00016A11UL
#define FSYS_UNLOCK_DEVICE       0x00024F09UL
#define FSYS_SET_CONTEXT         0x0002501DUL
#define FSYS_GET_MOUNT_DRIVES    0x00017D71UL
#define FSYS_PF2_FOPEN           0x0002CB85UL
#define FSYS_PF2_FREAD           0x0002CC31UL
#define FSYS_PF2_FWRITE          0x0002CD75UL
#define FSYS_PF2_FSEEK           0x0002CC49UL
#define FSYS_PF2_FSYNC           0x0002CD55UL
#define FSYS_PF2_MKDIR           0x0002CF71UL
#define FSYS_PF2_FCLOSE          0x0002C9F9UL
#define FSYS_TNTFS_FOPEN_GOT     0x0006B698UL
#define FSYS_TNTFS_FREAD_GOT     0x0006B8B8UL
#define FSYS_TNTFS_FWRITE_GOT    0x0006B9D0UL
#define FSYS_TNTFS_FSEEK_GOT     0x0006B7F4UL
#define FSYS_TNTFS_FCLOSE_GOT    0x0006B7E4UL
#define FSYS_TNTFS_FSYNC_GOT     0x0006BD90UL
#define FSYS_TNTFS_MKDIR_GOT     0x0006BF34UL
#define FSYS_PLT0_OFF            0x0000F920UL

#define MC_TNTFS_FOPEN           0x0001AA89UL
#define MC_TNTFS_FREAD           0x0001AC6DUL
#define MC_TNTFS_FWRITE          0x0001AD51UL
#define MC_TNTFS_FSEEK           0x0001AFE1UL
#define MC_TNTFS_FCLOSE          0x0001ABB1UL
#define MC_TNTFS_FSYNC_STREAM    0x0001AEF5UL
#define MC_TNTFS_MKDIR           0x0001A0A1UL

typedef int (*fsys_get_drv_fn)(const char *path, void **out_drv);
typedef int (*fsys_get_mutex_fn)(const void *dev_name);
typedef void (*fsys_unlock_dev_fn)(int mutex_id);
typedef void (*fsys_set_ctx_fn)(void *ctx);
typedef unsigned (*fsys_mount_drives_fn)(void);
typedef void *(*pf2_fopen_fn)(const char *path, const char *mode);
typedef uint32_t (*pf2_fread_fn)(void *buf, uint32_t sz, uint32_t cnt, void *fp);
typedef uint32_t (*pf2_fwrite_fn)(const void *buf, uint32_t sz, uint32_t cnt, void *fp);
typedef int (*pf2_fseek_fn)(void *fp, int64_t off, int whence);
typedef int (*pf2_fsync_fn)(void *fp);
typedef int (*pf2_mkdir_fn)(const char *path);
typedef int (*pf2_fclose_fn)(void *fp);
typedef void *(*tntfs_fopen_fn)(const char *path, const char *mode);
typedef int (*tntfs_fread_fn)(void *fp, void *buf, int len);
typedef int (*tntfs_fwrite_fn)(void *fp, const void *buf, int len);
typedef int (*tntfs_fseek_fn)(void *fp, int32_t off, int whence);
typedef int (*tntfs_fsync_fn)(void *fp);
typedef int (*tntfs_mkdir_fn)(const char *path, int mode);
typedef int (*tntfs_fclose_fn)(void *fp);

static fsys_get_drv_fn      g_fsys_get_drv;
static fsys_get_mutex_fn    g_fsys_get_mutex;
static fsys_unlock_dev_fn   g_fsys_unlock_dev;
static fsys_set_ctx_fn      g_fsys_set_ctx;
static fsys_mount_drives_fn g_fsys_mount_drives;
static pf2_fopen_fn         g_pf2_fopen;
static pf2_fread_fn         g_pf2_fread;
static pf2_fwrite_fn        g_pf2_fwrite;
static pf2_fseek_fn         g_pf2_fseek;
static pf2_fsync_fn         g_pf2_fsync;
static pf2_mkdir_fn         g_pf2_mkdir;
static pf2_fclose_fn        g_pf2_fclose;
static tntfs_fopen_fn       g_tntfs_fopen;
static tntfs_fread_fn       g_tntfs_fread;
static tntfs_fwrite_fn      g_tntfs_fwrite;
static tntfs_fseek_fn       g_tntfs_fseek;
static tntfs_fsync_fn       g_tntfs_fsync;
static tntfs_mkdir_fn       g_tntfs_mkdir;
static tntfs_fclose_fn      g_tntfs_fclose;

static void *sd_read_got(unsigned long base, unsigned long off)
{
    const volatile uint32_t *slot = (const volatile uint32_t *)(base + off);
    uintptr_t v;
    if (!base || !a7r3_pm_readable((const void *)slot, 4u))
        return NULL;
    v = (uintptr_t)(*slot);
    if (v == 0u || v == (uintptr_t)(base + FSYS_PLT0_OFF))
        return NULL;
    return (void *)v;
}

static int prod_tntfs_available(void)
{
    return g_tntfs_fopen && g_tntfs_fread && g_tntfs_fwrite &&
           g_tntfs_fseek && g_tntfs_fclose;
}

static unsigned prod_mount_drives(void)
{
    return g_fsys_mount_drives ? g_fsys_mount_drives() : 0u;
}

static int prod_open_drive(char drive, struct a7r3_sd_drive *out)
{
    char root[4];
    void *drv = NULL;
    int mtx;
    const uint32_t *st;
    const char *dev;
    unsigned char fs_type;
    char pf;
    void *ctx = NULL;
    unsigned i;

    if (!out || drive < 'A' || drive > 'Z')
        return -1;
    if (!g_fsys_get_drv || !g_fsys_get_mutex || !g_fsys_unlock_dev)
        return -1;

    root[0] = drive;
    root[1] = ':';
    root[2] = '\\';
    root[3] = '\0';
    if (g_fsys_get_drv(root, &drv) != 0 || !drv)
        return -1;
    if (!a7r3_pm_readable(drv, 0x980u))
        return -1;

    mtx = g_fsys_get_mutex((const void *)((const uint8_t *)drv + 0x954));
    st = *(const uint32_t *const *)((const uint8_t *)drv + 0x135c);
    dev = (const char *)drv + 0x954;
    if (!st || !a7r3_pm_readable(st, 4u) || ((*st) & 0x140u) != 0u ||
        !a7r3_pm_readable(dev, 8u) || !a7r3_bytes_eq(dev, "/dev/mmc", 8u)) {
        g_fsys_unlock_dev(mtx);
        return -1;
    }

    fs_type = *((const uint8_t *)drv + 0x920);
    if (fs_type == SD_FS_TNTFS_HW) {
        if (!prod_tntfs_available()) {
            g_fsys_unlock_dev(mtx);
            return -1;
        }
        pf = drive;
    } else {
        if (!g_fsys_set_ctx) {
            g_fsys_unlock_dev(mtx);
            return -1;
        }
        pf = *((const char *)drv + 0x0a);
        if (pf < 'A' || pf > 'Z')
            pf = drive;
        ctx = *(void *const *)((const uint8_t *)drv + 0x250);
        g_fsys_set_ctx(ctx);
    }

    sd_zero(out, sizeof(*out));
    for (i = 0u; i < 8u; i++)
        out->dev_name[i] = dev[i];
    out->dev_name[8] = '\0';
    out->path_letter = pf;
    out->fs_type = fs_type;
    out->drv = drv;
    out->ctx = ctx;
    out->mutex = mtx;
    return 0;
}

static void prod_close_drive(struct a7r3_sd_drive *d)
{
    if (!d)
        return;
    if (d->drv && g_fsys_unlock_dev)
        g_fsys_unlock_dev(d->mutex);
    d->drv = NULL;
    d->mutex = 0;
}

static void *prod_fopen(struct a7r3_sd_drive *d, const char *path, const char *mode)
{
    if (!d)
        return NULL;
    if (d->fs_type == SD_FS_TNTFS_HW)
        return g_tntfs_fopen ? g_tntfs_fopen(path, mode) : NULL;
    return g_pf2_fopen ? g_pf2_fopen(path, mode) : NULL;
}

static int prod_fread(void *fp, uint8_t *buf, uint32_t max_len, unsigned char is_tntfs)
{
    if (!fp || !buf)
        return -1;
    if (is_tntfs) {
        if (!g_tntfs_fread)
            return -1;
        return g_tntfs_fread(fp, buf, (int)max_len);
    }
    if (!g_pf2_fread)
        return -1;
    return (int)g_pf2_fread(buf, 1u, max_len, fp);
}

static int prod_fwrite(void *fp, const uint8_t *buf, uint32_t len, unsigned char is_tntfs)
{
    if (!fp || !buf)
        return -1;
    if (is_tntfs) {
        if (!g_tntfs_fwrite)
            return -1;
        return g_tntfs_fwrite(fp, buf, (int)len);
    }
    if (!g_pf2_fwrite)
        return -1;
    return (int)g_pf2_fwrite(buf, 1u, len, fp);
}

static int prod_fseek(void *fp, uint32_t off, unsigned char is_tntfs)
{
    if (!fp)
        return -1;
    if (is_tntfs) {
        if (!g_tntfs_fseek || off > 0x7fffffffu)
            return -1;
        return g_tntfs_fseek(fp, (int32_t)off, 0) == 0 ? 0 : -1;
    }
    if (!g_pf2_fseek)
        return -1;
    return g_pf2_fseek(fp, (int64_t)off, 0) == 0 ? 0 : -1;
}

static int prod_fsync(void *fp, unsigned char is_tntfs)
{
    if (!fp)
        return -1;
    if (is_tntfs)
        return g_tntfs_fsync ? g_tntfs_fsync(fp) : -1;
    return g_pf2_fsync ? g_pf2_fsync(fp) : -1;
}

static int prod_fclose(void *fp, unsigned char is_tntfs)
{
    if (!fp)
        return -1;
    if (is_tntfs)
        return g_tntfs_fclose ? g_tntfs_fclose(fp) : -1;
    return g_pf2_fclose ? g_pf2_fclose(fp) : -1;
}

static int prod_mkdir_wrap(struct a7r3_sd_drive *d, const char *path)
{
    if (!d || !path)
        return -1;
    if (d->fs_type == SD_FS_TNTFS_HW)
        return g_tntfs_mkdir ? g_tntfs_mkdir(path, 0) : -1;
    return g_pf2_mkdir ? g_pf2_mkdir(path) : -1;
}

static struct a7r3_sd_ops g_prod_ops;

int a7r3_sd_file_init(void)
{
    unsigned long fsys;
    unsigned long mc;

    if (g_ops)
        return 0;

    fsys = a7r3_mod_base("/libInfraFsys.so");
    if (!fsys) {
        a7r3_log_str("SDK_SD_NO_FSYS\n");
        return -1;
    }

    g_fsys_get_drv      = (fsys_get_drv_fn)(uintptr_t)(fsys + FSYS_GET_DRV_FROM_PATH);
    g_fsys_get_mutex    = (fsys_get_mutex_fn)(uintptr_t)(fsys + FSYS_GET_DEV_MUTEX_ID);
    g_fsys_unlock_dev   = (fsys_unlock_dev_fn)(uintptr_t)(fsys + FSYS_UNLOCK_DEVICE);
    g_fsys_set_ctx      = (fsys_set_ctx_fn)(uintptr_t)(fsys + FSYS_SET_CONTEXT);
    g_fsys_mount_drives = (fsys_mount_drives_fn)(uintptr_t)(fsys + FSYS_GET_MOUNT_DRIVES);
    g_pf2_fopen         = (pf2_fopen_fn)(uintptr_t)(fsys + FSYS_PF2_FOPEN);
    g_pf2_fread         = (pf2_fread_fn)(uintptr_t)(fsys + FSYS_PF2_FREAD);
    g_pf2_fwrite        = (pf2_fwrite_fn)(uintptr_t)(fsys + FSYS_PF2_FWRITE);
    g_pf2_fseek         = (pf2_fseek_fn)(uintptr_t)(fsys + FSYS_PF2_FSEEK);
    g_pf2_fsync         = (pf2_fsync_fn)(uintptr_t)(fsys + FSYS_PF2_FSYNC);
    g_pf2_mkdir         = (pf2_mkdir_fn)(uintptr_t)(fsys + FSYS_PF2_MKDIR);
    g_pf2_fclose        = (pf2_fclose_fn)(uintptr_t)(fsys + FSYS_PF2_FCLOSE);

    mc = a7r3_mod_base("/libInfraMediaCommon.so");
    if (mc) {
        g_tntfs_fopen  = (tntfs_fopen_fn)(uintptr_t)(mc + MC_TNTFS_FOPEN);
        g_tntfs_fread  = (tntfs_fread_fn)(uintptr_t)(mc + MC_TNTFS_FREAD);
        g_tntfs_fwrite = (tntfs_fwrite_fn)(uintptr_t)(mc + MC_TNTFS_FWRITE);
        g_tntfs_fseek  = (tntfs_fseek_fn)(uintptr_t)(mc + MC_TNTFS_FSEEK);
        g_tntfs_fclose = (tntfs_fclose_fn)(uintptr_t)(mc + MC_TNTFS_FCLOSE);
        g_tntfs_fsync  = (tntfs_fsync_fn)(uintptr_t)(mc + MC_TNTFS_FSYNC_STREAM);
        g_tntfs_mkdir  = (tntfs_mkdir_fn)(uintptr_t)(mc + MC_TNTFS_MKDIR);
    } else {
        g_tntfs_fopen  = (tntfs_fopen_fn)(uintptr_t)sd_read_got(fsys, FSYS_TNTFS_FOPEN_GOT);
        g_tntfs_fread  = (tntfs_fread_fn)(uintptr_t)sd_read_got(fsys, FSYS_TNTFS_FREAD_GOT);
        g_tntfs_fwrite = (tntfs_fwrite_fn)(uintptr_t)sd_read_got(fsys, FSYS_TNTFS_FWRITE_GOT);
        g_tntfs_fseek  = (tntfs_fseek_fn)(uintptr_t)sd_read_got(fsys, FSYS_TNTFS_FSEEK_GOT);
        g_tntfs_fclose = (tntfs_fclose_fn)(uintptr_t)sd_read_got(fsys, FSYS_TNTFS_FCLOSE_GOT);
        g_tntfs_fsync  = (tntfs_fsync_fn)(uintptr_t)sd_read_got(fsys, FSYS_TNTFS_FSYNC_GOT);
        g_tntfs_mkdir  = (tntfs_mkdir_fn)(uintptr_t)sd_read_got(fsys, FSYS_TNTFS_MKDIR_GOT);
    }

    if (!g_fsys_get_drv || !g_fsys_get_mutex || !g_fsys_unlock_dev ||
        !g_fsys_set_ctx || !g_fsys_mount_drives ||
        !g_pf2_fopen || !g_pf2_fread || !g_pf2_fwrite ||
        !g_pf2_fseek || !g_pf2_fclose) {
        a7r3_log_str("SDK_SD_INCOMPLETE\n");
        return -1;
    }

    sd_zero(&g_prod_ops, sizeof(g_prod_ops));
    g_prod_ops.mount_drives = prod_mount_drives;
    g_prod_ops.open_drive   = prod_open_drive;
    g_prod_ops.close_drive  = prod_close_drive;
    g_prod_ops.fopen        = prod_fopen;
    g_prod_ops.fread        = prod_fread;
    g_prod_ops.fwrite       = prod_fwrite;
    g_prod_ops.fseek        = prod_fseek;
    g_prod_ops.fclose       = prod_fclose;
    g_prod_ops.fsync        = prod_fsync;
    g_prod_ops.mkdir        = prod_mkdir_wrap;
    g_ops = &g_prod_ops;
    a7r3_log_str("SDK_SD_READY\n");
    return 0;
}

void a7r3_sd_file_shutdown(void)
{
    if (g_ops == &g_prod_ops) {
        g_ops = NULL;
        sd_zero(&g_prod_ops, sizeof(g_prod_ops));
    }
}

static int ensure_sd_ops(void)
{
    if (g_ops)
        return 0;
    return a7r3_sd_file_init() == 0 ? 0 : -1;
}

#else /* A7R3_SD_HOST_TEST */

int a7r3_sd_file_init(void)
{
    return g_ops ? 0 : -1;
}

void a7r3_sd_file_shutdown(void)
{
    g_ops = NULL;
}

static int ensure_sd_ops(void)
{
    return g_ops ? 0 : -1;
}

#endif /* A7R3_SD_HOST_TEST */

void a7r3_sd_file_bind_ops(const struct a7r3_sd_ops *ops)
{
    g_ops = ops;
}

int a7r3_sd_file_ready(void)
{
    return g_ops != NULL;
}

/* ------------------------------------------------------------- path policy */

static int sd_valid_component(const char *s, unsigned len)
{
    unsigned i;
    if (!s || len == 0u || len > 60u)
        return 0;
    if ((len == 1u && s[0] == '.') ||
        (len == 2u && s[0] == '.' && s[1] == '.'))
        return 0;
    if (s[0] == ' ' || s[len - 1u] == ' ')
        return 0;
    for (i = 0u; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20u || c > 0x7eu)
            return 0;
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|')
            return 0;
    }
    return 1;
}

static int sd_validate_rel(const char *rel)
{
    unsigned len, start = 0u, i;
    if (!rel)
        return 0;
    len = sd_strlen(rel);
    if (len == 0u || len > A7R3_SD_PATH_MAX - 4u)
        return 0;
    if (rel[0] == '\\' || rel[len - 1u] == '\\')
        return 0;
    for (i = 0u; i <= len; i++) {
        if (rel[i] == '\\' || rel[i] == '\0') {
            if (!sd_valid_component(rel + start, i - start))
                return 0;
            start = i + 1u;
        }
    }
    return 1;
}

static int sd_validate_dir(const char *dir)
{
    unsigned len;
    if (!dir || !dir[0])
        return 1;
    len = sd_strlen(dir);
    return sd_valid_component(dir, len);
}

static int sd_dir_matches_rel(const char *dir, const char *rel)
{
    unsigned dlen, i;
    if (!dir || !dir[0])
        return 1;
    dlen = sd_strlen(dir);
    if (dlen + 1u > sd_strlen(rel))
        return 0;
    for (i = 0u; i < dlen; i++) {
        if (rel[i] != dir[i])
            return 0;
    }
    return rel[dlen] == '\\';
}

static int sd_extract_full_path(const char *path, char *out_drive,
                                const char **out_rel)
{
    char d;
    if (!path || !out_rel)
        return -1;
    if (sd_strlen(path) < 4u)
        return -1;
    d = path[0];
    if (d < 'A' || d > 'Z' || path[1] != ':' || path[2] != '\\')
        return -1;
    if (!sd_validate_rel(path + 3))
        return -1;
    if (out_drive)
        *out_drive = d;
    *out_rel = path + 3;
    return 0;
}

static int sd_build_path(const struct a7r3_sd_drive *d, const char *rel,
                         char *out, unsigned cap)
{
    unsigned len, i;
    if (!d || !rel || !out || cap < 4u)
        return -1;
    if (d->path_letter < 'A' || d->path_letter > 'Z')
        return -1;
    len = sd_strlen(rel);
    if (3u + len + 1u > cap)
        return -1;
    out[0] = d->path_letter;
    out[1] = ':';
    out[2] = '\\';
    for (i = 0u; i <= len; i++)
        out[3u + i] = rel[i];
    return 0;
}

static int sd_open_drive(char drive, struct a7r3_sd_drive *d,
                         const struct a7r3_sd_ops **out_ops)
{
    const struct a7r3_sd_ops *ops;
    if (ensure_sd_ops() != 0)
        return -1;
    ops = g_ops;
    if (!ops || !ops->open_drive || !ops->close_drive || !ops->fopen ||
        !ops->fread || !ops->fwrite || !ops->fclose)
        return -1;
    if (drive < 'A' || drive > 'Z' || !d)
        return -1;
    sd_zero(d, sizeof(*d));
    if (ops->open_drive(drive, d) != 0)
        return -1;
    if (d->path_letter < 'A' || d->path_letter > 'Z' ||
        !sd_mem_eq(d->dev_name, "/dev/mmc", 8u)) {
        ops->close_drive(d);
        return -1;
    }
    if (out_ops)
        *out_ops = ops;
    return 0;
}

/* --------------------------------------------------------------- whole file */

static int sd_read_drive_impl(char drive, const char *rel_path,
                              uint8_t *buf, unsigned cap)
{
    struct a7r3_sd_drive d;
    const struct a7r3_sd_ops *ops = NULL;
    char path[A7R3_SD_PATH_MAX];
    void *fp;
    unsigned total = 0u;
    int rc;

    if (!buf || cap == 0u || !sd_validate_rel(rel_path))
        return -1;
    if (sd_open_drive(drive, &d, &ops) != 0)
        return -1;
    if (sd_build_path(&d, rel_path, path, sizeof(path)) != 0) {
        ops->close_drive(&d);
        return -1;
    }
    fp = ops->fopen(&d, path, d.fs_type == SD_FS_TNTFS_HW ? "rb" : "r");
    if (!fp) {
        ops->close_drive(&d);
        return -1;
    }
    while (total < cap) {
        rc = ops->fread(fp, buf + total, cap - total,
                        d.fs_type == SD_FS_TNTFS_HW ? 1u : 0u);
        if (rc <= 0)
            break;
        if ((unsigned)rc > cap - total) {
            total = 0u;
            break;
        }
        total += (unsigned)rc;
    }
    ops->fclose(fp, d.fs_type == SD_FS_TNTFS_HW ? 1u : 0u);
    ops->close_drive(&d);
    return total > 0u ? (int)total : -1;
}

static int sd_write_drive_impl(char drive, const char *dir_name,
                               const char *rel_path, const uint8_t *buf,
                               unsigned len)
{
    struct a7r3_sd_drive d;
    const struct a7r3_sd_ops *ops = NULL;
    char path[A7R3_SD_PATH_MAX];
    char dpath[A7R3_SD_PATH_MAX];
    void *fp;
    unsigned done = 0u;
    int rc;

    if (!buf || len == 0u || len > 0x7fffffffu ||
        !sd_validate_rel(rel_path) || !sd_validate_dir(dir_name) ||
        !sd_dir_matches_rel(dir_name, rel_path))
        return -1;
    if (sd_open_drive(drive, &d, &ops) != 0)
        return -1;

    if (dir_name && dir_name[0] && ops->mkdir) {
        unsigned dlen = sd_strlen(dir_name);
        if (3u + dlen + 1u > sizeof(dpath)) {
            ops->close_drive(&d);
            return -1;
        }
        dpath[0] = d.path_letter;
        dpath[1] = ':';
        dpath[2] = '\\';
        sd_copy_cap(dpath + 3u, dir_name, sizeof(dpath) - 3u);
        (void)ops->mkdir(&d, dpath);
    }
    if (sd_build_path(&d, rel_path, path, sizeof(path)) != 0) {
        ops->close_drive(&d);
        return -1;
    }
    fp = ops->fopen(&d, path, d.fs_type == SD_FS_TNTFS_HW ? "w+" : "w");
    if (!fp) {
        ops->close_drive(&d);
        return -1;
    }
    while (done < len) {
        rc = ops->fwrite(fp, buf + done, len - done,
                         d.fs_type == SD_FS_TNTFS_HW ? 1u : 0u);
        if (rc <= 0)
            break;
        if ((unsigned)rc > len - done) {
            done = 0u;
            break;
        }
        done += (unsigned)rc;
    }
    if (ops->fsync)
        (void)ops->fsync(fp, d.fs_type == SD_FS_TNTFS_HW ? 1u : 0u);
    ops->fclose(fp, d.fs_type == SD_FS_TNTFS_HW ? 1u : 0u);
    ops->close_drive(&d);
    return done == len ? (int)done : -1;
}

int a7r3_sd_file_read_on_drive(char drive, const char *rel_path,
                               uint8_t *buf, unsigned cap)
{
    return sd_read_drive_impl(drive, rel_path, buf, cap);
}

int a7r3_sd_file_write_on_drive(char drive, const char *dir_name,
                                const char *rel_path,
                                const uint8_t *buf, unsigned len)
{
    return sd_write_drive_impl(drive, dir_name, rel_path, buf, len);
}

int a7r3_sd_file_read(const char *rel_path, uint8_t *buf, unsigned cap)
{
    unsigned drives;
    int i;

    if (!rel_path || !buf || cap == 0u || !sd_validate_rel(rel_path))
        return -1;
    if (ensure_sd_ops() != 0 || !g_ops || !g_ops->mount_drives)
        return -1;
    drives = g_ops->mount_drives();
    if (!drives)
        return -1;
    for (i = 0; i < 26; i++) {
        int n;
        if (!(drives & (1u << (unsigned)i)))
            continue;
        n = sd_read_drive_impl((char)('A' + i), rel_path, buf, cap);
        if (n > 0)
            return n;
    }
    return -1;
}

int a7r3_sd_file_write(const char *dir_name, const char *rel_path,
                       const uint8_t *buf, unsigned len)
{
    static const char *const anchors[3] = {
        "A7R3EXT\\PLUGIN.SO",
        "A7R3EXT\\FL4.KO",
        "A7R3EXT\\DUALHUD.BIN",
    };
    unsigned drives;
    unsigned i;
    int di;

    if (!rel_path || !buf || len == 0u || !sd_validate_rel(rel_path) ||
        !sd_validate_dir(dir_name) || !sd_dir_matches_rel(dir_name, rel_path))
        return -1;
    if (ensure_sd_ops() != 0 || !g_ops || !g_ops->mount_drives)
        return -1;
    drives = g_ops->mount_drives();
    if (!drives)
        return -1;

    /* Pass 1: update an existing file on the same card in dual-card setups. */
    for (i = 0u; i < 26u; i++) {
        uint8_t probe[1];
        if (!(drives & (1u << i)))
            continue;
        if (sd_read_drive_impl((char)('A' + (int)i), rel_path, probe, 1u) > 0) {
            int n = sd_write_drive_impl((char)('A' + (int)i), dir_name,
                                        rel_path, buf, len);
            if (n >= 0)
                return n;
        }
    }

    /* Pass 1b: A7R3EXT writes prefer the card that hosts extension assets. */
    if (dir_name && sd_strlen(dir_name) == 7u &&
        sd_mem_eq(dir_name, "A7R3EXT", 7u)) {
        for (i = 0u; i < 26u; i++) {
            unsigned a;
            if (!(drives & (1u << i)))
                continue;
            for (a = 0u; a < 3u; a++) {
                uint8_t probe[1];
                if (sd_read_drive_impl((char)('A' + (int)i), anchors[a],
                                       probe, 1u) > 0) {
                    int n = sd_write_drive_impl((char)('A' + (int)i), dir_name,
                                                rel_path, buf, len);
                    if (n >= 0)
                        return n;
                    break;
                }
            }
        }
    }

    /* Pass 2: create on the first writable SD card. */
    for (di = 0; di < 26; di++) {
        int n;
        if (!(drives & (1u << (unsigned)di)))
            continue;
        n = sd_write_drive_impl((char)('A' + di), dir_name, rel_path, buf, len);
        if (n >= 0)
            return n;
    }
    return -1;
}

/* ------------------------------------------------------------------ streams */

static int sd_stream_open_common(struct a7r3_sd_stream *s, char drive,
                                 const char *path, int for_write,
                                 const char *dir_name)
{
    struct a7r3_sd_drive d;
    const struct a7r3_sd_ops *ops = NULL;
    char path_drive = 0;
    const char *rel = NULL;
    const char *mode;
    void *fp;

    if (!s)
        return -1;
    sd_zero(s, sizeof(*s));
    if (!path || sd_extract_full_path(path, &path_drive, &rel) != 0)
        return -1;
    if (for_write) {
        if (!sd_validate_dir(dir_name) || !sd_dir_matches_rel(dir_name, rel))
            return -1;
    }
    if (sd_open_drive(drive, &d, &ops) != 0)
        return -1;
    if (path_drive != d.path_letter) {
        ops->close_drive(&d);
        return -1;
    }
    if (for_write && dir_name && dir_name[0] && ops->mkdir) {
        char dpath[A7R3_SD_PATH_MAX];
        if (3u + sd_strlen(dir_name) + 1u > sizeof(dpath)) {
            ops->close_drive(&d);
            return -1;
        }
        dpath[0] = d.path_letter;
        dpath[1] = ':';
        dpath[2] = '\\';
        sd_copy_cap(dpath + 3u, dir_name, sizeof(dpath) - 3u);
        (void)ops->mkdir(&d, dpath);
    }
    mode = d.fs_type == SD_FS_TNTFS_HW
               ? (for_write ? "w+" : "rb")
               : (for_write ? "w" : "r");
    fp = ops->fopen(&d, path, mode);
    if (!fp) {
        ops->close_drive(&d);
        return -1;
    }
    s->drive = d;
    s->ops = ops;
    s->fp = fp;
    s->open = 1u;
    s->is_tntfs = (d.fs_type == SD_FS_TNTFS_HW) ? 1u : 0u;
    s->writable = for_write ? 1u : 0u;
    return 0;
}

int a7r3_sd_stream_open_read(struct a7r3_sd_stream *s, char drive,
                             const char *path)
{
    return sd_stream_open_common(s, drive, path, 0, NULL);
}

int a7r3_sd_stream_open_write(struct a7r3_sd_stream *s, char drive,
                              const char *path, const char *dir_name)
{
    return sd_stream_open_common(s, drive, path, 1, dir_name);
}

int a7r3_sd_stream_read(struct a7r3_sd_stream *s, uint8_t *buf,
                        uint32_t max_len)
{
    int rc;
    if (!s || !s->open || !s->fp || !s->ops || !s->ops->fread || !buf)
        return -1;
    if (max_len == 0u)
        return 0;
    rc = s->ops->fread(s->fp, buf, max_len, s->is_tntfs);
    return rc;
}

int a7r3_sd_stream_write(struct a7r3_sd_stream *s, const uint8_t *buf,
                         uint32_t len)
{
    int rc;
    if (!s || !s->open || !s->fp || !s->ops || !s->ops->fwrite || !buf)
        return -1;
    if (len == 0u)
        return 0;
    rc = s->ops->fwrite(s->fp, buf, len, s->is_tntfs);
    return rc;
}

int a7r3_sd_stream_seek(struct a7r3_sd_stream *s, uint32_t off)
{
    if (!s || !s->open || !s->fp || !s->ops || !s->ops->fseek)
        return -1;
    return s->ops->fseek(s->fp, off, s->is_tntfs);
}

void a7r3_sd_stream_close(struct a7r3_sd_stream *s)
{
    if (!s)
        return;
    if (s->open && s->fp && s->ops) {
        if (s->writable && s->ops->fsync)
            (void)s->ops->fsync(s->fp, s->is_tntfs);
        if (s->ops->fclose)
            (void)s->ops->fclose(s->fp, s->is_tntfs);
        if (s->ops->close_drive)
            s->ops->close_drive(&s->drive);
    }
    sd_zero(s, sizeof(*s));
}
