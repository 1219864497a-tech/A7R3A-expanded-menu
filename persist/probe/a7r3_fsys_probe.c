/* a7r3_fsys_probe.c - A7R3A fw1.00 read-only Fsys contract probe.
 *
 * OFFLINE SOURCE ONLY.  Nothing here has been run on ARM.  Two build shapes:
 *
 *   A7R3_PROBE_ELF  freestanding static ARM ET_EXEC.  Run from a fresh
 *                   Service Terminal shell it is a new process whose
 *                   /proc/self/maps normally has NO libInfraFsys.so; in that
 *                   case it reports MAPS_FSYS=ABSENT and stops (exit 3) without
 *                   any Fsys call.  Only /proc/self/maps is ever opened
 *                   (literal flags 0) and only fd 1 is ever written.
 *
 *   A7R3_PROBE_DSO  freestanding shared object to be loaded into the process
 *                   that already maps libInfraFsys.so (im.elf).  Its
 *                   constructor runs the same read-only probe once and never
 *                   exits the host process.  Loading it needs a SEPARATE,
 *                   explicit approval; it is never loaded or invoked here.
 *
 * Fsys use (only after the maps checks above):
 *   Fsys_GetMountDrives() once.  If bit0 is absent: stop.
 *   get_drv("A:\\") once.  Only this one root string exists in this file.
 *   Fields read only after a /proc/self/maps coverage check for the exact
 *   byte range: drv+0x0a PF, +0x920 fs_type, +0x954 NUL-terminated device
 *   name, +0x250 ctx pointer, +0x135c state pointer (and its 32-bit word),
 *   +0x254 one-byte find cache.
 *   get_mutex(drv+0x954) is called ONLY when the name starts with "/dev/mmc".
 *   From a non-negative mutex id on there is exactly one unlock_dev(id) call
 *   on every path (try/finally shape: no return before it).  No other Fsys
 *   entry point is called; set_ctx is never called.
 *   Output is buffered and is flushed only AFTER that unlock on locked paths.
 *   Exceptions: early stops before any mutex id is obtained write their
 *   partial report without an unlock.  In particular a successful get_drv
 *   followed by a non-/dev/mmc* name or get_mutex<0 may still hold the
 *   get_drv lock as an UNRESOLVED lock with no id to unlock; those paths
 *   print LOCK_NOTE=...UNRESOLVED and exit without calling unlock_dev.
 *   PRFILE_fsfirst(drv, pattern, 0x80, find_info[2112]) / PRFILE_fsnext(drv,
 *   find_info) only for four literal E: patterns and only when the driver is
 *   a readable /dev/mmc drive whose drv+0x0a PF byte is exactly 'E' (0x45;
 *   fail closed otherwise), with non-NULL ctx, readable non-NULL state
 *   pointer, state word with (word & 0x140) == 0, fs_type != 0x10, and a
 *   writable drv+0x254 cache.  Before EVERY fsfirst: the 2112-byte find_info
 *   is zeroed and drv+0x254 is written 0 (the same order as the existing LUT
 *   code).  fsnext is only called while the previous rc was 0, bounded to 64
 *   entries per pattern.  No file is opened through PRFILE and no other
 *   filesystem call exists in this file.
 *
 * Only raw Linux ARM EABI syscalls are used: exit(1), read(3), write(4),
 * open(5) on /proc/self/maps, close(6); in the PR_DSO_FILE_OUTPUT build only,
 * additionally open/read/close /proc/mounts, unlink(10) and O_EXCL-create
 * (flags 193, mode 0600) of the single fixed path
 * "/tmp_bt/a7r3_fsys_probe_result.txt".  The DSO never writes fd 1; the
 * standalone ELF keeps stdout.  A7R3_PROBE_HOST compiles the same core
 * against tests' fake syscalls/fake Fsys (never linked for ARM).
 */
#include <stdint.h>
#include <stddef.h>

#if defined(A7R3_PROBE_ELF)
#  define A7R3_PROBE_MODE_STR "elf"
#elif defined(A7R3_PROBE_DSO)
#  define A7R3_PROBE_MODE_STR "dso"
#else
#  define A7R3_PROBE_MODE_STR "host"
#endif

/* Hardware finding: im.elf fd 1 is /dev/console, not the Service Terminal.
 * The DSO build MUST use the fixed /tmp_bt tmpfs result-file channel. */
#if defined(A7R3_PROBE_DSO) && !defined(PR_DSO_FILE_OUTPUT)
#error "DSO build requires PR_DSO_FILE_OUTPUT (no fd1/stdout writes in im.elf)"
#endif

#define PR_VERSION_STR "A7R3_FSYS_PROBE 1"

/* ---- libInfraFsys.so offsets (Thumb bit included, A7R3A fw1.00) -------- */
#define PR_FSYS_OFF_GET_DRV        0x00016AF1u
#define PR_FSYS_OFF_GET_MUTEX      0x00016A11u
#define PR_FSYS_OFF_UNLOCK_DEV     0x00024F09u
#define PR_FSYS_OFF_GET_MOUNTS     0x00017D71u
#define PR_FSYS_OFF_PRFILE_FSFIRST 0x0002033Du
#define PR_FSYS_OFF_PRFILE_FSNEXT  0x00020531u

/* ---- driver object offsets (inherited from the existing A7R3A code) ----- */
#define PR_DRV_OFF_PF              0x00Au
#define PR_DRV_OFF_CTX             0x250u
#define PR_DRV_OFF_FIND_CACHE      0x254u
#define PR_DRV_OFF_FS_TYPE         0x920u
#define PR_DRV_OFF_NAME            0x954u
#define PR_DRV_OFF_STATE_PTR       0x135Cu
#define PR_DRV_STATE_BUSY_MASK     0x140u
#define PR_DRV_MIN_READABLE        0x980u
#define PR_DRV_FULL_READABLE_END   0x1360u

#define PR_FS_TYPE_TNTFS           0x10u

/* Root is still the physical A: drive only.  The real A7R3A PRFILE prefix
 * (drv+0x0a) was measured as 'E' (0x45); the four PRFILE patterns use E:
 * and enumeration is fail-closed unless pf == PR_DRV_EXPECTED_PF. */
