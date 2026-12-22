/* a7r3_sd_probe_hostsim.c - HOST-ONLY simulator for a7r3_sd_write_probe.c.
 * Compiles the real probe core with A7R3_SD_PROBE_HOST and fake syscalls/Fsys.
 * Never linked for ARM.  A scenario selects pre-existing dir/file state.
 * Build once without/with -DPR_SD_MODE_VERIFY=1 for write/verify variants.
 */
#define A7R3_SD_PROBE_HOST 1
#include "a7r3_sd_write_probe.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_stdout[4096];
static size_t g_stdout_len;
static const char *g_maps_text = "";
static size_t g_maps_len, g_maps_off;
static const char *g_mounts_text = "";
static size_t g_mounts_len, g_mounts_off;
static char g_result_bytes[65536];
static size_t g_result_len;
static int g_result_exists;
static unsigned g_result_open_calls, g_result_unlink_calls, g_result_write_calls;
static unsigned g_bad_write_fd, g_bad_unlink_calls, g_fd1_write_calls;
static unsigned g_unlock_calls, g_writes_before_unlock, g_writes_after_unlock;
static unsigned g_first_write_unlock_calls = 0xFFFFFFFFu;

static union { uint8_t b[0x2000]; uintptr_t align; } g_drv;
static uint32_t g_state_word;
static char g_maps[4096], g_mounts[1024];
static char g_scenario[64];

static unsigned g_mount_calls, g_drv_calls, g_mutex_calls;
static unsigned g_set_ctx_calls, g_mkdir_calls, g_open_w_calls, g_open_r_calls;
static unsigned g_fwrite_calls, g_fsync_calls, g_fclose_calls, g_fread_calls;
static unsigned g_fsfirst_calls, g_fsnext_calls;
static unsigned g_ops_before_ctx, g_overwrite_attempts, g_bad_path_calls;
static unsigned g_mkdir_fail, g_fwrite_short, g_fopen_w_fail, g_fopen_r_fail;
static int g_unlock_rc, g_mutex_rc = 3;
static int g_persist_exists, g_file_exists, g_file_len, g_file_pos;
static unsigned char g_file_buf[512];
static int g_ctx_ok;
static uintptr_t g_ctx_expected;
static uintptr_t g_ctx_seen;
static int g_find_kind, g_find_idx, g_find_count;

#define SIM_RESULT_PATH PR_RESULT_PATH
#define SIM_MOUNTS_PATH "/proc/mounts"

intptr_t a7r3_sd_host_syscall(long nr, intptr_t a, intptr_t b, intptr_t c)
{
    switch (nr) {
    case PR_SYS_OPEN: {
        const char *path = (const char *)(uintptr_t)a;
        if (strcmp(path, PR_MAPS_PATH) == 0) { g_maps_off = 0; return 7; }
        if (strcmp(path, SIM_MOUNTS_PATH) == 0) { g_mounts_off = 0; return 8; }
        if (strcmp(path, SIM_RESULT_PATH) == 0) {
            if (b != 193) { g_bad_write_fd++; return -22; }
            if (g_result_exists) return -17;
            g_result_exists = 1; g_result_len = 0; g_result_open_calls++;
            return 9;
        }
        g_bad_path_calls++;
        return -2;
    }
    case PR_SYS_READ: {
        size_t n;
        if (a == 7 || a == 8) {
            const char *src = (a == 7) ? g_maps_text : g_mounts_text;
            size_t len = (a == 7) ? g_maps_len : g_mounts_len;
            size_t *off = (a == 7) ? &g_maps_off : &g_mounts_off;
            n = (size_t)c;
            if (n > len - *off) n = len - *off;
            if (n) memcpy((void *)(uintptr_t)b, src + *off, n);
            *off += n;
            return (intptr_t)n;
        }
        g_bad_path_calls++;
        return -9;
    }
    case PR_SYS_WRITE: {
        size_t n = (size_t)c;
        if (a == 1) {
            if (g_stdout_len + n > sizeof(g_stdout)) return -5;
            memcpy(g_stdout + g_stdout_len, (const void *)(uintptr_t)b, n);
            g_stdout_len += n; g_fd1_write_calls++;
        } else if (a == 9) {
            if (g_result_len + n > sizeof(g_result_bytes)) return -5;
            memcpy(g_result_bytes + g_result_len, (const void *)(uintptr_t)b, n);
            g_result_len += n; g_result_write_calls++;
        } else { g_bad_write_fd++; return -9; }
        if (g_first_write_unlock_calls == 0xFFFFFFFFu)
            g_first_write_unlock_calls = g_unlock_calls;
        if (g_unlock_calls == 0) g_writes_before_unlock++; else g_writes_after_unlock++;
        return (intptr_t)n;
    }
    case PR_SYS_CLOSE:
        return 0;
    case PR_SYS_UNLINK: {
        const char *path = (const char *)(uintptr_t)a;
        if (strcmp(path, SIM_RESULT_PATH) != 0) { g_bad_unlink_calls++; return -13; }
        g_result_unlink_calls++;
        if (g_result_exists) { g_result_exists = 0; g_result_len = 0; return 0; }
        return -2;
    }
    default:
        return -1;
    }
}

