/* SD-card config persistence for the settings that exist in this A7R3A port.
 *
 * Full CONFIG.CFG is opt-in via /tmp_bt/addon_config (only honoured in a full
 * build); it writes only A7R3EXT\CONFIG.CFG on the SD card via libInfraFsys
 * pf2_*.  Also hosts the always-on names-only preference
 * A7R3EXT\LUTNAME.CFG (a7r3_lutname_*), used when addon_config is absent.
 * Never calls Backup_* or any Flash API.  Only the PRFILE/FAT path is
 * implemented: fs_type==0x10 (TNTFS) cards are skipped safely.
 *
 * Addresses below were checked against the A7R3A fw1.00 libInfraFsys.so
 * pulled read-only from the camera (md5 b7f9725a5100fc5146a07f4160256e0f):
 * fsys_GetDriveInfoFromPath 0x16af0, fsys_GetDeviceMutexId 0x16a10,
 * fsysDep_UnlockDevice 0x24f08, Fsys_GetMountDrives 0x17d70,
 * Fsys_Context 0x2501c, pf2_fopen/read/close 0x2cb84/0x2cc30/0x2c9f8,
 * pf2_fwrite/fsync/mkdir 0x2cd74/0x2cd54/0x2cf70 (Thumb bit +1 at call).
 */
#include "a7r3_sys.h"
#include "a7r3_config.h"
#include "a7r3_input.h"
#include "a7r3_ev_dial.h"
#include "a7r3_dual_hud.h"
#include "a7r3_menu_touch.h"
#include "a7r3_frame_mask.h"
#include "a7r3_perf_fix.h"
#include "a7r3_lut.h"
#include "a7r3_lut_view.h"
#include "a7r3_display_cal.h"
#include "a7r3_bulb14.h"
#include "a7r3_staple_track.h"
#include "a7r3_wifi5g.h"
extern int a7r3_frame_mask_is_ready(void);

#define CFG_SD_DIR   "A7R3EXT"
#define CFG_SD_REL   "A7R3EXT\\CONFIG.CFG"
#define CFG_CAP      2048u
/* Tiny always-on preference file (only when addon_config is NOT enabled):
 * remembers the LUT name language across cold boots.  Kept separate from
 * CONFIG.CFG so enabling the opt-in full config never happens implicitly. */
#define CFG_LUTNAME_SD_REL   "A7R3EXT\\LUTNAME.CFG"
#define CFG_LUTNAME_CAP      64u

#define FSYS_GET_DRV_FROM_PATH 0x00016AF1UL
#define FSYS_GET_DEV_MUTEX_ID  0x00016A11UL
#define FSYS_UNLOCK_DEVICE     0x00024F09UL
#define FSYS_GET_MOUNT_DRIVES  0x00017D71UL
#define FSYS_SET_CONTEXT       0x0002501DUL
#define FSYS_PF2_FOPEN         0x0002CB85UL
#define FSYS_PF2_FREAD         0x0002CC31UL
#define FSYS_PF2_FCLOSE        0x0002C9F9UL
#define FSYS_PF2_FWRITE        0x0002CD75UL
#define FSYS_PF2_FSYNC         0x0002CD55UL
#define FSYS_PF2_MKDIR         0x0002CF71UL

typedef int (*fsys_drv_fn)(const char *, void **);
typedef int (*fsys_mutex_fn)(const char *);
typedef int (*fsys_unlock_fn)(int);
typedef unsigned (*fsys_mounts_fn)(void);
typedef void (*fsys_ctx_fn)(void *);
typedef void *(*pf2_open_fn)(const char *, const char *);
typedef uint32_t (*pf2_read_fn)(void *, uint32_t, uint32_t, void *);
typedef uint32_t (*pf2_write_fn)(const void *, uint32_t, uint32_t, void *);
typedef int (*pf2_close_fn)(void *);
typedef int (*pf2_fsync_fn)(void *);
typedef int (*pf2_mkdir_fn)(const char *);
static fsys_drv_fn g_get_drv;
static fsys_mutex_fn g_get_mutex;
static fsys_unlock_fn g_unlock_dev;
static fsys_mounts_fn g_mount_drives;
static fsys_ctx_fn g_set_ctx;
static pf2_open_fn g_fopen;
static pf2_read_fn g_fread;
static pf2_write_fn g_fwrite;
static pf2_close_fn g_fclose;
static pf2_fsync_fn g_fsync;
static pf2_mkdir_fn g_mkdir;

