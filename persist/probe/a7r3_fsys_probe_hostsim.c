/* a7r3_fsys_probe_hostsim.c - HOST-ONLY simulator for the probe core.
 *
 * Compiled and executed on the PC by tests/test_persist_probe.py only.  It
 * includes the real persist/probe/a7r3_fsys_probe.c with A7R3_PROBE_HOST so
 * the maps parser, field checks, output formatting, find loop and
 * try/finally unlock shape are the same source that is built for ARM.
 *
 * It fakes syscalls (only /proc/self/maps can be opened, writes only to fd 1)
 * and fake Fsys entry points backed by a synthetic driver object.  The
 * synthetic driver is NOT an A7R3A fact: names/types are test values only.
 * This file is never compiled into the ARM artifacts.
 */
#define A7R3_PROBE_HOST 1
#include "a7r3_fsys_probe.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------ fake kernel -- */

static char g_stdout[65536];
static size_t g_stdout_len;
static const char *g_maps_text = "";
static size_t g_maps_len, g_maps_off;
static const char *g_mounts_text = "";
static size_t g_mounts_len, g_mounts_off;
static char g_result_bytes[65536];
static size_t g_result_len;
static int g_result_exists;
static unsigned g_other_open_calls, g_read_calls, g_close_calls, g_write_calls;
static unsigned g_bad_write_fd, g_exit_calls;
static unsigned g_bad_unlink_calls, g_fd1_write_calls, g_result_write_calls;
static unsigned g_result_open_calls, g_result_unlink_calls;
static unsigned g_syscall_mask;
static int g_exit_code = -1;
static unsigned g_unlock_calls;                 /* written by fake unlock below */
static unsigned g_writes_before_unlock, g_writes_after_unlock;
static unsigned g_first_write_unlock_calls = 0xFFFFFFFFu;

#define SIM_MOUNTS_PATH "/proc/mounts"
#define SIM_RESULT_PATH "/tmp_bt/a7r3_fsys_probe_result.txt"

