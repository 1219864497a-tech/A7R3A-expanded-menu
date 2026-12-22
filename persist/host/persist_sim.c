/* Host-only simulator for persist/persist_policy.c.
 *
 *   persist_sim --sd DIR [--no-sd] [--fl4-fail] [--dlopen-fail]
 *               [--crash-before-ok] [--crash-in-fl4] [--twice] [--race]
 *               [--disable-during-grace] [--grace-ms MS] [--grace-fail]
 *               [--health-fail] [--drive-denied]
 *               [--drive-name DEV --drive-fs N]
 *   persist_sim --gate DEVICE FS_TYPE
 *   persist_sim --sha256 FILE
 *
 * DIR is the fake SD's A7R3EXT\PERSIST directory (the on-disk file names).
 * Every process invocation is one simulated boot.  This is an OFFLINE test
 * tool: it never opens a camera, a block device or /tmp on a device.
 *
 * --grace-ms is a real, monotonic-clock-timed wait (default 30000 ms, exactly
 * the policy default).  Tests pass a short nonzero value and verify that
 * GRACE_END_US - GRACE_START_US >= grace_ms * 1000 and that RESULT OK comes
 * only afterwards.  A zero value in the policy struct means "use the
 * A7R3P_GRACE_MS default", NOT zero wait.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>
#endif

#include "persist_policy.h"
#include "sha256.h"

struct sim {
    const char *dir;
    int no_sd;
    int fl4_fail;
    int dlopen_fail;
    int crash_before_ok;
    int crash_in_fl4;
    int disable_during_grace;
    int grace_fail;
    int health_fail;
    int drive_denied;
    int have_drive;
    const char *drive_name;
    uint32_t drive_fs;
    int calls_fl4;
    int calls_dlopen;
};

static int sim_path(const struct sim *s, const char *name, char *out,
                    size_t cap)
{
    int n = snprintf(out, cap, "%s/%s", s->dir, name);
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

static uint64_t sim_now_us(void)
{
#ifdef _WIN32
    LARGE_INTEGER freq, counter;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&counter);
    if (freq.QuadPart <= 0)
        return 0;
    return (uint64_t)((double)counter.QuadPart * 1000000.0 /
                      (double)freq.QuadPart);
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
#endif
}

/* Real wait for at least ms milliseconds.  The remaining time is recomputed
 * from the monotonic target after every EINTR/short sleep, so the function
 * never returns success early. */
static int sim_wait_ms_exact(uint32_t ms)
{
    uint64_t target = sim_now_us() + (uint64_t)ms * 1000u;
    for (;;) {
        uint64_t now = sim_now_us();
        uint64_t rem;
        if (now >= target)
            return 0;
        rem = target - now;
#ifdef _WIN32
        {
            DWORD sleep_ms = (DWORD)((rem + 999u) / 1000u);
            if (sleep_ms == 0)
                sleep_ms = 1;
            Sleep(sleep_ms);
        }
#else
        {
            struct timespec ts;
            ts.tv_sec = (time_t)(rem / 1000000u);
            ts.tv_nsec = (long)((rem % 1000000u) * 1000u);
            if (nanosleep(&ts, NULL) != 0 && errno != EINTR)
                return -1;
            /* EINTR: loop and sleep only the remaining time to target. */
        }
#endif
    }
}

static int sim_drive_is_allowed(void *ctx)
{
    struct sim *s = (struct sim *)ctx;

    if (s->drive_denied)
        return 0;
    if (s->have_drive) {
        /* Let the real whitelist in persist_format.c decide.  The default
         * FAT value is an unconfirmed sentinel, so this denies everything
         * until a real value is filled in. */
        return a7r3p_drive_allowed(s->drive_name,
                                   (uint32_t)strlen(s->drive_name),
                                   s->drive_fs) ? 1 : 0;
    }
    /* Harness test double: pretend the not-implemented device port already
     * accepted an SD/MMC PRFILE drive.  Gate tests use --drive-name/--drive-fs
     * or --drive-denied instead of this default. */
    return 1;
}

static int sim_sd_available(void *ctx)
{
    struct sim *s = (struct sim *)ctx;
    return s->no_sd ? 0 : 1;
}