static volatile int g_ready;
static volatile int g_pending;
static volatile unsigned g_pending_ms;
static unsigned g_last_scan_ms;
static char g_saved[CFG_CAP];
static char g_cur[CFG_CAP];
/* Separate names-only persistence (active when addon_config is not used). */
static int g_lutname_ready;
static int g_lutname_pending;
static unsigned g_lutname_pending_ms;
static unsigned g_lutname_last_scan_ms;
static int g_lutname_saved;

struct cfg_entry {
    const char *key;
    int min_v, max_v;
    int (*ready)(void);
    int (*get)(void);
    void (*set)(int);
};

static int r_input_ready(void) { return 1; }
static int r_evd(void) { return a7r3_ev_dial_is_ready(); }
static int r_dual(void) { return a7r3_dual_hud_has_payload(); }
static int r_lut(void) { return a7r3_lut_is_ready(); }
static int r_lutview(void) { return a7r3_lut_view_is_ready(); }
static int r_dcal(void) { return a7r3_display_cal_is_ready(); }
static int r_fm(void) { return a7r3_frame_mask_is_ready(); }
static int r_perf(void) { return a7r3_perf_fix_is_ready(); }
static int r_bulb(void) { return a7r3_bulb14_is_ready(); }
static int r_staple(void) { return a7r3_staple_track_is_ready(); }
static int r_wifi(void) { return a7r3_wifi5g_is_ready(); }
static int dcal_on(void) { return a7r3_display_cal_get_enabled(); }
static void dcal_on_set(int v) { a7r3_display_cal_set_enabled(v); }
static int dcal_p0(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_TEMP); }
static int dcal_p1(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_TINT); }
static int dcal_p2(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_SAT); }
static int dcal_p3(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_CONTRAST); }
static int dcal_p4(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_GAMMA); }
static void dcal_p0_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_TEMP, v); }
static void dcal_p1_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_TINT, v); }
static void dcal_p2_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_SAT, v); }
static void dcal_p3_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_CONTRAST, v); }
static void dcal_p4_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_GAMMA, v); }
/* P1-1: new axes and live-sidebar settings.  Same -30..+30 domain as the
 * legacy five, so old values are never clamped or reinterpreted. */
static int dcal_p5(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_HUE); }
static int dcal_p6(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_RGAIN); }
static int dcal_p7(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_GGAIN); }
static int dcal_p8(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_BGAIN); }
static void dcal_p5_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_HUE, v); }
static void dcal_p6_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_RGAIN, v); }
static void dcal_p7_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_GGAIN, v); }
static void dcal_p8_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_BGAIN, v); }
static int dcal_shortcut(void) { return a7r3_display_cal_get_shortcut(); }
static void dcal_shortcut_set(int v) { a7r3_display_cal_set_shortcut(v); }
static int dcal_side(void) { return a7r3_display_cal_get_side(); }
static void dcal_side_set(int v) { a7r3_display_cal_set_side(v); }
static int dcal_s1_exit(void) { return a7r3_display_cal_get_s1_exit(); }
static void dcal_s1_exit_set(int v) { a7r3_display_cal_set_s1_exit(v); }

/* Load raw values first; a7r3_config_install() resolves an old conflicting
 * pair after the whole file has been parsed (EV hold wins on this test build).
 * Live menu edits use the upstream conflict rule in a7r3_native_tab7.c. */
static void cfg_ev_hold_set(int v)
{
    a7r3_ev_dial_set_hold_key(v);
}
static void cfg_lut_shortcut_set(int v)
{
    a7r3_lut_view_set_shortcut(v);
}

