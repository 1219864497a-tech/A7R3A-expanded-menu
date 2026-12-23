/* Host-side fake kernel / fake Fsys for tests/test_persist_port.py ONLY.
 *
 * This file is never part of the ARM preload build.  It provides the two test
 * seams the port expects under -DA7R3P_PORT_HOST_TEST:
 *   intptr_t a7r3p_port_test_syscall(long nr, ...)   -- fake ARM EABI syscalls
 *   void *a7r3p_port_test_dlopen(base, offset, path, flags)
 * and a fake libInfraFsys table (fake get_drv/get_mutex/unlock/set_ctx and
 * pf2_fopen/fread/fwrite/fsync/fclose) working on in-memory SD files.
 *
 * The real persist/port/a7r3a_port.c, persist/persist_policy.c,
 * persist/persist_format.c and persist/sha256.c are linked unchanged and are
 * what actually executes.  Only the kernel/Fsys boundary is simulated.
 *
 * Usage: a7r3a_port_hostsim <scenario> [pack-in] [pack-out] [mode]
 * Scenarios: gate select select_reject select_ctxnull lockfail maps read write
 *            fl4 dlopen grace boot
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <stddef.h>

#include "a7r3a_port.h"
#include "sha256.h"

#define H_MAX_DRIVES 6
#define H_DRV_BLOB   0x1400u
#define H_SD_MAX_FILES 24
#define H_MAX_FDS 48
#define H_MAX_HANDLES 24

/* --------------------------------------------------------------- logging -- */
static char g_log[262144];
static size_t g_log_len;

static void hs_log(const char *fmt, ...)
{
    char tmp[400];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    if ((size_t)n >= sizeof(tmp))
        n = (int)sizeof(tmp) - 1;
    if (g_log_len + (size_t)n + 6 >= sizeof(g_log))
        return;
    memcpy(g_log + g_log_len, "LOG ", 4);
    g_log_len += 4;
    memcpy(g_log + g_log_len, tmp, (size_t)n);
    g_log_len += (size_t)n;
    g_log[g_log_len++] = '\n';
    g_log[g_log_len] = 0;
}

/* ------------------------------------------------------------- fake SD ---- */
struct hs_file {
    char name[32];
    unsigned char *data;
    uint32_t size;
    uint32_t cap;
};
static struct hs_file g_sd[H_SD_MAX_FILES];
static int g_nsd;

static struct hs_file *hs_find_sd(const char *name)
{
    int i;
    for (i = 0; i < g_nsd; i++) {
        if (strcmp(g_sd[i].name, name) == 0)
            return &g_sd[i];
    }
    return NULL;
}

static struct hs_file *hs_get_sd(const char *name)
{
    struct hs_file *f = hs_find_sd(name);
    if (f)
        return f;
    if (g_nsd >= H_SD_MAX_FILES)
        return NULL;
    f = &g_sd[g_nsd++];
    memset(f, 0, sizeof(*f));
    snprintf(f->name, sizeof(f->name), "%s", name);
    return f;
}

static void hs_set_sd_data(const char *name, const unsigned char *data,
                           uint32_t size)
{
    struct hs_file *f = hs_get_sd(name);
    unsigned char *d;
    if (!f)
        return;
    d = (unsigned char *)malloc(size ? size : 1);
    if (!d)
        exit(3);
    if (size)
        memcpy(d, data, size);
    free(f->data);
    f->data = d;
    f->size = size;
    f->cap = size ? size : 1;
}

static void hs_sd_clear(void)
{
    int i;
    for (i = 0; i < g_nsd; i++)
        free(g_sd[i].data);
    memset(g_sd, 0, sizeof(g_sd));
    g_nsd = 0;
}

/* --------------------------------------------------- fake raw syscall FS -- */
static char *g_maps_text;
static char *g_maps_override;
static char *g_mounts_text;
static char g_uptime_text[64];
static char *g_modules_override;
static char *g_addon_log_text;

static unsigned char *g_stage;
static uint32_t g_stage_size;
static uint32_t g_stage_cap;
static int g_stage_created;

/* Fake fixed RAM smoke-result file (ARMED smoke marker).  Enlarged with the
 * marker writer's buf[1024]: the all-fields marker must fit untruncated. */
#define H_SMOKE_BUF 2048u
static unsigned char g_smoke_buf[H_SMOKE_BUF];
static uint32_t g_smoke_size;
static int g_smoke_created;

/* ---- EXEC-trigger host test: fake viewUnified2 vtable words --------------
 * Only this host simulator maps these words at the A7R3A slot offsets; the
 * real device reads /proc/self/maps and the firmware's own mapping. */
static uint32_t g_vu2_words[16]; /* [0] = DIS slot, [8] = EXEC slot (+0x20) */
static int g_exec_script;        /* 0=off, 1=full wait/patch/hit, 2=refuse, 3=timeout */
static int g_exec_map_is_ro;     /* 1: fake viewUnified2 map line is r--p       */
static int g_exec_seen_patched;  /* round hook: hook pointers were in the words */
static int g_exec_dis_rc;        /* return value of the DIS hook the test called */
static int g_exec_exec_rc1;      /* return value of the first EXEC hook call     */
static int g_exec_exec_rc2;      /* return value of the second EXEC hook call    */

/* Fake /tmp_bt marker files (only their existence matters to the port). */
static int g_tmp_arm, g_tmp_off, g_tmp_quit;
/* Injected faults for the directory/TOCTOU tests. */
static int g_fsfirst_error;      /* nonzero: return this from fsfirst */
static int g_fsnext_error_at;    /* >=0: return error on this fsnext call # */
static int g_fsnext_error_code;
static int g_fs_enum_active, g_fs_enum_count, g_fs_enum_idx;
static int g_fs_enum_ids[H_SD_MAX_FILES];
static int g_sys_unlink_forced_rc; /* nonzero: return this from any unlink */
static int g_sys_open_eexist;      /* nonzero: exclusive create returns -EEXIST */
static int g_sys_open_arm_fail;    /* nonzero: creating addon_arm fails EACCES */
static unsigned g_c_fsfirst, g_c_fsnext, g_c_unlink, g_c_sys_unlink;

struct hs_fd {
    int used;
    int is_stage;
    int is_smoke;
    int is_proc;
    int heap;
    int writable;
    unsigned char *data;
    uint32_t size;
    uint32_t pos;
};
static struct hs_fd g_fds[H_MAX_FDS];

/* syscall-side knobs */
static int g_sys_read_chunk_limit;
static int g_sys_write_chunk_limit;
static int g_sys_write_eintr_once;
static int g_sys_fsync_rc;
static int g_sleep_interrupts_left;
static unsigned long long g_sleep_requested_ms;
static int g_sleep_fail_rc;
static int g_abi_rc = 3;
static int g_stat_rc = 0;
static int g_get_drv_ignore_mask; /* simulate get_drv succeeding before mask A */
static int g_mount_rc = 0;
static int g_mount_effect = 1; /* success appends /tmp_bt tmpfs to fake mounts */
static int g_lstat_exists = 1;
static uint32_t g_lstat_mode = A7R3P_A7R3A_S_IFDIR | 0755u;
static unsigned g_wait_ready_after_round;
static int g_wait_action; /* 1=clear maps override, 2=set g_mount_mask=1 */
static unsigned g_grace_log_switch_after;
static const char *g_grace_log_after;
static int g_init_module_rc;
static int g_module_loaded;
static int g_modules_report = 1;
static int g_stage_read_corrupt;

/* syscall counters */
static unsigned g_c_sys_open, g_c_sys_read, g_c_sys_write, g_c_sys_fsync,
    g_c_sys_close, g_c_sys_init_module, g_c_sys_sleep, g_c_sys_write_stage,
    g_c_sys_write_abi, g_c_init_module_uargs_nonnull, g_c_sys_mount,
    g_c_sys_lstat;
static unsigned g_c_probe_stage_open;

/* ------------------------------------------------------------ fake Fsys --- */
static uintptr_t g_drv_blob[H_MAX_DRIVES][H_DRV_BLOB / sizeof(uintptr_t)];
static unsigned char g_ctx[H_MAX_DRIVES][16];
static uint32_t g_state[H_MAX_DRIVES];
static int g_get_mutex_rc[H_MAX_DRIVES]; /* 0 = good, <0 = return this */
static int g_drive_present[H_MAX_DRIVES];
static int g_locked[H_MAX_DRIVES];
static unsigned g_mount_mask;
static int g_bad;
/* Which fake drive backs the in-memory SD files; default 0 (old tests).
 * Drive-letter scan scenarios can set e.g. 1 (B:) and give that object an
 * arbitrary PF letter.  File APIs accept only the R3-style effective PF
 * letter of THIS drive; a path naming any other drive is an invariant
 * violation (a rejected / non-mmc candidate must never get file I/O). */
static int g_sd_drive_index;
static char hs_fake_sd_pf(void)
{
    uint8_t *b = (uint8_t *)&g_drv_blob[g_sd_drive_index][0];
    char pf = (char)b[A7R3P_DRV_OFF_PF];
    if (pf < 'A' || pf > 'Z')
        pf = (char)('A' + g_sd_drive_index);
    return pf;
}

/* Active Fsys_Mount fake (one-shot mount experiment).  Default = fail and
 * leave g_mount_mask unchanged, so pre-existing waitinit scenarios keep their
 * old behaviour; new scenarios set g_fsys_mount_rc=0 and optionally
 * g_fsys_mount_effect=1 to simulate a successful explicit-A mount. */
static int g_fsys_mount_rc = -5;
static int g_fsys_mount_effect;
static unsigned g_c_fsys_mount;
static char g_fsys_mount_path[32];
static uint32_t g_fsys_mount_flags;
static int g_fsys_mount_bootinfo_nonnull;

static unsigned g_c_get_drv, g_c_get_mutex, g_c_unlock, g_c_set_ctx,
    g_c_fopen_r, g_c_fopen_w, g_c_fread, g_c_fwrite, g_c_pf_fsync,
    g_c_pf_fclose, g_c_mounts;
static unsigned g_c_dlopen, g_c_dlopen_null, g_c_init_module_probe;
static int g_pf_fsync_rc, g_pf_fclose_rc;
static int g_fopen_r_fail, g_fopen_w_fail;
static int g_unlock_fail;
static int g_fwrite_fail, g_fwrite_zero_after = -1;
static int g_fread_chunk_limit, g_fwrite_chunk_limit;
static int g_corrupt_state_on_read;
static int g_corrupt_armed;
static void *g_cur_ctx;
static unsigned long long g_dlopen_base_seen, g_dlopen_off_seen;
static char g_dlopen_path_seen[128];
static int g_dlopen_flags_seen;
static void *g_fake_handle;
/* Optional: text the fake dlopen "addon" writes to a fresh addon.log.  NULL
 * means the simulated addon creates no log (stale-log test). */
static const char *g_dlopen_log_text;

/* ----------------------------------------------------- /proc text build --- */
static char *hs_build_maps_text(void)
{
    size_t cap = 4096;
    char *b = (char *)malloc(cap);
    int n = 0;
    if (!b)
        exit(3);
    n += snprintf(b + n, cap - (size_t)n,
                  "%llx-%llx rw-p 00000000 00:00 0 [fake-drv]\n",
                  (unsigned long long)(uintptr_t)&g_drv_blob[0][0],
                  (unsigned long long)((uintptr_t)&g_drv_blob[0][0] +
                                       sizeof(g_drv_blob)));
    n += snprintf(b + n, cap - (size_t)n,
                  "%llx-%llx rw-p 00000000 00:00 0 [fake-ctx-state]\n",
                  (unsigned long long)(uintptr_t)&g_ctx[0][0],
                  (unsigned long long)((uintptr_t)&g_ctx[0][0] +
                                       sizeof(g_ctx)));
    n += snprintf(b + n, cap - (size_t)n,
                  "%llx-%llx rw-p 00000000 00:00 0 [fake-state]\n",
                  (unsigned long long)(uintptr_t)&g_state[0],
                  (unsigned long long)((uintptr_t)&g_state[0] +
                                       sizeof(g_state)));
    /* Directory-entry name strings returned by fake FindFirst/FindNext point
     * into this static array; the port validates them through maps. */
    n += snprintf(b + n, cap - (size_t)n,
                  "%llx-%llx rw-p 00000000 00:00 0 [fake-sd-names]\n",
                  (unsigned long long)(uintptr_t)&g_sd[0],
                  (unsigned long long)((uintptr_t)&g_sd[0] + sizeof(g_sd)));
    n += snprintf(b + n, cap - (size_t)n,
                  "7c000000-7c100000 r-xp 00000000 00:00 0 /usr/lib/libInfraFsys.so\n");
    n += snprintf(b + n, cap - (size_t)n,
                  "7c200000-7c280000 r-xp 00000000 00:00 0 /usr/lib/libInfraFsys.so\n");
    n += snprintf(b + n, cap - (size_t)n,
                  "7b000000-7b010000 r-xp 00000000 00:00 0 /opt/noise/libInfraFsys.so.bak\n");
    n += snprintf(b + n, cap - (size_t)n,
                  "7d000000-7d020000 r-xp 00000000 00:00 0 /usr/lib/libdl-2.11.2.so\n");
    n += snprintf(b + n, cap - (size_t)n,
                  "7e000000-7e001000 rw-p 00000000 00:00 0 [heap]\n");
    return b;
}

static void hs_free_texts(void)
{
    free(g_maps_text);
    free(g_maps_override);
    free(g_mounts_text);
    free(g_modules_override);
    free(g_addon_log_text);
    g_maps_text = NULL;
    g_maps_override = NULL;
    g_mounts_text = NULL;
    g_modules_override = NULL;
    g_addon_log_text = NULL;
}

static void hs_set_addon_log(const char *s)
{
    free(g_addon_log_text);
    g_addon_log_text = NULL;
    if (s) {
        g_addon_log_text = (char *)malloc(strlen(s) + 1);
        if (!g_addon_log_text)
            exit(3);
        strcpy(g_addon_log_text, s);
    }
}

static void hs_set_mounts(const char *s)
{
    free(g_mounts_text);
    g_mounts_text = (char *)malloc(strlen(s) + 1);
    if (!g_mounts_text)
        exit(3);
    strcpy(g_mounts_text, s);
}

/* Successful fake mount(21) appends the exact /tmp_bt tmpfs entry. */
static void hs_fake_mount_tmpfs(void)
{
    static const char line[] = "none /tmp_bt tmpfs rw,relatime,size=16384k 0 0\n";
    size_t oldlen = g_mounts_text ? strlen(g_mounts_text) : 0;
    char *n = (char *)malloc(oldlen + strlen(line) + 1);

    if (!n)
        exit(3);
    if (g_mounts_text)
        memcpy(n, g_mounts_text, oldlen);
    strcpy(n + oldlen, line);
    free(g_mounts_text);
    g_mounts_text = n;
}

/* Copy the fake /proc/self/maps minus selected library lines, to simulate
 * true-cold im.elf before libraries appear. */
static void hs_wait_override_missing(int strip_fsys, int strip_dl)
{
    const char *p = g_maps_text;
    size_t cap, n = 0;
    char *out;

    free(g_maps_override);
    g_maps_override = NULL;
    if (!p)
        return;
    cap = strlen(p) + 1;
    out = (char *)malloc(cap);
    if (!out)
        exit(3);
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p + 1) : strlen(p);
        char tmp[512];
        size_t tlen;

        if (l >= sizeof(tmp))
            l = sizeof(tmp) - 1;
        memcpy(tmp, p, l);
        tmp[l] = 0;
        tlen = strlen(tmp);
        if (!((strip_fsys && strstr(tmp, "libInfraFsys.so")) ||
              (strip_dl && strstr(tmp, "libdl-2.11.2.so")))) {
            memcpy(out + n, tmp, tlen);
            n += tlen;
        }
        p += (e ? (size_t)(e - p + 1) : strlen(p));
    }
    out[n] = 0;
    g_maps_override = out;
}

void a7r3p_port_test_wait_hook(uint32_t round)
{
    if (g_wait_ready_after_round == 0u ||
        round < g_wait_ready_after_round)
        return;
    if (g_wait_action == 1) {
        free(g_maps_override);
        g_maps_override = NULL;
        snprintf(g_uptime_text, sizeof(g_uptime_text), "1012.34 2022.00\n");
    } else if (g_wait_action == 2) {
        g_mount_mask = 1u;
        snprintf(g_uptime_text, sizeof(g_uptime_text), "3005.50 3007.00\n");
    } else if (g_wait_action == 3) {
        snprintf(g_uptime_text, sizeof(g_uptime_text), "2001.50 2003.00\n");
    } else if (g_wait_action == 4) {
        g_drive_present[0] = 1;
        snprintf(g_uptime_text, sizeof(g_uptime_text), "5005.00 5007.00\n");
    } else if (g_wait_action == 5) {
        /* End of round 1 (first full init failed detail11 -> mode2): the A
         * bit disappears; the next mode2 select_drive retry will fail
         * detail10.  Re-arm for round+1 with action 6. */
        g_mount_mask = 0u;
        g_drive_present[0] = 0;
        g_wait_ready_after_round = round + 1u;
        g_wait_action = 6;
        return;
    } else if (g_wait_action == 6) {
        /* End of the mode2 detail10-transition round: after the immediate
         * mount succeeded, make the drive present for the next full init. */
        g_drive_present[0] = 1;
        snprintf(g_uptime_text, sizeof(g_uptime_text), "2705.00 3705.00\n");
    }
    g_wait_ready_after_round = 0u;
    g_wait_action = 0;
}

/* ---- EXEC-trigger fake vtable helpers (host only) -----------------------
 * The fake viewUnified2 mapping is placed so that
 *   load_base + A7R3P_VU2_SLOT_DIS_VA  == &g_vu2_words[0]
 *   load_base + A7R3P_VU2_SLOT_EXEC_VA == &g_vu2_words[8] (+0x20)
 * (host x86-64 32-bit arithmetic wraps exactly like the ARM slot words). */
static uintptr_t hs_vu2_base(void)
{
    return (uintptr_t)&g_vu2_words[0] - (uintptr_t)A7R3P_VU2_SLOT_DIS_VA;
}

static void hs_vu2_set_raw(void)
{
    g_vu2_words[0] = (uint32_t)A7R3P_VU2_STOCK_DIS;
    g_vu2_words[8] = (uint32_t)A7R3P_VU2_STOCK_EXEC;
}

static void hs_vu2_set_reloc(void)
{
    uint32_t b = (uint32_t)hs_vu2_base();
    g_vu2_words[0] = b + (uint32_t)A7R3P_VU2_STOCK_DIS;
    g_vu2_words[8] = b + (uint32_t)A7R3P_VU2_STOCK_EXEC;
}

/* Append one raw line to the active fake /proc/self/maps text. */
static void hs_maps_append_text(const char *line)
{
    char *nt;
    size_t old;

    old = strlen(g_maps_text);
    nt = (char *)malloc(old + strlen(line) + 1);
    if (!nt)
        exit(3);
    memcpy(nt, g_maps_text, old);
    memcpy(nt + old, line, strlen(line) + 1);
    free(g_maps_text);
    g_maps_text = nt;
}

/* Append one /usr/lib/viewUnified2.so line covering the fake vtable words. */
static void hs_maps_append_vu2(int writable)
{
    char line[256];
    uintptr_t lo = hs_vu2_base();
    uintptr_t hi = (uintptr_t)&g_vu2_words[0] + 0x30u;
    int n;

    n = snprintf(line, sizeof(line),
                 "%llx-%llx %s 00000000 00:00 0 /usr/lib/viewUnified2.so\n",
                 (unsigned long long)lo, (unsigned long long)hi,
                 writable ? "rw-p" : "r--p");
    if (n <= 0 || (size_t)n >= sizeof(line))
        exit(3);
    hs_maps_append_text(line);
}

/* P1 regression: viewUnified2.so base is mapped (r-xp page) but the RW
 * segment / slot VAs (base+0x88D9E0, base+0x88DA00) are NOT in any readable
 * mapping of this snapshot.  The chosen base makes the slot addresses
 * non-canonical on x86-64, so any dereference would fault: the port must
 * check maps_readable (same snapshot) and never touch the slot words. */
static void hs_maps_append_phantom_vu2(void)
{
    hs_maps_append_text(
        "7ffffff00000-7ffffff01000 r-xp 00000000 00:00 0 /usr/lib/viewUnified2.so\n");
}

/* Called by a7r3a_port.c (under A7R3P_PORT_HOST_TEST) at the start of every
 * wait_exec_trigger() poll round.  Drives the fake viewUnified2 mapping and
 * slot relocation so the REAL wait/classify/patch code runs unmodified. */
void a7r3p_port_test_exec_round_hook(uint32_t round)
{
    if (g_exec_script == 1) {
        if (round == 2u) {
            hs_vu2_set_raw();
            hs_maps_append_vu2(1);
            snprintf(g_uptime_text, sizeof(g_uptime_text), "1001.00 2001.00\n");
        } else if (round == 3u) {
            hs_vu2_set_reloc();
            snprintf(g_uptime_text, sizeof(g_uptime_text), "1001.20 2001.20\n");
        } else if (round == 4u) {
            uint32_t want_dis =
                (uint32_t)(uintptr_t)&a7r3p_a7r3a_pre_dis_hook;
            uint32_t want_ex =
                (uint32_t)(uintptr_t)&a7r3p_a7r3a_pre_exec_hook;
            if (g_vu2_words[0] == want_dis && g_vu2_words[8] == want_ex)
                g_exec_seen_patched = 1;
            /* Both hooks must be callable without any Fsys/side effects. */
            g_exec_dis_rc = a7r3p_a7r3a_pre_dis_hook((void *)0);
            g_exec_exec_rc1 = a7r3p_a7r3a_pre_exec_hook((void *)0);
            g_exec_exec_rc2 = a7r3p_a7r3a_pre_exec_hook((void *)0);
            snprintf(g_uptime_text, sizeof(g_uptime_text), "1002.50 2002.50\n");
        }
    } else if (g_exec_script == 2) {
        /* round 1: mapped but neither raw nor relocated (other build) */
        g_vu2_words[0] = 0x11111111u;
        g_vu2_words[8] = 0x22222223u;
        hs_maps_append_vu2(1);
    } else if (g_exec_script == 3) {
        /* never mapped: uptime advances 1 s per round, so timeout_ms=2500
         * elapses on the 3rd round (wall-clock path, not the hard round cap) */
        snprintf(g_uptime_text, sizeof(g_uptime_text), "%u.00 %u.00\n",
                 1000u + round, 2000u + round);
    } else if (g_exec_script == 4 && round == 1u) {
        /* mapped and correctly relocated but the map line is read-only */
        hs_vu2_set_reloc();
        hs_maps_append_vu2(0);
    } else if (g_exec_script == 5 && round == 1u) {
        /* mapped + correctly relocated immediately -> PATCH in round 1; the
         * caller sets g_sleep_fail_rc so the following nanosleep fails. */
        hs_vu2_set_reloc();
        hs_maps_append_vu2(1);
    } else if (g_exec_script == 6) {
        /* mapped viewUnified2 base but unreadable slot VAs; uptime advances
         * 1 s per round so timeout_ms=2500 ends the bounded WAIT_MAP wait. */
        if (round == 1u)
            hs_maps_append_phantom_vu2();
        snprintf(g_uptime_text, sizeof(g_uptime_text), "%u.00 %u.00\n",
                 1000u + round, 2000u + round);
    }
}

