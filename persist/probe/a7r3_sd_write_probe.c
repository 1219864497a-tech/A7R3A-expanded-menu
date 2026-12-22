/* a7r3_sd_write_probe.c - OFFLINE-ONLY controlled SD write/durability probe.
 *
 * Not executed on a camera while written.  Two DSO variants are built:
 *   default:               write mode (create ONE new dir if absent + ONE file)
 *   -DPR_SD_MODE_VERIFY:    read-only verification of the existing file
 *
 * Both variants run only inside im.elf (DSO constructor), never write fd 1.
 * Their only output is the fixed RAM tmpfs file
 *   /tmp_bt/a7r3_fsys_probe_result.txt
 * written AFTER unlock_dev(), after the DSO itself confirms via /proc/mounts
 * that the LAST /tmp_bt mountpoint is tmpfs.  No stdout, no fd 1, no flash,
 * no B0, no other SD path, no delete/rename.
 *
 * Write mode hard gates (all before any SD-changing call):
 *   get_mount_drives once; bit0 required; get_drv("A:\\") once; name must
 *   start with "/dev/mmc"; drv+0x0a PF == 'E' (0x45); drv+0x920 fs_type
 *   == 0x03; ctx != NULL; state ptr readable/non-NULL; (state_word & 0x140)
 *   == 0; find cache readable+writable.  get_mutex only for /dev/mmc*.
 *   After those gates and a non-negative mutex id: set_ctx(ctx) exactly as
 *   the already-proven config.c write path does; it is NOT restored (we do
 *   not claim any restore semantics).  Then only:
 *     - scan E:\A7R3EXT\* for dir PERSIST; if absent mkdir(E:\A7R3EXT\PERSIST)
 *       and re-scan to confirm it exists;
 *     - check via PRFILE fsfirst/fsnext that E:\A7R3EXT\PERSIST\R1_WRITE.TXT
 *       does not exist; if it exists (or cannot prove absent) refuse and stop;
 *     - fopen(path,"w") -> chunked fwrite (4 x 32 bytes, size=1), report each
 *       return -> fsync -> fclose -> fopen(path,"r") -> fread whole file ->
 *       memcmp against the fixed 128-byte content -> fclose;
 *     - list the PERSIST directory again and confirm the new entry.
 *   The file is intentionally NOT deleted (cold-boot durability check).
 *   No other path is opened for write, no mkdir outside PERSIST, no unlink of
 *   an SD path.
 *
 * Verify mode (-DPR_SD_MODE_VERIFY) performs the same gates + set_ctx(no
 * restore), then only PRFILE fsfirst/fsnext existence/listing, fopen("r"),
 * fread, memcmp, fclose.  It never calls mkdir/fopen("w")/fwrite/fsync.
 *
 * Syscalls (raw ARM EABI): exit(1, not used by ctor), read(3), write(4),
 * open(5), close(6), unlink(10).  Only /proc/self/maps, /proc/mounts and the
 * one fixed result file are opened; unlink only that fixed result path.
 */
#include <stdint.h>
#include <stddef.h>

#ifndef PR_OUT_CAP
#define PR_OUT_CAP 12288u
#endif

#define PR_VERSION_STR "A7R3_SD_PROBE 1"
#ifdef PR_SD_MODE_VERIFY
#  define PR_MODE_STR "verify"
#else
#  define PR_MODE_STR "write"
#endif

/* ---- libInfraFsys.so offsets (Thumb bit included; evidence: a7r3_config.c) - */
#define PR_FSYS_OFF_GET_DRV        0x00016AF1u
#define PR_FSYS_OFF_GET_MUTEX      0x00016A11u
#define PR_FSYS_OFF_UNLOCK_DEV     0x00024F09u
#define PR_FSYS_OFF_GET_MOUNTS     0x00017D71u
#define PR_FSYS_OFF_SET_CTX        0x0002501Du
#define PR_FSYS_OFF_FOPEN          0x0002CB85u
#define PR_FSYS_OFF_FREAD          0x0002CC31u
#define PR_FSYS_OFF_FCLOSE         0x0002C9F9u
#define PR_FSYS_OFF_FWRITE         0x0002CD75u
#define PR_FSYS_OFF_FSYNC          0x0002CD55u
#define PR_FSYS_OFF_MKDIR          0x0002CF71u
#define PR_FSYS_OFF_PRFILE_FSFIRST 0x0002033Du
#define PR_FSYS_OFF_PRFILE_FSNEXT  0x00020531u

/* ---- driver object offsets / measured A7R3A values ---------------------- */
#define PR_DRV_OFF_PF              0x00Au
#define PR_DRV_OFF_CTX             0x250u
#define PR_DRV_OFF_FIND_CACHE      0x254u
#define PR_DRV_OFF_FS_TYPE         0x920u
#define PR_DRV_OFF_NAME            0x954u
#define PR_DRV_OFF_STATE_PTR       0x135Cu
#define PR_DRV_STATE_BUSY_MASK     0x140u
#define PR_DRV_EXPECTED_PF         0x45u   /* 'E' (measured) */
#define PR_DRV_EXPECTED_FS_TYPE    0x03u   /* measured A7R3A SD FAT */
#define PR_DEV_MMC_PREFIX          "/dev/mmc"
#define PR_DEV_MMC_PREFIX_LEN      8u

/* ---- only these literal paths/drive prefixes exist in this file ---------- */
#define PR_ROOT_A           "A:\\"
#define PR_DIR_PARENT       "E:\\A7R3EXT"
#define PR_DIR_PERSIST      "E:\\A7R3EXT\\PERSIST"
#define PR_PAT_PARENT_ALL   "E:\\A7R3EXT\\*"
#define PR_PAT_PERSIST_ALL  "E:\\A7R3EXT\\PERSIST\\*"
#define PR_TEST_FILE        "E:\\A7R3EXT\\PERSIST\\R1_WRITE.TXT"
#define PR_WANT_DIR_NAME    "PERSIST"
#define PR_WANT_FILE_NAME   "R1_WRITE.TXT"

/* Fixed 128-byte test content: 23-byte version magic + 105 ASCII pattern
 * bytes.  sha256 = 851988586af0ca04dc8294491062f58d28122fdcbc635f56a71ecd995fa810d5 */
static const char PR_SD_CONTENT[] =
    "A7R3A-SD-WRITE-TEST-V1\n0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcde"
    "fghijklmnopqrstuvwxyz-_.:0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabc";
#define PR_SD_CONTENT_LEN 128u
#define PR_SD_WRITE_CHUNK 32u
#define PR_SD_SHA256 "851988586af0ca04dc8294491062f58d28122fdcbc635f56a71ecd995fa810d5"

/* ---- /proc readers ------------------------------------------------------- */
#define PR_MAPS_PATH            "/proc/self/maps"
#define PR_MOUNTS_PATH          "/proc/mounts"
#define PR_RESULT_PATH          "/tmp_bt/a7r3_fsys_probe_result.txt"
#define PR_RESULT_OPEN_FLAGS    193u   /* O_WRONLY|O_CREAT|O_EXCL */
#define PR_RESULT_OPEN_MODE     0600u
#define PR_MAPS_MAX_BYTES       (1024u * 1024u)
#define PR_MAPS_MAX_RANGES      1024u
#define PR_MAPS_WR_BITS         (PR_MAPS_MAX_RANGES / 8u)
#define PR_LINE_MAX             512u
#define PR_CHUNK_MAX            384u
#define PR_FIND_INFO_SIZE       2112u
#define PR_FIND_ATTR_DEFAULT    0x80u
#define PR_FIND_MAX_ENTRIES     64u
#define PR_NAME_MAX             96u

