#include "a7r3_lut.h"
#include "a7r3_sys.h"
#include "../kmod/a7r3_fl4_abi.h"
#include "a7r3_lut_zh_names.h"

#define RAM_LOOK_PATH   "/tmp_bt/a7r3_looks.bin"
#define RAM_INDEX_PATH  "/tmp_bt/a7r3_packs.txt"
#define RAM_DIGEST_PATH "/tmp_bt/a7r3_lut.dig"
#define BUNDLE_HEADER   20u
#define BUNDLE_ENTRY    2156u
#define BUNDLE_MAX      (BUNDLE_HEADER + A7R3_LUT_MAX_LOOKS * BUNDLE_ENTRY + 4u)
/* One merged catalog assembled from every .bin found in LUT\ and ZVC\. */
#define BUNDLE_BUF_CAP  BUNDLE_MAX

/* ZPLOOK01 (.zplook) container: same idea, different entry layout.  Entries are
 * transcoded into the merged ZVLOOK01 catalog at load time; a relative matrix
 * (flags bit1) keeps its relative values and lets the kernel multiply. */
#define ZPL_HEADER      24u
#define ZPL_ENTRY       2604u
#define ZPL_MAX_BYTES   (ZPL_HEADER + (unsigned)A7R3_LUT_MAX_LOOKS * ZPL_ENTRY + 4u)

/* Verified A7R3 v3.10 libInfraFsys.so + libInfraMediaCommon.so offsets */
#define FSYS_GET_DRV_FROM_PATH 0x00016AF1UL  /* CARRIED: was 0x00016AF1 */
#define FSYS_GET_DEV_MUTEX_ID  0x00016A11UL  /* CARRIED: was 0x00016A11 */
#define FSYS_UNLOCK_DEVICE     0x00024F09UL  /* CARRIED: was 0x00024F09 */
#define FSYS_GET_MOUNT_DRIVES  0x00017D71UL  /* CARRIED: was 0x00017D71 */
#define FSYS_SET_CONTEXT       0x0002501DUL  /* CARRIED: was 0x0002501D */
#define FSYS_PRFILE_FSFIRST    0x0002033DUL  /* CARRIED: was 0x0002033D */
#define FSYS_PRFILE_FSNEXT     0x00020531UL  /* CARRIED: was 0x00020531 */
#define FSYS_PF2_FOPEN         0x0002CB85UL  /* CARRIED: was 0x0002CB85 */
#define FSYS_PF2_FREAD         0x0002CC31UL  /* CARRIED: was 0x0002CC31 */
#define FSYS_PF2_FCLOSE        0x0002C9F9UL  /* CARRIED: was 0x0002C9F9 */

#define MC_TNTFS_OPENDIR       0x0001A2B1UL  /* VERIFIED: was 0x0001A2B1 */
#define MC_TNTFS_CLOSEDIR      0x0001A3B5UL  /* VERIFIED: was 0x0001A3B5 */
#define MC_TNTFS_READDIR       0x0001A471UL  /* VERIFIED: was 0x0001A471 */
#define MC_TNTFS_FOPEN         0x0001AA89UL  /* VERIFIED: was 0x0001AA89 */
#define MC_TNTFS_FCLOSE        0x0001ABB1UL  /* VERIFIED: was 0x0001ABB1 */
#define MC_TNTFS_FREAD         0x0001AC6DUL  /* VERIFIED: was 0x0001AC6D */

typedef int      (*lut_fsys_get_drv_fn)(const char *path, void **out_drv);
typedef int      (*lut_fsys_get_mutex_fn)(const char *dev_path);   /* returns id */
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
static int g_contrast_idx = 6; /* 0 -> index 6 of -6..+6 */
static int g_sat_idx      = 6; /* 0 */
static int g_hi_idx       = 6; /* 0 */
static int g_sh_idx       = 6; /* 0 */
static int g_fade_idx     = 0; /* 0 */
/* LUT Detail (ported Picture-Profile Detail group).  Value indices follow the
 * menu option indices: Level 0..14 => -7..+7, VH 0..4 => -2..+2,
 * BW 0..4 => Type1..Type5, Mode 0=Auto/1=Manual, Limit/Crisp 0..7, Hi 0..4.
 * State is global like the other LUT adjustments, not per-look. */
/* v2.4.1 defaults: Level -7, Mode Manual, V/H 0, B/W Type3,
 * Limit 0, Crispening 0, Hi 0.  These are also re-applied on every actual
 * LUT switch (B semantics; see a7r3_lut_select). */
static int g_detail_level_idx = 0;  /* -7 */
static int g_detail_mode_idx  = 1;  /* Manual */
static int g_detail_vh_idx    = 2;  /* 0 */
static int g_detail_bw_idx    = 2;  /* Type3 */
static int g_detail_limit_idx = 0;  /* 0 */
static int g_detail_crisp_idx = 0;  /* 0 */
static int g_detail_hi_idx    = 0;  /* 0 */
/* Detail is double-gated: kernel ABI >= 3 AND /tmp_bt/addon_lutdetail.
 * g_detail_armed is our successful-ARM ownership mirror and starts disarmed.
 * g_detail_off_clean records that a DISARM actually returned 0 since the
 * last ARM/install; until then the gate-off path sends one idempotent DISARM
 * even if this instance never armed, clearing a stale armed FL4 left by a
 * previous addon instance.  g_detail_applied/pending only flip on a real
 * SET rc==0 / dirty edit, so a failed SET is retried with bounded backoff. */
#define LUT_DETAIL_GATE "/tmp_bt/addon_lutdetail"
#define LUT_DETAIL_ARM_RETRY_FIRST_MS  1000u
#define LUT_DETAIL_ARM_RETRY_MAX_MS    30000u
#define LUT_DETAIL_SET_RETRY_FIRST_MS  200u
#define LUT_DETAIL_SET_RETRY_MAX_MS    2000u
#define LUT_DETAIL_DISARM_RETRY_FIRST_MS 200u
#define LUT_DETAIL_DISARM_RETRY_MAX_MS   5000u
#define LUT_DETAIL_DISARM_TEARDOWN_TRIES 8
static int g_detail_armed;
static int g_detail_gate_seen = -1;
static int g_detail_applied;
static int g_detail_pending;
static int g_detail_off_clean;
static unsigned g_detail_arm_next_ms;
static int g_detail_arm_backoff_ms;
static unsigned g_detail_set_next_ms;
static int g_detail_set_backoff_ms;
static unsigned g_detail_disarm_next_ms;
static int g_detail_disarm_backoff_ms;
static int g_lut_remove_pending;
static uint8_t g_look_mono[A7R3_LUT_MAX_LOOKS];  /* 1 = monochrome look */

static char g_look_names[A7R3_LUT_MAX_TOTAL][32];
static uint8_t g_bundle_buf[BUNDLE_BUF_CAP] __attribute__((aligned(16)));
static uint8_t g_file_buf[ZPL_MAX_BYTES] __attribute__((aligned(16)));
static char g_merge_names[A7R3_LUT_MAX_TOTAL][32];
static unsigned g_merge_count;
/* Per-pack view: every .bin on the card becomes one selectable pack. */
static char g_pack_name[A7R3_LUT_MAX_PACKS][32];
static uint16_t g_pack_first[A7R3_LUT_MAX_PACKS];   /* 0-based offset */
static uint16_t g_pack_cnt[A7R3_LUT_MAX_PACKS];
static int g_pack_num;
static int g_pack_sel;                              /* 0 = all packs */
/* Native-menu name language: 0 = original upstream names (default), 1 = pure
 * Chinese aliases.  Display-only; never uploaded to the kernel. */
static int g_name_lang = A7R3_LUT_NAME_LANG_ORIGINAL;
static A7r3LookSlotPacket g_pkt __attribute__((aligned(16)));
/* PrFILE2 find state.  MUST match the shutter-sfx scanner (2112 bytes): with a
 * smaller buffer fsnext() cannot continue the enumeration, so a directory with
 * several packs only ever yields its first file. */
static uint8_t g_find_info[2112] __attribute__((aligned(16)));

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

static int ends_with_ci(const char *s, const char *ext)
{
    unsigned len = 0u, elen = 0u, i;
    if (!s || !ext)
        return 0;
    while (s[len])
        len++;
    while (ext[elen])
        elen++;
    if (!elen || len < elen)
        return 0;
    for (i = 0u; i < elen; i++) {
        char a = s[len - elen + i];
        char b = ext[i];
        if (a >= 'A' && a <= 'Z')
            a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z')
            b = (char)(b + ('a' - 'A'));
        if (a != b)
            return 0;
    }
    return 1;
}