intptr_t a7r3_probe_host_syscall(long nr, intptr_t a, intptr_t b, intptr_t c)
{
    switch (nr) {
    case PR_SYS_OPEN: {
        const char *path = (const char *)(uintptr_t)a;
        g_syscall_mask |= 1u << PR_SYS_OPEN;
        if (strcmp(path, PR_MAPS_PATH) == 0) {
            g_maps_off = 0;
            return 7;
        }
        if (strcmp(path, SIM_MOUNTS_PATH) == 0) {
            g_mounts_off = 0;
            return 8;
        }
#ifdef PR_DSO_FILE_OUTPUT
        if (strcmp(path, SIM_RESULT_PATH) == 0) {
            /* The DSO build must use O_WRONLY|O_CREAT|O_EXCL (193) and only
             * after unlink of the same fixed path. */
            if (b != 193) {
                g_bad_write_fd++;
                return -22;
            }
            if (g_result_exists)
                return -17; /* EEXIST: O_EXCL */
            g_result_exists = 1;
            g_result_len = 0;
            g_result_open_calls++;
            return 9;
        }
#endif
        g_other_open_calls++;
        return -2;
    }
    case PR_SYS_READ: {
        size_t n;
        g_syscall_mask |= 1u << PR_SYS_READ;
        if (a == 7) {
            n = (size_t)c;
            if (n > g_maps_len - g_maps_off)
                n = g_maps_len - g_maps_off;
            if (n != 0)
                memcpy((void *)(uintptr_t)b, g_maps_text + g_maps_off, n);
            g_maps_off += n;
            g_read_calls++;
            return (intptr_t)n;
        }
        if (a == 8) {
            n = (size_t)c;
            if (n > g_mounts_len - g_mounts_off)
                n = g_mounts_len - g_mounts_off;
            if (n != 0)
                memcpy((void *)(uintptr_t)b, g_mounts_text + g_mounts_off, n);
            g_mounts_off += n;
            g_read_calls++;
            return (intptr_t)n;
        }
        g_other_open_calls++;
        return -9;
    }
    case PR_SYS_WRITE: {
        size_t n;
        g_syscall_mask |= 1u << PR_SYS_WRITE;
        n = (size_t)c;
        if (a == 1) {
            if (g_stdout_len + n > sizeof(g_stdout))
                return -5;
            memcpy(g_stdout + g_stdout_len, (const void *)(uintptr_t)b, n);
            g_stdout_len += n;
            g_fd1_write_calls++;
        } else if (a == 9) {
#ifdef PR_DSO_FILE_OUTPUT
            if (g_result_len + n > sizeof(g_result_bytes))
                return -5;
            memcpy(g_result_bytes + g_result_len, (const void *)(uintptr_t)b, n);
            g_result_len += n;
            g_result_write_calls++;
#else
            g_bad_write_fd++;
            return -9;
#endif
        } else {
            g_bad_write_fd++;
            return -9;
        }
        g_write_calls++;
        if (g_first_write_unlock_calls == 0xFFFFFFFFu)
            g_first_write_unlock_calls = g_unlock_calls;
        if (g_unlock_calls == 0)
            g_writes_before_unlock++;
        else
            g_writes_after_unlock++;
        return (intptr_t)n;
    }
    case PR_SYS_CLOSE:
        g_syscall_mask |= 1u << PR_SYS_CLOSE;
        g_close_calls++;
        return 0;
    case PR_SYS_UNLINK: {
        const char *path = (const char *)(uintptr_t)a;
        g_syscall_mask |= 1u << PR_SYS_UNLINK;
        if (strcmp(path, SIM_RESULT_PATH) != 0) {
            g_bad_unlink_calls++;
            return -13;
        }
        g_result_unlink_calls++;
        if (g_result_exists) {
            g_result_exists = 0;
            g_result_len = 0;
            return 0;
        }
        return -2; /* ENOENT */
    }
    case PR_SYS_EXIT:
        g_exit_calls++;
        g_exit_code = (int)a;
        return 0;
    default:
        g_syscall_mask |= 0x80000000u;
        return -1;
    }
}

/* -------------------------------------------------------- fake Fsys state -- */

static union {
    uint8_t b[0x2000];
    uintptr_t align;
} g_drv;
static uint32_t g_state_word;

static unsigned g_mount_calls, g_drv_calls, g_mutex_calls;
static unsigned g_fsfirst_calls, g_fsnext_calls;
static unsigned g_bad_drv_arg, g_bad_attr, g_fsfirst_info_zero, g_fsfirst_cache_zero;
static unsigned g_mutex_name_ptr_ok;
static char g_roots[256];
static unsigned g_roots_len;

static unsigned g_mount_mask = 3;
static int g_get_drv_rc, g_get_drv_null;
static int g_mutex_rc = 5, g_unlock_rc;
static char g_scenario[64];
static int g_drv_readonly;
static int g_force_fsfirst_error;
static int g_force_next_error;
static int g_last_fsnext_error_armed;

/* Synthetic directory responses (ALL UPPER CASE names are just test data). */
struct sim_entry {
    const char *name;
    uint8_t attr;
};
static const struct sim_entry sim_entries_all[] = {
    { "CONFIG.CFG", 0x20 }, { "PERSIST", 0x10 }, { "LUT", 0x20 }
};
static const struct sim_entry sim_entries_config[] = { { "CONFIG.CFG", 0x20 } };
static const struct sim_entry sim_entries_persist[] = {
    { "STATE.BIN", 0x20 }, { "SLOT_A.MF", 0x20 }
};
static char g_many_names[70][16];
static struct sim_entry g_many_entries[70];

static const struct sim_entry *g_cur_entries;
static unsigned g_cur_count, g_cur_idx;
static unsigned g_name_slot;