/* ----------------------------------------------------------- fake Fsys ----- */
static unsigned g_fsfirst_rc_override;
static unsigned g_fsnext_rc_override;

static uintptr_t sim_name_slot(const char *name, unsigned slot)
{
    char *p = (char *)g_drv.b + 0x1800 + (slot % 16u) * 64u;
    size_t i;
    for (i = 0; i < 63u && name[i]; i++) p[i] = name[i];
    p[i] = 0;
    return (uintptr_t)p;
}

static void sim_fill_info(void *info, const char *name, uint8_t attr, unsigned slot)
{
    uintptr_t np = sim_name_slot(name, slot);
    memset(info, 0, PR_FIND_INFO_SIZE);
    memcpy(info, &np, sizeof(np));
    ((uint8_t *)info)[0x26] = attr;
}

static unsigned sim_get_mounts(void) { g_mount_calls++; return 3u; }
static int sim_get_drv(const char *root, void **out)
{
    g_drv_calls++;
    if (strcmp(root, PR_ROOT_A) != 0) { g_bad_path_calls++; }
    *out = g_drv.b;
    return 0;
}
static int sim_get_mutex(const char *name)
{
    g_mutex_calls++;
    if (name != (const char *)g_drv.b + PR_DRV_OFF_NAME) g_bad_path_calls++;
    return (int)g_mutex_rc;
}
static int sim_unlock(int id)
{
    (void)id;
    g_unlock_calls++;
    return (int)g_unlock_rc;
}
static void sim_set_ctx(void *ctx)
{
    g_set_ctx_calls++;
    g_ctx_seen = (uintptr_t)ctx;
    g_ctx_ok = ((uintptr_t)ctx == g_ctx_expected) ? 1 : 0;
}
static int sim_mkdir(const char *path)
{
    g_mkdir_calls++;
    if (g_set_ctx_calls == 0) g_ops_before_ctx++;
    if (strcmp(path, PR_DIR_PERSIST) != 0) { g_bad_path_calls++; return -1; }
    if (g_mkdir_fail) return -1;
    if (!g_persist_exists) { g_persist_exists = 1; return 0; }
    return -1;
}
static void *sim_fopen(const char *path, const char *mode)
{
    if (strcmp(path, PR_TEST_FILE) != 0) { g_bad_path_calls++; return NULL; }
    if (strcmp(mode, "w") == 0) {
        g_open_w_calls++;
        if (g_set_ctx_calls == 0) g_ops_before_ctx++;
        if (g_file_exists) g_overwrite_attempts++;
        if (g_fopen_w_fail) return NULL;
        g_file_exists = 1; g_file_len = 0; g_file_pos = 0;
        return (void *)(uintptr_t)0x1001;
    }
    if (strcmp(mode, "r") == 0) {
        g_open_r_calls++;
        if (g_fopen_r_fail) return NULL;
        if (!g_file_exists) return NULL;
        g_file_pos = 0;
        return (void *)(uintptr_t)0x1002;
    }
    return NULL;
}
static uint32_t sim_fread(void *buf, uint32_t size, uint32_t count, void *fp)
{
    uint32_t n;
    g_fread_calls++;
    if (fp != (void *)(uintptr_t)0x1002 || size != 1u) return 0u;
    if (g_file_pos >= g_file_len) return 0u;
    n = (uint32_t)(g_file_len - g_file_pos);
    if (n > count) n = count;
    memcpy(buf, g_file_buf + g_file_pos, n);
    g_file_pos += (int)n;
    return n;
}
static int sim_fclose(void *fp)
{
    g_fclose_calls++;
    if (fp != (void *)(uintptr_t)0x1001 && fp != (void *)(uintptr_t)0x1002) return -1;
    return 0;
}
static uint32_t sim_fwrite(const void *buf, uint32_t size, uint32_t count, void *fp)
{
    uint32_t n = count;
    g_fwrite_calls++;
    if (fp != (void *)(uintptr_t)0x1001 || size != 1u) return 0u;
    if (g_fwrite_short && g_fwrite_calls == 1u && n > 1u) n--;
    if (g_file_len + (int)n > (int)sizeof(g_file_buf)) n = (uint32_t)(sizeof(g_file_buf) - (size_t)g_file_len);
    memcpy(g_file_buf + g_file_len, buf, n);
    g_file_len += (int)n;
    return n;
}
static int sim_fsync(void *fp)
{
    g_fsync_calls++;
    return (fp == (void *)(uintptr_t)0x1001) ? 0 : -1;
}