/* 1 = supported LUT pack file.  *out_max is the largest file we will read. */
static int lut_file_kind(const char *fname, uint32_t size, unsigned *out_max)
{
    /* size == 0xFFFFFFFFu means the directory entry carried no size (TNTFS):
     * only the extension decides, the read loop is capped by *out_max. */
    if (ends_with_ci(fname, ".bin")) {
        if (size != 0xffffffffu && (size < BUNDLE_HEADER + 4u || size > BUNDLE_MAX))
            return 0;
        *out_max = BUNDLE_MAX;
        return 1;
    }
    if (ends_with_ci(fname, ".zplook") || ends_with_ci(fname, ".zpl")) {
        if (size != 0xffffffffu && (size < ZPL_HEADER + 4u || size > ZPL_MAX_BYTES))
            return 0;
        *out_max = ZPL_MAX_BYTES;
        return 1;
    }
    return 0;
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

static void wr_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

/* "a7r3_looks_kodak.bin" -> "kodak"; keeps the case of whatever is on the card
 * so the menu shows the same words as the files the user copied. */
static void pack_short_name(const char *fname, char out[32])
{
    static const char prefix[] = "a7r3_looks_";
    const unsigned plen = sizeof(prefix) - 1u;
    const char *s = fname;
    unsigned n = 0u, j;
    int match = 1;
    unsigned cap;

    out[0] = 0;
    if (!fname || !fname[0]) {
        str_copy_cap(out, "LUT", 32u);
        return;
    }
    while (fname[n] && fname[n] != '.')
        n++;
    if (n > plen) {
        for (j = 0u; j < plen; j++) {
            char a = s[j];
            if (a >= 'A' && a <= 'Z')
                a = (char)(a + 32);
            if (a != prefix[j]) {
                match = 0;
                break;
            }
        }
        if (match) {
            s += plen;
            n -= plen;
        }
    }
    if (!n) {
        str_copy_cap(out, "LUT", 32u);
        return;
    }
    cap = (n + 1u > 32u) ? 32u : n + 1u;
    str_copy_cap(out, s, cap);
}

/* ---- monochrome detection (V1.40) ---------------------------------------
 * Upstream marks a look as monochrome and then forces the saturation axis to 0
 * so a B&W style cannot be recoloured.  Same rule here: the id tokens
 * "mono"/"sepia", or a matrix whose three rows are nearly identical.
 */
static int rd_le16s(const uint8_t *p)
{
    return (int)(int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static int str_has_ci(const char *s, unsigned cap, const char *needle)
{
    unsigned i, k;

    for (i = 0u; i + 1u < cap && s[i]; i++) {
        for (k = 0u; needle[k]; k++) {
            char a = s[i + k];
            char b = needle[k];
            if (!a)
                return 0;
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b)
                break;
        }
        if (!needle[k])
            return 1;
    }
    return 0;
}

static int entry_is_mono(const uint8_t *e, const char *id)
{
    int c;

    if (str_has_ci(id, 32u, "mono") || str_has_ci(id, 32u, "sepia"))
        return 1;
    for (c = 0; c < 3; c++) {
        int r0 = rd_le16s(e + 112u + (unsigned)c * 2u);
        int r1 = rd_le16s(e + 112u + (unsigned)(3 + c) * 2u);
        int r2 = rd_le16s(e + 112u + (unsigned)(6 + c) * 2u);
        int d0 = r0 - r1;
        int d1 = r1 - r2;
        if (d0 < 0) d0 = -d0;
        if (d1 < 0) d1 = -d1;
        if (d0 > 2 || d1 > 2)
            return 0;
    }
    return 1;
}

/* Every load path (multi-pack merge, RAM packs, single bundle) ends with the
 * catalog in g_bundle_buf as ZVLOOK01 entries, so rebuild the flags once. */
static void refresh_mono_flags(int count)
{
    int i;

    for (i = 0; i < A7R3_LUT_MAX_LOOKS; i++)
        g_look_mono[i] = 0u;
    for (i = 0; i < count && i < A7R3_LUT_MAX_LOOKS; i++) {
        const uint8_t *e = g_bundle_buf + BUNDLE_HEADER + (unsigned)i * BUNDLE_ENTRY;
        char id[33];
        unsigned k;

        for (k = 0u; k < 32u && e[k]; k++)
            id[k] = (char)e[k];
        id[k] = '\0';
        g_look_mono[i] = entry_is_mono(e, id) ? 1u : 0u;
    }
    a7r3_log_hex("SDK_LUT_MONO=",
                 (unsigned long)((g_selected_idx > 0 && g_selected_idx <= A7R3_LUT_MAX_LOOKS)
                                     ? g_look_mono[g_selected_idx - 1] : 0u));
}

/* Validate one SD pack and append its looks to the merged catalog.  Any pack
 * that fails the camera's own checks is skipped as a whole (never half-merged),
 * so a single bad file cannot poison the list. */
static int parse_and_validate_bundle(const uint8_t *buf, unsigned len,
                                     int *out_count, uint32_t *out_digest,
                                     char names[A7R3_LUT_MAX_TOTAL][32]);

/* Forward declaration: the .zplook merge path validates names before the
 * shared helper is defined further down. */
static int validate_entry_text(const uint8_t *src, unsigned size, char *short_name);

/* Transcode one ZPLOOK01 entry into the merged catalog's ZVLOOK01 layout. */
static int zpl_entry_to_zvl(const uint8_t *e, uint8_t *out)
{
    uint32_t mask = rd_le32(e + 112u);
    uint32_t flags = rd_le32(e + 116u) & A7R3_LUT_SLOT_FLAG_MATRIX_MUL;
    uint32_t prev = 0u;
    unsigned j;

    if (!mask || (mask & ~15u) || (flags != 0u && flags != A7R3_LUT_SLOT_FLAG_MATRIX_MUL))
        return -1;
    mem_zero_u8(out, BUNDLE_ENTRY);
    mem_copy_u8(out, e, 96u);                     /* id (32) + display name (64) */
    wr_le32(out + 96u, mask);
    wr_le32(out + 100u, (mask & 8u) ? 1u : 0u);   /* grid_enabled */
    out[110] = (uint8_t)flags;                    /* relative-matrix flag */
    mem_copy_u8(out + 112u, e + 120u, 18u);       /* matrix */
    mem_copy_u8(out + 132u, e + 156u, 16u);       /* coef */
    for (j = 0u; j < 96u; j++) {
        uint32_t y16 = rd_le32(e + 2196u + j * 4u);
        uint32_t y10 = (y16 + 32u) >> 6;
        if (y10 > 1023u)
            y10 = 1023u;
        if (y10 < prev)
            y10 = prev;
        wr_le32(out + 148u + j * 4u, y10);
        prev = y10;
    }
    mem_copy_u8(out + 532u, e + 192u, 1620u);     /* 3D grid */
    wr_le32(out + BUNDLE_ENTRY - 4u, ieee_crc32(out, BUNDLE_ENTRY - 4u));
    return 0;
}

static int merge_zpl_file(const uint8_t *buf, unsigned len, const char *fname)
{
    static char names[A7R3_LUT_MAX_TOTAL][32];
    uint32_t count, i, added = 0u;
    int pack = g_pack_num;

    if (len < ZPL_HEADER + 4u || len > ZPL_MAX_BYTES)
        return -1;
    if (rd_le32(buf + 8u) != 1u || rd_le32(buf + 16u) != ZPL_ENTRY)
        return -1;
    count = rd_le32(buf + 12u);
    if (!count || count > A7R3_LUT_MAX_LOOKS ||
        len != ZPL_HEADER + count * ZPL_ENTRY + 4u)
        return -1;
    if (ieee_crc32(buf, len - 4u) != rd_le32(buf + len - 4u))
        return -1;
    str_copy_cap(names[0], "鍏抽棴", 32u);
    if (pack < A7R3_LUT_MAX_PACKS) {
        g_pack_first[pack] = (uint16_t)g_merge_count;
        g_pack_cnt[pack] = 0u;
        g_pack_name[pack][0] = 0;
        pack_short_name(fname, g_pack_name[pack]);
    }
    for (i = 0u; i < count; i++) {
        const uint8_t *e = buf + ZPL_HEADER + i * ZPL_ENTRY;
        uint8_t *dst;
        unsigned n = g_merge_count;
        if (n >= A7R3_LUT_MAX_LOOKS) {
            a7r3_log_hex("SDK_LUT_FULL=", (unsigned long)n);
            break;
        }
        if (ieee_crc32(e, ZPL_ENTRY - 4u) != rd_le32(e + ZPL_ENTRY - 4u))
            return -1;
        if (validate_entry_text(e, 32u, NULL) != 0 ||
            validate_entry_text(e + 32u, 64u, names[i + 1u]) != 0)
            return -1;
        dst = g_bundle_buf + BUNDLE_HEADER + n * BUNDLE_ENTRY;
        if (zpl_entry_to_zvl(e, dst) != 0)
            return -1;
        str_copy_cap(g_merge_names[n + 1u], names[i + 1u], 32u);
        g_merge_count = n + 1u;
        added++;
    }
    if (pack < A7R3_LUT_MAX_PACKS && added > 0u) {
        g_pack_cnt[pack] = (uint16_t)added;
        g_pack_num = pack + 1;
    }
    a7r3_log_hex("SDK_LUT_ZPL=",
                 ((unsigned long)count << 8) | (unsigned long)(g_merge_count & 0xffu));
    return (int)added;
}

static int merge_file(const uint8_t *buf, unsigned len, const char *fname)
{
    static char names[A7R3_LUT_MAX_TOTAL][32];
    int cnt = 0;
    uint32_t digest = 0u;
    unsigned i, added = 0u;
    int pack = g_pack_num;

    if (len >= ZPL_HEADER + 4u && a7r3_bytes_eq((const char *)buf, "ZPLOOK01", 8u))
        return merge_zpl_file(buf, len, fname);
    if (parse_and_validate_bundle(buf, len, &cnt, &digest, names) != 0)
        return -1;
    if (pack < A7R3_LUT_MAX_PACKS) {
        g_pack_first[pack] = (uint16_t)g_merge_count;
        g_pack_cnt[pack] = 0u;
        g_pack_name[pack][0] = 0;
        pack_short_name(fname, g_pack_name[pack]);
    }
    for (i = 0u; i < (unsigned)cnt; i++) {
        unsigned n = g_merge_count;
        if (n >= A7R3_LUT_MAX_LOOKS) {
            a7r3_log_hex("SDK_LUT_FULL=", (unsigned long)n);
            break;
        }
        mem_copy_u8(g_bundle_buf + BUNDLE_HEADER + n * BUNDLE_ENTRY,
                    (void *)(buf + BUNDLE_HEADER + i * BUNDLE_ENTRY), BUNDLE_ENTRY);
        str_copy_cap(g_merge_names[n + 1u], names[i + 1u], 32u);
        g_merge_count = n + 1u;
        added++;
    }
    if (pack < A7R3_LUT_MAX_PACKS && added > 0u) {
        g_pack_cnt[pack] = (uint16_t)added;
        g_pack_num = pack + 1;
    }
    a7r3_log_hex("SDK_LUT_PACK=",
                 ((unsigned long)(unsigned)cnt << 8) | (unsigned long)(g_merge_count & 0xffu));
    return (int)added;
}

/* Write the merged header + whole-file CRC and report the digest. */
static int finalize_merged(unsigned *out_len, uint32_t *out_digest)
{
    uint32_t cnt = g_merge_count;
    uint32_t crc;

    if (!cnt)
        return 0;
    mem_copy_u8(g_bundle_buf, "ZVLOOK01", 8u);
    wr_le32(g_bundle_buf + 8u, 1u);
    wr_le32(g_bundle_buf + 12u, cnt);
    wr_le32(g_bundle_buf + 16u, BUNDLE_ENTRY);
    crc = ieee_crc32(g_bundle_buf, BUNDLE_HEADER + cnt * BUNDLE_ENTRY);
    wr_le32(g_bundle_buf + BUNDLE_HEADER + cnt * BUNDLE_ENTRY, crc);
    g_merge_names[0][0] = 0;
    str_copy_cap(g_merge_names[0], "关闭", 32u);
    *out_len = BUNDLE_HEADER + cnt * BUNDLE_ENTRY + 4u;
    *out_digest = crc;
    return (int)cnt;
}

static long kmod_write(unsigned fd, unsigned long buf_arg, unsigned long count)
{
    return a7r3_sys3(A7R3_SYS_WRITE, (long)fd, (long)buf_arg, (long)count);
}

/* Kernel ABI reported by the module: 2 = 20-step strength + matrix flags.
 * An older module (or none) answers -22/-1: keep the legacy 10-step behaviour
 * and log the mismatch once instead of disabling LUT. */
static int g_kmod_abi = 1;

static int kmod_query_abi(void)
{
    long rc = kmod_write(A7R3_LUT_FD_ABI, 0UL, 0UL);

    if (rc >= 1L && rc <= 16L)
        return (int)rc;
    return 1;
}

static int kmod_check_ready(void)
{
    if (kmod_write(A7R3_LUT_FD_STAT, 0UL, 0UL) != 0L)
        return 0;
    g_kmod_abi = kmod_query_abi();
    a7r3_log_hex("SDK_LUT_ABI=", (unsigned long)g_kmod_abi);
    if (g_kmod_abi < (int)A7R3_LUT_ABI_CURRENT)
        a7r3_log_hex("SDK_LUT_ABI_MISMATCH=", (unsigned long)A7R3_LUT_ABI_CURRENT);
    return 1;
}

/* ---- LUT Detail transport gate -------------------------------------------
 * The FL4 module starts disarmed.  User space only sends ARM when the
 * default-off gate exists AND the loaded kernel is ABI >= 3, and only then
 * sends SET/RESET.  The gate is re-evaluated from install/ready/tick paths:
 * removing it sends DISARM (retried by the kernel contract on -5), adding it
 * arms and publishes the current user-space Detail group once. */
static int lut_detail_gate_on(void)
{
    return a7r3_file_exists(LUT_DETAIL_GATE) ? 1 : 0;
}

static int lut_detail_time_due(unsigned now, unsigned next_ms)
{
    return next_ms == 0u || (int)(now - next_ms) >= 0;
}

/* Exponential, capped retry scheduling.  Times are 32-bit ms with wrap-safe
 * comparisons; callers always retry only a bounded number of attempts per
 * call and never sleep/loop here. */
static void lut_detail_schedule(unsigned *next_ms, int *backoff_ms,
                                unsigned first_ms, unsigned max_ms,
                                unsigned now)
{
    unsigned b;

    if (*backoff_ms < (int)first_ms)
        b = first_ms;
    else {
        b = (unsigned)*backoff_ms;
        if (b < max_ms) {
            b <<= 1;
            if (b > max_ms)
                b = max_ms;
        }
    }
    *backoff_ms = (int)b;
    *next_ms = now + b;
}

/* Observe the gate edge: re-opening it permits one fresh ARM attempt (and SET
 * retry) immediately; closing it permits an immediate cleanup attempt.  This
 * is where a gateway reopen resets a -95 ARM backoff. */
static int lut_detail_gate_observe(void)
{
    int gate = lut_detail_gate_on();

    if (g_detail_gate_seen != gate) {
        g_detail_gate_seen = gate;
        a7r3_log_hex("SDK_LUT_DETAIL_GATE=", gate ? 1UL : 0UL);
        g_detail_disarm_next_ms = 0u;
        g_detail_disarm_backoff_ms = 0;
        if (gate) {
            g_detail_arm_next_ms = 0u;
            g_detail_arm_backoff_ms = 0;
            g_detail_set_next_ms = 0u;
            g_detail_set_backoff_ms = 0;
        }
    }
    return gate;
}

static void lut_detail_mark_dirty(void)
{
    g_detail_pending = 1;
    g_detail_applied = 0;
    g_detail_set_next_ms = 0u;
    g_detail_set_backoff_ms = 0;
}

static A7r3Detail current_detail(void)
{
    A7r3Detail d;
    int li = g_detail_level_idx;
    int vi = g_detail_vh_idx;

    if (li < 0) li = 0; else if (li > 14) li = 14;
    if (vi < 0) vi = 0; else if (vi > 4) vi = 4;
    d.level = (int8_t)(li - 7);
    d.mode  = (uint8_t)(g_detail_mode_idx ? 1u : 0u);
    d.vh    = (int8_t)(vi - 2);
    d.bw    = (uint8_t)g_detail_bw_idx;
    d.limit = (uint8_t)g_detail_limit_idx;
    d.crisp = (uint8_t)g_detail_crisp_idx;
    d.hi    = (uint8_t)g_detail_hi_idx;
    return d;
}

static int lut_detail_arm(unsigned now)
{
    long rc;

    if (g_detail_armed)
        return 1;
    if (!g_lut_installed || !g_kmod_ready || g_kmod_abi < 3)
        return 0;
    if (!lut_detail_time_due(now, g_detail_arm_next_ms))
        return 0;
    rc = kmod_write(A7R3_LUT_FD_DETAIL, 0UL, (unsigned long)A7R3_DETAIL_CMD_ARM);
    if (rc == 0L) {
        g_detail_armed = 1;
        g_detail_off_clean = 0;      /* the kernel may now be armed again */
        g_detail_applied = 0;
        g_detail_pending = 1;        /* always publish the current group after ARM */
        g_detail_arm_next_ms = 0u;
        g_detail_arm_backoff_ms = 0;
        g_detail_set_next_ms = 0u;
        g_detail_set_backoff_ms = 0;
        a7r3_log_hex("SDK_LUT_DETAIL_ARM=", 1UL);
        return 1;
    }
    /* -95: Detail/CS signature unsupported; other errors are retryable.
     * Back off so ready polls / the 200 ms tick cannot hammer ARM or logs.
     * A gate edge (observe) resets this schedule. */
    a7r3_log_hex("SDK_LUT_DETAIL_ARM_RC=", (unsigned long)rc & 0xffffUL);
    lut_detail_schedule(&g_detail_arm_next_ms, &g_detail_arm_backoff_ms,
                        LUT_DETAIL_ARM_RETRY_FIRST_MS,
                        LUT_DETAIL_ARM_RETRY_MAX_MS, now);
    return 0;
}

/* One periodic DISARM attempt.  Returns 1 when the kernel is known clean,
 * 0 when not due / no ABI3 transport, -1 when the attempt failed (the
 * backoff is advanced and armed/off_clean ownership is left untouched). */
static int lut_detail_disarm_service(unsigned now)
{
    long rc;

    if (!g_kmod_ready || g_kmod_abi < 3)
        return 0;
    if (!g_detail_armed && g_detail_off_clean)
        return 1;
    if (!lut_detail_time_due(now, g_detail_disarm_next_ms))
        return 0;
    rc = kmod_write(A7R3_LUT_FD_DETAIL, 0UL,
                    (unsigned long)A7R3_DETAIL_CMD_DISARM);
    if (rc == 0L) {
        /* Only an acknowledged DISARM clears ownership / claims recovery. */
        g_detail_armed = 0;
        g_detail_pending = 0;
        g_detail_applied = 0;
        g_detail_off_clean = 1;
        g_detail_disarm_next_ms = 0u;
        g_detail_disarm_backoff_ms = 0;
        g_detail_set_next_ms = 0u;
        g_detail_set_backoff_ms = 0;
        g_detail_arm_next_ms = 0u;
        g_detail_arm_backoff_ms = 0;
        a7r3_log_hex("SDK_LUT_DETAIL_DISARM=", 1UL);
        return 1;
    }
    a7r3_log_hex("SDK_LUT_DETAIL_DISARM_RC=", (unsigned long)rc & 0xffffUL);
    lut_detail_schedule(&g_detail_disarm_next_ms,
                        &g_detail_disarm_backoff_ms,
                        LUT_DETAIL_DISARM_RETRY_FIRST_MS,
                        LUT_DETAIL_DISARM_RETRY_MAX_MS, now);
    return -1;
}

/* Teardown/remove path: bounded deep retry (hot staging -16 / restore -5 may
 * become clean shortly after).  On failure the ownership mirror (armed/
 * pending/applied/off_clean) is kept untouched, so a later sync/remove retry
 * -- or the next instance's gate-off unconditional DISARM -- remains
 * responsible for the cleanup.  NEVER loops forever. */
int a7r3_lut_detail_disarm(void)
{
    int tries;
    unsigned now;

    if (!g_kmod_ready || g_kmod_abi < 3)
        return 0;
    if (!g_detail_armed && g_detail_off_clean)
        return 0;
    for (tries = 0; tries < LUT_DETAIL_DISARM_TEARDOWN_TRIES; tries++) {
        long rc = kmod_write(A7R3_LUT_FD_DETAIL, 0UL,
                             (unsigned long)A7R3_DETAIL_CMD_DISARM);
        if (rc == 0L) {
            g_detail_armed = 0;
            g_detail_pending = 0;
            g_detail_applied = 0;
            g_detail_off_clean = 1;
            g_detail_disarm_next_ms = 0u;
            g_detail_disarm_backoff_ms = 0;
            g_detail_set_next_ms = 0u;
            g_detail_set_backoff_ms = 0;
            g_detail_arm_next_ms = 0u;
            g_detail_arm_backoff_ms = 0;
            a7r3_log_hex("SDK_LUT_DETAIL_DISARM=", 1UL);
            return 0;
        }
        a7r3_log_hex("SDK_LUT_DETAIL_DISARM_RC=", (unsigned long)rc & 0xffffUL);
        if (tries + 1 < LUT_DETAIL_DISARM_TEARDOWN_TRIES)
            a7r3_nanosleep_ms(10u);
    }
    now = a7r3_now_ms();
    lut_detail_schedule(&g_detail_disarm_next_ms,
                        &g_detail_disarm_backoff_ms,
                        LUT_DETAIL_DISARM_RETRY_FIRST_MS,
                        LUT_DETAIL_DISARM_RETRY_MAX_MS, now);
    a7r3_log_hex("SDK_LUT_DETAIL_DISARM_FAIL=", 1UL);
    return -1;
}

static int lut_detail_try_set(unsigned now)
{
    uint32_t bits;
    long rc;

    if (!g_detail_armed || !g_kmod_ready || g_kmod_abi < 3)
        return 0;
    if (!g_detail_pending)
        return 1;
    if (!lut_detail_time_due(now, g_detail_set_next_ms))
        return 0;
    bits = a7r3_lut_pack_detail(current_detail());
    rc = kmod_write(A7R3_LUT_FD_DETAIL, (unsigned long)bits,
                    (unsigned long)A7R3_DETAIL_CMD_SET);
    a7r3_log_hex("SDK_LUT_DETAIL=", (unsigned long)bits);
    if (rc == 0L) {
        g_detail_pending = 0;
        g_detail_applied = 1;
        g_detail_set_next_ms = 0u;
        g_detail_set_backoff_ms = 0;
        return 1;
    }
    g_detail_applied = 0;             /* a failed SET is never "applied" */
    a7r3_log_hex("SDK_LUT_DETAIL_RC=", (unsigned long)rc & 0xffffUL);
    if (rc == -13L) {
        /* Kernel says it is disarmed: drop the stale ownership mirror and let
         * a later ARM attempt (with its own backoff) re-establish it. */
        g_detail_armed = 0;
        g_detail_off_clean = 0;
        g_detail_set_next_ms = 0u;
        g_detail_set_backoff_ms = 0;
        a7r3_log_hex("SDK_LUT_DETAIL_LOST_ARM=", 1UL);
        lut_detail_schedule(&g_detail_arm_next_ms, &g_detail_arm_backoff_ms,
                            LUT_DETAIL_SET_RETRY_FIRST_MS,
                            LUT_DETAIL_DISARM_RETRY_MAX_MS, now);
    } else {
        lut_detail_schedule(&g_detail_set_next_ms, &g_detail_set_backoff_ms,
                            LUT_DETAIL_SET_RETRY_FIRST_MS,
                            LUT_DETAIL_SET_RETRY_MAX_MS, now);
    }
    return 0;
}

/* One state-machine step: gate ON -> ARM (if needed) + pending SET;
 * gate OFF -> cleanup, even when this instance never armed (stale FL4).
 * Never spins; failures only advance a bounded backoff schedule. */
static void lut_detail_step(unsigned now)
{
    int gate;

    if (!g_lut_installed || !g_kmod_ready || g_kmod_abi < 3)
        return;
    if (g_lut_remove_pending)
        return;
    gate = lut_detail_gate_observe();
    if (gate) {
        if (!g_detail_armed && !lut_detail_arm(now))
            return;
        if (g_detail_pending)
            (void)lut_detail_try_set(now);
    } else {
        (void)lut_detail_disarm_service(now);
    }
}

static void push_detail_apply(void)
{
    /* A userland value change invalidates applied immediately; only a later
     * SET rc==0 may mark it applied again. */
    lut_detail_mark_dirty();
    lut_detail_step(a7r3_now_ms());
}

static void lut_detail_finish_remove(void)
{
    g_selected_idx = 0;
    if (g_kmod_ready)
        kmod_write(A7R3_LUT_FD_SEL, 0UL, 0UL);
    g_lut_installed = 0;
    g_lut_remove_pending = 0;
    a7r3_log_hex("SDK_LUT_RESTORED=", 1UL);
}

void a7r3_lut_detail_sync(void)
{
    unsigned now;

    if (!g_lut_installed)
        return;
    now = a7r3_now_ms();
    if (g_lut_remove_pending) {
        /* A teardown was deferred because DISARM failed (-16/-5).  Retry via
         * the bounded DISARM backoff; finish the removal only on rc==0. */
        if (lut_detail_disarm_service(now) == 1)
            lut_detail_finish_remove();
        return;
    }
    lut_detail_step(now);
}

int a7r3_lut_detail_available(void)
{
    return g_lut_installed && !g_lut_remove_pending &&
           g_kmod_ready && g_kmod_abi >= 3 &&
           g_detail_gate_seen == 1 && lut_detail_gate_on() &&
           g_detail_armed && g_detail_applied && !g_detail_pending;
}

static int lut_strength_max(void)
{
    return (g_kmod_abi >= 2) ? (int)A7R3_LUT_STRENGTH_MAX - 1 : 9;
}

static A7r3LookAdjust current_adjust(void)
{
    static const int8_t lvl13[13] = {
        -6, -5, -4, -3, -2, -1, 0, 1, 2, 3, 4, 5, 6
    };
    A7r3LookAdjust a;
    int ci = g_contrast_idx;
    int si = g_sat_idx;
    int hi = g_hi_idx;
    int sh = g_sh_idx;
    int fi = g_fade_idx;
    int ti = g_strength_idx;

    if (ci < 0) ci = 0; else if (ci > 12) ci = 12;
    if (si < 0) si = 0; else if (si > 12) si = 12;
    if (hi < 0) hi = 0; else if (hi > 12) hi = 12;
    if (sh < 0) sh = 0; else if (sh > 12) sh = 12;
    if (fi < 0) fi = 0; else if (fi > 9) fi = 9;
    /* Strength index follows the loaded kernel's ABI (19 = 200%).  Clamping it
     * to 9 here silently turned every 110%..200% step into 100%. */
    if (ti < 0) ti = 0; else if (ti > lut_strength_max()) ti = lut_strength_max();

    a.contrast   = lvl13[ci];
    a.highlights = lvl13[hi];
    a.shadows    = lvl13[sh];
    /* A monochrome look must not be recoloured by the saturation axis. */
    a.saturation = (g_selected_idx > 0 && g_selected_idx <= A7R3_LUT_MAX_LOOKS &&
                    g_look_mono[g_selected_idx - 1])
                       ? 0
                       : lvl13[si];
    a.fade       = (uint8_t)fi;
    a.strength10 = (uint8_t)(ti + 1);
    return a;
}

static void push_live_apply(void)
{
    int sel = g_selected_idx;
    A7r3LookAdjust a;

    if (!g_kmod_ready)
        return;
    if (sel < 0 || sel > g_num_looks)
        sel = 0;
    a = current_adjust();
    a7r3_log_hex("SDK_LUT_ADJ=",
                 ((unsigned long)(unsigned char)(a.contrast + 9) << 24) |
                 ((unsigned long)(unsigned char)(a.saturation + 9) << 16) |
                 ((unsigned long)(unsigned char)(a.highlights + 9) << 8) |
                 (unsigned long)(unsigned char)(a.shadows + 9));
    a7r3_log_hex("SDK_LUT_ADJ2=",
                 ((unsigned long)(unsigned char)a.fade << 8) |
                 (unsigned long)(unsigned char)a.strength10);
    kmod_write(A7R3_LUT_FD_APPLY,
               (unsigned long)a7r3_lut_pack_adjust(a),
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
    /* Byte 110 carries the relative-matrix flag for transcoded .zplook looks. */
    pkt->flags = (e[110] == 2u) ? (uint16_t)A7R3_LUT_SLOT_FLAG_MATRIX_MUL : 0u;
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
            e[110] > 2u || e[111] || e[130] || e[131])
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
    a7r3_log_hex("SDK_LUT_RC_BEGIN=", ((unsigned long)(unsigned)count << 16) |
                 ((unsigned long)rc & 0xffffu));
    if (rc == -16L) {
        uint32_t prev = g_active_digest ? g_active_digest : read_saved_digest();
        a7r3_log_hex("SDK_LUT_RC_DIG=", (unsigned long)prev);
        if (prev) {
            rc = kmod_write(A7R3_LUT_FD_CATALOG, prev,
                            A7R3_LUT_CATALOG_HOT_BEGIN + (unsigned long)count);
            a7r3_log_hex("SDK_LUT_RC_HOT=", (unsigned long)rc & 0xffffu);
        }
        if (rc != 0L) {
            /* No (or stale) digest: ask the module to drop what it holds and
             * redo a plain cold load instead of failing the rescan forever. */
            long rrc = kmod_write(A7R3_LUT_FD_CATALOG, 0UL, A7R3_LUT_CATALOG_RESET);
            a7r3_log_hex("SDK_LUT_RC_RST=", (unsigned long)rrc & 0xffffu);
            if (rrc != 0L)
                return -1;
            g_active_digest = 0u;
            rc = kmod_write(A7R3_LUT_FD_CATALOG, 0UL, (unsigned long)count);
            a7r3_log_hex("SDK_LUT_RC_COLD=", (unsigned long)rc & 0xffffu);
            if (rc != 0L)
                return -1;
            hot = 0;
        } else {
            hot = 1;
        }
    } else if (rc != 0L) {
        return -1;
    }

    for (i = 0u; i < (unsigned)count; i++) {
        long lrc;
        decode_entry_pkt(buf + BUNDLE_HEADER + i * BUNDLE_ENTRY, i, &g_pkt);
        lrc = kmod_write(A7R3_LUT_FD_LOAD, (unsigned long)(uintptr_t)&g_pkt, sizeof(g_pkt));
        if (lrc != 0L) {
            a7r3_log_hex("SDK_LUT_RC_LOAD=", ((unsigned long)i << 16) |
                         ((unsigned long)lrc & 0xffffu));
            kmod_write(A7R3_LUT_FD_CATALOG, 0UL,
                       hot ? A7R3_LUT_CATALOG_HOT_ABORT : A7R3_LUT_CATALOG_ABORT);
            return -1;
        }
    }

    if (hot) {
        unsigned sel = (keep_sel >= 0 && keep_sel <= count) ? (unsigned)keep_sel : 0u;
        uint32_t packed = a7r3_lut_pack_adjust(current_adjust());
        long src = kmod_write(A7R3_LUT_FD_CATALOG, packed, A7R3_LUT_CATALOG_HOT_SEL + sel);
        a7r3_log_hex("SDK_LUT_RC_SEL=", ((unsigned long)sel << 16) | ((unsigned long)src & 0xffffu));
        if (src != 0L ||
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

static int read_file_all(const char *path, uint8_t *buf, unsigned cap, unsigned *out_len)
{
    int fd = a7r3_open(path, A7R3_O_RDONLY, 0);
    unsigned total = 0u;

    if (fd < 0)
        return -1;
    while (total < cap) {
        long got = a7r3_read(fd, buf + total, cap - total);
        if (got <= 0)
            break;
        total += (unsigned)got;
    }
    a7r3_close(fd);
    *out_len = total;
    return (total >= BUNDLE_HEADER + 4u && total < cap) ? (int)total : -1;
}

/* 手机端逐个上传包，并写一行一个文件名的索引；按索引逐包合并，
 * 菜单的「SD 卡 LUT 包」就能显示包名（单一合并包只能显示「全部」）。 */
static int try_load_ram_packs(unsigned *out_len, uint32_t *out_digest)
{
    static char idx[512];
    static char names[A7R3_LUT_MAX_PACKS][64];
    unsigned idx_len = 0u;
    unsigned i = 0u, n = 0u, start = 0u;
    int cnt;

    if (read_file_all(RAM_INDEX_PATH, (uint8_t *)idx, sizeof(idx) - 1u, &idx_len) < 0)
        return -1;
    idx[idx_len] = '\0';

    while (i <= idx_len && n < A7R3_LUT_MAX_PACKS) {
        if (i == idx_len || idx[i] == '\n') {
            unsigned len = i - start;
            if (len > 0u && idx[start + len - 1u] == '\r')
                len--;
            if (len > 0u && len < 63u) {
                mem_copy_u8(names[n], (void *)(idx + start), len);
                names[n][len] = '\0';
                n++;
            }
            start = i + 1u;
        }
        i++;
    }

    g_merge_count = 0u;
    g_pack_num = 0;
    for (i = 0u; i < n; i++) {
        char path[80];
        unsigned k = 0u, len = 0u, j = 0u;
        const char *p = "/tmp_bt/";

        while (*p && k < sizeof(path) - 1u)
            path[k++] = *p++;
        while (names[i][j] && k < sizeof(path) - 1u)
            path[k++] = names[i][j++];
        path[k] = '\0';
        if (read_file_all(path, g_file_buf, BUNDLE_MAX, &len) < 0)
            continue;
        (void)merge_file(g_file_buf, len, names[i]);
    }
    cnt = finalize_merged(out_len, out_digest);
    a7r3_log_hex("SDK_LUT_RAMPACK=",
                 ((unsigned long)n << 16) | (unsigned long)(unsigned)g_pack_num);
    return cnt;
}

static int acquire_drive(char drive, void **out_drv, int *out_mutex, uint8_t *out_fs_type)
{
    char root_path[8];
    void *drv = NULL;
    int mutex_id;
    int rc;
    const uint32_t *state_ptr;

    if (!g_fsys_get_drv || !g_fsys_get_mutex || !g_fsys_unlock_dev)
        return -1;
    root_path[0] = drive;
    root_path[1] = ':';
    root_path[2] = '\\';
    root_path[3] = '\0';

    rc = g_fsys_get_drv(root_path, &drv);
    a7r3_log_hex("SDK_LUT_DRV=",
                 ((unsigned long)(unsigned char)drive << 24) |
                 (((unsigned long)(unsigned)rc & 0xffffu) << 8) |
                 (drv ? 1u : 0u));
    if (rc != 0 || !drv)
        return -1;

    /* A7R3A: g_fsys_get_drv() locks the device on success and returns 0 with
     * the mutex held.  Once get_mutex() gives us a valid id, every exit path
     * below MUST unlock it before returning.  If get_mutex() itself fails we
     * have no id to pass to g_fsys_unlock_dev(); that is an unresolved locked
     * state (logged below), not a second success path.  It must stay visible
     * as acquisition failure rather than silently retrying the same drive. */
    mutex_id = g_fsys_get_mutex((const char *)((const uint8_t *)drv + 0x954));
    a7r3_log_hex("SDK_LUT_MUT=",
                 ((unsigned long)(unsigned char)drive << 16) |
                 ((unsigned long)mutex_id & 0xffffUL));
    if (mutex_id < 0) {
        a7r3_log_hex("SDK_LUT_ACQ_FAIL=", ((unsigned long)(unsigned char)drive << 8) | 1u);
        a7r3_log_hex("SDK_LUT_LOCK_NOID=", (unsigned long)(unsigned char)drive);
        return -1;
    }

    if (!a7r3_pm_readable(drv, 0x980u)) {
        a7r3_log_hex("SDK_LUT_SKIP_PM=", (unsigned long)(unsigned char)drive);
        a7r3_log_hex("SDK_LUT_UNLOCK=", ((unsigned long)(unsigned char)drive << 16) | ((unsigned long)mutex_id & 0xffffu));
        g_fsys_unlock_dev(mutex_id);
        return -1;
    }
    {
        const char *dn = (const char *)drv + 0x954;
        if (a7r3_pm_readable(dn, 11u) && a7r3_bytes_eq(dn, "/dev/nflash", 11u)) {
            a7r3_log_hex("SDK_LUT_SKIP_NFLASH=", (unsigned long)(unsigned char)drive);
            a7r3_log_hex("SDK_LUT_UNLOCK=", ((unsigned long)(unsigned char)drive << 16) | ((unsigned long)mutex_id & 0xffffu));
            g_fsys_unlock_dev(mutex_id);
            return -1;
        }
    }
    if (!a7r3_pm_readable((const uint8_t *)drv + 0x135c, 4u)) {
        a7r3_log_hex("SDK_LUT_SKIP_STATE_PTR=", (unsigned long)(unsigned char)drive);
        a7r3_log_hex("SDK_LUT_UNLOCK=", ((unsigned long)(unsigned char)drive << 16) | ((unsigned long)mutex_id & 0xffffu));
        g_fsys_unlock_dev(mutex_id);
        return -1;
    }
    state_ptr = *(const uint32_t *const *)((const uint8_t *)drv + 0x135c);
    if (!state_ptr || !a7r3_pm_readable(state_ptr, 4u) || ((*state_ptr) & 0x140u) != 0u) {
        a7r3_log_hex("SDK_LUT_STATE=",
                     ((unsigned long)(unsigned char)drive << 16) |
                     (state_ptr ? ((unsigned long)(*state_ptr) & 0xffffu) : 0xffffu));
        a7r3_log_hex("SDK_LUT_UNLOCK=", ((unsigned long)(unsigned char)drive << 16) | ((unsigned long)mutex_id & 0xffffu));
        g_fsys_unlock_dev(mutex_id);
        return -1;
    }
    *out_drv = drv;
    *out_mutex = mutex_id;
    *out_fs_type = a7r3_pm_readable((const uint8_t *)drv + 0x920, 1u)
                 ? *((const uint8_t *)drv + 0x920) : 0u;
    a7r3_log_hex("SDK_LUT_ACQ=",
                 ((unsigned long)(unsigned char)drive << 16) |
                 ((unsigned long)mutex_id & 0xffffu));
    return 0;
}

static int try_read_sd_dir(char drive, const char *subdir, unsigned *out_len)
{
    void *drv = NULL;
    int mutex_id = 0;
    uint8_t fs_type = 0u;
    char fpath[64];
    unsigned added = 0u;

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
        while (rc == 0 && g_merge_count < (unsigned)A7R3_LUT_MAX_LOOKS) {
            const char *fname = *(const char *const *)g_find_info;
            uint8_t fat_attr = g_find_info[0x26];
            uint32_t fsz = rd_le32(g_find_info + 0x08);
            unsigned fmax = 0u;
            if (fname && a7r3_pm_readable(fname, 1u) && !(fat_attr & 0x10u) &&
                fname[0] != '.' && lut_file_kind(fname, fsz, &fmax)) {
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
                    unsigned got_total = 0u;
                    while (got_total < fmax) {
                        uint32_t got = g_pf2_fread(g_file_buf + got_total, 1u,
                                                   fmax - got_total, fp);
                        if (got == 0u)
                            break;
                        got_total += got;
                    }
                    g_pf2_fclose(fp);
                    if (got_total >= BUNDLE_HEADER + 4u) {
                        int n = merge_file(g_file_buf, got_total, fname);
                        if (n > 0)
                            added += (unsigned)n;
                    }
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
                unsigned fmax = 0u;
                if (d_type != 4u && fname[0] != '\0' && fname[0] != '.' &&
                    lut_file_kind(fname, 0xffffffffu, &fmax)) {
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
                        unsigned got_total = 0u;
                        while (got_total < fmax) {
                            int got = g_tntfs_fread(fp, g_file_buf + got_total,
                                                    (int)(fmax - got_total));
                            if (got <= 0)
                                break;
                            got_total += (unsigned)got;
                        }
                        g_tntfs_fclose(fp);
                        if (got_total >= BUNDLE_HEADER + 4u) {
                            int n = merge_file(g_file_buf, got_total, fname);
                            if (n > 0)
                                added += (unsigned)n;
                        }
                    }
                }
            }
            g_tntfs_closedir(dir);
        }
    }

    g_fsys_unlock_dev(mutex_id);
    *out_len = 0u;
    return (added > 0u) ? (int)added : -1;
}

static int try_load_bundle_internal(int prefer_sd)
{
    static const char *const dirs[2] = { "LUT", "ZVC" };
    /* 0=无 1=RAM 多包 2=SD 卡 3=RAM 单包（旧版合并包） */
    int src = 0;
    static char tmp_names[A7R3_LUT_MAX_TOTAL][32];
    unsigned len = 0u;
    int new_cnt = 0;
    uint32_t new_digest = 0u;
    int found = 0;
    unsigned i;

    /* A7R3A: scan without the kmod so the list is usable. */

    /* 统一顺序：SD 卡 -> RAM 多包 -> RAM 单包。
     * 卡里那份是用户自己放的权威集合；RAM 只是本次开机的临时副本，
     * 所以两条调用路径（安装 / 刷新）不再区分优先方向。
     * prefer_sd 仅为兼容旧调用点保留。 */
    (void)prefer_sd;

    /* Every .bin in LUT\ and ZVC\ is merged into one catalog: the menu then
     * lists all packs at once and the existing selector picks among them.
     * Scan stops at the first drive that yielded something, so a card that is
     * slow to probe does not stall startup. */
    if (!found && g_fsys_mount_drives) {
        unsigned drives = g_fsys_mount_drives();
        int d_idx;
        a7r3_log_hex("SDK_LUT_DRIVES=", (unsigned long)drives);
        if (drives == 0u)
            drives = 0x3u;   /* A+B fallback: A7R3A mount mask is 0x3 on this body */
        for (d_idx = 0; d_idx < 26; d_idx++) {   /* follow mount mask; include A */
            unsigned dir_i, got = 0u;
            if (!(drives & (1u << (unsigned)d_idx)))
                continue;
            g_merge_count = 0u;
            g_pack_num = 0;
            for (dir_i = 0u; dir_i < 2u; dir_i++) {
                int n;
                a7r3_log_hex("SDK_LUT_TRY=",
                    ((unsigned long)(unsigned char)('A' + d_idx) << 16) |
                    (unsigned long)(unsigned char)dirs[dir_i][0]);
                n = try_read_sd_dir((char)('A' + d_idx), dirs[dir_i], &len);
                a7r3_log_hex("SDK_LUT_TRY_RET=",
                    ((unsigned long)(unsigned char)('A' + d_idx) << 24) |
                    ((unsigned long)(unsigned char)dirs[dir_i][0] << 16) |
                    ((unsigned long)(unsigned)(n & 0xffff)));
                if (n > 0)
                    got += (unsigned)n;
            }
            if (got > 0u) {
                found = (finalize_merged(&len, &new_digest) > 0);
                if (found)
                    src = 2;
                break;
            }
        }
    }

    if (!found && try_load_ram_packs(&len, &new_digest) > 0) {
        found = 1;
        src = 1;
    } else if (!found && read_tmp_bundle(&len) == 0) {
        if (parse_and_validate_bundle(g_bundle_buf, len, &new_cnt, &new_digest, tmp_names) == 0) {
            src = 3;
            g_merge_count = (unsigned)new_cnt;
            for (i = 0u; i <= (unsigned)new_cnt; i++)
                str_copy_cap(g_merge_names[i], tmp_names[i], 32u);
            found = 1;
        }
    }

    if (!found) {
        /* The drive loop reset g_pack_num; keep selection in range after a
         * failed scan instead of leaving a stale pack index (e.g. 4 vs count 1). */
        if (g_pack_sel > g_pack_num)
            g_pack_sel = 0;
        return 0;
    }

    new_cnt = (int)g_merge_count;
    refresh_mono_flags(new_cnt);
    if (g_kmod_ready && upload_bundle_to_kmod(g_bundle_buf, new_cnt, new_digest, 0) != 0)
        return -1;

    for (i = 0u; i <= (unsigned)new_cnt; i++)
        str_copy_cap(g_look_names[i], g_merge_names[i], 32u);
    g_num_looks = new_cnt;
    g_selected_idx = 0;
    /* A rescan always drops the active look to Off; treat that actual
     * selection change like pack-clear (review finding): reset LUT Detail
     * before the Off state is committed.  Failed scans return above and
     * preserve both selection and detail state.  This only resets Detail:
     * the donor explicitly does not claim the native UI LUT selection is
     * refreshed by a rescan. */
    a7r3_lut_detail_reset();
    if (g_pack_sel > g_pack_num)
        g_pack_sel = 0;
    push_live_apply();
    a7r3_log_hex("SDK_LUT_LOADED=",
                 ((unsigned long)(unsigned)new_cnt << 24) | (new_digest & 0xffffffUL));
    a7r3_log_hex("SDK_LUT_PACKNUM=", (unsigned long)(unsigned)g_pack_num);
    a7r3_log_hex("SDK_LUT_SRC=",
                 ((unsigned long)(unsigned)src << 16) | (unsigned long)(unsigned)g_pack_num);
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

    /* A7R3A: defer SD scan.  The upstream scan of A:..Z: can block the
     * worker forever when no card is present (ISSUE-TOUCH-V132).  Leave the
     * list empty/ready; user can trigger "刷新 SD 卡 LUT 包" explicitly. */
    /* New instance: force one idempotent DISARM on the gate-off ready path
     * even though BSS g_detail_armed is 0 (clears a stale FL4 left armed by
     * a previous addon instance).  Re-injection restarts all backoffs. */
    g_lut_remove_pending = 0;
    g_detail_off_clean = 0;
    g_detail_gate_seen = -1;
    g_detail_arm_next_ms = 0u;
    g_detail_arm_backoff_ms = 0;
    g_detail_set_next_ms = 0u;
    g_detail_set_backoff_ms = 0;
    g_detail_disarm_next_ms = 0u;
    g_detail_disarm_backoff_ms = 0;
    g_lut_installed = 1;
    /* Gate defaults off: reset only stores the defaults and never writes
     * Detail unless /tmp_bt/addon_lutdetail exists and the ABI is >= 3. */
    a7r3_lut_detail_reset();
    a7r3_log_hex("SDK_LUT_READY=",
                 ((unsigned long)(g_kmod_ready ? 1u : 0u) << 16) |
                 ((unsigned long)(unsigned)g_num_looks & 0xffffu));
    return 0;
}

int a7r3_lut_try_remove(void)
{
    if (!g_lut_installed)
        return 0;               /* nothing installed / already removed */
    if (g_lut_remove_pending)
        return -1;              /* sync() owns the bounded retry */
    /* LUT_VIEW is retired before LUT in the lifecycle order.  DISARM first so
     * the kernel restores PP Detail and Creative-Style Sharpness baselines,
     * then drop the look selection. */
    if (a7r3_lut_detail_disarm() != 0) {
        /* Keep installed/armed/pending ownership intact: worker sync (or the
         * next instance's gate-off unconditional DISARM) will retry. */
        g_lut_remove_pending = 1;
        a7r3_log_hex("SDK_LUT_REMOVE_DEFERRED=", 1UL);
        return -1;
    }
    lut_detail_finish_remove();
    return 0;
}

void a7r3_lut_remove(void)
{
    (void)a7r3_lut_try_remove();
}

void a7r3_lut_reset(void)
{
    g_selected_idx = 0;
    g_strength_idx = 9;
    g_contrast_idx = 6;
    g_sat_idx      = 6;
    g_hi_idx       = 6;
    g_sh_idx       = 6;
    g_fade_idx     = 0;
    g_name_lang    = A7R3_LUT_NAME_LANG_ORIGINAL;
    a7r3_lut_detail_reset();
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
    /* Re-evaluate the /tmp_bt/addon_lutdetail gate on every ready poll: a
     * removed gate disarms (restores PP/CS), a newly created gate arms and
     * publishes the current Detail group once. */
    a7r3_lut_detail_sync();
    /* A7R3A: report ready after install so the menu can expose the explicit
     * SD refresh action even before a pack is loaded.  Applying a LUT still
     * requires the fl4 kernel module (push_live_apply checks it). */
    return g_lut_installed;
}

/* ---- pack view ----------------------------------------------------------
 * g_pack_sel == 0  -> the whole merged catalog is visible
 * g_pack_sel == n  -> only looks of pack n (1-based) are visible
 * The kernel always holds the merged catalog, so switching packs never
 * re-uploads anything; only the index the menu displays/selects changes. */
static int lut_visible_count(void)
{
    if (g_pack_sel > 0 && g_pack_sel <= g_pack_num)
        return (int)g_pack_cnt[g_pack_sel - 1];
    return g_num_looks;
}

static int lut_visible_to_global(int k)
{
    if (k <= 0)
        return 0;
    if (g_pack_sel > 0 && g_pack_sel <= g_pack_num)
        return (int)g_pack_first[g_pack_sel - 1] + k;
    return k;
}

static int lut_global_to_visible(int g)
{
    int base;

    if (g <= 0 || g > g_num_looks)
        return 0;
    if (!(g_pack_sel > 0 && g_pack_sel <= g_pack_num))
        return g;
    base = (int)g_pack_first[g_pack_sel - 1];
    if (g <= base || g > base + (int)g_pack_cnt[g_pack_sel - 1])
        return 0;
    return g - base;
}

int a7r3_lut_count(void)
{
    return 1 + lut_visible_count();
}

int a7r3_lut_get_abi(void)
{
    return g_kmod_abi;
}

const char *a7r3_lut_get_name(int idx)
{
    int g = lut_visible_to_global(idx);

    if (g <= 0 || g > g_num_looks)
        return "关闭";
    return g_look_names[g][0] ? g_look_names[g] : "LUT";
}

/* Case-insensitive ASCII lookup for the display-only Chinese alias table. */
static const char *lut_zh_display_name(const struct lut_zh_alias *aliases,
                                       unsigned count, const char *name)
{
    unsigned i, k;

    for (i = 0u; i < count; i++) {
        const char *a = aliases[i].en;
        const char *b = name;
        for (k = 0u; ; k++) {
            unsigned char ca = (unsigned char)a[k];
            unsigned char cb = (unsigned char)b[k];
            if (ca >= 'A' && ca <= 'Z')
                ca = (unsigned char)(ca + ('a' - 'A'));
            if (cb >= 'A' && cb <= 'Z')
                cb = (unsigned char)(cb + ('a' - 'A'));
            if (ca != cb)
                break;
            if (!ca)
                return aliases[i].zh;
        }
    }
    return name;
}

/* Selected-language label for both synthetic UTF-8 consumers: the native
 * Tab7 menu and (in pure-Chinese mode) the floating sidebar, which renders
 * the returned pure-Chinese text with its generated CJK name glyphs.
 * a7r3_lut_get_name() still returns the raw upstream name for original mode
 * and ASCII fallback. */
const char *a7r3_lut_get_menu_name(int idx)
{
    int g = lut_visible_to_global(idx);
    const char *name;

    if (g <= 0 || g > g_num_looks)
        return "关闭";
    name = g_look_names[g][0] ? g_look_names[g] : "LUT";
    if (g_name_lang != A7R3_LUT_NAME_LANG_PURE_ZH)
        return name;
    return lut_zh_display_name(a7r3_lut_look_zh_aliases,
                               (unsigned)(sizeof(a7r3_lut_look_zh_aliases) /
                                          sizeof(a7r3_lut_look_zh_aliases[0])),
                               name);
}

int a7r3_lut_get_name_lang(void)
{
    return g_name_lang;
}

void a7r3_lut_set_name_lang(int lang)
{
    g_name_lang = (lang == A7R3_LUT_NAME_LANG_PURE_ZH)
                      ? A7R3_LUT_NAME_LANG_PURE_ZH
                      : A7R3_LUT_NAME_LANG_ORIGINAL;
    a7r3_log_hex("SDK_LUT_NAME_LANG=", (unsigned long)(unsigned)g_name_lang);
}

int a7r3_lut_is_mono(int idx)
{
    int g = lut_visible_to_global(idx);

    return (g > 0 && g <= A7R3_LUT_MAX_LOOKS) ? (int)g_look_mono[g - 1] : 0;
}

int a7r3_lut_get_selected(void)
{
    return lut_global_to_visible(g_selected_idx);
}

void a7r3_lut_select(int idx)
{
    int g = lut_visible_to_global(idx);
    int changed;

    if (g < 0 || g > g_num_looks)
        g = 0;
    changed = (g != g_selected_idx);
    g_selected_idx = g;
    /* B semantics (v2.4.1): every actual LUT switch re-applies the default
     * Detail group before the new look is committed.  Selecting the
     * already-active look again is not a switch and keeps manual edits
     * until the next actual switch. */
    if (changed)
        a7r3_lut_detail_reset();
    push_live_apply();
    a7r3_log_hex("SDK_LUT_SEL=", (unsigned long)(unsigned)g);
    a7r3_log_hex("SDK_LUT_MONO=",
                 (unsigned long)((g > 0 && g <= A7R3_LUT_MAX_LOOKS) ? g_look_mono[g - 1] : 0u));
}

int a7r3_lut_pack_count(void)
{
    return 1 + g_pack_num;      /* 0 = all packs */
}

const char *a7r3_lut_pack_name(int idx)
{
    const char *name;

    if (idx <= 0)
        return "全部";
    if (idx > g_pack_num)
        return "LUT";
    name = g_pack_name[idx - 1][0] ? g_pack_name[idx - 1] : "LUT";
    if (g_name_lang != A7R3_LUT_NAME_LANG_PURE_ZH)
        return name;
    return lut_zh_display_name(a7r3_lut_pack_zh_aliases,
                               (unsigned)(sizeof(a7r3_lut_pack_zh_aliases) /
                                          sizeof(a7r3_lut_pack_zh_aliases[0])),
                               name);
}

int a7r3_lut_get_pack(void)
{
    return g_pack_sel;
}

void a7r3_lut_set_pack(int idx)
{
    if (idx < 0)
        idx = 0;
    if (idx > g_pack_num)
        idx = g_pack_num;
    if (idx == g_pack_sel)
        return;
    g_pack_sel = idx;
    if (g_selected_idx != 0 && lut_global_to_visible(g_selected_idx) == 0) {
        g_selected_idx = 0;
        /* pack filter made the active look invisible: that is an actual
         * selection change (to Off), so reset the detail group too. */
        a7r3_lut_detail_reset();
        push_live_apply();
    }
    a7r3_log_hex("SDK_LUT_PACKSEL=", (unsigned long)(unsigned)idx);
}

int a7r3_lut_get_strength(void) { return g_strength_idx; }

int a7r3_lut_strength_max(void)
{
    return lut_strength_max();
}

void a7r3_lut_set_strength(int idx)
{
    int max_i = lut_strength_max();

    if (idx < 0) idx = 0;
    if (idx > max_i) idx = max_i;
    g_strength_idx = idx;
    push_live_apply();
}

int a7r3_lut_get_contrast(void) { return g_contrast_idx; }

void a7r3_lut_set_contrast(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 12) idx = 12;
    g_contrast_idx = idx;
    push_live_apply();
}

int a7r3_lut_get_sat(void) { return g_sat_idx; }

void a7r3_lut_set_sat(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 12) idx = 12;
    g_sat_idx = idx;
    push_live_apply();
}

int a7r3_lut_get_highlights(void) { return g_hi_idx; }

void a7r3_lut_set_highlights(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 12) idx = 12;
    g_hi_idx = idx;
    push_live_apply();
}

