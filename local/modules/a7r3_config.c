#include "a7r3_config.h"
#include "a7r3_config_parse.h"
#include "a7r3_shoot_assist.h"
#include "a7r3_shoot_assist_core.h"
#include "a7r3_ev_dial.h"
#include "a7r3_sys.h"
#include "a7r3_input.h"
#include "a7r3_lut.h"
#include "a7r3_lut_view.h"
#include "a7r3_menu_touch.h"
#include "a7r3_perf_fix.h"
#include "a7r3_bulb14.h"
#include "a7r3_staple_track.h"
#include "a7r3_wifi5g.h"
#include "a7r3_display_cal.h"
#include "a7r3_dual_hud.h"
#include "a7r3_frame_mask.h"
#include "a7r3_rear_lcd60.h"
#include "a7r3_pb_wave.h"
#include "a7r3_lv_wave.h"
#include "a7r3_radial_menu.h"
#include "a7r3_focus_bracket.h"
#include "a7r3_focus_bracket_view.h"
extern int a7r3_frame_mask_is_ready(void);

#include <stdint.h>

/* Verified on camera-pulled libInfraFsys.so (md5 b7f9725a5100fc5146a07f4160256e0f). */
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

/* VERIFIED Thumb offsets in libInfraMediaCommon.so (same as a7r3_shutter_sfx.c). */
#define MC_TNTFS_MKDIR         0x0001A0A1UL
#define MC_TNTFS_FOPEN         0x0001AA89UL
#define MC_TNTFS_FCLOSE        0x0001ABB1UL
#define MC_TNTFS_FREAD         0x0001AC6DUL
#define MC_TNTFS_FWRITE        0x0001AD51UL

#define CFG_DIR_NAME "A7R3EXT"
#define CFG_REL_PATH "A7R3EXT\\CONFIG.CFG"
#define CFG_CAP      3072u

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

typedef void *(*tnt_open_fn)(const char *, const char *);
typedef int (*tnt_read_fn)(void *, void *, int);
typedef int (*tnt_write_fn)(void *, const void *, int);
typedef int (*tnt_close_fn)(void *);
typedef int (*tnt_mkdir_fn)(const char *, int);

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

static tnt_open_fn g_t_open;
static tnt_read_fn g_t_read;
static tnt_write_fn g_t_write;
static tnt_close_fn g_t_close;
static tnt_mkdir_fn g_t_mkdir;

/* ------------------------------------------------------------------ table */

struct cfg_entry {
    const char *key;
    int min_v, max_v;
    int (*ready)(void);
    int (*get)(void);
    void (*set)(int);
};

static int r_one(void) { return 1; }
static int r_evd(void) { return a7r3_ev_dial_is_ready(); }
static int r_lut(void) { return a7r3_lut_is_ready(); }
static int r_lutview(void) { return a7r3_lut_view_is_ready(); }
static int r_dcal(void) { return a7r3_display_cal_is_ready(); }
static int r_perf(void) { return a7r3_perf_fix_is_ready(); }
static int r_bulb(void) { return a7r3_bulb14_is_ready(); }
static int r_staple(void) { return a7r3_staple_track_is_ready(); }
static int r_wifi(void) { return a7r3_wifi5g_is_ready(); }
static int r_sa(void) { return a7r3_shoot_assist_is_installed(); }
static int r_dual(void) { return a7r3_dual_hud_has_payload(); }
static int r_fm(void) { return a7r3_frame_mask_is_ready(); }
static int r_radial(void) { return a7r3_radial_menu_is_ready(); }
static int cfg_fbview_ready(void)
{
    return a7r3_focus_bracket_is_ready() && a7r3_focus_bracket_view_is_ready();
}

/* P1-1 (this tree): the 9-axis dcal upgrade and its live-sidebar settings. */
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
static int dcal_p5(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_HUE); }
static int dcal_p6(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_RGAIN); }
static int dcal_p7(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_GGAIN); }
static int dcal_p8(void) { return a7r3_display_cal_get_param(A7R3_DCAL_PARAM_BGAIN); }
static void dcal_p5_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_HUE, v); }
static void dcal_p6_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_RGAIN, v); }
static void dcal_p7_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_GGAIN, v); }
static void dcal_p8_set(int v) { a7r3_display_cal_set_param(A7R3_DCAL_PARAM_BGAIN, v); }
static int dcal_shortcut(void) { return a7r3_display_cal_get_shortcut(); }
static void cfg_dcal_shortcut_set(int v)
{
    if (v >= 1 && v <= 6 && cfg_fbview_ready() &&
        a7r3_focus_bracket_view_get_shortcut() == v)
        a7r3_focus_bracket_view_set_shortcut(A7R3_FBVIEW_SHORTCUT_OFF);
    if (v >= 1 && v <= 6 && a7r3_radial_menu_is_ready() &&
        a7r3_radial_menu_get_shortcut() == v)
        a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF);
    a7r3_display_cal_set_shortcut(v);
}
static int dcal_side(void) { return a7r3_display_cal_get_side(); }
static void dcal_side_set(int v) { a7r3_display_cal_set_side(v); }
static int dcal_s1_exit(void) { return a7r3_display_cal_get_s1_exit(); }
static void dcal_s1_exit_set(int v) { a7r3_display_cal_set_s1_exit(v); }