static void sim_name_slot_write(const char *name, uintptr_t *out)
{
    uintptr_t p = (uintptr_t)(g_drv.b + 0x1600) +
                  (uintptr_t)(g_name_slot & 31u) * 64u;
    char *dst = (char *)p;
    size_t i;
    g_name_slot++;
    for (i = 0; i < 63u && name[i] != 0; i++)
        dst[i] = name[i];
    dst[i] = 0;
    *out = p;
}

static void sim_fill_entry(void *info, const struct sim_entry *e)
{
    uintptr_t np = 0;
    sim_name_slot_write(e->name, &np);
    memset(info, 0, PR_FIND_INFO_SIZE);
    memcpy(info, &np, sizeof(np));
    ((uint8_t *)info)[0x26] = e->attr;
}

static unsigned sim_get_mounts(void)
{
    g_mount_calls++;
    return g_mount_mask;
}

static int sim_get_drv(const char *root, void **out_drv)
{
    size_t n = strlen(root);
    g_drv_calls++;
    if (g_roots_len + n + 2u < sizeof(g_roots)) {
        memcpy(g_roots + g_roots_len, root, n);
        g_roots_len += (unsigned)n;
        g_roots[g_roots_len++] = '|';
        g_roots[g_roots_len] = 0;
    }
    *out_drv = g_get_drv_null ? NULL : (void *)g_drv.b;
    return g_get_drv_rc;
}

static int sim_get_mutex(const char *name)
{
    g_mutex_calls++;
    g_mutex_name_ptr_ok = (name == (const char *)g_drv.b + PR_DRV_OFF_NAME) ? 1u : 0u;
    return g_mutex_rc;
}

static int sim_unlock(int mutex_id)
{
    (void)mutex_id;
    g_unlock_calls++;
    return g_unlock_rc;
}

static int sim_fsfirst(void *drv, const char *pat, unsigned attr, void *info)
{
    unsigned i;
    int all_zero = 1;
    const uint8_t *ib = (const uint8_t *)info;

    g_fsfirst_calls++;
    if (drv != (void *)g_drv.b)
        g_bad_drv_arg++;
    if (attr != 0x80u)
        g_bad_attr++;
    for (i = 0; i < PR_FIND_INFO_SIZE; i++) {
        if (ib[i] != 0) {
            all_zero = 0;
            break;
        }
    }
    if (all_zero)
        g_fsfirst_info_zero++;
    if (g_drv.b[PR_DRV_OFF_FIND_CACHE] == 0)
        g_fsfirst_cache_zero++;

    g_cur_entries = NULL;
    g_cur_count = 0;
    g_cur_idx = 0;
    g_last_fsnext_error_armed = 0;

    if (strcmp(pat, PR_PAT_A7R3EXT_ALL) == 0) {
        if (g_force_fsfirst_error)
            return (int)0x80000005u;
        if (strcmp(g_scenario, "many_entries") == 0) {
            g_cur_entries = g_many_entries;
            g_cur_count = 70;
        } else {
            g_cur_entries = sim_entries_all;
            g_cur_count = (unsigned)(sizeof(sim_entries_all) / sizeof(sim_entries_all[0]));
        }
        if (g_force_next_error)
            g_last_fsnext_error_armed = 1;
    } else if (strcmp(pat, PR_PAT_CONFIG_CFG) == 0) {
        g_cur_entries = sim_entries_config;
        g_cur_count = 1;
    } else if (strcmp(pat, PR_PAT_PERSIST_ABSENT) == 0) {
        g_cur_entries = NULL;
        g_cur_count = 0;
    } else if (strcmp(pat, PR_PAT_PERSIST_ALL) == 0) {
        g_cur_entries = sim_entries_persist;
        g_cur_count = (unsigned)(sizeof(sim_entries_persist) / sizeof(sim_entries_persist[0]));
    } else {
        return (int)0x80000006u; /* unexpected pattern: test failure signal */
    }

    if (g_cur_count == 0)
        return 2;
    sim_fill_entry(info, &g_cur_entries[0]);
    g_cur_idx = 1;
    return 0;
}

