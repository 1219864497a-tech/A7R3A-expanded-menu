/* A7R3A auto-loader: OFFLINE device-port prototype (real logic, host-tested
 * against fake Fsys/syscalls only; NEVER RUN ON A CAMERA).
 *
 * Safety invariants enforced here, in addition to persist_policy.c:
 *   - the FAT fs_type whitelist is a single compile-time constant, default
 *     sentinel => a7r3p_a7r3a_init() returns 0 before any Fsys/syscall at all;
 *   - every file operation re-acquires the drive through Fsys with the exact
 *     get_drv -> get_mutex -> unlock_dev pairing and re-validates the driver
 *     object (readable via a fresh /proc/self/maps snapshot, /dev/mmc* name,
 *     confirmed FAT byte, state pointer/word, non-NULL ctx);
 *   - only the eight flat protocol names are accepted, and only STATE.BIN can
 *     ever be opened for writing; SD writes are exactly 96 bytes, looped to
 *     completion, fsynced, closed, then re-opened and compared byte-for-byte;
 *   - the only file system open() calls with write intent are the raw syscalls
 *     on the verified-tmpfs staging path "/tmp_bt/a7r3_persist_addon.so";
 *   - FL4 is loaded from the caller's already verified RAM buffer through raw
 *     ARM EABI init_module (128), then verified in /proc/modules (whole file)
 *     and by the ABI/STAT write() probe.  No rmmod, no dlclose, no mount.
 *
 * Compile-time switches:
 *   A7R3P_CONFIRMED_FAT_FS_TYPE  positive FAT value; default 0x03 from the
 *                                real A7R3A A-drive read-only probe.
 *   A7R3P_PORT_HOST_TEST         ONLY for the offline host harness; redirects
 *                                raw syscalls / dlopen to its fake kernel.
 */
#include "a7r3a_port.h"
#include "sha256.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef A7R3P_PORT_HOST_TEST
/* Provided by persist/port/a7r3a_port_hostsim.c (never linked on device). */
extern intptr_t a7r3p_port_test_syscall(long nr, intptr_t a1, intptr_t a2,
                                        intptr_t a3, intptr_t a4, intptr_t a5);
extern void *a7r3p_port_test_dlopen(uintptr_t base, uintptr_t offset,
                                    const char *path, int flags);
extern int a7r3p_port_test_init(struct a7r3p_a7r3a_dev *dev);
#endif

/* ---------------------------------------------------------------- basics -- */

static int a7r3p_streq(const char *a, const char *b)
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

static int a7r3p_memeq(const uint8_t *a, const uint8_t *b, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

static void a7r3p_bzero(void *p, uint32_t n)
{
    uint8_t *b = (uint8_t *)p;
    uint32_t i;
    for (i = 0; i < n; i++)
        b[i] = 0;
}

/* Little-endian loads from possibly unaligned driver memory. */
static uint32_t a7r3p_ld32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Pointer-sized load: 4 bytes on ARM EABI, sizeof(uintptr_t) on the host. */
static uintptr_t a7r3p_ldptr(const uint8_t *p)
{
    uintptr_t v = 0;
    uint32_t i;
    for (i = 0; i < (uint32_t)sizeof(uintptr_t); i++)
        v |= ((uintptr_t)p[i]) << (8u * i);
    return v;
}

/* ------------------------------------------------------------- raw syscalls */

static intptr_t a7r3p_sys5(long nr, intptr_t a1, intptr_t a2, intptr_t a3,
                           intptr_t a4, intptr_t a5)
{
#ifdef A7R3P_PORT_HOST_TEST
    return a7r3p_port_test_syscall(nr, a1, a2, a3, a4, a5);
#else
    register intptr_t r7 __asm__("r7") = (intptr_t)nr;
    register intptr_t r0 __asm__("r0") = a1;
    register intptr_t r1 __asm__("r1") = a2;
    register intptr_t r2 __asm__("r2") = a3;
    register intptr_t r3 __asm__("r3") = a4;
    register intptr_t r4 __asm__("r4") = a5;
    __asm__ volatile("svc #0"
                     : "+r"(r0)
                     : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4)
                     : "memory");
    return r0;
#endif
}

/* ------------------------------------------------------ /proc line reader -- */

/* Calls cb(arg, line) for each text line (newline stripped, NUL terminated).
 * Any line longer than A7R3P_A7R3A_LINE_MAX-1, any NUL byte, any I/O error,
 * or any cb() returning nonzero aborts the whole read and returns -1.  The
 * complete file is consumed; total bytes above max_bytes is an error. */
static int a7r3p_read_text(const char *path, uint32_t max_bytes,
                           int (*cb)(void *, char *), void *arg)
{
    char line[A7R3P_A7R3A_LINE_MAX];
    char chunk[384];
    uint32_t line_len = 0;
    uint32_t total = 0;
    int overflow = 0;
    intptr_t fd, rc;
    int ret = -1;
    uint32_t i;

    fd = a7r3p_sys5(A7R3P_A7R3A_SYS_OPEN, (intptr_t)(uintptr_t)path, 0, 0, 0, 0);
    if (fd < 0)
        return -1;

    for (;;) {
        rc = a7r3p_sys5(A7R3P_A7R3A_SYS_READ, fd,
                        (intptr_t)(uintptr_t)chunk,
                        (intptr_t)sizeof(chunk), 0, 0);
        if (rc == -(intptr_t)A7R3P_A7R3A_EINTR)
            continue;
        if (rc < 0)
            goto out;
        if (rc == 0)
            break;
        if ((uint64_t)rc > (uint64_t)sizeof(chunk))
            goto out;
        if ((uint64_t)total + (uint64_t)rc > (uint64_t)max_bytes)
            goto out;
        total += (uint32_t)rc;
        for (i = 0; i < (uint32_t)rc; i++) {
            unsigned char c = (unsigned char)chunk[i];
            if (c == 0)
                goto out;
            if (c == '\n') {
                if (overflow)
                    goto out;
                line[line_len] = 0;
                if (cb(arg, line) != 0)
                    goto out;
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
        goto out;
    if (line_len != 0) {
        line[line_len] = 0;
        if (cb(arg, line) != 0)
            goto out;
    }
    ret = 0;

out:
    (void)a7r3p_sys5(A7R3P_A7R3A_SYS_CLOSE, fd, 0, 0, 0, 0);
    return ret;
}

/* ------------------------------------------------------------- uptime ------ */

struct a7r3p_uptime_ctx {
    uint32_t cs;
};

static int a7r3p_uptime_line(void *arg, char *line)
{
    struct a7r3p_uptime_ctx *c = (struct a7r3p_uptime_ctx *)arg;
    uint32_t sec = 0, frac = 0, digits = 0;
    const char *p = line;

    if (!c || !p)
        return 0;
    while (*p >= '0' && *p <= '9') {
        if (sec < 100000000u)
            sec = sec * 10u + (uint32_t)(*p - '0');
        p++;
    }
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9' && digits < 2u) {
            frac = frac * 10u + (uint32_t)(*p - '0');
            digits++;
            p++;
        }
    }
    while (digits < 2u) {
        frac *= 10u;
        digits++;
    }
    c->cs = sec * 100u + frac;
    return 0;
}

uint32_t a7r3p_a7r3a_uptime_cs(void)
{
    struct a7r3p_uptime_ctx c;

    c.cs = 0;
    (void)a7r3p_read_text("/proc/uptime", 128u, a7r3p_uptime_line, &c);
    return c.cs;
}

/* --------------------------------------------------------------- maps ------ */

static int a7r3p_parse_hex(const char **pp, uintptr_t *out)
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
            return 0; /* more digits than uintptr_t can hold */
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

static int a7r3p_maps_line(void *arg, char *line)
{
    struct a7r3p_a7r3a_maps *m = (struct a7r3p_a7r3a_maps *)arg;
    const char *p = line;
    uintptr_t lo = 0, hi = 0;
    int readable;
    int writable = 0;
    int skipped;

    if (*p == 0)
        return 0;
    if (!a7r3p_parse_hex(&p, &lo))
        return -1;
    if (*p != '-')
        return -1;
    p++;
    if (!a7r3p_parse_hex(&p, &hi))
        return -1;
    if (hi <= lo)
        return -1;
    if (*p != ' ')
        return -1;
    p++;
    /* four permission characters followed by a space */
    if (p[0] == 0 || p[1] == 0 || p[2] == 0 || p[3] == 0 || p[4] != ' ')
        return -1;
    {
        char c0 = p[0], c1 = p[1], c2 = p[2], c3 = p[3];
        if (!(c0 == 'r' || c0 == '-'))
            return -1;
        if (!(c1 == 'w' || c1 == '-'))
            return -1;
        if (!(c2 == 'x' || c2 == '-'))
            return -1;
        if (!(c3 == 'p' || c3 == 's' || c3 == '-'))
            return -1;
        readable = (c0 == 'r');
        writable = (c1 == 'w');
    }
    p += 4;

    if (readable) {
        if (m->range_count >= A7R3P_A7R3A_MAPS_MAX_RANGES)
            return -1;
        m->ranges[m->range_count].lo = lo;
        m->ranges[m->range_count].hi = hi;
        m->ranges[m->range_count].writable = (uint32_t)(writable ? 1 : 0);
        m->range_count++;
    }

    /* offset, dev, inode */
    for (skipped = 0; skipped < 3; skipped++) {
        while (*p == ' ')
            p++;
        if (*p == 0)
            return -1;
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
        if (a7r3p_streq(base, "libInfraFsys.so")) {
            if (m->fsys_base == 0 || lo < m->fsys_base)
                m->fsys_base = lo;
        } else if (a7r3p_streq(base, "libdl-2.11.2.so")) {
            if (m->libdl_base == 0 || lo < m->libdl_base)
                m->libdl_base = lo;
        } else if (a7r3p_streq(base, "viewUnified2.so")) {
            /* Lowest mapping of the firmware UI library = its load base.
             * Only parsed here; nothing is dereferenced until the EXEC wait
             * has verified the relocated vtable slots. */
            if (m->vu2_base == 0 || lo < m->vu2_base)
                m->vu2_base = lo;
        }
    }
    return 0;
}

int a7r3p_a7r3a_maps_load(struct a7r3p_a7r3a_maps *maps)
{
    if (!maps)
        return 0;
    a7r3p_bzero(maps, (uint32_t)sizeof(*maps));
    if (a7r3p_read_text("/proc/self/maps", A7R3P_A7R3A_MAPS_MAX_BYTES,
                        a7r3p_maps_line, maps) != 0) {
        a7r3p_bzero(maps, (uint32_t)sizeof(*maps));
        return 0;
    }
    return 1;
}

int a7r3p_a7r3a_maps_readable(const struct a7r3p_a7r3a_maps *maps,
                              const void *p, uint32_t len)
{
    uintptr_t a, b;
    uint32_t i;

    if (!maps || !p || len == 0)
        return 0;
    a = (uintptr_t)p;
    if (a < 0x8000u)
        return 0;
    b = a + (uintptr_t)len;
    if (b < a)
        return 0;
    for (i = 0; i < maps->range_count; i++) {
        if (a >= maps->ranges[i].lo && b <= maps->ranges[i].hi)
            return 1;
    }
    return 0;
}

int a7r3p_a7r3a_maps_writable(const struct a7r3p_a7r3a_maps *maps,
                              const void *p, uint32_t len)
{
    uintptr_t a, b;
    uint32_t i;

    if (!maps || !p || len == 0)
        return 0;
    a = (uintptr_t)p;
    if (a < 0x8000u)
        return 0;
    b = a + (uintptr_t)len;
    if (b < a)
        return 0;
    for (i = 0; i < maps->range_count; i++) {
        if (maps->ranges[i].writable &&
            a >= maps->ranges[i].lo && b <= maps->ranges[i].hi)
            return 1;
    }
    return 0;
}

/* Copy a NUL-terminated C string out of a mapped object, one byte at a time,
 * refusing any byte outside a readable mapping.  Returns 1 on success. */
static int a7r3p_read_cstr(const struct a7r3p_a7r3a_maps *maps, uintptr_t src,
                           char *dst, uint32_t cap, uint32_t *out_len)
{
    uint32_t n = 0;

    if (!maps || !dst || !out_len || cap == 0)
        return 0;
    for (;;) {
        char c;
        if (n >= cap)
            return 0;
        if (src + n < src)
            return 0;
        if (!a7r3p_a7r3a_maps_readable(maps, (const void *)(src + n), 1))
            return 0;
        c = *(const char *)(src + n);
        dst[n] = c;
        n++;
        if (c == 0) {
            *out_len = n - 1u;
            return 1;
        }
    }
}

static int a7r3p_fn_addr(const struct a7r3p_a7r3a_maps *maps,
                         uintptr_t base, unsigned long off, uintptr_t *out)
{
    uintptr_t a;
    uintptr_t insn;

    if (!maps || !out || base == 0)
        return 0;
    if (base > (uintptr_t)(~(uintptr_t)0) - (uintptr_t)off)
        return 0;
    a = base + (uintptr_t)off;
    /* All Fsys/dlopen offsets include the Thumb bit (+1); validate the code
     * address without it as readable in the same maps snapshot. */
    if ((a & (uintptr_t)1u) == 0u)
        return 0;
    insn = a & ~(uintptr_t)1u;
    if (insn == 0 || !a7r3p_a7r3a_maps_readable(maps, (const void *)insn, 2))
        return 0;
    *out = a;
    return 1;
}

/* ----------------------------------------------------------- pure gates ---- */

int a7r3p_a7r3a_fat_confirmed(void)
{
    if (A7R3P_CONFIRMED_FAT_FS_TYPE > 0xFFu)
        return 0;
    if (A7R3P_CONFIRMED_FAT_FS_TYPE == A7R3P_FS_TYPE_TNTFS)
        return 0;
    return 1;
}

static int a7r3p_prefix(const char *s, const char *prefix)
{
    if (!s || !prefix)
        return 0;
    while (*prefix) {
        if (*s++ != *prefix++)
            return 0;
    }
    return 1;
}

int a7r3p_a7r3a_name_allowed(const char *name)
{
    static const char *const names[] = {
        "DISABLE", "STATE.BIN", "SLOT_A.MF", "SLOT_B.MF",
        "PLUGIN_A.SO", "PLUGIN_B.SO", "FL4_A.KO", "FL4_B.KO"
    };
    unsigned i;
    if (!name)
        return 0;
    for (i = 0; i < (unsigned)(sizeof(names) / sizeof(names[0])); i++) {
        if (a7r3p_streq(name, names[i]))
            return 1;
    }
    return 0;
}

int a7r3p_a7r3a_drive_allowed(const char *name, uint32_t name_len,
                              uint32_t fs_type)
{
    if (!a7r3p_a7r3a_fat_confirmed())
        return 0;
    if (fs_type > 0xFFu || fs_type == A7R3P_FS_TYPE_TNTFS)
        return 0;
    if (fs_type != A7R3P_CONFIRMED_FAT_FS_TYPE)
        return 0;
    /* Name-only helper lives in persist_format.c and has no compile-time port
     * configuration; the positive fs_type comparison above is this port's
     * single source of truth (persist_format.c's A7R3P_FS_TYPE_CONFIRMED_FAT
     * may still be at its sentinel default). */
    return a7r3p_device_name_allowed(name, name_len);
}

/* --------------------------------------------------- Fsys acquire/release -- */

struct a7r3p_a7r3a_hold {
    void *drv;
    int mutex_id;   /* -1 = no id / already unlocked */
};

/* Returns 0 only if the drive was actually unlocked successfully.  A nonzero
 * unlock_dev() return (or a missing unlock pointer) is treated as failure and
 * poisons the port: no further Fsys call may happen after an unlock that may
 * not have released the device mutex.
 *
 * Fsys_Context: matching the verified A7R3A config.c/lut.c calling pattern,
 * the context is set once after validation and is NOT restored here.  There is
 * no Fsys_Context getter and no evidence of what "previous" context to restore;
 * the earlier restore-to-NULL idea was unverified and has been removed. */
static int a7r3p_port_release(struct a7r3p_a7r3a_dev *dev,
                              struct a7r3p_a7r3a_hold *h)
{
    int ok = 1;

    if (h->mutex_id >= 0) {
        int id = h->mutex_id;
        h->mutex_id = -1;
        if (!dev->fsys.unlock_dev || dev->fsys.unlock_dev(id) != 0) {
            dev->lock_poisoned = 1;
            ok = 0;
        }
    }
    h->drv = 0;
    return ok ? 0 : -1;
}

/* Reset the raw acquire failure snapshot (plain stores only, no Fsys call).
 * Called at the start of select_drive and of every acquire. */
static void a7r3p_acquire_snapshot_reset(struct a7r3p_a7r3a_dev *dev)
{
    dev->acquire_fail_step = A7R3P_ACQ_FAIL_NONE;
    dev->acquire_get_drv_rc = 0;
    dev->acquire_drv_ptr = 0;
    dev->acquire_mutex_id = -1;
    dev->acquire_fs_type = 0;
    dev->acquire_pf = 0;
    dev->acquire_name_len = 0;
    dev->acquire_state_word = 0;
    dev->acquire_ctx_ptr = 0;
    dev->acquire_letter = 0;
}

/* Acquire `letter`: get_drv -> readable/get_mutex -> per-field validation ->
 * set_ctx.  Every exit after get_mutex() succeeds unlocks exactly once (via
 * a7r3p_port_release).  If get_mutex() itself fails, or the drv/name cannot
 * be read so get_mutex cannot be called safely, there is no id to unlock:
 * mark dev->lock_poisoned and never touch Fsys again in this attempt.
 *
 * DIAGNOSTIC SNAPSHOT (behaviour-neutral, no extra Fsys calls): every check
 * records the observed raw values as it goes and, on failure, the exact
 * A7R3P_ACQ_FAIL_* step in dev->acquire_fail_step.  Values not yet observed
 * when the failure happened stay at their reset value (0 / mutex_id -1).
 * On success acquire_fail_step stays A7R3P_ACQ_FAIL_NONE and the observed
 * values remain available.  a7r3p_a7r3a_try_init_once() copies the snapshot
 * into its init_diag. */
static int a7r3p_port_acquire(struct a7r3p_a7r3a_dev *dev, char letter,
                              struct a7r3p_a7r3a_hold *h, char *out_name,
                              uint32_t *out_name_len, uint32_t *out_fs,
                              char *out_pf)
{
    char root[4];
    char name[80];
    uint32_t namelen = 0;
    void *drv = 0;
    int mid, rc;
    uint32_t fs;
    uintptr_t state_ptr, ctxp;
    char pf;

    h->drv = 0;
    h->mutex_id = -1;
    if (!dev)
        return -1;
    a7r3p_acquire_snapshot_reset(dev);
    dev->acquire_letter = (uint32_t)(uint8_t)letter;
    if (!out_name || !out_name_len || !out_fs || !out_pf) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_PRECOND;
        return -1;
    }
    if (letter < 'A' || letter > 'Z') {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_PRECOND;
        return -1;
    }
    if (!dev->fsys.get_drv || !dev->fsys.get_mutex ||
        !dev->fsys.unlock_dev || !dev->fsys.set_ctx) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_PRECOND;
        return -1;
    }
    if (!a7r3p_a7r3a_maps_load(&dev->maps)) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_MAPS;
        return -1;
    }

    root[0] = letter;
    root[1] = ':';
    root[2] = '\\';
    root[3] = 0;
    rc = dev->fsys.get_drv(root, &drv);
    dev->acquire_get_drv_rc = (int32_t)rc;
    dev->acquire_drv_ptr = (uint32_t)(uintptr_t)drv;
    if (rc != 0 || !drv) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_GET_DRV;
        return -1; /* no lock is assumed when get_drv fails */
    }

    /* A successful get_drv holds the device mutex.  From here on we must
     * either obtain a mutex id to unlock or poison the whole port. */
    h->drv = drv;
    if (!a7r3p_a7r3a_maps_readable(&dev->maps, drv,
                                   A7R3P_DRV_MIN_READABLE)) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_DRV_READABLE;
        dev->lock_poisoned = 1;
        return -1;
    }
    if (!a7r3p_read_cstr(&dev->maps,
                         (uintptr_t)drv + (uintptr_t)A7R3P_DRV_OFF_NAME,
                         name, (uint32_t)sizeof(name), &namelen)) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_NAME_READ;
        dev->lock_poisoned = 1;
        return -1;
    }
    dev->acquire_name_len = namelen;

    /* The existing real-device code passes &drv[0x954] to get_mutex, with
     * the string still in driver memory.  Do the same. */
    mid = dev->fsys.get_mutex((const char *)drv + A7R3P_DRV_OFF_NAME);
    dev->acquire_mutex_id = (int32_t)mid;
    if (mid < 0) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_GET_MUTEX;
        dev->lock_poisoned = 1; /* unresolved locked state; no id to unlock */
        return -1;
    }
    h->mutex_id = mid;

    /* ---- from here on, every failure goes through release (one unlock) --- */
    if (namelen < 9u || namelen >= (uint32_t)sizeof(name) - 1u ||
        namelen >= 64u) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_NAMELEN;
        goto fail;
    }
    if (!a7r3p_a7r3a_maps_readable(&dev->maps,
                                   (const uint8_t *)drv + A7R3P_DRV_OFF_FS_TYPE,
                                   1)) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_FS_TYPE_READ;
        goto fail;
    }
    fs = (uint32_t)*((const uint8_t *)drv + A7R3P_DRV_OFF_FS_TYPE);
    dev->acquire_fs_type = fs;
    if (!a7r3p_a7r3a_drive_allowed(name, namelen, fs)) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_DRIVE_ALLOWED;
        goto fail;
    }

    if (!a7r3p_a7r3a_maps_readable(
            &dev->maps, (const uint8_t *)drv + A7R3P_DRV_OFF_STATE_PTR,
            (uint32_t)sizeof(uintptr_t))) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_STATE_PTR_READ;
        goto fail;
    }
    state_ptr = a7r3p_ldptr((const uint8_t *)drv + A7R3P_DRV_OFF_STATE_PTR);
    if (state_ptr == 0 ||
        !a7r3p_a7r3a_maps_readable(&dev->maps, (const void *)state_ptr, 4)) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_STATE_PTR;
        goto fail;
    }
    {
        uint32_t sw = a7r3p_ld32((const uint8_t *)state_ptr);
        dev->acquire_state_word = sw;
        if ((sw & A7R3P_DRV_STATE_BUSY_MASK) != 0u) {
            dev->acquire_fail_step = A7R3P_ACQ_FAIL_STATE_BUSY;
            goto fail;
        }
    }

    if (!a7r3p_a7r3a_maps_readable(
            &dev->maps, (const uint8_t *)drv + A7R3P_DRV_OFF_CTX,
            (uint32_t)sizeof(uintptr_t))) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_CTX_PTR_READ;
        goto fail;
    }
    ctxp = a7r3p_ldptr((const uint8_t *)drv + A7R3P_DRV_OFF_CTX);
    dev->acquire_ctx_ptr = (uint32_t)ctxp;
    if (ctxp == 0 || !a7r3p_a7r3a_maps_readable(&dev->maps,
                                                (const void *)ctxp, 1)) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_CTX_PTR;
        goto fail;
    }

    /* R3-style PF letter: read drv+0x0a; if it is 'A'..'Z' use it, otherwise
     * fall back to the candidate drive letter.  The old hard "must be 'E'"
     * gate is removed: the SD may now be selected at another drive letter
     * whose PF may differ.  The effective PF is recorded in acquire_pf and
     * returned to the caller, which builds every path/pattern from it. */
    if (!a7r3p_a7r3a_maps_readable(&dev->maps,
                                   (const uint8_t *)drv + A7R3P_DRV_OFF_PF, 1)) {
        dev->acquire_fail_step = A7R3P_ACQ_FAIL_PF_READ;
        goto fail;
    }
    pf = *((const char *)drv + A7R3P_DRV_OFF_PF);
    if (pf < 'A' || pf > 'Z')
        pf = letter; /* R3 fallback: use the Fsys drive letter */
    dev->acquire_pf = (uint32_t)(uint8_t)pf;

    /* Match the verified A7R3A config.c/lut.c pattern: set_ctx(ctx) once after
     * validation and leave it set (no restore, no saved_ctx/NULL switch). */
    dev->fsys.set_ctx((void *)ctxp);

    {
        uint32_t i;
        for (i = 0; i <= namelen; i++)
            out_name[i] = name[i];
    }
    *out_name_len = namelen;
    *out_fs = fs;
    *out_pf = pf;
    return 0;

