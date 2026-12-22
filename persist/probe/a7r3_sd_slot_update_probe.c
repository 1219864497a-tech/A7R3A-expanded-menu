/* a7r3_sd_state_reset_probe.c - OFFLINE-ONLY minimal SD state file reset probe.
 *
 * NOT executed on a camera while written.  One constructor DSO loaded by
 * run_sd_state_reset_probe.py via the same verified remote-dlopen path.
 *
 * Exact scope: delete ONLY the fixed file
 *   E:\A7R3EXT\PERSIST\STATE.BIN
 * after confirming via PRFILE fsfirst that it currently exists.  Nothing else
 * on SD is opened, written, created, renamed or removed.  No stdout/fd 1.
 *
 * Safety gates are the same as a7r3_sd_write_probe.c:
 *   get_mount_drives once (bit0), get_drv("A:\\") once, /dev/mmc* name only,
 *   PF=='E'(0x45), fs_type==0x03, ctx nonnull, state ptr/word readable and
 *   busy==0, find cache readable+writable; get_mutex only after mmc-name gate;
 *   set_ctx(ctx) once after all gates (config.c usage, NOT restored).
 *
 * pf2_remove evidence (build/fw_r3a/libInfraFsys.so, A7R3A fw1.00):
 *   .dynsym `pf2_remove` st_value=0x0002d0d9 (Thumb bit already set, low bit
 *   =1; mirroring all other pf2_* entries used in a7r3_config.c, e.g.
 *   pf2_mkdir 0x2cf71, pf2_fopen 0x2cb85, pf2_fwrite 0x2cd75).
 *   Thumb disassembly at 0x2d0d8 (st_value & ~1) shows:
 *     push {r4,r5,r7,lr}; ... mov r1,r0; movs r2,#1; adds r0,sp,#4;
 *     blx path-helper; ... returns r5 (int) ...
 *   i.e. signature `int pf2_remove(const char *path)` (one user argument in
 *   r0, returned int; same prologue/structure as exported pf2_rmdir/pf2_mkdir).
 *   The runtime pointer is fsys_base + 0x0002d0d9 (Thumb bit preserved, same
 *   pattern as all proven Fsys constants which include bit0).
 *
 * Flow after gates+set_ctx:
 *   fsfirst exact STATE.BIN -> if not rc0: RESET_RESULT=NOT_FOUND or
 *   ERROR_BEFORE and NEVER call pf2_remove;
 *   if rc0: call pf2_remove(path) once, report return code; fsfirst exact
 *   again; RESET_RESULT=OK only when remove_rc==0 AND after_rc==2 (gone).
 *   A remove failure or still-present after-check yields a non-OK result.
 *   unlock_dev exactly once on locked paths; then standalone UNLOCK_OK=1/0
 *   and PROBE_RESULT=COMPLETE only when unlock succeeded (else UNLOCK_FAILED).
 *   Buffer flush after unlock requires last /tmp_bt mountpoint == tmpfs, then
 *   writes only /tmp_bt/a7r3_fsys_probe_result.txt (O_EXCL 193, 0600).
 *
 * Raw syscalls: read/write/open/close/unlink only (+ no exit in ctor), only
 * /proc/self/maps, /proc/mounts and the fixed result file.
 */
#include <stdint.h>
#include <stddef.h>

#ifndef PR_OUT_CAP
#define PR_OUT_CAP 12288u
#endif
#define PR_VERSION_STR "A7R3_SD_SLOT_UPDATE_PROBE 1"

/* libInfraFsys offsets (Thumb bit included, same convention as config.c). */
#define PR_FSYS_OFF_GET_DRV        0x00016AF1u
#define PR_FSYS_OFF_GET_MUTEX      0x00016A11u
#define PR_FSYS_OFF_UNLOCK_DEV     0x00024F09u
#define PR_FSYS_OFF_GET_MOUNTS     0x00017D71u
#define PR_FSYS_OFF_SET_CTX        0x0002501Du
#define PR_FSYS_OFF_PRFILE_FSFIRST 0x0002033Du
#define PR_FSYS_OFF_FOPEN          0x0002CB85u
#define PR_FSYS_OFF_FREAD          0x0002CC31u
#define PR_FSYS_OFF_FWRITE         0x0002CD75u
#define PR_FSYS_OFF_FSYNC          0x0002CD55u
#define PR_FSYS_OFF_FCLOSE         0x0002C9F9u

