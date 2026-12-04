#include "a7r3_lut.h"
#include "a7r3_sys.h"
#include "../kmod/a7r3_fl4_abi.h"

#define RAM_LOOK_PATH   "/tmp_bt/a7r3_looks.bin"
#define RAM_DIGEST_PATH "/tmp_bt/a7r3_lut.dig"
#define BUNDLE_HEADER   20u
#define BUNDLE_ENTRY    2156u
#define BUNDLE_MAX      (BUNDLE_HEADER + A7R3_LUT_MAX_LOOKS * BUNDLE_ENTRY + 4u)
#define BUNDLE_BUF_CAP  40960u

/* Verified A7R3 v3.10 libInfraFsys.so + libInfraMediaCommon.so offsets */
#define FSYS_GET_DRV_FROM_PATH 0x00016af1UL
#define FSYS_GET_DEV_MUTEX_ID  0x00016a11UL
#define FSYS_UNLOCK_DEVICE     0x00024f09UL
#define FSYS_GET_MOUNT_DRIVES  0x00017d71UL
#define FSYS_SET_CONTEXT       0x0002501dUL
#define FSYS_PRFILE_FSFIRST    0x0002033dUL
#define FSYS_PRFILE_FSNEXT     0x00020531UL
#define FSYS_PF2_FOPEN         0x0002cb85UL
#define FSYS_PF2_FREAD         0x0002cc31UL
#define FSYS_PF2_FCLOSE        0x0002c9f9UL

#define MC_TNTFS_OPENDIR       0x0001a2b1UL
#define MC_TNTFS_CLOSEDIR      0x0001a3b5UL
#define MC_TNTFS_READDIR       0x0001a471UL
#define MC_TNTFS_FOPEN         0x0001aa89UL
#define MC_TNTFS_FCLOSE        0x0001abb1UL
#define MC_TNTFS_FREAD         0x0001ac6dUL

typedef void    *(*lut_fsys_get_drv_fn)(const char *path, uint8_t *out_fs_type);
typedef int      (*lut_fsys_get_mutex_fn)(const char *path, int *out_mutex_id);
typedef int      (*lut_fsys_unlock_dev_fn)(int mutex_id);
typedef unsigned (*lut_fsys_mount_drives_fn)(void);
typedef void     (*lut_fsys_set_ctx_fn)(void *ctx);
typedef int      (*lut_prfile_fsfirst_fn)(void *drv, const char *pat, unsigned attr, void *info);
typedef int      (*lut_prfile_fsnext_fn)(void *drv, void *info);
typedef void    *(*lut_pf2_fopen_fn)(const char *path, const char *mode);
typedef uint32_t (*lut_pf2_fread_fn)(void *buf, uint32_t sz, uint32_t cnt, void *fp);
typedef int      (*lut_pf2_fclose_fn)(void *fp);
typedef void    *(*lut_tntfs_opendir_fn)(const char *path);
typedef void    *(*lut_tntfs_readdir_fn)(void *dir);
typedef int      (*lut_tntfs_closedir_fn)(void *dir);
typedef void    *(*lut_tntfs_fopen_fn)(const char *path, const char *mode);
typedef int      (*lut_tntfs_fread_fn)(void *fp, void *buf, int len);
typedef int      (*lut_tntfs_fclose_fn)(void *fp);

static int g_lut_installed;
static int g_kmod_ready;
static int g_num_looks;
static uint32_t g_active_digest;

static int g_selected_idx;
static int g_strength_idx = 9; /* 100% */
static int g_contrast_idx = 3; /* 0 */
static int g_sat_idx      = 3; /* 0 */
static int g_fade_idx     = 0; /* 0 */

static char g_look_names[A7R3_LUT_MAX_TOTAL][32];
static uint8_t g_bundle_buf[BUNDLE_BUF_CAP] __attribute__((aligned(16)));
static A7r3LookSlotPacket g_pkt __attribute__((aligned(16)));
static uint8_t g_find_info[128] __attribute__((aligned(16)));