fail:
    (void)a7r3p_port_release(dev, h);
    return -1;
}

/* --------------------------------------------------------- init / select --- */

static uint32_t a7r3p_init_fail_detail;

int a7r3p_a7r3a_select_drive(struct a7r3p_a7r3a_dev *dev)
{
    uint32_t mask, idx;
    struct a7r3p_a7r3a_hold h;
    char name[80];
    uint32_t nl = 0, fs = 0, k;
    char pf = 0, letter = 0;

    if (!dev) {
        a7r3p_init_fail_detail = 6u;
        return 0;
    }
    dev->select_fail_step = A7R3P_SEL_FAIL_NONE;
    a7r3p_acquire_snapshot_reset(dev);
    if (dev->lock_poisoned) {
        dev->select_fail_step = A7R3P_SEL_FAIL_POISONED;
        a7r3p_init_fail_detail = 6u;
        return 0; /* poison is sticky: never touch Fsys again after it */
    }
    dev->selected = 0;
    dev->drive_index = -1;
    dev->drive_letter = 0;
    dev->pf_letter = 0;
    dev->dev_name_len = 0;
    dev->dev_name[0] = 0;
    dev->fs_type = 0;
    if (!a7r3p_a7r3a_fat_confirmed()) {
        dev->select_fail_step = A7R3P_SEL_FAIL_FAT;
        a7r3p_init_fail_detail = 7u;
        return 0;
    }
    if (!dev->fsys.get_drv || !dev->fsys.get_mutex ||
        !dev->fsys.unlock_dev || !dev->fsys.get_mount_drives ||
        !dev->fsys.set_ctx || !dev->fsys.fopen || !dev->fsys.fread ||
        !dev->fsys.fclose || !dev->fsys.prfile_fsfirst ||
        !dev->fsys.prfile_fsnext) {
        dev->select_fail_step = A7R3P_SEL_FAIL_OPS;
        a7r3p_init_fail_detail = 8u;
        return 0;
    }
    if (!a7r3p_a7r3a_maps_load(&dev->maps)) {
        dev->select_fail_step = A7R3P_SEL_FAIL_MAPS;
        a7r3p_init_fail_detail = 9u;
        return 0;
    }
    mask = dev->fsys.get_mount_drives();
    dev->scan_mask = mask;
    dev->scan_bit_count = 0u;
    /* Real-device evidence (2026-12-23c): after playback, A: can be
     * /dev/nflasha23 while the SD (/dev/mmc*) is at another letter.  Scan
     * every set bit 0..25 ascending (R3-style).  Each candidate gets the
     * full strict acquire validation; non-mmc / non-FAT candidates are
     * rejected, unlocked and the scan CONTINUES.  No file I/O is done here
     * or for any rejected candidate. */
    if (mask == 0u) {
        dev->select_fail_step = A7R3P_SEL_FAIL_NO_A;
        a7r3p_init_fail_detail = 10u;
        return 0;   /* no drive bits at all: never guess */
    }

    for (idx = 0u; idx <= 25u; idx++) {
        if ((mask & (1u << idx)) == 0u)
            continue;
        letter = (char)('A' + idx);
        dev->scan_bit_count++;
        if (a7r3p_port_acquire(dev, letter, &h, name, &nl, &fs, &pf) != 0) {
            if (dev->lock_poisoned) {
                /* Sticky poison (get_mutex<0 / unreadable lock state):
                 * never touch Fsys again -> stop the scan, detail 12. */
                dev->select_fail_step = A7R3P_SEL_FAIL_ACQUIRE;
                a7r3p_init_fail_detail = 12u;
                return 0;
            }
            continue; /* rejected candidate was unlocked; try next bit */
        }
        /* First candidate in ascending letter order passing the full strict
         * validation (name /dev/mmc*, fs_type 0x03, state not busy, ctx ok,
         * mutex unlocked once) is the SD.  Record its actual letter/PF. */
        dev->selected = 1;
        dev->drive_index = (int)idx;
        dev->drive_letter = letter;
        dev->pf_letter = pf;
        for (k = 0; k <= nl && k < (uint32_t)sizeof(dev->dev_name); k++)
            dev->dev_name[k] = name[k];
        dev->dev_name_len = nl;
        dev->fs_type = fs;
        if (a7r3p_port_release(dev, &h) != 0) {
            dev->acquire_fail_step = A7R3P_ACQ_FAIL_RELEASE;
            dev->select_fail_step = A7R3P_SEL_FAIL_RELEASE;
            a7r3p_init_fail_detail = 13u;
            dev->selected = 0;
            return 0;
        }
        return 1;
    }
    /* Every set-bit candidate failed (last rejection snapshot is in the
     * acquire_* fields); all were unlocked, nothing selected. */
    dev->select_fail_step = A7R3P_SEL_FAIL_ACQUIRE;
    a7r3p_init_fail_detail = 11u;
    return 0;
}

#if defined(A7R3P_PORT_HOST_TEST) && A7R3P_EARLY_GET_DRV_PROBE
/* LEGACY HOST-TEST-ONLY helper used by a7r3p_a7r3a_wait_init().
 * EXPERIMENTAL: try ONLY drive A's get_drv() without waiting for
 * get_mount_drives() to expose the A bit.  A successful get_drv holds Fsys's
 * device mutex, so this must go through a7r3p_port_acquire()/release (same
 * strict /dev/mmc* name, fs_type==3, PF=='E', set_ctx checks as select_drive
 * uses), never a bare get_drv() that would leak the lock.  No other drive is
 * ever requested. */
static int a7r3p_a7r3a_early_probe_a(struct a7r3p_a7r3a_dev *dev)
{
    struct a7r3p_a7r3a_hold h;
    char name[80];
    uint32_t nl = 0, fs = 0, k;
    char pf = 0;

    if (!dev || dev->lock_poisoned)
        return 0;
    if (!dev->fsys.get_drv || !dev->fsys.get_mutex ||
        !dev->fsys.unlock_dev || !dev->fsys.set_ctx ||
        !dev->fsys.fopen || !dev->fsys.fread || !dev->fsys.fclose ||
        !dev->fsys.prfile_fsfirst || !dev->fsys.prfile_fsnext)
        return 0;
    dev->selected = 0;
    dev->drive_index = -1;
    dev->drive_letter = 0;
    dev->pf_letter = 0;
    dev->dev_name_len = 0;
    dev->dev_name[0] = 0;
    dev->fs_type = 0;
    if (a7r3p_port_acquire(dev, A7R3P_A7R3A_SD_DRIVE_LETTER, &h, name, &nl,
                           &fs, &pf) != 0)
        return 0;
    dev->selected = 1;
    dev->drive_index = (int)A7R3P_A7R3A_SD_DRIVE_INDEX;
    dev->drive_letter = A7R3P_A7R3A_SD_DRIVE_LETTER;
    dev->pf_letter = pf;
    for (k = 0; k <= nl && k < (uint32_t)sizeof(dev->dev_name); k++)
        dev->dev_name[k] = name[k];
    dev->dev_name_len = nl;
    dev->fs_type = fs;
    if (a7r3p_port_release(dev, &h) != 0) {
        dev->selected = 0;
        return 0;
    }
    return 1;
}
#endif