static int cfg_autosave_get(void) { return a7r3_config_get_auto_save(); }
static void cfg_autosave_set(int v) { a7r3_config_set_auto_save(v); }

static void cfg_lut_strength_set(int v)
{
    int mx = a7r3_lut_strength_max();
    if (v > mx)
        v = mx;
    a7r3_lut_set_strength(v);
}

static void cfg_ev_hold_set(int v)
{
    if (v >= 1 && v <= 6 && cfg_fbview_ready() &&
        a7r3_focus_bracket_view_get_shortcut() == v)
        a7r3_focus_bracket_view_set_shortcut(A7R3_FBVIEW_SHORTCUT_OFF);
    if (v >= 1 && v <= 6 && a7r3_radial_menu_is_ready() &&
        a7r3_radial_menu_get_shortcut() == v)
        a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF);
    a7r3_ev_dial_apply_hold_key(v);
}

static void cfg_rear_lcd60_set(int v)
{
    /* Boot-time restore only changes the preference.  The live FPS request is
     * issued when the user switches the option, matching V2.10. */
    a7r3_rear_lcd60_set_enabled(v, 0);
}

static void cfg_lut_shortcut_set(int v)
{
    if (v >= 1 && v <= 6 && cfg_fbview_ready() &&
        a7r3_focus_bracket_view_get_shortcut() == v)
        a7r3_focus_bracket_view_set_shortcut(A7R3_FBVIEW_SHORTCUT_OFF);
    if (v >= 1 && v <= 6 && a7r3_radial_menu_is_ready() &&
        a7r3_radial_menu_get_shortcut() == v)
        a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF);
    a7r3_lut_view_set_shortcut(v);
}

static void cfg_radial_shortcut_set(int v)
{
    if (v != 0 && v <= 6 && cfg_fbview_ready() &&
        a7r3_focus_bracket_view_get_shortcut() == v)
        a7r3_focus_bracket_view_set_shortcut(A7R3_FBVIEW_SHORTCUT_OFF);
    if (v != 0 && a7r3_lut_view_is_ready() &&
        a7r3_lut_view_get_shortcut() == v)
        a7r3_lut_view_set_shortcut(A7R3_LUTVIEW_SHORTCUT_OFF);
    if (v != 0 && a7r3_display_cal_is_ready() &&
        a7r3_display_cal_get_shortcut() == v)
        a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_OFF);
    if (v >= A7R3_EV_HOLD_FN && v <= A7R3_EV_HOLD_C4 &&
        a7r3_ev_dial_is_ready() && a7r3_ev_dial_get_hold_key() == v)
        a7r3_ev_dial_set_hold_key(A7R3_EV_HOLD_OFF);
    a7r3_radial_menu_set_shortcut(v);
}

static void cfg_fb_shortcut_set(int v)
{
    if (v >= 1 && v <= 6 && a7r3_lut_view_is_ready() &&
        a7r3_lut_view_get_shortcut() == v)
        a7r3_lut_view_set_shortcut(A7R3_LUTVIEW_SHORTCUT_OFF);
    if (v >= 1 && v <= 6 && a7r3_display_cal_is_ready() &&
        a7r3_display_cal_get_shortcut() == v)
        a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_OFF);
    if (v >= A7R3_EV_HOLD_FN && v <= A7R3_EV_HOLD_C4 &&
        a7r3_ev_dial_is_ready() && a7r3_ev_dial_get_hold_key() == v)
        a7r3_ev_dial_set_hold_key(A7R3_EV_HOLD_OFF);
    if (v >= 1 && v <= 6 && a7r3_radial_menu_is_ready() &&
        a7r3_radial_menu_get_shortcut() == v)
        a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF);
    a7r3_focus_bracket_view_set_shortcut(v);
}

#define DECL_SA_CFG_RW(SUFFIX, ITEM_ID) \
    static int sa_##SUFFIX##_get(void) { return a7r3_shoot_assist_menu_get(ITEM_ID); } \
    static void sa_##SUFFIX##_set(int v) { a7r3_shoot_assist_menu_set(ITEM_ID, v); }

