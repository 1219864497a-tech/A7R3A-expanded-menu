/* a7r3_sd_disable_hostsim.c - HOST-ONLY simulator for the SD DISABLE probe.
 * The real single-DSO source runs with fake syscalls/Fsys; mode comes from a
 * fake RAM marker file.  Never linked for ARM.
 */
#define A7R3_SD_PROBE_HOST 1
#include "a7r3_sd_disable_probe.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_stdout[4096];
static size_t g_stdout_len;
static const char *g_maps_text = "";
static size_t g_maps_len, g_maps_off;
static const char *g_mounts_text = "";
static size_t g_mounts_len, g_mounts_off;
static const char *g_mode_text = "";
static size_t g_mode_len, g_mode_off;
static char g_result_bytes[65536];
static size_t g_result_len;
static int g_result_exists;
static unsigned g_result_open_calls, g_result_unlink_calls, g_result_write_calls;
static unsigned g_bad_write_fd, g_bad_unlink_calls, g_fd1_write_calls, g_bad_path_calls;
static unsigned g_unlock_calls, g_writes_before_unlock, g_writes_after_unlock;
static unsigned g_first_write_unlock_calls = 0xFFFFFFFFu;

static union { uint8_t b[0x2000]; uintptr_t align; } g_drv;
static uint32_t g_state_word;
static char g_maps[4096], g_mounts[1024];
static char g_scenario[64];

static unsigned g_mount_calls, g_drv_calls, g_mutex_calls;
static unsigned g_set_ctx_calls, g_fsfirst_calls;
static unsigned g_open_w_calls, g_fwrite_calls, g_fsync_calls, g_fclose_calls;
static unsigned g_ops_before_ctx, g_bad_fs_path_calls, g_overwrite_attempts;
static unsigned g_remove_calls, g_remove_bad_path, g_remove_rc_override;
static unsigned g_fwrite_short, g_fopen_w_fail, g_fsync_rc_override, g_fclose_rc_override;
static int g_unlock_rc, g_mutex_rc = 3;
static int g_disable_exists;
static int g_disable_len;
static unsigned char g_disable_buf[64];
static int g_remove_noop;
static int g_ctx_ok;
static uintptr_t g_ctx_expected;

#define SIM_RESULT_PATH PR_RESULT_PATH
#define SIM_MOUNTS_PATH "/proc/mounts"