int a7r3p_a7r3a_init(struct a7r3p_a7r3a_dev *dev)
{
    uintptr_t a;

    if (!dev) {
        a7r3p_init_fail_detail = 1u;
        return 0;
    }
    a7r3p_init_fail_detail = 0;
    a7r3p_bzero(dev, (uint32_t)sizeof(*dev));
    /* Compile-time FAT whitelist gate: fail closed before any syscall/maps. */
    if (!a7r3p_a7r3a_fat_confirmed()) {
        a7r3p_init_fail_detail = 2u;
        return 0;
    }
    if (!a7r3p_a7r3a_maps_load(&dev->maps)) {
        a7r3p_init_fail_detail = 3u;
        return 0;
    }

#ifdef A7R3P_PORT_HOST_TEST
    /* Host harness substitutes fake Fsys pointers for the real map-resolved
     * addresses (the fake 0x7c... mappings are not callable host functions). */
    return a7r3p_port_test_init(dev);
#endif

#define A7R3P_FSYS_FN(field, type, off)                                      \
    do {                                                                      \
        if (!a7r3p_fn_addr(&dev->maps, dev->maps.fsys_base, (off), &a)) {    \
            a7r3p_init_fail_detail = 4u;                                      \
            a7r3p_bzero(&dev->fsys, (uint32_t)sizeof(dev->fsys));            \
            return 0;                                                         \
        }                                                                     \
        dev->fsys.field = (type)a;                                            \
    } while (0)

    if (dev->maps.fsys_base == 0) {
        a7r3p_init_fail_detail = 5u;
        return 0;
    }
    A7R3P_FSYS_FN(get_drv, a7r3p_fsys_get_drv_fn, A7R3P_FSYS_OFF_GET_DRV);
    A7R3P_FSYS_FN(get_mutex, a7r3p_fsys_get_mutex_fn, A7R3P_FSYS_OFF_GET_MUTEX);
    A7R3P_FSYS_FN(unlock_dev, a7r3p_fsys_unlock_fn, A7R3P_FSYS_OFF_UNLOCK);
    A7R3P_FSYS_FN(get_mount_drives, a7r3p_fsys_mounts_fn,
                  A7R3P_FSYS_OFF_GET_MOUNTS);
    A7R3P_FSYS_FN(set_ctx, a7r3p_fsys_set_ctx_fn, A7R3P_FSYS_OFF_SET_CTX);
    A7R3P_FSYS_FN(fopen, a7r3p_pf2_fopen_fn, A7R3P_FSYS_OFF_FOPEN);
    A7R3P_FSYS_FN(fread, a7r3p_pf2_fread_fn, A7R3P_FSYS_OFF_FREAD);
    A7R3P_FSYS_FN(fclose, a7r3p_pf2_fclose_fn, A7R3P_FSYS_OFF_FCLOSE);
    A7R3P_FSYS_FN(fwrite, a7r3p_pf2_fwrite_fn, A7R3P_FSYS_OFF_FWRITE);
    A7R3P_FSYS_FN(fsync, a7r3p_pf2_fsync_fn, A7R3P_FSYS_OFF_FSYNC);
    A7R3P_FSYS_FN(prfile_fsfirst, a7r3p_prfile_fsfirst_fn,
                  A7R3P_FSYS_OFF_PRFILE_FSFIRST);
    A7R3P_FSYS_FN(prfile_fsnext, a7r3p_prfile_fsnext_fn,
                  A7R3P_FSYS_OFF_PRFILE_FSNEXT);
    A7R3P_FSYS_FN(fsys_mount, a7r3p_fsys_mount_fn, A7R3P_FSYS_OFF_MOUNT);
#undef A7R3P_FSYS_FN

    /* libdl may or may not be mapped yet; dlopen_plugin() retries lazily. */
    if (dev->maps.libdl_base != 0) {
        if (a7r3p_fn_addr(&dev->maps, dev->maps.libdl_base,
                          A7R3P_LIBDL_OFF_DLOPEN, &a))
            dev->dlopen_fn = (a7r3p_dlopen_fn)a;
        if (a7r3p_fn_addr(&dev->maps, dev->maps.libdl_base,
                          A7R3P_LIBDL_OFF_DERROR, &a))
            dev->dlerror_fn = (char *(*)(void))a;
    }

    return a7r3p_a7r3a_select_drive(dev);
}

/* ------------------------------------------------------------ file helpers -- */

/* Kept as named rodata (attribute used) so offline ELF string audits can see
 * the exact directory/module names the port is compiled with. */
static const char a7r3p_a7r3a_persist_prefix[] __attribute__((used)) =
    "A7R3EXT\\PERSIST\\";
static const char a7r3p_a7r3a_module_literal[] __attribute__((used)) =
    "a7r3_fl4";
static const char a7r3p_a7r3a_fl4_args_empty[] __attribute__((used)) = "";
static const char a7r3p_a7r3a_fault_literal[] __attribute__((used)) =
    "SDK_FAULT";
static const char a7r3p_a7r3a_smoke_prefix_literal[] __attribute__((used)) =
    "ARMED_RC=";
static const char a7r3p_a7r3a_fl4_step_literal[] __attribute__((used)) =
    "FL4_STEP=";
static const char a7r3p_a7r3a_fl4_rc_literal[] __attribute__((used)) =
    "FL4_RC=";
static const char a7r3p_a7r3a_fl4_aux_literal[] __attribute__((used)) =
    "FL4_AUX=";
static const char a7r3p_a7r3a_tmpfs_step_literal[] __attribute__((used)) =
    "TMPFS_STEP=";
static const char a7r3p_a7r3a_tmpfs_rc_literal[] __attribute__((used)) =
    "TMPFS_RC=";
static const char a7r3p_a7r3a_init_attempts_literal[] __attribute__((used)) =
    "INIT_ATTEMPTS=";
static const char a7r3p_a7r3a_init_rounds_literal[] __attribute__((used)) =
    "INIT_ROUNDS=";
static const char a7r3p_a7r3a_init_light_literal[] __attribute__((used)) =
    "INIT_LIGHT_CHECKS=";
static const char a7r3p_a7r3a_early_attempts_literal[] __attribute__((used)) =
    "EARLY_GET_DRV_ATTEMPTS=";
static const char a7r3p_a7r3a_early_ok_literal[] __attribute__((used)) =
    "EARLY_GET_DRV_OK=";
static const char a7r3p_a7r3a_early_cs_literal[] __attribute__((used)) =
    "EARLY_GET_DRV_CS=";
static const char a7r3p_a7r3a_init_start_literal[] __attribute__((used)) =
    "INIT_START_CS=";
static const char a7r3p_a7r3a_init_ready_literal[] __attribute__((used)) =
    "INIT_READY_CS=";
static const char a7r3p_a7r3a_init_ms_literal[] __attribute__((used)) =
    "INIT_MS=";
static const char a7r3p_a7r3a_total_ms_literal[] __attribute__((used)) =
    "TOTAL_MS=";
/* EXEC-trigger diagnostics (appended after the existing marker fields). */
static const char a7r3p_a7r3a_exec_state_literal[] __attribute__((used)) =
    "EXEC_STATE=";
static const char a7r3p_a7r3a_exec_rounds_literal[] __attribute__((used)) =
    "EXEC_ROUNDS=";
static const char a7r3p_a7r3a_exec_patch_cs_literal[] __attribute__((used)) =
    "EXEC_PATCH_CS=";
static const char a7r3p_a7r3a_exec_hit_cs_literal[] __attribute__((used)) =
    "EXEC_HIT_CS=";
static const char a7r3p_a7r3a_exec_hit_literal[] __attribute__((used)) =
    "EXEC_HIT=";
static const char a7r3p_a7r3a_exec_hit_count_literal[] __attribute__((used)) =
    "EXEC_HIT_COUNT=";
static const char a7r3p_a7r3a_exec_wait_ms_literal[] __attribute__((used)) =
    "EXEC_WAIT_MS=";
/* Active mount experiment diagnostics (appended after the EXEC block). */
static const char a7r3p_a7r3a_mount_attempted_literal[] __attribute__((used)) =
    "MOUNT_ATTEMPTED=";
static const char a7r3p_a7r3a_mount_before_literal[] __attribute__((used)) =
    "MOUNT_BEFORE=";
static const char a7r3p_a7r3a_mount_rc_literal[] __attribute__((used)) =
    "MOUNT_RC=";
static const char a7r3p_a7r3a_mount_letter_literal[] __attribute__((used)) =
    "MOUNT_LETTER=";
static const char a7r3p_a7r3a_mount_after_literal[] __attribute__((used)) =
    "MOUNT_AFTER=";
static const char a7r3p_a7r3a_mount_after_cs_literal[] __attribute__((used)) =
    "MOUNT_AFTER_CS=";
/* First-full-init-failure / light-mode path diagnostics (appended last). */
static const char a7r3p_a7r3a_first_fail_detail_literal[] __attribute__((used)) =
    "FIRST_FAIL_DETAIL=";
static const char a7r3p_a7r3a_first_light_mode_literal[] __attribute__((used)) =
    "FIRST_LIGHT_MODE=";
static const char a7r3p_a7r3a_light_mode1_rounds_literal[] __attribute__((used)) =
    "LIGHT_MODE1_ROUNDS=";
static const char a7r3p_a7r3a_light_mode2_rounds_literal[] __attribute__((used)) =
    "LIGHT_MODE2_ROUNDS=";
/* Acquire failure snapshot + post-EXEC grace diagnostics (appended last). */
static const char a7r3p_a7r3a_acq_fail_step_literal[] __attribute__((used)) =
    "ACQ_FAIL_STEP=";
static const char a7r3p_a7r3a_sel_fail_step_literal[] __attribute__((used)) =
    "SEL_FAIL_STEP=";
static const char a7r3p_a7r3a_acq_get_drv_rc_literal[] __attribute__((used)) =
    "ACQ_GET_DRV_RC=";
static const char a7r3p_a7r3a_acq_drv_ptr_literal[] __attribute__((used)) =
    "ACQ_DRV_PTR=";
static const char a7r3p_a7r3a_acq_mutex_id_literal[] __attribute__((used)) =
    "ACQ_MUTEX_ID=";
static const char a7r3p_a7r3a_acq_fs_type_literal[] __attribute__((used)) =
    "ACQ_FS_TYPE=";
static const char a7r3p_a7r3a_acq_pf_literal[] __attribute__((used)) =
    "ACQ_PF=";
static const char a7r3p_a7r3a_acq_name_len_literal[] __attribute__((used)) =
    "ACQ_NAME_LEN=";
static const char a7r3p_a7r3a_acq_state_word_literal[] __attribute__((used)) =
    "ACQ_STATE_WORD=";
static const char a7r3p_a7r3a_acq_ctx_ptr_literal[] __attribute__((used)) =
    "ACQ_CTX_PTR=";
static const char a7r3p_a7r3a_acq_lock_poisoned_literal[] __attribute__((used)) =
    "ACQ_LOCK_POISONED=";
static const char a7r3p_a7r3a_post_exec_delay_ms_literal[] __attribute__((used)) =
    "POST_EXEC_DELAY_MS=";
static const char a7r3p_a7r3a_post_exec_delay_rc_literal[] __attribute__((used)) =
    "POST_EXEC_DELAY_RC=";
/* Drive-letter scan diagnostics (appended last). */
static const char a7r3p_a7r3a_acq_letter_literal[] __attribute__((used)) =
    "ACQ_LETTER=";
static const char a7r3p_a7r3a_selected_letter_literal[] __attribute__((used)) =
    "SELECTED_LETTER=";
static const char a7r3p_a7r3a_selected_pf_literal[] __attribute__((used)) =
    "SELECTED_PF=";
static const char a7r3p_a7r3a_scan_bit_count_literal[] __attribute__((used)) =
    "SCAN_BIT_COUNT=";
static const char a7r3p_a7r3a_scan_mask_literal[] __attribute__((used)) =
    "SCAN_MASK=";

/* "E:\A7R3EXT\PERSIST\<name>" for drive A: X is the observed PF letter ('E'),
 * not the Fsys drive letter 'A'. */
static int a7r3p_build_path(char pf, const char *name, char *out,
                            uint32_t cap)
{
    const char *dir = a7r3p_a7r3a_persist_prefix;
    uint32_t k = 0;
    uint32_t i;

    if (!out || !name || pf < 'A' || pf > 'Z')
        return 0;
    if (cap < 32u)
        return 0;
    out[k++] = pf;
    out[k++] = ':';
    out[k++] = '\\';
    for (i = 0; dir[i] != 0; i++) {
        if (k + 1u >= cap)
            return 0;
        out[k++] = dir[i];
    }
    for (i = 0; name[i] != 0; i++) {
        if (k + 1u >= cap)
            return 0;
        out[k++] = name[i];
    }
    out[k] = 0;
    return k > 0;
}

int a7r3p_a7r3a_drive_is_allowed(void *ctx)
{
    struct a7r3p_a7r3a_dev *dev = (struct a7r3p_a7r3a_dev *)ctx;

    if (!dev || !dev->selected || dev->lock_poisoned)
        return 0;
    if (!a7r3p_a7r3a_fat_confirmed())
        return 0;
    if (dev->dev_name_len == 0 ||
        dev->dev_name_len >= (uint32_t)sizeof(dev->dev_name))
        return 0;
    return a7r3p_a7r3a_drive_allowed(dev->dev_name, dev->dev_name_len,
                                     dev->fs_type);
}

int a7r3p_a7r3a_sd_available(void *ctx)
{
    struct a7r3p_a7r3a_dev *dev = (struct a7r3p_a7r3a_dev *)ctx;
    if (!dev || !dev->selected || dev->lock_poisoned)
        return 0;
    return 1;
}

/* "E:\A7R3EXT\PERSIST\*" for PRFILE2 FindFirst (A-drive PF letter is 'E'). */
static int a7r3p_build_dir_pattern(char pf, char *out, uint32_t cap)
{
    const char *dir = a7r3p_a7r3a_persist_prefix;
    uint32_t k = 0;
    uint32_t i;

    if (!out || pf < 'A' || pf > 'Z' || cap < 40u)
        return 0;
    out[k++] = pf;
    out[k++] = ':';
    out[k++] = '\\';
    for (i = 0; dir[i] != 0; i++) {
        if (k + 2u >= cap)
            return 0;
        out[k++] = dir[i];
    }
    out[k++] = '*';
    out[k] = 0;
    return 1;
}

static int a7r3p_ascii_lower(int c)
{
    if (c >= 'A' && c <= 'Z')
        return c + ('a' - 'A');
    return c;
}