#define PR_DRV_OFF_PF              0x00Au
#define PR_DRV_OFF_CTX             0x250u
#define PR_DRV_OFF_FIND_CACHE      0x254u
#define PR_DRV_OFF_FS_TYPE         0x920u
#define PR_DRV_OFF_NAME            0x954u
#define PR_DRV_OFF_STATE_PTR       0x135Cu
#define PR_DRV_STATE_BUSY_MASK     0x140u
#define PR_DRV_EXPECTED_PF         0x45u
#define PR_DRV_EXPECTED_FS_TYPE    0x03u
#define PR_DEV_MMC_PREFIX          "/dev/mmc"
#define PR_DEV_MMC_PREFIX_LEN      8u

#define PR_ROOT_A           "A:\\"
#define PR_SLOT_FILE        "E:\\A7R3EXT\\PERSIST\\SLOT_A.MF"
#define PR_STATE_FILE       "E:\\A7R3EXT\\PERSIST\\STATE.BIN"
#define PR_MODE_PATH        "/tmp_bt/a7r3_sd_slot_update_mode"
#define PR_MANIFEST_SIZE    160u
#define PR_STATE_SIZE       96u

#define PR_MAPS_PATH            "/proc/self/maps"
#define PR_MOUNTS_PATH          "/proc/mounts"
#define PR_RESULT_PATH          "/tmp_bt/a7r3_fsys_probe_result.txt"
#define PR_RESULT_OPEN_FLAGS    193u
#define PR_RESULT_OPEN_MODE     0600u
#define PR_MAPS_MAX_BYTES       (1024u * 1024u)
#define PR_MAPS_MAX_RANGES      1024u
#define PR_MAPS_WR_BITS         (PR_MAPS_MAX_RANGES / 8u)
#define PR_LINE_MAX             512u
#define PR_CHUNK_MAX            384u
#define PR_FIND_INFO_SIZE       2112u
#define PR_FIND_ATTR_DEFAULT    0x80u
#define PR_NAME_MAX             96u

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
    uint32_t (*fwrite)(const void *buf, uint32_t size, uint32_t count, void *fp);
    int (*fsync)(void *fp);
    int (*fclose)(void *fp);
    uint32_t (*fread)(void *buf, uint32_t size, uint32_t count, void *fp);
    int (*fsfirst)(void *drv, const char *pattern, unsigned attr, void *find_info);
};

#ifdef A7R3_SD_PROBE_HOST
extern intptr_t a7r3_sd_host_syscall(long nr, intptr_t a, intptr_t b, intptr_t c);
extern struct pr_fsys a7r3_sd_host_fsys;
#endif
struct pr_maps {
    uint32_t n;
    uintptr_t lo[PR_MAPS_MAX_RANGES];
    uintptr_t hi[PR_MAPS_MAX_RANGES];
    uint8_t wr[PR_MAPS_WR_BITS];
    uintptr_t fsys_base;
};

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
        uintptr_t a_ = 0;                                                     \
        if (!pr_fn_addr(m, m->fsys_base, (off), &a_)) {                       \
            pr_out_str(o, "FSYS_RESOLVE=FAIL name=" label "\n");              \
            return 0;                                                         \
        }                                                                     \
        ops->field = (type)a_;                                                \
    } while (0)