DECL_SA_CFG_RW(step_opt,    SA_ITEM_STEP_OPT)
DECL_SA_CFG_RW(dof_order,   SA_ITEM_DOF_ORDER)
DECL_SA_CFG_RW(progress,    SA_ITEM_PROGRESS_OSD)
DECL_SA_CFG_RW(tb_mode,     SA_ITEM_TB_MODE)
DECL_SA_CFG_RW(tb_custom,   SA_ITEM_TB_CUSTOM_IDX)
DECL_SA_CFG_RW(brk_mode,    SA_ITEM_BRK_MODE)
DECL_SA_CFG_RW(brk_step,    SA_ITEM_BRK_EV_STEP)
DECL_SA_CFG_RW(brk_enum,    SA_ITEM_BRK_EV_NUM)
DECL_SA_CFG_RW(brk_lnum,    SA_ITEM_BRK_LUT_NUM)
DECL_SA_CFG_RW(ivl_count,   SA_ITEM_IVL_COUNT_OPT)
DECL_SA_CFG_RW(ivl_sec,     SA_ITEM_IVL_SEC_OPT)
DECL_SA_CFG_RW(ivl_gap,     SA_ITEM_IVL_GAP_OPT)
DECL_SA_CFG_RW(ivl_mf,      SA_ITEM_IVL_MF_LOCK)