intptr_t a7r3_sd_host_syscall(long nr, intptr_t a, intptr_t b, intptr_t c)
{
    switch (nr) {
    case PR_SYS_OPEN: {
        const char *path = (const char *)(uintptr_t)a;
        if (strcmp(path, PR_MAPS_PATH) == 0) { g_maps_off = 0; return 7; }
        if (strcmp(path, SIM_MOUNTS_PATH) == 0) { g_mounts_off = 0; return 8; }
        if (strcmp(path, PR_MODE_PATH) == 0) { g_mode_off = 0; return 10; }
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
        if (a == 7 || a == 8 || a == 10) {
            const char *src = (a == 7) ? g_maps_text : (a == 8) ? g_mounts_text : g_mode_text;
            size_t len = (a == 7) ? g_maps_len : (a == 8) ? g_mounts_len : g_mode_len;
            size_t *off = (a == 7) ? &g_maps_off : (a == 8) ? &g_mounts_off : &g_mode_off;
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
static uintptr_t sim_name_slot(const char *name, unsigned slot)
{
    char *p = (char *)g_drv.b + 0x1800 + (slot % 16u) * 64u;
    size_t i;
    for (i = 0; i < 63u && name[i]; i++) p[i] = name[i];
    p[i] = 0;
    return (uintptr_t)p;
}
static unsigned sim_get_mounts(void) { g_mount_calls++; return 3u; }
static int sim_get_drv(const char *root, void **out)
{
    g_drv_calls++;
    if (strcmp(root, PR_ROOT_A) != 0) g_bad_path_calls++;
    *out = g_drv.b;
    return 0;
}
static int sim_get_mutex(const char *name)
{
    g_mutex_calls++;
    if (name != (const char *)g_drv.b + PR_DRV_OFF_NAME) g_bad_path_calls++;
    return (int)g_mutex_rc;
}
static int sim_unlock(int id) { (void)id; g_unlock_calls++; return g_unlock_rc; }
static void sim_set_ctx(void *ctx)
{
    g_set_ctx_calls++;
    g_ctx_ok = ((uintptr_t)ctx == g_ctx_expected) ? 1 : 0;
}
static void *sim_fopen(const char *path, const char *mode)
{
    if (strcmp(path, PR_DISABLE_FILE) != 0) { g_bad_fs_path_calls++; return NULL; }
    if (strcmp(mode, "w") != 0) { g_bad_fs_path_calls++; return NULL; }
    g_open_w_calls++;
    if (g_set_ctx_calls == 0) g_ops_before_ctx++;
    if (g_disable_exists) g_overwrite_attempts++;
    if (g_fopen_w_fail) return NULL;
    g_disable_exists = 1; g_disable_len = 0;
    return (void *)(uintptr_t)0x1001;
}
static uint32_t sim_fwrite(const void *buf, uint32_t size, uint32_t count, void *fp)
{
    uint32_t n = count;
    g_fwrite_calls++;
    if (fp != (void *)(uintptr_t)0x1001 || size != 1u) return 0u;
    if (g_fwrite_short) n = 0u;
    if ((int)n > (int)sizeof(g_disable_buf)) n = (uint32_t)sizeof(g_disable_buf);
    if (n) memcpy(g_disable_buf, buf, n);
    g_disable_len = (int)n;
    return n;
}
static int sim_fsync(void *fp)
{
    g_fsync_calls++;
    if (fp != (void *)(uintptr_t)0x1001) return -1;
    return (int)g_fsync_rc_override;
}
static int sim_fclose(void *fp)
{
    g_fclose_calls++;
    if (fp != (void *)(uintptr_t)0x1001) return -1;
    return (int)g_fclose_rc_override;
}
static int sim_fsfirst(void *drv, const char *pat, unsigned attr, void *info)
{
    uintptr_t np;
    g_fsfirst_calls++;
    if (drv != (void *)g_drv.b || attr != 0x80u) g_bad_path_calls++;
    if (strcmp(pat, PR_DISABLE_FILE) != 0) { g_bad_fs_path_calls++; return (int)0x80000086u; }
    if (!g_disable_exists) return 2;
    np = sim_name_slot(PR_WANT_FILE_NAME, 0);
    memset(info, 0, PR_FIND_INFO_SIZE);
    memcpy(info, &np, sizeof(np));
    ((uint8_t *)info)[0x26] = 0x20u;
    return 0;
}
static int sim_remove(const char *path)
{
    g_remove_calls++;
    if (g_set_ctx_calls == 0) g_ops_before_ctx++;
    if (strcmp(path, PR_DISABLE_FILE) != 0) {
        g_remove_bad_path++;
        return -22;   /* only DISABLE may be removed; everything else is protected */
    }
    if (g_remove_rc_override) return (int)g_remove_rc_override;
    if (!g_remove_noop) g_disable_exists = 0;
    return 0;
}
struct pr_fsys a7r3_sd_host_fsys = {
    sim_get_drv, sim_get_mutex, sim_unlock, sim_get_mounts, sim_set_ctx,
    sim_fopen, sim_fwrite, sim_fsync, sim_fclose, sim_fsfirst, sim_remove
};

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
    int n = tmpfs_ok
        ? snprintf(g_mounts, sizeof(g_mounts),
                   "rootfs / rootfs rw 0 0\nnone /tmp_bt tmpfs rw 0 0\nproc /proc proc rw 0 0\n")
        : snprintf(g_mounts, sizeof(g_mounts),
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
    memcpy(&g_ctx_expected, g_drv.b + PR_DRV_OFF_CTX, sizeof(g_ctx_expected));
}
static void set_mode(const char *m) { g_mode_text = m; g_mode_len = strlen(m); g_mode_off = 0; }
static void setup_scenario(const char *want)
{
    snprintf(g_scenario, sizeof(g_scenario), "%s", want);
    sim_drv_reset();
    sim_mounts_build(1);
    g_disable_exists = 0; g_disable_len = 0;
    if (strncmp(want, "clear", 5) == 0) set_mode("clear"); else set_mode("set");
    if (strcmp(want, "set_ok") == 0) {
        g_disable_exists = 0;
    } else if (strcmp(want, "set_already_exists") == 0) {
        g_disable_exists = 1;
    } else if (strcmp(want, "set_fopen_fail") == 0) {
        g_fopen_w_fail = 1;
    } else if (strcmp(want, "set_write_fail") == 0) {
        g_fwrite_short = 1;
    } else if (strcmp(want, "set_fsync_fail") == 0) {
        g_fsync_rc_override = (unsigned)-1;
    } else if (strcmp(want, "set_fclose_fail") == 0) {
        g_fclose_rc_override = (unsigned)-1;
    } else if (strcmp(want, "set_unlock_fail") == 0) {
        g_unlock_rc = -1;
    } else if (strcmp(want, "set_pf_wrong") == 0) {
        g_drv.b[PR_DRV_OFF_PF] = (uint8_t)'A';
    } else if (strcmp(want, "set_fs_wrong") == 0) {
        g_drv.b[PR_DRV_OFF_FS_TYPE] = 0x10u;
    } else if (strcmp(want, "set_tmpfs_bad") == 0) {
        sim_mounts_build(0);
    } else if (strcmp(want, "clear_ok") == 0) {
        g_disable_exists = 1;
    } else if (strcmp(want, "clear_missing") == 0) {
        g_disable_exists = 0;
    } else if (strcmp(want, "clear_remove_fail") == 0) {
        g_disable_exists = 1; g_remove_rc_override = (unsigned)-1;
    } else if (strcmp(want, "clear_still_exists") == 0) {
        g_disable_exists = 1; g_remove_noop = 1;
    } else if (strcmp(want, "clear_unlock_fail") == 0) {
        g_disable_exists = 1; g_unlock_rc = -1;
    } else if (strcmp(want, "clear_pf_wrong") == 0) {
        g_disable_exists = 1; g_drv.b[PR_DRV_OFF_PF] = (uint8_t)'A';
    } else if (strcmp(want, "clear_fs_wrong") == 0) {
        g_disable_exists = 1; g_drv.b[PR_DRV_OFF_FS_TYPE] = 0x10u;
    } else if (strcmp(want, "mode_invalid") == 0) {
        set_mode("bogus");
    } else {
        fprintf(stderr, "hostsim: unknown scenario %s\n", want);
        exit(2);
    }
    sim_maps_build();
}

int main(int argc, char **argv)
{
    int rc;
    size_t i;
    static const char hx[] = "0123456789abcdef";
    if (argc != 2) { fprintf(stderr, "usage: a7r3_sd_disable_hostsim <scenario>\n"); return 2; }
    setup_scenario(argv[1]);
    rc = a7r3_sd_disable_core();
    fwrite(g_stdout, 1, g_stdout_len, stdout);
    printf("SIM_RC=%d\n", rc);
    printf("SIM_MODE_TEXT=%s\n", g_mode_text);
    printf("SIM_MOUNT_CALLS=%u\n", g_mount_calls);
    printf("SIM_DRV_CALLS=%u\n", g_drv_calls);
    printf("SIM_MUTEX_CALLS=%u\n", g_mutex_calls);
    printf("SIM_UNLOCK_CALLS=%u\n", g_unlock_calls);
    printf("SIM_SET_CTX_CALLS=%u\n", g_set_ctx_calls);
    printf("SIM_SET_CTX_CTX_OK=%u\n", g_ctx_ok ? 1u : 0u);
    printf("SIM_OPS_BEFORE_CTX=%u\n", g_ops_before_ctx);
    printf("SIM_FSFIRST_CALLS=%u\n", g_fsfirst_calls);
    printf("SIM_OPEN_W_CALLS=%u\n", g_open_w_calls);
    printf("SIM_FWRITE_CALLS=%u\n", g_fwrite_calls);
    printf("SIM_FSYNC_CALLS=%u\n", g_fsync_calls);
    printf("SIM_FCLOSE_CALLS=%u\n", g_fclose_calls);
    printf("SIM_OVERWRITE_ATTEMPTS=%u\n", g_overwrite_attempts);
    printf("SIM_REMOVE_CALLS=%u\n", g_remove_calls);
    printf("SIM_REMOVE_BAD_PATH=%u\n", g_remove_bad_path);
    printf("SIM_BAD_FS_PATH_CALLS=%u\n", g_bad_fs_path_calls);
    printf("SIM_BAD_PATH_CALLS=%u\n", g_bad_path_calls);
    printf("SIM_DISABLE_EXISTS_AFTER=%d\n", g_disable_exists);
    printf("SIM_DISABLE_LEN=%d\n", g_disable_len);
    printf("SIM_DISABLE_HEX=");
    for (i = 0; i < (size_t)(g_disable_len > 0 ? g_disable_len : 0) && i < sizeof(g_disable_buf); i++) {
        putchar(hx[g_disable_buf[i] >> 4]); putchar(hx[g_disable_buf[i] & 15]);
    }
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
    for (i = 0; i < g_result_len; i++) {
        putchar(hx[g_result_bytes[i] >> 4]); putchar(hx[g_result_bytes[i] & 15]);
    }
    putchar('\n');
    return 0;
}