#define PR_ROOT_A   "A:\\"
#define PR_DRV_EXPECTED_PF      0x45u   /* 'E' measured on A7R3A fw1.00 */
#define PR_PAT_A7R3EXT_ALL      "E:\\A7R3EXT\\*"
#define PR_PAT_CONFIG_CFG       "E:\\A7R3EXT\\CONFIG.CFG"
#define PR_PAT_PERSIST_ABSENT   "E:\\A7R3EXT\\PERSIST_ABSENT_*"
#define PR_PAT_PERSIST_ALL      "E:\\A7R3EXT\\PERSIST\\*"

#define PR_DEV_MMC_PREFIX       "/dev/mmc"
#define PR_DEV_MMC_PREFIX_LEN   8u

/* ---- /proc/self/maps reader limits -------------------------------------- */
#define PR_MAPS_PATH            "/proc/self/maps"
#define PR_MAPS_MAX_BYTES       (1024u * 1024u)
#define PR_MAPS_MAX_RANGES      1024u
#define PR_MAPS_WR_BITS         (PR_MAPS_MAX_RANGES / 8u)
#define PR_LINE_MAX             512u
#define PR_CHUNK_MAX            384u

/* ---- PRFILE find limits (only to bound the loop) ------------------------ */
#define PR_FIND_INFO_SIZE       2112u
#define PR_FIND_ATTR_DEFAULT    0x80u
#define PR_FIND_MAX_ENTRIES     64u
#define PR_FIND_MAX_PRINT       8u
#define PR_NAME_MAX             96u

/* ---- raw Linux ARM EABI syscall numbers (the ONLY syscalls in this file) - */
#define PR_SYS_EXIT             1
#define PR_SYS_READ             3
#define PR_SYS_WRITE            4
#define PR_SYS_OPEN             5
#define PR_SYS_CLOSE            6
#define PR_SYS_UNLINK           10
#define PR_EINTR                (-4)

/* ---- probe exit codes (returned, not printed by the core) --------------- */
#define PR_EXIT_COMPLETE        0
#define PR_EXIT_STDOUT          1
#define PR_EXIT_MAPS            3
#define PR_EXIT_NO_A_BIT        4
#define PR_EXIT_GET_DRV         5
#define PR_EXIT_BAD_NAME        6
#define PR_EXIT_GET_MUTEX       7
#define PR_EXIT_UNLOCK          8

struct pr_fsys {
    int (*get_drv)(const char *root, void **out_drv);
    int (*get_mutex)(const char *device_name);
    int (*unlock_dev)(int mutex_id);
    unsigned (*get_mount_drives)(void);
    int (*fsfirst)(void *drv, const char *pattern, unsigned attr, void *find_info);
    int (*fsnext)(void *drv, void *find_info);
};

#ifdef A7R3_PROBE_HOST
/* Provided by the host-only simulator (tests; never linked for ARM). */
extern intptr_t a7r3_probe_host_syscall(long nr, intptr_t a, intptr_t b, intptr_t c);
extern struct pr_fsys a7r3_probe_host_fsys;
#endif

/* ---------------------------------------------------------------- basics -- */

static void pr_zero(void *p, uint32_t n)
{
    volatile uint8_t *b = (volatile uint8_t *)p;
    uint32_t i;
    for (i = 0; i < n; i++)
        b[i] = 0;
}

#ifdef A7R3_PROBE_HOST
static void pr_copy(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    uint32_t i;
    for (i = 0; i < n; i++)
        d[i] = s[i];
}
#endif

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