static const struct cfg_entry g_tbl[] = {
    { "cfg.auto", 0, 1, r_one, cfg_autosave_get, cfg_autosave_set },
    /* EV hold takes priority over LUT sidebar shortcut; keep ev.hold_key AFTER
     * lut.shortcut and ev_shield so apply order resolves conflicts cleanly. */
    { "ev_shield", 0, 1, r_one, a7r3_input_get_ev_dial_shield, a7r3_input_set_ev_dial_shield },
    { "lut.shortcut", 0, 6, r_lutview, a7r3_lut_view_get_shortcut, cfg_lut_shortcut_set },
    { "ev.hold_key", 0, A7R3_EV_HOLD_COUNT - 1, r_evd, a7r3_ev_dial_get_hold_key, cfg_ev_hold_set },

    { "sa.step_opt", 0, SA_STEP_OPT_COUNT - 1, r_sa, sa_step_opt_get, sa_step_opt_set },
    { "sa.dof_order", 0, SA_DOF_ORDER_COUNT - 1, r_sa, sa_dof_order_get, sa_dof_order_set },
    { "sa.progress", 0, 1, r_sa, sa_progress_get, sa_progress_set },
    { "sa.tb_mode", 0, TB_MODE_COUNT - 1, r_sa, sa_tb_mode_get, sa_tb_mode_set },
    { "sa.tb_custom", 0, TB_CUSTOM_COUNT - 1, r_sa, sa_tb_custom_get, sa_tb_custom_set },
    { "sa.brk_mode", 0, SA_BRK_MODE_COUNT - 1, r_sa, sa_brk_mode_get, sa_brk_mode_set },
    { "sa.brk_step", 0, SA_BRK_STEP_OPT_COUNT - 1, r_sa, sa_brk_step_get, sa_brk_step_set },
    { "sa.brk_enum", 0, SA_BRK_EV_NUM_OPT_COUNT - 1, r_sa, sa_brk_enum_get, sa_brk_enum_set },
    { "sa.brk_lnum", 0, SA_BRK_LUT_NUM_OPT_COUNT - 1, r_sa, sa_brk_lnum_get, sa_brk_lnum_set },
    { "sa.ivl_count", 0, SA_IVL_COUNT_OPT_COUNT - 1, r_sa, sa_ivl_count_get, sa_ivl_count_set },
    { "sa.ivl_sec", 0, SA_IVL_SEC_OPT_COUNT - 1, r_sa, sa_ivl_sec_get, sa_ivl_sec_set },
    { "sa.ivl_gap", 0, SA_IVL_GAP_OPT_COUNT - 1, r_sa, sa_ivl_gap_get, sa_ivl_gap_set },
    { "sa.ivl_mf", 0, 1, r_sa, sa_ivl_mf_get, sa_ivl_mf_set },

    { "menu_touch", 0, 1, r_one, a7r3_menu_touch_get_enabled, a7r3_menu_touch_set_enabled },
    { "perf_fix", 0, 1, r_perf, a7r3_perf_fix_get_enabled, a7r3_perf_fix_set_enabled },
    { "lut.strength", 0, 19, r_lut, a7r3_lut_get_strength, cfg_lut_strength_set },
    { "lut.contrast", 0, 12, r_lut, a7r3_lut_get_contrast, a7r3_lut_set_contrast },
    { "lut.sat", 0, 12, r_lut, a7r3_lut_get_sat, a7r3_lut_set_sat },
    { "lut.highlights", 0, 12, r_lut, a7r3_lut_get_highlights, a7r3_lut_set_highlights },
    { "lut.shadows", 0, 12, r_lut, a7r3_lut_get_shadows, a7r3_lut_set_shadows },
    { "lut.fade", 0, 9, r_lut, a7r3_lut_get_fade, a7r3_lut_set_fade },
    { "lut.side", 0, 1, r_lutview, a7r3_lut_view_get_side, a7r3_lut_view_set_side },
    { "lut.s1_exit", 0, 1, r_lutview, a7r3_lut_view_get_s1_exit, a7r3_lut_view_set_s1_exit },
    { "dcal.enabled", 0, 1, r_dcal, a7r3_display_cal_get_enabled, a7r3_display_cal_set_enabled },
    { "dcal.preset", 0, 5, r_dcal, a7r3_display_cal_get_preset, a7r3_display_cal_set_preset },
    { "dcal.temp", -30, 30, r_dcal, dcal_p0, dcal_p0_set },
    { "dcal.tint", -30, 30, r_dcal, dcal_p1, dcal_p1_set },
    { "dcal.sat", -30, 30, r_dcal, dcal_p2, dcal_p2_set },
    { "dcal.contrast", -30, 30, r_dcal, dcal_p3, dcal_p3_set },
    { "dcal.gamma", -30, 30, r_dcal, dcal_p4, dcal_p4_set },
    { "dcal.hue", -30, 30, r_dcal, dcal_p5, dcal_p5_set },
    { "dcal.rgain", -30, 30, r_dcal, dcal_p6, dcal_p6_set },
    { "dcal.ggain", -30, 30, r_dcal, dcal_p7, dcal_p7_set },
    { "dcal.bgain", -30, 30, r_dcal, dcal_p8, dcal_p8_set },
    { "dcal.shortcut", 0, A7R3_DCAL_SHORTCUT_COUNT - 1, r_dcal, dcal_shortcut, cfg_dcal_shortcut_set },
    /* Focus bracketing (V2.22 structure; around direction excluded on ABI3). */
    { "fb.shots", 0, A7R3_FB_SHOTS_COUNT - 1, a7r3_focus_bracket_is_ready, a7r3_focus_bracket_get_shots_idx, a7r3_focus_bracket_set_shots_idx },
    { "fb.step", 0, A7R3_FB_STEP_COUNT - 1, a7r3_focus_bracket_is_ready, a7r3_focus_bracket_get_step_idx, a7r3_focus_bracket_set_step_idx },
    { "fb.dir", 0, A7R3_FB_DIR_COUNT - 1, a7r3_focus_bracket_is_ready, a7r3_focus_bracket_get_dir, a7r3_focus_bracket_set_dir },
    { "fb.return", 0, 1, a7r3_focus_bracket_is_ready, a7r3_focus_bracket_get_auto_return, a7r3_focus_bracket_set_auto_return },
    { "fb.group", 0, 1, a7r3_focus_bracket_is_ready, a7r3_focus_bracket_get_group_photos, a7r3_focus_bracket_set_group_photos },
    { "fb.hud", 0, 1, a7r3_focus_bracket_is_ready, a7r3_focus_bracket_get_hud_sticky, a7r3_focus_bracket_set_hud_sticky },
    { "fb.shortcut", 0, A7R3_FBVIEW_SHORTCUT_COUNT - 1, cfg_fbview_ready, a7r3_focus_bracket_view_get_shortcut, cfg_fb_shortcut_set },
    { "radial.shortcut", 0, A7R3_RADIAL_SHORTCUT_COUNT - 1, r_radial, a7r3_radial_menu_get_shortcut, cfg_radial_shortcut_set },
    { "dcal.side", 0, A7R3_DCAL_SIDE_COUNT - 1, r_dcal, dcal_side, dcal_side_set },
    { "dcal.s1_exit", 0, 1, r_dcal, dcal_s1_exit, dcal_s1_exit_set },
    { "dual_hud", 0, 1, r_dual, a7r3_dual_hud_get_enabled, a7r3_dual_hud_set_enabled },
    { "frame_mask.style", 0, 2, r_fm, a7r3_frame_mask_get_style, a7r3_frame_mask_set_style },
    { "rear_lcd60", 0, 1, r_one, a7r3_rear_lcd60_get_enabled, cfg_rear_lcd60_set },
    { "pb_wave", 0, A7R3_PB_WAVE_MODE_COUNT - 1, r_one, a7r3_pb_wave_get_mode, a7r3_pb_wave_set_mode },
    { "lv_wave", 0, A7R3_LV_WAVE_MODE_COUNT - 1, r_one, a7r3_lv_wave_get_mode, a7r3_lv_wave_set_mode },
    { "frame_mask.ratio", 0, 3, r_fm, a7r3_frame_mask_get_ratio, a7r3_frame_mask_set_ratio },
    { "bulb14", 0, 1, r_bulb, a7r3_bulb14_get_enabled, a7r3_bulb14_set_enabled },
    { "staple", 0, 1, r_staple, a7r3_staple_track_get_enabled, a7r3_staple_track_set_enabled },
    { "wifi5g", 0, 5, r_wifi, a7r3_wifi5g_get_mode, a7r3_wifi5g_set_mode },
};