/* ---------------------------------------------------------- fake Fsys ----- */
static int hs_fsys_get_drv(const char *root, void **out)
{
    int i;
    g_c_get_drv++;
    if (!root || root[1] != ':' || root[2] != '\\' || root[3] != 0) {
        g_bad++;
        return -1;
    }
    i = root[0] - 'A';
    if (i < 0 || i >= H_MAX_DRIVES ||
        (!g_get_drv_ignore_mask && !(g_mount_mask & (1u << i))) ||
        !g_drive_present[i])
        return -1;
    if (g_locked[i]) {
        hs_log("INVARIANT double-get_drv drive=%d", i);
        g_bad++;
        return -1;
    }
    g_locked[i] = 1;
    *out = (void *)&g_drv_blob[i][0];
    hs_log("get_drv %c:", (char)('A' + i));
    return 0;
}

static int hs_fsys_get_mutex(const char *devname)
{
    int i;
    g_c_get_mutex++;
    for (i = 0; i < H_MAX_DRIVES; i++) {
        if (devname == (const char *)((const uint8_t *)&g_drv_blob[i][0] + 0x954))
            break;
    }
    if (i == H_MAX_DRIVES || !g_locked[i]) {
        hs_log("INVARIANT get_mutex without readable lock");
        g_bad++;
        return -1;
    }
    if (g_get_mutex_rc[i] < 0) {
        hs_log("get_mutex %c -> %d", (char)('A' + i), g_get_mutex_rc[i]);
        return g_get_mutex_rc[i];
    }
    hs_log("get_mutex %c -> %d", (char)('A' + i), 500 + i);
    return 500 + i;
}

static int hs_fsys_unlock(int id)
{
    int i = id - 500;
    g_c_unlock++;
    if (i < 0 || i >= H_MAX_DRIVES || !g_locked[i]) {
        hs_log("INVARIANT bad unlock id=%d", id);
        g_bad++;
        return -1;
    }
    g_locked[i] = 0;
    hs_log("unlock %c -> %s", (char)('A' + i), g_unlock_fail ? "-1" : "0");
    return g_unlock_fail ? -1 : 0;
}

static void hs_fsys_set_ctx(void *p)
{
    int i;
    g_c_set_ctx++;
    if (p != NULL) {
        int ok = 0;
        for (i = 0; i < H_MAX_DRIVES; i++) {
            if (p == (void *)&g_ctx[i][0]) {
                ok = 1;
                break;
            }
        }
        if (!ok) {
            hs_log("INVARIANT set_ctx unknown pointer");
            g_bad++;
        }
    }
    g_cur_ctx = p;
    hs_log("set_ctx %s", p == NULL ? "NULL" : "drv");
}

struct hs_handle {
    int used;
    int file;   /* index into g_sd, -1 for the raw stage file */
    int writable;
    uint32_t pos;
    uint32_t written;
};
static struct hs_handle g_handles[H_MAX_HANDLES];

static void *hs_fsys_fopen(const char *path, const char *mode)
{
    static const char pfx[] = "A7R3EXT\\PERSIST\\";
    const char *name;
    int drive_i, h, r;
    struct hs_file *f;

    /* The only file-I/O drive is g_sd_drive_index (the validated mmc SD);
     * its prefix must be the R3-style effective PF letter (raw drv+0x0a if
     * A..Z else the drive letter).  Any other drive prefix (e.g. a rejected
     * nflash candidate's letter/PF) is an invariant violation. */
    if (!path || !mode || path[0] != hs_fake_sd_pf() ||
        path[1] != ':' || path[2] != '\\') {
        hs_log("INVARIANT fopen bad path/PF prefix: %s", path ? path : "-");
        g_bad++;
        return NULL;
    }
    drive_i = g_sd_drive_index;
    if (strncmp(path + 3, pfx, sizeof(pfx) - 1) != 0) {
        hs_log("INVARIANT fopen path outside PERSIST: %s", path);
        g_bad++;
        return NULL;
    }
    name = path + 3 + sizeof(pfx) - 1;
    if (g_cur_ctx != (void *)&g_ctx[drive_i][0]) {
        hs_log("INVARIANT fopen wrong ctx for %c:", path[0]);
        g_bad++;
        return NULL;
    }
    for (h = 0; h < H_MAX_HANDLES; h++) {
        if (!g_handles[h].used)
            break;
    }
    if (h == H_MAX_HANDLES)
        return NULL;

    if (strcmp(mode, "r") == 0) {
        g_c_fopen_r++;
        if (g_fopen_r_fail) {
            hs_log("fopen %s r -> NULL (injected)", name);
            return NULL;
        }
        f = hs_find_sd(name);
        if (!f) {
            hs_log("fopen %s r -> NULL", name);
            return NULL;
        }
        if (g_corrupt_state_on_read && g_corrupt_armed &&
            strcmp(name, "STATE.BIN") == 0) {
            g_corrupt_state_on_read = 0;
            g_corrupt_armed = 0;
            if (f->size > 0)
                f->data[f->size - 1] ^= 0x5A;
            hs_log("fopen %s r CORRUPTED-FOR-READBACK", name);
        } else {
            hs_log("fopen %s r", name);
        }
        memset(&g_handles[h], 0, sizeof(g_handles[h]));
        g_handles[h].used = 1;
        g_handles[h].file = (int)(f - g_sd);
        g_handles[h].pos = 0;
        return &g_handles[h];
    }
    if (strcmp(mode, "w") == 0) {
        g_c_fopen_w++;
        if (g_fopen_w_fail) {
            hs_log("fopen %s w -> NULL (injected)", name);
            return NULL;
        }
        f = hs_get_sd(name);
        if (!f)
            return NULL;
        f->size = 0; /* truncate, as "w" does */
        if (g_corrupt_state_on_read && strcmp(name, "STATE.BIN") == 0)
            g_corrupt_armed = 1; /* corrupt the readback after this write only */
        hs_log("fopen %s w", name);
        memset(&g_handles[h], 0, sizeof(g_handles[h]));
        g_handles[h].used = 1;
        g_handles[h].file = (int)(f - g_sd);
        g_handles[h].writable = 1;
        g_handles[h].pos = 0;
        return &g_handles[h];
    }
    r = -1;
    (void)r;
    return NULL;
}

static int hs_handle_index(void *fp)
{
    struct hs_handle *hh = (struct hs_handle *)fp;
    if (!hh || hh < g_handles || hh >= g_handles + H_MAX_HANDLES || !hh->used)
        return -1;
    return (int)(hh - g_handles);
}

static uint32_t hs_fsys_fread(void *buf, uint32_t size, uint32_t count, void *fp)
{
    int hi = hs_handle_index(fp);
    struct hs_handle *hh;
    struct hs_file *f;
    uint32_t n;

    g_c_fread++;
    if (hi < 0 || !buf)
        return 0;
    hh = &g_handles[hi];
    if (hh->file < 0 || hh->file >= g_nsd)
        return 0;
    f = &g_sd[hh->file];
    if (size == 0 || count == 0)
        return 0;
    n = size * count;
    if (hh->pos >= f->size)
        return 0;
    if (n > f->size - hh->pos)
        n = f->size - hh->pos;
    if (g_fread_chunk_limit > 0 && n > (uint32_t)g_fread_chunk_limit)
        n = (uint32_t)g_fread_chunk_limit;
    memcpy(buf, f->data + hh->pos, n);
    hh->pos += n;
    return n / size;
}

static uint32_t hs_fsys_fwrite(const void *buf, uint32_t size,
                               uint32_t count, void *fp)
{
    int hi = hs_handle_index(fp);
    struct hs_handle *hh;
    struct hs_file *f;
    uint32_t n;
    unsigned char *nd;

    g_c_fwrite++;
    if (hi < 0 || !buf)
        return 0;
    hh = &g_handles[hi];
    if (!hh->writable || hh->file < 0 || hh->file >= g_nsd)
        return 0;
    if (g_fwrite_fail)
        return 0;
    f = &g_sd[hh->file];
    n = size * count;
    if (n == 0)
        return 0;
    if (g_fwrite_zero_after >= 0) {
        if (hh->written >= (uint32_t)g_fwrite_zero_after)
            return 0;
        if (n > (uint32_t)g_fwrite_zero_after - hh->written)
            n = (uint32_t)g_fwrite_zero_after - hh->written;
        if (n == 0)
            return 0;
    }
    if (g_fwrite_chunk_limit > 0 && n > (uint32_t)g_fwrite_chunk_limit)
        n = (uint32_t)g_fwrite_chunk_limit;
    if (hh->pos + n > f->cap) {
        uint32_t ncap = hh->pos + n + 256u;
        nd = (unsigned char *)realloc(f->data, ncap);
        if (!nd)
            return 0;
        f->data = nd;
        f->cap = ncap;
    }
    memcpy(f->data + hh->pos, buf, n);
    hh->pos += n;
    hh->written += n;
    if (hh->pos > f->size)
        f->size = hh->pos;
    return n / size;
}

static int hs_fsys_fsync(void *fp)
{
    g_c_pf_fsync++;
    (void)fp;
    hs_log("pf_fsync");
    return g_pf_fsync_rc;
}

static int hs_fsys_fclose(void *fp)
{
    int hi = hs_handle_index(fp);
    g_c_pf_fclose++;
    if (hi < 0)
        return -1;
    g_handles[hi].used = 0;
    hs_log("pf_fclose %s", g_handles[hi].writable ? "w" : "r");
    return g_pf_fclose_rc;
}

static unsigned hs_fsys_get_mount_drives(void)
{
    g_c_mounts++;
    hs_log("get_mount_drives -> %x", g_mount_mask);
    return g_mount_mask;
}

/* Fake Fsys_Mount: validates the exact one-shot explicit-A request, records
 * the args/counter, and only when g_fsys_mount_rc==0 sets out_letter (and,
 * if g_fsys_mount_effect, makes the A bit visible).  Any other path/flags/
 * non-NULL boot_info increments g_bad and fails. */
static int hs_fsys_mount(const char *path, uint32_t flags, uint8_t *out_letter,
                         void *boot_info)
{
    g_c_fsys_mount++;
    snprintf(g_fsys_mount_path, sizeof(g_fsys_mount_path), "%s",
             path ? path : "(null)");
    g_fsys_mount_flags = flags;
    g_fsys_mount_bootinfo_nonnull = (boot_info != NULL);
    hs_log("fsys_mount path=%s flags=%08x out=%p boot_info=%p",
           path ? path : "(null)", (unsigned)flags, (void *)out_letter,
           boot_info);
    if (!path || strcmp(path, A7R3P_FSYS_MOUNT_DEV_PATH) != 0 ||
        flags != A7R3P_FSYS_MOUNT_FLAGS || !out_letter || boot_info != NULL) {
        g_bad++;
        return (int)0x80000001u;
    }
    if (g_fsys_mount_rc != 0)
        return g_fsys_mount_rc;
    *out_letter = (uint8_t)A7R3P_A7R3A_SD_DRIVE_LETTER;
    if (g_fsys_mount_effect)
        g_mount_mask |= (1u << A7R3P_A7R3A_SD_DRIVE_INDEX);
    return 0;
}

/* Fake PRFILE2 FindFirst/FindNext over the in-memory SD names.
 * 0 = entry returned (pointer to its NUL-terminated name at find_info[0]);
 * 2 = no more/no match; any other nonzero = error (like real Fsys 0x8000xxxx). */
static int hs_fs_list_valid(void *drv)
{
    if (drv != (void *)&g_drv_blob[g_sd_drive_index][0] ||
        g_cur_ctx != (void *)&g_ctx[g_sd_drive_index][0])
        return 0;
    return 1;
}

static void hs_fs_put_name(void *info, const char *name)
{
    const char *p = name;
    memset(info, 0, A7R3P_A7R3A_DIR_FIND_INFO_SIZE);
    memcpy(info, &p, sizeof(p));
}

static int hs_fsys_prfile_fsfirst(void *drv, const char *pat, unsigned attr,
                                  void *info)
{
    int i;
    char expect_pat[40];
    g_c_fsfirst++;
    hs_log("fsfirst attr=%x pattern=%s", attr, pat ? pat : "-");
    snprintf(expect_pat, sizeof(expect_pat), "%c:\\A7R3EXT\\PERSIST\\*",
             hs_fake_sd_pf());
    if (!hs_fs_list_valid(drv) || !info || !pat || attr != 0x80u ||
        strcmp(pat, expect_pat) != 0) {
        g_bad++;
        return (int)0x80000001u;
    }
    if (g_fsfirst_error)
        return g_fsfirst_error;
    g_fs_enum_count = g_nsd;
    for (i = 0; i < g_nsd; i++)
        g_fs_enum_ids[i] = i;
    if (g_fs_enum_count == 0) {
        g_fs_enum_active = 0;
        return 2;
    }
    g_fs_enum_active = 1;
    g_fs_enum_idx = 0;
    hs_fs_put_name(info, g_sd[g_fs_enum_ids[0]].name);
    return 0;
}

static int hs_fsys_prfile_fsnext(void *drv, void *info)
{
    g_c_fsnext++;
    if (!hs_fs_list_valid(drv) || !info) {
        g_bad++;
        return (int)0x80000001u;
    }
    if (!g_fs_enum_active) {
        g_bad++;
        return (int)0x80000002u;
    }
    if (g_fsnext_error_at >= 0 && (int)g_c_fsnext == g_fsnext_error_at)
        return g_fsnext_error_code ? g_fsnext_error_code : (int)0x80000030u;
    g_fs_enum_idx++;
    if (g_fs_enum_idx >= g_fs_enum_count) {
        g_fs_enum_active = 0;
        return 2;
    }
    hs_fs_put_name(info, g_sd[g_fs_enum_ids[g_fs_enum_idx]].name);
    return 0;
}

static void hs_fill_fake_fsys(struct a7r3p_a7r3a_dev *dev)
{
    dev->fsys.get_drv = hs_fsys_get_drv;
    dev->fsys.get_mutex = hs_fsys_get_mutex;
    dev->fsys.unlock_dev = hs_fsys_unlock;
    dev->fsys.get_mount_drives = hs_fsys_get_mount_drives;
    dev->fsys.set_ctx = hs_fsys_set_ctx;
    dev->fsys.fopen = hs_fsys_fopen;
    dev->fsys.fread = hs_fsys_fread;
    dev->fsys.fclose = hs_fsys_fclose;
    dev->fsys.fwrite = hs_fsys_fwrite;
    dev->fsys.fsync = hs_fsys_fsync;
    dev->fsys.prfile_fsfirst = hs_fsys_prfile_fsfirst;
    dev->fsys.prfile_fsnext = hs_fsys_prfile_fsnext;
    dev->fsys.fsys_mount = hs_fsys_mount;
}

/* Host-only shim for a7r3p_a7r3a_init(): the fake 0x7c... Fsys mappings are
 * not callable host functions, so use the fake Fsys table + select_drive. */
int a7r3p_port_test_init(struct a7r3p_a7r3a_dev *dev)
{
    if (!dev)
        return 0;
    hs_fill_fake_fsys(dev);
    return a7r3p_a7r3a_select_drive(dev);
}

/* ------------------------------------------------------- fake dlopen ------ */
void *a7r3p_port_test_dlopen(uintptr_t base, uintptr_t offset,
                             const char *path, int flags)
{
    g_c_dlopen++;
    g_dlopen_base_seen = (unsigned long long)base;
    g_dlopen_off_seen = (unsigned long long)offset;
    snprintf(g_dlopen_path_seen, sizeof(g_dlopen_path_seen), "%s",
             path ? path : "(null)");
    g_dlopen_flags_seen = flags;
    hs_log("dlopen base=%llx off=%llx path=%s flags=%d",
           (unsigned long long)base, (unsigned long long)offset,
           path ? path : "(null)", flags);
    if (g_c_dlopen_null)
        return NULL;
    /* A real addon worker calls a7r3_log_init(O_CREAT|O_TRUNC) and writes its
     * markers.  Simulate that only for a successful dlopen. */
    if (g_dlopen_log_text)
        hs_set_addon_log(g_dlopen_log_text);
    return g_fake_handle;
}

/* ------------------------------------------------------ fake raw syscalls -- */
static int hs_fd_alloc(void)
{
    int i;
    for (i = 0; i < H_MAX_FDS; i++) {
        if (!g_fds[i].used)
            return i;
    }
    return -1;
}

static void hs_fd_close(int fd)
{
    if (fd < 0 || fd >= H_MAX_FDS || !g_fds[fd].used)
        return;
    if (g_fds[fd].heap)
        free(g_fds[fd].data);
    memset(&g_fds[fd], 0, sizeof(g_fds[fd]));
}

static int hs_fd_open_text(const char *text, size_t len, int is_proc)
{
    int fd = hs_fd_alloc();
    unsigned char *copy;
    if (fd < 0)
        return -24;
    copy = (unsigned char *)malloc(len + 1);
    if (!copy)
        return -12;
    memcpy(copy, text, len);
    copy[len] = 0;
    memset(&g_fds[fd], 0, sizeof(g_fds[fd]));
    g_fds[fd].used = 1;
    g_fds[fd].is_proc = is_proc;
    g_fds[fd].heap = 1;
    g_fds[fd].data = copy;
    g_fds[fd].size = (uint32_t)len;
    return fd;
}

static char *hs_build_modules_text(void)
{
    if (g_modules_override) {
        char *b = (char *)malloc(strlen(g_modules_override) + 1);
        if (!b)
            exit(3);
        strcpy(b, g_modules_override);
        return b;
    }
    if (g_module_loaded && g_modules_report) {
        const char *s = "a7r3_fl4 2048 0 - Live 0x00000000\n"
                        "othermod 1000 1 - Live 0x00000000\n";
        char *b = (char *)malloc(strlen(s) + 1);
        if (!b)
            exit(3);
        strcpy(b, s);
        return b;
    }
    {
        const char *s = "othermod 1000 0 - Live 0x00000000\n";
        char *b = (char *)malloc(strlen(s) + 1);
        if (!b)
            exit(3);
        strcpy(b, s);
        return b;
    }
}