static int a7r3p_name_ieq(const char *a, const char *b)
{
    if (!a || !b)
        return 0;
    while (*a && *b) {
        if (a7r3p_ascii_lower((unsigned char)*a) !=
            a7r3p_ascii_lower((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

/* Existence via PRFILE2 FindFirst/FindNext on A:\A7R3EXT\PERSIST\*.
 *
 * Return conventions used here (NOT yet confirmed by a read-only A7R3A probe;
 * supported by real A7R3A SFX log rc=2 and external ILCE-6400 Fsys research):
 *   0 = entry returned, 2 = no more files / no match, anything else = error.
 * The directory listing is the ONLY missing-vs-present oracle:
 *   - fsfirst/fsnext error, an unreadable entry pointer, or an over-limit
 *     walk => return -1 (uncertain; callers must NOT treat as absent);
 *   - a complete walk (or an empty/no-match first call, code 2) without the
 *     wanted name => *present=0;
 *   - a listed name => *present=1 (caller must then open/read it or fail).
 * The one-entry PrFILE cache at drv+0x254 is invalidated first, exactly like
 * a7r3_lut.c/a7r3_shutter_sfx.c, and that byte must be writable per maps. */
static int a7r3p_dir_has(struct a7r3p_a7r3a_dev *dev,
                         struct a7r3p_a7r3a_hold *h, const char *want,
                         int *present)
{
    uint8_t find_info[A7R3P_A7R3A_DIR_FIND_INFO_SIZE]
        __attribute__((aligned(16)));
    char pattern[64];
    char fname[256];
    uint32_t fnlen = 0;
    uint32_t entries = 0;
    void *drv;
    int rc;

    if (!dev || !h || !want || !present)
        return -1;
    drv = h->drv;
    if (!drv || !dev->fsys.prfile_fsfirst || !dev->fsys.prfile_fsnext)
        return -1;
    /* Chosen SD drive may be any A..Z letter (scan) and its PF is the
     * R3-style effective letter; require a still-valid selected /dev/mmc*
     * FAT drive and a valid A..Z PF before any directory/file operation. */
    if (!a7r3p_a7r3a_drive_is_allowed(dev))
        return -1;
    if (dev->drive_letter < 'A' || dev->drive_letter > 'Z' ||
        dev->pf_letter < 'A' || dev->pf_letter > 'Z')
        return -1;
    if (!a7r3p_build_dir_pattern(dev->pf_letter, pattern,
                                 (uint32_t)sizeof(pattern)))
        return -1;
    if (!a7r3p_a7r3a_maps_writable(&dev->maps,
                                   (const uint8_t *)drv + 0x254, 1))
        return -1; /* cannot invalidate FindFirst cache => uncertain */
#ifndef A7R3P_PORT_HOST_TEST
    *((volatile uint8_t *)drv + 0x254) = 0;
#else
    /* Host fake stores native 8-byte pointers at drv+0x250, so byte 0x254
     * overlaps the context pointer there; the fake FindFirst does not keep a
     * stale cache.  Device builds always perform the invalidation above. */
#endif

    a7r3p_bzero(find_info, (uint32_t)sizeof(find_info));
    rc = dev->fsys.prfile_fsfirst(drv, pattern, 0x80u, find_info);
    for (;;) {
        if (rc == 0) {
            uintptr_t fp = a7r3p_ldptr(find_info);
            if (fp == 0 ||
                !a7r3p_read_cstr(&dev->maps, fp, fname,
                                 (uint32_t)sizeof(fname), &fnlen)) {
                return -1; /* unreadable/garbled listing => uncertain */
            }
            if (a7r3p_name_ieq(fname, want)) {
                *present = 1;
                return 0;
            }
            entries++;
            if (entries > A7R3P_A7R3A_DIR_MAX_ENTRIES)
                return -1;
            rc = dev->fsys.prfile_fsnext(drv, find_info);
        } else if (rc == (int)A7R3P_A7R3A_DIR_END_CODE) {
            *present = 0;
            return 0;
        } else {
            return -1; /* unknown nonzero code: I/O/protocol error */
        }
    }
}

int a7r3p_a7r3a_path_exists(void *ctx, const char *name)
{
    struct a7r3p_a7r3a_dev *dev = (struct a7r3p_a7r3a_dev *)ctx;
    struct a7r3p_a7r3a_hold h;
    char devname[80], pf = 0;
    uint32_t nl = 0, fs = 0;
    int present = 0;
    int rc = -1;

    if (!dev || !name || !a7r3p_a7r3a_name_allowed(name))
        return -1;
    if (!dev->selected || dev->lock_poisoned)
        return -1;
    if (!dev->fsys.prfile_fsfirst || !dev->fsys.prfile_fsnext)
        return -1;
    if (a7r3p_port_acquire(dev, dev->drive_letter, &h, devname, &nl, &fs,
                           &pf) != 0)
        return -1;
    if (a7r3p_dir_has(dev, &h, name, &present) == 0)
        rc = present ? 1 : 0;
    /* Listing presence alone is the marker (content is irrelevant, including
     * a 0-byte DISABLE).  Uncertain listing => negative, never "absent". */
    if (a7r3p_port_release(dev, &h) != 0)
        return -1;
    return rc;
}

int a7r3p_a7r3a_read_file(void *ctx, const char *name, uint8_t *buf,
                          uint32_t cap, uint32_t *out_len)
{
    struct a7r3p_a7r3a_dev *dev = (struct a7r3p_a7r3a_dev *)ctx;
    struct a7r3p_a7r3a_hold h;
    char devname[80], pf = 0, path[64];
    uint32_t nl = 0, fs = 0, got = 0;
    void *fp = 0;
    int present = 0;
    int rc = A7R3P_FILE_ERROR;

    if (!out_len)
        return A7R3P_FILE_ERROR;
    *out_len = 0;
    if (!dev || !name || !buf || cap == 0)
        return A7R3P_FILE_ERROR;
    if (!a7r3p_a7r3a_name_allowed(name))
        return A7R3P_FILE_ERROR;
    if (!dev->selected || dev->lock_poisoned)
        return A7R3P_FILE_ERROR;
    if (!dev->fsys.fopen || !dev->fsys.fread || !dev->fsys.fclose ||
        !dev->fsys.prfile_fsfirst || !dev->fsys.prfile_fsnext)
        return A7R3P_FILE_ERROR;
    if (a7r3p_port_acquire(dev, dev->drive_letter, &h, devname, &nl, &fs,
                           &pf) != 0)
        return A7R3P_FILE_ERROR;
    if (!a7r3p_build_path(pf, name, path, (uint32_t)sizeof(path)))
        goto done;

    /* MISSING is returned ONLY when the directory listing completed and
     * explicitly showed no such entry.  A listing error, a present-but-
     * unopenable file, or an unreadable directory is a hard I/O error. */
    if (a7r3p_dir_has(dev, &h, name, &present) != 0)
        goto done;
    if (!present) {
        rc = A7R3P_FILE_MISSING;
        goto done;
    }
    fp = dev->fsys.fopen(path, "r");
    if (!fp)
        goto done; /* listed but cannot open => I/O error, never MISSING */

    /* Read up to cap bytes; then probe one more byte.  A file larger than
     * cap is an error, never a silent truncation. */
    while (got < cap) {
        uint32_t want = cap - got;
        uint32_t n = dev->fsys.fread(buf + got, 1u, want, fp);
        if (n == 0u)
            break;
        if (n > want)
            goto done; /* driver misbehaviour: do not accept */
        got += n;
    }
    if (got == cap) {
        uint8_t probe = 0;
        if (dev->fsys.fread(&probe, 1u, 1u, fp) != 0u)
            goto done; /* extra bytes: oversize */
    }
    if (dev->fsys.fclose(fp) != 0) {
        fp = 0;
        goto done;
    }
    fp = 0;
    *out_len = got;
    rc = A7R3P_FILE_OK;

done:
    if (fp)
        (void)dev->fsys.fclose(fp);
    if (a7r3p_port_release(dev, &h) != 0) {
        *out_len = 0;
        rc = A7R3P_FILE_ERROR;
    }
    return rc;
}

/* Re-open STATE.BIN and compare exactly len bytes plus EOF, inside the same
 * drive lock / context as the write.  Returns 1 only on exact equality. */
static int a7r3p_verify_state_readback(struct a7r3p_a7r3a_dev *dev,
                                       const char *path, const uint8_t *want,
                                       uint32_t len)
{
    uint8_t back[97];
    void *fp;
    uint32_t got = 0;

    fp = dev->fsys.fopen(path, "r");
    if (!fp)
        return 0;
    while (got < (uint32_t)sizeof(back)) {
        uint32_t want_n = (uint32_t)sizeof(back) - got;
        uint32_t n = dev->fsys.fread(back + got, 1u, want_n, fp);
        if (n == 0u)
            break;
        if (n > want_n) {
            (void)dev->fsys.fclose(fp);
            return 0;
        }
        got += n;
    }
    if (dev->fsys.fclose(fp) != 0)
        return 0;
    if (got != len || len != A7R3P_STATE_SIZE)
        return 0;
    return a7r3p_memeq(back, want, len);
}

int a7r3p_a7r3a_write_file(void *ctx, const char *name, const uint8_t *buf,
                           uint32_t len)
{
    struct a7r3p_a7r3a_dev *dev = (struct a7r3p_a7r3a_dev *)ctx;
    struct a7r3p_a7r3a_hold h;
    char devname[80], pf = 0, path[64];
    uint32_t nl = 0, fs = 0, done = 0;
    void *fp = 0;
    int present = 0;
    int ok = 0;

    /* Only STATE.BIN, only the fixed 96-byte record, ever. */
    if (!dev || !name || !buf || len != A7R3P_STATE_SIZE)
        return -1;
    if (!a7r3p_streq(name, A7R3P_A7R3A_STATE_NAME))
        return -1;
    if (!dev->selected || dev->lock_poisoned)
        return -1;
    if (!dev->fsys.fopen || !dev->fsys.fwrite || !dev->fsys.fread ||
        !dev->fsys.fsync || !dev->fsys.fclose ||
        !dev->fsys.prfile_fsfirst || !dev->fsys.prfile_fsnext)
        return -1;
    if (a7r3p_port_acquire(dev, dev->drive_letter, &h, devname, &nl, &fs,
                           &pf) != 0)
        return -1;
    if (!a7r3p_build_path(pf, name, path, (uint32_t)sizeof(path)))
        goto done;

    /* Before truncating with "w": prove from the directory listing whether an
     * old STATE exists.  A listing error => refuse.  If it exists, it must be
     * openable for reading first; an unreadable existing STATE must never be
     * overwritten based on an ambiguous fopen(NULL). */
    if (a7r3p_dir_has(dev, &h, name, &present) != 0)
        goto done;
    if (present) {
        void *rp = dev->fsys.fopen(path, "r");
        if (!rp)
            goto done;
        if (dev->fsys.fclose(rp) != 0)
            goto done;
    }

    /* open "w" -> write_all -> fsync -> close -> re-open and compare. */
    fp = dev->fsys.fopen(path, "w");
    if (!fp)
        goto done;
    while (done < len) {
        uint32_t want = len - done;
        uint32_t n = dev->fsys.fwrite(buf + done, 1u, want, fp);
        if (n == 0u || n > want)
            goto done;
        done += n;
    }
    if (dev->fsys.fsync(fp) != 0)
        goto done;
    if (dev->fsys.fclose(fp) != 0) {
        fp = 0;
        goto done;
    }
    fp = 0;
    if (!a7r3p_verify_state_readback(dev, path, buf, len))
        goto done;
    ok = 1;

done:
    if (fp)
        (void)dev->fsys.fclose(fp);
    if (a7r3p_port_release(dev, &h) != 0)
        ok = 0;
    return ok ? 0 : -1;
}

/* ------------------------------------------------------------- FL4 load ---- */

struct a7r3p_modules_ctx {
    int found;
};

static int a7r3p_modules_line(void *arg, char *line)
{
    struct a7r3p_modules_ctx *c = (struct a7r3p_modules_ctx *)arg;
    const char *mod = a7r3p_a7r3a_module_literal;
    unsigned i;

    for (i = 0; i < 8u; i++) {
        if (line[i] != mod[i])
            return 0;
    }
    if (line[8] == ' ' || line[8] == '\t')
        c->found = 1;
    return 0; /* keep reading the whole file even after a match */
}

static int a7r3p_module_listed(void)
{
    struct a7r3p_modules_ctx c;
    c.found = 0;
    if (a7r3p_read_text("/proc/modules", A7R3P_A7R3A_MODULES_MAX_BYTES,
                        a7r3p_modules_line, &c) != 0)
        return 0;
    return c.found;
}

int a7r3p_a7r3a_load_fl4(void *ctx, const uint8_t *image, uint32_t len,
                         const uint8_t sha256[32])
{
    struct a7r3p_a7r3a_dev *dev = (struct a7r3p_a7r3a_dev *)ctx;
    uint8_t digest[32];
    intptr_t rc;
    uint32_t i;

    if (!dev)
        return -1;
    dev->fl4_step = A7R3P_FL4_STEP_ENTER;
    dev->fl4_rc = 0;
    dev->fl4_aux = 0;
    if (!image || !sha256 || !dev->selected || dev->lock_poisoned)
        return -1;
    if (len < A7R3P_FL4_MIN || len > A7R3P_FL4_MAX)
        return -1;
    if (dev->fl4_verified)
        return -1; /* one load per boot object; never rmmod/retry */
    dev->fl4_step = A7R3P_FL4_STEP_ARGS;
    a7r3p_sha256(image, (size_t)len, digest);
    for (i = 0; i < 32u; i++) {
        if (digest[i] != sha256[i])
            return -1;
    }
    dev->fl4_step = A7R3P_FL4_STEP_SHA;

    /* Raw ARM EABI init_module(128): image is the already verified RAM copy.
     * Linux 3.0 load_module() unconditionally does strndup_user(uargs, ...),
     * so uargs MUST be a valid non-NULL user pointer.  Pass the address of a
     * static NUL byte (empty string), never NULL. */
    rc = a7r3p_sys5(A7R3P_A7R3A_SYS_INIT_MODULE, (intptr_t)(uintptr_t)image,
                    (intptr_t)len,
                    (intptr_t)(uintptr_t)a7r3p_a7r3a_fl4_args_empty,
                    0, 0);
    dev->fl4_step = A7R3P_FL4_STEP_INIT_MODULE;
    dev->fl4_rc = (int32_t)rc;
    if (rc != 0)
        return -1;
    /* Whole-file /proc/modules read; a missing/oversized/unreadable file or
     * a name that is only a prefix (a7r3_fl4x) is a failure. */
    dev->fl4_step = A7R3P_FL4_STEP_MODULE_LISTED;
    if (!a7r3p_module_listed()) {
        dev->fl4_aux = 0;
        return -1;
    }
    dev->fl4_aux = 1;

    /* ABI3/STAT probe: zero-length write to FL4's pseudo-descriptors.  If
     * the module's write hook is not installed or the caller lacks the
     * required capability these return <= -1 and we refuse to dlopen. */
    dev->fl4_step = A7R3P_FL4_STEP_ABI_PROBE;
    rc = a7r3p_sys5(A7R3P_A7R3A_SYS_WRITE,
                    (intptr_t)A7R3P_A7R3A_FD_ABI, 0, 0, 0, 0);
    dev->fl4_rc = (int32_t)rc;
    if (rc != A7R3P_A7R3A_ABI_EXPECTED)
        return -1;
    dev->fl4_step = A7R3P_FL4_STEP_STAT_PROBE;
    rc = a7r3p_sys5(A7R3P_A7R3A_SYS_WRITE,
                    (intptr_t)A7R3P_A7R3A_FD_STAT, 0, 0, 0, 0);
    dev->fl4_rc = (int32_t)rc;
    if (rc != 0)
        return -1;

    dev->fl4_step = A7R3P_FL4_STEP_VERIFIED;
    dev->fl4_verified = 1;
    return 0;
}

/* ---------------------------------------------------------- plugin staging -- */

struct a7r3p_mounts_ctx {
    int seen;
    int last_is_tmpfs;
};

static int a7r3p_mounts_line(void *arg, char *line)
{
    struct a7r3p_mounts_ctx *c = (struct a7r3p_mounts_ctx *)arg;
    char *p = line;
    char *f[3];
    int nf = 0;

    while (*p && nf < 3) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        f[nf++] = p;
        while (*p && *p != ' ' && *p != '\t')
            p++;
        if (*p)
            *p++ = 0;
    }
    if (nf == 3 && a7r3p_streq(f[1], A7R3P_A7R3A_TMP_MOUNT)) {
        c->seen = 1;
        /* Last mount covering /tmp_bt wins (an over-mount is not tmpfs). */
        c->last_is_tmpfs = a7r3p_streq(f[2], "tmpfs");
    }
    return 0;
}

/* -1 = read/parse error, 0 = no exact /tmp_bt mount, 1 = last is tmpfs,
 * 2 = last is some other fstype. */
static int a7r3p_tmp_bt_mount_state(void)
{
    struct a7r3p_mounts_ctx c;

    c.seen = 0;
    c.last_is_tmpfs = 0;
    if (a7r3p_read_text("/proc/mounts", A7R3P_A7R3A_MOUNTS_MAX_BYTES,
                        a7r3p_mounts_line, &c) != 0)
        return -1;
    if (!c.seen)
        return 0;
    return c.last_is_tmpfs ? 1 : 2;
}

static int a7r3p_tmp_bt_is_tmpfs(void)
{
    return a7r3p_tmp_bt_mount_state() == 1;
}

/* Fixed mount arguments for the ONLY self-mount this port ever attempts. */
static const char a7r3p_ensure_mount_src[] __attribute__((used)) = "tmpfs";
static const char a7r3p_ensure_mount_fstype[] __attribute__((used)) = "tmpfs";
static const char a7r3p_ensure_mount_data[] __attribute__((used)) = "size=16M";

int a7r3p_a7r3a_ensure_tmp_bt(struct a7r3p_a7r3a_dev *dev)
{
    uint8_t stbuf[128] __attribute__((aligned(4)));
    uint32_t mode;
    int state;
    intptr_t rc;

    if (!dev)
        return 0;
    dev->ensure_step = A7R3P_ENSURE_STEP_ENTER;
    dev->ensure_rc = 0;
    state = a7r3p_tmp_bt_mount_state();
    dev->ensure_rc = (int32_t)state;
    if (state == 1) {
        dev->ensure_step = A7R3P_ENSURE_STEP_ALREADY_TMPFS;
        dev->ensure_rc = 0;
        return 1;
    }
    /* Mount error, a non-tmpfs mount at /tmp_bt, or any non-tmpfs entry:
     * fail closed; never over-mount an existing mount. */
    if (state != 0)
        return 0;

    /* No /tmp_bt mount.  Only an ALREADY-EXISTING real directory is eligible;
     * lstat64 means a symlink is rejected (never follow to another target).
     * No mkdir/open/create is performed on any filesystem. */
    dev->ensure_step = A7R3P_ENSURE_STEP_STAT;
    a7r3p_bzero(stbuf, (uint32_t)sizeof(stbuf));
    rc = a7r3p_sys5(A7R3P_A7R3A_SYS_LSTAT64,
                    (intptr_t)(uintptr_t)A7R3P_A7R3A_TMP_MOUNT,
                    (intptr_t)(uintptr_t)stbuf, 0, 0, 0);
    dev->ensure_rc = (int32_t)rc;
    if (rc != 0)
        return 0;
    mode = *((const uint32_t *)(const void *)(stbuf +
                                             A7R3P_A7R3A_STAT64_MODE_OFF));
    dev->ensure_rc = (int32_t)mode;
    if ((mode & A7R3P_A7R3A_S_IFMT) != A7R3P_A7R3A_S_IFDIR)
        return 0;

    dev->ensure_step = A7R3P_ENSURE_STEP_MOUNT;
    rc = a7r3p_sys5(A7R3P_A7R3A_SYS_MOUNT,
                    (intptr_t)(uintptr_t)a7r3p_ensure_mount_src,
                    (intptr_t)(uintptr_t)A7R3P_A7R3A_TMP_MOUNT,
                    (intptr_t)(uintptr_t)a7r3p_ensure_mount_fstype,
                    0,
                    (intptr_t)(uintptr_t)a7r3p_ensure_mount_data);
    dev->ensure_rc = (int32_t)rc;
    if (rc != 0)
        return 0;

    dev->ensure_step = A7R3P_ENSURE_STEP_VERIFY;
    state = a7r3p_tmp_bt_mount_state();
    dev->ensure_rc = (int32_t)state;
    if (state != 1)
        return 0;
    dev->ensure_step = A7R3P_ENSURE_STEP_OK;
    dev->ensure_rc = 0;
    return 1;
}

#ifdef A7R3P_PORT_HOST_TEST
extern void a7r3p_port_test_wait_hook(uint32_t round);
#endif

/* ===================== LEGACY / OFFLINE-HOST-ONLY WAIT PATH ==============
 * The minimal ARMED device path is a7r3p_a7r3a_try_init_once() below: after
 * the EXEC hook it calls a7r3p_a7r3a_init() exactly once and stops on
 * failure.  It never reaches anything in this block.  The polling readiness
 * wait (wait_init) and the active Fsys_Mount experiment (active_mount_once)
 * are kept ONLY for the offline host regression tests and are compiled out
 * of the ARM device DSOs entirely (guard: A7R3P_PORT_HOST_TEST, which only
 * the host simulator defines).  Do NOT call them from device glue. */
#ifdef A7R3P_PORT_HOST_TEST
/* Active one-shot Fsys_Mount experiment helper (build/sd-mount-re/FINDINGS.md).
 * LEGACY HOST-TEST-ONLY: called only from the legacy wait_init path below,
 * never from the one-shot device path / glue / UI / EXEC hook.  Caller
 * guarantees no Fsys lock is held; this helper also
 * refuses when lock_poisoned or a drive is already selected.  It makes at
 * most ONE Fsys_Mount call per wait_init via the shared *mount_attempted
 * flag: explicit A-only "/dev/mmcb", flags 0x41000100 ('A'<<24 | production
 * 0x100), &out_letter, NULL boot_info.  Fsys_Mount takes its own locks and
 * is a normal FAT mount that may legitimately write FAT metadata; never
 * retried, never formats/unmounts, never another path/drive.  It reads a
 * FRESH get_mount_drives() mask itself and returns 0 (no state/diag change,
 * no call) when the A bit is already present; otherwise it records
 * mount_before/mount_rc/mount_letter/mount_after_cs/mount_after in diag and
 * returns 1 if the call was actually made (0 if skipped/already attempted). */
static int a7r3p_a7r3a_active_mount_once(struct a7r3p_a7r3a_dev *dev,
                                         struct a7r3p_a7r3a_init_diag *diag,
                                         uint32_t *mount_attempted)
{
    uint32_t mask;
    uint8_t out_letter = 0;
    int mrc;

    if (!dev || !diag || !mount_attempted || *mount_attempted != 0u)
        return 0;
    if (dev->lock_poisoned || dev->selected != 0)
        return 0;
    if (!dev->fsys.get_mount_drives || !dev->fsys.fsys_mount)
        return 0;
    mask = dev->fsys.get_mount_drives();
    /* Review gate: only a FRESH mask with the A bit ABSENT permits the one
     * call.  If A is already present, return 0 WITHOUT setting
     * mount_attempted, WITHOUT recording any diag field and WITHOUT calling
     * Fsys_Mount.  Both callers (and every future caller) inherit this:
     * a detail11 failure with A in the mask must not consume the one-shot or
     * issue a duplicate/busy mount; the one-shot remains available for a
     * later genuine A-absent moment (e.g. a mode2->detail10 transition). */
    if ((mask & (1u << A7R3P_A7R3A_SD_DRIVE_INDEX)) != 0u)
        return 0;
    *mount_attempted = 1u;
    diag->mount_before = mask;
    diag->mount_attempted = 1u;
    mrc = dev->fsys.fsys_mount(A7R3P_FSYS_MOUNT_DEV_PATH,
                               A7R3P_FSYS_MOUNT_FLAGS, &out_letter, (void *)0);
    diag->mount_rc = (int32_t)mrc;
    diag->mount_letter = (uint32_t)out_letter;
    diag->mount_after_cs = a7r3p_a7r3a_uptime_cs();
    mask = dev->fsys.get_mount_drives();
    diag->mount_after = mask;
    return 1;
}

int a7r3p_a7r3a_wait_init(struct a7r3p_a7r3a_dev *dev, uint32_t poll_ms,
                          uint32_t max_rounds,
                          struct a7r3p_a7r3a_init_diag *diag)
{
    uint32_t round, attempts = 0, flags, fail, start_cs, now_cs;
    uint32_t light_mode = 0u, light_checks = 0u, early_attempts = 0u;
    uint32_t mount_attempted = 0u;

    if (!dev || !diag)
        return 0;
    diag->attempts = 0;
    diag->poll_rounds = 0;
    diag->last_fail_stage = 0;
    diag->last_maps_flags = 0;
    diag->last_init_fail_detail = 0;
    diag->light_checks = 0;
    diag->early_get_drv_attempts = 0;
    diag->early_get_drv_ok = 0;
    diag->early_get_drv_ok_cs = 0;
    diag->mount_attempted = 0;
    diag->mount_before = 0;
    diag->mount_rc = 0;
    diag->mount_letter = 0;
    diag->mount_after = 0;
    diag->mount_after_cs = 0;
    diag->first_init_fail_detail = 0;
    diag->first_light_mode = 0;
    diag->light_mode1_rounds = 0;
    diag->light_mode2_rounds = 0;
    diag->select_fail_step = 0;
    diag->acquire_fail_step = 0;
    diag->acquire_get_drv_rc = 0;
    diag->acquire_drv_ptr = 0;
    diag->acquire_mutex_id = 0;
    diag->acquire_fs_type = 0;
    diag->acquire_pf = 0;
    diag->acquire_name_len = 0;
    diag->acquire_state_word = 0;
    diag->acquire_ctx_ptr = 0;
    diag->acquire_lock_poisoned = 0;
    diag->post_exec_delay_ms = 0;
    diag->post_exec_delay_rc = 0;
    diag->acquire_letter = 0;
    diag->selected_letter = 0;
    diag->selected_pf = 0;
    diag->scan_bit_count = 0;
    diag->scan_mask = 0;
    diag->init_ready_cs = 0;
    diag->init_elapsed_ms = 0;
    start_cs = a7r3p_a7r3a_uptime_cs();
    diag->at_boot_cs = start_cs;
    if (max_rounds == 0u)
        max_rounds = 1u;

    for (round = 1u; ; round++) {
        flags = 0;
        fail = A7R3P_INIT_FAIL_MAPS;
        /* "first light mode entered": light_mode is set at the end of the
         * round that failed init/select; record the first nonzero mode when
         * the next round actually starts using it. */
        if (light_mode != 0u && diag->first_light_mode == 0u)
            diag->first_light_mode = light_mode;
        if (a7r3p_a7r3a_maps_load(&dev->maps)) {
            if (dev->maps.fsys_base != 0)
                flags |= 1u;
            if (dev->maps.libdl_base != 0)
                flags |= 2u;
            if (flags == 3u) {
                int skip_full_init = 0;
                if (light_mode == 1u) {
                    diag->light_mode1_rounds++;
                    if (dev->lock_poisoned) {
                        light_mode = 0u;
                    } else {
                        uint32_t mask = 0u;
#if A7R3P_EARLY_GET_DRV_PROBE
                        int mount_woke = 0;
#endif

                        light_checks++;
                        /* ACTIVE MOUNT EXPERIMENT FIRST (one shot, explicit A
                         * only).  Evidence build/sd-mount-re/FINDINGS.md.
                         * Reached only in the detail-10 light wait (a full
                         * init already failed with detail 10), with the A bit
                         * still absent and no outer Fsys lock held.  MUST run
                         * BEFORE the early get_drv probe below: on device that
                         * probe can block until USB/ready and would otherwise
                         * make this mount path unreachable.  Fsys_Mount takes
                         * its own locks; it is a normal FAT mount (may
                         * legitimately write FAT metadata).  Never from the
                         * UI/EXEC hook, never another path/drive, no retry/
                         * format/unmount. */
                        if (dev->fsys.get_mount_drives)
                            mask = dev->fsys.get_mount_drives();
                        if ((mask &
                             (1u << A7R3P_A7R3A_SD_DRIVE_INDEX)) == 0u &&
                            dev->fsys.get_mount_drives &&
                            !mount_attempted && dev->fsys.fsys_mount) {
                            int mount_called = a7r3p_a7r3a_active_mount_once(
                                dev, diag, &mount_attempted);
                            if (mount_called) {
                                mask = diag->mount_after;
#if A7R3P_EARLY_GET_DRV_PROBE
                                if ((mask &
                                     (1u << A7R3P_A7R3A_SD_DRIVE_INDEX)) != 0u)
                                    mount_woke = 1;
#endif
                            }
                        }
#if A7R3P_EARLY_GET_DRV_PROBE
                        /* Every 4th light round (first one immediately): try
                         * get_drv("A:\\") when get_mount_drives does not
                         * expose A yet.  Skipped when the active mount attempt
                         * above already woke A (mount_woke): then light_mode
                         * becomes 0 and the existing full init runs this same
                         * round, so no early probe should run.  If the mount
                         * failed or left A absent, this fallback continues
                         * exactly as before.  The helper validates through the
                         * normal acquire path and releases/poisons exactly as
                         * select_drive would; only drive A is ever requested. */
                        if (!mount_woke &&
                            ((light_checks - 1u) % 4u) == 0u) {
                            early_attempts++;
                            if (a7r3p_a7r3a_early_probe_a(dev)) {
                                now_cs = a7r3p_a7r3a_uptime_cs();
                                diag->attempts = attempts;
                                diag->poll_rounds = round;
                                diag->light_checks = light_checks;
                                diag->early_get_drv_attempts = early_attempts;
                                diag->early_get_drv_ok = 1u;
                                diag->early_get_drv_ok_cs = now_cs;
                                diag->last_fail_stage = 0;
                                diag->last_maps_flags = flags;
                                diag->init_ready_cs = now_cs;
                                if (now_cs >= start_cs)
                                    diag->init_elapsed_ms =
                                        (now_cs - start_cs) * 10u;
                                return 1;
                            }
                            if (dev->lock_poisoned) {
                                /* get_drv succeeded but the normal strict
                                 * validation poisoned the port: never touch
                                 * Fsys again, fail closed (no ensure/boot). */
                                now_cs = a7r3p_a7r3a_uptime_cs();
                                diag->attempts = attempts;
                                diag->poll_rounds = round;
                                diag->light_checks = light_checks;
                                diag->early_get_drv_attempts = early_attempts;
                                diag->early_get_drv_ok = 0u;
                                diag->early_get_drv_ok_cs = 0u;
                                diag->last_fail_stage = A7R3P_INIT_FAIL_INIT;
                                diag->last_maps_flags = flags;
                                diag->init_ready_cs = 0;
                                if (now_cs >= start_cs)
                                    diag->init_elapsed_ms =
                                        (now_cs - start_cs) * 10u;
                                return 0;
                            }
                        }
#endif
                        if (!dev->fsys.get_mount_drives) {
                            light_mode = 0u;
                        } else {
                            mask = dev->fsys.get_mount_drives();
                            if ((mask & (1u << A7R3P_A7R3A_SD_DRIVE_INDEX)) == 0u) {
                                /* Still waiting for SD/A: one cheap Fsys call,
                                 * no maps load inside init, no lock calls. */
                                fail = A7R3P_INIT_FAIL_INIT;
                                skip_full_init = 1;
                            } else {
                                light_mode = 0u;
                            }
                        }
                    }
                } else if (light_mode == 2u) {
                    /* detail 11 = failed after Fsys fn resolution, no
                     * unresolved lock (lock_poisoned=0): retry only the
                     * select_drive tail instead of bzero+resolve all over. */
                    diag->light_mode2_rounds++;
                    if (dev->lock_poisoned) {
                        light_mode = 0u;
                    } else {
                        light_checks++;
                        if (a7r3p_a7r3a_select_drive(dev)) {
                            now_cs = a7r3p_a7r3a_uptime_cs();
                            diag->attempts = attempts;
                            diag->poll_rounds = round;
                            diag->light_checks = light_checks;
                            diag->early_get_drv_attempts = early_attempts;
                            diag->last_fail_stage = 0;
                            diag->last_maps_flags = flags;
                            diag->init_ready_cs = now_cs;
                            if (now_cs >= start_cs)
                                diag->init_elapsed_ms =
                                    (now_cs - start_cs) * 10u;
                            return 1;
                        }
                        fail = A7R3P_INIT_FAIL_INIT;
                        diag->last_init_fail_detail =
                            a7r3p_init_fail_detail;
                        if (a7r3p_init_fail_detail ==
                            A7R3P_INIT_DETAIL_GET_MOUNTS_EMPTY) {
                            /* REACHABILITY FIX (review): select_drive has
                             * just returned detail10 (mask lacks A) inside
                             * the light_mode 2 retry loop.  Previously this
                             * only set light_mode=1 and waited for the NEXT
                             * round, by which time A could re-appear and the
                             * mount condition was skipped.  Call the one-shot
                             * mount IMMEDIATELY here (select_drive returned,
                             * no Fsys lock held); the helper itself reads a
                             * fresh get_mount_drives() mask and only calls
                             * when the A bit is absent. */
                            int mount_called = 0;
                            if (!mount_attempted && dev->fsys.fsys_mount)
                                mount_called =
                                    a7r3p_a7r3a_active_mount_once(
                                        dev, diag, &mount_attempted);
                            if (mount_called &&
                                (diag->mount_after &
                                 (1u << A7R3P_A7R3A_SD_DRIVE_INDEX)) != 0u)
                                light_mode = 0u; /* mount woke A: next round
                                                    retries the full init */
                            else
                                light_mode = 1u;
                        } else if (a7r3p_init_fail_detail != 11u)
                            light_mode = 0u;
                        skip_full_init = 1;
                    }
                }
                if (!skip_full_init) {
                    attempts++;
                    if (a7r3p_a7r3a_init(dev)) {
                        now_cs = a7r3p_a7r3a_uptime_cs();
                        diag->attempts = attempts;
                        diag->poll_rounds = round;
                        diag->light_checks = light_checks;
                        diag->early_get_drv_attempts = early_attempts;
                        diag->last_fail_stage = 0; /* ready */
                        diag->last_maps_flags = flags;
                        /* Keep last_init_fail_detail from the final failure
                         * before success for post-boot diagnosis. */
                        diag->init_ready_cs = now_cs;
                        if (now_cs >= start_cs)
                            diag->init_elapsed_ms = (now_cs - start_cs) * 10u;
                        return 1;
                    }
                    fail = A7R3P_INIT_FAIL_INIT;
                    diag->last_init_fail_detail = a7r3p_init_fail_detail;
                    {
                        uint32_t detail = a7r3p_init_fail_detail;
                        int mount_called = 0;

                        if (diag->first_init_fail_detail == 0u)
                            diag->first_init_fail_detail = detail;
                        /* Give the active mount a real chance right after
                         * the first full-init failure, BEFORE entering a
                         * light retry loop: on device the first failure is
                         * often detail 11 (A bit visible but acquire/get_drv
                         * failed), and wait_init then spends many rounds in
                         * light_mode 2.  Also covers detail 10.  One-shot,
                         * A-only, no outer Fsys lock; if it does not help,
                         * the existing light_mode 1/2 flow continues. */
                        if ((detail == A7R3P_INIT_DETAIL_GET_MOUNTS_EMPTY ||
                             detail == 11u) &&
                            !dev->lock_poisoned && !mount_attempted &&
                            dev->fsys.fsys_mount) {
                            mount_called = a7r3p_a7r3a_active_mount_once(
                                dev, diag, &mount_attempted);
                        }
                        if (detail == A7R3P_INIT_DETAIL_GET_MOUNTS_EMPTY) {
                            if (mount_called &&
                                (diag->mount_after &
                                 (1u << A7R3P_A7R3A_SD_DRIVE_INDEX)) != 0u)
                                light_mode = 0u; /* mount woke A: next round
                                                    retries the full init */
                            else
                                light_mode = 1u;
                        } else if (detail == 11u) {
                            light_mode = 2u;
                        } else {
                            light_mode = 0u;
                        }
                    }
                }
            } else if ((flags & 1u) == 0u) {
                fail = A7R3P_INIT_FAIL_NO_FSYS;
            } else {
                fail = A7R3P_INIT_FAIL_NO_DL;
            }
        }
        diag->attempts = attempts;
        diag->poll_rounds = round;
        diag->last_fail_stage = fail;
        diag->last_maps_flags = flags;
        diag->light_checks = light_checks;
        diag->early_get_drv_attempts = early_attempts;
        if (round >= max_rounds) {
            now_cs = a7r3p_a7r3a_uptime_cs();
            diag->init_ready_cs = 0;
            if (now_cs >= start_cs)
                diag->init_elapsed_ms = (now_cs - start_cs) * 10u;
            return 0;
        }
        /* Raw nanosleep (same helper as grace); no Fsys/SD action.  The
         * detail-10 light wait backs off aggressively because each
         * get_mount_drives() call itself measures ~100-170 ms on device and
         * 477 rapid polls may interfere with SD/Fsys mounting:
         *   light checks 1..4  -> sleep 250 ms
         *   light checks 5..12 -> sleep 500 ms
         *   light checks 13+   -> sleep 1000 ms
         * (host tests pass poll_ms=0 -> no sleep). */
        if (light_mode == 1u) {
            uint32_t light_ms;
            if (poll_ms == 0u) {
                light_ms = 0u;
            } else if (light_checks <= 4u) {
                light_ms = 250u;
            } else if (light_checks <= 12u) {
                light_ms = 500u;
            } else {
                light_ms = 1000u;
            }
            if (light_ms < poll_ms)
                light_ms = poll_ms;
            (void)a7r3p_a7r3a_grace_wait((void *)dev, light_ms);
        } else {
            (void)a7r3p_a7r3a_grace_wait((void *)dev, poll_ms);
        }
#ifdef A7R3P_PORT_HOST_TEST
        a7r3p_port_test_wait_hook(round);
#endif
    }
}
#endif /* A7R3P_PORT_HOST_TEST: legacy wait_init/active_mount (offline only) */

/* ===================== minimal one-shot device init ======================
 * The ARMED preload glue calls this exactly once after the EXEC hook fired.
 * It performs ONE a7r3p_a7r3a_init() attempt (which loads maps, resolves the
 * Fsys ops, validates only drive A incl. /dev/mmc* name / fs_type / PF
 * letter / state / ctx / mutex unlock) and NEVER retries: no maps polling,
 * no light mode, no direct get_drv early probe, no Fsys_Mount and no
 * sleep.  On success the glue continues with its existing ensure_tmp_bt /
 * make_port / policy boot sequence (unchanged safety checks); on failure it
 * returns A7R3P_RES_ONESHOT_INIT_FAIL without any further Fsys/SD action.
 * Not guarded: both the ARM device DSO and the host tests use it.
 * After the single init call it also copies the raw select_drive/acquire
 * failure snapshot from dev into *diag (select_fail_step / acquire_fail_step /
 * raw observed values / lock_poisoned) - plain field copies, no Fsys calls. */
static void a7r3p_a7r3a_copy_acquire_diag(const struct a7r3p_a7r3a_dev *dev,
                                          struct a7r3p_a7r3a_init_diag *diag)
{
    diag->select_fail_step = dev->select_fail_step;
    diag->acquire_fail_step = dev->acquire_fail_step;
    diag->acquire_get_drv_rc = dev->acquire_get_drv_rc;
    diag->acquire_drv_ptr = dev->acquire_drv_ptr;
    diag->acquire_mutex_id = dev->acquire_mutex_id;
    diag->acquire_fs_type = dev->acquire_fs_type;
    diag->acquire_pf = dev->acquire_pf;
    diag->acquire_name_len = dev->acquire_name_len;
    diag->acquire_state_word = dev->acquire_state_word;
    diag->acquire_ctx_ptr = dev->acquire_ctx_ptr;
    diag->acquire_lock_poisoned = dev->lock_poisoned ? 1u : 0u;
    diag->acquire_letter = dev->acquire_letter;
    diag->selected_letter = (uint32_t)(uint8_t)dev->drive_letter;
    diag->selected_pf = (uint32_t)(uint8_t)dev->pf_letter;
    diag->scan_bit_count = dev->scan_bit_count;
    diag->scan_mask = dev->scan_mask;
}

int a7r3p_a7r3a_try_init_once(struct a7r3p_a7r3a_dev *dev,
                              struct a7r3p_a7r3a_init_diag *diag)
{
    uint32_t start_cs, now_cs;

    if (!dev || !diag)
        return 0;
    /* Clear the whole block (callers may hand us uninitialised memory): a
     * failed one-shot must not leave stale legacy polling/mount counters. */
    diag->attempts = 0;
    diag->poll_rounds = 0;
    diag->last_fail_stage = 0;
    diag->last_maps_flags = 0;
    diag->at_boot_cs = 0;
    diag->init_ready_cs = 0;
    diag->init_elapsed_ms = 0;
    diag->last_init_fail_detail = 0;
    diag->light_checks = 0;
    diag->early_get_drv_attempts = 0;
    diag->early_get_drv_ok = 0;
    diag->early_get_drv_ok_cs = 0;
    diag->mount_attempted = 0;
    diag->mount_before = 0;
    diag->mount_rc = 0;
    diag->mount_letter = 0;
    diag->mount_after = 0;
    diag->mount_after_cs = 0;
    diag->first_init_fail_detail = 0;
    diag->first_light_mode = 0;
    diag->light_mode1_rounds = 0;
    diag->light_mode2_rounds = 0;
    diag->select_fail_step = 0;
    diag->acquire_fail_step = 0;
    diag->acquire_get_drv_rc = 0;
    diag->acquire_drv_ptr = 0;
    diag->acquire_mutex_id = 0;
    diag->acquire_fs_type = 0;
    diag->acquire_pf = 0;
    diag->acquire_name_len = 0;
    diag->acquire_state_word = 0;
    diag->acquire_ctx_ptr = 0;
    diag->acquire_lock_poisoned = 0;
    diag->post_exec_delay_ms = 0;
    diag->post_exec_delay_rc = 0;
    diag->acquire_letter = 0;
    diag->selected_letter = 0;
    diag->selected_pf = 0;
    diag->scan_bit_count = 0;
    diag->scan_mask = 0;

    start_cs = a7r3p_a7r3a_uptime_cs();
    diag->at_boot_cs = start_cs;
    diag->attempts = 1u; /* exactly one a7r3p_a7r3a_init() call below */
    if (a7r3p_a7r3a_init(dev)) {
        now_cs = a7r3p_a7r3a_uptime_cs();
        a7r3p_a7r3a_copy_acquire_diag(dev, diag);
        diag->init_ready_cs = now_cs;
        if (now_cs >= start_cs)
            diag->init_elapsed_ms = (now_cs - start_cs) * 10u;
        diag->last_fail_stage = 0;
        diag->last_init_fail_detail = 0;
        diag->last_maps_flags =
            (dev->maps.fsys_base != 0 ? 1u : 0u) |
            (dev->maps.libdl_base != 0 ? 2u : 0u);
        return 1;
    }
    /* Failed: record the single attempt and STOP.  Nothing else is called
     * here: no retry, no light mode, no early get_drv, no Fsys_Mount, no
     * sleep, no ensure/boot.  The glue returns RES_ONESHOT_INIT_FAIL (18). */
    now_cs = a7r3p_a7r3a_uptime_cs();
    a7r3p_a7r3a_copy_acquire_diag(dev, diag);
    diag->last_init_fail_detail = a7r3p_init_fail_detail;
    diag->first_init_fail_detail = a7r3p_init_fail_detail;
    diag->last_fail_stage = A7R3P_INIT_FAIL_INIT;
    diag->last_maps_flags =
        (dev->maps.fsys_base != 0 ? 1u : 0u) |
        (dev->maps.libdl_base != 0 ? 2u : 0u);
    diag->init_ready_cs = 0u;
    if (now_cs >= start_cs)
        diag->init_elapsed_ms = (now_cs - start_cs) * 10u;
    return 0;
}

/* ===================== EXEC-triggered ARMED preload ======================
 * A7R3A viewUnified2.so CertificationLogo vtable (R3-style trigger).
 *
 * Offline evidence: build/exec-hook-re/FINDINGS.md.  The four constants and
 * the R3 pre_patch_slots state machine are A7R3A-specific here; the R3
 * offsets 0x88D898/0x88D8B8/0x4371B9/0x4371AD MUST NOT be used.
 *
 * This block only ever reads /proc/self/maps and /proc/uptime and sleeps
 * until BOTH slots hold their exact relocated stock pointers inside writable
 * mappings.  Then it writes the two hook pointers in RAM.  It never calls
 * Fsys, never touches SD/FL4/dlopen, and never writes a file.  The ARMED
 * worker only proceeds to try_init_once/ensure_tmp_bt/boot after the EXEC
 * hook has set the atomic trigger flag below. */

#if defined(__arm__) || defined(__thumb__)
/* Hooks must be Thumb functions so their function-pointer values (which are
 * stored verbatim, low bit included) are odd like the firmware vtable's. */
#  define A7R3P_THUMB_HOOK_ATTR __attribute__((noinline, used, target("thumb")))
#else
#  define A7R3P_THUMB_HOOK_ATTR __attribute__((noinline, used))
#endif

/* /proc/self/maps consumers are the only code that touches the vtable
 * words.  The flag/count are the ONLY state shared with the hooks. */
static volatile uint32_t a7r3p_g_exec_hit_flag __attribute__((used));
static volatile uint32_t a7r3p_g_exec_hit_count __attribute__((used));

/* DIS hook: says "not disabled" (returns 0), like R3 pre_dis_hook.  It
 * deliberately does not call the stock BackupManager::Bkup_Read. */
A7R3P_THUMB_HOOK_ATTR int a7r3p_a7r3a_pre_dis_hook(void *self)
{
    (void)self;
    return 0;
}

/* EXEC hook: idempotent.  Every virtual EXEC dispatch returns 1 (same as the
 * stock Thumb path) and only bumps a counter + stores the release flag; the
 * ARMED worker wakes up and runs the single try_init_once attempt and then
 * ensure_tmp_bt/boot exactly once (or stops if that init fails).  Never
 * blocks, allocates, or calls out. */
A7R3P_THUMB_HOOK_ATTR int a7r3p_a7r3a_pre_exec_hook(void *self)
{
    (void)self;
    (void)__atomic_fetch_add(&a7r3p_g_exec_hit_count, 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&a7r3p_g_exec_hit_flag, 1u, __ATOMIC_RELEASE);
    return 1;
}

/* Pure: classify two injected 32-bit slot words for a given load base.
 * Mirrors R3 pre_patch_slots exactly: both relocated -> PATCH; either word
 * raw or relocated (and the other at least raw/relocated) -> WAIT; anything
 * else -> REFUSE.  Writability is a separate precondition (UNWRITABLE). */
int a7r3p_a7r3a_vu2_classify(uint32_t load_base, uint32_t dis_word,
                             uint32_t exec_word, int writable)
{
    uint32_t want_dis = load_base + (uint32_t)A7R3P_VU2_STOCK_DIS;
    uint32_t want_ex = load_base + (uint32_t)A7R3P_VU2_STOCK_EXEC;
    int dis_raw, dis_ok, ex_raw, ex_ok;

    if (!writable)
        return A7R3P_VU2_UNWRITABLE;
    if (load_base == 0u)
        return A7R3P_VU2_REFUSE;
    dis_raw = (dis_word == (uint32_t)A7R3P_VU2_STOCK_DIS);
    dis_ok = (dis_word == want_dis);
    ex_raw = (exec_word == (uint32_t)A7R3P_VU2_STOCK_EXEC);
    ex_ok = (exec_word == want_ex);
    if (dis_ok && ex_ok)
        return A7R3P_VU2_PATCH;
    if ((dis_raw || dis_ok) && (ex_raw || ex_ok))
        return A7R3P_VU2_WAIT;
    return A7R3P_VU2_REFUSE;
}

/* Verify and (only on exact stock match) install the two hook pointers into
 * the given slot words.  R3 writes EXEC first, then DIS; the same order is
 * used here and both words are read back before reporting PATCH.
 * Callers must guarantee dis/ex are readable (wait_exec_trigger checks the
 * /proc/self/maps snapshot first).  This function itself never dereferences
 * the words when writable==0. */
int a7r3p_a7r3a_vu2_patch_words(uint32_t load_base, volatile uint32_t *dis,
                                volatile uint32_t *ex, int writable,
                                uint32_t dis_hook, uint32_t exec_hook)
{
    int st;

    if (!dis || !ex || dis_hook == 0u || exec_hook == 0u)
        return A7R3P_VU2_REFUSE;
    if (!writable)
        return A7R3P_VU2_UNWRITABLE; /* no read/write of the slot words */
    st = a7r3p_a7r3a_vu2_classify(load_base, *dis, *ex, writable);
    if (st != A7R3P_VU2_PATCH)
        return st;
    *ex = exec_hook;
    *dis = dis_hook;
    if (*ex != exec_hook || *dis != dis_hook)
        return A7R3P_VU2_WRITE_FAIL;
    return A7R3P_VU2_PATCH;
}

static int a7r3p_sleep_ms_exact(uint32_t ms);

#ifdef A7R3P_PORT_HOST_TEST
extern void a7r3p_port_test_exec_round_hook(uint32_t round);
#endif

/* Wait for viewUnified2, verify/patch the CertificationLogo slots, then wait
 * for the EXEC hook flag.  See a7r3a_port.h for the full contract.
 *
 * Ordering in each round: host-test hook (host only) -> EXEC flag check
 * (accepted ONLY when patched is already true: hooks installed in this call)
 * -> (if not patched yet) maps load / readability check / classify / patch ->
 * timeout check -> nanosleep(poll_ms).  Nothing here is an Fsys/SD/FL4/dlopen
 * call.
 *
 * Pointer safety (review P1): the slot words are NEVER dereferenced unless
 * BOTH slot ranges are inside readable mappings of the SAME /proc/self/maps
 * snapshot.  A viewUnified2.so whose read-only first mapping is present but
 * whose RW segment (the vtable page) is not mapped yet therefore remains a
 * bounded WAIT_MAP (no read, no write), retried until the arming timeout.
 * Readable but non-writable slots are safe to read: writable=0 goes through
 * classify() -> UNWRITABLE -> REFUSED without any write.
 *
 * Nanosleep failure (review P2): a failed sleep after/before PATCH must not
 * busy-loop; it fails closed immediately with state SLEEP_FAIL and
 * last_rc=A7R3P_VU2_SLEEP_FAIL, returning 0 (no Fsys/SD/boot follows).
 *
 * timeout_ms bounds only the ARMING phase (mapping + relocation + patch),
 * exactly like R3 pre_poller's 600 s window.  After PATCHED the worker keeps
 * checking the live hook flag (200 ms) with no further timeout: the user's
 * EXEC press is what starts the boot, and until then no Fsys call is made. */
int a7r3p_a7r3a_wait_exec_trigger(struct a7r3p_a7r3a_dev *dev,
                                  uint32_t poll_ms, uint32_t timeout_ms,
                                  struct a7r3p_a7r3a_exec_diag *diag)
{
    uint32_t round, start_cs, patched = 0u;

    if (!dev || !diag)
        return 0;
    /* 0 means the compile-time default.  The arming-phase cap is checked by
     * wall time (/proc/uptime, 10 ms units) AND by the compile-time round
     * count A7R3P_EXEC_MAX_ROUNDS; both avoid a runtime division (which would
     * add an __aeabi_uidiv import to the DSO).  Host tests pass poll_ms=0
     * (no sleep) and a small timeout_ms, driving uptime via the round hook. */
    if (timeout_ms == 0u)
        timeout_ms = A7R3P_EXEC_TIMEOUT_MS;

    start_cs = a7r3p_a7r3a_uptime_cs();
    diag->state = A7R3P_EXEC_STATE_WAIT_MAP;
    diag->rounds = 0u;
    diag->patch_cs = 0u;
    diag->hit_cs = 0u;
    diag->hit = 0u;
    diag->hit_count = 0u;
    diag->wait_ms = 0u;
    diag->last_rc = 0;

    for (round = 1u;; round++) {
#ifdef A7R3P_PORT_HOST_TEST
        a7r3p_port_test_exec_round_hook(round);
#endif
        diag->rounds = round;
        /* Causality: only trust the trigger flag after THIS call installed the
         * hooks (patched==1).  A pre-existing flag can never short-circuit the
         * classification/arming phase. */
        if (patched &&
            __atomic_load_n(&a7r3p_g_exec_hit_flag, __ATOMIC_ACQUIRE) != 0u) {
            uint32_t now_cs = a7r3p_a7r3a_uptime_cs();
            diag->hit = 1u;
            diag->hit_count =
                __atomic_load_n(&a7r3p_g_exec_hit_count, __ATOMIC_RELAXED);
            if (diag->hit_count == 0u)
                diag->hit_count = 1u;
            diag->hit_cs = now_cs;
            if (now_cs >= start_cs)
                diag->wait_ms = (now_cs - start_cs) * 10u;
            diag->state = A7R3P_EXEC_STATE_HIT;
            return 1;
        }
        if (!patched) {
            if (a7r3p_a7r3a_maps_load(&dev->maps) &&
                dev->maps.vu2_base != 0u) {
                uintptr_t base = dev->maps.vu2_base;
                volatile uint32_t *dis =
                    (volatile uint32_t *)(base +
                                          (uintptr_t)A7R3P_VU2_SLOT_DIS_VA);
                volatile uint32_t *ex =
                    (volatile uint32_t *)(base +
                                          (uintptr_t)A7R3P_VU2_SLOT_EXEC_VA);
                /* P1: no dereference (*dis / *ex inside patch_words) before
                 * both ranges are proven readable in this same snapshot. */
                if (a7r3p_a7r3a_maps_readable(&dev->maps,
                                              (const void *)dis, 4u) &&
                    a7r3p_a7r3a_maps_readable(&dev->maps,
                                              (const void *)ex, 4u)) {
                    int writable =
                        a7r3p_a7r3a_maps_writable(&dev->maps,
                                                  (const void *)dis, 4u) &&
                        a7r3p_a7r3a_maps_writable(&dev->maps,
                                                  (const void *)ex, 4u);
                    int st = a7r3p_a7r3a_vu2_patch_words(
                        (uint32_t)base, dis, ex, writable,
                        (uint32_t)(uintptr_t)&a7r3p_a7r3a_pre_dis_hook,
                        (uint32_t)(uintptr_t)&a7r3p_a7r3a_pre_exec_hook);

                    diag->last_rc = st;
                    if (st == A7R3P_VU2_PATCH) {
                        patched = 1u;
                        diag->patch_cs = a7r3p_a7r3a_uptime_cs();
                        diag->state = A7R3P_EXEC_STATE_PATCHED;
                    } else if (st == A7R3P_VU2_WAIT) {
                        diag->state = A7R3P_EXEC_STATE_WAIT_RELOC;
                    } else {
                        diag->state = A7R3P_EXEC_STATE_REFUSED;
                        return 0;
                    }
                } else {
                    /* RW segment / slot page not mapped or not readable yet:
                     * do NOT read or write.  Retry in the bounded arming wait
                     * (WAIT_MAP until timeout, then TIMEOUT). */
                    diag->state = A7R3P_EXEC_STATE_WAIT_MAP;
                }
            } else {
                diag->state = A7R3P_EXEC_STATE_WAIT_MAP;
            }
            if (!patched) {
                uint32_t now_cs;

                if (round >= A7R3P_EXEC_MAX_ROUNDS) {
                    diag->state = A7R3P_EXEC_STATE_TIMEOUT;
                    return 0;
                }
                now_cs = a7r3p_a7r3a_uptime_cs();
                if (now_cs >= start_cs &&
                    (now_cs - start_cs) * 10u >= timeout_ms) {
                    diag->state = A7R3P_EXEC_STATE_TIMEOUT;
                    return 0;
                }
            }
        }
        if (poll_ms != 0u) {
            /* P2: never busy-loop on a failed nanosleep (only EINTR is
             * retried inside a7r3p_sleep_ms_exact).  Fail closed before any
             * Fsys/SD/boot action. */
            if (a7r3p_sleep_ms_exact(poll_ms) != 0) {
                diag->state = A7R3P_EXEC_STATE_SLEEP_FAIL;
                diag->last_rc = A7R3P_VU2_SLEEP_FAIL;
                return 0;
            }
        }
    }
}

static intptr_t a7r3p_open_retry(const char *path, long flags, long mode)
{
    for (;;) {
        intptr_t fd = a7r3p_sys5(A7R3P_A7R3A_SYS_OPEN,
                                 (intptr_t)(uintptr_t)path, (intptr_t)flags,
                                 (intptr_t)mode, 0, 0);
        if (fd != -(intptr_t)A7R3P_A7R3A_EINTR)
            return fd;
    }
}

static int a7r3p_write_all_fd(intptr_t fd, const uint8_t *buf, uint32_t len)
{
    uint32_t done = 0;
    while (done < len) {
        uint32_t want = len - done;
        intptr_t rc = a7r3p_sys5(A7R3P_A7R3A_SYS_WRITE, fd,
                                 (intptr_t)(uintptr_t)(buf + done),
                                 (intptr_t)want, 0, 0);
        if (rc == -(intptr_t)A7R3P_A7R3A_EINTR)
            continue;
        if (rc <= 0 || (uint64_t)rc > (uint64_t)want)
            return -1;
        done += (uint32_t)rc;
    }
    return 0;
}

static int a7r3p_fsync_retry(intptr_t fd)
{
    for (;;) {
        intptr_t rc = a7r3p_sys5(A7R3P_A7R3A_SYS_FSYNC, fd, 0, 0, 0, 0);
        if (rc == -(intptr_t)A7R3P_A7R3A_EINTR)
            continue;
        return rc == 0 ? 0 : -1;
    }
}

static int a7r3p_close_fd(intptr_t fd)
{
    intptr_t rc = a7r3p_sys5(A7R3P_A7R3A_SYS_CLOSE, fd, 0, 0, 0, 0);
    return rc == 0 ? 0 : -1;
}

/* unlink() for a fixed tmpfs path: success or ENOENT are fine; every other
 * return is an error.  Used before O_CREAT|O_EXCL creation (P0 symlink fix). */
static int a7r3p_unlink_optional(const char *path)
{
    intptr_t rc = a7r3p_sys5(A7R3P_A7R3A_SYS_UNLINK, (intptr_t)(uintptr_t)path,
                             0, 0, 0, 0);
    if (rc == 0 || rc == -(intptr_t)A7R3P_A7R3A_ENOENT)
        return 0;
    return -1;
}

/* After the /tmp_bt tmpfs check and before dlopen: arm the addon worker.
 * The addon constructor (local/a7r3a_entry.c) needs /tmp_bt/addon_arm to
 * exist and addon_off/addon_quit to be absent, otherwise dlopen returns a
 * non-NULL handle but no worker starts and no SDK_INSTALL_COMPLETE ever
 * appears.  All three paths are in the already-verified tmpfs. */
static int a7r3p_prepare_addon_gates(void)
{
    intptr_t fd;

    /* Log freshness (P1): remove the old /tmp_bt/addon.log here, after the
     * tmpfs check and before dlopen.  The addon worker's a7r3_log_init()
     * creates the file with O_CREAT|O_TRUNC when it starts.  If the worker
     * never starts / never recreates the log, health_check() sees no log and
     * fails closed instead of passing on a stale SDK_INSTALL_COMPLETE.
     * A failed unlink (other than ENOENT) aborts before dlopen.  This cannot
     * stop an active root process from recreating a log; that race remains a
     * documented residual risk.  The addon.log path is only touched here,
     * after a7r3p_tmp_bt_is_tmpfs() has succeeded. */
    if (a7r3p_unlink_optional(A7R3P_A7R3A_ADDON_LOG) != 0)
        return -1;
    if (a7r3p_unlink_optional(A7R3P_A7R3A_ADDON_OFF) != 0)
        return -1;
    if (a7r3p_unlink_optional(A7R3P_A7R3A_ADDON_QUIT) != 0)
        return -1;
    /* Remove a stale marker too, then create it exclusively (never follow a
     * pre-existing symlink; an EEXIST after unlink is a hard failure). */
    if (a7r3p_unlink_optional(A7R3P_A7R3A_ADDON_ARM) != 0)
        return -1;
    fd = a7r3p_open_retry(A7R3P_A7R3A_ADDON_ARM, A7R3P_A7R3A_STAGE_FLAGS,
                          A7R3P_A7R3A_STAGE_MODE);
    if (fd < 0)
        return -1;
    if (a7r3p_close_fd(fd) != 0)
        return -1;
    return 0;
}

/* ---- ARMED smoke observability marker (RAM /tmp_bt tmpfs only) ---------- */

static uint32_t a7r3p_format_int(char *out, int v)
{
    char tmp[16];
    uint32_t k = 0, n = 0;
    unsigned uv;

    if (v < 0) {
        out[n++] = '-';
        uv = (unsigned)(-(v + 1)) + 1u; /* avoid INT_MIN overflow */
    } else {
        uv = (unsigned)v;
    }
    do {
        tmp[k++] = (char)('0' + (uv % 10u));
        uv /= 10u;
    } while (uv != 0u);
    while (k != 0u)
        out[n++] = tmp[--k];
    return n;
}

static uint32_t a7r3p_buf_puts(char *buf, uint32_t cap, uint32_t n,
                                const char *s)
{
    while (*s != 0 && n < cap)
        buf[n++] = *s++;
    return n;
}

/* Bounded integer append: never writes past cap, even if an earlier
 * a7r3p_buf_puts() already filled the buffer.  The marker writer fails closed
 * (returns -1) if n == cap before touching tmpfs. */
static uint32_t a7r3p_buf_int(char *buf, uint32_t cap, uint32_t n, int v)
{
    char tmp[16];
    uint32_t k = a7r3p_format_int(tmp, v);
    uint32_t i;

    for (i = 0u; i < k && n < cap; i++)
        buf[n++] = tmp[i];
    return n;
}

int a7r3p_a7r3a_write_smoke_result_info(
    int rc, const struct a7r3p_a7r3a_smoke_detail *d)
{
    /* Enlarged from 512: the all-fields marker (existing timing block + the
     * EXEC trigger block, all values at INT32_MIN/MAX width) must fit without
     * truncation.  Every append is bounded (a7r3p_buf_puts/a7r3p_buf_int) and
     * the writer refuses to touch tmpfs if the content did not fit. */
    char buf[2048];
    uint32_t n = 0;
    intptr_t fd;

    if (!d)
        return -1;
    n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                       a7r3p_a7r3a_smoke_prefix_literal);
    n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, rc);
    if (n < (uint32_t)sizeof(buf))
        buf[n++] = '\n';
    if (d->fl4_step != 0u) {
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_fl4_step_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->fl4_step);
        if (n < (uint32_t)sizeof(buf))
            buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_fl4_rc_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->fl4_rc);
        if (n < (uint32_t)sizeof(buf))
            buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_fl4_aux_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->fl4_aux);
        if (n < (uint32_t)sizeof(buf))
            buf[n++] = '\n';
    }
    if (d->ensure_step != 0u) {
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_tmpfs_step_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->ensure_step);
        if (n < (uint32_t)sizeof(buf))
            buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_tmpfs_rc_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->ensure_rc);
        if (n < (uint32_t)sizeof(buf))
            buf[n++] = '\n';
    }
    if (d->init_rounds != 0u || d->init_attempts != 0u ||
        d->init_start_cs != 0u || d->total_ms != 0u) {
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_init_attempts_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->init_attempts);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_init_rounds_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->init_rounds);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_init_light_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->init_light_checks);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_early_attempts_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->early_get_drv_attempts);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_early_ok_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->early_get_drv_ok);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_early_cs_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->early_get_drv_ok_cs);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_init_start_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->init_start_cs);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_init_ready_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->init_ready_cs);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_init_ms_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->init_ms);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_total_ms_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->total_ms);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
    }
    if (d->exec_state != 0u || d->exec_rounds != 0u ||
        d->exec_patch_cs != 0u || d->exec_hit_cs != 0u ||
        d->exec_hit != 0u || d->exec_hit_count != 0u ||
        d->exec_wait_ms != 0u) {
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_exec_state_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->exec_state);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_exec_rounds_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->exec_rounds);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_exec_patch_cs_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->exec_patch_cs);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_exec_hit_cs_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->exec_hit_cs);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_exec_hit_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->exec_hit);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_exec_hit_count_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->exec_hit_count);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_exec_wait_ms_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->exec_wait_ms);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
    }
    if (d->mount_attempted != 0u || d->mount_before != 0u ||
        d->mount_rc != 0 || d->mount_letter != 0u ||
        d->mount_after != 0u || d->mount_after_cs != 0u) {
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_mount_attempted_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->mount_attempted);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_mount_before_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->mount_before);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_mount_rc_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->mount_rc);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_mount_letter_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->mount_letter);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_mount_after_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->mount_after);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_mount_after_cs_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n, (int)d->mount_after_cs);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
    }
    if (d->first_init_fail_detail != 0u || d->first_light_mode != 0u ||
        d->light_mode1_rounds != 0u || d->light_mode2_rounds != 0u) {
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_first_fail_detail_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->first_init_fail_detail);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_first_light_mode_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->first_light_mode);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_light_mode1_rounds_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->light_mode1_rounds);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_light_mode2_rounds_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->light_mode2_rounds);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
    }
    if (d->select_fail_step != 0u || d->acquire_fail_step != 0u ||
        d->acquire_get_drv_rc != 0 || d->acquire_drv_ptr != 0u ||
        d->acquire_mutex_id != 0 || d->acquire_fs_type != 0u ||
        d->acquire_pf != 0u || d->acquire_name_len != 0u ||
        d->acquire_state_word != 0u || d->acquire_ctx_ptr != 0u ||
        d->acquire_lock_poisoned != 0u || d->post_exec_delay_ms != 0u ||
        d->post_exec_delay_rc != 0 || d->acquire_letter != 0u ||
        d->selected_letter != 0u || d->selected_pf != 0u ||
        d->scan_bit_count != 0u || d->scan_mask != 0u) {
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_acq_fail_step_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->acquire_fail_step);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_sel_fail_step_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->select_fail_step);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_acq_get_drv_rc_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->acquire_get_drv_rc);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_acq_drv_ptr_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->acquire_drv_ptr);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_acq_mutex_id_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->acquire_mutex_id);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_acq_fs_type_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->acquire_fs_type);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_acq_pf_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->acquire_pf);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_acq_name_len_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->acquire_name_len);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_acq_state_word_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->acquire_state_word);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_acq_ctx_ptr_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->acquire_ctx_ptr);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_acq_lock_poisoned_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->acquire_lock_poisoned);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_post_exec_delay_ms_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->post_exec_delay_ms);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_post_exec_delay_rc_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->post_exec_delay_rc);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_acq_letter_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->acquire_letter);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_selected_letter_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->selected_letter);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_selected_pf_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->selected_pf);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_scan_bit_count_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->scan_bit_count);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
        n = a7r3p_buf_puts(buf, (uint32_t)sizeof(buf), n,
                           a7r3p_a7r3a_scan_mask_literal);
        n = a7r3p_buf_int(buf, (uint32_t)sizeof(buf), n,
                          (int)d->scan_mask);
        if (n < (uint32_t)sizeof(buf)) buf[n++] = '\n';
    }
    if (n >= (uint32_t)sizeof(buf))
        return -1;

    /* Hard requirement: only after the LAST /tmp_bt mount is confirmed tmpfs. */
    if (!a7r3p_tmp_bt_is_tmpfs())
        return -1;
    if (a7r3p_unlink_optional(A7R3P_A7R3A_SMOKE_RESULT_PATH) != 0)
        return -1;
    fd = a7r3p_open_retry(A7R3P_A7R3A_SMOKE_RESULT_PATH,
                          A7R3P_A7R3A_STAGE_FLAGS, A7R3P_A7R3A_STAGE_MODE);
    if (fd < 0)
        return -1;
    if (a7r3p_write_all_fd(fd, (const uint8_t *)buf, n) != 0) {
        (void)a7r3p_close_fd(fd);
        return -1;
    }
    if (a7r3p_fsync_retry(fd) != 0) {
        (void)a7r3p_close_fd(fd);
        return -1;
    }
    if (a7r3p_close_fd(fd) != 0)
        return -1;
    return 0;
}