static int pr_resolve(struct pr_out *o, const struct pr_maps *m, struct pr_fsys *ops)
{
    PR_RESOLVE_ONE(get_drv, int (*)(const char *, void **), PR_FSYS_OFF_GET_DRV, "get_drv");
    PR_RESOLVE_ONE(get_mutex, int (*)(const char *), PR_FSYS_OFF_GET_MUTEX, "get_mutex");
    PR_RESOLVE_ONE(unlock_dev, int (*)(int), PR_FSYS_OFF_UNLOCK_DEV, "unlock_dev");
    PR_RESOLVE_ONE(get_mount_drives, unsigned (*)(void), PR_FSYS_OFF_GET_MOUNTS, "get_mount_drives");
    PR_RESOLVE_ONE(set_ctx, void (*)(void *), PR_FSYS_OFF_SET_CTX, "set_ctx");
    PR_RESOLVE_ONE(fopen, void *(*)(const char *, const char *), PR_FSYS_OFF_FOPEN, "fopen");
    PR_RESOLVE_ONE(fwrite, uint32_t (*)(const void *, uint32_t, uint32_t, void *), PR_FSYS_OFF_FWRITE, "fwrite");
    PR_RESOLVE_ONE(fsync, int (*)(void *), PR_FSYS_OFF_FSYNC, "fsync");
    PR_RESOLVE_ONE(fclose, int (*)(void *), PR_FSYS_OFF_FCLOSE, "fclose");
    PR_RESOLVE_ONE(fsfirst, int (*)(void *, const char *, unsigned, void *), PR_FSYS_OFF_PRFILE_FSFIRST, "fsfirst");
    PR_RESOLVE_ONE(fread, uint32_t (*)(void *, uint32_t, uint32_t, void *), PR_FSYS_OFF_FREAD, "fread");
    return 1;
}
#endif


/* Embedded exact manifests used for the A1->A2 update + read-mode digest match.
 * old: build/persist-sd-candidate/A7R3EXT/PERSIST/SLOT_A.MF
 * new: build/persist-update-A2/A7R3EXT/PERSIST/SLOT_A.MF */
static const uint8_t PR_OLD_MANIFEST[160] = {
    0x41u, 0x37u, 0x52u, 0x33u, 0x45u, 0x58u, 0x54u, 0x00u, 0x01u, 0x00u, 0xa0u, 0x00u, 0x00u, 0x01u, 0x03u, 0x00u,
    0x01u, 0x00u, 0x00u, 0x00u, 0xf4u, 0x51u, 0x1eu, 0x00u, 0x3cu, 0x87u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0xe7u, 0x93u, 0xa3u, 0xdau, 0x78u, 0xa3u, 0x57u, 0xa4u, 0x42u, 0x79u, 0x36u, 0xbcu, 0x6du, 0xf5u, 0x1au, 0xb6u,
    0x8bu, 0x1au, 0x69u, 0x0cu, 0xd7u, 0xafu, 0x8cu, 0x88u, 0xa1u, 0x18u, 0x9fu, 0x0bu, 0x01u, 0xcau, 0x4cu, 0xe2u,
    0xb8u, 0xdcu, 0x94u, 0x19u, 0x04u, 0x8bu, 0x59u, 0x39u, 0xcdu, 0xc1u, 0xadu, 0xdeu, 0x2eu, 0x28u, 0x7eu, 0x31u,
    0xa3u, 0xa8u, 0x58u, 0x95u, 0x71u, 0xfdu, 0xd6u, 0x1bu, 0xa4u, 0x0fu, 0x58u, 0x9au, 0x66u, 0x5du, 0x78u, 0xd7u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x36u, 0x25u, 0xe9u, 0x8du, 0x5fu, 0xe6u, 0x3bu, 0xf2u, 0x8bu, 0x16u, 0x99u, 0xcdu, 0x38u, 0xf0u, 0x59u, 0x0cu,
    0x21u, 0xf9u, 0xbbu, 0x64u, 0x1du, 0x22u, 0x09u, 0x40u, 0xc2u, 0xafu, 0x12u, 0x02u, 0x0bu, 0x88u, 0xffu, 0x51u,
};
static const uint8_t PR_NEW_MANIFEST[160] = {
    0x41u, 0x37u, 0x52u, 0x33u, 0x45u, 0x58u, 0x54u, 0x00u, 0x01u, 0x00u, 0xa0u, 0x00u, 0x00u, 0x01u, 0x03u, 0x00u,
    0x02u, 0x00u, 0x00u, 0x00u, 0xf4u, 0x51u, 0x1eu, 0x00u, 0x3cu, 0x87u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0xe7u, 0x93u, 0xa3u, 0xdau, 0x78u, 0xa3u, 0x57u, 0xa4u, 0x42u, 0x79u, 0x36u, 0xbcu, 0x6du, 0xf5u, 0x1au, 0xb6u,
    0x8bu, 0x1au, 0x69u, 0x0cu, 0xd7u, 0xafu, 0x8cu, 0x88u, 0xa1u, 0x18u, 0x9fu, 0x0bu, 0x01u, 0xcau, 0x4cu, 0xe2u,
    0xb8u, 0xdcu, 0x94u, 0x19u, 0x04u, 0x8bu, 0x59u, 0x39u, 0xcdu, 0xc1u, 0xadu, 0xdeu, 0x2eu, 0x28u, 0x7eu, 0x31u,
    0xa3u, 0xa8u, 0x58u, 0x95u, 0x71u, 0xfdu, 0xd6u, 0x1bu, 0xa4u, 0x0fu, 0x58u, 0x9au, 0x66u, 0x5du, 0x78u, 0xd7u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x32u, 0x65u, 0x4au, 0xc1u, 0xcdu, 0xc6u, 0xeau, 0xceu, 0x87u, 0x69u, 0x50u, 0x72u, 0x57u, 0xf8u, 0x34u, 0x4bu,
    0x3cu, 0x80u, 0x59u, 0x83u, 0x2cu, 0xbcu, 0x66u, 0x33u, 0x4eu, 0xd5u, 0x9bu, 0xe2u, 0xbbu, 0x5au, 0xd2u, 0xf1u,
};