int a7r3_lut_get_shadows(void) { return g_sh_idx; }

void a7r3_lut_set_shadows(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 12) idx = 12;
    g_sh_idx = idx;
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

/* ---- LUT Detail (PP Detail group) ---- */

int a7r3_lut_detail_get_level(void) { return g_detail_level_idx; }
void a7r3_lut_detail_set_level(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 14) idx = 14;
    g_detail_level_idx = idx;
    a7r3_log_hex("SDK_LUT_DETAIL_LEVEL=", (unsigned long)(idx - 7));
    push_detail_apply();
}

int a7r3_lut_detail_get_mode(void) { return g_detail_mode_idx; }
void a7r3_lut_detail_set_mode(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 1) idx = 1;
    g_detail_mode_idx = idx;
    a7r3_log_hex("SDK_LUT_DETAIL_MODE=", (unsigned long)idx);
    push_detail_apply();
}

int a7r3_lut_detail_get_vh(void) { return g_detail_vh_idx; }
void a7r3_lut_detail_set_vh(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 4) idx = 4;
    g_detail_vh_idx = idx;
    a7r3_log_hex("SDK_LUT_DETAIL_VH=", (unsigned long)(idx - 2));
    push_detail_apply();
}

int a7r3_lut_detail_get_bw(void) { return g_detail_bw_idx; }
void a7r3_lut_detail_set_bw(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 4) idx = 4;
    g_detail_bw_idx = idx;
    a7r3_log_hex("SDK_LUT_DETAIL_BW=", (unsigned long)(idx + 1));
    push_detail_apply();
}