static const struct cfg_entry g_tbl[] = {
    { "ev_shield", 0, 1, r_input_ready, a7r3_input_get_ev_dial_shield, a7r3_input_set_ev_dial_shield },
    /* Deliberately before ev.hold_key: an old buggy config can contain both
     * lut.shortcut=1 and ev.hold_key=1.  EV then takes the slot and LUT is
     * cleared, making the saved state self-healing on this test camera. */
    { "lut.shortcut", 0, 6, r_lutview, a7r3_lut_view_get_shortcut, cfg_lut_shortcut_set },
    { "ev.hold_key", 0, A7R3_EV_HOLD_COUNT - 1, r_evd, a7r3_ev_dial_get_hold_key, cfg_ev_hold_set },
    { "dual_hud", 0, 1, r_dual, a7r3_dual_hud_get_enabled, a7r3_dual_hud_set_enabled },
    { "menu_touch", 0, 1, r_input_ready, a7r3_menu_touch_get_enabled, a7r3_menu_touch_set_enabled },
    { "frame_mask.style", 0, 2, r_fm, a7r3_frame_mask_get_style, a7r3_frame_mask_set_style },
    { "frame_mask.ratio", 0, 3, r_fm, a7r3_frame_mask_get_ratio, a7r3_frame_mask_set_ratio },
    { "perf_fix", 0, 1, r_perf, a7r3_perf_fix_get_enabled, a7r3_perf_fix_set_enabled },
    { "lut.strength", 0, 19, r_lut, a7r3_lut_get_strength, a7r3_lut_set_strength },
    { "lut.contrast", 0, 12, r_lut, a7r3_lut_get_contrast, a7r3_lut_set_contrast },
    { "lut.sat", 0, 12, r_lut, a7r3_lut_get_sat, a7r3_lut_set_sat },
    { "lut.highlights", 0, 12, r_lut, a7r3_lut_get_highlights, a7r3_lut_set_highlights },
    { "lut.shadows", 0, 12, r_lut, a7r3_lut_get_shadows, a7r3_lut_set_shadows },
    { "lut.fade", 0, 9, r_lut, a7r3_lut_get_fade, a7r3_lut_set_fade },
    { "lut.name_lang", 0, 1, r_lut, a7r3_lut_get_name_lang, a7r3_lut_set_name_lang },
    { "lut.side", 0, 1, r_lutview, a7r3_lut_view_get_side, a7r3_lut_view_set_side },
    { "lut.s1_exit", 0, 1, r_lutview, a7r3_lut_view_get_s1_exit, a7r3_lut_view_set_s1_exit },
    { "dcal.preset", 0, 5, r_dcal, a7r3_display_cal_get_preset, a7r3_display_cal_set_preset },
    { "dcal.enabled", 0, 1, r_dcal, dcal_on, dcal_on_set },
    { "dcal.temp", -30, 30, r_dcal, dcal_p0, dcal_p0_set },
    { "dcal.tint", -30, 30, r_dcal, dcal_p1, dcal_p1_set },
    { "dcal.sat", -30, 30, r_dcal, dcal_p2, dcal_p2_set },
    { "dcal.contrast", -30, 30, r_dcal, dcal_p3, dcal_p3_set },
    { "dcal.gamma", -30, 30, r_dcal, dcal_p4, dcal_p4_set },
    { "dcal.hue", -30, 30, r_dcal, dcal_p5, dcal_p5_set },
    { "dcal.rgain", -30, 30, r_dcal, dcal_p6, dcal_p6_set },
    { "dcal.ggain", -30, 30, r_dcal, dcal_p7, dcal_p7_set },
    { "dcal.bgain", -30, 30, r_dcal, dcal_p8, dcal_p8_set },
    { "dcal.shortcut", 0, A7R3_DCAL_SHORTCUT_COUNT - 1, r_dcal, dcal_shortcut, dcal_shortcut_set },
    { "dcal.side", 0, A7R3_DCAL_SIDE_COUNT - 1, r_dcal, dcal_side, dcal_side_set },
    { "dcal.s1_exit", 0, 1, r_dcal, dcal_s1_exit, dcal_s1_exit_set },
    { "bulb14", 0, 1, r_bulb, a7r3_bulb14_get_enabled, a7r3_bulb14_set_enabled },
    { "staple", 0, 1, r_staple, a7r3_staple_track_get_enabled, a7r3_staple_track_set_enabled },
    { "wifi5g", 0, 5, r_wifi, a7r3_wifi5g_get_mode, a7r3_wifi5g_set_mode },
};