#define PR_OLD_DIGEST_HEX "3625e98d5fe63bf28b1699cd38f0590c21f9bb641d220940c2af12020b88ff51"
static const uint8_t PR_OLD_DIGEST[32] = {
    0x36u, 0x25u, 0xe9u, 0x8du, 0x5fu, 0xe6u, 0x3bu, 0xf2u, 0x8bu, 0x16u, 0x99u, 0xcdu, 0x38u, 0xf0u, 0x59u, 0x0cu, 0x21u, 0xf9u, 0xbbu, 0x64u, 0x1du, 0x22u, 0x09u, 0x40u, 0xc2u, 0xafu, 0x12u, 0x02u, 0x0bu, 0x88u, 0xffu, 0x51u
};
#define PR_OLD_SHA256 "4d33669ba3bb417073aa58e54fe033402e4606e07d34b3a18e4f7207652f4222"
#define PR_NEW_SHA256 "bf072cf0c2aba72963af40f99d433e075bd7d6ba6440ae80a089ac60bcedb2a8"
#define PR_NEW_DIGEST_HEX "32654ac1cdc6eace8769507257f8344b3c8059832cbc66334ed59be2bb5ad2f1"
static const uint8_t PR_NEW_DIGEST[32] = {
    0x32u, 0x65u, 0x4au, 0xc1u, 0xcdu, 0xc6u, 0xeau, 0xceu, 0x87u, 0x69u, 0x50u, 0x72u, 0x57u, 0xf8u, 0x34u, 0x4bu, 0x3cu, 0x80u, 0x59u, 0x83u, 0x2cu, 0xbcu, 0x66u, 0x33u, 0x4eu, 0xd5u, 0x9bu, 0xe2u, 0xbbu, 0x5au, 0xd2u, 0xf1u
};

static void pr_op_result(struct pr_out *o, int rollback, const char *what)
{
    pr_out_str(o, rollback ? "ROLLBACK_RESULT=" : "UPDATE_RESULT=");
    pr_out_str(o, what);
    pr_out_ch(o, '\n');
}