static int sim_fsnext(void *drv, void *info)
{
    (void)drv;
    g_fsnext_calls++;
    if (g_last_fsnext_error_armed) {
        g_last_fsnext_error_armed = 0;
        return (int)0x80000003u;
    }
    if (g_cur_idx >= g_cur_count)
        return 2;
    sim_fill_entry(info, &g_cur_entries[g_cur_idx]);
    g_cur_idx++;
    return 0;
}

struct pr_fsys a7r3_probe_host_fsys = {
    sim_get_drv, sim_get_mutex, sim_unlock, sim_get_mounts, sim_fsfirst, sim_fsnext
};

/* ----------------------------------------------------------- scenarios ---- */

static char g_maps[4096];

static void sim_drv_set_ptr(uint32_t off, uintptr_t v)
{
    memcpy(g_drv.b + off, &v, sizeof(v));
}

static void sim_drv_reset(void)
{
    uintptr_t ctx, sp;
    memset(g_drv.b, 0, sizeof(g_drv.b));
    g_drv.b[PR_DRV_OFF_PF] = (uint8_t)'E';   /* measured A7R3A PF prefix */
    g_drv.b[PR_DRV_OFF_FS_TYPE] = 0x2Au; /* synthetic value, not a device fact */
    strcpy((char *)g_drv.b + PR_DRV_OFF_NAME, "/dev/mmcblk0");
    ctx = (uintptr_t)(g_drv.b + 0x1F00);
    sp = (uintptr_t)&g_state_word;
    sim_drv_set_ptr(PR_DRV_OFF_CTX, ctx);
    sim_drv_set_ptr(PR_DRV_OFF_STATE_PTR, sp);
    g_drv.b[PR_DRV_OFF_FIND_CACHE] = 0x5Au;
    g_state_word = 0;
}

static void sim_build_maps(int include_fsys)
{
    unsigned long long d = (unsigned long long)(uintptr_t)g_drv.b;
    unsigned long long s = (unsigned long long)(uintptr_t)&g_state_word;
    int n;

    n = snprintf(g_maps, sizeof(g_maps),
                 "00010000-00020000 r-xp 00000000 00:00 0 /fake/probe\n"
                 "%llx-%llx %s 00000000 00:00 0 [drv]\n"
                 "%llx-%llx rw-p 00000000 00:00 0 [state]\n",
                 d, d + (unsigned long long)sizeof(g_drv.b),
                 g_drv_readonly ? "r--p" : "rw-p",
                 s, s + 4ULL);
    if (include_fsys) {
        n += snprintf(g_maps + (n > 0 ? n : 0),
                      sizeof(g_maps) - (size_t)(n > 0 ? n : 0),
                      "b6000000-b6001000 r--p 00000000 00:00 0 /lib/libInfraFsys.so\n"
                      "b6001000-b6010000 r-xp 00000000 00:00 0 /lib/libInfraFsys.so\n");
    }
    if (n <= 0 || (size_t)n >= sizeof(g_maps)) {
        fprintf(stderr, "hostsim: maps text overflow\n");
        exit(2);
    }
    g_maps_text = g_maps;
    g_maps_len = (size_t)n;
}

static char g_mounts[1024];

static void sim_build_mounts(int fake_non_tmpfs)
{
    int n;
    if (fake_non_tmpfs) {
        n = snprintf(g_mounts, sizeof(g_mounts),
                     "rootfs / rootfs rw 0 0\n"
                     "none /tmp_bt ext4 rw,tmpfs 0 0\n"
                     "tmpfs /tmp_bt_evil tmpfs rw 0 0\n"
                     "none /tmp_bt tmpfs rw 0 0\n"
                     "none /tmp_bt ext4 rw 0 0\n");
    } else {
        n = snprintf(g_mounts, sizeof(g_mounts),
                     "rootfs / rootfs rw 0 0\n"
                     "none /tmp_bt ext4 rw 0 0\n"
                     "none /tmp_bt tmpfs rw,size=16384k 0 0\n"
                     "proc /proc proc rw 0 0\n");
    }
    if (n <= 0 || (size_t)n >= sizeof(g_mounts)) {
        fprintf(stderr, "hostsim: mounts text overflow\n");
        exit(2);
    }
    g_mounts_text = g_mounts;
    g_mounts_len = (size_t)n;
}