static int str_eq(const char *a, const char *b)
{
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == *b;
}
static int str_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void copy_str(char *d, const char *s, unsigned cap)
{
    unsigned i = 0;
    if (!cap) return;
    while (s[i] && i + 1 < cap) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static int append_text(char *b, unsigned *pos, unsigned cap, const char *s)
{
    while (*s) {
        if (*pos + 1 >= cap) return 0;
        b[(*pos)++] = *s++;
    }
    b[*pos] = '\0';
    return 1;
}
static int append_int(char *b, unsigned *pos, unsigned cap, int v)
{
    char tmp[12];
    unsigned n = 0;
    unsigned x;
    if (*pos + 1 >= cap) return 0;
    if (v < 0) { b[(*pos)++] = '-'; x = (unsigned)(-(v + 1)) + 1u; }
    else x = (unsigned)v;
    do { tmp[n++] = (char)('0' + (x % 10u)); x /= 10u; } while (x);
    while (n) {
        if (*pos + 1 >= cap) return 0;
        b[(*pos)++] = tmp[--n];
    }
    b[*pos] = '\0';
    return 1;
}
static int parse_int(const char *s, int *out)
{
    int sign = 1, v = 0, got = 0;
    if (*s == '-') { sign = -1; s++; } else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s++ - '0'); got = 1; if (v > 100000) return 0; }
    if (!got || *s) return 0;
    *out = v * sign;
    return 1;
}

static int collect(char *b, unsigned cap)
{
    unsigned i, pos = 0;
    append_text(b, &pos, cap, "version=1\n");
    for (i = 0u; i < (unsigned)(sizeof(g_tbl) / sizeof(g_tbl[0])); i++) {
        const struct cfg_entry *e = &g_tbl[i];
        if (e->ready && !e->ready()) continue;
        append_text(b, &pos, cap, e->key);
        append_text(b, &pos, cap, "=");
        append_int(b, &pos, cap, e->get());
        append_text(b, &pos, cap, "\n");
    }
    append_text(b, &pos, cap, "end=1\n");
    return (int)pos;
}

static int acquire(char drive, void **out_drv, int *out_mutex, uint8_t *out_fs)
{
    char root[4];
    void *drv = NULL;
    int rc, mid;
    const char *dn;
    if (!g_get_drv || !g_get_mutex || !g_unlock_dev) return -1;
    root[0] = drive; root[1] = ':'; root[2] = '\\'; root[3] = '\0';
    rc = g_get_drv(root, &drv);
    if (rc != 0 || !drv) return -1;
    mid = g_get_mutex((const char *)((const uint8_t *)drv + 0x954));
    if (mid < 0) return -1;
    if (!a7r3_pm_readable(drv, 0x980u)) { g_unlock_dev(mid); return -1; }
    dn = (const char *)drv + 0x954;
    if (a7r3_pm_readable(dn, 11u) && a7r3_bytes_eq(dn, "/dev/nflash", 11u)) {
        g_unlock_dev(mid); return -1;
    }
    if (!a7r3_pm_readable((const uint8_t *)drv + 0x920, 1u)) { g_unlock_dev(mid); return -1; }
    *out_fs = *((const uint8_t *)drv + 0x920);
    *out_drv = drv; *out_mutex = mid;
    return 0;
}