/* ---- raw Linux ARM EABI syscalls (only these numbers) -------------------- */
#define PR_SYS_EXIT             1
#define PR_SYS_READ             3
#define PR_SYS_WRITE            4
#define PR_SYS_OPEN             5
#define PR_SYS_CLOSE            6
#define PR_SYS_UNLINK           10
#define PR_EINTR                (-4)

struct pr_fsys {
    int (*get_drv)(const char *root, void **out_drv);
    int (*get_mutex)(const char *device_name);
    int (*unlock_dev)(int mutex_id);
    unsigned (*get_mount_drives)(void);
    void (*set_ctx)(void *ctx);
    void *(*fopen)(const char *path, const char *mode);
    uint32_t (*fread)(void *buf, uint32_t size, uint32_t count, void *fp);
    int (*fclose)(void *fp);
    uint32_t (*fwrite)(const void *buf, uint32_t size, uint32_t count, void *fp);
    int (*fsync)(void *fp);
    int (*mkdir)(const char *path);
    int (*fsfirst)(void *drv, const char *pattern, unsigned attr, void *find_info);
    int (*fsnext)(void *drv, void *find_info);
};

#ifdef A7R3_SD_PROBE_HOST
/* Provided by the host-only simulator (tests; never linked for ARM). */
extern intptr_t a7r3_sd_host_syscall(long nr, intptr_t a, intptr_t b, intptr_t c);
extern struct pr_fsys a7r3_sd_host_fsys;
#endif

/* ---------------------------------------------------------------- basics -- */
static void pr_zero(void *p, uint32_t n)
{
    volatile uint8_t *b = (volatile uint8_t *)p;
    uint32_t i;
    for (i = 0; i < n; i++)
        b[i] = 0;
}