static void setup_scenario(const char *want)
{
    unsigned i;
    int include_fsys = 1;
    int fake_non_tmpfs = 0;
    int stale_result = 0;

    snprintf(g_scenario, sizeof(g_scenario), "%s", want);
    sim_drv_reset();
    g_drv_readonly = 0;
    g_mount_mask = 3;

    if (strcmp(want, "no_fsys_map") == 0) {
        include_fsys = 0;
    } else if (strcmp(want, "no_a_bit") == 0) {
        g_mount_mask = 2;
    } else if (strcmp(want, "non_mmc") == 0) {
        strcpy((char *)g_drv.b + PR_DRV_OFF_NAME, "/dev/sda1");
        g_mount_mask = 7;
    } else if (strcmp(want, "non_mmc_pf_e") == 0) {
        strcpy((char *)g_drv.b + PR_DRV_OFF_NAME, "/dev/sda1");
        g_drv.b[PR_DRV_OFF_PF] = (uint8_t)'E';
    } else if (strcmp(want, "mutex_fail") == 0) {
        g_mutex_rc = -1;
    } else if (strcmp(want, "getdrv_fail") == 0) {
        g_get_drv_rc = -5;
        g_get_drv_null = 1;
    } else if (strcmp(want, "getdrv_null") == 0) {
        g_get_drv_null = 1;
    } else if (strcmp(want, "unlock_fail") == 0) {
        g_unlock_rc = -1;
    } else if (strcmp(want, "state_busy") == 0) {
        g_state_word = 0x140u;
    } else if (strcmp(want, "tntfs") == 0) {
        g_drv.b[PR_DRV_OFF_FS_TYPE] = 0x10u;
    } else if (strcmp(want, "cache_ro") == 0) {
        g_drv_readonly = 1;
    } else if (strcmp(want, "fs_error") == 0) {
        g_force_fsfirst_error = 1;
    } else if (strcmp(want, "next_error") == 0) {
        g_force_next_error = 1;
    } else if (strcmp(want, "many_entries") == 0) {
        for (i = 0; i < 70u; i++) {
            snprintf(g_many_names[i], sizeof(g_many_names[i]), "F%02u.BIN", i);
            g_many_entries[i].name = g_many_names[i];
            g_many_entries[i].attr = 0x20u;
        }
    } else if (strcmp(want, "state_badptr") == 0) {
        uintptr_t sp = 0x1234u;
        sim_drv_set_ptr(PR_DRV_OFF_STATE_PTR, sp);
    } else if (strcmp(want, "pf_not_e") == 0) {
        g_drv.b[PR_DRV_OFF_PF] = (uint8_t)'A';
    } else if (strcmp(want, "result_notmpfs") == 0) {
        fake_non_tmpfs = 1;
    } else if (strcmp(want, "result_stale") == 0) {
        stale_result = 1;
    } else if (strcmp(want, "ok") != 0 &&
               strcmp(want, "ok_pf_e") != 0) {
        fprintf(stderr, "hostsim: unknown scenario %s\n", want);
        exit(2);
    }
    if (strcmp(want, "ok_pf_e") == 0) {
        g_drv.b[PR_DRV_OFF_PF] = (uint8_t)'E';
        g_mount_mask = 7;
    } else if (strcmp(want, "ok") == 0) {
        g_mount_mask = 7; /* B/C bits are set too; probe must still touch only A */
    }
    sim_build_maps(include_fsys);
    sim_build_mounts(fake_non_tmpfs);
    g_result_len = 0;
    g_result_exists = 0;
    if (stale_result) {
        memcpy(g_result_bytes, "STALE-OLD-RESULT\n", 17);
        g_result_len = 17;
        g_result_exists = 1;
    }
}