int a7r3p_a7r3a_write_smoke_result_detail(int rc, uint32_t fl4_step,
                                          int32_t fl4_rc, uint32_t fl4_aux,
                                          uint32_t ensure_step,
                                          int32_t ensure_rc)
{
    struct a7r3p_a7r3a_smoke_detail d;

    a7r3p_bzero(&d, (uint32_t)sizeof(d));
    d.fl4_step = fl4_step;
    d.fl4_rc = fl4_rc;
    d.fl4_aux = fl4_aux;
    d.ensure_step = ensure_step;
    d.ensure_rc = ensure_rc;
    return a7r3p_a7r3a_write_smoke_result_info(rc, &d);
}

int a7r3p_a7r3a_write_smoke_result(int rc)
{
    return a7r3p_a7r3a_write_smoke_result_detail(rc, 0u, 0, 0u, 0u, 0);
}

/* ---- addon.log health evidence (read-only, tmpfs already confirmed) ----- */

struct a7r3p_addon_log_ctx {
    int complete;
    int abi_seen;
    int abi_ok;
    int fault;
};

static int a7r3p_addon_log_line(void *arg, char *line)
{
    struct a7r3p_addon_log_ctx *c = (struct a7r3p_addon_log_ctx *)arg;

    if (a7r3p_streq(line, "SDK_INSTALL_COMPLETE")) {
        c->complete = 1;
    } else if (a7r3p_prefix(line, "SDK_LUT_ABI=")) {
        c->abi_seen = 1;
        c->abi_ok = a7r3p_streq(line, "SDK_LUT_ABI=0x3");
    } else if (a7r3p_prefix(line, a7r3p_a7r3a_fault_literal)) {
        c->fault = 1;
    }
    return 0;
}