static lut_fsys_get_drv_fn     g_fsys_get_drv;
static lut_fsys_get_mutex_fn   g_fsys_get_mutex;
static lut_fsys_unlock_dev_fn  g_fsys_unlock_dev;
static lut_fsys_mount_drives_fn g_fsys_mount_drives;
static lut_fsys_set_ctx_fn     g_fsys_set_ctx;
static lut_prfile_fsfirst_fn   g_prfile_fsfirst;
static lut_prfile_fsnext_fn    g_prfile_fsnext;
static lut_pf2_fopen_fn        g_pf2_fopen;
static lut_pf2_fread_fn        g_pf2_fread;
static lut_pf2_fclose_fn       g_pf2_fclose;
static lut_tntfs_opendir_fn    g_tntfs_opendir;
static lut_tntfs_readdir_fn    g_tntfs_readdir;
static lut_tntfs_closedir_fn   g_tntfs_closedir;
static lut_tntfs_fopen_fn      g_tntfs_fopen;
static lut_tntfs_fread_fn      g_tntfs_fread;
static lut_tntfs_fclose_fn     g_tntfs_fclose;

static void mem_copy_u8(void *dst, const void *src, unsigned n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    unsigned i;
    for (i = 0u; i < n; i++)
        d[i] = s[i];
}

static void mem_zero_u8(void *dst, unsigned n)
{
    uint8_t *d = (uint8_t *)dst;
    unsigned i;
    for (i = 0u; i < n; i++)
        d[i] = 0u;
}