static int sim_path_exists(void *ctx, const char *name)
{
    struct sim *s = (struct sim *)ctx;
    char path[1024];
    FILE *f;

    if (sim_path(s, name, path, sizeof(path)) != 0)
        return -1;
    f = fopen(path, "rb");
    if (!f)
        return (errno == ENOENT) ? 0 : -1;
    fclose(f);
    return 1;                      /* content and size do not matter */
}

static int sim_read_file(void *ctx, const char *name, uint8_t *buf,
                         uint32_t cap, uint32_t *out_len)
{
    struct sim *s = (struct sim *)ctx;
    char path[1024];
    FILE *f;
    long size;
    size_t got;

    *out_len = 0;
    if (sim_path(s, name, path, sizeof(path)) != 0)
        return A7R3P_FILE_ERROR;
    f = fopen(path, "rb");
    if (!f)
        return (errno == ENOENT) ? A7R3P_FILE_MISSING : A7R3P_FILE_ERROR;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return A7R3P_FILE_ERROR;
    }
    size = ftell(f);
    if (size < 0 || (unsigned long)size > (unsigned long)cap) {
        fclose(f);
        return A7R3P_FILE_ERROR;   /* never silently truncate */
    }
    rewind(f);
    got = fread(buf, 1, (size_t)size, f);
    if (fclose(f) != 0 || got != (size_t)size)
        return A7R3P_FILE_ERROR;
    *out_len = (uint32_t)size;
    return A7R3P_FILE_OK;
}

static int sim_write_file(void *ctx, const char *name, const uint8_t *buf,
                          uint32_t len)
{
    struct sim *s = (struct sim *)ctx;
    char path[1024];
    FILE *f;
    size_t put;
    int rc = 0;

    if (sim_path(s, name, path, sizeof(path)) != 0)
        return -1;
    f = fopen(path, "wb");
    if (!f)
        return -1;
    put = fwrite(buf, 1, (size_t)len, f);
    if (put != (size_t)len || fflush(f) != 0)
        rc = -1;
#ifdef _WIN32
    if (rc == 0 && _commit(_fileno(f)) != 0)
        rc = -1;
#else
    if (rc == 0 && fsync(fileno(f)) != 0)
        rc = -1;
#endif
    if (fclose(f) != 0)
        rc = -1;
    return rc;
}

static int sim_load_fl4(void *ctx, const uint8_t *image, uint32_t len,
                        const uint8_t sha256[32])
{
    struct sim *s = (struct sim *)ctx;
    (void)image;
    (void)sha256;
    s->calls_fl4++;
    printf("CALL load_fl4 len=%u\n", len);
    if (s->crash_in_fl4) {
        fflush(stdout);
        _exit(96);
    }
    return s->fl4_fail ? -1 : 0;
}

static int sim_dlopen_plugin(void *ctx, const uint8_t *image, uint32_t len,
                             const uint8_t sha256[32])
{
    struct sim *s = (struct sim *)ctx;
    (void)image;
    (void)sha256;
    s->calls_dlopen++;
    printf("CALL dlopen len=%u\n", len);
    return s->dlopen_fail ? -1 : 0;
}

static int sim_grace_wait(void *ctx, uint32_t ms)
{
    struct sim *s = (struct sim *)ctx;
    unsigned long long t0, t1;

    printf("WAIT grace_ms=%u\n", ms);
    t0 = (unsigned long long)sim_now_us();
    printf("GRACE_START_US=%llu\n", t0);
    if (s->crash_before_ok) {
        fflush(stdout);
        _exit(97);                 /* power loss before state=OK is written */
    }
    if (s->disable_during_grace) {
        char path[1024];
        FILE *f;
        if (sim_path(s, A7R3P_NAME_DISABLE, path, sizeof(path)) == 0) {
            f = fopen(path, "wb");
            if (f)
                fclose(f);
        }
        s->disable_during_grace = 0;
    }
    if (s->grace_fail)
        return -1;
    if (sim_wait_ms_exact(ms) != 0)
        return -1;
    t1 = (unsigned long long)sim_now_us();
    printf("GRACE_END_US=%llu\n", t1);
    return 0;
}