/* Read the WHOLE /tmp_bt/addon.log (bounded) and require:
 *   - a literal SDK_INSTALL_COMPLETE line (terminal addon success marker),
 *   - at least one SDK_LUT_ABI= line and its last value is exactly 0x3,
 *   - no SDK_FAULT line anywhere.
 * Missing log, over-cap log, unreadable/overlong line all fail closed. */
static int a7r3p_addon_log_healthy(void)
{
    struct a7r3p_addon_log_ctx c;
    c.complete = 0;
    c.abi_seen = 0;
    c.abi_ok = 0;
    c.fault = 0;
    if (a7r3p_read_text(A7R3P_A7R3A_ADDON_LOG,
                        A7R3P_A7R3A_ADDON_LOG_MAX_BYTES,
                        a7r3p_addon_log_line, &c) != 0)
        return 0;
    return c.complete && c.abi_seen && c.abi_ok && !c.fault;
}

/* Compare the staged tmpfs file against the verified RAM image, chunk by
 * chunk (4 KiB scratch on stack), and require exact length (no extra byte). */
static int a7r3p_staged_file_equals(const char *path, const uint8_t *want,
                                    uint32_t len)
{
    uint8_t chunk[4096];
    uint8_t extra = 0;
    uint32_t off = 0;
    intptr_t fd = a7r3p_open_retry(path, 0, 0);
    int ok = 0;

    if (fd < 0)
        return 0;
    while (off < len) {
        uint32_t want_n = len - off;
        intptr_t rc;
        if (want_n > (uint32_t)sizeof(chunk))
            want_n = (uint32_t)sizeof(chunk);
        rc = a7r3p_sys5(A7R3P_A7R3A_SYS_READ, fd,
                        (intptr_t)(uintptr_t)chunk, (intptr_t)want_n, 0, 0);
        if (rc == -(intptr_t)A7R3P_A7R3A_EINTR)
            continue;
        if (rc <= 0 || (uint64_t)rc > (uint64_t)want_n)
            goto out;
        if (!a7r3p_memeq(chunk, want + off, (uint32_t)rc))
            goto out;
        off += (uint32_t)rc;
    }
    /* One extra read must report EOF (never accept a longer file). */
    for (;;) {
        intptr_t rc = a7r3p_sys5(A7R3P_A7R3A_SYS_READ, fd,
                                 (intptr_t)(uintptr_t)&extra, 1, 0, 0);
        if (rc == -(intptr_t)A7R3P_A7R3A_EINTR)
            continue;
        if (rc == 0)
            ok = 1;
        break;
    }

out:
    (void)a7r3p_close_fd(fd);
    return ok;
}

