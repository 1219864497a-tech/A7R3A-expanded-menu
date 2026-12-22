/* a7r3_sd_slot_update_hostsim.c - HOST-ONLY simulator for slot update/read.
 * Compiles the real single-DSO source with fake syscalls/Fsys.  Never ARM.
 */
#define A7R3_SD_PROBE_HOST 1
#include "a7r3_sd_slot_update_probe.c"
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
static unsigned g_open_r_calls, g_open_w_calls, g_fread_calls, g_fwrite_calls;
static unsigned g_fsync_calls, g_fclose_calls;
static unsigned g_ops_before_ctx, g_bad_fs_path_calls;
static int g_unlock_rc, g_mutex_rc = 3;
static int g_fopen_r_fail, g_fopen_w_fail, g_fwrite_short, g_fsync_fail, g_fclose_fail;
static int g_readback_corrupt;
static int g_ctx_ok;
static uintptr_t g_ctx_expected;

static int g_slot_exists, g_slot_len;
static unsigned char g_slot_buf[256];
static int g_state_exists, g_state_len;
static unsigned char g_state_buf[160];
static int g_read_pos, g_read_kind; /* 1=slot, 2=state */
static int g_write_pos;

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
    if (strcmp(mode, "r") == 0) {
        g_open_r_calls++;
        if (g_set_ctx_calls == 0) g_ops_before_ctx++;
        if (strcmp(path, PR_SLOT_FILE) == 0) {
            if (g_fopen_r_fail || !g_slot_exists) return NULL;
            g_read_kind = 1; g_read_pos = 0;
            return (void *)(uintptr_t)0x1002;
        }
        if (strcmp(path, PR_STATE_FILE) == 0) {
            if (g_fopen_r_fail || !g_state_exists) return NULL;
            g_read_kind = 2; g_read_pos = 0;
            return (void *)(uintptr_t)0x1002;
        }
        g_bad_fs_path_calls++; return NULL;
    }
    if (strcmp(mode, "w") == 0) {
        g_open_w_calls++;
        if (g_set_ctx_calls == 0) g_ops_before_ctx++;
        if (strcmp(path, PR_SLOT_FILE) != 0) { g_bad_fs_path_calls++; return NULL; }
        if (g_fopen_w_fail) return NULL;
        g_slot_exists = 1; g_slot_len = 0; g_write_pos = 0;
        return (void *)(uintptr_t)0x1001;
    }
    g_bad_fs_path_calls++; return NULL;
}
static uint32_t sim_fread(void *buf, uint32_t size, uint32_t count, void *fp)
{
    uint32_t n;
    const unsigned char *src;
    int len;
    g_fread_calls++;
    if (fp != (void *)(uintptr_t)0x1002 || size != 1u) return 0u;
    if (g_read_kind == 1) { src = g_slot_buf; len = g_slot_len; }
    else if (g_read_kind == 2) { src = g_state_buf; len = g_state_len; }
    else return 0u;
    if (g_read_pos >= len) return 0u;
    n = (uint32_t)(len - g_read_pos);
    if (n > count) n = count;
    memcpy(buf, src + g_read_pos, n);
    if (g_read_kind == 1 && g_readback_corrupt && g_open_w_calls > 0) {
        /* Corrupt only the post-write readback (read after a write happened). */
        if (n > 0) ((unsigned char *)buf)[0] ^= 0x01u;
    }
    g_read_pos += (int)n;
    return n;
}
static uint32_t sim_fwrite(const void *buf, uint32_t size, uint32_t count, void *fp)
{
    uint32_t n = count;
    g_fwrite_calls++;
    if (fp != (void *)(uintptr_t)0x1001 || size != 1u) return 0u;
    if (g_fwrite_short && g_fwrite_calls == 1u) n = 0u;
    if (g_slot_len + (int)n > (int)sizeof(g_slot_buf)) n = (uint32_t)(sizeof(g_slot_buf) - (size_t)g_slot_len);
    if (n) memcpy(g_slot_buf + g_slot_len, buf, n);
    g_slot_len += (int)n; g_write_pos += (int)n;
    return n;
}
static int sim_fsync(void *fp)
{
    g_fsync_calls++;
    if (fp != (void *)(uintptr_t)0x1001) return -1;
    return g_fsync_fail ? -1 : 0;
}
static int sim_fclose(void *fp)
{
    g_fclose_calls++;
    if (fp != (void *)(uintptr_t)0x1001 && fp != (void *)(uintptr_t)0x1002) return -1;
    /* Fail close only after a write handle was opened, so the old-read close
     * still succeeds and the probe reaches the write-close failure. */
    return (g_fclose_fail && g_open_w_calls > 0) ? -1 : 0;
}
static int sim_fsfirst(void *drv, const char *pat, unsigned attr, void *info)
{
    uintptr_t np;
    int exists;
    g_fsfirst_calls++;
    if (drv != (void *)g_drv.b || attr != 0x80u) g_bad_path_calls++;
    if (strcmp(pat, PR_SLOT_FILE) == 0) { exists = g_slot_exists; np = sim_name_slot("SLOT_A.MF", 0); }
    else if (strcmp(pat, PR_STATE_FILE) == 0) { exists = g_state_exists; np = sim_name_slot("STATE.BIN", 0); }
    else { g_bad_fs_path_calls++; return (int)0x80000086u; }
    if (!exists) return 2;
    memset(info, 0, PR_FIND_INFO_SIZE);
    memcpy(info, &np, sizeof(np));
    ((uint8_t *)info)[0x26] = 0x20u;
    return 0;
}
struct pr_fsys a7r3_sd_host_fsys = {
    sim_get_drv, sim_get_mutex, sim_unlock, sim_get_mounts, sim_set_ctx,
    sim_fopen, sim_fwrite, sim_fsync, sim_fclose, sim_fread, sim_fsfirst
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
static void build_state(uint8_t code, uint32_t seq, const uint8_t *digest)
{
    memset(g_state_buf, 0, sizeof(g_state_buf));
    memcpy(g_state_buf, "A7R3ST01", 8);
    g_state_buf[8] = 1; g_state_buf[10] = 96; g_state_buf[12] = code;
    g_state_buf[13] = 0; g_state_buf[14] = 1; g_state_buf[15] = 0;
    memcpy(g_state_buf + 16, &seq, 4);
    memcpy(g_state_buf + 32, digest, 32);
    g_state_buf[64] = 0xAA; g_state_buf[65] = 0xBB;   /* fake self-sha area not parsed */
    g_state_len = 96; g_state_exists = 1;
}
static void setup_scenario(const char *want)
{
    snprintf(g_scenario, sizeof(g_scenario), "%s", want);
    sim_drv_reset();
    sim_mounts_build(1);
    g_slot_exists = 1; g_slot_len = 160;
    memcpy(g_slot_buf, PR_OLD_MANIFEST, 160);
    g_state_exists = 0; g_state_len = 0;
    if (strncmp(want, "rollback", 8) == 0) set_mode("rollback");
    else if (strncmp(want, "read1", 5) == 0) set_mode("read1");
    else if (strncmp(want, "read_", 5) == 0) set_mode("read");
    else set_mode("update");
    if (strcmp(want, "rollback_ok") == 0) {
        memcpy(g_slot_buf, PR_NEW_MANIFEST, 160);   /* current seq2 -> write back seq1 */
    } else if (strcmp(want, "rollback_wrong_old") == 0) {
        /* current is seq1 (default old bytes): rollback must refuse */
    } else if (strcmp(want, "rollback_unlock_fail") == 0) {
        memcpy(g_slot_buf, PR_NEW_MANIFEST, 160); g_unlock_rc = -1;
    } else if (strcmp(want, "rollback_readback_fail") == 0) {
        memcpy(g_slot_buf, PR_NEW_MANIFEST, 160); g_readback_corrupt = 1;
    } else if (strcmp(want, "update_ok") == 0) {
        /* old slot -> new manifest */
    } else if (strcmp(want, "update_missing") == 0) {
        g_slot_exists = 0; g_slot_len = 0;
    } else if (strcmp(want, "update_old_mismatch") == 0) {
        g_slot_buf[0] ^= 0xFF;   /* wrong 160 bytes with valid length */
    } else if (strcmp(want, "update_old_short") == 0) {
        g_slot_len = 159;
    } else if (strcmp(want, "update_fopen_r_fail") == 0) {
        g_fopen_r_fail = 1;
    } else if (strcmp(want, "update_fopen_w_fail") == 0) {
        g_fopen_w_fail = 1;
    } else if (strcmp(want, "update_write_fail") == 0) {
        g_fwrite_short = 1;
    } else if (strcmp(want, "update_fsync_fail") == 0) {
        g_fsync_fail = 1;
    } else if (strcmp(want, "update_fclose_fail") == 0) {
        g_fclose_fail = 1;
    } else if (strcmp(want, "update_readback_fail") == 0) {
        g_readback_corrupt = 1;
    } else if (strcmp(want, "update_unlock_fail") == 0) {
        g_unlock_rc = -1;
    } else if (strcmp(want, "update_pf_wrong") == 0) {
        g_drv.b[PR_DRV_OFF_PF] = (uint8_t)'A';
    } else if (strcmp(want, "update_fs_wrong") == 0) {
        g_drv.b[PR_DRV_OFF_FS_TYPE] = 0x10u;
    } else if (strcmp(want, "update_tmpfs_bad") == 0) {
        sim_mounts_build(0);
    } else if (strcmp(want, "read_ok") == 0) {
        build_state(1, 2, PR_NEW_DIGEST);
    } else if (strcmp(want, "read_trying") == 0) {
        build_state(2, 2, PR_NEW_DIGEST);
    } else if (strcmp(want, "read_mismatch") == 0) {
        build_state(1, 2, PR_OLD_MANIFEST + 128);
    } else if (strcmp(want, "read_missing") == 0) {
        g_state_exists = 0;
    } else if (strcmp(want, "read_unlock_fail") == 0) {
        build_state(1, 2, PR_NEW_DIGEST); g_unlock_rc = -1;
    } else if (strcmp(want, "read1_ok") == 0) {
        build_state(1, 1, PR_OLD_MANIFEST + 128);
    } else if (strcmp(want, "read1_mismatch") == 0) {
        build_state(1, 1, PR_NEW_DIGEST);
    } else if (strcmp(want, "read1_unlock_fail") == 0) {
        build_state(1, 1, PR_OLD_MANIFEST + 128); g_unlock_rc = -1;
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
    if (argc != 2) { fprintf(stderr, "usage: a7r3_sd_slot_update_hostsim <scenario>\n"); return 2; }
    setup_scenario(argv[1]);
    rc = a7r3_sd_slot_update_core();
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
    printf("SIM_OPEN_R_CALLS=%u\n", g_open_r_calls);
    printf("SIM_OPEN_W_CALLS=%u\n", g_open_w_calls);
    printf("SIM_FREAD_CALLS=%u\n", g_fread_calls);
    printf("SIM_FWRITE_CALLS=%u\n", g_fwrite_calls);
    printf("SIM_FSYNC_CALLS=%u\n", g_fsync_calls);
    printf("SIM_FCLOSE_CALLS=%u\n", g_fclose_calls);
    printf("SIM_BAD_FS_PATH_CALLS=%u\n", g_bad_fs_path_calls);
    printf("SIM_BAD_PATH_CALLS=%u\n", g_bad_path_calls);
    printf("SIM_SLOT_EXISTS_AFTER=%d\n", g_slot_exists);
    printf("SIM_SLOT_LEN=%d\n", g_slot_len);
    printf("SIM_SLOT_HEX=");
    for (i = 0; i < (size_t)(g_slot_len > 0 ? g_slot_len : 0) && i < sizeof(g_slot_buf); i++) {
        putchar(hx[g_slot_buf[i] >> 4]); putchar(hx[g_slot_buf[i] & 15]);
    }
    putchar('\n');
    printf("SIM_STATE_EXISTS_AFTER=%d\n", g_state_exists);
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