intptr_t a7r3p_port_test_syscall(long nr, intptr_t a1, intptr_t a2,
                                 intptr_t a3, intptr_t a4, intptr_t a5)
{
    (void)a4;
    (void)a5;
    switch (nr) {
    case 5: { /* open */
        const char *path = (const char *)(uintptr_t)a1;
        long flags = (long)a2;
        int fd;
        g_c_sys_open++;
        hs_log("sys_open %s flags=%lx", path ? path : "(null)", (unsigned long)flags);
        if (!path)
            return -2;
        if (strcmp(path, "/proc/self/maps") == 0) {
            const char *t = g_maps_override ? g_maps_override : g_maps_text;
            if (!t)
                return -2;
            return hs_fd_open_text(t, strlen(t), 1);
        }
        if (strcmp(path, "/proc/mounts") == 0) {
            const char *t = g_mounts_text ? g_mounts_text : "";
            return hs_fd_open_text(t, strlen(t), 1);
        }
        if (strcmp(path, "/proc/uptime") == 0)
            return hs_fd_open_text(g_uptime_text, strlen(g_uptime_text), 1);
        if (strcmp(path, "/proc/modules") == 0) {
            char *t = hs_build_modules_text();
            fd = hs_fd_open_text(t, strlen(t), 1);
            free(t);
            return fd;
        }
        if (strcmp(path, A7R3P_A7R3A_ADDON_LOG) == 0) {
            if (!g_addon_log_text)
                return -2;
            return hs_fd_open_text(g_addon_log_text, strlen(g_addon_log_text), 1);
        }
        if (strcmp(path, A7R3P_A7R3A_ADDON_ARM) == 0 ||
            strcmp(path, A7R3P_A7R3A_ADDON_OFF) == 0 ||
            strcmp(path, A7R3P_A7R3A_ADDON_QUIT) == 0) {
            int *flag = strcmp(path, A7R3P_A7R3A_ADDON_ARM) == 0 ? &g_tmp_arm :
                        strcmp(path, A7R3P_A7R3A_ADDON_OFF) == 0 ? &g_tmp_off :
                                                                    &g_tmp_quit;
            if (flags & 3) {
                if (strcmp(path, A7R3P_A7R3A_ADDON_ARM) == 0 &&
                    g_sys_open_arm_fail)
                    return -13;
                if ((flags & 0100) == 0)
                    return -2;
                if ((flags & 0200) && (*flag || g_sys_open_eexist))
                    return -17;
                *flag = 1;
                return hs_fd_open_text("", 0, 0);
            }
            if (!*flag)
                return -2;
            return hs_fd_open_text("", 0, 0);
        }
        if (strcmp(path, A7R3P_A7R3A_SMOKE_RESULT_PATH) == 0) {
            if (flags & 3) {
                if ((flags & 0100) == 0)
                    return -2;
                if ((flags & 0200) != 0 && g_smoke_created)
                    return -17;
                g_smoke_created = 1;
                g_smoke_size = 0;
                fd = hs_fd_alloc();
                if (fd < 0)
                    return -24;
                memset(&g_fds[fd], 0, sizeof(g_fds[fd]));
                g_fds[fd].used = 1;
                g_fds[fd].is_smoke = 1;
                g_fds[fd].writable = 1;
                g_fds[fd].data = g_smoke_buf;
                g_fds[fd].size = 0;
                g_fds[fd].pos = 0;
                return fd;
            }
            if (!g_smoke_created)
                return -2;
            fd = hs_fd_alloc();
            if (fd < 0)
                return -24;
            memset(&g_fds[fd], 0, sizeof(g_fds[fd]));
            g_fds[fd].used = 1;
            g_fds[fd].is_smoke = 1;
            g_fds[fd].writable = 0;
            g_fds[fd].data = g_smoke_buf;
            g_fds[fd].size = g_smoke_size;
            g_fds[fd].pos = 0;
            return fd;
        }
        if (strcmp(path, A7R3P_A7R3A_STAGE_PATH) == 0) {
            g_c_probe_stage_open++;
            if (flags & 3) {
                if ((flags & 0100) == 0)
                    return -2; /* O_CREAT required to create stage */
                if ((flags & 0200) != 0 &&
                    (g_stage_created || g_sys_open_eexist))
                    return -17; /* O_EXCL fails if anything is still there */
                if ((flags & 01000) != 0)
                    g_stage_size = 0;
                g_stage_created = 1;
                fd = hs_fd_alloc();
                if (fd < 0)
                    return -24;
                memset(&g_fds[fd], 0, sizeof(g_fds[fd]));
                g_fds[fd].used = 1;
                g_fds[fd].is_stage = 1;
                g_fds[fd].writable = 1;
                g_fds[fd].data = g_stage;
                g_fds[fd].size = g_stage_size;
                g_fds[fd].pos = 0;
                return fd;
            }
            if (!g_stage_created)
                return -2;
            fd = hs_fd_alloc();
            if (fd < 0)
                return -24;
            memset(&g_fds[fd], 0, sizeof(g_fds[fd]));
            g_fds[fd].used = 1;
            g_fds[fd].is_stage = 1;
            g_fds[fd].writable = 0;
            g_fds[fd].data = g_stage;
            g_fds[fd].size = g_stage_size;
            g_fds[fd].pos = 0;
            return fd;
        }
        return -2;
    }
    case 3: { /* read */
        int fd = (int)a1;
        unsigned char *buf = (unsigned char *)(uintptr_t)a2;
        uint32_t want = (uint32_t)a3;
        struct hs_fd *f;
        uint32_t n;
        g_c_sys_read++;
        if (fd < 0 || fd >= H_MAX_FDS || !g_fds[fd].used || !buf)
            return -9;
        f = &g_fds[fd];
        if (f->pos >= f->size)
            return 0;
        n = want;
        if (n > f->size - f->pos)
            n = f->size - f->pos;
        if (g_sys_read_chunk_limit > 0 && n > (uint32_t)g_sys_read_chunk_limit)
            n = (uint32_t)g_sys_read_chunk_limit;
        memcpy(buf, f->data + f->pos, n);
        f->pos += n;
        if (f->is_stage && !f->writable && g_stage_read_corrupt && n > 0) {
            g_stage_read_corrupt = 0;
            buf[0] ^= 0xFF;
            hs_log("sys_read stage CORRUPTED-FOR-READBACK");
        }
        return (intptr_t)n;
    }
    case 4: { /* write */
        int fd = (int)a1;
        const unsigned char *buf = (const unsigned char *)(uintptr_t)a2;
        uint32_t want = (uint32_t)a3;
        struct hs_fd *f;
        uint32_t n;
        g_c_sys_write++;
        if (fd == (int)A7R3P_A7R3A_FD_ABI) {
            g_c_sys_write_abi++;
            hs_log("write FD_ABI -> %d", g_abi_rc);
            return (intptr_t)g_abi_rc;
        }
        if (fd == (int)A7R3P_A7R3A_FD_STAT) {
            g_c_sys_write_abi++;
            hs_log("write FD_STAT -> %d", g_stat_rc);
            return (intptr_t)g_stat_rc;
        }
        if (g_sys_write_eintr_once) {
            g_sys_write_eintr_once = 0;
            hs_log("sys_write EINTR");
            return -4;
        }
        if (fd < 0 || fd >= H_MAX_FDS || !g_fds[fd].used || !buf)
            return -9;
        f = &g_fds[fd];
        if (f->is_smoke && f->writable) {
            n = want;
            if (g_sys_write_chunk_limit > 0 &&
                n > (uint32_t)g_sys_write_chunk_limit)
                n = (uint32_t)g_sys_write_chunk_limit;
            if (f->pos + n > (uint32_t)sizeof(g_smoke_buf))
                return -28; /* ENOSPC in the tiny fake marker buffer */
            memcpy(g_smoke_buf + f->pos, buf, n);
            f->pos += n;
            if (f->pos > g_smoke_size)
                g_smoke_size = f->pos;
            return (intptr_t)n;
        }
        if (!f->is_stage || !f->writable)
            return -9; /* raw write() is only allowed to the tmpfs stage */
        n = want;
        if (g_sys_write_chunk_limit > 0 && n > (uint32_t)g_sys_write_chunk_limit)
            n = (uint32_t)g_sys_write_chunk_limit;
        if (f->pos + n > g_stage_cap) {
            uint32_t ncap = f->pos + n + 4096u;
            unsigned char *nd = (unsigned char *)realloc(g_stage, ncap);
            if (!nd)
                return -12;
            g_stage = nd;
            g_stage_cap = ncap;
            f->data = g_stage;
        }
        memcpy(g_stage + f->pos, buf, n);
        f->pos += n;
        if (f->pos > g_stage_size)
            g_stage_size = f->pos;
        g_c_sys_write_stage++;
        return (intptr_t)n;
    }
    case 6: { /* close */
        int fd = (int)a1;
        g_c_sys_close++;
        if (fd < 0 || fd >= H_MAX_FDS || !g_fds[fd].used)
            return -9;
        hs_fd_close(fd);
        return 0;
    }
    case 10: { /* unlink */
        const char *path = (const char *)(uintptr_t)a1;
        g_c_unlink++;
        g_c_sys_unlink++;
        hs_log("sys_unlink %s", path ? path : "(null)");
        if (g_sys_unlink_forced_rc)
            return (intptr_t)g_sys_unlink_forced_rc;
        if (!path)
            return -14;
        if (strcmp(path, A7R3P_A7R3A_STAGE_PATH) == 0) {
            if (!g_stage_created)
                return -2;
            g_stage_created = 0;
            g_stage_size = 0;
            return 0;
        }
        if (strcmp(path, A7R3P_A7R3A_ADDON_LOG) == 0) {
            if (!g_addon_log_text)
                return -2;
            hs_set_addon_log(NULL);
            return 0;
        }
        if (strcmp(path, A7R3P_A7R3A_SMOKE_RESULT_PATH) == 0) {
            if (!g_smoke_created)
                return -2;
            g_smoke_created = 0;
            g_smoke_size = 0;
            return 0;
        }
        if (strcmp(path, A7R3P_A7R3A_ADDON_ARM) == 0) {
            if (!g_tmp_arm)
                return -2;
            g_tmp_arm = 0;
            return 0;
        }
        if (strcmp(path, A7R3P_A7R3A_ADDON_OFF) == 0) {
            if (!g_tmp_off)
                return -2;
            g_tmp_off = 0;
            return 0;
        }
        if (strcmp(path, A7R3P_A7R3A_ADDON_QUIT) == 0) {
            if (!g_tmp_quit)
                return -2;
            g_tmp_quit = 0;
            return 0;
        }
        return -2;
    }
    case 21: { /* mount(source,target,fstype,flags,data) */
        const char *src = (const char *)(uintptr_t)a1;
        const char *tgt = (const char *)(uintptr_t)a2;
        const char *fst = (const char *)(uintptr_t)a3;
        const char *dat = (const char *)(uintptr_t)a5;
        g_c_sys_mount++;
        hs_log("sys_mount src=%s target=%s fstype=%s flags=%ld data=%s",
               src ? src : "-", tgt ? tgt : "-", fst ? fst : "-",
               (long)a4, dat ? dat : "-");
        if (!src || !tgt || !fst || !dat ||
            strcmp(src, "tmpfs") != 0 || strcmp(tgt, "/tmp_bt") != 0 ||
            strcmp(fst, "tmpfs") != 0 || a4 != 0 ||
            strcmp(dat, "size=16M") != 0) {
            hs_log("INVARIANT mount wrong arguments");
            g_bad++;
            return -22;
        }
        if (g_mount_rc == 0 && g_mount_effect)
            hs_fake_mount_tmpfs();
        return (intptr_t)g_mount_rc;
    }
    case 118: { /* fsync */
        int fd = (int)a1;
        g_c_sys_fsync++;
        hs_log("sys_fsync fd=%d", fd);
        if (fd < 0 || fd >= H_MAX_FDS || !g_fds[fd].used)
            return -9;
        return (intptr_t)g_sys_fsync_rc;
    }
    case 196: { /* lstat64(path, statbuf) */
        const char *path = (const char *)(uintptr_t)a1;
        uint8_t *buf = (uint8_t *)(uintptr_t)a2;
        uint32_t mode;
        g_c_sys_lstat++;
        if (!path || !buf || strcmp(path, "/tmp_bt") != 0) {
            hs_log("INVARIANT lstat64 wrong path");
            g_bad++;
            return -22;
        }
        if (!g_lstat_exists)
            return -2; /* ENOENT */
        memset(buf, 0, 128);
        mode = g_lstat_mode;
        memcpy(buf + A7R3P_A7R3A_STAT64_MODE_OFF, &mode, sizeof(mode));
        hs_log("sys_lstat64 %s mode=%x", path, (unsigned)mode);
        return 0;
    }
    case 128: { /* init_module */
        g_c_sys_init_module++;
        if (a3 != 0)
            g_c_init_module_uargs_nonnull++;
        hs_log("sys_init_module image_len=%ld uargs_nonnull=%d",
               (long)a2, a3 != 0);
        if (g_init_module_rc == 0)
            g_module_loaded = 1;
        return (intptr_t)g_init_module_rc;
    }
    case 162: { /* nanosleep */
        struct { int32_t sec; int32_t nsec; } *req =
            (void *)(uintptr_t)a1;
        struct { int32_t sec; int32_t nsec; } *rem =
            (void *)(uintptr_t)a2;
        unsigned long long ms;
        g_c_sys_sleep++;
        if (!req)
            return -14;
        ms = (unsigned long long)req->sec * 1000ULL +
             (unsigned long long)req->nsec / 1000000ULL;
        g_sleep_requested_ms += ms;
        hs_log("nanosleep %llu ms", ms);
        if (g_sleep_fail_rc != 0)
            return (intptr_t)g_sleep_fail_rc;
        if (g_sleep_interrupts_left > 0 && rem) {
            unsigned long long left;
            g_sleep_interrupts_left--;
            /* emulate a signal after half the requested time: the kernel
             * returns the remaining time in rem. */
            left = ms / 2ULL;
            rem->sec = (int32_t)(left / 1000ULL);
            rem->nsec = (int32_t)((left % 1000ULL) * 1000000ULL);
            return -4; /* -EINTR */
        }
        if (g_grace_log_switch_after > 0u) {
            g_grace_log_switch_after--;
            if (g_grace_log_switch_after == 0u && g_grace_log_after)
                hs_set_addon_log(g_grace_log_after);
        }
        return 0;
    }
    default:
        hs_log("syscall unknown nr=%ld", nr);
        return -38;
    }
}

/* ------------------------------------------------------ setup helpers ----- */
static void hs_reset_state(void)
{
    int i;
    hs_sd_clear();
    hs_free_texts();
    g_sd_drive_index = 0;
    for (i = 0; i < H_MAX_FDS; i++)
        hs_fd_close(i);
    free(g_stage);
    g_stage = NULL;
    g_stage_size = 0;
    g_stage_cap = 0;
    g_stage_created = 0;
    memset(g_smoke_buf, 0, sizeof(g_smoke_buf));
    g_smoke_size = 0;
    g_smoke_created = 0;
    g_tmp_arm = g_tmp_off = g_tmp_quit = 0;
    g_fsfirst_error = 0;
    g_fsnext_error_at = -1;
    g_fsnext_error_code = 0;
    g_fs_enum_active = 0;
    g_fs_enum_count = 0;
    g_fs_enum_idx = 0;
    memset(g_fs_enum_ids, 0, sizeof(g_fs_enum_ids));
    g_sys_unlink_forced_rc = 0;
    g_sys_open_eexist = 0;
    g_sys_open_arm_fail = 0;
    g_log_len = 0;
    g_log[0] = 0;

    memset(g_drv_blob, 0, sizeof(g_drv_blob));
    memset(g_ctx, 0, sizeof(g_ctx));
    memset(g_state, 0, sizeof(g_state));
    memset(g_get_mutex_rc, 0, sizeof(g_get_mutex_rc));
    memset(g_drive_present, 0, sizeof(g_drive_present));
    memset(g_locked, 0, sizeof(g_locked));
    memset(g_handles, 0, sizeof(g_handles));
    memset(g_fds, 0, sizeof(g_fds));
    g_bad = 0;
    g_mount_mask = 0;
    g_c_get_drv = g_c_get_mutex = g_c_unlock = g_c_set_ctx = 0;
    g_c_fopen_r = g_c_fopen_w = g_c_fread = g_c_fwrite = 0;
    g_c_pf_fsync = g_c_pf_fclose = g_c_mounts = 0;
    g_c_dlopen = g_c_dlopen_null = g_c_init_module_probe = 0;
    g_pf_fsync_rc = g_pf_fclose_rc = 0;
    g_fopen_r_fail = g_fopen_w_fail = 0;
    g_unlock_fail = 0;
    g_fwrite_fail = 0;
    g_fwrite_zero_after = -1;
    g_fread_chunk_limit = g_fwrite_chunk_limit = 0;
    g_corrupt_state_on_read = 0;
    g_corrupt_armed = 0;
    g_cur_ctx = NULL;
    g_dlopen_base_seen = 0;
    g_dlopen_off_seen = 0;
    g_dlopen_path_seen[0] = 0;
    g_dlopen_flags_seen = 0;
    g_dlopen_log_text = NULL;

    g_sys_read_chunk_limit = g_sys_write_chunk_limit = 0;
    g_sys_write_eintr_once = 0;
    g_sys_fsync_rc = 0;
    g_sleep_interrupts_left = 0;
    g_sleep_requested_ms = 0;
    g_sleep_fail_rc = 0;
    g_abi_rc = 3;
    g_stat_rc = 0;
    g_get_drv_ignore_mask = 0;
    g_fsys_mount_rc = -5;
    g_fsys_mount_effect = 0;
    g_c_fsys_mount = 0;
    g_fsys_mount_path[0] = 0;
    g_fsys_mount_flags = 0;
    g_fsys_mount_bootinfo_nonnull = 0;
    g_mount_rc = 0;
    g_mount_effect = 1;
    g_lstat_exists = 1;
    g_lstat_mode = A7R3P_A7R3A_S_IFDIR | 0755u;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "1000.00 2000.00\n");
    g_wait_ready_after_round = 0;
    g_wait_action = 0;
    g_grace_log_switch_after = 0;
    g_grace_log_after = NULL;
    g_init_module_rc = 0;
    g_module_loaded = 0;
    g_modules_report = 1;
    g_stage_read_corrupt = 0;
    memset(g_vu2_words, 0, sizeof(g_vu2_words));
    g_exec_script = 0;
    g_exec_map_is_ro = 0;
    g_exec_seen_patched = 0;
    g_exec_dis_rc = -99;
    g_exec_exec_rc1 = -99;
    g_exec_exec_rc2 = -99;

    g_c_sys_open = g_c_sys_read = g_c_sys_write = g_c_sys_fsync = 0;
    g_c_sys_close = g_c_sys_init_module = g_c_sys_sleep = 0;
    g_c_init_module_uargs_nonnull = 0;
    g_c_sys_mount = g_c_sys_lstat = 0;
    g_c_sys_write_stage = g_c_sys_write_abi = 0;
    g_c_probe_stage_open = 0;
    g_c_fsfirst = g_c_fsnext = g_c_unlink = g_c_sys_unlink = 0;
}

static struct a7r3p_a7r3a_dev g_dev;

/* Configure one fake driver.  `name` is copied to drv+0x954; state pointer
 * and ctx pointer are valid targets unless overridden afterwards. */
static void hs_set_drive(int i, const char *name, uint32_t fs, uint32_t state)
{
    uint8_t *b = (uint8_t *)&g_drv_blob[i][0];
    uintptr_t p;
    memset(b, 0, H_DRV_BLOB);
    snprintf((char *)b + 0x954, 64, "%s", name);
    /* measured A-drive contract: drive A uses PF letter 'E' */
    b[0x0a] = (i == 0) ? (char)A7R3P_A7R3A_SD_PF_LETTER : (char)('A' + i);
    b[0x920] = (uint8_t)fs;
    p = (uintptr_t)&g_ctx[i][0];
    memcpy(b + 0x250, &p, sizeof(p));
    p = (uintptr_t)&g_state[i];
    memcpy(b + 0x135c, &p, sizeof(p));
    g_state[i] = state;
    g_get_mutex_rc[i] = 0;
    g_drive_present[i] = 1;
}

static void hs_set_drive_ptr_field(int i, unsigned off, uintptr_t value)
{
    uint8_t *b = (uint8_t *)&g_drv_blob[i][0];
    memcpy(b + off, &value, sizeof(value));
}

static void hs_set_drive_pf(int i, char pf)
{
    uint8_t *b = (uint8_t *)&g_drv_blob[i][0];
    b[0x0a] = (uint8_t)pf;
}

/* Fresh scenario state: clears everything and builds fake /proc/self/maps. */
static void hs_setup(void)
{
    hs_reset_state();
    g_maps_text = hs_build_maps_text();
    g_mounts_text = NULL;
    g_modules_override = NULL;
    g_maps_override = NULL;
    memset(&g_dev, 0, sizeof(g_dev));
    g_fake_handle = (void *)(uintptr_t)0x1234;
}

/* Select drive A as a confirmed-FAT /dev/mmcblk0 and prepare fake Fsys. */
static int hs_select_ok(void)
{
    int ok;
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 1u;
    hs_fill_fake_fsys(&g_dev);
    ok = a7r3p_a7r3a_select_drive(&g_dev);
    return ok;
}

static int hs_locks_held(void)
{
    int i, n = 0;
    for (i = 0; i < H_MAX_DRIVES; i++)
        n += g_locked[i] ? 1 : 0;
    return n;
}

static unsigned long long hs_u64(uint64_t v)
{
    return (unsigned long long)v;
}

static void hs_print_common(void)
{
    printf("COUNT get_drv=%u get_mutex=%u unlock=%u set_ctx=%u\n",
           g_c_get_drv, g_c_get_mutex, g_c_unlock, g_c_set_ctx);
    printf("COUNT fsys_mount=%u\n", g_c_fsys_mount);
    printf("COUNT fopen_r=%u fopen_w=%u fread=%u fwrite=%u pf_fsync=%u pf_fclose=%u get_mounts=%u\n",
           g_c_fopen_r, g_c_fopen_w, g_c_fread, g_c_fwrite, g_c_pf_fsync,
           g_c_pf_fclose, g_c_mounts);
    printf("COUNT sys_open=%u sys_read=%u sys_write=%u sys_write_stage=%u sys_write_abi=%u sys_fsync=%u sys_close=%u sys_sleep=%u sys_init_module=%u\n",
           g_c_sys_open, g_c_sys_read, g_c_sys_write, g_c_sys_write_stage,
           g_c_sys_write_abi, g_c_sys_fsync, g_c_sys_close, g_c_sys_sleep,
           g_c_sys_init_module);
    printf("COUNT dlopen=%u dlopen_null=%u\n", g_c_dlopen, g_c_dlopen_null);
    printf("COUNT fsfirst=%u fsnext=%u unlink=%u sys_unlink=%u\n",
           g_c_fsfirst, g_c_fsnext, g_c_unlink, g_c_sys_unlink);
    printf("RESULT addon_markers arm=%d off=%d quit=%d\n",
           g_tmp_arm, g_tmp_off, g_tmp_quit);
    printf("RESULT bad=%d locks_held=%d ctx_null=%d\n", g_bad, hs_locks_held(),
           g_cur_ctx == NULL ? 1 : 0);
    printf("RESULT dlopen_base=%llx dlopen_off=%llx dlopen_flags=%d dlopen_path=%s\n",
           g_dlopen_base_seen, g_dlopen_off_seen, g_dlopen_flags_seen,
           g_dlopen_path_seen[0] ? g_dlopen_path_seen : "-");
    printf("RESULT sleep_requested_ms=%llu\n", g_sleep_requested_ms);
    printf("RESULT selected=%d letter=%c index=%d fs=%u name=%s fl4=%d handle=%d\n",
           g_dev.selected, g_dev.drive_letter ? g_dev.drive_letter : '-',
           g_dev.drive_index, g_dev.fs_type, g_dev.dev_name[0] ? g_dev.dev_name : "-",
           g_dev.fl4_verified, g_dev.plugin_handle != NULL);
    printf("RESULT module_loaded=%d poisoned=%d\n", g_module_loaded,
           g_dev.lock_poisoned);
    printf("----LOG----\n%s", g_log);
}

/* ---------------------------------------------------------- pack helpers -- */
static uint32_t hs_le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void hs_put_le32(FILE *f, uint32_t v)
{
    unsigned char b[4];
    b[0] = (unsigned char)v;
    b[1] = (unsigned char)(v >> 8);
    b[2] = (unsigned char)(v >> 16);
    b[3] = (unsigned char)(v >> 24);
    fwrite(b, 1, 4, f);
}

static int hs_read_pack(const char *path)
{
    FILE *f = fopen(path, "rb");
    unsigned char h[4];
    if (!f)
        return -1;
    for (;;) {
        uint32_t nl, sz;
        char nm[32];
        unsigned char *d;
        if (fread(h, 1, 4, f) != 4)
            break;
        nl = hs_le32(h);
        if (nl == 0 || nl >= sizeof(nm)) {
            fclose(f);
            return -1;
        }
        if (fread(nm, 1, nl, f) != nl) {
            fclose(f);
            return -1;
        }
        nm[nl] = 0;
        if (fread(h, 1, 4, f) != 4) {
            fclose(f);
            return -1;
        }
        sz = hs_le32(h);
        d = (unsigned char *)malloc(sz ? sz : 1);
        if (!d) {
            fclose(f);
            return -1;
        }
        if (sz && fread(d, 1, sz, f) != sz) {
            free(d);
            fclose(f);
            return -1;
        }
        hs_set_sd_data(nm, d, sz);
        free(d);
    }
    fclose(f);
    return 0;
}

