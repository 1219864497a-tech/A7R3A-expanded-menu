/* A7R3A auto-preload entry: OFFLINE SKELETON ONLY.  Never installed on /etc.
 *
 * Two compile modes, both freestanding (no libc, no malloc, no PLT):
 *
 *   default:                    constructor checks /proc/self/comm == "im.elf"
 *                               with raw ARM EABI syscalls and returns.  It has
 *                               no other code path and no external calls.
 *   -DA7R3P_PRELOAD_ENABLE_WORKER=1:
 *                               for im.elf only, start ONE worker (weak
 *                               pthread_create, the R3-style weak-symbol
 *                               trick), wait a fixed delay, then call
 *                               a7r3p_device_attempt().  That function is a
 *                               stub in this prototype: the SD/Fsys/state/FL4/
 *                               dlopen port is intentionally NOT implemented
 *                               here and must be independently reviewed.
 *
 * Why this shape:
 *   - /etc/ld.so.preload loads a DSO into every dynamic process.  Only
 *     im.elf may proceed past the strict comm check; everything else is a
 *     read-only /proc/self/comm probe followed by return.
 *   - No R3 viewUnified2 vtable / CertificationLogo offsets are used.  The
 *     worker is started from the constructor and waits on time only.
 *   - The default build has no undefined symbols at all.  The worker build
 *     has only one weak undefined symbol (pthread_create) and no call into
 *     dlopen/libInfraFsys/libInfraMediaCommon.
 */
#include <stddef.h>
#include <stdint.h>

#ifndef A7R3P_PRELOAD_ENABLE_WORKER
#define A7R3P_PRELOAD_ENABLE_WORKER 0
#endif

/* Unvalidated timing heuristic: wait before touching SD/loader infrastructure
 * from the im.elf constructor worker.  The real value must be measured on the
 * camera before this is ever enabled. */
#ifndef A7R3P_PRELOAD_WAIT_MS
#define A7R3P_PRELOAD_WAIT_MS 20000u
#endif

/* ARM EABI (A7R3A Linux 3.0.27) syscall numbers, same as build/src/core/a7r3_sys.c */
#define A7R3P_SYS_READ       3
#define A7R3P_SYS_OPEN       5
#define A7R3P_SYS_CLOSE      6
#define A7R3P_SYS_NANOSLEEP  162
#define A7R3P_EINTR          4

static long a7r3p_sys2(long nr, long a1, long a2)
{
    register long r7 __asm__("r7") = nr;
    register long r0 __asm__("r0") = a1;
    register long r1 __asm__("r1") = a2;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1) : "memory");
    return r0;
}

static long a7r3p_sys3(long nr, long a1, long a2, long a3)
{
    register long r7 __asm__("r7") = nr;
    register long r0 __asm__("r0") = a1;
    register long r1 __asm__("r1") = a2;
    register long r2 __asm__("r2") = a3;
    __asm__ volatile("svc #0"
                     : "+r"(r0)
                     : "r"(r7), "r"(r1), "r"(r2)
                     : "memory");
    return r0;
}