static uintptr_t sim_name_slot(const char *name, unsigned slot);
static int sim_fsfirst(void *drv, const char *pat, unsigned attr, void *info)
{
    g_fsfirst_calls++;
    if (drv != (void *)g_drv.b || attr != 0x80u) g_bad_path_calls++;
    if (g_fsfirst_rc_override) return (int)g_fsfirst_rc_override;
    g_find_kind = 0; g_find_idx = 0; g_find_count = 0;
    if (strcmp(pat, PR_PAT_PARENT_ALL) == 0) {
        g_find_kind = 1; g_find_count = 1 + (g_persist_exists ? 1 : 0);
    } else if (strcmp(pat, PR_PAT_PERSIST_ALL) == 0) {
        g_find_kind = 2; g_find_count = g_file_exists ? 1 : 0;
    } else if (strcmp(pat, PR_TEST_FILE) == 0) {
        g_find_kind = 3; g_find_count = g_file_exists ? 1 : 0;
    } else {
        g_bad_path_calls++; return (int)0x80000086u;
    }
    if (g_find_count == 0) return 2;
    if (g_find_kind == 1) {
        if (g_find_idx == 0) sim_fill_info(info, "CONFIG.CFG", 0x20, 0);
        else sim_fill_info(info, "PERSIST", 0x10, 1);
    } else if (g_find_kind == 2) {
        sim_fill_info(info, PR_WANT_FILE_NAME, 0x20, 2);
    } else {
        sim_fill_info(info, PR_WANT_FILE_NAME, 0x20, 3);
    }
    g_find_idx = 1;
    return 0;
}
static int sim_fsnext(void *drv, void *info)
{
    (void)drv;
    g_fsnext_calls++;
    if (g_fsnext_rc_override) return (int)g_fsnext_rc_override;
    if (g_find_idx >= g_find_count) return 2;
    if (g_find_kind == 1) {
        if (g_find_idx == 0) sim_fill_info(info, "CONFIG.CFG", 0x20, 0);
        else sim_fill_info(info, "PERSIST", 0x10, 1);
    } else if (g_find_kind == 2) {
        sim_fill_info(info, PR_WANT_FILE_NAME, 0x20, 2);
    } else {
        sim_fill_info(info, PR_WANT_FILE_NAME, 0x20, 3);
    }
    g_find_idx++;
    return 0;
}

struct pr_fsys a7r3_sd_host_fsys = {
    sim_get_drv, sim_get_mutex, sim_unlock, sim_get_mounts, sim_set_ctx,
    sim_fopen, sim_fread, sim_fclose, sim_fwrite, sim_fsync, sim_mkdir,
    sim_fsfirst, sim_fsnext
};