static void str_copy_cap(char *dst, const char *src, unsigned cap)
{
    unsigned i = 0u;
    if (!cap)
        return;
    while (src && src[i] && i + 1u < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int ends_with_ci4(const char *s, const char *ext4)
{
    unsigned len = 0u, i;
    if (!s)
        return 0;
    while (s[len])
        len++;
    if (len < 4u)
        return 0;
    for (i = 0u; i < 4u; i++) {
        char a = s[len - 4u + i];
        char b = ext4[i];
        if (a >= 'A' && a <= 'Z')
            a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z')
            b = (char)(b + ('a' - 'A'));
        if (a != b)
            return 0;
    }
    return 1;
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint32_t ieee_crc32(const uint8_t *data, unsigned len)
{
    uint32_t crc = 0xffffffffu;
    unsigned i;
    for (i = 0u; i < len; i++) {
        unsigned b;
        crc ^= data[i];
        for (b = 0u; b < 8u; b++)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return ~crc;
}

static long kmod_write(unsigned fd, unsigned long buf_arg, unsigned long count)
{
    return a7r3_sys3(A7R3_SYS_WRITE, (long)fd, (long)buf_arg, (long)count);
}

static int kmod_check_ready(void)
{
    return kmod_write(A7R3_LUT_FD_STAT, 0UL, 0UL) == 0L;
}

static A7r3LookAdjust current_adjust(void)
{
    static const int8_t lvl7[7] = { -6, -4, -2, 0, 2, 4, 6 };
    A7r3LookAdjust a;
    int ci = g_contrast_idx;
    int si = g_sat_idx;
    int fi = g_fade_idx;
    int ti = g_strength_idx;

    if (ci < 0) ci = 0; else if (ci > 6) ci = 6;
    if (si < 0) si = 0; else if (si > 6) si = 6;
    if (fi < 0) fi = 0; else if (fi > 9) fi = 9;
    if (ti < 0) ti = 0; else if (ti > 9) ti = 9;

    a.contrast   = lvl7[ci];
    a.saturation = lvl7[si];
    a.highlights = 0;
    a.shadows    = 0;
    a.fade       = (uint8_t)fi;
    a.strength10 = (uint8_t)(ti + 1);
    return a;
}

static void push_live_apply(void)
{
    int sel = g_selected_idx;
    if (!g_kmod_ready)
        return;
    if (sel < 0 || sel > g_num_looks)
        sel = 0;
    kmod_write(A7R3_LUT_FD_APPLY,
               (unsigned long)a7r3_lut_pack_adjust(current_adjust()),
               (unsigned long)sel);
}

static int validate_entry_text(const uint8_t *src, unsigned size, char *short_name)
{
    unsigned i = 0u, used = 0u;
    while (i < size && src[i]) {
        uint8_t first = src[i];
        unsigned j;
        unsigned n = (first >= 0x20u && first < 0x7fu) ? 1u :
                     (first >= 0xc2u && first <= 0xdfu) ? 2u :
                     (first >= 0xe0u && first <= 0xefu) ? 3u :
                     (first >= 0xf0u && first <= 0xf4u) ? 4u : 0u;
        if (!n || i + n >= size)
            return -1;
        for (j = 1u; j < n; j++)
            if ((src[i + j] & 0xc0u) != 0x80u)
                return -1;
        if ((first == 0xe0u && src[i + 1] < 0xa0u) ||
            (first == 0xedu && src[i + 1] >= 0xa0u) ||
            (first == 0xf0u && src[i + 1] < 0x90u) ||
            (first == 0xf4u && src[i + 1] >= 0x90u))
            return -1;
        if (short_name && i + n <= 31u) {
            mem_copy_u8(short_name + i, src + i, n);
            used = i + n;
        }
        i += n;
    }
    if (!i || i == size)
        return -1;
    if (short_name)
        short_name[used] = '\0';
    for (; i < size; i++)
        if (src[i])
            return -1;
    return 0;
}

static void decode_entry_pkt(const uint8_t *e, unsigned slot, A7r3LookSlotPacket *pkt)
{
    pkt->slot_idx = (uint32_t)slot;
    pkt->grid_enabled = rd_le32(e + 100u);
    pkt->pad0 = 0u;
    mem_copy_u8(pkt->matrix, e + 112u, (unsigned)sizeof(pkt->matrix));
    mem_copy_u8(pkt->coef, e + 132u, (unsigned)sizeof(pkt->coef));
    mem_copy_u8(pkt->gamma96, e + 148u, (unsigned)sizeof(pkt->gamma96));
    mem_copy_u8(pkt->grid1620, e + 532u, (unsigned)sizeof(pkt->grid1620));
}

static int parse_and_validate_bundle(const uint8_t *buf, unsigned len,
                                     int *out_count, uint32_t *out_digest,
                                     char names[A7R3_LUT_MAX_TOTAL][32])
{
    uint32_t count, digest;
    unsigned i;

    if (len < BUNDLE_HEADER + 4u || len > BUNDLE_MAX)
        return -1;
    if (!a7r3_bytes_eq((const char *)buf, "ZVLOOK01", 8u))
        return -1;
    if (rd_le32(buf + 8u) != 1u || rd_le32(buf + 16u) != BUNDLE_ENTRY)
        return -1;
    count = rd_le32(buf + 12u);
    if (!count || count > A7R3_LUT_MAX_LOOKS || len != BUNDLE_HEADER + count * BUNDLE_ENTRY + 4u)
        return -1;

    digest = rd_le32(buf + len - 4u);
    if (ieee_crc32(buf, len - 4u) != digest)
        return -1;

    str_copy_cap(names[0], "关闭", 32u);
    for (i = 0u; i < count; i++) {
        const uint8_t *e = buf + BUNDLE_HEADER + i * BUNDLE_ENTRY;
        unsigned j;
        if (ieee_crc32(e, BUNDLE_ENTRY - 4u) != rd_le32(e + BUNDLE_ENTRY - 4u))
            return -1;
        if (validate_entry_text(e, 32u, NULL) != 0 ||
            validate_entry_text(e + 32u, 64u, names[i + 1u]) != 0)
            return -1;
        if (!rd_le32(e + 96u) || rd_le32(e + 100u) > 1u ||
            e[110] || e[111] || e[130] || e[131])
            return -1;
        decode_entry_pkt(e, i, &g_pkt);
        for (j = 0u; j < 9u; j++)
            if (g_pkt.matrix[j] < -4096 || g_pkt.matrix[j] > 4096)
                return -1;
        for (j = 0u; j < 8u; j++)
            if (g_pkt.coef[j] < (j < 4u ? -256 : 0) || g_pkt.coef[j] > 255)
                return -1;
        for (j = 0u; j < 96u; j++)
            if (g_pkt.gamma96[j] > 1023u || (j && g_pkt.gamma96[j] < g_pkt.gamma96[j - 1u]))
                return -1;
        for (j = 0u; j < 405u; j++)
            if ((g_pkt.grid1620[j] & ~0x007f7f7fu) || (!g_pkt.grid_enabled && g_pkt.grid1620[j]))
                return -1;
    }

    *out_count = (int)count;
    *out_digest = digest;
    return 0;
}

static uint32_t read_saved_digest(void)
{
    uint32_t d = 0u;
    int fd = a7r3_open(RAM_DIGEST_PATH, A7R3_O_RDONLY, 0);
    if (fd >= 0) {
        if (a7r3_read(fd, &d, sizeof(d)) != (long)sizeof(d))
            d = 0u;
        a7r3_close(fd);
    }
    return d;
}

static void save_digest(uint32_t d)
{
    int fd = a7r3_open(RAM_DIGEST_PATH, A7R3_O_WRONLY | A7R3_O_CREAT | A7R3_O_TRUNC, 0644);
    if (fd >= 0) {
        a7r3_write(fd, &d, sizeof(d));
        a7r3_close(fd);
    }
}

static int upload_bundle_to_kmod(const uint8_t *buf, int count, uint32_t digest, int keep_sel)
{
    int hot = 0;
    unsigned i;
    long rc;

    if (!g_kmod_ready)
        return -1;

    /* Check if the exact digest is already active inside a7r3_fl4.ko */
    if (kmod_write(A7R3_LUT_FD_CATALOG, digest, A7R3_LUT_CATALOG_MATCH) == 0L) {
        g_active_digest = digest;
        save_digest(digest);
        push_live_apply();
        return 0;
    }

    rc = kmod_write(A7R3_LUT_FD_CATALOG, 0UL, (unsigned long)count);
    if (rc == -16L) {
        uint32_t prev = g_active_digest ? g_active_digest : read_saved_digest();
        if (!prev)
            return -1;
        rc = kmod_write(A7R3_LUT_FD_CATALOG, prev,
                        A7R3_LUT_CATALOG_HOT_BEGIN + (unsigned long)count);
        if (rc != 0L)
            return -1;
        hot = 1;
    } else if (rc != 0L) {
        return -1;
    }

    for (i = 0u; i < (unsigned)count; i++) {
        decode_entry_pkt(buf + BUNDLE_HEADER + i * BUNDLE_ENTRY, i, &g_pkt);
        if (kmod_write(A7R3_LUT_FD_LOAD, (unsigned long)(uintptr_t)&g_pkt, sizeof(g_pkt)) != 0L) {
            kmod_write(A7R3_LUT_FD_CATALOG, 0UL,
                       hot ? A7R3_LUT_CATALOG_HOT_ABORT : A7R3_LUT_CATALOG_ABORT);
            return -1;
        }
    }

    if (hot) {
        unsigned sel = (keep_sel >= 0 && keep_sel <= count) ? (unsigned)keep_sel : 0u;
        uint32_t packed = a7r3_lut_pack_adjust(current_adjust());
        if (kmod_write(A7R3_LUT_FD_CATALOG, packed, A7R3_LUT_CATALOG_HOT_SEL + sel) != 0L ||
            kmod_write(A7R3_LUT_FD_CATALOG, digest, A7R3_LUT_CATALOG_HOT_COMMIT) != 0L) {
            kmod_write(A7R3_LUT_FD_CATALOG, 0UL, A7R3_LUT_CATALOG_HOT_ABORT);
            return -1;
        }
    } else {
        if (kmod_write(A7R3_LUT_FD_CATALOG, digest, A7R3_LUT_CATALOG_COMMIT) != 0L) {
            kmod_write(A7R3_LUT_FD_CATALOG, 0UL, A7R3_LUT_CATALOG_ABORT);
            return -1;
        }
    }

    g_active_digest = digest;
    save_digest(digest);
    return 0;
}

static int read_tmp_bundle(unsigned *out_len)
{
    int fd = a7r3_open(RAM_LOOK_PATH, A7R3_O_RDONLY, 0);
    unsigned total = 0u;
    if (fd < 0)
        return -1;
    while (total < BUNDLE_BUF_CAP) {
        long got = a7r3_read(fd, g_bundle_buf + total, BUNDLE_BUF_CAP - total);
        if (got <= 0)
            break;
        total += (unsigned)got;
    }
    a7r3_close(fd);
    *out_len = total;
    return (total >= BUNDLE_HEADER + 4u) ? 0 : -1;
}

static int acquire_drive(char drive, void **out_drv, int *out_mutex, uint8_t *out_fs_type)
{
    char root_path[8];
    void *drv;
    int mutex_id = 0;

    if (!g_fsys_get_drv || !g_fsys_get_mutex || !g_fsys_unlock_dev)
        return -1;
    root_path[0] = drive;
    root_path[1] = ':';
    root_path[2] = '\\';
    root_path[3] = '\0';

    if (g_fsys_get_mutex(root_path, &mutex_id) != 0)
        return -1;
    drv = g_fsys_get_drv(root_path, out_fs_type);
    if (!drv || !a7r3_pm_readable(drv, 0x980u)) {
        g_fsys_unlock_dev(mutex_id);
        return -1;
    }
    *out_drv = drv;
    *out_mutex = mutex_id;
    return 0;
}

static int try_read_sd_dir(char drive, const char *subdir, unsigned *out_len)
{
    void *drv = NULL;
    int mutex_id = 0;
    uint8_t fs_type = 0u;
    char fpath[64];
    unsigned total = 0u;

    if (acquire_drive(drive, &drv, &mutex_id, &fs_type) != 0)
        return -1;

    {
        const char *dev_name = (const char *)drv + 0x954;
        if (a7r3_pm_readable(dev_name, 11u) && a7r3_bytes_eq(dev_name, "/dev/nflash", 11u)) {
            g_fsys_unlock_dev(mutex_id);
            return -1;
        }
    }

    if (fs_type != 0x10u && g_prfile_fsfirst && g_prfile_fsnext &&
        g_fsys_set_ctx && g_pf2_fopen && g_pf2_fread && g_pf2_fclose) {
        char pf_main = *((const char *)drv + 0x0a);
        char pf_used;
        char pat[32];
        int p = 0, rc;

        if (pf_main < 'A' || pf_main > 'Z')
            pf_main = drive;
        pf_used = pf_main;
        pat[p++] = pf_main; pat[p++] = ':'; pat[p++] = '\\';
        {
            unsigned i = 0u;
            while (subdir[i] && p + 4 < (int)sizeof(pat))
                pat[p++] = subdir[i++];
        }
        pat[p++] = '\\'; pat[p++] = '*'; pat[p] = '\0';

        if (a7r3_pm_writable((uint8_t *)drv + 0x254, 1u))
            ((uint8_t *)drv)[0x254] = 0u;
        mem_zero_u8(g_find_info, (unsigned)sizeof(g_find_info));
        rc = g_prfile_fsfirst(drv, pat, 0x80u, g_find_info);
        if (rc != 0 && (pf_main == 'A' || pf_main == 'C' || pf_main == 'E')) {
            char pf_alt = (char)(pf_main + 1);
            pat[0] = pf_alt;
            if (a7r3_pm_writable((uint8_t *)drv + 0x254, 1u))
                ((uint8_t *)drv)[0x254] = 0u;
            mem_zero_u8(g_find_info, (unsigned)sizeof(g_find_info));
            rc = g_prfile_fsfirst(drv, pat, 0x80u, g_find_info);
            if (rc == 0)
                pf_used = pf_alt;
        }
        while (rc == 0) {
            const char *fname = *(const char *const *)g_find_info;
            uint8_t fat_attr = g_find_info[0x26];
            uint32_t fsz = rd_le32(g_find_info + 0x08);
            if (fname && a7r3_pm_readable(fname, 1u) && !(fat_attr & 0x10u) &&
                fname[0] != '.' && ends_with_ci4(fname, ".bin") &&
                fsz >= BUNDLE_HEADER + 4u && fsz <= BUNDLE_MAX) {
                void *ctx = *(void *const *)((const uint8_t *)drv + 0x250);
                void *fp;
                unsigned k = 0u, i = 0u;
                fpath[k++] = pf_used; fpath[k++] = ':'; fpath[k++] = '\\';
                while (subdir[i] && k + 4u < sizeof(fpath))
                    fpath[k++] = subdir[i++];
                fpath[k++] = '\\';
                str_copy_cap(fpath + k, fname, (unsigned)sizeof(fpath) - k);
                g_fsys_set_ctx(ctx);
                fp = g_pf2_fopen(fpath, "r");
                if (fp) {
                    while (total < BUNDLE_BUF_CAP) {
                        uint32_t got = g_pf2_fread(g_bundle_buf + total, 1u, BUNDLE_BUF_CAP - total, fp);
                        if (got == 0u)
                            break;
                        total += got;
                    }
                    g_pf2_fclose(fp);
                    if (total >= BUNDLE_HEADER + 4u)
                        break;
                    total = 0u;
                }
            }
            rc = g_prfile_fsnext(drv, g_find_info);
        }
    } else if (fs_type == 0x10u && g_tntfs_opendir && g_tntfs_readdir && g_tntfs_closedir &&
               g_tntfs_fopen && g_tntfs_fread && g_tntfs_fclose) {
        void *dir;
        unsigned dlen = 0u, i = 0u;
        fpath[dlen++] = drive; fpath[dlen++] = ':'; fpath[dlen++] = '\\';
        while (subdir[i] && dlen + 2u < sizeof(fpath))
            fpath[dlen++] = subdir[i++];
        fpath[dlen] = '\0';
        dir = g_tntfs_opendir(fpath);
        if (dir) {
            for (;;) {
                const uint8_t *ent = (const uint8_t *)g_tntfs_readdir(dir);
                uint8_t d_type;
                const char *fname;
                if (!ent || !a7r3_pm_readable(ent, 0x14u))
                    break;
                d_type = ent[0x12];
                fname = (const char *)(ent + 0x13);
                if (d_type != 4u && fname[0] != '\0' && fname[0] != '.' && ends_with_ci4(fname, ".bin")) {
                    char full[64];
                    void *fp;
                    str_copy_cap(full, fpath, (unsigned)sizeof(full));
                    i = 0u;
                    while (full[i]) i++;
                    if (i + 2u < sizeof(full)) {
                        full[i++] = '\\';
                        str_copy_cap(full + i, fname, (unsigned)sizeof(full) - i);
                    }
                    fp = g_tntfs_fopen(full, "rb");
                    if (fp) {
                        while (total < BUNDLE_BUF_CAP) {
                            int got = g_tntfs_fread(fp, g_bundle_buf + total, (int)(BUNDLE_BUF_CAP - total));
                            if (got <= 0)
                                break;
                            total += (unsigned)got;
                        }
                        g_tntfs_fclose(fp);
                        if (total >= BUNDLE_HEADER + 4u)
                            break;
                        total = 0u;
                    }
                }
            }
            g_tntfs_closedir(dir);
        }
    }

    g_fsys_unlock_dev(mutex_id);
    *out_len = total;
    return (total >= BUNDLE_HEADER + 4u) ? 0 : -1;
}

static int try_load_bundle_internal(int prefer_sd)
{
    static const char *const dirs[2] = { "LUT", "ZVC" };
    static char tmp_names[A7R3_LUT_MAX_TOTAL][32];
    unsigned len = 0u;
    int new_cnt = 0;
    uint32_t new_digest = 0u;
    int found = 0;
    unsigned i;

    if (!g_kmod_ready)
        return -1;

    if (!prefer_sd && read_tmp_bundle(&len) == 0) {
        if (parse_and_validate_bundle(g_bundle_buf, len, &new_cnt, &new_digest, tmp_names) == 0)
            found = 1;
    }

    if (!found && g_fsys_mount_drives) {
        unsigned drives = g_fsys_mount_drives();
        int d_idx;
        if (drives == 0u)
            drives = 0x7u;
        for (d_idx = 0; d_idx < 26 && !found; d_idx++) {
            unsigned dir_i;
            if (!(drives & (1u << (unsigned)d_idx)))
                continue;
            for (dir_i = 0u; dir_i < 2u && !found; dir_i++) {
                if (try_read_sd_dir((char)('A' + d_idx), dirs[dir_i], &len) == 0 &&
                    parse_and_validate_bundle(g_bundle_buf, len, &new_cnt, &new_digest, tmp_names) == 0) {
                    found = 1;
                }
            }
        }
    }

    if (!found && prefer_sd && read_tmp_bundle(&len) == 0) {
        if (parse_and_validate_bundle(g_bundle_buf, len, &new_cnt, &new_digest, tmp_names) == 0)
            found = 1;
    }

    if (!found)
        return 0;

    if (upload_bundle_to_kmod(g_bundle_buf, new_cnt, new_digest, 0) != 0)
        return -1;

    for (i = 0u; i <= (unsigned)new_cnt; i++)
        str_copy_cap(g_look_names[i], tmp_names[i], 32u);
    g_num_looks = new_cnt;
    g_selected_idx = 0;
    push_live_apply();
    a7r3_log_hex("SDK_LUT_LOADED=",
                 ((unsigned long)(unsigned)new_cnt << 24) | (new_digest & 0xffffffUL));
    return new_cnt;
}

int a7r3_lut_install(void)
{
    unsigned long fsys_base, mc_base;

    if (g_lut_installed)
        return 0;

    str_copy_cap(g_look_names[0], "关闭", 32u);
    g_num_looks = 0;
    g_selected_idx = 0;
    g_kmod_ready = kmod_check_ready();

    fsys_base = a7r3_mod_base("/libInfraFsys.so");
    if (fsys_base) {
        g_fsys_get_drv      = (lut_fsys_get_drv_fn)(uintptr_t)(fsys_base + FSYS_GET_DRV_FROM_PATH);
        g_fsys_get_mutex    = (lut_fsys_get_mutex_fn)(uintptr_t)(fsys_base + FSYS_GET_DEV_MUTEX_ID);
        g_fsys_unlock_dev   = (lut_fsys_unlock_dev_fn)(uintptr_t)(fsys_base + FSYS_UNLOCK_DEVICE);
        g_fsys_mount_drives = (lut_fsys_mount_drives_fn)(uintptr_t)(fsys_base + FSYS_GET_MOUNT_DRIVES);
        g_fsys_set_ctx      = (lut_fsys_set_ctx_fn)(uintptr_t)(fsys_base + FSYS_SET_CONTEXT);
        g_prfile_fsfirst    = (lut_prfile_fsfirst_fn)(uintptr_t)(fsys_base + FSYS_PRFILE_FSFIRST);
        g_prfile_fsnext     = (lut_prfile_fsnext_fn)(uintptr_t)(fsys_base + FSYS_PRFILE_FSNEXT);
        g_pf2_fopen         = (lut_pf2_fopen_fn)(uintptr_t)(fsys_base + FSYS_PF2_FOPEN);
        g_pf2_fread         = (lut_pf2_fread_fn)(uintptr_t)(fsys_base + FSYS_PF2_FREAD);
        g_pf2_fclose        = (lut_pf2_fclose_fn)(uintptr_t)(fsys_base + FSYS_PF2_FCLOSE);
    }
    mc_base = a7r3_mod_base("/libInfraMediaCommon.so");
    if (mc_base) {
        g_tntfs_opendir  = (lut_tntfs_opendir_fn)(uintptr_t)(mc_base + MC_TNTFS_OPENDIR);
        g_tntfs_closedir = (lut_tntfs_closedir_fn)(uintptr_t)(mc_base + MC_TNTFS_CLOSEDIR);
        g_tntfs_readdir  = (lut_tntfs_readdir_fn)(uintptr_t)(mc_base + MC_TNTFS_READDIR);
        g_tntfs_fopen    = (lut_tntfs_fopen_fn)(uintptr_t)(mc_base + MC_TNTFS_FOPEN);
        g_tntfs_fclose   = (lut_tntfs_fclose_fn)(uintptr_t)(mc_base + MC_TNTFS_FCLOSE);
        g_tntfs_fread    = (lut_tntfs_fread_fn)(uintptr_t)(mc_base + MC_TNTFS_FREAD);
    }

    if (g_kmod_ready) {
        try_load_bundle_internal(0);
        push_live_apply();
    }

    g_lut_installed = 1;
    a7r3_log_hex("SDK_LUT_READY=",
                 ((unsigned long)(g_kmod_ready ? 1u : 0u) << 16) |
                 ((unsigned long)(unsigned)g_num_looks & 0xffffu));
    return 0;
}

void a7r3_lut_remove(void)
{
    if (!g_lut_installed)
        return;
    g_selected_idx = 0;
    if (g_kmod_ready)
        kmod_write(A7R3_LUT_FD_SEL, 0UL, 0UL);
    g_lut_installed = 0;
    a7r3_log_hex("SDK_LUT_RESTORED=", 1UL);
}

void a7r3_lut_reset(void)
{
    g_selected_idx = 0;
    g_strength_idx = 9;
    g_contrast_idx = 3;
    g_sat_idx      = 3;
    g_fade_idx     = 0;
    push_live_apply();
}

int a7r3_lut_is_ready(void)
{
    if (!g_lut_installed)
        return 0;
    if (!g_kmod_ready && kmod_check_ready()) {
        g_kmod_ready = 1;
        try_load_bundle_internal(0);
    }
    return g_kmod_ready;
}

int a7r3_lut_count(void)
{
    return 1 + g_num_looks;
}

const char *a7r3_lut_get_name(int idx)
{
    if (idx <= 0 || idx > g_num_looks)
        return "关闭";
    return g_look_names[idx][0] ? g_look_names[idx] : "LUT";
}

int a7r3_lut_get_selected(void)
{
    return g_selected_idx;
}

void a7r3_lut_select(int idx)
{
    if (idx < 0 || idx > g_num_looks)
        idx = 0;
    g_selected_idx = idx;
    push_live_apply();
    a7r3_log_hex("SDK_LUT_SEL=", (unsigned long)(unsigned)idx);
}

int a7r3_lut_get_strength(void) { return g_strength_idx; }

void a7r3_lut_set_strength(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 9) idx = 9;
    g_strength_idx = idx;
    push_live_apply();
}

int a7r3_lut_get_contrast(void) { return g_contrast_idx; }

void a7r3_lut_set_contrast(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 6) idx = 6;
    g_contrast_idx = idx;
    push_live_apply();
}

int a7r3_lut_get_sat(void) { return g_sat_idx; }

void a7r3_lut_set_sat(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 6) idx = 6;
    g_sat_idx = idx;
    push_live_apply();
}

int a7r3_lut_get_fade(void) { return g_fade_idx; }

void a7r3_lut_set_fade(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 9) idx = 9;
    g_fade_idx = idx;
    push_live_apply();
}

int a7r3_lut_rescan_sd_sync(void)
{
    if (!a7r3_lut_is_ready())
        return -1;
    return try_load_bundle_internal(1);
}