static int hs_write_pack(const char *path)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f)
        return -1;
    for (i = 0; i < g_nsd; i++) {
        uint32_t nl = (uint32_t)strlen(g_sd[i].name);
        hs_put_le32(f, nl);
        fwrite(g_sd[i].name, 1, nl, f);
        hs_put_le32(f, g_sd[i].size);
        if (g_sd[i].size)
            fwrite(g_sd[i].data, 1, g_sd[i].size, f);
    }
    fclose(f);
    return 0;
}

/* -------------------------------------------------------------- scenarios -- */

static void scenario_gate(void)
{
    static const char *names[] = {
        "/dev/mmcblk0", "/dev/mmcblk0p1", "/dev/mmc", "/dev/mmcb",
        "/dev/nflasha10", "/dev/mmcblk0/../x", "/dev/mmcblk0p1 ", "x/dev/mmcblk0"
    };
    static const uint32_t fss[] = { 0u, 0x03u, 0x04u, 0x10u, 0x2Au, 0xFFu };
    unsigned i, j;
    hs_setup();
    printf("RESULT fat_confirmed=%d\n", a7r3p_a7r3a_fat_confirmed());
    for (i = 0; i < sizeof(fss) / sizeof(fss[0]); i++) {
        unsigned mask = 0;
        for (j = 0; j < sizeof(names) / sizeof(names[0]); j++) {
            if (a7r3p_a7r3a_drive_allowed(names[j], (uint32_t)strlen(names[j]),
                                          fss[i]))
                mask |= (1u << j);
        }
        printf("RESULT gate fs=%u names_mask=%x\n", fss[i], mask);
    }
    /* name-only whitelist is independent of the FAT sentinel */
    for (j = 0; j < sizeof(names) / sizeof(names[0]); j++)
        printf("RESULT name_ok idx=%u allowed=%d\n", j,
               a7r3p_a7r3a_name_allowed(names[j]));
    {
        static const char *files[] = {
            "DISABLE", "STATE.BIN", "SLOT_A.MF", "SLOT_B.MF", "PLUGIN_A.SO",
            "PLUGIN_B.SO", "FL4_A.KO", "FL4_B.KO", "STATE.BIN ", "../STATE.BIN",
            "CONFIG.CFG", "SLOT_C.MF", ""
        };
        for (j = 0; j < sizeof(files) / sizeof(files[0]); j++)
            printf("RESULT file_ok idx=%u allowed=%d\n", j,
                   a7r3p_a7r3a_name_allowed(files[j]));
    }
    if (!a7r3p_a7r3a_fat_confirmed()) {
        /* Compile-time FAT override set to an unconfirmed sentinel: fail
         * closed before any syscall/Fsys. */
        struct a7r3p_a7r3a_dev *d = &g_dev;
        int rc;
        hs_set_drive(0, "/dev/mmcblk0", 0x2A, 0);
        g_mount_mask = 1u;
        hs_fill_fake_fsys(d);
        g_c_sys_open = 0;
        g_c_get_drv = 0;
        rc = a7r3p_a7r3a_init(d);
        printf("RESULT init_rc rc=%d sys_open=%u get_drv=%u selected=%d\n", rc,
               g_c_sys_open, g_c_get_drv, d->selected);
        {
            uint8_t buf[16];
            uint32_t n = 0;
            int rr = a7r3p_a7r3a_read_file(d, "STATE.BIN", buf, sizeof(buf), &n);
            printf("RESULT read_rc rc=%d sys_open=%u get_drv=%u\n", rr, g_c_sys_open,
                   g_c_get_drv);
        }
    }
    hs_print_common();
}

static void scenario_select(void)
{
    int ok;
    hs_setup();
    /* ONLY A is probed.  B is present in the mount mask and is nflash: it
     * must never be touched (get_drv/get_mutex count stays 1). */
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive(1, "/dev/nflasha10", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive(2, "/dev/mmcblk1", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 7u;
    hs_fill_fake_fsys(&g_dev);
    ok = a7r3p_a7r3a_select_drive(&g_dev);
    printf("RESULT select_ok rc=%d drive_is_allowed=%d sd_available=%d\n", ok,
           a7r3p_a7r3a_drive_is_allowed(&g_dev),
           a7r3p_a7r3a_sd_available(&g_dev));
    hs_print_common();
}

static void scenario_select_reject(void)
{
    int ok;
    hs_setup();
    /* A is TNTFS (rejected); B is a valid-looking mmc drive but MUST NOT be
     * probed because only drive A is ever a candidate. */
    hs_set_drive(0, "/dev/mmcblk0", 0x10, 0);
    hs_set_drive(1, "/dev/mmcblk1", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive(2, "/dev/nflasha10", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 7u;
    hs_fill_fake_fsys(&g_dev);
    ok = a7r3p_a7r3a_select_drive(&g_dev);
    printf("RESULT select_ok rc=%d drive_is_allowed=%d sd_available=%d\n", ok,
           a7r3p_a7r3a_drive_is_allowed(&g_dev),
           a7r3p_a7r3a_sd_available(&g_dev));
    hs_print_common();
}

static void scenario_select_no_a(void)
{
    int ok;
    hs_setup();
    /* Only the B bit is set: no A => refuse without calling get_drv at all. */
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive(1, "/dev/mmcblk1", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 2u;
    hs_fill_fake_fsys(&g_dev);
    ok = a7r3p_a7r3a_select_drive(&g_dev);
    printf("RESULT select_ok rc=%d selected=%d\n", ok, g_dev.selected);
    hs_print_common();
}

static void scenario_select_empty(void)
{
    int ok;
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 0u; /* get_mount_drives()==0 must not be guessed as 0x3 */
    hs_fill_fake_fsys(&g_dev);
    ok = a7r3p_a7r3a_select_drive(&g_dev);
    printf("RESULT select_ok rc=%d selected=%d\n", ok, g_dev.selected);
    hs_print_common();
}

static void scenario_select_pf(void)
{
    /* R3-style PF: any 'A'..'Z' is accepted as-is; anything else falls back
     * to the drive letter.  Old E-only expectation no longer applies. */
    static const char pfs[] = { 'E', 'A', 'B', 'F', '?', 'a' };
    unsigned k;

    for (k = 0; k < sizeof(pfs) / sizeof(pfs[0]); k++) {
        int ok;
        hs_setup();
        hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
        hs_set_drive_pf(0, pfs[k]);
        g_mount_mask = 1u;
        hs_fill_fake_fsys(&g_dev);
        ok = a7r3p_a7r3a_select_drive(&g_dev);
        printf("RESULT select_pf pf=%c ok=%d selected=%d get_drv=%u get_mutex=%u unlock=%u set_ctx=%u letter=%c pf_letter=%c\n",
               pfs[k], ok, g_dev.selected, g_c_get_drv, g_c_get_mutex,
               g_c_unlock, g_c_set_ctx,
               g_dev.drive_letter ? g_dev.drive_letter : '-',
               g_dev.pf_letter ? g_dev.pf_letter : '-');
    }
    hs_print_common();
}

static void scenario_select_ctxnull(void)
{
    int ok;
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive_ptr_field(0, 0x250, 0); /* NULL ctx */
    g_mount_mask = 1u;
    hs_fill_fake_fsys(&g_dev);
    ok = a7r3p_a7r3a_select_drive(&g_dev);
    printf("RESULT select_ok rc=%d selected=%d\n", ok, g_dev.selected);
    hs_print_common();
}

static void scenario_lockfail(void)
{
    int ok;
    unsigned before;
    uint8_t buf[16];
    uint32_t n = 0;
    int r1, r2;
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive(1, "/dev/mmcblk1", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_get_mutex_rc[0] = -1; /* get_drv succeeded, but no mutex id: poison */
    g_mount_mask = 3u;
    hs_fill_fake_fsys(&g_dev);
    ok = a7r3p_a7r3a_select_drive(&g_dev);
    before = g_c_get_drv + g_c_get_mutex + g_c_unlock + g_c_sys_open;
    r1 = a7r3p_a7r3a_read_file(&g_dev, "STATE.BIN", buf, sizeof(buf), &n);
    r2 = a7r3p_a7r3a_path_exists(&g_dev, "DISABLE");
    printf("RESULT select_ok rc=%d poisoned=%d selected=%d read_rc=%d exists_rc=%d fm_after=%u fm_before=%u\n",
           ok, g_dev.lock_poisoned, g_dev.selected, r1, r2,
           g_c_get_drv + g_c_get_mutex + g_c_unlock + g_c_sys_open, before);
    hs_print_common();
}

static void scenario_maps(void)
{
    struct a7r3p_a7r3a_dev *d = &g_dev;
    const char *m1 =
        "70000000-70001000 r-xp 00000000 00:00 0 /opt/noise/libInfraFsys.so.bak\n"
        "71000000-71020000 r-xp 00000000 00:00 0 /usr/lib/libInfraFsys.so\n"
        "72000000-72030000 r--p 00000000 00:00 0 /usr/lib/libInfraFsys.so\n"
        "73000000-73010000 ---p 00000000 00:00 0 /usr/lib/libInfraFsys.so\n"
        "74000000-74002000 r-xp 00000000 00:00 0 /usr/lib/libdl-2.11.2.so\n"
        "75000000-75001000 rw-p 00000000 00:00 0 [heap]\n";
    char *big;
    int rc;
    hs_setup();
    g_maps_override = (char *)malloc(strlen(m1) + 1);
    if (!g_maps_override)
        exit(3);
    strcpy(g_maps_override, m1);
    g_sys_read_chunk_limit = 7; /* exercise line assembly across reads */
    rc = a7r3p_a7r3a_maps_load(&d->maps);
    printf("RESULT maps_rc rc=%d fsys_base=%llx libdl_base=%llx ranges=%u\n", rc,
           hs_u64(d->maps.fsys_base), hs_u64(d->maps.libdl_base),
           d->maps.range_count);
    printf("RESULT readable_in=%d at_lo=%d at_hi=%d below=%d null_len0=%d\n",
           a7r3p_a7r3a_maps_readable(&d->maps, (const void *)0x71000100u, 16),
           a7r3p_a7r3a_maps_readable(&d->maps, (const void *)0x71000000u, 16),
           a7r3p_a7r3a_maps_readable(&d->maps, (const void *)0x7202FFF0u, 16),
           a7r3p_a7r3a_maps_readable(&d->maps, (const void *)0x72030000u, 1),
           a7r3p_a7r3a_maps_readable(&d->maps, (const void *)0x71000000u, 0));
    /* a malformed/overlong line must fail closed */
    big = (char *)malloc(4096);
    if (!big)
        exit(3);
    {
        unsigned i;
        for (i = 0; i < 600; i++)
            big[i] = 'a';
        big[600] = '\n';
        big[601] = 0;
    }
    free(g_maps_override);
    g_maps_override = big;
    rc = a7r3p_a7r3a_maps_load(&d->maps);
    printf("RESULT maps_overlong_rc rc=%d ranges=%u\n", rc, d->maps.range_count);
    hs_print_common();
}

static void scenario_read(void)
{
    static unsigned char pat160[160], pat96[96], pat1000[1000], pat200[200];
    uint8_t buf[1024];
    uint32_t n = 0;
    int r;
    unsigned i;
    unsigned b_gr;

    for (i = 0; i < sizeof(pat160); i++)
        pat160[i] = (unsigned char)(i * 7u + 1u);
    for (i = 0; i < sizeof(pat96); i++)
        pat96[i] = (unsigned char)(0xA5u ^ i);
    for (i = 0; i < sizeof(pat1000); i++)
        pat1000[i] = (unsigned char)(i * 13u + 5u);
    for (i = 0; i < sizeof(pat200); i++)
        pat200[i] = (unsigned char)(i * 3u + 9u);

    if (!hs_select_ok()) {
        printf("RESULT setup_failed=1\n");
        return;
    }
    hs_set_sd_data("SLOT_A.MF", pat160, (uint32_t)sizeof(pat160));
    hs_set_sd_data("STATE.BIN", pat96, (uint32_t)sizeof(pat96));
    hs_set_sd_data("PLUGIN_A.SO", pat1000, (uint32_t)sizeof(pat1000));
    hs_set_sd_data("DISABLE", pat200, (uint32_t)sizeof(pat200));
    g_fread_chunk_limit = 7;

    memset(buf, 0, sizeof(buf));
    r = a7r3p_a7r3a_read_file(&g_dev, "SLOT_A.MF", buf, 160, &n);
    printf("RESULT read_exact rc=%d len=%u match=%d\n", r, n,
           (r == A7R3P_FILE_OK && n == 160 &&
            memcmp(buf, pat160, 160) == 0));
    memset(buf, 0, sizeof(buf));
    n = 1234;
    r = a7r3p_a7r3a_read_file(&g_dev, "SLOT_A.MF", buf, 159, &n);
    printf("RESULT read_cap_small rc=%d len=%u\n", r, n);
    memset(buf, 0, sizeof(buf));
    n = 0;
    r = a7r3p_a7r3a_read_file(&g_dev, "SLOT_A.MF", buf, 1024, &n);
    printf("RESULT read_cap_big rc=%d len=%u match=%d\n", r, n,
           (r == A7R3P_FILE_OK && n == 160 &&
            memcmp(buf, pat160, 160) == 0));
    n = 0;
    r = a7r3p_a7r3a_read_file(&g_dev, "SLOT_B.MF", buf, 160, &n);
    printf("RESULT read_missing rc=%d len=%u\n", r, n);
    n = 0;
    r = a7r3p_a7r3a_read_file(&g_dev, "PLUGIN_A.SO", buf, 1000, &n);
    printf("RESULT read_1000 rc=%d len=%u match=%d\n", r, n,
           (r == A7R3P_FILE_OK && n == 1000 &&
            memcmp(buf, pat1000, 1000) == 0));
    n = 0;
    r = a7r3p_a7r3a_read_file(&g_dev, "PLUGIN_A.SO", buf, 999, &n);
    printf("RESULT read_1000_smallcap rc=%d len=%u\n", r, n);
    n = 0;
    r = a7r3p_a7r3a_read_file(&g_dev, "DISABLE", buf, 2, &n);
    printf("RESULT read_disable_smallcap rc=%d len=%u\n", r, n);
    n = 0;
    r = a7r3p_a7r3a_read_file(&g_dev, "STATE.BIN", buf, 0, &n);
    printf("RESULT read_cap0 rc=%d len=%u\n", r, n);

    b_gr = g_c_get_drv;
    n = 77;
    r = a7r3p_a7r3a_read_file(&g_dev, "../STATE.BIN", buf, sizeof(buf), &n);
    printf("RESULT read_badname rc=%d len=%u fsys_delta=%u\n", r, n,
           g_c_get_drv - b_gr);
    {
        unsigned before = g_c_get_drv;
        r = a7r3p_a7r3a_read_file(&g_dev, "SLOT_A.MF ", buf, sizeof(buf), &n);
        printf("RESULT read_badname_space rc=%d fsys_delta=%u\n", r,
               g_c_get_drv - before);
    }

    r = a7r3p_a7r3a_path_exists(&g_dev, "DISABLE");
    printf("RESULT exists_disable rc=%d\n", r);
    r = a7r3p_a7r3a_path_exists(&g_dev, "SLOT_B.MF");
    printf("RESULT exists_missing rc=%d\n", r);
    r = a7r3p_a7r3a_path_exists(&g_dev, "../DISABLE");
    printf("RESULT exists_badname rc=%d\n", r);

    hs_print_common();
}

static void scenario_write(void)
{
    static unsigned char st[96];
    struct hs_file *f;
    unsigned i;
    int r;
    unsigned b_getdrv, b_unlock;

    for (i = 0; i < sizeof(st); i++)
        st[i] = (unsigned char)(0x30u + i);

    if (!hs_select_ok()) {
        printf("RESULT setup_failed=1\n");
        return;
    }
    printf("RESULT write_invalid_name rc=%d get_drv=%u\n",
           a7r3p_a7r3a_write_file(&g_dev, "SLOT_A.MF", st, 96),
           g_c_get_drv);
    b_getdrv = g_c_get_drv;
    r = a7r3p_a7r3a_write_file(&g_dev, "STATE.BIN", st, 95);
    printf("RESULT write_bad_len rc=%d get_drv_delta=%u\n", r,
           g_c_get_drv - b_getdrv);

    g_fwrite_chunk_limit = 7;
    b_unlock = g_c_unlock;
    r = a7r3p_a7r3a_write_file(&g_dev, "STATE.BIN", st, 96);
    f = hs_find_sd("STATE.BIN");
    printf("RESULT write_ok rc=%d size=%u match=%d fsync=%u fwrite=%u fopen_w=%u fopen_r=%u fclose=%u unlock_delta=%u\n",
           r, f ? f->size : 0u,
           (f && f->size == 96 && memcmp(f->data, st, 96) == 0), g_c_pf_fsync,
           g_c_fwrite, g_c_fopen_w, g_c_fopen_r, g_c_pf_fclose,
           g_c_unlock - b_unlock);

    /* fsync failure: still close + unlock exactly once, report error */
    g_fwrite_chunk_limit = 0;
    g_pf_fsync_rc = -5;
    b_unlock = g_c_unlock;
    r = a7r3p_a7r3a_write_file(&g_dev, "STATE.BIN", st, 96);
    printf("RESULT write_fsync_fail rc=%d unlock_delta=%u\n", r,
           g_c_unlock - b_unlock);
    g_pf_fsync_rc = 0;

    /* short write: driver writes only 20 bytes then returns 0 */
    g_fwrite_zero_after = 20;
    b_unlock = g_c_unlock;
    r = a7r3p_a7r3a_write_file(&g_dev, "STATE.BIN", st, 96);
    printf("RESULT write_short rc=%d unlock_delta=%u\n", r,
           g_c_unlock - b_unlock);
    g_fwrite_zero_after = -1;

    /* fclose failure -> error, unlock still exactly once */
    g_pf_fclose_rc = -9;
    b_unlock = g_c_unlock;
    r = a7r3p_a7r3a_write_file(&g_dev, "STATE.BIN", st, 96);
    printf("RESULT write_close_fail rc=%d unlock_delta=%u\n", r,
           g_c_unlock - b_unlock);
    g_pf_fclose_rc = 0;

    /* readback sees a different byte -> error */
    g_corrupt_state_on_read = 1;
    g_corrupt_armed = 0;
    b_unlock = g_c_unlock;
    r = a7r3p_a7r3a_write_file(&g_dev, "STATE.BIN", st, 96);
    printf("RESULT write_readback_mismatch rc=%d unlock_delta=%u corrupt_left=%d\n",
           r, g_c_unlock - b_unlock, g_corrupt_state_on_read);

    hs_print_common();
    (void)b_getdrv;
}

static uint32_t hs_sha(const unsigned char *buf, uint32_t len,
                       uint8_t out[32])
{
    a7r3p_sha256(buf, (size_t)len, out);
    return len;
}

static void scenario_fl4(void)
{
    static unsigned char img[2048];
    uint8_t digest[32];
    unsigned i;
    int r;
    unsigned b_init;

    for (i = 0; i < sizeof(img); i++)
        img[i] = (unsigned char)((i * 11u) ^ 0x5Au);
    hs_sha(img, (uint32_t)sizeof(img), digest);

    /* good path */
    if (!hs_select_ok()) {
        printf("RESULT setup_failed=1\n");
        return;
    }
    r = a7r3p_a7r3a_load_fl4(&g_dev, img, (uint32_t)sizeof(img), digest);
    printf("RESULT fl4_ok rc=%d verified=%d init_calls=%u\n", r,
           g_dev.fl4_verified, g_c_sys_init_module);
    b_init = g_c_sys_init_module;
    r = a7r3p_a7r3a_load_fl4(&g_dev, img, (uint32_t)sizeof(img), digest);
    printf("RESULT fl4_second rc=%d init_delta=%u\n", r,
           g_c_sys_init_module - b_init);

    /* sha mismatch: must not call init_module */
    {
        uint8_t bad[32];
        memcpy(bad, digest, 32);
        bad[0] ^= 1;
        hs_select_ok();
        b_init = g_c_sys_init_module;
        r = a7r3p_a7r3a_load_fl4(&g_dev, img, (uint32_t)sizeof(img), bad);
        printf("RESULT fl4_badsha rc=%d init_delta=%u verified=%d\n", r,
               g_c_sys_init_module - b_init, g_dev.fl4_verified);
    }
    /* init_module returns error */
    hs_select_ok();
    g_init_module_rc = -1;
    r = a7r3p_a7r3a_load_fl4(&g_dev, img, (uint32_t)sizeof(img), digest);
    printf("RESULT fl4_init_fail rc=%d verified=%d step=%u sys_rc=%d aux=%u uargs_nonnull=%u\n",
           r, g_dev.fl4_verified, g_dev.fl4_step, g_dev.fl4_rc,
           g_dev.fl4_aux, g_c_init_module_uargs_nonnull);
    /* init_module rc=0 but /proc/modules does not list a7r3_fl4 */
    hs_select_ok();
    g_modules_report = 0;
    r = a7r3p_a7r3a_load_fl4(&g_dev, img, (uint32_t)sizeof(img), digest);
    printf("RESULT fl4_notlisted rc=%d verified=%d\n", r, g_dev.fl4_verified);
    /* only a prefix name is listed */
    hs_select_ok();
    g_modules_override = (char *)malloc(160);
    if (!g_modules_override)
        exit(3);
    strcpy(g_modules_override, "a7r3_fl4x 2048 0 - Live 0x00000000\n"
                               "a7r3_fl42 2048 0 - Live 0x00000000\n"
                               "xa7r3_fl4 2048 0 - Live 0x00000000\n");
    g_module_loaded = 1;
    g_modules_report = 1;
    r = a7r3p_a7r3a_load_fl4(&g_dev, img, (uint32_t)sizeof(img), digest);
    printf("RESULT fl4_prefix_only rc=%d verified=%d\n", r, g_dev.fl4_verified);
    /* oversized /proc/modules => fail closed (not a prefix check) */
    hs_select_ok();
    g_modules_override = (char *)malloc(70000);
    if (!g_modules_override)
        exit(3);
    for (i = 0; i < 68000; i++)
        g_modules_override[i] = 'x';
    g_modules_override[68000] = '\n';
    g_modules_override[68001] = 0;
    r = a7r3p_a7r3a_load_fl4(&g_dev, img, (uint32_t)sizeof(img), digest);
    printf("RESULT fl4_modules_big rc=%d verified=%d\n", r, g_dev.fl4_verified);
    /* ABI probe mismatch */
    hs_select_ok();
    g_abi_rc = 2;
    r = a7r3p_a7r3a_load_fl4(&g_dev, img, (uint32_t)sizeof(img), digest);
    printf("RESULT fl4_abi_wrong rc=%d verified=%d\n", r, g_dev.fl4_verified);
    /* STAT probe mismatch */
    hs_select_ok();
    g_stat_rc = -1;
    r = a7r3p_a7r3a_load_fl4(&g_dev, img, (uint32_t)sizeof(img), digest);
    printf("RESULT fl4_stat_fail rc=%d verified=%d\n", r, g_dev.fl4_verified);
    /* dlopen must refuse when FL4 did not verify */
    {
        uint8_t plug[8192];
        uint8_t pd[32];
        for (i = 0; i < sizeof(plug); i++)
            plug[i] = (unsigned char)(i * 5u + 2u);
        hs_sha(plug, (uint32_t)sizeof(plug), pd);
        g_init_module_rc = -7;
        g_stat_rc = 0;
        r = a7r3p_a7r3a_load_fl4(&g_dev, img, (uint32_t)sizeof(img), digest);
        r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), pd);
        printf("RESULT dlopen_after_failed_fl4 rc=%d stage_opens=%u dlopen=%u\n",
               r, g_c_probe_stage_open, g_c_dlopen);
    }
    hs_print_common();
}

/* Good-path-only variants so the text log of this process contains exactly
 * one attempt (the other scenarios reset the log between injected cases). */
static void scenario_fl4_good(void)
{
    static unsigned char img[2048];
    uint8_t digest[32];
    unsigned i;
    int r;

    for (i = 0; i < sizeof(img); i++)
        img[i] = (unsigned char)((i * 11u) ^ 0x5Au);
    hs_sha(img, (uint32_t)sizeof(img), digest);
    if (!hs_select_ok()) {
        printf("RESULT setup_failed=1\n");
        return;
    }
    r = a7r3p_a7r3a_load_fl4(&g_dev, img, (uint32_t)sizeof(img), digest);
    printf("RESULT fl4_good rc=%d verified=%d step=%u sys_rc=%d aux=%u uargs_nonnull=%u\n", r,
           g_dev.fl4_verified, g_dev.fl4_step, g_dev.fl4_rc, g_dev.fl4_aux,
           g_c_init_module_uargs_nonnull);
    hs_print_common();
}

static void scenario_dlopen_good(void)
{
    static unsigned char plug[8192];
    static unsigned char fb[2048];
    uint8_t digest[32], fd[32];
    unsigned i;
    int r;

    for (i = 0; i < sizeof(plug); i++)
        plug[i] = (unsigned char)((i * 17u) + 3u);
    hs_sha(plug, (uint32_t)sizeof(plug), digest);
    for (i = 0; i < sizeof(fb); i++)
        fb[i] = (unsigned char)(i ^ 0x33u);
    hs_sha(fb, (uint32_t)sizeof(fb), fd);
    if (!hs_select_ok()) {
        printf("RESULT setup_failed=1\n");
        return;
    }
    if (a7r3p_a7r3a_load_fl4(&g_dev, fb, (uint32_t)sizeof(fb), fd) != 0) {
        printf("RESULT fl4_setup_failed=1\n");
        return;
    }
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw,relatime 0 0\n");
    g_sys_write_chunk_limit = 333;
    g_sys_write_eintr_once = 1;
    g_sys_read_chunk_limit = 100;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT dlopen_good rc=%d\n", r);
    hs_print_common();
}

static void scenario_dlopen(void)
{
    static unsigned char plug[8192];
    uint8_t digest[32];
    unsigned i;
    int r;
    uint8_t fb[2048];
    uint8_t fd[32];
    unsigned b_open, b_dl;

    for (i = 0; i < sizeof(plug); i++)
        plug[i] = (unsigned char)((i * 17u) + 3u);
    hs_sha(plug, (uint32_t)sizeof(plug), digest);
    for (i = 0; i < sizeof(fb); i++)
        fb[i] = (unsigned char)(i ^ 0x33u);
    hs_sha(fb, (uint32_t)sizeof(fb), fd);

#define H_PREP_DL()                                                           \
    do {                                                                      \
        if (!hs_select_ok()) {                                                \
            printf("RESULT setup_failed=1\n");                                \
            return;                                                           \
        }                                                                     \
        if (a7r3p_a7r3a_load_fl4(&g_dev, fb, (uint32_t)sizeof(fb), fd) != 0) { \
            printf("RESULT fl4_setup_failed=1\n");                            \
            return;                                                           \
        }                                                                     \
    } while (0)

    H_PREP_DL();
    hs_set_mounts("");
    b_open = g_c_probe_stage_open;
    b_dl = g_c_dlopen;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT dl_open_empty_mounts rc=%d stage_opens_delta=%u dlopen_delta=%u\n",
           r, g_c_probe_stage_open - b_open, g_c_dlopen - b_dl);

    H_PREP_DL();
    hs_set_mounts("/dev/root /tmp_bt_other tmpfs rw 0 0\n");
    b_open = g_c_probe_stage_open;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT dl_other_mount rc=%d stage_opens_delta=%u\n", r,
           g_c_probe_stage_open - b_open);

    H_PREP_DL();
    hs_set_mounts("/dev/root /tmp_bt ext4 rw 0 0\n");
    b_open = g_c_probe_stage_open;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT dl_not_tmpfs rc=%d stage_opens_delta=%u\n", r,
           g_c_probe_stage_open - b_open);

    H_PREP_DL();
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n"
                  "/dev/root /tmp_bt ext4 rw 0 0\n");
    b_open = g_c_probe_stage_open;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT dl_overmounted rc=%d stage_opens_delta=%u\n", r,
           g_c_probe_stage_open - b_open);

    /* success path: pre-existing stage path, addon_off and addon_quit must
     * all be removed/replaced; addon_arm is created exclusively before dlopen. */
    H_PREP_DL();
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw,relatime 0 0\n");
    g_stage_created = 1; /* pretend some old file/symlink occupies the path */
    g_stage_size = 3;
    g_tmp_off = 1;
    g_tmp_quit = 1;
    g_tmp_arm = 0;
    hs_set_addon_log("SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                     "SDK_INSTALL_COMPLETE\nOLD-LOG\n");
    g_sys_write_chunk_limit = 333;
    g_sys_write_eintr_once = 1;
    g_sys_read_chunk_limit = 100;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT dl_ok rc=%d stage_size=%u stage_match=%d dlopen_calls=%u path=%s flags=%d base=%llx off=%llx\n",
           r, g_stage_size,
           (g_stage_size == sizeof(plug) &&
            memcmp(g_stage, plug, sizeof(plug)) == 0),
           g_c_dlopen, g_dlopen_path_seen, g_dlopen_flags_seen,
           g_dlopen_base_seen, g_dlopen_off_seen);
    printf("RESULT dl_ok_state arm=%d off=%d quit=%d stage_created=%d\n",
           g_tmp_arm, g_tmp_off, g_tmp_quit, g_stage_created);
    printf("RESULT dl_ok_log log_present_after=%d fresh=%d\n",
           g_addon_log_text != NULL, g_dev.log_fresh);

    /* unlink of the fixed staging path fails -> no open/create, no dlopen */
    H_PREP_DL();
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    g_sys_unlink_forced_rc = -13;
    b_dl = g_c_dlopen;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT dl_unlink_fail rc=%d dlopen_delta=%u arm=%d stage_created=%d\n",
           r, g_c_dlopen - b_dl, g_tmp_arm, g_stage_created);
    g_sys_unlink_forced_rc = 0;

    /* exclusive create returns EEXIST (race) -> fail closed, never fall back
     * to a non-exclusive open, never dlopen */
    H_PREP_DL();
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    g_sys_open_eexist = 1;
    b_dl = g_c_dlopen;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT dl_eexist rc=%d dlopen_delta=%u arm=%d\n", r,
           g_c_dlopen - b_dl, g_tmp_arm);
    g_sys_open_eexist = 0;

    /* addon_arm cannot be created -> no dlopen (otherwise the addon
     * constructor would silently not start a worker). */
    H_PREP_DL();
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    g_sys_open_arm_fail = 1;
    b_dl = g_c_dlopen;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT dl_arm_missing rc=%d dlopen_delta=%u arm=%d\n", r,
           g_c_dlopen - b_dl, g_tmp_arm);
    g_sys_open_arm_fail = 0;

    /* dlopen returning NULL */
    H_PREP_DL();
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    g_c_dlopen_null = 1;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT dl_null rc=%d handle=%d dlopen_calls=%u\n", r,
           g_dev.plugin_handle != NULL, g_c_dlopen);

    /* sha mismatch: no staging syscall at all */
    H_PREP_DL();
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    {
        uint8_t bad[32];
        memcpy(bad, digest, 32);
        bad[5] ^= 1;
        b_open = g_c_probe_stage_open;
        b_dl = g_c_dlopen;
        r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), bad);
        printf("RESULT dl_badsha rc=%d stage_opens_delta=%u dlopen_delta=%u\n", r,
               g_c_probe_stage_open - b_open, g_c_dlopen - b_dl);
    }

    /* staged readback differs -> no dlopen */
    H_PREP_DL();
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    g_stage_read_corrupt = 1;
    b_dl = g_c_dlopen;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT dl_readback_bad rc=%d dlopen_delta=%u\n", r,
           g_c_dlopen - b_dl);

    /* raw fsync failure -> no dlopen */
    H_PREP_DL();
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    g_sys_fsync_rc = -5;
    b_dl = g_c_dlopen;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT dl_fsync_bad rc=%d dlopen_delta=%u\n", r,
           g_c_dlopen - b_dl);
    g_sys_fsync_rc = 0;

    /* plugin bounds */
    H_PREP_DL();
    b_dl = g_c_dlopen;
    r = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, 100, digest);
    printf("RESULT dl_too_small rc=%d dlopen_delta=%u\n", r,
           g_c_dlopen - b_dl);