static int pr_memeq(const char *a, const char *b, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

static int pr_streq(const char *a, const char *b)
{
    if (!a || !b)
        return 0;
    while (*a && *b) {
        if (*a != *b)
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static int pr_caseeq(const char *a, const char *b)
{
    uint32_t i = 0;
    if (!a || !b)
        return 0;
    for (;;) {
        unsigned char ca = (unsigned char)a[i], cb = (unsigned char)b[i];
        if (ca >= 'a' && ca <= 'z') ca = (unsigned char)(ca - 32);
        if (cb >= 'a' && cb <= 'z') cb = (unsigned char)(cb - 32);
        if (ca != cb)
            return 0;
        if (ca == 0)
            return 1;
        i++;
    }
}

static uint32_t pr_ld32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uintptr_t pr_ldptr(const uint8_t *p)
{
    uintptr_t v = 0;
    uint32_t i;
    for (i = 0; i < (uint32_t)sizeof(uintptr_t); i++)
        v |= ((uintptr_t)p[i]) << (8u * i);
    return v;
}

#ifndef A7R3_SD_PROBE_HOST
__attribute__((noinline)) static intptr_t probe_sys(long nr, intptr_t a,
                                                   intptr_t b, intptr_t c)
{
    register long r7 __asm__("r7") = nr;
    register intptr_t r0 __asm__("r0") = a;
    register intptr_t r1 __asm__("r1") = b;
    register intptr_t r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return r0;
}
#else
__attribute__((noinline)) static intptr_t probe_sys(long nr, intptr_t a,
                                                   intptr_t b, intptr_t c)
{
    return a7r3_sd_host_syscall(nr, a, b, c);
}
#endif

/* --------------------------------------------------------------- maps ----- */
struct pr_maps {
    uint32_t n;
    uintptr_t lo[PR_MAPS_MAX_RANGES];
    uintptr_t hi[PR_MAPS_MAX_RANGES];
    uint8_t wr[PR_MAPS_WR_BITS];
    uintptr_t fsys_base;
};

static int pr_parse_hex(const char **pp, uintptr_t *out)
{
    const char *p = *pp;
    uintptr_t v = 0;
    uint32_t n = 0;
    for (;;) {
        char c = *p;
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a') + 10u;
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A') + 10u;
        else break;
        if (n >= (uint32_t)(2u * sizeof(uintptr_t)))
            return 0;
        v = (v << 4) | (uintptr_t)d;
        n++;
        p++;
    }
    if (n == 0)
        return 0;
    *pp = p;
    *out = v;
    return 1;
}

static int pr_maps_line(struct pr_maps *m, char *line)
{
    const char *p = line;
    uintptr_t lo = 0, hi = 0;
    int readable, writable;
    uint32_t k;
    if (*p == 0)
        return 1;
    if (!pr_parse_hex(&p, &lo) || *p != '-') return 0;
    p++;
    if (!pr_parse_hex(&p, &hi) || hi <= lo) return 0;
    if (*p != ' ') return 0;
    p++;
    if (p[0] == 0 || p[1] == 0 || p[2] == 0 || p[3] == 0 || p[4] != ' ') return 0;
    if (!(p[0] == 'r' || p[0] == '-')) return 0;
    if (!(p[1] == 'w' || p[1] == '-')) return 0;
    if (!(p[2] == 'x' || p[2] == '-')) return 0;
    if (!(p[3] == 'p' || p[3] == 's' || p[3] == '-')) return 0;
    readable = (p[0] == 'r');
    writable = (p[1] == 'w');
    p += 4;
    if (readable) {
        if (m->n >= PR_MAPS_MAX_RANGES)
            return 2;
        m->lo[m->n] = lo;
        m->hi[m->n] = hi;
        if (writable)
            m->wr[m->n >> 3] |= (uint8_t)(1u << (m->n & 7u));
        m->n++;
    }
    for (k = 0; k < 3u; k++) {
        while (*p == ' ') p++;
        if (*p == 0) return 0;
        while (*p != 0 && *p != ' ') p++;
    }
    while (*p == ' ') p++;
    if (*p != 0) {
        const char *base = p, *s = p;
        while (*s) { if (*s == '/') base = s + 1; s++; }
        if (pr_streq(base, "libInfraFsys.so")) {
            if (m->fsys_base == 0 || lo < m->fsys_base)
                m->fsys_base = lo;
        }
    }
    return 1;
}

static int pr_maps_load(struct pr_maps *m, uint32_t *out_bytes)
{
    char line[PR_LINE_MAX], chunk[PR_CHUNK_MAX];
    uint32_t line_len = 0, total = 0, i;
    int overflow = 0, ok = 0;
    intptr_t fd, rc;
    pr_zero(m, (uint32_t)sizeof(*m));
    fd = probe_sys(PR_SYS_OPEN, (intptr_t)(uintptr_t)PR_MAPS_PATH, 0, 0);
    if (fd < 0)
        return -1;
    for (;;) {
        rc = probe_sys(PR_SYS_READ, fd, (intptr_t)(uintptr_t)chunk, (intptr_t)sizeof(chunk));
        if (rc == (intptr_t)PR_EINTR) continue;
        if (rc < 0) goto done;
        if (rc == 0) break;
        if ((uintptr_t)rc > (uintptr_t)sizeof(chunk)) goto done;
        if (total + (uint32_t)rc > PR_MAPS_MAX_BYTES) goto done;
        total += (uint32_t)rc;
        for (i = 0; i < (uint32_t)rc; i++) {
            unsigned char c = (unsigned char)chunk[i];
            if (c == 0) goto done;
            if (c == '\n') {
                int r;
                if (overflow) goto done;
                line[line_len] = 0;
                r = pr_maps_line(m, line);
                if (r != 1) goto done;
                line_len = 0;
            } else if (!overflow) {
                if (line_len + 1u < (uint32_t)sizeof(line))
                    line[line_len++] = (char)c;
                else
                    overflow = 1;
            }
        }
    }
    if (overflow) goto done;
    if (line_len != 0) {
        int r;
        line[line_len] = 0;
        r = pr_maps_line(m, line);
        if (r != 1) goto done;
    }
    ok = 1;
done:
    (void)probe_sys(PR_SYS_CLOSE, fd, 0, 0);
    if (out_bytes) *out_bytes = total;
    if (!ok) m->n = 0;
    return ok ? 0 : -1;
}

static int pr_cover(const struct pr_maps *m, uintptr_t addr, uintptr_t len, int need_wr)
{
    uintptr_t end;
    uint32_t i;
    if (!m || addr == 0 || len == 0) return 0;
    if (addr < (uintptr_t)0x8000u) return 0;
    end = addr + len;
    if (end < addr) return 0;
    for (i = 0; i < m->n; i++) {
        if (addr >= m->lo[i] && end <= m->hi[i]) {
            if (need_wr && !(m->wr[i >> 3] & (uint8_t)(1u << (i & 7u))))
                continue;
            return 1;
        }
    }
    return 0;
}

static int pr_read(const struct pr_maps *m, uintptr_t addr, void *dst, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    uint32_t i;
    if (!pr_cover(m, addr, (uintptr_t)n, 0)) return 0;
    for (i = 0; i < n; i++)
        d[i] = *(const volatile uint8_t *)(addr + i);
    return 1;
}

static int pr_read_cstr(const struct pr_maps *m, uintptr_t src, char *dst,
                        uint32_t cap, uint32_t *out_len)
{
    uint32_t n = 0;
    if (!dst || !out_len || cap == 0) return 0;
    for (;;) {
        char c;
        if (n >= cap) return 0;
        if (src + n < src) return 0;
        if (!pr_cover(m, src + n, 1, 0)) return 0;
        c = *(const volatile char *)(src + n);
        dst[n++] = c;
        if (c == 0) { *out_len = n - 1u; return 1; }
    }
}

static int pr_add_off(uintptr_t base, uint32_t off, uintptr_t *out)
{
    uintptr_t a = base + (uintptr_t)off;
    if (a < base) return 0;
    *out = a;
    return 1;
}

/* --------------------------------------------------------------- output ---- */
struct pr_out {
    char b[PR_OUT_CAP];
    uint32_t n;
    uint32_t overflow;
    int err;
};

static void pr_out_init(struct pr_out *o)
{
    o->n = 0;
    o->overflow = 0;
    o->err = 0;
}

static int pr_out_write_fd(int fd, const char *p, uint32_t n)
{
    uint32_t done = 0;
    while (done < n) {
        intptr_t rc;
        uint32_t want = n - done;
        if (want > 200u) want = 200u;
        rc = probe_sys(PR_SYS_WRITE, fd, (intptr_t)(uintptr_t)(p + done), (intptr_t)want);
        if (rc == (intptr_t)PR_EINTR) continue;
        if (rc <= 0) return -1;
        done += (uint32_t)rc;
    }
    return 0;
}

static void pr_out_append(struct pr_out *o, const char *p, uint32_t n)
{
    uint32_t i;
    if (o->err) return;
    for (i = 0; i < n; i++) {
        if (o->n >= PR_OUT_CAP) { o->overflow = 1; return; }
        o->b[o->n++] = p[i];
    }
}

static void pr_out_ch(struct pr_out *o, char c) { pr_out_append(o, &c, 1); }

static void pr_out_str(struct pr_out *o, const char *s)
{
    while (*s) pr_out_ch(o, *s++);
}

static void pr_out_u32(struct pr_out *o, uint32_t v)
{
    char t[12];
    uint32_t n = 0;
    do { t[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v);
    while (n) pr_out_ch(o, t[--n]);
}

static void pr_out_i32(struct pr_out *o, int32_t v)
{
    uint32_t mag;
    if (v < 0) { pr_out_ch(o, '-'); mag = 0u - (uint32_t)v; } else mag = (uint32_t)v;
    pr_out_u32(o, mag);
}

static void pr_out_hex8(struct pr_out *o, uint32_t v)
{
    static const char hx[] = "0123456789abcdef";
    int i;
    pr_out_str(o, "0x");
    for (i = 4; i >= 0; i -= 4) pr_out_ch(o, hx[(v >> i) & 0xFu]);
}

static void pr_out_hex32(struct pr_out *o, uint32_t v)
{
    static const char hx[] = "0123456789abcdef";
    int i;
    pr_out_str(o, "0x");
    for (i = 28; i >= 0; i -= 4) pr_out_ch(o, hx[(v >> i) & 0xFu]);
}

static void pr_out_hexptr(struct pr_out *o, uintptr_t v)
{
    static const char hx[] = "0123456789abcdef";
    int i;
    pr_out_str(o, "0x");
    for (i = (int)((sizeof(uintptr_t) * 2u - 1u) * 4u); i >= 0; i -= 4)
        pr_out_ch(o, hx[(unsigned)(v >> i) & 0xFu]);
}

static int pr_is_graph(uint8_t c) { return c >= 0x21u && c <= 0x7Eu; }

/* /proc/mounts: strict whitespace split; last entry for mountpoint /tmp_bt
 * must have fstype exactly tmpfs. */
static void pr_mount_line_classify(const char *line, int *matched, int *is_tmpfs)
{
    const char *p = line, *f2 = 0, *f3 = 0;
    uint32_t l2 = 0, l3 = 0, field = 0;
    *matched = 0; *is_tmpfs = 0;
    while (*p) {
        const char *s;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        s = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        field++;
        if (field == 2) { f2 = s; l2 = (uint32_t)(p - s); }
        else if (field == 3) { f3 = s; l3 = (uint32_t)(p - s); break; }
    }
    if (field >= 3 && f2 && f3 && l2 == 7u && pr_memeq(f2, "/tmp_bt", 7u)) {
        *matched = 1;
        *is_tmpfs = (l3 == 5u && pr_memeq(f3, "tmpfs", 5u)) ? 1 : 0;
    }
}

static int pr_tmp_bt_last_is_tmpfs(void)
{
    char line[PR_LINE_MAX], chunk[PR_CHUNK_MAX];
    uint32_t line_len = 0, i;
    int overflow = 0, saw = 0, last_tmpfs = 0, ok = 0;
    intptr_t fd, rc;
    fd = probe_sys(PR_SYS_OPEN, (intptr_t)(uintptr_t)PR_MOUNTS_PATH, 0, 0);
    if (fd < 0) return 0;
    for (;;) {
        rc = probe_sys(PR_SYS_READ, fd, (intptr_t)(uintptr_t)chunk, (intptr_t)sizeof(chunk));
        if (rc == (intptr_t)PR_EINTR) continue;
        if (rc < 0) goto done;
        if (rc == 0) break;
        if ((uintptr_t)rc > (uintptr_t)sizeof(chunk)) goto done;
        for (i = 0; i < (uint32_t)rc; i++) {
            unsigned char c = (unsigned char)chunk[i];
            if (c == 0) goto done;
            if (c == '\n') {
                int matched = 0, is_tmpfs = 0;
                if (overflow) goto done;
                line[line_len] = 0;
                pr_mount_line_classify(line, &matched, &is_tmpfs);
                if (matched) { saw = 1; last_tmpfs = is_tmpfs; }
                line_len = 0;
            } else if (!overflow) {
                if (line_len + 1u < (uint32_t)sizeof(line)) line[line_len++] = (char)c;
                else overflow = 1;
            }
        }
    }
    if (overflow) goto done;
    if (line_len != 0) {
        int matched = 0, is_tmpfs = 0;
        line[line_len] = 0;
        pr_mount_line_classify(line, &matched, &is_tmpfs);
        if (matched) { saw = 1; last_tmpfs = is_tmpfs; }
    }
    ok = 1;
done:
    (void)probe_sys(PR_SYS_CLOSE, fd, 0, 0);
    return ok && saw && last_tmpfs;
}

static void pr_out_flush(struct pr_out *o)
{
    static const char ov[] = "\nPROBE_OUTPUT_OVERFLOW=1\n";
    intptr_t fd = -1, urc;
    int ok = 0;
    if (o->n == 0 && o->overflow == 0) return;
    if (!pr_tmp_bt_last_is_tmpfs()) {
        o->n = 0; o->overflow = 0; o->err = 1;
        return;
    }
    urc = probe_sys(PR_SYS_UNLINK, (intptr_t)(uintptr_t)PR_RESULT_PATH, 0, 0);
    if (urc != 0 && urc != (intptr_t)(-2)) goto done;
    fd = probe_sys(PR_SYS_OPEN, (intptr_t)(uintptr_t)PR_RESULT_PATH,
                   (intptr_t)PR_RESULT_OPEN_FLAGS, (intptr_t)PR_RESULT_OPEN_MODE);
    if (fd < 0) goto done;
    if (o->n != 0 && pr_out_write_fd((int)fd, o->b, o->n) != 0) goto done;
    o->n = 0;
    if (o->overflow && pr_out_write_fd((int)fd, ov, (uint32_t)(sizeof(ov) - 1u)) != 0)
        goto done;
    o->overflow = 0;
    ok = 1;
done:
    if (fd >= 0) (void)probe_sys(PR_SYS_CLOSE, fd, 0, 0);
    if (!ok) { o->n = 0; o->overflow = 0; o->err = 1; }
}

/* ---------------------------------------------------- Fsys pointer resolution */
#ifndef A7R3_SD_PROBE_HOST
static int pr_fn_addr(const struct pr_maps *m, uintptr_t base, uint32_t off,
                      uintptr_t *out)
{
    uintptr_t a;
    if (base == 0) return 0;
    if (base > ~(uintptr_t)0 - (uintptr_t)off) return 0;
    a = base + (uintptr_t)off;
    if ((a & (uintptr_t)1u) == 0u) return 0;
    if (!pr_cover(m, a & ~(uintptr_t)1u, 2, 0)) return 0;
    *out = a;
    return 1;
}
#endif

#ifdef A7R3_SD_PROBE_HOST
static int pr_resolve(struct pr_out *o, const struct pr_maps *m, struct pr_fsys *ops)
{
    (void)o; (void)m;
    *ops = a7r3_sd_host_fsys;
    return 1;
}
#else
#define PR_RESOLVE_ONE(field, type, off, label)                               \
    do {                                                                      \
        uintptr_t a = 0;                                                      \
        if (!pr_fn_addr(m, m->fsys_base, (off), &a)) {                        \
            pr_out_str(o, "FSYS_RESOLVE=FAIL name=" label "\n");              \
            return 0;                                                         \
        }                                                                     \
        ops->field = (type)a;                                                 \
    } while (0)

static int pr_resolve(struct pr_out *o, const struct pr_maps *m, struct pr_fsys *ops)
{
    PR_RESOLVE_ONE(get_drv, int (*)(const char *, void **), PR_FSYS_OFF_GET_DRV, "get_drv");
    PR_RESOLVE_ONE(get_mutex, int (*)(const char *), PR_FSYS_OFF_GET_MUTEX, "get_mutex");
    PR_RESOLVE_ONE(unlock_dev, int (*)(int), PR_FSYS_OFF_UNLOCK_DEV, "unlock_dev");
    PR_RESOLVE_ONE(get_mount_drives, unsigned (*)(void), PR_FSYS_OFF_GET_MOUNTS, "get_mount_drives");
    PR_RESOLVE_ONE(set_ctx, void (*)(void *), PR_FSYS_OFF_SET_CTX, "set_ctx");
    PR_RESOLVE_ONE(fopen, void *(*)(const char *, const char *), PR_FSYS_OFF_FOPEN, "fopen");
    PR_RESOLVE_ONE(fread, uint32_t (*)(void *, uint32_t, uint32_t, void *), PR_FSYS_OFF_FREAD, "fread");
    PR_RESOLVE_ONE(fclose, int (*)(void *), PR_FSYS_OFF_FCLOSE, "fclose");
    PR_RESOLVE_ONE(fwrite, uint32_t (*)(const void *, uint32_t, uint32_t, void *), PR_FSYS_OFF_FWRITE, "fwrite");
    PR_RESOLVE_ONE(fsync, int (*)(void *), PR_FSYS_OFF_FSYNC, "fsync");
    PR_RESOLVE_ONE(mkdir, int (*)(const char *), PR_FSYS_OFF_MKDIR, "mkdir");
    PR_RESOLVE_ONE(fsfirst, int (*)(void *, const char *, unsigned, void *), PR_FSYS_OFF_PRFILE_FSFIRST, "fsfirst");
    PR_RESOLVE_ONE(fsnext, int (*)(void *, void *), PR_FSYS_OFF_PRFILE_FSNEXT, "fsnext");
    return 1;
}
#endif

/* ------------------------------------------------------ PRFILE helpers ----- */
static void pr_find_prep(uint8_t *info, uintptr_t cache_addr)
{
    pr_zero(info, PR_FIND_INFO_SIZE);
    *(volatile uint8_t *)cache_addr = 0;
}

static void pr_report_name(struct pr_out *o, const char *tag, uint32_t idx,
                           const uint8_t *info, const struct pr_maps *maps,
                           int *have_name)
{
    uintptr_t np = pr_ldptr(info);
    uint32_t attr = (uint32_t)info[0x26];
    char nb[80];
    uint32_t nl = 0, i, lim;
    *have_name = 0;
    pr_out_str(o, tag); pr_out_str(o, " idx="); pr_out_u32(o, idx);
    pr_out_str(o, " attr="); pr_out_hex8(o, attr);
    if (np == 0) { pr_out_str(o, " name=<NULL>\n"); return; }
    if (!pr_read_cstr(maps, np, nb, (uint32_t)sizeof(nb), &nl)) {
        pr_out_str(o, " name=<UNREADABLE>\n");
        return;
    }
    *have_name = 1;
    pr_out_str(o, " name=");
    lim = nl > 64u ? 64u : nl;
    for (i = 0; i < lim; i++) {
        uint8_t c = (uint8_t)nb[i];
        pr_out_ch(o, pr_is_graph(c) ? (char)c : '?');
    }
    if (nl > lim) pr_out_str(o, "...");
    pr_out_ch(o, '\n');
}

/* Scan pattern; look for want_name (optionally only if attr & 0x10).  Uses
 * fsfirst/fsnext with find_info zeroed and drv+0x254 cache cleared first. */
static int pr_scan_for_name(struct pr_out *o, struct pr_fsys *ops, void *drv,
                            uint8_t *info, uintptr_t cache_addr,
                            const struct pr_maps *maps, const char *pattern,
                            const char *label, const char *want_name,
                            int require_dir, int *found_out, uint32_t *count_out)
{
    int rc, first_rc, found = 0, ok = 0, limit_hit = 0, have_nm;
    uint32_t count = 0, next_calls = 0;
    char nb[80];
    uint32_t nl = 0;

    *found_out = 0;
    *count_out = 0;
    pr_find_prep(info, cache_addr);
    pr_out_str(o, "SCAN label="); pr_out_str(o, label);
    pr_out_str(o, " pattern="); pr_out_str(o, pattern); pr_out_ch(o, '\n');
    first_rc = ops->fsfirst(drv, pattern, PR_FIND_ATTR_DEFAULT, info);
    pr_out_str(o, "SCAN label="); pr_out_str(o, label);
    pr_out_str(o, " FIRST_RC="); pr_out_hex32(o, (uint32_t)first_rc);
    pr_out_str(o, " FIRST_RC_S="); pr_out_i32(o, (int32_t)first_rc);
    pr_out_ch(o, '\n');
    if (first_rc == 2) {
        ok = 1;
        goto finish;
    }
    if (first_rc != 0)
        goto finish;
    rc = first_rc;
    for (;;) {
        uint32_t attr = (uint32_t)info[0x26];
        uintptr_t np = pr_ldptr(info);
        int is_dir = (attr & 0x10u) != 0;
        count++;
        if (count <= 8u) {
            pr_report_name(o, "SCAN label=", count - 1u, info, maps, &have_nm);
        }
        if (np != 0 && pr_read_cstr(maps, np, nb, (uint32_t)sizeof(nb), &nl)) {
            if (pr_caseeq(nb, want_name)) {
                if (!require_dir || is_dir) {
                    found = 1;
                }
            }
        }
        if (found) {
            /* Keep scanning to report the whole small directory?  For
             * existence we can stop early, but finish the listing bounded. */
        }
        if (count >= PR_FIND_MAX_ENTRIES) { limit_hit = 1; break; }
        rc = ops->fsnext(drv, info);
        next_calls++;
        if (rc != 0) break;
    }
    if (!limit_hit && rc == 2)
        ok = 1;
finish:
    pr_out_str(o, "SCAN label="); pr_out_str(o, label);
    pr_out_str(o, " COUNT="); pr_out_u32(o, count);
    pr_out_str(o, " NEXT_CALLS="); pr_out_u32(o, next_calls);
    pr_out_str(o, " FOUND="); pr_out_u32(o, found ? 1u : 0u);
    pr_out_str(o, " LIMIT_HIT="); pr_out_u32(o, limit_hit ? 1u : 0u);
    pr_out_str(o, " SCAN_OK="); pr_out_u32(o, ok ? 1u : 0u);
    pr_out_ch(o, '\n');
    *found_out = found;
    *count_out = count;
    return ok;
}

/* Exact-path fsfirst existence check: returns rc (0 found, 2 not found,
 * other error) after zeroing find_info and clearing drv+0x254. */
static int pr_fsfirst_exact(struct pr_out *o, struct pr_fsys *ops, void *drv,
                            uint8_t *info, uintptr_t cache_addr,
                            const struct pr_maps *maps, const char *pattern,
                            const char *label, uint8_t *out_attr)
{
    int rc, have_nm;
    pr_find_prep(info, cache_addr);
    rc = ops->fsfirst(drv, pattern, PR_FIND_ATTR_DEFAULT, info);
    pr_out_str(o, "FSFIRST_EXACT label="); pr_out_str(o, label);
    pr_out_str(o, " RC="); pr_out_hex32(o, (uint32_t)rc);
    pr_out_str(o, " RC_S="); pr_out_i32(o, (int32_t)rc); pr_out_ch(o, '\n');
    if (rc == 0) {
        if (out_attr) *out_attr = info[0x26];
        pr_report_name(o, "FSFIRST_EXACT label=", 0u, info, maps, &have_nm);
    }
    return rc;
}

/* -------------------------------------------------------------- probe core */
int a7r3_sd_probe_core(void)
{
    struct pr_maps maps;
    struct pr_out out;
    struct pr_fsys ops;
    uint8_t find_info[PR_FIND_INFO_SIZE] __attribute__((aligned(16)));
    uint32_t rbytes = 0, name_len = 0, state_word = 0;
    uintptr_t base = 0, d = 0, a = 0, ctx = 0, state_ptr = 0, cache_addr = 0;
    void *drv = 0;
    uint8_t pf = 0, fs = 0, cache_v = 0, wb[4], exact_attr = 0;
    uint32_t pf_ok = 0, fs_ok = 0, name_ok = 0, ctx_ok = 0, sp_ok = 0;
    uint32_t sw_ok = 0, cache_rd = 0, cache_wr = 0;
    int name_mmc = 0, get_drv_rc = 0, mid = -1, unlock_rc = 0;
    int have_lock = 0, gate_ok = 0;
    unsigned mask = 0;
    char name[PR_NAME_MAX];
    const char *skip = 0;

    pr_out_init(&out);
    pr_zero(&ops, (uint32_t)sizeof(ops));
    pr_zero(name, (uint32_t)sizeof(name));
    pr_zero(find_info, (uint32_t)sizeof(find_info));

    pr_out_str(&out, PR_VERSION_STR "\nMODE=" PR_MODE_STR "\n");

    if (pr_maps_load(&maps, &rbytes) != 0) {
        pr_out_str(&out, "MAPS_LOAD=FAIL\nPROBE_RESULT=STOP_MAPS_FAIL\n");
        pr_out_flush(&out); return 1;
    }
    pr_out_str(&out, "MAPS_LOAD=OK bytes="); pr_out_u32(&out, rbytes);
    pr_out_str(&out, " ranges="); pr_out_u32(&out, maps.n); pr_out_ch(&out, '\n');
    base = maps.fsys_base;
    if (base == 0) {
        pr_out_str(&out, "MAPS_FSYS=ABSENT\nPROBE_RESULT=STOP_NO_FSYS_BASE\n");
        pr_out_flush(&out); return 3;
    }
    pr_out_str(&out, "MAPS_FSYS=PRESENT base="); pr_out_hexptr(&out, base); pr_out_ch(&out, '\n');
    if (!pr_resolve(&out, &maps, &ops)) {
        pr_out_str(&out, "PROBE_RESULT=STOP_FSYS_RESOLVE\n");
        pr_out_flush(&out); return 3;
    }

    pr_out_str(&out, "FSYS_STEP=get_mount_drives\n");
    mask = ops.get_mount_drives();
    pr_out_str(&out, "MOUNT_MASK="); pr_out_hex32(&out, (uint32_t)mask);
    pr_out_str(&out, " A_BIT0="); pr_out_u32(&out, (mask & 1u) ? 1u : 0u);
    pr_out_str(&out, " OTHER_BITS="); pr_out_hex32(&out, (uint32_t)(mask & ~1u)); pr_out_ch(&out, '\n');
    if ((mask & 1u) == 0u) {
        pr_out_str(&out, "PROBE_RESULT=STOP_NO_A_BIT\n");
        pr_out_flush(&out); return 4;
    }

    pr_out_str(&out, "FSYS_STEP=get_drv root=A:\\\n");
    get_drv_rc = ops.get_drv(PR_ROOT_A, &drv);
    pr_out_str(&out, "GET_DRV_RC="); pr_out_hex32(&out, (uint32_t)get_drv_rc);
    pr_out_str(&out, " DRV="); pr_out_hexptr(&out, (uintptr_t)drv);
    pr_out_str(&out, " DRV_NULL="); pr_out_u32(&out, drv ? 0u : 1u); pr_out_ch(&out, '\n');
    if (get_drv_rc != 0 || drv == 0) {
        pr_out_str(&out, "PROBE_RESULT=STOP_GET_DRV_FAILED\n");
        pr_out_flush(&out); return 5;
    }
    d = (uintptr_t)drv;

    pf_ok = pr_add_off(d, PR_DRV_OFF_PF, &a) && pr_read(&maps, a, &pf, 1);
    pr_out_str(&out, "DRV_RD_PF="); pr_out_u32(&out, pf_ok ? 1u : 0u);
    if (pf_ok) { pr_out_str(&out, " DRV_PF="); pr_out_hex8(&out, (uint32_t)pf); }
    pr_out_ch(&out, '\n');

    fs_ok = pr_add_off(d, PR_DRV_OFF_FS_TYPE, &a) && pr_read(&maps, a, &fs, 1);
    pr_out_str(&out, "DRV_RD_FS_TYPE="); pr_out_u32(&out, fs_ok ? 1u : 0u);
    if (fs_ok) { pr_out_str(&out, " DRV_FS_TYPE="); pr_out_hex8(&out, (uint32_t)fs); }
    pr_out_ch(&out, '\n');

    name_ok = pr_add_off(d, PR_DRV_OFF_NAME, &a) &&
              pr_read_cstr(&maps, a, name, PR_NAME_MAX, &name_len);
    name_mmc = name_ok && name_len >= PR_DEV_MMC_PREFIX_LEN &&
               pr_memeq(name, PR_DEV_MMC_PREFIX, PR_DEV_MMC_PREFIX_LEN);
    pr_out_str(&out, "DRV_RD_NAME="); pr_out_u32(&out, name_ok ? 1u : 0u);
    if (name_ok) {
        pr_out_str(&out, " DRV_NAME_MMC_PREFIX="); pr_out_u32(&out, name_mmc ? 1u : 0u);
        pr_out_str(&out, " DRV_NAME_LEN="); pr_out_u32(&out, name_len);
    }
    pr_out_ch(&out, '\n');

    ctx_ok = pr_add_off(d, PR_DRV_OFF_CTX, &a) &&
             pr_read(&maps, a, &ctx, (uint32_t)sizeof(ctx));
    pr_out_str(&out, "DRV_RD_CTX="); pr_out_u32(&out, ctx_ok ? 1u : 0u);
    if (ctx_ok) {
        pr_out_str(&out, " DRV_CTX="); pr_out_hexptr(&out, ctx);
        pr_out_str(&out, " DRV_CTX_NONNULL="); pr_out_u32(&out, ctx ? 1u : 0u);
    }
    pr_out_ch(&out, '\n');

    sp_ok = pr_add_off(d, PR_DRV_OFF_STATE_PTR, &a) &&
            pr_read(&maps, a, &state_ptr, (uint32_t)sizeof(state_ptr));
    pr_out_str(&out, "DRV_RD_STATE_PTR="); pr_out_u32(&out, sp_ok ? 1u : 0u);
    if (sp_ok) {
        pr_out_str(&out, " DRV_STATE_PTR="); pr_out_hexptr(&out, state_ptr);
        pr_out_str(&out, " DRV_STATE_PTR_NONNULL="); pr_out_u32(&out, state_ptr ? 1u : 0u);
    }
    pr_out_ch(&out, '\n');
    if (sp_ok && state_ptr != 0 && pr_read(&maps, state_ptr, wb, 4)) {
        state_word = pr_ld32(wb); sw_ok = 1;
        pr_out_str(&out, "DRV_RD_STATE_WORD=1 DRV_STATE_WORD="); pr_out_hex32(&out, state_word);
        pr_out_str(&out, " DRV_STATE_BUSY_140=");
        pr_out_u32(&out, (state_word & PR_DRV_STATE_BUSY_MASK) ? 1u : 0u); pr_out_ch(&out, '\n');
    } else {
        pr_out_str(&out, "DRV_RD_STATE_WORD=0\n");
    }

    cache_rd = pr_add_off(d, PR_DRV_OFF_FIND_CACHE, &cache_addr) &&
               pr_read(&maps, cache_addr, &cache_v, 1);
    cache_wr = cache_addr != 0 && pr_cover(&maps, cache_addr, 1, 1);
    pr_out_str(&out, "DRV_RD_FIND_CACHE="); pr_out_u32(&out, cache_rd ? 1u : 0u);
    if (cache_rd) {
        pr_out_str(&out, " DRV_FIND_CACHE="); pr_out_hex8(&out, (uint32_t)cache_v);
        pr_out_str(&out, " DRV_FIND_CACHE_WRITABLE="); pr_out_u32(&out, cache_wr ? 1u : 0u);
    }
    pr_out_ch(&out, '\n');

    if (!name_mmc) {
        pr_out_str(&out, "GET_MUTEX_CALLED=0 GET_MUTEX_SKIP=");
        pr_out_str(&out, name_ok ? "NAME_NOT_MMC" : "NAME_UNREADABLE");
        pr_out_ch(&out, '\n');
        pr_out_str(&out, "LOCK_NOTE=GET_DRV_LOCK_STATE_UNRESOLVED_NO_MUTEX_ID\n");
        pr_out_str(&out, "PROBE_RESULT=STOP_NAME_NOT_MMC\n");
        pr_out_flush(&out); return 6;
    }

    mid = ops.get_mutex((const char *)drv + PR_DRV_OFF_NAME);
    pr_out_str(&out, "GET_MUTEX_CALLED=1 GET_MUTEX_RC="); pr_out_hex32(&out, (uint32_t)mid);
    pr_out_str(&out, " GET_MUTEX_RC_S="); pr_out_i32(&out, (int32_t)mid);
    if (mid >= 0) { pr_out_str(&out, " MUTEX_ID="); pr_out_i32(&out, (int32_t)mid); }
    pr_out_ch(&out, '\n');
    if (mid < 0) {
        pr_out_str(&out, "GET_MUTEX_OK=0\nLOCK_NOTE=NO_MUTEX_ID_GET_DRV_LOCK_STATE_UNRESOLVED\n");
        pr_out_str(&out, "PROBE_RESULT=STOP_GET_MUTEX_FAILED\n");
        pr_out_flush(&out); return 7;
    }
    have_lock = 1;
    pr_out_str(&out, "GET_MUTEX_OK=1\n");

    /* ---- hard contract assertions before ANY SD change (unlock follows) --- */
    if (!pf_ok) skip = "PF_UNREADABLE";
    else if (pf != (uint8_t)PR_DRV_EXPECTED_PF) skip = "PF_NOT_E";
    else if (!fs_ok) skip = "FS_TYPE_UNREADABLE";
    else if (fs != (uint8_t)PR_DRV_EXPECTED_FS_TYPE) skip = "FS_TYPE_NOT_0x03";
    else if (!ctx_ok) skip = "CTX_UNREADABLE";
    else if (ctx == 0) skip = "CTX_NULL";
    else if (!sp_ok) skip = "STATE_PTR_UNREADABLE";
    else if (state_ptr == 0) skip = "STATE_PTR_NULL";
    else if (!sw_ok) skip = "STATE_WORD_UNREADABLE";
    else if ((state_word & PR_DRV_STATE_BUSY_MASK) != 0u) skip = "STATE_BUSY_0x140";
    else if (!cache_rd) skip = "FIND_CACHE_UNREADABLE";
    else if (!cache_wr) skip = "FIND_CACHE_NOT_WRITABLE";
    gate_ok = (skip == 0);
    pr_out_str(&out, "SD_GATES_OK="); pr_out_u32(&out, gate_ok ? 1u : 0u);
    if (!gate_ok) { pr_out_str(&out, " SD_GATE_REASON="); pr_out_str(&out, skip); }
    pr_out_ch(&out, '\n');
    if (!gate_ok)
        goto locked_done;

    /* Verified config.c usage: set context once after gates, do NOT restore. */
    ops.set_ctx((void *)ctx);
    pr_out_str(&out, "SET_CTX_CALLED=1 SET_CTX_CTX="); pr_out_hexptr(&out, ctx);
    pr_out_str(&out, " SET_CTX_RESTORED=0\n");

    {
        int scan_ok, found = 0;
        uint32_t count = 0;

#ifdef PR_SD_MODE_VERIFY
        /* ---------------- verify-existing: READ-ONLY on SD ------------------ */
        {
            int exact_rc, exists;
            void *fp2;
            uint8_t rb[256];
            uint32_t got = 0, n;
            int close_rc, match;

            scan_ok = pr_scan_for_name(&out, &ops, drv, find_info, cache_addr, &maps,
                                       PR_PAT_PERSIST_ALL, "PERSIST_ALL",
                                       PR_WANT_FILE_NAME, 0, &found, &count);
            exact_rc = pr_fsfirst_exact(&out, &ops, drv, find_info, cache_addr,
                                        &maps, PR_TEST_FILE, "TEST_FILE", &exact_attr);
            exists = (exact_rc == 0) || found;
            pr_out_str(&out, "VERIFY_FILE_EXISTS="); pr_out_u32(&out, exists ? 1u : 0u);
            pr_out_str(&out, " VERIFY_SCAN_OK="); pr_out_u32(&out, scan_ok ? 1u : 0u);
            pr_out_str(&out, " VERIFY_EXACT_RC="); pr_out_hex32(&out, (uint32_t)exact_rc);
            pr_out_ch(&out, '\n');
            if (!exists) {
                pr_out_str(&out, "VERIFY_RESULT=NOT_FOUND\n");
                goto locked_done;
            }
            fp2 = ops.fopen(PR_TEST_FILE, "r");
            pr_out_str(&out, "FOPEN_R_CALLED=1 FOPEN_R_OK=");
            pr_out_u32(&out, fp2 ? 1u : 0u); pr_out_ch(&out, '\n');
            if (!fp2) {
                pr_out_str(&out, "VERIFY_RESULT=FAIL_FOPEN_R\n");
                goto locked_done;
            }
            for (;;) {
                if (got >= (uint32_t)sizeof(rb)) break;
                n = ops.fread(rb + got, 1u, (uint32_t)sizeof(rb) - got, fp2);
                if (n == 0u) break;
                got += n;
            }
            close_rc = ops.fclose(fp2);
            pr_out_str(&out, "FREAD_R_BYTES="); pr_out_u32(&out, got);
            pr_out_str(&out, " FCLOSE_R_RC="); pr_out_i32(&out, close_rc);
            match = (got == PR_SD_CONTENT_LEN) &&
                    pr_memeq((const char *)rb, PR_SD_CONTENT, PR_SD_CONTENT_LEN);
            pr_out_str(&out, " READBACK_MATCH="); pr_out_u32(&out, match ? 1u : 0u);
            pr_out_str(&out, " EXPECTED_LEN="); pr_out_u32(&out, PR_SD_CONTENT_LEN);
            pr_out_str(&out, " EXPECTED_SHA256=" PR_SD_SHA256); pr_out_ch(&out, '\n');
            if (exists && match && close_rc == 0)
                pr_out_str(&out, "VERIFY_RESULT=OK\n");
            else
                pr_out_str(&out, "VERIFY_RESULT=FAIL_MISMATCH\n");
            goto locked_done;
        }
#else
        /* ---------------- write mode: only create the one new file --------- */
        {
            int exact_rc, exists, mkdir_rc = 0, dir_present;
            void *fp;
            uint32_t done = 0, idx = 0, fwrite_ok = 1;
            int fsync_rc = -1, close_rc = -1;
            int have_target = 0;

            /* 1. Is the PERSIST directory already present in A7R3EXT? */
            scan_ok = pr_scan_for_name(&out, &ops, drv, find_info, cache_addr, &maps,
                                       PR_PAT_PARENT_ALL, "A7R3EXT_ALL",
                                       PR_WANT_DIR_NAME, 1, &found, &count);
            dir_present = found;
            pr_out_str(&out, "PERSIST_DIR_PREEXISTING="); pr_out_u32(&out, dir_present ? 1u : 0u);
            pr_out_ch(&out, '\n');
            if (!scan_ok) {
                pr_out_str(&out, "WRITE_RESULT=FAIL_DIR_SCAN_BEFORE\n");
                goto locked_done;
            }
            if (!dir_present) {
                mkdir_rc = ops.mkdir(PR_DIR_PERSIST);
                pr_out_str(&out, "MKDIR_CALLED=1 MKDIR_RC="); pr_out_i32(&out, mkdir_rc);
                pr_out_str(&out, " MKDIR_PATH=" PR_DIR_PERSIST "\n");
                scan_ok = pr_scan_for_name(&out, &ops, drv, find_info, cache_addr, &maps,
                                           PR_PAT_PARENT_ALL, "A7R3EXT_ALL_AFTER_MKDIR",
                                           PR_WANT_DIR_NAME, 1, &found, &count);
                pr_out_str(&out, "PERSIST_DIR_CONFIRMED="); pr_out_u32(&out, found ? 1u : 0u);
                pr_out_ch(&out, '\n');
                if (mkdir_rc != 0 || !found || !scan_ok) {
                    pr_out_str(&out, "WRITE_RESULT=FAIL_MKDIR_OR_CONFIRM\n");
                    goto locked_done;
                }
            } else {
                pr_out_str(&out, "MKDIR_CALLED=0 PERSIST_DIR_CONFIRMED=1\n");
            }

            /* 2. Refuse if the target file already exists (exact fsfirst AND
             *    a full listing scan; if absence cannot be proven, stop). */
            scan_ok = pr_scan_for_name(&out, &ops, drv, find_info, cache_addr, &maps,
                                       PR_PAT_PERSIST_ALL, "PERSIST_ALL_BEFORE",
                                       PR_WANT_FILE_NAME, 0, &found, &count);
            exact_rc = pr_fsfirst_exact(&out, &ops, drv, find_info, cache_addr,
                                        &maps, PR_TEST_FILE, "TEST_FILE_BEFORE", &exact_attr);
            exists = (exact_rc == 0) || found;
            pr_out_str(&out, "TARGET_EXISTS="); pr_out_u32(&out, exists ? 1u : 0u);
            pr_out_str(&out, " TARGET_FS_FIRST_RC="); pr_out_hex32(&out, (uint32_t)exact_rc);
            pr_out_str(&out, " TARGET_SCAN_OK="); pr_out_u32(&out, scan_ok ? 1u : 0u);
            pr_out_ch(&out, '\n');
            if (exists) {
                pr_out_str(&out, "WRITE_RESULT=REFUSED_TARGET_EXISTS\n");
                goto locked_done;
            }
            if (exact_rc != 2 || !scan_ok) {
                pr_out_str(&out, "WRITE_RESULT=FAIL_EXISTENCE_UNPROVEN\n");
                goto locked_done;
            }

            /* 3. fopen("w"), chunked fwrite, fsync, fclose. */
            fp = ops.fopen(PR_TEST_FILE, "w");
            pr_out_str(&out, "FOPEN_W_CALLED=1 FOPEN_W_OK="); pr_out_u32(&out, fp ? 1u : 0u);
            pr_out_str(&out, " FOPEN_W_PATH=" PR_TEST_FILE "\n");
            if (!fp) {
                pr_out_str(&out, "WRITE_RESULT=FAIL_FOPEN_W\n");
                goto locked_done;
            }
            while (done < PR_SD_CONTENT_LEN) {
                uint32_t wlen = PR_SD_CONTENT_LEN - done;
                uint32_t got;
                if (wlen > PR_SD_WRITE_CHUNK) wlen = PR_SD_WRITE_CHUNK;
                got = ops.fwrite(PR_SD_CONTENT + done, 1u, wlen, fp);
                pr_out_str(&out, "FWRITE idx="); pr_out_u32(&out, idx);
                pr_out_str(&out, " off="); pr_out_u32(&out, done);
                pr_out_str(&out, " size=1 count="); pr_out_u32(&out, wlen);
                pr_out_str(&out, " ret="); pr_out_u32(&out, got);
                pr_out_str(&out, " ok="); pr_out_u32(&out, got == wlen ? 1u : 0u);
                pr_out_ch(&out, '\n');
                idx++;
                if (got != wlen) { fwrite_ok = 0; break; }
                done += wlen;
            }
            fsync_rc = ops.fsync(fp);
            pr_out_str(&out, "FSYNC_RC="); pr_out_i32(&out, fsync_rc); pr_out_ch(&out, '\n');
            close_rc = ops.fclose(fp);
            pr_out_str(&out, "FCLOSE_W_RC="); pr_out_i32(&out, close_rc); pr_out_ch(&out, '\n');

            /* 4. Read the file back through PRFILE and compare exact bytes. */
            {
                void *fp2 = ops.fopen(PR_TEST_FILE, "r");
                uint8_t rb[256];
                uint32_t got = 0, n;
                int close2_rc, match;
                pr_out_str(&out, "FOPEN_R_CALLED=1 FOPEN_R_OK=");
                pr_out_u32(&out, fp2 ? 1u : 0u); pr_out_ch(&out, '\n');
                if (fp2) {
                    for (;;) {
                        if (got >= (uint32_t)sizeof(rb)) break;
                        n = ops.fread(rb + got, 1u, (uint32_t)sizeof(rb) - got, fp2);
                        if (n == 0u) break;
                        got += n;
                    }
                    close2_rc = ops.fclose(fp2);
                    match = (got == PR_SD_CONTENT_LEN) &&
                            pr_memeq((const char *)rb, PR_SD_CONTENT, PR_SD_CONTENT_LEN);
                    pr_out_str(&out, "FREAD_R_BYTES="); pr_out_u32(&out, got);
                    pr_out_str(&out, " FCLOSE_R_RC="); pr_out_i32(&out, close2_rc);
                    pr_out_str(&out, " READBACK_MATCH="); pr_out_u32(&out, match ? 1u : 0u);
                    pr_out_ch(&out, '\n');
                    pr_out_str(&out, "CONTENT_LEN="); pr_out_u32(&out, PR_SD_CONTENT_LEN);
                    pr_out_str(&out, " CONTENT_SHA256=" PR_SD_SHA256); pr_out_ch(&out, '\n');
                    have_target = (match && close2_rc == 0);
                } else {
                    pr_out_str(&out, "READBACK_MATCH=0\n");
                    pr_out_str(&out, "CONTENT_LEN="); pr_out_u32(&out, PR_SD_CONTENT_LEN);
                    pr_out_str(&out, " CONTENT_SHA256=" PR_SD_SHA256); pr_out_ch(&out, '\n');
                }
            }

            /* 5. Post-write directory enumeration confirmation. */
            scan_ok = pr_scan_for_name(&out, &ops, drv, find_info, cache_addr, &maps,
                                       PR_PAT_PERSIST_ALL, "PERSIST_ALL_AFTER",
                                       PR_WANT_FILE_NAME, 0, &found, &count);
            pr_out_str(&out, "POST_DIR_FILE_FOUND="); pr_out_u32(&out, found ? 1u : 0u);
            pr_out_str(&out, " POST_DIR_SCAN_OK="); pr_out_u32(&out, scan_ok ? 1u : 0u);
            pr_out_str(&out, " POST_DIR_COUNT="); pr_out_u32(&out, count);
            pr_out_ch(&out, '\n');

            if (fwrite_ok && fsync_rc == 0 && close_rc == 0 && have_target
                    && found && scan_ok)
                pr_out_str(&out, "WRITE_RESULT=OK\n");
            else
                pr_out_str(&out, "WRITE_RESULT=FAIL\n");
            goto locked_done;
        }
#endif
    }

locked_done:
    if (have_lock) {
        unlock_rc = ops.unlock_dev(mid);
        pr_out_str(&out, "UNLOCK_CALLED=1 UNLOCK_RC="); pr_out_hex32(&out, (uint32_t)unlock_rc);
        pr_out_str(&out, " UNLOCK_RC_S="); pr_out_i32(&out, (int32_t)unlock_rc);
        pr_out_ch(&out, '\n');
        pr_out_str(&out, "UNLOCK_OK="); pr_out_u32(&out, unlock_rc == 0 ? 1u : 0u);
        pr_out_ch(&out, '\n');
        if (unlock_rc == 0)
            pr_out_str(&out, "PROBE_RESULT=COMPLETE\n");
        else
            pr_out_str(&out, "PROBE_RESULT=UNLOCK_FAILED\n");
    }
    pr_out_flush(&out);
    return 0;
}

#if defined(A7R3_SD_PROBE_DSO)
__attribute__((constructor)) static void a7r3_sd_probe_ctor(void)
{
    (void)a7r3_sd_probe_core();
}
#endif