static int read_file(const char *rel, char *buf, unsigned cap)
{
    unsigned drives, i;
    if (!g_mount_drives || !g_set_ctx || !g_fopen || !g_fread || !g_fclose) return -1;
    drives = g_mount_drives();
    for (i = 0u; i < 26u; i++) {
        void *drv; int mid; uint8_t fst; char pf, path[48]; void *fp;
        unsigned got = 0u;
        if ((drives & (1u << i)) == 0u) continue;
        if (acquire((char)('A' + i), &drv, &mid, &fst) != 0) continue;
        if (fst == 0x10u) { g_unlock_dev(mid); continue; }
        pf = *((const char *)drv + 0x0a);
        if (pf < 'A' || pf > 'Z') pf = (char)('A' + i);
        path[0] = pf; path[1] = ':'; path[2] = '\\'; path[3] = '\0';
        /* copy the relative SD path after "X:\" */
        { const char *s = rel; unsigned k = 3u; while (*s && k + 1u < sizeof(path)) path[k++] = *s++; path[k] = '\0'; }
        g_set_ctx(*(void *const *)((const uint8_t *)drv + 0x250));
        fp = g_fopen(path, "r");
        if (fp) {
            while (got + 1u < cap) {
                uint32_t n = g_fread(buf + got, 1u, cap - 1u - got, fp);
                if (!n) break;
                got += n;
            }
            g_fclose(fp);
        }
        g_unlock_dev(mid);
        if (got > 0u) { buf[got] = '\0'; return (int)got; }
    }
    return -1;
}

static int write_file(const char *rel, const char *buf, unsigned len)
{
    unsigned drives, i;
    if (!g_mount_drives || !g_set_ctx || !g_fopen || !g_fwrite || !g_fclose) return -1;
    drives = g_mount_drives();
    for (i = 0u; i < 26u; i++) {
        void *drv; int mid; uint8_t fst; char pf, path[48], dpath[32]; void *fp;
        unsigned done = 0u; const char *s;
        if ((drives & (1u << i)) == 0u) continue;
        if (acquire((char)('A' + i), &drv, &mid, &fst) != 0) continue;
        if (fst == 0x10u) { g_unlock_dev(mid); continue; }
        pf = *((const char *)drv + 0x0a);
        if (pf < 'A' || pf > 'Z') pf = (char)('A' + i);
        dpath[0] = pf; dpath[1] = ':'; dpath[2] = '\\'; dpath[3] = '\0';
        s = CFG_SD_DIR;
        { unsigned k = 3u; while (*s && k + 1u < sizeof(dpath)) dpath[k++] = *s++; dpath[k] = '\0'; }
        path[0] = pf; path[1] = ':'; path[2] = '\\'; path[3] = '\0';
        s = rel;
        { unsigned k = 3u; while (*s && k + 1u < sizeof(path)) path[k++] = *s++; path[k] = '\0'; }
        g_set_ctx(*(void *const *)((const uint8_t *)drv + 0x250));
        if (g_mkdir) (void)g_mkdir(dpath);
        fp = g_fopen(path, "w");
        if (fp) {
            while (done < len) {
                uint32_t n = g_fwrite(buf + done, 1u, len - done, fp);
                if (!n) break;
                done += n;
            }
            if (g_fsync) (void)g_fsync(fp);
            g_fclose(fp);
        }
        g_unlock_dev(mid);
        if (done == len) return (int)done;
    }
    return -1;
}

static int load_file(char *buf)
{
    char *line = buf;
    unsigned applied = 0u;
    while (line && *line) {
        char *nl = line; char *eq = NULL; char *p;
        while (*nl && *nl != '\n' && *nl != '\r') { if (*nl == '=' && !eq) eq = nl; nl++; }
        if (*nl) *nl++ = '\0';
        if (eq && line[0] != '#') {
            *eq = '\0';
            for (p = line; *p == ' ' || *p == '\t'; p++) {}
            if (!str_eq(p, "version") && !str_eq(p, "end")) {
                unsigned i;
                for (i = 0u; i < (unsigned)(sizeof(g_tbl) / sizeof(g_tbl[0])); i++) {
                    const struct cfg_entry *e = &g_tbl[i];
                    int v;
                    if (!str_eq(p, e->key)) continue;
                    if (e->ready && !e->ready()) break;
                    if (!parse_int(eq + 1, &v)) break;
                    if (v < e->min_v) v = e->min_v;
                    if (v > e->max_v) v = e->max_v;
                    e->set(v); applied++;
                    break;
                }
            }
        }
        while (*nl == '\n' || *nl == '\r') nl++;
        line = nl;
    }
    return (int)applied;
}