#undef H_PREP_DL
    hs_print_common();
}

static void scenario_unlockfail(void)
{
    uint8_t buf[16];
    uint32_t n = 0;
    int r, r2;
    unsigned gd_after, gd2_after, bad;
    int ok2;

    if (!hs_select_ok()) {
        printf("RESULT setup_failed=1\n");
        return;
    }
    g_unlock_fail = 1;
    /* Missing file via complete listing would be MISSING, but the unlock at
     * release fails -> must be an error and poison the port. */
    r = a7r3p_a7r3a_read_file(&g_dev, "STATE.BIN", buf, sizeof(buf), &n);
    bad = g_bad;
    gd_after = g_c_get_drv;
    r2 = a7r3p_a7r3a_read_file(&g_dev, "STATE.BIN", buf, sizeof(buf), &n);
    gd2_after = g_c_get_drv;
    printf("RESULT unlockfail_read rc=%d poisoned=%d second_rc=%d get_drv_after1=%u get_drv_after2=%u bad=%u\n",
           r, g_dev.lock_poisoned, r2, gd_after, gd2_after, bad);

    /* Fresh selection with unlock failing: selection itself must fail closed. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 1u;
    hs_fill_fake_fsys(&g_dev);
    g_unlock_fail = 1;
    ok2 = a7r3p_a7r3a_select_drive(&g_dev);
    printf("RESULT unlockfail_select rc=%d poisoned=%d selected=%d drive_is_allowed=%d\n",
           ok2, g_dev.lock_poisoned, g_dev.selected,
           a7r3p_a7r3a_drive_is_allowed(&g_dev));
    hs_print_common();
}

static void scenario_dirfail(void)
{
    static unsigned char st[96], mf[160];
    uint8_t buf[256];
    uint32_t n = 0;
    unsigned i;
    int r, ex, wr, rr;
    unsigned fw0, fw_;

    for (i = 0; i < sizeof(st); i++)
        st[i] = (unsigned char)(0x40u + i);
    for (i = 0; i < sizeof(mf); i++)
        mf[i] = (unsigned char)(i * 3u + 1u);
    if (!hs_select_ok()) {
        printf("RESULT setup_failed=1\n");
        return;
    }
    hs_set_sd_data("STATE.BIN", st, 96);
    hs_set_sd_data("SLOT_A.MF", mf, 160);
    ex = a7r3p_a7r3a_path_exists(&g_dev, "DISABLE");
    n = 0;
    r = a7r3p_a7r3a_read_file(&g_dev, "STATE.BIN", buf, 96, &n);
    printf("RESULT dir_baseline exists_disable=%d read_rc=%d len=%u\n", ex, r, n);

    /* FindFirst hard error: every existence/read/write decision must be an
     * I/O error; no STATE rewrite (no fopen-for-write, no fwrite). */
    g_fsfirst_error = (int)0x80000030u;
    ex = a7r3p_a7r3a_path_exists(&g_dev, "DISABLE");
    n = 1234;
    rr = a7r3p_a7r3a_read_file(&g_dev, "STATE.BIN", buf, 96, &n);
    fw0 = g_c_fopen_w;
    fw_ = g_c_fwrite;
    wr = a7r3p_a7r3a_write_file(&g_dev, "STATE.BIN", st, 96);
    printf("RESULT dir_fsfirst_error exists=%d read=%d read_len=%u write=%d fopen_w_delta=%u fwrite_delta=%u\n",
           ex, rr, n, wr, g_c_fopen_w - fw0, g_c_fwrite - fw_);
    g_fsfirst_error = 0;

    /* FindNext hard error on the first next() call (STATE.BIN is entry 0 and
     * does not match DISABLE): absence must NOT be concluded. */
    g_fsnext_error_at = (int)g_c_fsnext + 1;
    g_fsnext_error_code = (int)0x80000030u;
    ex = a7r3p_a7r3a_path_exists(&g_dev, "DISABLE");
    g_fsnext_error_at = (int)g_c_fsnext + 1; /* re-arm for the read call */
    n = 777;
    rr = a7r3p_a7r3a_read_file(&g_dev, "SLOT_A.MF", buf, 160, &n);
    printf("RESULT dir_fsnext_error exists=%d read=%d read_len=%u\n", ex, rr, n);
    g_fsnext_error_at = -1;
    g_fsnext_error_code = 0;

    ex = a7r3p_a7r3a_path_exists(&g_dev, "DISABLE");
    n = 0;
    r = a7r3p_a7r3a_read_file(&g_dev, "SLOT_A.MF", buf, 160, &n);
    printf("RESULT dir_recovered exists_disable=%d read_rc=%d len=%u\n", ex, r, n);
    hs_print_common();
}

static void scenario_openfail(void)
{
    static unsigned char st[96];
    uint8_t buf[96];
    uint32_t n = 0;
    unsigned i;
    int r1, r2, r3, r4, wp;
    unsigned fw0;

    for (i = 0; i < sizeof(st); i++)
        st[i] = (unsigned char)(0x60u + i);
    if (!hs_select_ok()) {
        printf("RESULT setup_failed=1\n");
        return;
    }
    hs_set_sd_data("STATE.BIN", st, 96);
    g_fopen_r_fail = 1;
    n = 55;
    r1 = a7r3p_a7r3a_read_file(&g_dev, "STATE.BIN", buf, 96, &n);
    wp = (int)n; /* read_len as printed below */
    n = 0;
    r2 = a7r3p_a7r3a_path_exists(&g_dev, "DISABLE"); /* listed absent */
    hs_set_sd_data("DISABLE", (const unsigned char *)"x", 1);
    r3 = a7r3p_a7r3a_path_exists(&g_dev, "DISABLE"); /* listed present despite open failing */
    fw0 = g_c_fopen_w;
    r4 = a7r3p_a7r3a_write_file(&g_dev, "STATE.BIN", st, 96);
    printf("RESULT openfail read_state=%d read_len=%d exists_absent=%d exists_present=%d write_existing=%d fopen_w_delta=%u\n",
           r1, wp, r2, r3, r4, g_c_fopen_w - fw0);
    hs_print_common();
}