static int a7r3p_bytes_eq(const char *a, const char *b, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

/* Strict comm comparison.  /proc/self/comm normally has a trailing newline;
 * exactly "im.elf" or "im.elf\n" are accepted, nothing else (a prefix match
 * would accept e.g. "im.elf.foo"). */
__attribute__((noinline, used))
static int a7r3p_comm_is_im(void)
{
    char buf[16];
    long fd, n;

    fd = a7r3p_sys3(A7R3P_SYS_OPEN, (long)(uintptr_t)"/proc/self/comm", 0, 0);
    if (fd < 0)
        return 0;
    n = a7r3p_sys3(A7R3P_SYS_READ, fd, (long)(uintptr_t)buf, (long)sizeof(buf));
    (void)a7r3p_sys2(A7R3P_SYS_CLOSE, fd, 0);
    if (n == 6 && a7r3p_bytes_eq(buf, "im.elf", 6u))
        return 1;
    if (n == 7 && a7r3p_bytes_eq(buf, "im.elf\n", 7u))
        return 1;
    return 0;
}

#if A7R3P_PRELOAD_ENABLE_WORKER
extern int pthread_create(unsigned long *tid, const void *attr,
                          void *(*fn)(void *), void *arg)
    __attribute__((weak));

static volatile unsigned a7r3p_worker_started;

/* Return 0 only after the full requested duration.  On EINTR, continue with
 * the kernel-supplied remaining time (req = rem); never shorten the wait. */
static int a7r3p_sleep_ms(unsigned ms)
{
    struct { int tv_sec; int tv_nsec; } req, rem;
    req.tv_sec = (int)(ms / 1000u);
    req.tv_nsec = (int)((ms % 1000u) * 1000000u);
    for (;;) {
        long rc = a7r3p_sys2(A7R3P_SYS_NANOSLEEP, (long)(uintptr_t)&req,
                             (long)(uintptr_t)&rem);
        if (rc == 0)
            return 0;
        if (rc != -(long)A7R3P_EINTR)
            return -1;
        req = rem;                 /* interrupted: only the remainder is left */
    }
}

#ifndef A7R3P_PRELOAD_EXTERNAL_DEVICE_PORT
/* TODO(device port, NOT implemented here): after the wait, confirm the SD
 * DISABLE marker first, then run the reviewed policy core:
 *   - libInfraFsys drive lookup: only /dev/mmc* and PRFILE/FAT;
 *     never /dev/nflash*, never a partition table;
 *   - SD read: SLOT_A/B manifests, payload caps, SHA-256, ELF checks;
 *   - SD write+fsync+readback STATE.BIN=TRYING before any risky action;
 *   - init_module(FL4 ABI 3) + raw write(0x7E5F) ABI probe;
 *   - verify /tmp_bt is tmpfs, stage plugin there, dlopen via
 *     libdl-2.11.2.so + 0xBB1 RTLD_NOW;
 *   - 30 s grace, then STATE.BIN=OK; any failure leaves TRYING, no retry.
 * Returning -38 (ENOSYS) is the entire prototype behavior. */
int a7r3p_device_attempt(void)
{
    return -38;
}
#else
extern int a7r3p_device_attempt(void) __attribute__((weak));
#endif

static void *a7r3p_worker(void *arg)
{
    (void)arg;
    /* WAIT: fixed delay from constructor time.  This is NOT the R3
     * viewUnified2/vtable trigger and it is not a readiness proof. */
    if (a7r3p_sleep_ms(A7R3P_PRELOAD_WAIT_MS) != 0)
        return (void *)0;
    if (!a7r3p_comm_is_im())
        return (void *)0;
#ifdef A7R3P_PRELOAD_EXTERNAL_DEVICE_PORT
    if (a7r3p_device_attempt)
        (void)a7r3p_device_attempt();
#else
    (void)a7r3p_device_attempt();
#endif
    return (void *)0;
}
#endif /* A7R3P_PRELOAD_ENABLE_WORKER */

__attribute__((constructor, used))
static void a7r3p_preload_ctor(void)
{
    /* FIRST AND ONLY gate: every other process returns right here, having
     * made three read-only syscalls at most (open/read/close of
     * /proc/self/comm) and no writes. */
    if (!a7r3p_comm_is_im())
        return;

#if A7R3P_PRELOAD_ENABLE_WORKER
    {
        unsigned long tid = 0;
        int (*volatile create_fn)(unsigned long *, const void *,
                                  void *(*)(void *), void *) = pthread_create;

        if (!create_fn)
            return;
        if (__atomic_exchange_n(&a7r3p_worker_started, 1u,
                                __ATOMIC_ACQ_REL) != 0u)
            return;
        if (create_fn(&tid, (const void *)0, a7r3p_worker, (void *)0) != 0) {
            __atomic_store_n(&a7r3p_worker_started, 0u, __ATOMIC_RELEASE);
            return;
        }
    }
#endif
    /* Default (gate-only) build ends here. */
}