static int bind_fsys(void)
{
    unsigned long base = a7r3_mod_base("/usr/lib/libInfraFsys.so");
    if (!base) return -1;
    g_get_drv = (fsys_drv_fn)(uintptr_t)(base + FSYS_GET_DRV_FROM_PATH);
    g_get_mutex = (fsys_mutex_fn)(uintptr_t)(base + FSYS_GET_DEV_MUTEX_ID);
    g_unlock_dev = (fsys_unlock_fn)(uintptr_t)(base + FSYS_UNLOCK_DEVICE);
    g_mount_drives = (fsys_mounts_fn)(uintptr_t)(base + FSYS_GET_MOUNT_DRIVES);
    g_set_ctx = (fsys_ctx_fn)(uintptr_t)(base + FSYS_SET_CONTEXT);
    g_fopen = (pf2_open_fn)(uintptr_t)(base + FSYS_PF2_FOPEN);
    g_fread = (pf2_read_fn)(uintptr_t)(base + FSYS_PF2_FREAD);
    g_fclose = (pf2_close_fn)(uintptr_t)(base + FSYS_PF2_FCLOSE);
    g_fwrite = (pf2_write_fn)(uintptr_t)(base + FSYS_PF2_FWRITE);
    g_fsync = (pf2_fsync_fn)(uintptr_t)(base + FSYS_PF2_FSYNC);
    g_mkdir = (pf2_mkdir_fn)(uintptr_t)(base + FSYS_PF2_MKDIR);
    return 0;
}

int a7r3_config_install(void)
{
    int n;
    if (g_ready) return 0;
    if (bind_fsys() != 0) { a7r3_log_str("SDK_CFG_NO_BASE\n"); return -1; }
    g_ready = 1;
    n = read_file(CFG_SD_REL, g_cur, CFG_CAP);
    if (n > 0) {
        int applied = load_file(g_cur);
        int eh = a7r3_ev_dial_get_hold_key();
        /* Our pre-fix config could save both owners of the same shortcut
         * (ev.hold_key=1 and lut.shortcut=1).  Normalise after reading the
         * file regardless of its key order, giving the EV hold slot priority
         * on this test camera.  P1-1 adds dcal.shortcut as a third possible
         * owner: EV wins, then the pre-existing LUT sidebar, then dcal. */
        if (eh >= 1 && eh <= 6) {
            if (a7r3_lut_view_get_shortcut() == eh) {
                a7r3_lut_view_set_shortcut(0);
                a7r3_log_hex("SDK_CFG_CONFLICT_FIX=", (unsigned long)eh);
            }
            if (a7r3_display_cal_is_ready() && a7r3_display_cal_get_shortcut() == eh) {
                a7r3_display_cal_set_shortcut(0);
                a7r3_log_hex("SDK_CFG_CONFLICT_FIX_DCAL=", (unsigned long)eh);
            }
        }
        {
            int lk = a7r3_lut_view_is_ready() ? a7r3_lut_view_get_shortcut() : 0;
            if (lk >= 1 && lk <= 6 && a7r3_display_cal_is_ready() &&
                a7r3_display_cal_get_shortcut() == lk) {
                a7r3_display_cal_set_shortcut(0);
                a7r3_log_hex("SDK_CFG_CONFLICT_FIX_DCAL=", (unsigned long)lk);
            }
        }
        a7r3_log_hex("SDK_CFG_LOAD=", (unsigned long)applied);
    } else {
        a7r3_log_hex("SDK_CFG_LOAD=", 0UL);
    }
    collect(g_saved, CFG_CAP);
    g_pending = 0;
    return 0;
}

static unsigned lutname_format(char *buf, int value)
{
    unsigned pos = 0u;
    append_text(buf, &pos, CFG_LUTNAME_CAP, "version=1\nlut.name_lang=");
    append_int(buf, &pos, CFG_LUTNAME_CAP, value);
    append_text(buf, &pos, CFG_LUTNAME_CAP, "\nend=1\n");
    return pos;
}