static void scenario_health(void)
{
    static unsigned char fb[2048];
    uint8_t fd[32];
    unsigned i;
    int rg, rn, rf, ra, rl, rt, rh, rp, rnf;

    for (i = 0; i < sizeof(fb); i++)
        fb[i] = (unsigned char)(i ^ 0x33u);
    hs_sha(fb, (uint32_t)sizeof(fb), fd);
    if (!hs_select_ok()) {
        printf("RESULT setup_failed=1\n");
        return;
    }
    if (a7r3p_a7r3a_load_fl4(&g_dev, fb, (uint32_t)sizeof(fb), fd) != 0) {
        printf("RESULT fl4_setup_failed=1\n");
        return;
    }
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    g_dev.plugin_handle = g_fake_handle;
    g_dev.log_fresh = 1; /* pretend dlopen_plugin unlinked the old log */
    hs_set_addon_log("SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                     "SDK_INSTALL_COMPLETE\n");
    rg = a7r3p_a7r3a_health_check(&g_dev);
    /* same good log, but no proof this load removed the previous log */
    g_dev.log_fresh = 0;
    rnf = a7r3p_a7r3a_health_check(&g_dev);
    g_dev.log_fresh = 1;
    hs_set_addon_log("SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n");
    rn = a7r3p_a7r3a_health_check(&g_dev);
    hs_set_addon_log("SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                     "SDK_INSTALL_COMPLETE\nSDK_FAULT=0xb\n");
    rf = a7r3p_a7r3a_health_check(&g_dev);
    hs_set_addon_log("SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x2\n"
                     "SDK_INSTALL_COMPLETE\n");
    ra = a7r3p_a7r3a_health_check(&g_dev);
    hs_set_addon_log(NULL);
    rl = a7r3p_a7r3a_health_check(&g_dev);
    hs_set_addon_log("SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                     "SDK_INSTALL_COMPLETE\n");
    hs_set_mounts("/dev/root /tmp_bt ext4 rw 0 0\n");
    rt = a7r3p_a7r3a_health_check(&g_dev);
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    g_dev.plugin_handle = NULL;
    rh = a7r3p_a7r3a_health_check(&g_dev);
    g_dev.plugin_handle = g_fake_handle;
    g_abi_rc = 2;
    rp = a7r3p_a7r3a_health_check(&g_dev);
    g_abi_rc = 3;
    printf("RESULT health good=%d nofresh=%d nocomplete=%d fault=%d abi2=%d nolog=%d notmpfs=%d nohandle=%d abiprobe=%d\n",
           rg, rnf, rn, rf, ra, rl, rt, rh, rp);
    hs_print_common();
}

static void scenario_logfresh(void)
{
    static unsigned char plug[8192];
    static unsigned char fb[2048];
    uint8_t digest[32], fd[32];
    unsigned i;
    int rd, hb, ha;

    for (i = 0; i < sizeof(plug); i++)
        plug[i] = (unsigned char)((i * 17u) + 3u);
    hs_sha(plug, (uint32_t)sizeof(plug), digest);
    for (i = 0; i < sizeof(fb); i++)
        fb[i] = (unsigned char)(i ^ 0x33u);
    hs_sha(fb, (uint32_t)sizeof(fb), fd);
    if (!hs_select_ok()) {
        printf("RESULT setup_failed=1\n");
        return;
    }
    if (a7r3p_a7r3a_load_fl4(&g_dev, fb, (uint32_t)sizeof(fb), fd) != 0) {
        printf("RESULT fl4_setup_failed=1\n");
        return;
    }
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    /* stale successful log from an earlier load; the fake "addon" this time
     * creates no new log (g_dlopen_log_text == NULL). */
    hs_set_addon_log("SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                     "SDK_INSTALL_COMPLETE\nOLD-LOG\n");
    rd = a7r3p_a7r3a_dlopen_plugin(&g_dev, plug, (uint32_t)sizeof(plug), digest);
    printf("RESULT logfresh_after_dlopen rc=%d old_log_present=%d fresh=%d\n",
           rd, g_addon_log_text != NULL, g_dev.log_fresh);
    hb = a7r3p_a7r3a_health_check(&g_dev);
    /* the (simulated) addon worker now creates its own fresh log */
    hs_set_addon_log("SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                     "SDK_INSTALL_COMPLETE\nNEW-LOG\n");
    ha = a7r3p_a7r3a_health_check(&g_dev);
    printf("RESULT logfresh_health before=%d after_new_log=%d\n", hb, ha);
    hs_print_common();
}

static void scenario_smokeresult(void)
{
    int r1, r2, r3, r4, r5;
    const char *e1 = "ARMED_RC=5\n";
    const char *e3 = "ARMED_RC=0\n";
    const char *e4 = "ARMED_RC=10\nFL4_STEP=4\nFL4_RC=-14\nFL4_AUX=0\n";
    const char *e5 = "ARMED_RC=16\nTMPFS_STEP=3\nTMPFS_RC=-2\n";

    hs_setup();
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    r1 = a7r3p_a7r3a_write_smoke_result(A7R3P_RES_NOOP_NO_VALID_SLOT);
    printf("RESULT smokeresult_tmpfs rc=%d created=%d size=%u match=%d\n",
           r1, g_smoke_created, g_smoke_size,
           (g_smoke_size == (uint32_t)strlen(e1) &&
            memcmp(g_smoke_buf, e1, g_smoke_size) == 0));
    hs_set_mounts("/dev/root /tmp_bt ext4 rw 0 0\n");
    r2 = a7r3p_a7r3a_write_smoke_result(7);
    printf("RESULT smokeresult_nontmpfs rc=%d created=%d size=%u\n", r2,
           g_smoke_created, g_smoke_size);
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    r3 = a7r3p_a7r3a_write_smoke_result(0);
    printf("RESULT smokeresult_replace rc=%d created=%d size=%u match=%d\n",
           r3, g_smoke_created, g_smoke_size,
           (g_smoke_size == (uint32_t)strlen(e3) &&
            memcmp(g_smoke_buf, e3, g_smoke_size) == 0));
    r4 = a7r3p_a7r3a_write_smoke_result_detail(10, 4u, -14, 0u, 0u, 0);
    printf("RESULT smokeresult_detail rc=%d created=%d size=%u match=%d\n",
           r4, g_smoke_created, g_smoke_size,
           (g_smoke_size == (uint32_t)strlen(e4) &&
            memcmp(g_smoke_buf, e4, g_smoke_size) == 0));
    r5 = a7r3p_a7r3a_write_smoke_result_detail(16, 0u, 0, 0u, 3u, -2);
    printf("RESULT smokeresult_tmpfs_detail rc=%d created=%d size=%u match=%d\n",
           r5, g_smoke_created, g_smoke_size,
           (g_smoke_size == (uint32_t)strlen(e5) &&
            memcmp(g_smoke_buf, e5, g_smoke_size) == 0));
    {
        /* All fields at maximum decimal width: the old 512-byte marker buffer
         * could not hold this; it must now fit in 1024 and stay untruncated. */
        struct a7r3p_a7r3a_smoke_detail d;
        int rr;
        unsigned i;

        memset(&d, 0, sizeof(d));
        d.fl4_step = 0x7fffffffu;
        d.fl4_rc = (-2147483647 - 1);
        d.fl4_aux = 0x7fffffffu;
        d.ensure_step = 0x7fffffffu;
        d.ensure_rc = (-2147483647 - 1);
        d.init_attempts = 0x7fffffffu;
        d.init_rounds = 0x7fffffffu;
        d.init_light_checks = 0x7fffffffu;
        d.init_start_cs = 0x7fffffffu;
        d.init_ready_cs = 0x7fffffffu;
        d.init_ms = 0x7fffffffu;
        d.total_ms = 0x7fffffffu;
        d.early_get_drv_attempts = 0x7fffffffu;
        d.early_get_drv_ok = 0x7fffffffu;
        d.early_get_drv_ok_cs = 0x7fffffffu;
        d.exec_state = 0x7fffffffu;
        d.exec_rounds = 0x7fffffffu;
        d.exec_patch_cs = 0x7fffffffu;
        d.exec_hit_cs = 0x7fffffffu;
        d.exec_hit = 0x7fffffffu;
        d.exec_hit_count = 7u;
        d.exec_wait_ms = 0x7fffffffu;
        d.mount_attempted = 0x7fffffffu;
        d.mount_before = 0x7fffffffu;
        d.mount_rc = (-2147483647 - 1);
        d.mount_letter = 0x7fffffffu;
        d.mount_after = 0x7fffffffu;
        d.mount_after_cs = 0x7fffffffu;
        d.first_init_fail_detail = 0x7fffffffu;
        d.first_light_mode = 0x7fffffffu;
        d.light_mode1_rounds = 0x7fffffffu;
        d.light_mode2_rounds = 0x7fffffffu;
        d.select_fail_step = 0x7fffffffu;
        d.acquire_fail_step = 0x7fffffffu;
        d.acquire_get_drv_rc = (-2147483647 - 1);
        d.acquire_drv_ptr = 0x7fffffffu;
        d.acquire_mutex_id = (-2147483647 - 1);
        d.acquire_fs_type = 0x7fffffffu;
        d.acquire_pf = 0x7fffffffu;
        d.acquire_name_len = 0x7fffffffu;
        d.acquire_state_word = 0x7fffffffu;
        d.acquire_ctx_ptr = 0x7fffffffu;
        d.acquire_lock_poisoned = 0x7fffffffu;
        d.post_exec_delay_ms = 0x7fffffffu;
        d.post_exec_delay_rc = (-2147483647 - 1);
        d.acquire_letter = 0x7fffffffu;
        d.selected_letter = 0x7fffffffu;
        d.selected_pf = 0x7fffffffu;
        d.scan_bit_count = 0x7fffffffu;
        d.scan_mask = 0x7fffffffu;
        rr = a7r3p_a7r3a_write_smoke_result_info(0x7fffffff, &d);
        printf("RESULT smokeresult_maxfields rc=%d created=%d size=%u\n",
               rr, g_smoke_created, g_smoke_size);
        printf("SMOKEHEX ");
        for (i = 0u; i < g_smoke_size; i++)
            printf("%02x", g_smoke_buf[i]);
        printf("\n");
    }
    hs_print_common();
}

static void scenario_waitinit(void)
{
    struct a7r3p_a7r3a_init_diag diag;
    int r;

    /* A: maps initially lack libInfraFsys/libdl; hook makes them visible
     * after round 2, then a7r3p_a7r3a_init succeeds on its first call. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 1u;
    hs_fill_fake_fsys(&g_dev);
    hs_wait_override_missing(1, 1);
    g_wait_ready_after_round = 2u;
    g_wait_action = 1;
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_init(&g_dev, 0u, 10u, &diag);
    printf("RESULT waitinit_recover rc=%d selected=%d attempts=%u rounds=%u stage=%u flags=%u mounts=%u fopen_w=%u initmod=%u detail=%u start_cs=%u ready_cs=%u init_ms=%u light=%u early_attempts=%u early_ok=%u early_cs=%u\n",
           r, g_dev.selected, diag.attempts, diag.poll_rounds,
           diag.last_fail_stage, diag.last_maps_flags, g_c_sys_mount,
           g_c_fopen_w, g_c_sys_init_module, diag.last_init_fail_detail,
           diag.at_boot_cs, diag.init_ready_cs, diag.init_elapsed_ms,
           diag.light_checks, diag.early_get_drv_attempts,
           diag.early_get_drv_ok, diag.early_get_drv_ok_cs);

    /* B: libraries never appear -> timeout.  No init call, no mount, no SD
     * write and no init_module (glue returns finish(3) without ensure/boot). */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 1u;
    hs_fill_fake_fsys(&g_dev);
    hs_wait_override_missing(1, 1);
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2000.00 2002.00\n");
    g_wait_ready_after_round = 1u;
    g_wait_action = 3;
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_init(&g_dev, 0u, 3u, &diag);
    printf("RESULT waitinit_timeout rc=%d selected=%d attempts=%u rounds=%u stage=%u flags=%u mounts=%u fopen_w=%u initmod=%u detail=%u start_cs=%u ready_cs=%u init_ms=%u light=%u early_attempts=%u early_ok=%u early_cs=%u\n",
           r, g_dev.selected, diag.attempts, diag.poll_rounds,
           diag.last_fail_stage, diag.last_maps_flags, g_c_sys_mount,
           g_c_fopen_w, g_c_sys_init_module, diag.last_init_fail_detail,
           diag.at_boot_cs, diag.init_ready_cs, diag.init_elapsed_ms,
           diag.light_checks, diag.early_get_drv_attempts,
           diag.early_get_drv_ok, diag.early_get_drv_ok_cs);

    /* C: maps ready, but init() itself fails first (mount mask empty), then
     * the hook fixes the condition and the second init attempt succeeds. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 0u;
    hs_fill_fake_fsys(&g_dev);
    snprintf(g_uptime_text, sizeof(g_uptime_text), "3000.00 3002.00\n");
    g_wait_ready_after_round = 1u;
    g_wait_action = 2;
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_init(&g_dev, 0u, 5u, &diag);
    printf("RESULT waitinit_initretry rc=%d selected=%d attempts=%u rounds=%u stage=%u flags=%u mounts=%u fopen_w=%u initmod=%u detail=%u start_cs=%u ready_cs=%u init_ms=%u light=%u early_attempts=%u early_ok=%u early_cs=%u\n",
           r, g_dev.selected, diag.attempts, diag.poll_rounds,
           diag.last_fail_stage, diag.last_maps_flags, g_c_sys_mount,
           g_c_fopen_w, g_c_sys_init_module, diag.last_init_fail_detail,
           diag.at_boot_cs, diag.init_ready_cs, diag.init_elapsed_ms,
           diag.light_checks, diag.early_get_drv_attempts,
           diag.early_get_drv_ok, diag.early_get_drv_ok_cs);

    /* D: init keeps failing because get_mount_drives has no A bit: verify
     * attempts/rounds/fail-detail counters and zero SD/mount side effects. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 0u;
    hs_fill_fake_fsys(&g_dev);
    snprintf(g_uptime_text, sizeof(g_uptime_text), "4000.00 4002.00\n");
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_init(&g_dev, 0u, 2u, &diag);
    printf("RESULT waitinit_initerrors rc=%d selected=%d attempts=%u rounds=%u stage=%u flags=%u mounts=%u fopen_w=%u initmod=%u detail=%u start_cs=%u ready_cs=%u init_ms=%u light=%u early_attempts=%u early_ok=%u early_cs=%u\n",
           r, g_dev.selected, diag.attempts, diag.poll_rounds,
           diag.last_fail_stage, diag.last_maps_flags, g_c_sys_mount,
           g_c_fopen_w, g_c_sys_init_module, diag.last_init_fail_detail,
           diag.at_boot_cs, diag.init_ready_cs, diag.init_elapsed_ms,
           diag.light_checks, diag.early_get_drv_attempts,
           diag.early_get_drv_ok, diag.early_get_drv_ok_cs);

    /* E: first init fails in select get_drv (detail 11, no lock held);
     * hook makes the drive present; the light path retries only
     * select_drive and succeeds without another full init. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 1u;
    hs_fill_fake_fsys(&g_dev);
    g_drive_present[0] = 0;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "5000.00 5002.00\n");
    g_wait_ready_after_round = 1u;
    g_wait_action = 4;
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_init(&g_dev, 0u, 5u, &diag);
    printf("RESULT waitinit_selretry rc=%d selected=%d attempts=%u rounds=%u stage=%u flags=%u mounts=%u fopen_w=%u initmod=%u detail=%u start_cs=%u ready_cs=%u init_ms=%u light=%u early_attempts=%u early_ok=%u early_cs=%u mount_attempted=%u mount_before=%u mount_rc=%d mount_letter=%u mount_after=%u mount_after_cs=%u mount_calls=%u first_fail_detail=%u first_light_mode=%u mode1_rounds=%u mode2_rounds=%u\n",
           r, g_dev.selected, diag.attempts, diag.poll_rounds,
           diag.last_fail_stage, diag.last_maps_flags, g_c_sys_mount,
           g_c_fopen_w, g_c_sys_init_module, diag.last_init_fail_detail,
           diag.at_boot_cs, diag.init_ready_cs, diag.init_elapsed_ms,
           diag.light_checks, diag.early_get_drv_attempts,
           diag.early_get_drv_ok, diag.early_get_drv_ok_cs,
           diag.mount_attempted, diag.mount_before, diag.mount_rc,
           diag.mount_letter, diag.mount_after, diag.mount_after_cs,
           g_c_fsys_mount, diag.first_init_fail_detail,
           diag.first_light_mode, diag.light_mode1_rounds,
           diag.light_mode2_rounds);

    /* F: get_mount_drives keeps reporting no A, but the experimental direct
     * get_drv("A:\\") succeeds (fake get_drv ignores mask): the early probe
     * must pass full /dev/mmc*, fs_type 03, PF E, set_ctx validation and
     * release the mutex, then wait_init succeeds without a second full init. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 0u;
    hs_fill_fake_fsys(&g_dev);
    g_get_drv_ignore_mask = 1;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "6000.00 6002.00\n");
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_init(&g_dev, 0u, 5u, &diag);
    printf("RESULT waitinit_earlygetdrv rc=%d selected=%d attempts=%u rounds=%u stage=%u flags=%u mounts=%u fopen_w=%u initmod=%u detail=%u start_cs=%u ready_cs=%u init_ms=%u light=%u early_attempts=%u early_ok=%u early_cs=%u\n",
           r, g_dev.selected, diag.attempts, diag.poll_rounds,
           diag.last_fail_stage, diag.last_maps_flags, g_c_sys_mount,
           g_c_fopen_w, g_c_sys_init_module, diag.last_init_fail_detail,
           diag.at_boot_cs, diag.init_ready_cs, diag.init_elapsed_ms,
           diag.light_checks, diag.early_get_drv_attempts,
           diag.early_get_drv_ok, diag.early_get_drv_ok_cs);
    hs_print_common();
}

/* Active SD mount experiment: one-shot Fsys_Mount from the detail-10 light
 * wait, explicit A only.  All cases use the real a7r3p_a7r3a_wait_init() and
 * the fake Fsys table (whose fsys_mount default fails without changing the
 * mask, so pre-existing waitinit scenarios are unaffected). */
static void scenario_waitinit_mount(void)
{
    struct a7r3p_a7r3a_init_diag diag;
    struct a7r3p_a7r3a_smoke_detail sd;
    int r, rr;
    unsigned i;

    /* (a) mount succeeds and makes A visible -> existing full init succeeds. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 0u;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    /* Make the early get_drv("A:\\") probe WOULD succeed if it were called
     * (it ignores the missing mask bit): the mounted path must win and skip
     * that probe entirely (early_attempts stays 0). */
    g_get_drv_ignore_mask = 1;
    hs_fill_fake_fsys(&g_dev);
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2000.00 3000.00\n");
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_init(&g_dev, 0u, 10u, &diag);
    printf("RESULT mount_success rc=%d selected=%d attempts=%u rounds=%u light=%u early_attempts=%u early_ok=%u detail=%u stage=%u mount_attempted=%u mount_before=%u mount_rc=%d mount_letter=%u mount_after=%u mount_after_cs=%u mount_calls=%u mount_path=%s mount_flags=%08x mount_bootinfo=%d initmod=%u fopen_w=%u dlopen=%u bad=%d locks=%d\n",
           r, g_dev.selected, diag.attempts, diag.poll_rounds,
           diag.light_checks, diag.early_get_drv_attempts,
           diag.early_get_drv_ok, diag.last_init_fail_detail,
           diag.last_fail_stage, diag.mount_attempted, diag.mount_before,
           diag.mount_rc, diag.mount_letter, diag.mount_after,
           diag.mount_after_cs, g_c_fsys_mount, g_fsys_mount_path,
           (unsigned)g_fsys_mount_flags, g_fsys_mount_bootinfo_nonnull,
           g_c_sys_init_module, g_c_fopen_w, g_c_dlopen, g_bad,
           hs_locks_held());
    printf("RESULT mount_success_diag first_fail_detail=%u first_light_mode=%u mode1_rounds=%u mode2_rounds=%u\n",
           diag.first_init_fail_detail, diag.first_light_mode,
           diag.light_mode1_rounds, diag.light_mode2_rounds);
    /* marker block from the same diag (mirrors the glue copy). */
    memset(&sd, 0, sizeof(sd));
    sd.mount_attempted = diag.mount_attempted;
    sd.mount_before = diag.mount_before;
    sd.mount_rc = diag.mount_rc;
    sd.mount_letter = diag.mount_letter;
    sd.mount_after = diag.mount_after;
    sd.mount_after_cs = diag.mount_after_cs;
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    rr = a7r3p_a7r3a_write_smoke_result_info(0, &sd);
    printf("RESULT mount_marker rc=%d created=%d size=%u\n", rr,
           g_smoke_created, g_smoke_size);
    printf("SMOKEHEX ");
    for (i = 0u; i < g_smoke_size; i++)
        printf("%02x", g_smoke_buf[i]);
    printf("\n");

    /* (b) mount returns an Fsys error and mask stays 0: bounded timeout,
     * exactly one call, no init_module/fopen_w/dlopen, not selected. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 0u;
    g_fsys_mount_rc = -5;
    g_fsys_mount_effect = 0;
    hs_fill_fake_fsys(&g_dev);
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2100.00 3100.00\n");
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_init(&g_dev, 0u, 3u, &diag);
    printf("RESULT mount_error rc=%d selected=%d attempts=%u rounds=%u light=%u early_attempts=%u detail=%u stage=%u mount_attempted=%u mount_before=%u mount_rc=%d mount_letter=%u mount_after=%u mount_after_cs=%u mount_calls=%u mount_path=%s mount_flags=%08x initmod=%u fopen_w=%u dlopen=%u sys_mount=%u bad=%d locks=%d\n",
           r, g_dev.selected, diag.attempts, diag.poll_rounds,
           diag.light_checks, diag.early_get_drv_attempts,
           diag.last_init_fail_detail, diag.last_fail_stage,
           diag.mount_attempted, diag.mount_before, diag.mount_rc,
           diag.mount_letter, diag.mount_after, diag.mount_after_cs,
           g_c_fsys_mount, g_fsys_mount_path, (unsigned)g_fsys_mount_flags,
           g_c_sys_init_module, g_c_fopen_w, g_c_dlopen, g_c_sys_mount,
           g_bad, hs_locks_held());
    printf("RESULT mount_error_diag first_fail_detail=%u first_light_mode=%u mode1_rounds=%u mode2_rounds=%u\n",
           diag.first_init_fail_detail, diag.first_light_mode,
           diag.light_mode1_rounds, diag.light_mode2_rounds);

    /* (b2) mount fails (rc -5, mask stays 0) but the early get_drv fallback
     * WOULD succeed if called: it must still run after the failed mount and
     * succeed as before. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 0u;
    g_fsys_mount_rc = -5;
    g_fsys_mount_effect = 0;
    g_get_drv_ignore_mask = 1;
    hs_fill_fake_fsys(&g_dev);
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2400.00 3400.00\n");
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_init(&g_dev, 0u, 5u, &diag);
    printf("RESULT mount_error_early_fallback rc=%d selected=%d attempts=%u rounds=%u light=%u early_attempts=%u early_ok=%u early_cs=%u detail=%u stage=%u mount_attempted=%u mount_before=%u mount_rc=%d mount_letter=%u mount_after=%u mount_after_cs=%u mount_calls=%u initmod=%u fopen_w=%u dlopen=%u bad=%d locks=%d\n",
           r, g_dev.selected, diag.attempts, diag.poll_rounds,
           diag.light_checks, diag.early_get_drv_attempts,
           diag.early_get_drv_ok, diag.early_get_drv_ok_cs,
           diag.last_init_fail_detail, diag.last_fail_stage,
           diag.mount_attempted, diag.mount_before, diag.mount_rc,
           diag.mount_letter, diag.mount_after, diag.mount_after_cs,
           g_c_fsys_mount, g_c_sys_init_module, g_c_fopen_w, g_c_dlopen,
           g_bad, hs_locks_held());
    printf("RESULT mount_fallback_diag first_fail_detail=%u first_light_mode=%u mode1_rounds=%u mode2_rounds=%u\n",
           diag.first_init_fail_detail, diag.first_light_mode,
           diag.light_mode1_rounds, diag.light_mode2_rounds);

    /* (b3, review reachability): first full init fails detail11 while A is in
     * the mask -> helper MUST skip on its fresh-mask gate (no mount attempt,
     * zero mount fields, one-shot NOT consumed).  light_mode2 later gets a
     * select_drive failure detail10 just after the mask loses A: the helper
     * is called IMMEDIATELY at that transition (not next round), succeeds and
     * wakes A -> next round full init succeeds.  Exactly one mount call. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 1u;
    g_drive_present[0] = 0;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    hs_fill_fake_fsys(&g_dev);
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2700.00 3700.00\n");
    g_wait_ready_after_round = 1u;
    g_wait_action = 5;
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_init(&g_dev, 0u, 8u, &diag);
    printf("RESULT mount_mode2_detail10 rc=%d selected=%d attempts=%u rounds=%u light=%u early_attempts=%u early_ok=%u early_cs=%u detail=%u stage=%u mount_attempted=%u mount_before=%u mount_rc=%d mount_letter=%u mount_after=%u mount_after_cs=%u mount_calls=%u mount_path=%s mount_flags=%08x initmod=%u fopen_w=%u dlopen=%u sys_mount=%u bad=%d locks=%d\n",
           r, g_dev.selected, diag.attempts, diag.poll_rounds,
           diag.light_checks, diag.early_get_drv_attempts,
           diag.early_get_drv_ok, diag.early_get_drv_ok_cs,
           diag.last_init_fail_detail, diag.last_fail_stage,
           diag.mount_attempted, diag.mount_before, diag.mount_rc,
           diag.mount_letter, diag.mount_after, diag.mount_after_cs,
           g_c_fsys_mount, g_fsys_mount_path, (unsigned)g_fsys_mount_flags,
           g_c_sys_init_module, g_c_fopen_w, g_c_dlopen, g_c_sys_mount,
           g_bad, hs_locks_held());
    printf("RESULT mount_mode2_detail10_diag first_fail_detail=%u first_light_mode=%u mode1_rounds=%u mode2_rounds=%u\n",
           diag.first_init_fail_detail, diag.first_light_mode,
           diag.light_mode1_rounds, diag.light_mode2_rounds);

    /* (c) A bit already present: no mount call at all. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 1u;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    hs_fill_fake_fsys(&g_dev);
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2200.00 3200.00\n");
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_init(&g_dev, 0u, 5u, &diag);
    printf("RESULT mount_not_needed rc=%d selected=%d attempts=%u rounds=%u light=%u mount_attempted=%u mount_before=%u mount_rc=%d mount_after=%u mount_after_cs=%u mount_calls=%u bad=%d locks=%d\n",
           r, g_dev.selected, diag.attempts, diag.poll_rounds,
           diag.light_checks, diag.mount_attempted, diag.mount_before,
           diag.mount_rc, diag.mount_after, diag.mount_after_cs,
           g_c_fsys_mount, g_bad, hs_locks_held());
    printf("RESULT mount_not_needed_diag first_fail_detail=%u first_light_mode=%u mode1_rounds=%u mode2_rounds=%u\n",
           diag.first_init_fail_detail, diag.first_light_mode,
           diag.light_mode1_rounds, diag.light_mode2_rounds);

    /* (d) rc==0 but the after mask still lacks A: no unsafe success, no
     * retry (still only one call over multiple later light rounds). */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 0u;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 0;
    hs_fill_fake_fsys(&g_dev);
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2300.00 3300.00\n");
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_init(&g_dev, 0u, 3u, &diag);
    printf("RESULT mount_no_effect rc=%d selected=%d attempts=%u rounds=%u light=%u early_attempts=%u stage=%u mount_attempted=%u mount_before=%u mount_rc=%d mount_letter=%u mount_after=%u mount_after_cs=%u mount_calls=%u initmod=%u fopen_w=%u dlopen=%u sys_mount=%u bad=%d locks=%d\n",
           r, g_dev.selected, diag.attempts, diag.poll_rounds,
           diag.light_checks, diag.early_get_drv_attempts,
           diag.last_fail_stage, diag.mount_attempted, diag.mount_before,
           diag.mount_rc, diag.mount_letter, diag.mount_after,
           diag.mount_after_cs, g_c_fsys_mount, g_c_sys_init_module,
           g_c_fopen_w, g_c_dlopen, g_c_sys_mount, g_bad, hs_locks_held());
    printf("RESULT mount_no_effect_diag first_fail_detail=%u first_light_mode=%u mode1_rounds=%u mode2_rounds=%u\n",
           diag.first_init_fail_detail, diag.first_light_mode,
           diag.light_mode1_rounds, diag.light_mode2_rounds);

    hs_print_common();
}

/* Minimal one-shot device init (a7r3p_a7r3a_try_init_once), the ARMED device
 * path that replaced wait_init.  Real port.c + fake Fsys.
 *   oneshot [<pack-in> <pack-out> <mode>]
 * Without pack args only the failure cases run.  With args the success case
 * also mirrors the glue order: try_init_once -> ensure_tmp_bt -> make_port
 * -> a7r3p_boot(pack). */
static void hs_print_oneshot(const char *tag, int rc,
                             const struct a7r3p_a7r3a_init_diag *d)
{
    printf("RESULT %s rc=%d selected=%d attempts=%u rounds=%u light=%u flags=%u stage=%u detail=%u first_fail_detail=%u first_light_mode=%u start_cs=%u ready_cs=%u init_ms=%u early_attempts=%u early_ok=%u early_cs=%u mount_attempted=%u mount_before=%u mount_rc=%d mount_letter=%u mount_after=%u mount_after_cs=%u get_mounts=%u get_drv=%u get_mutex=%u unlock=%u set_ctx=%u fsys_mount=%u sys_mount=%u sleeps=%u fopen_r=%u fopen_w=%u initmod=%u dlopen=%u bad=%d locks=%d acq_sel_step=%u acq_fail_step=%u acq_get_drv_rc=%d acq_drv_ptr=%u acq_mutex_id=%d acq_fs_type=%u acq_pf=%u acq_name_len=%u acq_state_word=%u acq_ctx_ptr=%u acq_lock_poisoned=%u acq_letter=%u delay_ms=%u delay_rc=%d selected_letter=%u selected_pf=%u scan_bit_count=%u scan_mask=%u fsfirst=%u fsnext=%u\n",
           tag, rc, g_dev.selected, d->attempts, d->poll_rounds,
           d->light_checks, d->last_maps_flags, d->last_fail_stage,
           d->last_init_fail_detail, d->first_init_fail_detail,
           d->first_light_mode, d->at_boot_cs, d->init_ready_cs,
           d->init_elapsed_ms, d->early_get_drv_attempts,
           d->early_get_drv_ok, d->early_get_drv_ok_cs,
           d->mount_attempted, d->mount_before, d->mount_rc,
           d->mount_letter, d->mount_after, d->mount_after_cs,
           g_c_mounts, g_c_get_drv, g_c_get_mutex, g_c_unlock, g_c_set_ctx,
           g_c_fsys_mount, g_c_sys_mount, g_c_sys_sleep, g_c_fopen_r,
           g_c_fopen_w, g_c_sys_init_module, g_c_dlopen, g_bad,
           hs_locks_held(), d->select_fail_step, d->acquire_fail_step,
           d->acquire_get_drv_rc, d->acquire_drv_ptr, d->acquire_mutex_id,
           d->acquire_fs_type, d->acquire_pf, d->acquire_name_len,
           d->acquire_state_word, d->acquire_ctx_ptr,
           d->acquire_lock_poisoned, d->acquire_letter,
           d->post_exec_delay_ms, d->post_exec_delay_rc,
           d->selected_letter, d->selected_pf, d->scan_bit_count,
           d->scan_mask, g_c_fsfirst, g_c_fsnext);
}

static void scenario_oneshot(int argc, char **argv)
{
    struct a7r3p_a7r3a_init_diag diag;
    struct a7r3p_port port;
    static struct a7r3p_boot boot;
    int r, en, mk, rc;

    (void)argc;
    (void)argv;
    printf("RESULT oneshot_layout init_size=%u off_attempts=%u off_rounds=%u off_light=%u off_stage=%u off_flags=%u off_start=%u off_ready=%u off_ms=%u off_detail=%u off_first_detail=%u off_first_mode=%u off_mount=%u smoke_size=%u smoke_mount=%u off_sel_step=%u off_acq_fail=%u off_acq_get_drv_rc=%u off_acq_drv_ptr=%u off_acq_mutex_id=%u off_acq_fs_type=%u off_acq_pf=%u off_acq_name_len=%u off_acq_state_word=%u off_acq_ctx_ptr=%u off_acq_lock_poisoned=%u off_delay_ms=%u off_delay_rc=%u smoke_sel=%u smoke_acq=%u smoke_mutex=%u smoke_state=%u smoke_ctx=%u smoke_delay_ms=%u off_acq_letter=%u off_selected_letter=%u off_selected_pf=%u off_scan_bit_count=%u off_scan_mask=%u smoke_selected_letter=%u smoke_selected_pf=%u smoke_scan_bit_count=%u smoke_scan_mask=%u\n",
           (unsigned)sizeof(struct a7r3p_a7r3a_init_diag),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, attempts),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, poll_rounds),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, light_checks),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, last_fail_stage),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, last_maps_flags),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, at_boot_cs),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, init_ready_cs),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, init_elapsed_ms),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag,
                              last_init_fail_detail),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag,
                              first_init_fail_detail),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, first_light_mode),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, mount_attempted),
           (unsigned)sizeof(struct a7r3p_a7r3a_smoke_detail),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, mount_attempted),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, select_fail_step),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, acquire_fail_step),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, acquire_get_drv_rc),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, acquire_drv_ptr),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, acquire_mutex_id),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, acquire_fs_type),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, acquire_pf),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, acquire_name_len),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, acquire_state_word),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, acquire_ctx_ptr),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag,
                              acquire_lock_poisoned),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag,
                              post_exec_delay_ms),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag,
                              post_exec_delay_rc),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail,
                              select_fail_step),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail,
                              acquire_fail_step),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail,
                              acquire_mutex_id),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail,
                              acquire_state_word),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail,
                              acquire_ctx_ptr),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail,
                              post_exec_delay_ms),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, acquire_letter),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, selected_letter),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, selected_pf),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, scan_bit_count),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, scan_mask),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail,
                              selected_letter),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, selected_pf),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail,
                              scan_bit_count),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, scan_mask));

    /* F1: mask == 0 (detail 10, no drive bits at all).  The fake early
     * get_drv ignores the mask and the fake Fsys_Mount would succeed; legacy
     * wait_init would retry / mount, but the one-shot must not: get_drv=0,
     * fsys_mount=0, sleeps=0. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive(1, "/dev/nflasha10", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 0u; /* no drive bits at all */
    g_get_drv_ignore_mask = 1; /* legacy early probe would succeed if called */
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1; /* legacy Fsys_Mount would succeed if called */
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2000.00 4000.00\n");
    memset(&diag, 0xAA, sizeof(diag));
    r = a7r3p_a7r3a_try_init_once(&g_dev, &diag);
    hs_print_oneshot("oneshot_fail_mask_zero", r, &diag);

    /* F2: A bit present but get_drv fails (detail 11): no select_drive retry,
     * no retry of any kind, no sleep. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 1u;
    g_drive_present[0] = 0;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2100.00 4100.00\n");
    memset(&diag, 0xAA, sizeof(diag));
    r = a7r3p_a7r3a_try_init_once(&g_dev, &diag);
    hs_print_oneshot("oneshot_fail_detail11", r, &diag);

    /* F3: strict validation failure (TNTFS drive): the one get_drv succeeds,
     * the mutex is unlocked once, init fails detail 11 and still stops. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", 0x10u, 0);
    g_mount_mask = 1u;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2200.00 4200.00\n");
    memset(&diag, 0xAA, sizeof(diag));
    r = a7r3p_a7r3a_try_init_once(&g_dev, &diag);
    hs_print_oneshot("oneshot_fail_fs_type", r, &diag);

    /* F4: state word busy (state & 0x140 != 0) -> acquire step 10. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0x140u);
    g_mount_mask = 1u;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2300.00 4300.00\n");
    memset(&diag, 0xAA, sizeof(diag));
    r = a7r3p_a7r3a_try_init_once(&g_dev, &diag);
    hs_print_oneshot("oneshot_fail_state_busy", r, &diag);

    /* F5: ctx pointer NULL -> acquire step 12. */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive_ptr_field(0, 0x250u, 0u);
    g_mount_mask = 1u;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2400.00 4400.00\n");
    memset(&diag, 0xAA, sizeof(diag));
    r = a7r3p_a7r3a_try_init_once(&g_dev, &diag);
    hs_print_oneshot("oneshot_fail_ctx_invalid", r, &diag);

    /* F6: raw PF char invalid ('?') -> R3 fallback to the drive letter 'A';
     * selection SUCCEEDS with effective PF 'A' (old E-only gate removed). */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive_pf(0, '?');
    g_mount_mask = 1u;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2500.00 4500.00\n");
    memset(&diag, 0xAA, sizeof(diag));
    r = a7r3p_a7r3a_try_init_once(&g_dev, &diag);
    hs_print_oneshot("oneshot_pf_fallback_success", r, &diag);

    /* F7: get_mutex returns < 0 -> acquire step 4, lock poisoned (detail 12). */
    hs_setup();
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 1u;
    g_get_mutex_rc[0] = -2;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "2600.00 4600.00\n");
    memset(&diag, 0xAA, sizeof(diag));
    r = a7r3p_a7r3a_try_init_once(&g_dev, &diag);
    hs_print_oneshot("oneshot_fail_get_mutex", r, &diag);

    if (argc < 4) {
        hs_print_common();
        return;
    }

    /* S: success.  One init selects A, then the glue order is mirrored:
     * ensure_tmp_bt -> make_port -> boot with the pack.  The legacy mount
     * fake is armed to succeed so a regression would be visible as
     * fsys_mount != 0. */
    hs_setup();
    if (hs_read_pack(argv[2]) != 0) {
        printf("RESULT pack_read_failed=1\n");
        return;
    }
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive(1, "/dev/nflasha10", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 3u;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "1234.56 5678.90\n");
    memset(&diag, 0xAA, sizeof(diag));
    r = a7r3p_a7r3a_try_init_once(&g_dev, &diag);
    hs_print_oneshot("oneshot_success", r, &diag);
    if (r) {
        hs_set_mounts("/dev/root /tmp_bt tmpfs rw,relatime 0 0\n"
                      "/dev/root / ext4 rw 0 0\n");
        en = a7r3p_a7r3a_ensure_tmp_bt(&g_dev);
        printf("RESULT oneshot_ensure rc=%d step=%u ensure_rc=%d\n",
               en, g_dev.ensure_step, g_dev.ensure_rc);
        memset(&port, 0, sizeof(port));
        mk = a7r3p_a7r3a_make_port(&g_dev, &port);
        printf("RESULT oneshot_make_port rc=%d\n", mk);
        if (mk) {
            memset(&boot, 0, sizeof(boot));
            boot.grace_ms = 1; /* short relative wait; fake nanosleep returns */
            g_dlopen_log_text = "SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                                "SDK_INSTALL_COMPLETE\nONESHOT-LOG\n";
            rc = a7r3p_boot(&boot, &port);
            printf("RESULT oneshot_boot boot_rc=%d boot_name=%s\n",
                   rc, a7r3p_result_name(rc));
        }
        if (argc > 3 && strcmp(argv[3], "-") != 0)
            (void)hs_write_pack(argv[3]);
    }
    hs_print_common();
}