/* ---------------------------------------------------------- scenarios ------ */
static void sim_maps_build(void)
{
    unsigned long long d = (unsigned long long)(uintptr_t)g_drv.b;
    unsigned long long s = (unsigned long long)(uintptr_t)&g_state_word;
    int n = snprintf(g_maps, sizeof(g_maps),
                     "10000000-10100000 r-xp 00000000 00:00 0 /fake/probe\n"
                     "%llx-%llx rw-p 00000000 00:00 0 [drv]\n"
                     "%llx-%llx rw-p 00000000 00:00 0 [state]\n"
                     "b6000000-b6001000 r-xp 00000000 00:00 0 /lib/libInfraFsys.so\n",
                     d, d + (unsigned long long)sizeof(g_drv.b), s, s + 4ULL);
    if (n <= 0 || (size_t)n >= sizeof(g_maps)) { fprintf(stderr, "maps overflow\n"); exit(2); }
    g_maps_text = g_maps; g_maps_len = (size_t)n;
}
static void sim_mounts_build(int tmpfs_ok)
{
    int n;
    if (tmpfs_ok)
        n = snprintf(g_mounts, sizeof(g_mounts),
                     "rootfs / rootfs rw 0 0\nnone /tmp_bt tmpfs rw 0 0\nproc /proc proc rw 0 0\n");
    else
        n = snprintf(g_mounts, sizeof(g_mounts),
                     "rootfs / rootfs rw 0 0\nnone /tmp_bt ext4 rw,tmpfs 0 0\nnone /tmp_bt ext4 rw 0 0\n");
    if (n <= 0 || (size_t)n >= sizeof(g_mounts)) { fprintf(stderr, "mounts overflow\n"); exit(2); }
    g_mounts_text = g_mounts; g_mounts_len = (size_t)n;
}
static void sim_drv_reset(void)
{
    uintptr_t ctx, sp;
    memset(g_drv.b, 0, sizeof(g_drv.b));
    g_drv.b[PR_DRV_OFF_PF] = (uint8_t)'E';
    g_drv.b[PR_DRV_OFF_FS_TYPE] = (uint8_t)0x03;
    strcpy((char *)g_drv.b + PR_DRV_OFF_NAME, "/dev/mmcb");
    ctx = (uintptr_t)(g_drv.b + 0x1F00);
    sp = (uintptr_t)&g_state_word;
    memcpy(g_drv.b + PR_DRV_OFF_CTX, &ctx, sizeof(ctx));
    memcpy(g_drv.b + PR_DRV_OFF_STATE_PTR, &sp, sizeof(sp));
    g_drv.b[PR_DRV_OFF_FIND_CACHE] = 0x45u;
    g_state_word = 0x00010000u;
    /* On the 64-bit host the 8-byte ctx pointer overlaps the 1-byte
     * drv+0x254 cache; record the value the probe actually reads.  On ARM
     * the ctx pointer is 4 bytes and does not overlap. */
    memcpy(&g_ctx_expected, g_drv.b + PR_DRV_OFF_CTX, sizeof(g_ctx_expected));
}
static void setup_scenario(const char *want)
{
    snprintf(g_scenario, sizeof(g_scenario), "%s", want);
    sim_drv_reset();
    g_persist_exists = 0; g_file_exists = 0; g_file_len = 0; g_file_pos = 0;
    sim_mounts_build(1);
    if (strcmp(want, "write_happy") == 0) {
        /* defaults: no dir, no file */
    } else if (strcmp(want, "write_persist_exists") == 0) {
        g_persist_exists = 1;
    } else if (strcmp(want, "write_file_exists") == 0) {
        g_persist_exists = 1; g_file_exists = 1;
        strcpy((char *)g_file_buf, "ORIGINAL-DO-NOT-OVERWRITE");
        g_file_len = (int)strlen((char *)g_file_buf);
    } else if (strcmp(want, "write_mkdir_fail") == 0) {
        g_mkdir_fail = 1;
    } else if (strcmp(want, "write_fwrite_short") == 0) {
        g_fwrite_short = 1;
    } else if (strcmp(want, "write_pf_wrong") == 0) {
        g_drv.b[PR_DRV_OFF_PF] = (uint8_t)'A';
    } else if (strcmp(want, "write_fs_wrong") == 0) {
        g_drv.b[PR_DRV_OFF_FS_TYPE] = 0x10u;
    } else if (strcmp(want, "write_non_mmc") == 0) {
        strcpy((char *)g_drv.b + PR_DRV_OFF_NAME, "/dev/sda1");
    } else if (strcmp(want, "write_tmpfs_bad") == 0) {
        sim_mounts_build(0);
    } else if (strcmp(want, "write_unlock_fail") == 0) {
        g_unlock_rc = -1;
    } else if (strcmp(want, "verify_ok") == 0) {
        g_persist_exists = 1; g_file_exists = 1;
        memcpy(g_file_buf, PR_SD_CONTENT, PR_SD_CONTENT_LEN); g_file_len = (int)PR_SD_CONTENT_LEN;
    } else if (strcmp(want, "verify_missing") == 0) {
        g_persist_exists = 1; g_file_exists = 0;
    } else if (strcmp(want, "verify_mismatch") == 0) {
        g_persist_exists = 1; g_file_exists = 1;
        memcpy(g_file_buf, PR_SD_CONTENT, PR_SD_CONTENT_LEN); g_file_len = (int)PR_SD_CONTENT_LEN;
        g_file_buf[0] = (unsigned char)'X';
    } else if (strcmp(want, "verify_unlock_fail") == 0) {
        g_persist_exists = 1; g_file_exists = 1;
        memcpy(g_file_buf, PR_SD_CONTENT, PR_SD_CONTENT_LEN); g_file_len = (int)PR_SD_CONTENT_LEN;
        g_unlock_rc = -1;
    } else if (strcmp(want, "write_gate_fail_empty") == 0) {
        /* same as write_happy; no special state */
    } else /* for unknown state (e.g. verify_pf_wrong) leave defaults; tests use verify_ok defaults if set below */
    {
        if (strcmp(want, "verify_pf_wrong") == 0) {
            g_persist_exists = 1; g_file_exists = 1;
            memcpy(g_file_buf, PR_SD_CONTENT, PR_SD_CONTENT_LEN); g_file_len = (int)PR_SD_CONTENT_LEN;
            g_drv.b[PR_DRV_OFF_PF] = (uint8_t)'A';
        }
    }
    sim_maps_build();
}