#define CFG_N ((unsigned)(sizeof(g_tbl) / sizeof(g_tbl[0])))

static volatile int g_ready;
static volatile int g_req_save_now;
static int g_auto_save = 1;
static int g_last_save_rc;        /* 0 = never, 1 = ok, -1 = failed */
static unsigned g_last_save_ms;
static unsigned g_last_scan_ms, g_pending_ms;
static int g_pending;

static int str_eq_s(const char *a, const char *b)
{
    unsigned i = 0u;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

static int g_vals[CFG_N];
static int g_minv[CFG_N], g_maxv[CFG_N];
static struct sa_cfg_kv g_kvs[CFG_N];
static int g_tables_built;

static char g_saved[CFG_CAP];
static char g_cur[CFG_CAP];
static char g_readbuf[CFG_CAP];

static void build_tables(void)
{
    unsigned i;
    if (g_tables_built)
        return;
    for (i = 0u; i < CFG_N; i++) {
        g_kvs[i].key = g_tbl[i].key;
        g_minv[i] = g_tbl[i].min_v;
        g_maxv[i] = g_tbl[i].max_v;
        g_vals[i] = g_tbl[i].min_v;
    }
    g_tables_built = 1;
}

/* Refresh cached values from live module getters (ready modules only). */
static void sync_from_live(void)
{
    unsigned i;
    for (i = 0u; i < CFG_N; i++) {
        if (!g_tbl[i].ready || g_tbl[i].ready())
            g_vals[i] = g_tbl[i].get();
    }
}

/* ---------------------------------------------------------------- FS access */

static int acquire_sd(char drive, void **out_drv, int *out_mutex, uint8_t *out_fs)
{
    char root[4];
    void *drv = NULL;
    int rc, mid;
    const char *dn;
    const uint32_t *state_ptr;

    if (!g_get_drv || !g_get_mutex || !g_unlock_dev)
        return -1;
    root[0] = drive; root[1] = ':'; root[2] = '\\'; root[3] = '\0';
    rc = g_get_drv(root, &drv);
    if (rc != 0 || !drv)
        return -1;
    mid = g_get_mutex((const char *)((const uint8_t *)drv + 0x954));
    if (mid < 0)
        return -1;
    if (!a7r3_pm_readable((const uint8_t *)drv + 0x135c, 4u) ||
        !a7r3_pm_readable((const uint8_t *)drv + 0x954, 11u) ||
        !a7r3_pm_readable((const uint8_t *)drv + 0x920, 1u)) {
        g_unlock_dev(mid);
        return -1;
    }
    /* Skip unmounted/card-removed drives (same state mask as shutter_sfx). */
    state_ptr = *(const uint32_t *const *)((const uint8_t *)drv + 0x135c);
    if (!state_ptr || !a7r3_pm_readable(state_ptr, 4u) || ((*state_ptr) & 0x140u) != 0u) {
        g_unlock_dev(mid);
        return -1;
    }
    dn = (const char *)((const uint8_t *)drv + 0x954);
    /* Hard rule: ONLY removable SD media (/dev/mmc*).  Never "/dev/nflash" (body flash). */
    if (!a7r3_bytes_eq(dn, "/dev/mmc", 8u)) {
        g_unlock_dev(mid);
        return -1;
    }
    *out_fs = *((const uint8_t *)drv + 0x920);
    *out_drv = drv;
    *out_mutex = mid;
    return 0;
}

static void make_path(char *dst, char drive_letter, char pf_letter, const char *rel)
{
    char c = pf_letter ? pf_letter : drive_letter;
    unsigned k = 3u;
    dst[0] = c; dst[1] = ':'; dst[2] = '\\';
    while (*rel && k + 1u < 64u)
        dst[k++] = *rel++;
    dst[k] = '\0';
}

static int sd_read_file(char *buf, unsigned cap)
{
    unsigned drives, i;
    if (!g_mount_drives || !g_set_ctx)
        return -1;
    drives = g_mount_drives();
    for (i = 0u; i < 26u; i++) {
        void *drv; int mid; uint8_t fst; char path[64]; unsigned got = 0u;
        if ((drives & (1u << i)) == 0u)
            continue;
        if (acquire_sd((char)('A' + i), &drv, &mid, &fst) != 0)
            continue;
        if (fst != 0x10u && g_fopen && g_fread && g_fclose) {
            char pf = *((const char *)drv + 0x0a);
            if (pf < 'A' || pf > 'Z') pf = (char)('A' + i);
            make_path(path, (char)('A' + i), pf, CFG_REL_PATH);
            g_set_ctx(*(void *const *)((const uint8_t *)drv + 0x250));
            {
                void *fp = g_fopen(path, "r");
                if (fp) {
                    while (got + 1u < cap) {
                        uint32_t n = g_fread(buf + got, 1u, cap - 1u - got, fp);
                        if (!n) break;
                        got += n;
                    }
                    g_fclose(fp);
                }
            }
        } else if (fst == 0x10u && g_t_open && g_t_read && g_t_close) {
            make_path(path, (char)('A' + i), 0, CFG_REL_PATH);
            {
                void *fp = g_t_open(path, "rb");
                if (fp) {
                    while (got + 1u < cap) {
                        int n = g_t_read(fp, buf + got, (int)(cap - 1u - got));
                        if (n <= 0) break;
                        got += (unsigned)n;
                    }
                    g_t_close(fp);
                }
            }
        }
        g_unlock_dev(mid);
        if (got > 0u) {
            buf[got] = '\0';
            return (int)got;
        }
    }
    return -1;
}

static int sd_write_file(const char *buf, unsigned len)
{
    unsigned drives, i;
    if (!g_mount_drives || !g_set_ctx || len == 0u)
        return -1;
    drives = g_mount_drives();
    for (i = 0u; i < 26u; i++) {
        void *drv; int mid; uint8_t fst; char path[64], dpath[64];
        unsigned done = 0u;
        if ((drives & (1u << i)) == 0u)
            continue;
        if (acquire_sd((char)('A' + i), &drv, &mid, &fst) != 0)
            continue;
        if (fst != 0x10u && g_fopen && g_fwrite && g_fclose) {
            char pf = *((const char *)drv + 0x0a);
            if (pf < 'A' || pf > 'Z') pf = (char)('A' + i);
            make_path(dpath, (char)('A' + i), pf, CFG_DIR_NAME);
            make_path(path, (char)('A' + i), pf, CFG_REL_PATH);
            g_set_ctx(*(void *const *)((const uint8_t *)drv + 0x250));
            if (g_mkdir)
                (void)g_mkdir(dpath);
            {
                void *fp = g_fopen(path, "w");
                if (fp) {
                    while (done < len) {
                        uint32_t n = g_fwrite(buf + done, 1u, len - done, fp);
                        if (!n) break;
                        done += n;
                    }
                    if (g_fsync)
                        (void)g_fsync(fp);
                    g_fclose(fp);
                }
            }
        } else if (fst == 0x10u && g_t_open && g_t_write && g_t_close) {
            make_path(dpath, (char)('A' + i), 0, CFG_DIR_NAME);
            make_path(path, (char)('A' + i), 0, CFG_REL_PATH);
            if (g_t_mkdir)
                (void)g_t_mkdir(dpath, 0);
            {
                void *fp = g_t_open(path, "w+");
                if (fp) {
                    while (done < len) {
                        int n = g_t_write(fp, buf + done, (int)(len - done));
                        if (n <= 0) break;
                        done += (unsigned)n;
                    }
                    g_t_close(fp);
                }
            }
        }
        g_unlock_dev(mid);
        if (done == len)
            return (int)done;
    }
    return -1;
}

static int save_now_blocking(void)
{
    unsigned n;
    int rc;
    sync_from_live();
    n = sa_cfg_format(g_kvs, CFG_N, g_vals, g_cur, CFG_CAP);
    if (!n) {
        g_last_save_rc = -1;
        return -1;
    }
    rc = sd_write_file(g_cur, n);
    g_last_save_rc = (rc > 0) ? 1 : -1;
    g_last_save_ms = a7r3_now_ms();
    if (rc > 0) {
        unsigned k = 0u;
        while (g_cur[k] && k + 1u < CFG_CAP) {
            g_saved[k] = g_cur[k];
            k++;
        }
        g_saved[k] = '\0';
        g_pending = 0;
    }
    a7r3_log_hex("SDK_CFG_SAVE=", (unsigned long)(rc > 0 ? 1u : 0u));
    return (rc > 0) ? 0 : -1;
}

int a7r3_config_install(void)
{
    unsigned long base, mc_base;
    int n, vals[CFG_N];
    unsigned i;

    build_tables();
    if (g_ready)
        return 0;

    base = a7r3_mod_base("/libInfraFsys.so");
    if (!base) {
        a7r3_log_str("SDK_CFG_NO_FSYS\n");
        return -1;
    }
    g_get_drv = (fsys_drv_fn)(uintptr_t)(base + FSYS_GET_DRV_FROM_PATH);
    g_get_mutex = (fsys_mutex_fn)(uintptr_t)(base + FSYS_GET_DEV_MUTEX_ID);
    g_unlock_dev = (fsys_unlock_fn)(uintptr_t)(base + FSYS_UNLOCK_DEVICE);
    g_mount_drives = (fsys_mounts_fn)(uintptr_t)(base + FSYS_GET_MOUNT_DRIVES);
    g_set_ctx = (fsys_ctx_fn)(uintptr_t)(base + FSYS_SET_CONTEXT);
    g_fopen = (pf2_open_fn)(uintptr_t)(base + FSYS_PF2_FOPEN);
    g_fread = (pf2_read_fn)(uintptr_t)(base + FSYS_PF2_FREAD);
    g_fwrite = (pf2_write_fn)(uintptr_t)(base + FSYS_PF2_FWRITE);
    g_fclose = (pf2_close_fn)(uintptr_t)(base + FSYS_PF2_FCLOSE);
    g_fsync = (pf2_fsync_fn)(uintptr_t)(base + FSYS_PF2_FSYNC);
    g_mkdir = (pf2_mkdir_fn)(uintptr_t)(base + FSYS_PF2_MKDIR);

    /* Optional TNTFS (non-FAT card format) direct helpers. */
    mc_base = a7r3_mod_base("/libInfraMediaCommon.so");
    if (mc_base) {
        g_t_open = (tnt_open_fn)(uintptr_t)(mc_base + MC_TNTFS_FOPEN);
        g_t_close = (tnt_close_fn)(uintptr_t)(mc_base + MC_TNTFS_FCLOSE);
        g_t_read = (tnt_read_fn)(uintptr_t)(mc_base + MC_TNTFS_FREAD);
        g_t_write = (tnt_write_fn)(uintptr_t)(mc_base + MC_TNTFS_FWRITE);
        g_t_mkdir = (tnt_mkdir_fn)(uintptr_t)(mc_base + MC_TNTFS_MKDIR);
    }

    g_auto_save = 1;
    g_ready = 1;
    a7r3_dsb();

    sync_from_live();
    n = sd_read_file(g_readbuf, CFG_CAP);
    if (n > 0) {
        int applied = sa_cfg_parse(g_readbuf, n, g_kvs, CFG_N, vals, g_minv, g_maxv, 1);
        if (applied >= 0) {
            /* Apply in table order (ev.hold_key is after lut.shortcut). */
            for (i = 0u; i < CFG_N; i++) {
                g_vals[i] = vals[i];
                if (!g_tbl[i].ready || g_tbl[i].ready())
                    g_tbl[i].set(vals[i]);
            }
            /* Post-load safety: EV hold wins over LUT shortcut collision. */
            if (a7r3_ev_dial_is_ready()) {
                int eh = a7r3_ev_dial_get_hold_key();
                int lk = a7r3_lut_view_is_ready() ? a7r3_lut_view_get_shortcut() : 0;
                if (eh >= 1 && eh <= 6 && lk == eh) {
                    a7r3_lut_view_set_shortcut(0);
                    a7r3_log_hex("SDK_CFG_CONFLICT_FIX=", (unsigned long)eh);
                }
                /* P1-1 dcal sidebar shares the same physical key pool: EV hold
                 * keeps priority on load, the dcal shortcut is cleared. */
                if (eh >= 1 && eh <= 6 && a7r3_display_cal_is_ready() &&
                    a7r3_display_cal_get_shortcut() == eh) {
                    a7r3_display_cal_set_shortcut(0);
                    a7r3_log_hex("SDK_CFG_DCAL_CONFLICT_FIX=", (unsigned long)eh);
                }
                /* Only the shared physical keys Fn..C4 (1..6) collide.  EV hold
                 * AEL(7)/REC(8) are different keys from radial centre-long(7),
                 * so the numeric equality must not clear a valid radial mode. */
                if (eh >= 1 && eh <= 6 && a7r3_radial_menu_is_ready() &&
                    a7r3_radial_menu_get_shortcut() == eh) {
                    a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF);
                    a7r3_log_hex("SDK_CFG_RADIAL_CONFLICT_FIX=", (unsigned long)eh);
                }
                if (eh >= 1 && eh <= 6 && cfg_fbview_ready() &&
                    a7r3_focus_bracket_view_get_shortcut() == eh) {
                    a7r3_focus_bracket_view_set_shortcut(A7R3_FBVIEW_SHORTCUT_OFF);
                    a7r3_log_hex("SDK_CFG_FBVIEW_CONFLICT_FIX=", (unsigned long)eh);
                }
            }
            a7r3_log_hex("SDK_CFG_LOAD=", (unsigned long)applied);
        } else {
            /* Truncated / missing end=1 marker -> ignore whole file safely. */
            a7r3_log_str("SDK_CFG_TRUNC_IGNORED=1\n");
        }
    } else {
        a7r3_log_hex("SDK_CFG_LOAD=", 0UL);
    }

    sync_from_live();
    (void)sa_cfg_format(g_kvs, CFG_N, g_vals, g_saved, CFG_CAP);
    g_pending = 0;
    return 0;
}