/* Drive-letter scan scenarios (2026-12-23c): after playback, A: can be
 * /dev/nflasha23 (nflash, fs 0) while the SD /dev/mmcb is at B: with an
 * arbitrary PF letter.  select_drive must scan set bits, reject+unlock the
 * nflash candidate, select the validated mmc drive and boot from it only.
 *   drive_scan [<pack-in> <pack-out> <mode>]
 * With pack args the mixed A=nflash / B=mmc case also runs ensure_tmp_bt ->
 * make_port -> boot end-to-end; file APIs in the fake only accept the SD
 * drive's effective PF and drive index, so any nflash file access flags
 * g_bad / fails boot. */
static void scenario_drive_scan(int argc, char **argv)
{
    struct a7r3p_a7r3a_init_diag diag;
    struct a7r3p_port port;
    static struct a7r3p_boot boot;
    int r, en = 0, mk = 0, rc = -1;

    /* D1: A = /dev/nflasha23 fs 0 (must be rejected/unlocked), B = /dev/mmcb
     * fs 3 PF 'F' (arbitrary valid PF != E) -> selected letter B / PF F. */
    hs_setup();
    hs_set_drive(0, "/dev/nflasha23", 0u, 0);
    hs_set_drive(1, "/dev/mmcb", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive_pf(1, 'F');
    g_sd_drive_index = 1; /* in-memory SD files belong to the B: mmc object */
    g_mount_mask = 3u;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "1000.00 2000.00\n");
    memset(&diag, 0xAA, sizeof(diag));
    r = a7r3p_a7r3a_try_init_once(&g_dev, &diag);
    hs_print_oneshot("scan_success_mixed", r, &diag);
    if (r && argc >= 4) {
        if (hs_read_pack(argv[2]) != 0) {
            printf("RESULT pack_read_failed=1\n");
            return;
        }
        hs_set_mounts("/dev/root /tmp_bt tmpfs rw,relatime 0 0\n"
                      "/dev/root / ext4 rw 0 0\n");
        en = a7r3p_a7r3a_ensure_tmp_bt(&g_dev);
        memset(&port, 0, sizeof(port));
        mk = a7r3p_a7r3a_make_port(&g_dev, &port);
        if (mk) {
            memset(&boot, 0, sizeof(boot));
            boot.grace_ms = 1;
            g_dlopen_log_text = "SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                                "SDK_INSTALL_COMPLETE\nSCAN-LOG\n";
            rc = a7r3p_boot(&boot, &port);
        }
        printf("RESULT scan_boot_mixed ensure=%d make_port=%d boot_rc=%d boot_name=%s bad=%d locks=%d initmod=%u dlopen=%u fopen_r=%u fopen_w=%u fsfirst=%u fsnext=%u\n",
               en, mk, rc, a7r3p_result_name(rc), g_bad, hs_locks_held(),
               g_c_sys_init_module, g_c_dlopen, g_c_fopen_r, g_c_fopen_w,
               g_c_fsfirst, g_c_fsnext);
        if (argc > 3 && strcmp(argv[3], "-") != 0)
            (void)hs_write_pack(argv[3]);
    }

    /* D2: nflash-only (A=/dev/nflasha23 fs 0) -> all candidates rejected;
     * detail 11, acq step 7, unlocked, zero file I/O, nothing selected. */
    hs_setup();
    hs_set_drive(0, "/dev/nflasha23", 0u, 0);
    g_mount_mask = 1u;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "1100.00 2100.00\n");
    memset(&diag, 0xAA, sizeof(diag));
    r = a7r3p_a7r3a_try_init_once(&g_dev, &diag);
    hs_print_oneshot("scan_fail_nflash_only", r, &diag);

    /* D3: B=/dev/mmcb fs3 with an invalid raw PF ('?') -> R3 fallback to the
     * drive letter 'B' (66): selection succeeds with effective PF 'B'. */
    hs_setup();
    hs_set_drive(0, "/dev/nflasha23", 0u, 0);
    hs_set_drive(1, "/dev/mmcb", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive_pf(1, '?');
    g_mount_mask = 3u;
    g_fsys_mount_rc = 0;
    g_fsys_mount_effect = 1;
    snprintf(g_uptime_text, sizeof(g_uptime_text), "1200.00 2200.00\n");
    memset(&diag, 0xAA, sizeof(diag));
    r = a7r3p_a7r3a_try_init_once(&g_dev, &diag);
    hs_print_oneshot("scan_pf_fallback_success", r, &diag);
    hs_print_common();
}

/* No-Fsys post-EXEC grace delay (a7r3p_a7r3a_post_exec_delay): pure nanosleep.
 * The ARMED glue calls it once between the EXEC hit and try_init_once. */
static void scenario_postexecdelay(void)
{
    int r;

    hs_setup();
    r = a7r3p_a7r3a_post_exec_delay(1500u);
    printf("RESULT postexec_delay rc=%d sleep_calls=%u requested_ms=%llu get_mounts=%u get_drv=%u get_mutex=%u unlock=%u set_ctx=%u fsys_mount=%u sys_mount=%u sys_open=%u fopen_w=%u initmod=%u dlopen=%u bad=%d locks=%d\n",
           r, g_c_sys_sleep, g_sleep_requested_ms, g_c_mounts, g_c_get_drv,
           g_c_get_mutex, g_c_unlock, g_c_set_ctx, g_c_fsys_mount,
           g_c_sys_mount, g_c_sys_open, g_c_fopen_w, g_c_sys_init_module,
           g_c_dlopen, g_bad, hs_locks_held());

    hs_setup();
    g_sleep_interrupts_left = 1;
    r = a7r3p_a7r3a_post_exec_delay(1500u);
    printf("RESULT postexec_delay_eintr rc=%d sleep_calls=%u requested_ms=%llu get_mounts=%u get_drv=%u fsys_mount=%u sys_mount=%u bad=%d locks=%d\n",
           r, g_c_sys_sleep, g_sleep_requested_ms, g_c_mounts, g_c_get_drv,
           g_c_fsys_mount, g_c_sys_mount, g_bad, hs_locks_held());

    hs_setup();
    g_sleep_fail_rc = -22;
    r = a7r3p_a7r3a_post_exec_delay(1500u);
    printf("RESULT postexec_delay_fail rc=%d sleep_calls=%u requested_ms=%llu get_mounts=%u get_drv=%u fsys_mount=%u sys_mount=%u bad=%d locks=%d\n",
           r, g_c_sys_sleep, g_sleep_requested_ms, g_c_mounts, g_c_get_drv,
           g_c_fsys_mount, g_c_sys_mount, g_bad, hs_locks_held());

    hs_setup();
    r = a7r3p_a7r3a_post_exec_delay(0u);
    printf("RESULT postexec_delay_zero rc=%d sleep_calls=%u requested_ms=%llu get_mounts=%u get_drv=%u fsys_mount=%u sys_mount=%u bad=%d locks=%d\n",
           r, g_c_sys_sleep, g_sleep_requested_ms, g_c_mounts, g_c_get_drv,
           g_c_fsys_mount, g_c_sys_mount, g_bad, hs_locks_held());
    hs_print_common();
}

/* EXEC-trigger: pure classifier / injected-buffer patch / real wait loop
 * against the fake viewUnified2 mapping (script-driven by the round hook). */