int a7r3p_a7r3a_dlopen_plugin(void *ctx, const uint8_t *image, uint32_t len,
                              const uint8_t sha256[32])
{
    struct a7r3p_a7r3a_dev *dev = (struct a7r3p_a7r3a_dev *)ctx;
    uint8_t digest[32];
    uintptr_t base, faddr;
    intptr_t fd = -1;
    void *handle = 0;
    uint32_t i;
    int ok = 0;

    if (!dev || !image || !sha256 || !dev->selected ||
        dev->lock_poisoned || !dev->fl4_verified)
        return -1;
    if (len < A7R3P_PLUGIN_MIN || len > A7R3P_PLUGIN_MAX)
        return -1;
    a7r3p_sha256(image, (size_t)len, digest);
    for (i = 0; i < 32u; i++) {
        if (digest[i] != sha256[i])
            return -1;
    }
    if (!a7r3p_tmp_bt_is_tmpfs())
        return -1;

    /* Break the fixed-path symlink/TOCTOU: remove whatever is at the tmpfs
     * staging name, then create it exclusively (O_CREAT|O_EXCL, never follow
     * a pre-existing symlink).  An unlink failure or EEXIST is fatal. */
    if (a7r3p_unlink_optional(A7R3P_A7R3A_STAGE_PATH) != 0)
        return -1;
    fd = a7r3p_open_retry(A7R3P_A7R3A_STAGE_PATH, A7R3P_A7R3A_STAGE_FLAGS,
                          A7R3P_A7R3A_STAGE_MODE);
    if (fd < 0)
        return -1;
    if (a7r3p_write_all_fd(fd, image, len) != 0)
        goto close_fail;
    if (a7r3p_fsync_retry(fd) != 0)
        goto close_fail;
    if (a7r3p_close_fd(fd) != 0) {
        fd = -1;
        goto fail;
    }
    fd = -1;
    if (!a7r3p_staged_file_equals(A7R3P_A7R3A_STAGE_PATH, image, len))
        goto fail;

    /* Arm the addon worker only now (tmpfs verified, staged file verified).
     * This also unlinks the old addon.log; log_fresh records that proof for
     * health_check(), which refuses to trust a log unless this step happened. */
    if (a7r3p_prepare_addon_gates() != 0)
        goto fail;
    dev->log_fresh = 1;

    /* Re-resolve libdl from a fresh maps snapshot (it may have been mapped
     * after init); require the Thumb code address to be readable. */
    if (!a7r3p_a7r3a_maps_load(&dev->maps))
        goto fail;
    base = dev->maps.libdl_base;
    if (!a7r3p_fn_addr(&dev->maps, base, A7R3P_LIBDL_OFF_DLOPEN, &faddr))
        goto fail;
#ifdef A7R3P_PORT_HOST_TEST
    (void)faddr; /* the host harness verifies base+offset itself */
    handle = a7r3p_port_test_dlopen(base, (uintptr_t)A7R3P_LIBDL_OFF_DLOPEN,
                                    A7R3P_A7R3A_STAGE_PATH, A7R3P_RTLD_NOW);
#else
    {
        a7r3p_dlopen_fn fn = (a7r3p_dlopen_fn)faddr;
        handle = fn(A7R3P_A7R3A_STAGE_PATH, A7R3P_RTLD_NOW);
    }
#endif
    if (!handle)
        goto fail;
    dev->plugin_handle = handle;
    ok = 1;
    goto fail;

close_fail:
    if (fd >= 0)
        (void)a7r3p_close_fd(fd);

fail:
    return ok ? 0 : -1;
}