static int pr_read_mode(char *buf, uint32_t cap)
{
    intptr_t fd, rc;
    uint32_t n = 0;
    if (!buf || cap < 8u) return -1;
    fd = probe_sys(PR_SYS_OPEN, (intptr_t)(uintptr_t)PR_MODE_PATH, 0, 0);
    if (fd < 0) return -1;
    for (;;) {
        if (n + 1u >= cap) { (void)probe_sys(PR_SYS_CLOSE, fd, 0, 0); return -1; }
        rc = probe_sys(PR_SYS_READ, fd, (intptr_t)(uintptr_t)(buf + n), (intptr_t)(cap - 1u - n));
        if (rc == (intptr_t)PR_EINTR) continue;
        if (rc < 0) { (void)probe_sys(PR_SYS_CLOSE, fd, 0, 0); return -1; }
        if (rc == 0) break;
        n += (uint32_t)rc;
    }
    (void)probe_sys(PR_SYS_CLOSE, fd, 0, 0);
    buf[n] = 0;
    return (int)n;
}

int a7r3_sd_slot_update_core(void)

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
    int before_rc = -1, after_rc = -1;
    int fsync_rc = -1, fclose_rc = -1;
    int mode_len = -1, mode_update = 0, mode_read = 0, mode_read1 = 0, mode_rollback = 0;
    char mode_buf[16];
    uint8_t oldbuf[PR_MANIFEST_SIZE + 1u], newbuf[PR_MANIFEST_SIZE + 1u];
    uint8_t statebuf[PR_STATE_SIZE + 1u];
    uint32_t old_got = 0, new_got = 0, state_got = 0;
    int old_close_rc = -1, rb_fp_rc = 0, rb_close_rc = -1;
    int old_match = 0, readback_match = 0, write_all_ok = 0;
    int st_ok = 0, st_seq = 0, st_code = 0, st_slot = -1, st_digest_ok = 0;
    unsigned mask = 0;
    char name[PR_NAME_MAX];
    const char *skip = 0;

    pr_out_init(&out);
    pr_zero(&ops, (uint32_t)sizeof(ops));
    pr_zero(name, (uint32_t)sizeof(name));
    pr_zero(find_info, (uint32_t)sizeof(find_info));
    mode_len = pr_read_mode(mode_buf, (uint32_t)sizeof(mode_buf));
    if (mode_len == 6 && pr_memeq(mode_buf, "update", 6u)) mode_update = 1;
    else if (mode_len == 4 && pr_memeq(mode_buf, "read", 4u)) mode_read = 1;
    else if (mode_len == 5 && pr_memeq(mode_buf, "read1", 5u)) mode_read1 = 1;
    else if (mode_len == 8 && pr_memeq(mode_buf, "rollback", 8u)) mode_rollback = 1;
    pr_out_str(&out, PR_VERSION_STR "\n");
    if (!mode_update && !mode_read && !mode_read1 && !mode_rollback) {
        pr_out_str(&out, "MODE=invalid\nMODE_FILE_OK=0\nPROBE_RESULT=STOP_MODE_FILE_INVALID\n");
        pr_out_flush(&out);
        return 2;
    }
    pr_out_str(&out, "MODE=");
    pr_out_str(&out, mode_update ? "update" : (mode_rollback ? "rollback" : (mode_read1 ? "read1" : "read")));
    pr_out_ch(&out, '\n');
    pr_out_str(&out, "MODE_FILE_OK=1\n");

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

    ops.set_ctx((void *)ctx);
    pr_out_str(&out, "SET_CTX_CALLED=1 SET_CTX_CTX="); pr_out_hexptr(&out, ctx);
    pr_out_str(&out, " SET_CTX_RESTORED=0\n");


    if (mode_update || mode_rollback) {
        const uint8_t *expect_old = mode_rollback ? PR_NEW_MANIFEST : PR_OLD_MANIFEST;
        const uint8_t *write_manifest = mode_rollback ? PR_OLD_MANIFEST : PR_NEW_MANIFEST;
        const char *expect_old_sha = mode_rollback ? PR_NEW_SHA256 : PR_OLD_SHA256;
        const char *target_sha = mode_rollback ? PR_OLD_SHA256 : PR_NEW_SHA256;
        const char *target_digest_hex = mode_rollback ? PR_OLD_DIGEST_HEX : PR_NEW_DIGEST_HEX;
        before_rc = pr_fsfirst_exact(&out, &ops, drv, find_info, cache_addr, &maps,
                                     PR_SLOT_FILE, "SLOT_A_BEFORE", &exact_attr);
        pr_out_str(&out, "SLOT_EXISTS_BEFORE="); pr_out_u32(&out, before_rc == 0 ? 1u : 0u);
        pr_out_ch(&out, '\n');
        if (before_rc != 0) {
            if (before_rc == 2) pr_op_result(&out, mode_rollback, "NOT_FOUND");
            else pr_op_result(&out, mode_rollback, "ERROR_BEFORE");
            goto locked_done;
        }

        /* Read the old 160 bytes FIRST; only exact old manifest may be replaced. */
        {
            void *fp = ops.fopen(PR_SLOT_FILE, "r");
            pr_out_str(&out, "FOPEN_R_OLD_CALLED=1 FOPEN_R_OLD_OK="); pr_out_u32(&out, fp ? 1u : 0u);
            pr_out_ch(&out, '\n');
            if (!fp) {
                pr_op_result(&out, mode_rollback, "FAIL_FOPEN_R_OLD");
                goto locked_done;
            }
            for (;;) {
                uint32_t n;
                if (old_got >= (uint32_t)sizeof(oldbuf)) break;
                n = ops.fread(oldbuf + old_got, 1u, (uint32_t)sizeof(oldbuf) - old_got, fp);
                if (n == 0u) break;
                old_got += n;
            }
            old_close_rc = ops.fclose(fp);
        }
        old_match = (old_got == PR_MANIFEST_SIZE) &&
                    pr_memeq((const char *)oldbuf, (const char *)expect_old, PR_MANIFEST_SIZE);
        pr_out_str(&out, "OLD_READ_BYTES="); pr_out_u32(&out, old_got);
        pr_out_str(&out, " FCLOSE_OLD_RC="); pr_out_i32(&out, old_close_rc);
        pr_out_str(&out, " OLD_MANIFEST_MATCH="); pr_out_u32(&out, old_match ? 1u : 0u);
        pr_out_ch(&out, '\n');
        pr_out_str(&out, "OLD_SHA256_EXPECTED="); pr_out_str(&out, expect_old_sha); pr_out_ch(&out, '\n');
        if (old_got != PR_MANIFEST_SIZE || !old_match || old_close_rc != 0) {
            pr_op_result(&out, mode_rollback, "OLD_MISMATCH");
            goto locked_done;
        }

        /* Write exactly the new 160B manifest in 5x32-byte chunks. */
        {
            void *fp = ops.fopen(PR_SLOT_FILE, "w");
            pr_out_str(&out, "FOPEN_W_CALLED=1 FOPEN_W_OK="); pr_out_u32(&out, fp ? 1u : 0u);
            pr_out_str(&out, " FOPEN_W_PATH=" PR_SLOT_FILE "\n");
            if (!fp) {
                pr_op_result(&out, mode_rollback, "FAIL_FOPEN_W");
                goto locked_done;
            }
            write_all_ok = 1;
            {
                uint32_t off = 0, idx = 0;
                while (off < PR_MANIFEST_SIZE) {
                    uint32_t wlen = PR_MANIFEST_SIZE - off;
                    uint32_t got;
                    if (wlen > 32u) wlen = 32u;
                    got = ops.fwrite(write_manifest + off, 1u, wlen, fp);
                    pr_out_str(&out, "FWRITE idx="); pr_out_u32(&out, idx);
                    pr_out_str(&out, " off="); pr_out_u32(&out, off);
                    pr_out_str(&out, " count="); pr_out_u32(&out, wlen);
                    pr_out_str(&out, " ret="); pr_out_i32(&out, (int32_t)got);
                    pr_out_str(&out, " ok="); pr_out_u32(&out, got == wlen ? 1u : 0u);
                    pr_out_ch(&out, '\n');
                    idx++;
                    if (got != wlen) { write_all_ok = 0; break; }
                    off += wlen;
                }
            }
            fsync_rc = ops.fsync(fp);
            pr_out_str(&out, "FSYNC_RC="); pr_out_i32(&out, fsync_rc); pr_out_ch(&out, '\n');
            fclose_rc = ops.fclose(fp);
            pr_out_str(&out, "FCLOSE_W_RC="); pr_out_i32(&out, fclose_rc); pr_out_ch(&out, '\n');
        }

        /* Read back exactly 160 bytes + one sentinel byte; must equal new manifest. */
        {
            void *fp = ops.fopen(PR_SLOT_FILE, "r");
            rb_fp_rc = fp ? 1 : 0;
            pr_out_str(&out, "FOPEN_R_READBACK_CALLED=1 FOPEN_R_READBACK_OK=");
            pr_out_u32(&out, fp ? 1u : 0u); pr_out_ch(&out, '\n');
            if (fp) {
                for (;;) {
                    uint32_t n;
                    if (new_got >= (uint32_t)sizeof(newbuf)) break;
                    n = ops.fread(newbuf + new_got, 1u, (uint32_t)sizeof(newbuf) - new_got, fp);
                    if (n == 0u) break;
                    new_got += n;
                }
                rb_close_rc = ops.fclose(fp);
            }
        }
        readback_match = (new_got == PR_MANIFEST_SIZE) &&
                         pr_memeq((const char *)newbuf, (const char *)write_manifest, PR_MANIFEST_SIZE);
        pr_out_str(&out, "NEW_READBACK_BYTES="); pr_out_u32(&out, new_got);
        pr_out_str(&out, " FCLOSE_READBACK_RC="); pr_out_i32(&out, rb_close_rc);
        pr_out_str(&out, " READBACK_MATCH="); pr_out_u32(&out, readback_match ? 1u : 0u);
        pr_out_ch(&out, '\n');
        pr_out_str(&out, "NEW_SHA256_EXPECTED="); pr_out_str(&out, target_sha); pr_out_ch(&out, '\n');
        pr_out_str(&out, "NEW_DIGEST="); pr_out_str(&out, target_digest_hex); pr_out_ch(&out, '\n');

        after_rc = pr_fsfirst_exact(&out, &ops, drv, find_info, cache_addr, &maps,
                                    PR_SLOT_FILE, "SLOT_A_AFTER", &exact_attr);
        pr_out_str(&out, "SLOT_EXISTS_AFTER="); pr_out_u32(&out, after_rc == 0 ? 1u : 0u);
        pr_out_ch(&out, '\n');
        if (write_all_ok && fsync_rc == 0 && fclose_rc == 0 && readback_match &&
            rb_fp_rc == 1 && rb_close_rc == 0 && after_rc == 0)
            pr_op_result(&out, mode_rollback, "OK");
        else if (!write_all_ok)
            pr_op_result(&out, mode_rollback, "WRITE_FAILED");
        else if (fsync_rc != 0)
            pr_op_result(&out, mode_rollback, "FSYNC_FAILED");
        else if (fclose_rc != 0)
            pr_op_result(&out, mode_rollback, "FCLOSE_FAILED");
        else
            pr_op_result(&out, mode_rollback, "READBACK_FAILED");
        goto locked_done;
    }

    /* mode_read: READ-ONLY STATE.BIN parse (no writes/remove). */
    before_rc = pr_fsfirst_exact(&out, &ops, drv, find_info, cache_addr, &maps,
                                 PR_STATE_FILE, "STATE_BIN", &exact_attr);
    if (before_rc != 0) {
        if (before_rc == 2) pr_out_str(&out, "STATE_RESULT=NOT_FOUND\n");
        else pr_out_str(&out, "STATE_RESULT=ERROR_BEFORE\n");
        goto locked_done;
    }
    {
        void *fp = ops.fopen(PR_STATE_FILE, "r");
        pr_out_str(&out, "FOPEN_R_STATE_CALLED=1 FOPEN_R_STATE_OK=");
        pr_out_u32(&out, fp ? 1u : 0u); pr_out_ch(&out, '\n');
        if (!fp) {
            pr_out_str(&out, "STATE_RESULT=FAIL_FOPEN_R\n");
            goto locked_done;
        }
        for (;;) {
            uint32_t n;
            if (state_got >= (uint32_t)sizeof(statebuf)) break;
            n = ops.fread(statebuf + state_got, 1u, (uint32_t)sizeof(statebuf) - state_got, fp);
            if (n == 0u) break;
            state_got += n;
        }
        old_close_rc = ops.fclose(fp);
    }
    pr_out_str(&out, "STATE_READ_BYTES="); pr_out_u32(&out, state_got);
    pr_out_str(&out, " FCLOSE_STATE_RC="); pr_out_i32(&out, old_close_rc);
    pr_out_ch(&out, '\n');
    if (state_got == PR_STATE_SIZE) {
        st_ok = 1;
        if (!pr_memeq((const char *)statebuf, "A7R3ST01", 8u)) st_ok = 0;
        if (statebuf[8] != 1u || statebuf[9] != 0u) st_ok = 0;
        if (statebuf[10] != PR_STATE_SIZE || statebuf[11] != 0u) st_ok = 0;
        st_code = statebuf[12]; st_slot = statebuf[13];
        if (statebuf[14] != 1u || statebuf[15] != 0u) st_ok = 0;
        st_seq = (int)pr_ld32(statebuf + 16);
        if (st_seq == 0) st_ok = 0;
        if (pr_ld32(statebuf + 20) != 0u) st_ok = 0;
        { uint32_t k; for (k = 24u; k < 32u; k++) if (statebuf[k] != 0u) st_ok = 0; }
        if (st_code != 1u && st_code != 2u) st_ok = 0;
        if (st_slot != 0) st_ok = 0;   /* only slot A is the expected updated slot */
        st_digest_ok = pr_memeq((const char *)(statebuf + 32), (const char *)(mode_read1 ? PR_OLD_DIGEST : PR_NEW_DIGEST), 32u);
    }
    pr_out_str(&out, "STATE_HEADER_OK="); pr_out_u32(&out, st_ok ? 1u : 0u); pr_out_ch(&out, '\n');
    pr_out_str(&out, "STATE_SEQ="); pr_out_i32(&out, st_seq); pr_out_ch(&out, '\n');
    pr_out_str(&out, "STATE_SLOT="); pr_out_str(&out, st_slot == 0 ? "A" : (st_slot == 1 ? "B" : "?")); pr_out_ch(&out, '\n');
    pr_out_str(&out, "STATE_CODE="); pr_out_str(&out, st_code == 1 ? "OK" : (st_code == 2 ? "TRYING" : "?")); pr_out_ch(&out, '\n');
    pr_out_str(&out, "STATE_DIGEST_OK="); pr_out_u32(&out, st_digest_ok ? 1u : 0u); pr_out_ch(&out, '\n');
    pr_out_str(&out, "STATE_DIGEST_HEX=");
    if (state_got >= 64u) { uint32_t k; static const char hx[] = "0123456789abcdef";
        for (k = 32u; k < 64u; k++) { pr_out_ch(&out, hx[statebuf[k] >> 4]); pr_out_ch(&out, hx[statebuf[k] & 15]); } }
    pr_out_str(&out, "\nEXPECTED_DIGEST="); pr_out_str(&out, mode_read1 ? PR_OLD_DIGEST_HEX : PR_NEW_DIGEST_HEX); pr_out_ch(&out, '\n');
    if (st_ok && st_digest_ok && state_got == PR_STATE_SIZE)
        pr_out_str(&out, "STATE_RESULT=OK\n");
    else
        pr_out_str(&out, "STATE_RESULT=MISMATCH\n");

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
__attribute__((constructor)) static void a7r3_sd_slot_update_ctor(void)
{
    (void)a7r3_sd_slot_update_core();
}
#endif