static void scenario_exectrigger(void)
{
    struct a7r3p_a7r3a_exec_diag diag;
    uint32_t b = 0x12345000u;
    uint32_t wd = b + (uint32_t)A7R3P_VU2_STOCK_DIS;
    uint32_t we = b + (uint32_t)A7R3P_VU2_STOCK_EXEC;
    uint32_t words[9];
    uint32_t fdw = 0x11111111u, few = 0x22222223u;
    int c_ok, c_raw, c_half1, c_half2, c_ref1, c_ref2, c_ref3;
    int c_unw1, c_unw2, c_wrongb;
    int p_ok, p_raw, p_half, p_ref, p_unw;
    int r;

    printf("RESULT exec_layout size=%u state=%u rounds=%u patch_cs=%u hit_cs=%u hit=%u hit_count=%u wait_ms=%u last_rc=%u\n",
           (unsigned)sizeof(struct a7r3p_a7r3a_exec_diag),
           (unsigned)offsetof(struct a7r3p_a7r3a_exec_diag, state),
           (unsigned)offsetof(struct a7r3p_a7r3a_exec_diag, rounds),
           (unsigned)offsetof(struct a7r3p_a7r3a_exec_diag, patch_cs),
           (unsigned)offsetof(struct a7r3p_a7r3a_exec_diag, hit_cs),
           (unsigned)offsetof(struct a7r3p_a7r3a_exec_diag, hit),
           (unsigned)offsetof(struct a7r3p_a7r3a_exec_diag, hit_count),
           (unsigned)offsetof(struct a7r3p_a7r3a_exec_diag, wait_ms),
           (unsigned)offsetof(struct a7r3p_a7r3a_exec_diag, last_rc));
    printf("RESULT exec_detail_layout size=%u exec_state=%u exec_rounds=%u exec_patch_cs=%u exec_hit_cs=%u exec_hit=%u exec_hit_count=%u exec_wait_ms=%u\n",
           (unsigned)sizeof(struct a7r3p_a7r3a_smoke_detail),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, exec_state),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, exec_rounds),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, exec_patch_cs),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, exec_hit_cs),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, exec_hit),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, exec_hit_count),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, exec_wait_ms));
    printf("RESULT mount_detail_layout size=%u mount_attempted=%u mount_before=%u mount_rc=%u mount_letter=%u mount_after=%u mount_after_cs=%u\n",
           (unsigned)sizeof(struct a7r3p_a7r3a_smoke_detail),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, mount_attempted),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, mount_before),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, mount_rc),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, mount_letter),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, mount_after),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail, mount_after_cs));
    printf("RESULT init_diag_mount_layout size=%u attempts=%u light_checks=%u early_attempts=%u early_ok=%u early_cs=%u mount_attempted=%u mount_before=%u mount_rc=%u mount_letter=%u mount_after=%u mount_after_cs=%u\n",
           (unsigned)sizeof(struct a7r3p_a7r3a_init_diag),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, attempts),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, light_checks),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, early_get_drv_attempts),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, early_get_drv_ok),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, early_get_drv_ok_cs),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, mount_attempted),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, mount_before),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, mount_rc),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, mount_letter),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, mount_after),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, mount_after_cs));
    printf("RESULT first_fail_layout smoke_size=%u smoke_first_fail=%u smoke_first_mode=%u smoke_m1=%u smoke_m2=%u init_size=%u init_first_fail=%u init_first_mode=%u init_m1=%u init_m2=%u\n",
           (unsigned)sizeof(struct a7r3p_a7r3a_smoke_detail),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail,
                              first_init_fail_detail),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail,
                              first_light_mode),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail,
                              light_mode1_rounds),
           (unsigned)offsetof(struct a7r3p_a7r3a_smoke_detail,
                              light_mode2_rounds),
           (unsigned)sizeof(struct a7r3p_a7r3a_init_diag),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag,
                              first_init_fail_detail),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag, first_light_mode),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag,
                              light_mode1_rounds),
           (unsigned)offsetof(struct a7r3p_a7r3a_init_diag,
                              light_mode2_rounds));

    /* ---- A: pure classifier, no memory touched ---------------------------- */
    c_ok = a7r3p_a7r3a_vu2_classify(b, wd, we, 1);
    c_raw = a7r3p_a7r3a_vu2_classify(b, (uint32_t)A7R3P_VU2_STOCK_DIS,
                                     (uint32_t)A7R3P_VU2_STOCK_EXEC, 1);
    c_half1 = a7r3p_a7r3a_vu2_classify(b, wd, (uint32_t)A7R3P_VU2_STOCK_EXEC, 1);
    c_half2 = a7r3p_a7r3a_vu2_classify(b, (uint32_t)A7R3P_VU2_STOCK_DIS, we, 1);
    c_ref1 = a7r3p_a7r3a_vu2_classify(b, wd, 0xDEADBEEFu, 1);
    c_ref2 = a7r3p_a7r3a_vu2_classify(b, 0xDEADBEEFu, we, 1);
    c_ref3 = a7r3p_a7r3a_vu2_classify(b, 0u, 0u, 1);
    c_unw1 = a7r3p_a7r3a_vu2_classify(b, wd, we, 0);
    c_unw2 = a7r3p_a7r3a_vu2_classify(b, (uint32_t)A7R3P_VU2_STOCK_DIS,
                                      (uint32_t)A7R3P_VU2_STOCK_EXEC, 0);
    c_wrongb = a7r3p_a7r3a_vu2_classify(b + 0x1000u, wd, we, 1);
    printf("RESULT exec_classify ok=%d raw=%d half1=%d half2=%d ref1=%d ref2=%d ref3=%d unw1=%d unw2=%d wrongbase=%d\n",
           c_ok, c_raw, c_half1, c_half2, c_ref1, c_ref2, c_ref3, c_unw1,
           c_unw2, c_wrongb);

    /* ---- B: patch_words on injected stack words -------------------------- */
    words[0] = wd;
    words[8] = we;
    p_ok = a7r3p_a7r3a_vu2_patch_words(b, &words[0], &words[8], 1, fdw, few);
    printf("RESULT exec_patch_ok rc=%d dis=%08x ex=%08x lowbits=%d\n",
           p_ok, words[0], words[8],
           (int)(((words[0] & 1u) == 1u) && ((words[8] & 1u) == 1u)));
    words[0] = (uint32_t)A7R3P_VU2_STOCK_DIS;
    words[8] = (uint32_t)A7R3P_VU2_STOCK_EXEC;
    p_raw = a7r3p_a7r3a_vu2_patch_words(b, &words[0], &words[8], 1, fdw, few);
    printf("RESULT exec_patch_raw rc=%d dis=%08x ex=%08x\n",
           p_raw, words[0], words[8]);
    words[0] = wd;
    words[8] = (uint32_t)A7R3P_VU2_STOCK_EXEC;
    p_half = a7r3p_a7r3a_vu2_patch_words(b, &words[0], &words[8], 1, fdw, few);
    printf("RESULT exec_patch_half rc=%d dis=%08x ex=%08x\n",
           p_half, words[0], words[8]);
    words[0] = 0xDEADBEEFu;
    words[8] = we;
    p_ref = a7r3p_a7r3a_vu2_patch_words(b, &words[0], &words[8], 1, fdw, few);
    printf("RESULT exec_patch_refuse rc=%d dis=%08x ex=%08x\n",
           p_ref, words[0], words[8]);
    words[0] = wd;
    words[8] = we;
    p_unw = a7r3p_a7r3a_vu2_patch_words(b, &words[0], &words[8], 0, fdw, few);
    printf("RESULT exec_patch_unwritable rc=%d dis=%08x ex=%08x\n",
           p_unw, words[0], words[8]);

    /* ---- C: REFUSED on unexpected slot values (real wait loop) ----------- */
    hs_setup();
    g_exec_script = 2;
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_exec_trigger(&g_dev, 0u, 50u, &diag);
    printf("RESULT exec_refuse rc=%d state=%u rounds=%u patch_cs=%u hit_cs=%u hit=%u hit_count=%u last_rc=%d dis=%08x ex=%08x\n",
           r, diag.state, diag.rounds, diag.patch_cs, diag.hit_cs, diag.hit,
           diag.hit_count, diag.last_rc, g_vu2_words[0], g_vu2_words[8]);

    /* ---- D: TIMEOUT when viewUnified2 never maps ------------------------- */
    hs_setup();
    g_exec_script = 3;
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_exec_trigger(&g_dev, 0u, 2500u, &diag);
    printf("RESULT exec_timeout rc=%d state=%u rounds=%u patch_cs=%u hit_cs=%u hit=%u last_rc=%d\n",
           r, diag.state, diag.rounds, diag.patch_cs, diag.hit_cs, diag.hit,
           diag.last_rc);

    /* ---- E: mapped but NOT writable -> REFUSED (no write attempted) ------ */
    hs_setup();
    g_exec_script = 4;
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_exec_trigger(&g_dev, 0u, 50u, &diag);
    printf("RESULT exec_unwritable_wait rc=%d state=%u rounds=%u last_rc=%d patch_cs=%u dis=%08x ex=%08x\n",
           r, diag.state, diag.rounds, diag.last_rc, diag.patch_cs,
           g_vu2_words[0], g_vu2_words[8]);

    /* ---- E2 (P1): base mapped but slot VAs NOT readable -> no deref, wait -- */
    hs_setup();
    g_exec_script = 6;
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_exec_trigger(&g_dev, 0u, 2500u, &diag);
    printf("RESULT exec_no_readable rc=%d state=%u rounds=%u patch_cs=%u hit_cs=%u hit=%u last_rc=%d vu2_mapped=%d\n",
           r, diag.state, diag.rounds, diag.patch_cs, diag.hit_cs, diag.hit,
           diag.last_rc, (int)(g_dev.maps.vu2_base != 0u));

    /* ---- E3 (P2): nanosleep fails right after PATCH -> fail closed --------- */
    hs_setup();
    g_exec_script = 5;
    g_sleep_fail_rc = -22;
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_exec_trigger(&g_dev, 200u, 2500u, &diag);
    printf("RESULT exec_sleep_fail rc=%d state=%u rounds=%u patch_cs=%u hit_cs=%u hit=%u hit_count=%u wait_ms=%u last_rc=%d patched_words=%d sleep=%u\n",
           r, diag.state, diag.rounds, diag.patch_cs, diag.hit_cs, diag.hit,
           diag.hit_count, diag.wait_ms, diag.last_rc,
           (int)(g_vu2_words[0] ==
                     (uint32_t)(uintptr_t)&a7r3p_a7r3a_pre_dis_hook &&
                 g_vu2_words[8] ==
                     (uint32_t)(uintptr_t)&a7r3p_a7r3a_pre_exec_hook),
           g_c_sys_sleep);
    g_sleep_fail_rc = 0;

    /* ---- F: full path: no map -> raw -> relocated -> patch -> EXEC hit --- */
    hs_setup();
    g_exec_script = 1;
    memset(&diag, 0, sizeof(diag));
    r = a7r3p_a7r3a_wait_exec_trigger(&g_dev, 0u, 10000u, &diag);
    printf("RESULT exec_full rc=%d state=%u rounds=%u patch_cs=%u hit_cs=%u hit=%u hit_count=%u wait_ms=%u last_rc=%d seen_patched=%d dis_rc=%d exec_rc1=%d exec_rc2=%d vu2_ok=%d\n",
           r, diag.state, diag.rounds, diag.patch_cs, diag.hit_cs, diag.hit,
           diag.hit_count, diag.wait_ms, diag.last_rc, g_exec_seen_patched,
           g_exec_dis_rc, g_exec_exec_rc1, g_exec_exec_rc2,
           (int)(g_dev.maps.vu2_base == hs_vu2_base()));
    /* another EXEC press must be idempotent (returns 1; DIS stays 0). */
    r = a7r3p_a7r3a_pre_exec_hook((void *)0);
    printf("RESULT exec_hook_again rc=%d dis_rc=%d\n", r,
           a7r3p_a7r3a_pre_dis_hook((void *)0));
    printf("RESULT exec_side_effects mount=%u lstat=%u sleep=%u initmod=%u dlopen=%u open=%u\n",
           g_c_sys_mount, g_c_sys_lstat, g_c_sys_sleep,
           g_c_sys_init_module, g_c_dlopen, g_c_sys_open);
    hs_print_common();
}

static void scenario_ensuretmb(void)
{
    int r;

    hs_select_ok();
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    r = a7r3p_a7r3a_ensure_tmp_bt(&g_dev);
    printf("RESULT ensure_already rc=%d step=%u sys_rc=%d mounts=%u lstats=%u\n",
           r, g_dev.ensure_step, g_dev.ensure_rc,
           g_c_sys_mount, g_c_sys_lstat);

    hs_select_ok();
    hs_set_mounts("rootfs / rootfs rw 0 0\n");
    g_lstat_exists = 1;
    g_lstat_mode = A7R3P_A7R3A_S_IFDIR | 0755u;
    g_mount_rc = 0;
    g_mount_effect = 1;
    r = a7r3p_a7r3a_ensure_tmp_bt(&g_dev);
    printf("RESULT ensure_mounted rc=%d step=%u sys_rc=%d mounts=%u lstats=%u tmpfs_seen=%d\n",
           r, g_dev.ensure_step, g_dev.ensure_rc,
           g_c_sys_mount, g_c_sys_lstat,
           g_mounts_text && strstr(g_mounts_text, "/tmp_bt tmpfs") != NULL);

    hs_select_ok();
    hs_set_mounts("rootfs / rootfs rw 0 0\n");
    g_lstat_exists = 0;
    r = a7r3p_a7r3a_ensure_tmp_bt(&g_dev);
    printf("RESULT ensure_nodir rc=%d step=%u sys_rc=%d mounts=%u lstats=%u\n",
           r, g_dev.ensure_step, g_dev.ensure_rc,
           g_c_sys_mount, g_c_sys_lstat);

    hs_select_ok();
    hs_set_mounts("rootfs / rootfs rw 0 0\n");
    g_lstat_exists = 1;
    g_lstat_mode = 0100644u; /* regular file */
    r = a7r3p_a7r3a_ensure_tmp_bt(&g_dev);
    printf("RESULT ensure_notdir rc=%d step=%u sys_rc=%d mounts=%u lstats=%u\n",
           r, g_dev.ensure_step, g_dev.ensure_rc,
           g_c_sys_mount, g_c_sys_lstat);

    hs_select_ok();
    hs_set_mounts("/dev/root /tmp_bt ext4 rw 0 0\n");
    r = a7r3p_a7r3a_ensure_tmp_bt(&g_dev);
    printf("RESULT ensure_othermount rc=%d step=%u sys_rc=%d mounts=%u lstats=%u\n",
           r, g_dev.ensure_step, g_dev.ensure_rc,
           g_c_sys_mount, g_c_sys_lstat);

    hs_select_ok();
    hs_set_mounts("rootfs / rootfs rw 0 0\n");
    g_mount_rc = -1;
    r = a7r3p_a7r3a_ensure_tmp_bt(&g_dev);
    printf("RESULT ensure_mountfail rc=%d step=%u sys_rc=%d mounts=%u lstats=%u\n",
           r, g_dev.ensure_step, g_dev.ensure_rc,
           g_c_sys_mount, g_c_sys_lstat);

    hs_select_ok();
    hs_set_mounts("rootfs / rootfs rw 0 0\n");
    g_mount_rc = 0;
    g_mount_effect = 0; /* mount returns 0 but no new /proc/mounts entry */
    r = a7r3p_a7r3a_ensure_tmp_bt(&g_dev);
    printf("RESULT ensure_verifyfail rc=%d step=%u sys_rc=%d mounts=%u lstats=%u\n",
           r, g_dev.ensure_step, g_dev.ensure_rc,
           g_c_sys_mount, g_c_sys_lstat);

    /* Failure on the ARMED boot path: glue skips a7r3p_boot entirely.
     * Emulate that order here and verify no SD write/init_module occurred. */
    hs_select_ok();
    hs_set_mounts("rootfs / rootfs rw 0 0\n");
    g_lstat_exists = 0;
    r = a7r3p_a7r3a_ensure_tmp_bt(&g_dev);
    printf("RESULT ensure_boot_gate ensure=%d step=%u fopen_w=%u sys_init_module=%u selected=%d\n",
           r, g_dev.ensure_step, g_c_fopen_w, g_c_sys_init_module,
           g_dev.selected);
    hs_print_common();
}

static void hs_grace_dev_setup(void)
{
    (void)hs_select_ok();
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw 0 0\n");
    g_dev.fl4_verified = 1;
    g_dev.plugin_handle = g_fake_handle;
    g_dev.log_fresh = 1;
}

static void scenario_adaptivegrace(void)
{
    const char *healthy = "SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                          "SDK_INSTALL_COMPLETE\n";
    const char *faulted = "SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                          "SDK_INSTALL_COMPLETE\nSDK_FAULT=0xb\n";
    int rc, h;

    /* A: log already healthy -> 3 s stability after first 200 ms poll. */
    hs_grace_dev_setup();
    hs_set_addon_log(healthy);
    rc = a7r3p_a7r3a_grace_wait(&g_dev, 30000u);
    h = a7r3p_a7r3a_health_check(&g_dev);
    printf("RESULT grace_adaptive_immediate rc=%d slept_ms=%llu sleeps=%u health=%d\n",
           rc, g_sleep_requested_ms, g_c_sys_sleep, h);

    /* B: log completes after 5 sleeps -> stability starts at 1000 ms,
     * returns at 4000 ms. */
    hs_grace_dev_setup();
    hs_set_addon_log("SDK_A7R3A_PORT_ALIVE\n");
    g_grace_log_switch_after = 5u;
    g_grace_log_after = healthy;
    rc = a7r3p_a7r3a_grace_wait(&g_dev, 30000u);
    h = a7r3p_a7r3a_health_check(&g_dev);
    printf("RESULT grace_adaptive_late rc=%d slept_ms=%llu sleeps=%u health=%d\n",
           rc, g_sleep_requested_ms, g_c_sys_sleep, h);

    /* C: healthy then SDK_FAULT appears before the 3 s window -> reset the
     * window, wait full 30 s, return -1 (FAIL_GRACE), health also fails. */
    hs_grace_dev_setup();
    hs_set_addon_log(healthy);
    g_grace_log_switch_after = 5u;
    g_grace_log_after = faulted;
    rc = a7r3p_a7r3a_grace_wait(&g_dev, 30000u);
    h = a7r3p_a7r3a_health_check(&g_dev);
    printf("RESULT grace_adaptive_fault rc=%d slept_ms=%llu sleeps=%u health=%d\n",
           rc, g_sleep_requested_ms, g_c_sys_sleep, h);

    /* D: healthy only at the final poll -> 30 s timeout without a full 3 s
     * window, return -1 (must not write OK). */
    hs_grace_dev_setup();
    hs_set_addon_log("SDK_A7R3A_PORT_ALIVE\n");
    g_grace_log_switch_after = 149u;
    g_grace_log_after = healthy;
    rc = a7r3p_a7r3a_grace_wait(&g_dev, 30000u);
    h = a7r3p_a7r3a_health_check(&g_dev);
    printf("RESULT grace_adaptive_latestable rc=%d slept_ms=%llu sleeps=%u health=%d\n",
           rc, g_sleep_requested_ms, g_c_sys_sleep, h);
    hs_print_common();
}

static void scenario_grace(void)
{
    int r;
    hs_setup();
    g_sleep_interrupts_left = 2;
    r = a7r3p_a7r3a_grace_wait(&g_dev, 1234);
    printf("RESULT grace_rc rc=%d requested_ms=%llu sleep_calls=%u\n", r,
           g_sleep_requested_ms, g_c_sys_sleep);
    g_sleep_fail_rc = -22;
    r = a7r3p_a7r3a_grace_wait(&g_dev, 10);
    printf("RESULT grace_fail_rc rc=%d\n", r);
    hs_print_common();
}

static void scenario_boot(int argc, char **argv)
{
    static struct a7r3p_boot boot;
    struct a7r3p_port port;
    int rc, ok;

    if (argc < 4) {
        printf("RESULT usage=1\n");
        return;
    }
    hs_setup();
    if (hs_read_pack(argv[2]) != 0) {
        printf("RESULT pack_read_failed=1\n");
        return;
    }
    /* A is the only SD slot; B is nflash in the mask and must never be touched. */
    hs_set_drive(0, "/dev/mmcblk0", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    hs_set_drive(1, "/dev/nflasha10", A7R3P_CONFIRMED_FAT_FS_TYPE, 0);
    g_mount_mask = 3u;
    hs_fill_fake_fsys(&g_dev);
    ok = a7r3p_a7r3a_select_drive(&g_dev);
    if (!ok) {
        printf("RESULT select_failed=1\n");
        return;
    }
    hs_set_mounts("/dev/root /tmp_bt tmpfs rw,relatime 0 0\n"
                  "/dev/root / ext4 rw 0 0\n");
    /* Stale successful log from an earlier load.  The port must unlink it
     * before dlopen; the fake addon recreates a new log only when
     * g_dlopen_log_text is set below. */
    hs_set_addon_log("SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                     "SDK_INSTALL_COMPLETE\nOLD-LOG\n");
    g_dlopen_log_text = NULL;
    if (argc > 4 && strcmp(argv[4], "fl4fail") == 0) {
        g_init_module_rc = -5;
    } else if (argc > 4 && strcmp(argv[4], "disable") == 0) {
        hs_set_sd_data("DISABLE", (const unsigned char *)"x", 1);
    } else if (argc > 4 && strcmp(argv[4], "healthfail") == 0) {
        g_dlopen_log_text = "SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n";
    } else if (argc > 4 && strcmp(argv[4], "healthfault") == 0) {
        g_dlopen_log_text = "SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                            "SDK_INSTALL_COMPLETE\nSDK_FAULT=0xb\n";
    } else if (argc > 4 && strcmp(argv[4], "dirfail") == 0) {
        g_fsfirst_error = (int)0x80000030u;
    } else if (argc > 4 && strcmp(argv[4], "openfail") == 0) {
        g_fopen_r_fail = 1;
    } else if (argc > 4 && strcmp(argv[4], "stale") == 0) {
        /* dlopen succeeds but the simulated addon never recreates addon.log */
    } else {
        g_dlopen_log_text = "SDK_A7R3A_PORT_ALIVE\nSDK_LUT_ABI=0x3\n"
                            "SDK_INSTALL_COMPLETE\nNEW-LOG\n";
    }
    memset(&boot, 0, sizeof(boot));
    boot.grace_ms = 1; /* short relative wait; fake nanosleep returns at once */
    memset(&port, 0, sizeof(port));
    if (!a7r3p_a7r3a_make_port(&g_dev, &port)) {
        printf("RESULT make_port_failed=1\n");
        return;
    }
    rc = a7r3p_boot(&boot, &port);
    printf("RESULT boot_rc rc=%d boot_name=%s\n", rc, a7r3p_result_name(rc));
    if (argc > 3 && strcmp(argv[3], "-") != 0)
        (void)hs_write_pack(argv[3]);
    hs_print_common();
}

int main(int argc, char **argv)
{
    const char *sc;
    if (argc < 2) {
        fprintf(stderr, "usage: %s <scenario> [args]\n", argv[0]);
        return 2;
    }
    sc = argv[1];
    if (strcmp(sc, "gate") == 0)
        scenario_gate();
    else if (strcmp(sc, "select") == 0)
        scenario_select();
    else if (strcmp(sc, "select_reject") == 0)
        scenario_select_reject();
    else if (strcmp(sc, "select_empty") == 0)
        scenario_select_empty();
    else if (strcmp(sc, "select_no_a") == 0)
        scenario_select_no_a();
    else if (strcmp(sc, "select_pf") == 0)
        scenario_select_pf();
    else if (strcmp(sc, "select_ctxnull") == 0)
        scenario_select_ctxnull();
    else if (strcmp(sc, "lockfail") == 0)
        scenario_lockfail();
    else if (strcmp(sc, "maps") == 0)
        scenario_maps();
    else if (strcmp(sc, "read") == 0)
        scenario_read();
    else if (strcmp(sc, "write") == 0)
        scenario_write();
    else if (strcmp(sc, "fl4") == 0)
        scenario_fl4();
    else if (strcmp(sc, "fl4_good") == 0)
        scenario_fl4_good();
    else if (strcmp(sc, "dlopen") == 0)
        scenario_dlopen();
    else if (strcmp(sc, "dlopen_good") == 0)
        scenario_dlopen_good();
    else if (strcmp(sc, "unlockfail") == 0)
        scenario_unlockfail();
    else if (strcmp(sc, "dirfail") == 0)
        scenario_dirfail();
    else if (strcmp(sc, "openfail") == 0)
        scenario_openfail();
    else if (strcmp(sc, "health") == 0)
        scenario_health();
    else if (strcmp(sc, "logfresh") == 0)
        scenario_logfresh();
    else if (strcmp(sc, "smokeresult") == 0)
        scenario_smokeresult();
    else if (strcmp(sc, "ensuretmb") == 0)
        scenario_ensuretmb();
    else if (strcmp(sc, "waitinit") == 0)
        scenario_waitinit();
    else if (strcmp(sc, "waitinit_mount") == 0)
        scenario_waitinit_mount();
    else if (strcmp(sc, "oneshot") == 0)
        scenario_oneshot(argc, argv);
    else if (strcmp(sc, "drive_scan") == 0)
        scenario_drive_scan(argc, argv);
    else if (strcmp(sc, "postexecdelay") == 0)
        scenario_postexecdelay();
    else if (strcmp(sc, "exectrigger") == 0)
        scenario_exectrigger();
    else if (strcmp(sc, "adaptivegrace") == 0)
        scenario_adaptivegrace();
    else if (strcmp(sc, "grace") == 0)
        scenario_grace();
    else if (strcmp(sc, "boot") == 0)
        scenario_boot(argc, argv);
    else {
        fprintf(stderr, "unknown scenario %s\n", sc);
        return 2;
    }
    return 0;
}