int main(int argc, char **argv)
{
    int rc;

    if (argc != 2) {
        fprintf(stderr, "usage: a7r3_fsys_probe_hostsim <scenario>\n");
        return 2;
    }
    setup_scenario(argv[1]);
    rc = a7r3_probe_core();

    fwrite(g_stdout, 1, g_stdout_len, stdout);
    printf("SIM_RC=%d\n", rc);
    printf("SIM_MOUNT_CALLS=%u\n", g_mount_calls);
    printf("SIM_DRV_CALLS=%u\n", g_drv_calls);
    printf("SIM_DRV_ROOTS=%s\n", g_roots);
    printf("SIM_MUTEX_CALLS=%u\n", g_mutex_calls);
    printf("SIM_MUTEX_NAME_PTR_OK=%u\n", g_mutex_name_ptr_ok);
    printf("SIM_UNLOCK_CALLS=%u\n", g_unlock_calls);
    printf("SIM_WRITES_BEFORE_UNLOCK=%u\n", g_writes_before_unlock);
    printf("SIM_WRITES_AFTER_UNLOCK=%u\n", g_writes_after_unlock);
    printf("SIM_FIRST_WRITE_UNLOCK_CALLS=%u\n", g_first_write_unlock_calls);
    printf("SIM_STDOUT_BYTES=%u\n", (unsigned)g_stdout_len);
    printf("SIM_FSFIRST_CALLS=%u\n", g_fsfirst_calls);
    printf("SIM_FSNEXT_CALLS=%u\n", g_fsnext_calls);
    printf("SIM_OTHER_OPEN_CALLS=%u\n", g_other_open_calls);
    printf("SIM_BAD_WRITE_FD=%u\n", g_bad_write_fd);
    printf("SIM_BAD_DRV_ARG=%u\n", g_bad_drv_arg);
    printf("SIM_BAD_ATTR=%u\n", g_bad_attr);
    printf("SIM_FSFIRST_INFO_ZERO=%u\n", g_fsfirst_info_zero);
    printf("SIM_FSFIRST_CACHE_ZERO=%u\n", g_fsfirst_cache_zero);
    printf("SIM_SYSCALL_MASK=0x%08x\n", g_syscall_mask);
    printf("SIM_EXIT_CALLS=%u\n", g_exit_calls);
    printf("SIM_EXIT_CODE=%d\n", g_exit_code);
    printf("SIM_READ_CALLS=%u\n", g_read_calls);
    printf("SIM_CLOSE_CALLS=%u\n", g_close_calls);
    printf("SIM_FD1_WRITE_CALLS=%u\n", g_fd1_write_calls);
    printf("SIM_RESULT_WRITE_CALLS=%u\n", g_result_write_calls);
    printf("SIM_RESULT_OPEN_CALLS=%u\n", g_result_open_calls);
    printf("SIM_RESULT_UNLINK_CALLS=%u\n", g_result_unlink_calls);
    printf("SIM_BAD_UNLINK_CALLS=%u\n", g_bad_unlink_calls);
    printf("SIM_RESULT_EXISTS_AFTER=%u\n", (unsigned)g_result_exists);
    printf("SIM_RESULT_LEN=%u\n", (unsigned)g_result_len);
    printf("SIM_RESULT_HEX=");
    {
        static const char hx[] = "0123456789abcdef";
        size_t i;
        for (i = 0; i < g_result_len; i++) {
            unsigned char c = (unsigned char)g_result_bytes[i];
            putchar(hx[c >> 4]);
            putchar(hx[c & 0x0Fu]);
        }
    }
    putchar('\n');
    return 0;
}