void a7r3_config_tick(void)
{
    unsigned now;
    int n;

    if (!g_ready)
        return;

    /* Never compete with active shooting / card writes or open sidebars. */
    if (a7r3_shoot_assist_is_busy() || a7r3_lut_view_is_open() ||
        a7r3_focus_bracket_is_running() || a7r3_focus_bracket_view_is_open())
        return;

    if (g_req_save_now) {
        g_req_save_now = 0;
        a7r3_dsb();
        (void)save_now_blocking();
        return;
    }

    now = a7r3_now_ms();
    if ((unsigned)(now - g_last_scan_ms) < 250u)
        return;
    g_last_scan_ms = now;

    if (!g_auto_save) {
        g_pending = 0;
        return;
    }

    sync_from_live();
    n = (int)sa_cfg_format(g_kvs, CFG_N, g_vals, g_cur, CFG_CAP);
    if (!n || str_eq_s(g_cur, g_saved)) {
        g_pending = 0;
        return;
    }
    if (!g_pending) {
        g_pending = 1;
        g_pending_ms = now;
        return;
    }
    if ((unsigned)(now - g_pending_ms) < 1500u)
        return;
    (void)save_now_blocking();
}

void a7r3_config_remove(void)
{
    if (!g_ready)
        return;
    /* One last flush on clean unload if auto-save left unflushed changes. */
    if (g_auto_save) {
        sync_from_live();
        if (sa_cfg_format(g_kvs, CFG_N, g_vals, g_cur, CFG_CAP) > 0u &&
            !str_eq_s(g_cur, g_saved))
            (void)save_now_blocking();
    }
    g_ready = 0;
    g_req_save_now = 0;
    a7r3_dsb();
}