int a7r3_lut_detail_get_limit(void) { return g_detail_limit_idx; }
void a7r3_lut_detail_set_limit(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 7) idx = 7;
    g_detail_limit_idx = idx;
    a7r3_log_hex("SDK_LUT_DETAIL_LIMIT=", (unsigned long)idx);
    push_detail_apply();
}

int a7r3_lut_detail_get_crisp(void) { return g_detail_crisp_idx; }
void a7r3_lut_detail_set_crisp(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 7) idx = 7;
    g_detail_crisp_idx = idx;
    a7r3_log_hex("SDK_LUT_DETAIL_CRISP=", (unsigned long)idx);
    push_detail_apply();
}

int a7r3_lut_detail_get_hi(void) { return g_detail_hi_idx; }
void a7r3_lut_detail_set_hi(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 4) idx = 4;
    g_detail_hi_idx = idx;
    a7r3_log_hex("SDK_LUT_DETAIL_HI=", (unsigned long)idx);
    push_detail_apply();
}

void a7r3_lut_detail_reset(void)
{
    g_detail_level_idx = 0;   /* -7 */
    g_detail_mode_idx  = 1;   /* Manual */
    g_detail_vh_idx    = 2;   /* 0 */
    g_detail_bw_idx    = 2;   /* Type3 */
    g_detail_limit_idx = 0;   /* 0 */
    g_detail_crisp_idx = 0;   /* 0 */
    g_detail_hi_idx    = 0;   /* 0 */
    a7r3_log_hex("SDK_LUT_DETAIL_RESET=", 1UL);
    push_detail_apply();
}

int a7r3_lut_rescan_sd_sync(void)
{
    if (!a7r3_lut_is_ready())
        return -1;
    return try_load_bundle_internal(1);
}