static int sim_health_check(void *ctx)
{
    struct sim *s = (struct sim *)ctx;
    printf("CALL health_check\n");
    return s->health_fail ? -1 : 0;
}

static void sim_event(void *ctx, const char *text)
{
    (void)ctx;
    printf("EVENT %s\n", text);
}

static int do_sha256(const char *path)
{
    FILE *f = fopen(path, "rb");
    a7r3p_sha256_ctx ctx;
    uint8_t buf[4096];
    uint8_t out[32];
    size_t n;
    unsigned i;

    if (!f) {
        fprintf(stderr, "cannot open %s\n", path);
        return 2;
    }
    a7r3p_sha256_init(&ctx);
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        a7r3p_sha256_update(&ctx, buf, n);
    fclose(f);
    a7r3p_sha256_final(&ctx, out);
    for (i = 0; i < 32u; i++)
        printf("%02x", out[i]);
    printf("\n");
    return 0;
}

/* ---- optional concurrent-call test (same boot object, two OS threads) ---- */
struct race_arg {
    struct a7r3p_port *port;
    struct a7r3p_boot *boot;
    int result;
};

static int g_race_ready;
static int g_race_go;

static void race_body(struct race_arg *a)
{
    __atomic_add_fetch(&g_race_ready, 1, __ATOMIC_ACQ_REL);
    while (__atomic_load_n(&g_race_go, __ATOMIC_ACQUIRE) == 0) {
#ifdef _WIN32
        Sleep(0);
#else
        sched_yield();
#endif
    }
    a->result = a7r3p_boot(a->boot, a->port);
}

#ifdef _WIN32
static DWORD WINAPI race_thread(LPVOID p)
{
    race_body((struct race_arg *)p);
    return 0;
}
#else
static void *race_thread(void *p)
{
    race_body((struct race_arg *)p);
    return (void *)0;
}
#endif

static int run_race(struct a7r3p_port *port, struct a7r3p_boot *boot)
{
    struct race_arg args[2];
    int i;

    memset(args, 0, sizeof(args));
    for (i = 0; i < 2; i++) {
        args[i].port = port;
        args[i].boot = boot;
        args[i].result = -1;
    }
#ifdef _WIN32
    {
        HANDLE th[2];
        for (i = 0; i < 2; i++) {
            th[i] = CreateThread(NULL, 0, race_thread, &args[i], 0, NULL);
            if (!th[i])
                return 2;
        }
        while (__atomic_load_n(&g_race_ready, __ATOMIC_ACQUIRE) < 2)
            Sleep(0);
        __atomic_store_n(&g_race_go, 1, __ATOMIC_RELEASE);
        WaitForMultipleObjects(2, th, TRUE, INFINITE);
        for (i = 0; i < 2; i++)
            CloseHandle(th[i]);
    }
#else
    {
        pthread_t th[2];
        for (i = 0; i < 2; i++) {
            if (pthread_create(&th[i], NULL, race_thread, &args[i]) != 0)
                return 2;
        }
        while (__atomic_load_n(&g_race_ready, __ATOMIC_ACQUIRE) < 2)
            sched_yield();
        __atomic_store_n(&g_race_go, 1, __ATOMIC_RELEASE);
        for (i = 0; i < 2; i++)
            pthread_join(th[i], NULL);
    }
#endif
    printf("RACE_RESULT1 %s\n", a7r3p_result_name(args[0].result));
    printf("RACE_RESULT2 %s\n", a7r3p_result_name(args[1].result));
    return 0;
}

static void usage(void)
{
    fprintf(stderr,
            "usage: persist_sim --sd DIR [--no-sd] [--fl4-fail] [--dlopen-fail]\n"
            "                   [--crash-before-ok] [--crash-in-fl4] [--twice] [--race]\n"
            "                   [--disable-during-grace] [--grace-ms MS] [--grace-fail]\n"
            "                   [--health-fail] [--drive-denied]\n"
            "                   [--drive-name DEV --drive-fs N]\n"
            "       persist_sim --gate DEVICE FS_TYPE\n"
            "       persist_sim --sha256 FILE\n");
}