int main(int argc, char **argv)
{
    int rc;
    if (argc != 2) { fprintf(stderr, "usage: a7r3_sd_probe_hostsim <scenario>\n"); return 2; }
    setup_scenario(argv[1]);
    rc = a7r3_sd_probe_core();
    fwrite(g_stdout, 1, g_stdout_len, stdout);
    printf("SIM_RC=%d\n", rc);
    printf("SIM_MOUNT_CALLS=%u\n", g_mount_calls);
    printf("SIM_DRV_CALLS=%u\n", g_drv_calls);
    printf("SIM_MUTEX_CALLS=%u\n", g_mutex_calls);
    printf("SIM_UNLOCK_CALLS=%u\n", g_unlock_calls);
    printf("SIM_SET_CTX_CALLS=%u\n", g_set_ctx_calls);
    printf("SIM_SET_CTX_CTX_OK=%u\n", g_ctx_ok ? 1u : 0u);
    printf("SIM_CTX_SEEN=0x%llx\n", (unsigned long long)g_ctx_seen);
    printf("SIM_CTX_EXPECTED=0x%llx\n", (unsigned long long)g_ctx_expected);
    printf("SIM_MKDIR_CALLS=%u\n", g_mkdir_calls);
    printf("SIM_OPEN_W_CALLS=%u\n", g_open_w_calls);
    printf("SIM_OPEN_R_CALLS=%u\n", g_open_r_calls);
    printf("SIM_FWRITE_CALLS=%u\n", g_fwrite_calls);
    printf("SIM_FSYNC_CALLS=%u\n", g_fsync_calls);
    printf("SIM_FCLOSE_CALLS=%u\n", g_fclose_calls);
    printf("SIM_FREAD_CALLS=%u\n", g_fread_calls);
    printf("SIM_FSFIRST_CALLS=%u\n", g_fsfirst_calls);
    printf("SIM_FSNEXT_CALLS=%u\n", g_fsnext_calls);
    printf("SIM_OPS_BEFORE_CTX=%u\n", g_ops_before_ctx);
    printf("SIM_OVERWRITE_ATTEMPTS=%u\n", g_overwrite_attempts);
    printf("SIM_BAD_PATH_CALLS=%u\n", g_bad_path_calls);
    printf("SIM_FILE_EXISTS_AFTER=%d\n", g_file_exists);
    printf("SIM_FILE_LEN=%d\n", g_file_len);
    printf("SIM_FILE_HEX=");
    { size_t i; static const char hx[] = "0123456789abcdef";
      for (i = 0; i < (size_t)(g_file_len > 0 ? g_file_len : 0) && i < sizeof(g_file_buf); i++) {
          putchar(hx[g_file_buf[i] >> 4]); putchar(hx[g_file_buf[i] & 15]); } }
    putchar('\n');
    printf("SIM_RESULT_EXISTS_AFTER=%d\n", g_result_exists);
    printf("SIM_RESULT_LEN=%u\n", (unsigned)g_result_len);
    printf("SIM_RESULT_OPEN_CALLS=%u\n", g_result_open_calls);
    printf("SIM_RESULT_UNLINK_CALLS=%u\n", g_result_unlink_calls);
    printf("SIM_RESULT_WRITE_CALLS=%u\n", g_result_write_calls);
    printf("SIM_FD1_WRITE_CALLS=%u\n", g_fd1_write_calls);
    printf("SIM_STDOUT_BYTES=%u\n", (unsigned)g_stdout_len);
    printf("SIM_BAD_WRITE_FD=%u\n", g_bad_write_fd);
    printf("SIM_BAD_UNLINK_CALLS=%u\n", g_bad_unlink_calls);
    printf("SIM_WRITES_BEFORE_UNLOCK=%u\n", g_writes_before_unlock);
    printf("SIM_FIRST_WRITE_UNLOCK_CALLS=%u\n", g_first_write_unlock_calls);
    printf("SIM_RESULT_HEX=");
    { size_t i; static const char hx[] = "0123456789abcdef";
      for (i = 0; i < g_result_len; i++) {
          putchar(hx[g_result_bytes[i] >> 4]); putchar(hx[g_result_bytes[i] & 15]); } }
    putchar('\n');
    return 0;
}