/* Always-on tiny preference store for the LUT display language, used when
 * addon_config is not enabled.  It reuses the same already-verified SD
 * pf2_* path as CONFIG.CFG and writes only A7R3EXT\LUTNAME.CFG.  It never
 * loads or applies any of the other CONFIG.CFG settings. */
int a7r3_lutname_install(void)
{
    char buf[CFG_LUTNAME_CAP];
    int n;
    if (g_lutname_ready || g_ready) return 0;
    if (bind_fsys() != 0) { a7r3_log_str("SDK_LUTNAME_NO_BASE\n"); return -1; }
    g_lutname_ready = 1;
    buf[0] = '\0';
    n = read_file(CFG_LUTNAME_SD_REL, buf, CFG_LUTNAME_CAP);
    if (n > 0) {
        int applied = load_file(buf);
        a7r3_log_hex("SDK_LUTNAME_LOAD=", (unsigned long)applied);
    } else {
        a7r3_log_hex("SDK_LUTNAME_LOAD=", 0UL);
    }
    /* Missing/invalid file: baseline is the current default without writing. */
    g_lutname_saved = a7r3_lut_get_name_lang();
    g_lutname_pending = 0;
    return 0;
}

void a7r3_lutname_tick(void)
{
    unsigned now;
    int cur, n;
    char buf[CFG_LUTNAME_CAP];
    if (!g_lutname_ready) return;
    now = a7r3_now_ms();
    if ((unsigned)(now - g_lutname_last_scan_ms) < 250u) return;
    g_lutname_last_scan_ms = now;
    cur = a7r3_lut_get_name_lang();
    if (cur == g_lutname_saved) { g_lutname_pending = 0; return; }
    if (!g_lutname_pending) { g_lutname_pending = 1; g_lutname_pending_ms = now; return; }
    if ((unsigned)(now - g_lutname_pending_ms) < 1500u) return;
    n = write_file(CFG_LUTNAME_SD_REL, buf, lutname_format(buf, cur));
    if (n > 0) {
        g_lutname_saved = cur;
        g_lutname_pending = 0;
        a7r3_log_hex("SDK_LUTNAME_SAVE=", 1UL);
    } else {
        g_lutname_pending = 0;
        a7r3_log_hex("SDK_LUTNAME_SAVE=", 0UL);
    }
}

void a7r3_lutname_remove(void)
{
    char buf[CFG_LUTNAME_CAP];
    int cur;
    if (!g_lutname_ready) return;
    cur = a7r3_lut_get_name_lang();
    if (cur != g_lutname_saved)
        (void)write_file(CFG_LUTNAME_SD_REL, buf, lutname_format(buf, cur));
    g_lutname_ready = 0;
    g_lutname_pending = 0;
}

void a7r3_config_tick(void)
{
    unsigned now;
    int n;
    a7r3_lutname_tick();
    if (!g_ready) return;
    now = a7r3_now_ms();
    if ((unsigned)(now - g_last_scan_ms) < 250u) return;
    g_last_scan_ms = now;
    n = collect(g_cur, CFG_CAP);
    if (n <= 0 || str_eq(g_cur, g_saved)) { g_pending = 0; return; }
    if (!g_pending) { g_pending = 1; g_pending_ms = now; return; }
    if ((unsigned)(now - g_pending_ms) < 1500u) return;
    n = write_file(CFG_SD_REL, g_cur, (unsigned)n);
    if (n > 0) {
        copy_str(g_saved, g_cur, CFG_CAP);
        g_pending = 0;
        a7r3_log_hex("SDK_CFG_SAVE=", 1UL);
    } else {
        g_pending = 0;
        a7r3_log_hex("SDK_CFG_SAVE=", 0UL);
    }
}

void a7r3_config_remove(void)
{
    a7r3_lutname_remove();
    if (!g_ready) return;
    /* Flush before other menu/module teardown if a change is still pending. */
    if (collect(g_cur, CFG_CAP) > 0 && !str_eq(g_cur, g_saved))
        (void)write_file(CFG_SD_REL, g_cur, (unsigned)str_len(g_cur));
    g_ready = 0;
    g_pending = 0;
}