/* ----------------------------------------------------- grace / health ------ */

struct a7r3p_ts {
    int32_t tv_sec;
    int32_t tv_nsec;
};

#ifndef A7R3P_GRACE_POLL_MS
#define A7R3P_GRACE_POLL_MS 200u
#endif
#ifndef A7R3P_GRACE_STABLE_MS
#define A7R3P_GRACE_STABLE_MS 3000u
#endif

/* Exact nanosleep with EINTR remainder handling (fixed-duration grace and
 * the post-init poll sleep share this). */
static int a7r3p_sleep_ms_exact(uint32_t ms)
{
    struct a7r3p_ts req, rem;

    req.tv_sec = (int32_t)(ms / 1000u);
    req.tv_nsec = (int32_t)((ms % 1000u) * 1000000u);
    for (;;) {
        intptr_t rc;
        rem.tv_sec = 0;
        rem.tv_nsec = 0;
        rc = a7r3p_sys5(A7R3P_A7R3A_SYS_NANOSLEEP,
                        (intptr_t)(uintptr_t)&req,
                        (intptr_t)(uintptr_t)&rem, 0, 0, 0);
        if (rc == 0)
            return 0;
        if (rc != -(intptr_t)A7R3P_A7R3A_EINTR)
            return -1;
        if (rem.tv_sec < 0 || rem.tv_nsec < 0 || rem.tv_nsec >= 1000000000)
            return -1;
        req = rem; /* kernel-supplied remainder; never shorten the wait */
        if (req.tv_sec == 0 && req.tv_nsec == 0)
            return 0;
    }
}

/* Pure no-Fsys post-EXEC grace delay: nanosleep only (EINTR remainder is
 * handled by a7r3p_sleep_ms_exact).  No maps read, no Fsys call, no SD or
 * lock access, no dev state touched.  The ARMED glue calls this once AFTER
 * the EXEC hit and BEFORE the single try_init_once, so the UI callback /
 * whatever lock it held can finish without our polling touching Fsys. */
int a7r3p_a7r3a_post_exec_delay(uint32_t ms)
{
    if (ms == 0u)
        return 0;
    return a7r3p_sleep_ms_exact(ms) == 0 ? 0 : -1;
}

int a7r3p_a7r3a_grace_wait(void *ctx, uint32_t ms)
{
    struct a7r3p_a7r3a_dev *dev = (struct a7r3p_a7r3a_dev *)ctx;
    uint32_t waited = 0u, healthy_since = 0u;
    int healthy = 0;

    /* Fixed-duration grace for unit tests / short boot grace_ms and for any
     * dev not actually carrying a fresh dlopen'd plugin.  The real boot path
     * passes grace_ms=30000 with plugin_handle/log_fresh set: poll the log's
     * strict health evidence every 200 ms and return early only after it has
     * stayed healthy continuously for 3000 ms.  Max remains the caller's ms
     * (30 s); timeout returns -1 (FAIL_GRACE) rather than risking OK without
     * the stability soak.  health_check() still rechecks everything strictly
     * before STATE OK is written. */
    if (!dev || !dev->selected || dev->lock_poisoned || !dev->fl4_verified ||
        !dev->plugin_handle || !dev->log_fresh ||
        ms < A7R3P_GRACE_STABLE_MS + A7R3P_GRACE_POLL_MS)
        return a7r3p_sleep_ms_exact(ms);

    while (waited < ms) {
        uint32_t step = A7R3P_GRACE_POLL_MS;
        if (step > ms - waited)
            step = ms - waited;
        if (a7r3p_sleep_ms_exact(step) != 0)
            return -1;
        waited += step;
        if (a7r3p_addon_log_healthy()) {
            if (!healthy) {
                healthy = 1;
                healthy_since = waited;
            }
            if (waited - healthy_since >= A7R3P_GRACE_STABLE_MS)
                return 0;
        } else {
            healthy = 0;
            healthy_since = 0u;
        }
    }
    return -1; /* grace timeout: no stable 3 s window -> no OK */
}

int a7r3p_a7r3a_health_check(void *ctx)
{
    struct a7r3p_a7r3a_dev *dev = (struct a7r3p_a7r3a_dev *)ctx;
    intptr_t rc;

    if (!dev || !dev->selected || dev->lock_poisoned || !dev->fl4_verified ||
        !dev->plugin_handle)
        return -1;
    /* Log freshness: only accept addon.log after this load's dlopen path
     * unlinked the previous log (log_fresh).  Without that proof an old
     * SDK_INSTALL_COMPLETE would pass forever. */
    if (!dev->log_fresh)
        return -1;
    /* Read addon.log only after confirming /tmp_bt is still a tmpfs. */
    if (!a7r3p_tmp_bt_is_tmpfs())
        return -1;
    rc = a7r3p_sys5(A7R3P_A7R3A_SYS_WRITE,
                    (intptr_t)A7R3P_A7R3A_FD_ABI, 0, 0, 0, 0);
    if (rc != A7R3P_A7R3A_ABI_EXPECTED)
        return -1;
    rc = a7r3p_sys5(A7R3P_A7R3A_SYS_WRITE,
                    (intptr_t)A7R3P_A7R3A_FD_STAT, 0, 0, 0, 0);
    if (rc != 0)
        return -1;
    /* The addon constructor creates a worker asynchronously.  A non-NULL
     * dlopen handle is NOT proof it ran: require its own terminal markers. */
    if (!a7r3p_addon_log_healthy())
        return -1;
    return 0;
}

/* --------------------------------------------------------------- wiring ---- */

int a7r3p_a7r3a_make_port(struct a7r3p_a7r3a_dev *dev,
                          struct a7r3p_port *port)
{
    if (!dev || !port)
        return 0;
    a7r3p_bzero(port, (uint32_t)sizeof(*port));
    port->ctx = dev;
    port->drive_is_allowed = a7r3p_a7r3a_drive_is_allowed;
    port->sd_available = a7r3p_a7r3a_sd_available;
    port->path_exists = a7r3p_a7r3a_path_exists;
    port->read_file = a7r3p_a7r3a_read_file;
    port->write_file = a7r3p_a7r3a_write_file;
    port->load_fl4 = a7r3p_a7r3a_load_fl4;
    port->dlopen_plugin = a7r3p_a7r3a_dlopen_plugin;
    port->grace_wait = a7r3p_a7r3a_grace_wait;
    port->health_check = a7r3p_a7r3a_health_check;
    port->event = 0; /* no logging implemented (only verified tmpfs allowed) */
    return 1;
}

#ifdef __cplusplus
}
#endif