static int pr_memeq(const char *a, const char *b, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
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

/* ------------------------------------------------------------- raw syscalls */
/* The only svc instruction in this file.  PR_SYS_HOST substitutes the fake
 * syscalls compiled by the offline host simulator only. */
__attribute__((noinline)) static intptr_t probe_sys(long nr, intptr_t a, intptr_t b, intptr_t c)
{
#ifdef A7R3_PROBE_HOST
    return a7r3_probe_host_syscall(nr, a, b, c);
#else
    register long r7 __asm__("r7") = nr;
    register intptr_t r0 __asm__("r0") = a;
    register intptr_t r1 __asm__("r1") = b;
    register intptr_t r2 __asm__("r2") = c;
    __asm__ volatile("svc #0"
                     : "+r"(r0)
                     : "r"(r7), "r"(r1), "r"(r2)
                     : "memory");
    return r0;
#endif
}

/* --------------------------------------------------------------- maps ------ */

struct pr_maps {
    uint32_t n;
    uint32_t wr_bits;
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
        if (c >= '0' && c <= '9')
            d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f')
            d = (uint32_t)(c - 'a') + 10u;
        else if (c >= 'A' && c <= 'F')
            d = (uint32_t)(c - 'A') + 10u;
        else
            break;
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

/* 1 = parsed, 0 = malformed, 2 = too many readable ranges. */
static int pr_maps_line(struct pr_maps *m, char *line)
{
    const char *p = line;
    uintptr_t lo = 0, hi = 0;
    int readable, writable;
    uint32_t k;

    if (*p == 0)
        return 1;
    if (!pr_parse_hex(&p, &lo))
        return 0;
    if (*p != '-')
        return 0;
    p++;
    if (!pr_parse_hex(&p, &hi))
        return 0;
    if (hi <= lo)
        return 0;
    if (*p != ' ')
        return 0;
    p++;
    if (p[0] == 0 || p[1] == 0 || p[2] == 0 || p[3] == 0 || p[4] != ' ')
        return 0;
    if (!(p[0] == 'r' || p[0] == '-'))
        return 0;
    if (!(p[1] == 'w' || p[1] == '-'))
        return 0;
    if (!(p[2] == 'x' || p[2] == '-'))
        return 0;
    if (!(p[3] == 'p' || p[3] == 's' || p[3] == '-'))
        return 0;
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

    /* offset, dev, inode */
    for (k = 0; k < 3u; k++) {
        while (*p == ' ')
            p++;
        if (*p == 0)
            return 0;
        while (*p != 0 && *p != ' ')
            p++;
    }
    while (*p == ' ')
        p++;
    if (*p != 0) {
        const char *base = p;
        const char *s = p;
        while (*s) {
            if (*s == '/')
                base = s + 1;
            s++;
        }
        if (pr_streq(base, "libInfraFsys.so")) {
            if (m->fsys_base == 0 || lo < m->fsys_base)
                m->fsys_base = lo;
        }
    }
    return 1;
}

static int pr_maps_load(struct pr_maps *m, uint32_t *out_bytes)
{
    char line[PR_LINE_MAX];
    char chunk[PR_CHUNK_MAX];
    uint32_t line_len = 0, total = 0, i;
    int overflow = 0, ok = 0;
    intptr_t fd, rc;

    pr_zero(m, (uint32_t)sizeof(*m));
    fd = probe_sys(PR_SYS_OPEN, (intptr_t)(uintptr_t)PR_MAPS_PATH, 0, 0);
    if (fd < 0)
        return -1;

    for (;;) {
        rc = probe_sys(PR_SYS_READ, fd, (intptr_t)(uintptr_t)chunk,
                       (intptr_t)sizeof(chunk));
        if (rc == (intptr_t)PR_EINTR)
            continue;
        if (rc < 0)
            goto done;
        if (rc == 0)
            break;
        if ((uintptr_t)rc > (uintptr_t)sizeof(chunk))
            goto done;
        if (total + (uint32_t)rc > PR_MAPS_MAX_BYTES)
            goto done;
        total += (uint32_t)rc;
        for (i = 0; i < (uint32_t)rc; i++) {
            unsigned char c = (unsigned char)chunk[i];
            if (c == 0)
                goto done;
            if (c == '\n') {
                int r;
                if (overflow)
                    goto done;
                line[line_len] = 0;
                r = pr_maps_line(m, line);
                if (r != 1)
                    goto done;
                line_len = 0;
            } else if (!overflow) {
                if (line_len + 1u < (uint32_t)sizeof(line)) {
                    line[line_len++] = (char)c;
                } else {
                    overflow = 1;
                }
            }
        }
    }
    if (overflow)
        goto done;
    if (line_len != 0) {
        int r;
        line[line_len] = 0;
        r = pr_maps_line(m, line);
        if (r != 1)
            goto done;
    }
    ok = 1;

done:
    (void)probe_sys(PR_SYS_CLOSE, fd, 0, 0);
    if (out_bytes)
        *out_bytes = total;
    if (!ok)
        m->n = 0;
    return ok ? 0 : -1;
}

static int pr_cover(const struct pr_maps *m, uintptr_t addr, uintptr_t len,
                    int need_wr)
{
    uintptr_t end;
    uint32_t i;
    if (!m || addr == 0 || len == 0)
        return 0;
    if (addr < (uintptr_t)0x8000u)
        return 0;
    end = addr + len;
    if (end < addr)
        return 0;
    for (i = 0; i < m->n; i++) {
        if (addr >= m->lo[i] && end <= m->hi[i]) {
            if (need_wr && !(m->wr[i >> 3] & (uint8_t)(1u << (i & 7u))))
                continue;
            return 1;
        }
    }
    return 0;
}

/* Copy from memory only after a maps coverage check for the exact range. */
static int pr_read(const struct pr_maps *m, uintptr_t addr, void *dst, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    uint32_t i;
    if (!pr_cover(m, addr, (uintptr_t)n, 0))
        return 0;
    for (i = 0; i < n; i++)
        d[i] = *(const volatile uint8_t *)(addr + i);
    return 1;
}

/* NUL-terminated copy out of mapped memory, one checked byte at a time. */
static int pr_read_cstr(const struct pr_maps *m, uintptr_t src, char *dst,
                        uint32_t cap, uint32_t *out_len)
{
    uint32_t n = 0;
    if (!dst || !out_len || cap == 0)
        return 0;
    for (;;) {
        char c;
        if (n >= cap)
            return 0;
        if (src + n < src)
            return 0;
        if (!pr_cover(m, src + n, 1, 0))
            return 0;
        c = *(const volatile char *)(src + n);
        dst[n++] = c;
        if (c == 0) {
            *out_len = n - 1u;
            return 1;
        }
    }
}

static int pr_add_off(uintptr_t base, uint32_t off, uintptr_t *out)
{
    uintptr_t a = base + (uintptr_t)off;
    if (a < base)
        return 0;
    *out = a;
    return 1;
}

/* --------------------------------------------------------------- output ---- */

#ifndef PR_OUT_CAP
#define PR_OUT_CAP 12288u
#endif

/* DSO file-output channel (PR_DSO_FILE_OUTPUT).
 *
 * Hardware finding: im.elf's fd 1 (and /proc/<pid>/fd/1) is /dev/console, not
 * the Service Terminal.  The DSO build therefore MUST NOT write fd 1 (a
 * blocked console could stall an im.elf thread even after the Fsys lock was
 * released).  It writes ONLY this one fixed /tmp_bt tmpfs path: it first
 * reads /proc/mounts itself and requires the LAST /tmp_bt entry to have
 * fstype tmpfs (else it writes nothing), then unlink(fixed) +
 * open(fixed, O_WRONLY|O_CREAT|O_EXCL, 0600) + write_all + close.  No other
 * path is ever opened or unlinked.  The standalone ELF keeps stdout. */
#ifdef PR_DSO_FILE_OUTPUT
#define PR_MOUNTS_PATH "/proc/mounts"
#define PR_RESULT_PATH "/tmp_bt/a7r3_fsys_probe_result.txt"
#define PR_RESULT_OPEN_FLAGS 193u   /* O_WRONLY(1)|O_CREAT(0100)|O_EXCL(0200) */
#define PR_RESULT_OPEN_MODE  0600u
#endif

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

#ifdef PR_DSO_FILE_OUTPUT
/* Split one /proc/mounts line into whitespace fields: field 2 == "/tmp_bt"
 * (exact) and field 3 tells whether the fstype is exactly "tmpfs". */
static void pr_mount_line_classify(const char *line, int *matched, int *is_tmpfs)
{
    const char *p = line;
    const char *f2 = 0, *f3 = 0;
    uint32_t l2 = 0, l3 = 0, field = 0;
    *matched = 0;
    *is_tmpfs = 0;
    while (*p) {
        const char *s;
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        s = p;
        while (*p && *p != ' ' && *p != '\t')
            p++;
        field++;
        if (field == 2) {
            f2 = s;
            l2 = (uint32_t)(p - s);
        } else if (field == 3) {
            f3 = s;
            l3 = (uint32_t)(p - s);
            break;
        }
    }
    if (field >= 3 && f2 && f3 && l2 == 7u && pr_memeq(f2, "/tmp_bt", 7u)) {
        *matched = 1;
        *is_tmpfs = (l3 == 5u && pr_memeq(f3, "tmpfs", 5u)) ? 1 : 0;
    }
}

/* Returns 1 only if the LAST /proc/mounts entry for mountpoint /tmp_bt is
 * tmpfs.  Reads the whole file itself (open flags 0), no shell involved. */
static int pr_tmp_bt_last_is_tmpfs(void)
{
    char line[PR_LINE_MAX];
    char chunk[PR_CHUNK_MAX];
    uint32_t line_len = 0, i;
    int overflow = 0, saw = 0, last_tmpfs = 0, ok = 0;
    intptr_t fd, rc;

    fd = probe_sys(PR_SYS_OPEN, (intptr_t)(uintptr_t)PR_MOUNTS_PATH, 0, 0);
    if (fd < 0)
        return 0;
    for (;;) {
        rc = probe_sys(PR_SYS_READ, fd, (intptr_t)(uintptr_t)chunk,
                       (intptr_t)sizeof(chunk));
        if (rc == (intptr_t)PR_EINTR)
            continue;
        if (rc < 0)
            goto done;
        if (rc == 0)
            break;
        if ((uintptr_t)rc > (uintptr_t)sizeof(chunk))
            goto done;
        for (i = 0; i < (uint32_t)rc; i++) {
            unsigned char c = (unsigned char)chunk[i];
            if (c == 0)
                goto done;
            if (c == '\n') {
                int matched = 0, is_tmpfs = 0;
                if (overflow)
                    goto done;
                line[line_len] = 0;
                pr_mount_line_classify(line, &matched, &is_tmpfs);
                if (matched) {
                    saw = 1;
                    last_tmpfs = is_tmpfs;
                }
                line_len = 0;
            } else if (!overflow) {
                if (line_len + 1u < (uint32_t)sizeof(line))
                    line[line_len++] = (char)c;
                else
                    overflow = 1;
            }
        }
    }
    if (overflow)
        goto done;
    if (line_len != 0) {
        int matched = 0, is_tmpfs = 0;
        line[line_len] = 0;
        pr_mount_line_classify(line, &matched, &is_tmpfs);
        if (matched) {
            saw = 1;
            last_tmpfs = is_tmpfs;
        }
    }
    ok = 1;
done:
    (void)probe_sys(PR_SYS_CLOSE, fd, 0, 0);
    return ok && saw && last_tmpfs;
}
#endif

/* The only write(2) call site in this file.  fd is a parameter: literal 1
 * only on the standalone stdout path, the result-file fd only under
 * PR_DSO_FILE_OUTPUT.  While a mutex id is held NOTHING is written: on that
 * path pr_out_flush() is called only AFTER the single unlock_dev() call.
 * Early stops before any mutex id is obtained still write their partial
 * report; in particular a successful get_drv followed by a non-/dev/mmc*
 * name or get_mutex<0 may hold the get_drv lock as an UNRESOLVED lock with
 * no id to unlock and writes/exit without calling unlock_dev (documented in
 * the probe header).  On the mutex-id path, if the bounded buffer fills,
 * further bytes are dropped and pr_out_flush() appends
 * PROBE_OUTPUT_OVERFLOW=1 after the unlock. */
static int pr_out_write_fd(int fd, const char *p, uint32_t n)
{
    uint32_t done = 0;
    while (done < n) {
        intptr_t rc;
        uint32_t want = n - done;
        if (want > 200u)
            want = 200u;
        rc = probe_sys(PR_SYS_WRITE, fd, (intptr_t)(uintptr_t)(p + done),
                       (intptr_t)want);
        if (rc == (intptr_t)PR_EINTR)
            continue;
        if (rc <= 0)
            return -1;
        done += (uint32_t)rc;
    }
    return 0;
}

#ifndef PR_DSO_FILE_OUTPUT
/* Standalone ELF: stdout, unchanged. */
static void pr_out_flush(struct pr_out *o)
{
    static const char ov[] = "\nPROBE_OUTPUT_OVERFLOW=1\n";
    if (o->n != 0) {
        if (pr_out_write_fd(1, o->b, o->n) != 0)
            o->err = 1;
        o->n = 0;
    }
    if (o->overflow) {
        if (pr_out_write_fd(1, ov, (uint32_t)(sizeof(ov) - 1u)) != 0)
            o->err = 1;
        o->overflow = 0;
    }
}
#else
/* DSO: fixed tmpfs result file only; never fd 1. */
static void pr_out_flush(struct pr_out *o)
{
    static const char ov[] = "\nPROBE_OUTPUT_OVERFLOW=1\n";
    intptr_t fd = -1, urc;
    int ok = 0;

    if (o->n == 0 && o->overflow == 0)
        return;
    if (!pr_tmp_bt_last_is_tmpfs()) {
        /* Not a confirmed /tmp_bt tmpfs: write nothing at all (no unlink,
         * no create).  The caller merely returns. */
        o->n = 0;
        o->overflow = 0;
        o->err = 1;
        return;
    }
    urc = probe_sys(PR_SYS_UNLINK, (intptr_t)(uintptr_t)PR_RESULT_PATH, 0, 0);
    if (urc != 0 && urc != (intptr_t)(-2))
        goto done;
    fd = probe_sys(PR_SYS_OPEN, (intptr_t)(uintptr_t)PR_RESULT_PATH,
                   (intptr_t)PR_RESULT_OPEN_FLAGS, (intptr_t)PR_RESULT_OPEN_MODE);
    if (fd < 0)
        goto done;
    if (o->n != 0 && pr_out_write_fd((int)fd, o->b, o->n) != 0)
        goto done;
    o->n = 0;
    if (o->overflow && pr_out_write_fd((int)fd, ov, (uint32_t)(sizeof(ov) - 1u)) != 0)
        goto done;
    o->overflow = 0;
    ok = 1;
done:
    if (fd >= 0)
        (void)probe_sys(PR_SYS_CLOSE, fd, 0, 0);
    if (!ok) {
        o->n = 0;
        o->overflow = 0;
        o->err = 1;
    }
}
#endif

static void pr_out_append(struct pr_out *o, const char *p, uint32_t n)
{
    uint32_t i;
    if (o->err)
        return;
    for (i = 0; i < n; i++) {
        if (o->n >= PR_OUT_CAP) {
            o->overflow = 1;
            return;
        }
        o->b[o->n++] = p[i];
    }
}

static void pr_out_ch(struct pr_out *o, char c)
{
    pr_out_append(o, &c, 1);
}

static void pr_out_str(struct pr_out *o, const char *s)
{
    while (*s)
        pr_out_ch(o, *s++);
}

static void pr_out_u32(struct pr_out *o, uint32_t v)
{
    char t[12];
    uint32_t n = 0;
    do {
        t[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v);
    while (n)
        pr_out_ch(o, t[--n]);
}

static void pr_out_i32(struct pr_out *o, int32_t v)
{
    uint32_t mag;
    if (v < 0) {
        pr_out_ch(o, '-');
        mag = 0u - (uint32_t)v;
    } else {
        mag = (uint32_t)v;
    }
    pr_out_u32(o, mag);
}

static void pr_out_hex8(struct pr_out *o, uint32_t v)
{
    static const char hx[] = "0123456789abcdef";
    int i;
    pr_out_str(o, "0x");
    for (i = 4; i >= 0; i -= 4)
        pr_out_ch(o, hx[(v >> i) & 0xFu]);
}

static void pr_out_hex32(struct pr_out *o, uint32_t v)
{
    static const char hx[] = "0123456789abcdef";
    int i;
    pr_out_str(o, "0x");
    for (i = 28; i >= 0; i -= 4)
        pr_out_ch(o, hx[(v >> i) & 0xFu]);
}

static void pr_out_hexptr(struct pr_out *o, uintptr_t v)
{
    static const char hx[] = "0123456789abcdef";
    int i;
    pr_out_str(o, "0x");
    for (i = (int)((sizeof(uintptr_t) * 2u - 1u) * 4u); i >= 0; i -= 4)
        pr_out_ch(o, hx[(unsigned)(v >> i) & 0xFu]);
}

static void pr_out_hexbytes(struct pr_out *o, const uint8_t *p, uint32_t n)
{
    static const char hx[] = "0123456789abcdef";
    uint32_t i;
    for (i = 0; i < n; i++) {
        pr_out_ch(o, hx[p[i] >> 4]);
        pr_out_ch(o, hx[p[i] & 0x0Fu]);
    }
}

static int pr_is_graph(uint8_t c)
{
    return c >= 0x21u && c <= 0x7Eu;
}

/* --------------------------------------------------------- Fsys resolving -- */

#ifndef A7R3_PROBE_HOST
static int pr_fn_addr(const struct pr_maps *m, uintptr_t base, uint32_t off,
                      uintptr_t *out)
{
    uintptr_t a;
    if (base == 0)
        return 0;
    if (base > ~(uintptr_t)0 - (uintptr_t)off)
        return 0;
    a = base + (uintptr_t)off;
    if ((a & (uintptr_t)1u) == 0u)
        return 0;
    if (!pr_cover(m, a & ~(uintptr_t)1u, 2, 0))
        return 0;
    *out = a;
    return 1;
}
#endif

#ifdef A7R3_PROBE_HOST
static int pr_resolve(struct pr_out *o, const struct pr_maps *m,
                      struct pr_fsys *ops)
{
    (void)o;
    (void)m;
    pr_copy(ops, &a7r3_probe_host_fsys, (uint32_t)sizeof(*ops));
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

static int pr_resolve(struct pr_out *o, const struct pr_maps *m,
                      struct pr_fsys *ops)
{
    PR_RESOLVE_ONE(get_drv, int (*)(const char *, void **),
                   PR_FSYS_OFF_GET_DRV, "get_drv");
    PR_RESOLVE_ONE(get_mutex, int (*)(const char *),
                   PR_FSYS_OFF_GET_MUTEX, "get_mutex");
    PR_RESOLVE_ONE(unlock_dev, int (*)(int),
                   PR_FSYS_OFF_UNLOCK_DEV, "unlock_dev");
    PR_RESOLVE_ONE(get_mount_drives, unsigned (*)(void),
                   PR_FSYS_OFF_GET_MOUNTS, "get_mount_drives");
    PR_RESOLVE_ONE(fsfirst, int (*)(void *, const char *, unsigned, void *),
                   PR_FSYS_OFF_PRFILE_FSFIRST, "fsfirst");
    PR_RESOLVE_ONE(fsnext, int (*)(void *, void *),
                   PR_FSYS_OFF_PRFILE_FSNEXT, "fsnext");
    return 1;
}
#endif

/* ---------------------------------------------------------- PRFILE enum ---- */

static void pr_report_entry(struct pr_out *o, const struct pr_maps *m,
                            const uint8_t *info, uint32_t idx)
{
    uintptr_t np;
    uint32_t attr, i;
    char nb[80];
    uint32_t nl = 0;

    np = pr_ldptr(info);
    attr = (uint32_t)info[0x26];
    pr_out_str(o, "  ENTRY idx=");
    pr_out_u32(o, idx);
    pr_out_str(o, " attr=");
    pr_out_hex8(o, attr);
    if (np == 0) {
        pr_out_str(o, " name=<NULL>\n");
        return;
    }
    if (!pr_read_cstr(m, np, nb, (uint32_t)sizeof(nb), &nl)) {
        pr_out_str(o, " name=<UNREADABLE>\n");
        return;
    }
    pr_out_str(o, " name=");
    if (nl == 0) {
        pr_out_str(o, "<EMPTY>");
    } else {
        uint32_t lim = nl > 64u ? 64u : nl;
        for (i = 0; i < lim; i++) {
            uint8_t c = (uint8_t)nb[i];
            pr_out_ch(o, pr_is_graph(c) ? (char)c : '?');
        }
        if (nl > lim)
            pr_out_str(o, "...");
    }
    pr_out_ch(o, '\n');
}

static void pr_run_find(struct pr_out *o, const struct pr_maps *m,
                        struct pr_fsys *ops, void *drv, uint8_t *find_info,
                        uintptr_t cache_addr, const char *label,
                        const char *pattern)
{
    int first_rc, rc;
    uint32_t count = 0, next_calls = 0, printed = 0, limit_hit = 0;

    /* Same invalidation order as the existing LUT code: zero find_info,
     * then clear the one-byte drv+0x254 cache. */
    pr_zero(find_info, PR_FIND_INFO_SIZE);
    *(volatile uint8_t *)cache_addr = 0;

    pr_out_str(o, "FIND label=");
    pr_out_str(o, label);
    pr_out_str(o, " pattern=");
    pr_out_str(o, pattern);
    pr_out_str(o, " attr=0x80 info_zero=2112 cache_zero=1\n");

    first_rc = ops->fsfirst(drv, pattern, PR_FIND_ATTR_DEFAULT, find_info);
    pr_out_str(o, "FIND label=");
    pr_out_str(o, label);
    pr_out_str(o, " FIRST_RC=");
    pr_out_hex32(o, (uint32_t)first_rc);
    pr_out_str(o, " FIRST_RC_S=");
    pr_out_i32(o, (int32_t)first_rc);
    pr_out_ch(o, '\n');

    rc = first_rc;
    if (rc == 0) {
        for (;;) {
            count++;
            if (printed < PR_FIND_MAX_PRINT) {
                pr_report_entry(o, m, find_info, printed);
                printed++;
            }
            if (count >= PR_FIND_MAX_ENTRIES) {
                limit_hit = 1;
                break;
            }
            rc = ops->fsnext(drv, find_info);
            next_calls++;
            if (rc != 0)
                break;
        }
    }

    pr_out_str(o, "FIND label=");
    pr_out_str(o, label);
    pr_out_str(o, " COUNT=");
    pr_out_u32(o, count);
    pr_out_str(o, " NEXT_CALLS=");
    pr_out_u32(o, next_calls);
    pr_out_str(o, " END_RC=");
    pr_out_hex32(o, (uint32_t)rc);
    pr_out_str(o, " END_RC_S=");
    pr_out_i32(o, (int32_t)rc);
    pr_out_str(o, " LIMIT_HIT=");
    pr_out_u32(o, limit_hit);
    pr_out_ch(o, '\n');
}

/* ------------------------------------------------------------- probe core -- */

struct pr_pattern {
    const char *label;
    const char *pattern;
};

static const struct pr_pattern pr_patterns[] = {
    { "A7R3EXT_ALL", PR_PAT_A7R3EXT_ALL },
    { "CONFIG_CFG", PR_PAT_CONFIG_CFG },
    { "PERSIST_ABSENT", PR_PAT_PERSIST_ABSENT },
    { "PERSIST_ALL", PR_PAT_PERSIST_ALL },
};

int a7r3_probe_core(void)
{
    struct pr_maps maps;
    uint8_t find_info[PR_FIND_INFO_SIZE] __attribute__((aligned(16)));
    struct pr_out out;
    struct pr_fsys ops;
    uint32_t rbytes = 0, i;
    void *drv = 0;
    uintptr_t d = 0, a = 0, base = 0;
    uintptr_t ctx = 0, state_ptr = 0, cache_addr = 0;
    uint8_t pf = 0, fs = 0, cache_v = 0, wb[4];
    uint32_t pf_ok = 0, fs_ok = 0, name_ok = 0, ctx_ok = 0, sp_ok = 0;
    uint32_t sw_ok = 0, cache_rd = 0, cache_wr = 0, name_len = 0;
    uint32_t state_word = 0;
    int name_mmc = 0, get_drv_rc = 0, mid = -1, unlock_rc = 0;
    unsigned mask = 0;
    const char *skip = 0;
    char name[PR_NAME_MAX];

    pr_out_init(&out);
    pr_zero(&ops, (uint32_t)sizeof(ops));
    pr_zero(name, (uint32_t)sizeof(name));

    pr_out_str(&out, PR_VERSION_STR "\nMODE=" A7R3_PROBE_MODE_STR "\n");

    if (pr_maps_load(&maps, &rbytes) != 0) {
        pr_out_str(&out, "MAPS_LOAD=FAIL\nMAPS_FSYS=ABSENT\n");
        pr_out_flush(&out);
        return PR_EXIT_MAPS;
    }
    pr_out_str(&out, "MAPS_LOAD=OK bytes=");
    pr_out_u32(&out, rbytes);
    pr_out_str(&out, " ranges=");
    pr_out_u32(&out, maps.n);
    pr_out_ch(&out, '\n');

    base = maps.fsys_base;
    if (base == 0) {
        pr_out_str(&out, "MAPS_FSYS=ABSENT\n");
        pr_out_str(&out, "PROBE_RESULT=STOP_NO_FSYS_BASE\n");
        pr_out_flush(&out);
        return PR_EXIT_MAPS;
    }
    pr_out_str(&out, "MAPS_FSYS=PRESENT base=");
    pr_out_hexptr(&out, base);
    pr_out_ch(&out, '\n');

    if (!pr_resolve(&out, &maps, &ops)) {
        pr_out_str(&out, "PROBE_RESULT=STOP_FSYS_RESOLVE\n");
        pr_out_flush(&out);
        return PR_EXIT_MAPS;
    }

    /* ---- get_mount_drives(): exactly one call; never enumerate bits ----- */
    pr_out_str(&out, "FSYS_STEP=get_mount_drives\n");
    mask = ops.get_mount_drives();
    pr_out_str(&out, "MOUNT_MASK=");
    pr_out_hex32(&out, (uint32_t)mask);
    pr_out_str(&out, " MOUNT_MASK_DEC=");
    pr_out_u32(&out, (uint32_t)mask);
    pr_out_str(&out, " A_BIT0=");
    pr_out_u32(&out, (mask & 1u) ? 1u : 0u);
    pr_out_str(&out, " OTHER_BITS=");
    pr_out_hex32(&out, (uint32_t)(mask & ~1u));
    pr_out_ch(&out, '\n');
    if ((mask & 1u) == 0u) {
        pr_out_str(&out, "PROBE_RESULT=STOP_NO_A_BIT\n");
        pr_out_flush(&out);
        return PR_EXIT_NO_A_BIT;
    }

    /* ---- get_drv(): the only call; the only root literal is PR_ROOT_A ---- */
    pr_out_str(&out, "FSYS_STEP=get_drv root=A:\\\n");
    get_drv_rc = ops.get_drv(PR_ROOT_A, &drv);
    pr_out_str(&out, "GET_DRV_RC=");
    pr_out_hex32(&out, (uint32_t)get_drv_rc);
    pr_out_str(&out, " GET_DRV_RC_S=");
    pr_out_i32(&out, (int32_t)get_drv_rc);
    pr_out_str(&out, " DRV=");
    pr_out_hexptr(&out, (uintptr_t)drv);
    pr_out_str(&out, " DRV_NULL=");
    pr_out_u32(&out, drv ? 0u : 1u);
    pr_out_ch(&out, '\n');
    if (get_drv_rc != 0 || drv == 0) {
        pr_out_str(&out, "PROBE_RESULT=STOP_GET_DRV_FAILED\n");
        pr_out_flush(&out);
        return PR_EXIT_GET_DRV;
    }

    d = (uintptr_t)drv;

    /* ---- field reads: range check, then read; report each result -------- */
    pf_ok = pr_add_off(d, PR_DRV_OFF_PF, &a) && pr_read(&maps, a, &pf, 1);
    pr_out_str(&out, "DRV_RD_PF=");
    pr_out_u32(&out, pf_ok ? 1u : 0u);
    if (pf_ok) {
        pr_out_str(&out, " DRV_PF=");
        pr_out_hex8(&out, (uint32_t)pf);
        pr_out_str(&out, " DRV_PF_CHAR=");
        pr_out_ch(&out, pr_is_graph(pf) ? (char)pf : '?');
    }
    pr_out_ch(&out, '\n');

    fs_ok = pr_add_off(d, PR_DRV_OFF_FS_TYPE, &a) && pr_read(&maps, a, &fs, 1);
    pr_out_str(&out, "DRV_RD_FS_TYPE=");
    pr_out_u32(&out, fs_ok ? 1u : 0u);
    if (fs_ok) {
        pr_out_str(&out, " DRV_FS_TYPE=");
        pr_out_hex8(&out, (uint32_t)fs);
    }
    pr_out_ch(&out, '\n');

    name_ok = pr_add_off(d, PR_DRV_OFF_NAME, &a) &&
              pr_read_cstr(&maps, a, name, PR_NAME_MAX, &name_len);
    name_mmc = name_ok && name_len >= PR_DEV_MMC_PREFIX_LEN &&
               pr_memeq(name, PR_DEV_MMC_PREFIX, PR_DEV_MMC_PREFIX_LEN);
    pr_out_str(&out, "DRV_RD_NAME=");
    pr_out_u32(&out, name_ok ? 1u : 0u);
    if (name_ok) {
        pr_out_str(&out, " DRV_NAME_LEN=");
        pr_out_u32(&out, name_len);
        pr_out_str(&out, " DRV_NAME_MMC_PREFIX=");
        pr_out_u32(&out, name_mmc ? 1u : 0u);
        if (name_mmc) {
            pr_out_str(&out, " DRV_NAME=");
            for (i = 0; i < name_len; i++) {
                uint8_t c = (uint8_t)name[i];
                pr_out_ch(&out, pr_is_graph(c) ? (char)c : '?');
            }
        } else {
            /* Never echo a non-SD device name as text: hex only. */
            pr_out_str(&out, " DRV_NAME_HEX=");
            pr_out_hexbytes(&out, (const uint8_t *)name, name_len);
        }
    }
    pr_out_ch(&out, '\n');

    ctx_ok = pr_add_off(d, PR_DRV_OFF_CTX, &a) &&
             pr_read(&maps, a, &ctx, (uint32_t)sizeof(ctx));
    pr_out_str(&out, "DRV_RD_CTX=");
    pr_out_u32(&out, ctx_ok ? 1u : 0u);
    if (ctx_ok) {
        pr_out_str(&out, " DRV_CTX=");
        pr_out_hexptr(&out, ctx);
        pr_out_str(&out, " DRV_CTX_NONNULL=");
        pr_out_u32(&out, ctx != 0 ? 1u : 0u);
    }
    pr_out_ch(&out, '\n');

    sp_ok = pr_add_off(d, PR_DRV_OFF_STATE_PTR, &a) &&
            pr_read(&maps, a, &state_ptr, (uint32_t)sizeof(state_ptr));
    pr_out_str(&out, "DRV_RD_STATE_PTR=");
    pr_out_u32(&out, sp_ok ? 1u : 0u);
    if (sp_ok) {
        pr_out_str(&out, " DRV_STATE_PTR=");
        pr_out_hexptr(&out, state_ptr);
        pr_out_str(&out, " DRV_STATE_PTR_NONNULL=");
        pr_out_u32(&out, state_ptr != 0 ? 1u : 0u);
    }
    pr_out_ch(&out, '\n');

    if (sp_ok && state_ptr != 0 && pr_read(&maps, state_ptr, wb, 4)) {
        state_word = pr_ld32(wb);
        sw_ok = 1;
        pr_out_str(&out, "DRV_RD_STATE_WORD=1 DRV_STATE_WORD=");
        pr_out_hex32(&out, state_word);
        pr_out_str(&out, " DRV_STATE_BUSY_140=");
        pr_out_u32(&out, (state_word & PR_DRV_STATE_BUSY_MASK) != 0u ? 1u : 0u);
        pr_out_ch(&out, '\n');
    } else {
        pr_out_str(&out, "DRV_RD_STATE_WORD=0\n");
    }

    cache_rd = pr_add_off(d, PR_DRV_OFF_FIND_CACHE, &cache_addr) &&
               pr_read(&maps, cache_addr, &cache_v, 1);
    cache_wr = cache_addr != 0 && pr_cover(&maps, cache_addr, 1, 1);
    pr_out_str(&out, "DRV_RD_FIND_CACHE=");
    pr_out_u32(&out, cache_rd ? 1u : 0u);
    if (cache_rd) {
        pr_out_str(&out, " DRV_FIND_CACHE=");
        pr_out_hex8(&out, (uint32_t)cache_v);
        pr_out_str(&out, " DRV_FIND_CACHE_WRITABLE=");
        pr_out_u32(&out, cache_wr ? 1u : 0u);
    }
    pr_out_ch(&out, '\n');

    /* ---- name gate: get_mutex is only ever called for a /dev/mmc* name --- */
    if (!name_mmc) {
        pr_out_str(&out, "GET_MUTEX_CALLED=0 GET_MUTEX_SKIP=");
        pr_out_str(&out, name_ok ? "NAME_NOT_MMC" : "NAME_UNREADABLE");
        pr_out_ch(&out, '\n');
        pr_out_str(&out, "LOCK_NOTE=GET_DRV_LOCK_STATE_UNRESOLVED_NO_MUTEX_ID\n");
        pr_out_str(&out, name_ok ? "PROBE_RESULT=STOP_NAME_NOT_MMC\n"
                                 : "PROBE_RESULT=STOP_NAME_UNVERIFIED\n");
        pr_out_flush(&out);
        return PR_EXIT_BAD_NAME;
    }

    pr_out_str(&out, "FSYS_STEP=get_mutex\n");
    mid = ops.get_mutex((const char *)drv + PR_DRV_OFF_NAME);
    pr_out_str(&out, "GET_MUTEX_CALLED=1 GET_MUTEX_RC=");
    pr_out_hex32(&out, (uint32_t)mid);
    pr_out_str(&out, " GET_MUTEX_RC_S=");
    pr_out_i32(&out, (int32_t)mid);
    if (mid >= 0) {
        pr_out_str(&out, " MUTEX_ID=");
        pr_out_i32(&out, (int32_t)mid);
    }
    pr_out_ch(&out, '\n');
    if (mid < 0) {
        pr_out_str(&out, "GET_MUTEX_OK=0\n");
        pr_out_str(&out, "LOCK_NOTE=NO_MUTEX_ID_GET_DRV_LOCK_STATE_UNRESOLVED\n");
        pr_out_str(&out, "PROBE_RESULT=STOP_GET_MUTEX_FAILED\n");
        pr_out_flush(&out);
        return PR_EXIT_GET_MUTEX;
    }
    pr_out_str(&out, "GET_MUTEX_OK=1\n");

    /* ---- try: from here on EVERY path reaches the single unlock below --- */
    if (!pf_ok)
        skip = "PF_UNREADABLE";
    else if (pf != (uint8_t)PR_DRV_EXPECTED_PF)
        skip = "PF_NOT_E";
    else if (!fs_ok)
        skip = "FS_TYPE_UNREADABLE";
    else if (!ctx_ok)
        skip = "CTX_UNREADABLE";
    else if (ctx == 0)
        skip = "CTX_NULL";
    else if (!sp_ok)
        skip = "STATE_PTR_UNREADABLE";
    else if (state_ptr == 0)
        skip = "STATE_PTR_NULL";
    else if (!sw_ok)
        skip = "STATE_WORD_UNREADABLE";
    else if ((state_word & PR_DRV_STATE_BUSY_MASK) != 0u)
        skip = "STATE_BUSY_0x140";
    else if (fs == PR_FS_TYPE_TNTFS)
        skip = "FS_TYPE_0x10_TNTFS";
    else if (!cache_rd)
        skip = "FIND_CACHE_UNREADABLE";
    else if (!cache_wr)
        skip = "FIND_CACHE_NOT_WRITABLE";

    if (skip != 0) {
        pr_out_str(&out, "ENUM_ALLOWED=0 ENUM_SKIP_REASON=");
        pr_out_str(&out, skip);
        pr_out_ch(&out, '\n');
    } else {
        pr_out_str(&out, "ENUM_ALLOWED=1\n");
        for (i = 0; i < (uint32_t)(sizeof(pr_patterns) / sizeof(pr_patterns[0])); i++) {
            pr_run_find(&out, &maps, &ops, drv, find_info, cache_addr,
                        pr_patterns[i].label, pr_patterns[i].pattern);
        }
    }

    /* ---- finally: unlock_dev(id) exactly once, whatever the reads did --- */
    unlock_rc = ops.unlock_dev(mid);
    pr_out_str(&out, "UNLOCK_CALLED=1 UNLOCK_RC=");
    pr_out_hex32(&out, (uint32_t)unlock_rc);
    pr_out_str(&out, " UNLOCK_RC_S=");
    pr_out_i32(&out, (int32_t)unlock_rc);
    pr_out_str(&out, " UNLOCK_OK=");
    pr_out_u32(&out, unlock_rc == 0 ? 1u : 0u);
    pr_out_ch(&out, '\n');
    if (unlock_rc != 0) {
        pr_out_str(&out, "PROBE_RESULT=UNLOCK_FAILED\n");
        pr_out_flush(&out);
        return PR_EXIT_UNLOCK;
    }
    pr_out_str(&out, "PROBE_RESULT=COMPLETE ENUM=");
    pr_out_str(&out, skip != 0 ? "SKIPPED" : "EXECUTED");
    pr_out_ch(&out, '\n');
    pr_out_flush(&out);
    return out.err ? PR_EXIT_STDOUT : PR_EXIT_COMPLETE;
}

/* --------------------------------------------------------------- entries --- */

#if defined(A7R3_PROBE_ELF)
__asm__(
    ".section .text._start,\"ax\",%progbits\n"
    ".global _start\n"
    ".type _start,%function\n"
    "_start:\n"
    "  mov r0, sp\n"
    "  bl a7r3_probe_entry\n");
void a7r3_probe_entry(long *sp);
void a7r3_probe_entry(long *sp)
{
    int rc;
    (void)sp;
    rc = a7r3_probe_core();
    (void)probe_sys(PR_SYS_EXIT, rc, 0, 0); /* only exit site in this file */
    for (;;) {
    }
}
#elif defined(A7R3_PROBE_DSO)
/* In-process mode: run once when the DSO is loaded.  NEVER exit the host. */
__attribute__((constructor)) static void a7r3_probe_ctor(void)
{
    (void)a7r3_probe_core();
}
#endif