int a7r3_config_get_auto_save(void)
{
    return g_auto_save ? 1 : 0;
}

void a7r3_config_set_auto_save(int on)
{
    g_auto_save = on ? 1 : 0;
    if (!g_auto_save) {
        g_pending = 0;
    } else {
        /* Re-scan soon so switching auto-save back on persists current values. */
        g_last_scan_ms = 0u;
        g_pending = 0;
    }
    a7r3_dsb();
}

void a7r3_config_request_save_now(void)
{
    if (!g_ready)
        return;
    g_req_save_now = 1;
    a7r3_dsb();
}

void a7r3_config_mark_dirty(void)
{
    /* Autosave is poll-based; bring the next live scan forward. */
    g_last_scan_ms = 0u;
    g_pending = 0;
    a7r3_dsb();
}

void a7r3_config_guide(char *dst, unsigned cap)
{
    unsigned pos = 0u;
    const char *s;
    if (!dst || !cap)
        return;
    dst[0] = '\0';
    s = "自动保存";
    while (*s && pos + 1u < cap)
        dst[pos++] = *s++;
    s = g_auto_save ? "已开启" : "已关闭";
    while (*s && pos + 1u < cap)
        dst[pos++] = *s++;
    if (g_last_save_rc == 1)
        s = "；上次写入 SD 卡成功";
    else if (g_last_save_rc == -1)
        s = "；上次写入失败（检查 SD 卡）";
    else
        s = "；尚未写入 CONFIG.CFG";
    while (*s && pos + 1u < cap)
        dst[pos++] = *s++;
    dst[pos] = '\0';
}