int main(int argc, char **argv)
{
    struct sim sim;
    struct a7r3p_port port;
    struct a7r3p_boot boot;
    const char *gate_dev = NULL;
    const char *sha_file = NULL;
    uint32_t gate_fs = 0;
    uint32_t grace_override = 0;
    int twice = 0;
    int race = 0;
    int i;
    int r;

    memset(&sim, 0, sizeof(sim));
    memset(&port, 0, sizeof(port));
    memset(&boot, 0, sizeof(boot));
    setvbuf(stdout, NULL, _IONBF, 0);

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--sd") == 0 && i + 1 < argc) {
            sim.dir = argv[++i];
        } else if (strcmp(a, "--no-sd") == 0) {
            sim.no_sd = 1;
        } else if (strcmp(a, "--fl4-fail") == 0) {
            sim.fl4_fail = 1;
        } else if (strcmp(a, "--dlopen-fail") == 0) {
            sim.dlopen_fail = 1;
        } else if (strcmp(a, "--crash-before-ok") == 0) {
            sim.crash_before_ok = 1;
        } else if (strcmp(a, "--crash-in-fl4") == 0) {
            sim.crash_in_fl4 = 1;
        } else if (strcmp(a, "--disable-during-grace") == 0) {
            sim.disable_during_grace = 1;
        } else if (strcmp(a, "--grace-ms") == 0 && i + 1 < argc) {
            grace_override = (uint32_t)strtoul(argv[++i], NULL, 0);
        } else if (strcmp(a, "--grace-fail") == 0) {
            sim.grace_fail = 1;
        } else if (strcmp(a, "--health-fail") == 0) {
            sim.health_fail = 1;
        } else if (strcmp(a, "--drive-denied") == 0) {
            sim.drive_denied = 1;
        } else if (strcmp(a, "--drive-name") == 0 && i + 1 < argc) {
            sim.drive_name = argv[++i];
            sim.have_drive = 1;
        } else if (strcmp(a, "--drive-fs") == 0 && i + 1 < argc) {
            sim.drive_fs = (uint32_t)strtoul(argv[++i], NULL, 0);
            sim.have_drive = 1;
        } else if (strcmp(a, "--twice") == 0) {
            twice = 1;
        } else if (strcmp(a, "--race") == 0) {
            race = 1;
        } else if (strcmp(a, "--gate") == 0 && i + 2 < argc) {
            gate_dev = argv[++i];
            gate_fs = (uint32_t)strtoul(argv[++i], NULL, 0);
        } else if (strcmp(a, "--sha256") == 0 && i + 1 < argc) {
            sha_file = argv[++i];
        } else {
            usage();
            return 2;
        }
    }

    if (gate_dev) {
        int name_ok = a7r3p_device_name_allowed(gate_dev,
                                                (uint32_t)strlen(gate_dev));
        int allow = a7r3p_drive_allowed(gate_dev,
                                        (uint32_t)strlen(gate_dev), gate_fs);
        printf("NAME %s\n", name_ok ? "ALLOW" : "DENY");
        printf("GATE %s\n", allow ? "ALLOW" : "DENY");
        return 0;
    }
    if (sha_file)
        return do_sha256(sha_file);
    if (!sim.dir) {
        usage();
        return 2;
    }

    port.ctx = &sim;
    port.drive_is_allowed = sim_drive_is_allowed;
    port.sd_available = sim_sd_available;
    port.path_exists = sim_path_exists;
    port.read_file = sim_read_file;
    port.write_file = sim_write_file;
    port.load_fl4 = sim_load_fl4;
    port.dlopen_plugin = sim_dlopen_plugin;
    port.grace_wait = sim_grace_wait;
    port.health_check = sim_health_check;
    port.event = sim_event;
    boot.grace_ms = grace_override;

    if (race) {
        r = run_race(&port, &boot);
        if (r != 0)
            return r;
        printf("COUNTS fl4=%d dlopen=%d\n", sim.calls_fl4, sim.calls_dlopen);
        return 0;
    }

    r = a7r3p_boot(&boot, &port);
    printf("RESULT %s\n", a7r3p_result_name(r));
    if (twice) {
        r = a7r3p_boot(&boot, &port);
        printf("RESULT2 %s\n", a7r3p_result_name(r));
    }
    printf("COUNTS fl4=%d dlopen=%d\n", sim.calls_fl4, sim.calls_dlopen);
    return 0;
}
