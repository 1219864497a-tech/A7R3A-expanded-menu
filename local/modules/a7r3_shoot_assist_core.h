#ifndef A7R3_SHOOT_ASSIST_CORE_H
#define A7R3_SHOOT_ASSIST_CORE_H

/*
 * Pure state-machine core for A7R3A shoot-assist features:
 *   1. Closed-loop focus bracketing (focus stacking driver, returns to center)
 *   2. Focus memory A / B (closed-loop recall via focus-distance readback)
 *   3. Timed BULB (single / HDR 3-frame T/4->T->4T / star-trail interval loop)
 *
 * This file has NO camera syscalls, NO dlopen/dlsym, NO floating point and NO
 * libc dependency beyond <stdint.h> / <stddef.h>.  All hardware interaction
 * goes through struct sa_ops, so the exact production state machine can be
 * simulated and unit-tested on a host PC.
 *
 * Threading model:
 *   - UI thread (menu hooks) only calls the sa_core_*_menu_* request entry
 *     points; they never block, sleep or drive a lens motor (focus-memory
 *     SAVE is a pure readback + RAM slot write and is done inline).
 *   - Worker thread (port_worker, ~20 ms cadence) calls sa_core_tick().
 */

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Stock Property-Manager process IDs accessed via CmnViewProcessDataMgr vtable. */
#define SA_PM_FOCUS_MODE     17
#define SA_PM_MF_ASSIST      240
#define SA_PM_VALUE_MF       6      /* AF-S=0, AF-A=1, AF-C=2, DMF=4, MF=6 */

/* BLE shutter codes sent to OSAL queue 0x007a0020 (camera-verified repeatable). */
#define SA_KEY_BLE_S1        0x1c000004u
#define SA_KEY_BLE_S2        0x1c000005u

/* Menu values for DOF bracketing ("景深合成"): 0 = off/abort, 1..7 start presets. */
#define SA_DOF_OPT_COUNT     8
/* Step-size options: 0=fine(arg1=2), 1=standard(arg1=3), 2=large(arg1=5). */
#define SA_STEP_OPT_COUNT    3

/* Timed BULB seconds selector: 0=off, 1..12 presets, 13 = custom table entry. */
#define TB_PRESET_COUNT      12
#define SA_TB_OPT_OFF        0
#define SA_TB_OPT_CUSTOM     (TB_PRESET_COUNT + 1)   /* 13 */
#define SA_TB_OPT_COUNT      (SA_TB_OPT_CUSTOM + 1)  /* 14 */
#define TB_CUSTOM_COUNT      33
#define TB_CUSTOM_MIN        1u
#define TB_CUSTOM_MAX        600u

/* Timed BULB modes: 0=single shot, 1=HDR 3 frames (T/4,T,4T), 2=star-trail loop. */
#define TB_MODE_SINGLE       0
#define TB_MODE_HDR3         1
#define TB_MODE_STARTRAIL    2
#define TB_MODE_COUNT        3

/* SA2 (A/B/C) persistent parameter option counts. */
#define SA_DOF_ORDER_COUNT        3   /* 0=双向(默认), 1=线性近→远, 2=线性远→近 */
#define SA_BRK_MODE_COUNT         2   /* 0=曝光包围EV, 1=胶片LUT包围 */
#define SA_BRK_STEP_OPT_COUNT     3   /* EV 步长刻度 1/2/3 格 */
#define SA_BRK_EV_NUM_OPT_COUNT   3   /* EV 包围 3/5/7 张 */
#define SA_BRK_LUT_NUM_OPT_COUNT  4   /* LUT 包围 2/3/4/6 张 */
#define SA_IVL_COUNT_OPT_COUNT    7   /* 延时张数档位 */
#define SA_IVL_SEC_OPT_COUNT      11  /* 0=相机当前快门, 1..10=BULB 秒数 */
#define SA_IVL_GAP_OPT_COUNT      7   /* 张间间隔档位（秒） */

/* Business-level identifiers used by menu glue. */
enum sa_menu_item {
    SA_ITEM_DOF_OPT = 0,      /* style 0 option list (0..7), one-shot (reads 0) */
    SA_ITEM_STEP_OPT,         /* style 0 option list (0..2), persistent */
    SA_ITEM_TB_SEC_OPT,       /* style 0 option list (0..13), reads 0 when idle */
    SA_ITEM_TB_CUSTOM_IDX,    /* style 0 option list (0..32), persistent */
    SA_ITEM_TB_MODE,          /* style 0 option list (0..2), persistent */
    /* SA2 additions (all style-0 option lists; START items are one-shot) */
    SA_ITEM_DOF_ORDER,        /* 0..2 persistent */
    SA_ITEM_PROGRESS_OSD,     /* 0..1 persistent (0=关, 1=开) */
    SA_ITEM_BRK_MODE,         /* 0..1 persistent */
    SA_ITEM_BRK_EV_STEP,      /* 0..2 persistent (native EV ticks per step) */
    SA_ITEM_BRK_EV_NUM,       /* 0..2 persistent (3/5/7 frames) */
    SA_ITEM_BRK_LUT_NUM,      /* 0..3 persistent (2/3/4/6 frames) */
    SA_ITEM_BRK_START,        /* one-shot: set 1 to start, set 0 to abort */
    SA_ITEM_IVL_COUNT_OPT,    /* 0..6 persistent */
    SA_ITEM_IVL_SEC_OPT,      /* 0..10 persistent (0 = camera shutter) */
    SA_ITEM_IVL_GAP_OPT,      /* 0..6 persistent */
    SA_ITEM_IVL_MF_LOCK,      /* 0..1 persistent */
    SA_ITEM_IVL_START,        /* one-shot: set 1 to start, set 0 to abort */
    SA_ITEM_COUNT
};

enum sa_menu_exec_action {
    SA_EXEC_FMEM_SAVE_A = 1,
    SA_EXEC_FMEM_GO_A,
    SA_EXEC_FMEM_SAVE_B,
    SA_EXEC_FMEM_GO_B,
    SA_EXEC_STOP_ALL
};

/* Result / finish codes (also used by host tests and telemetry). */
enum sa_result_code {
    SA_RES_NONE = 0,
    SA_RES_OK = 1,
    SA_RES_ABORT_USER = 2,
    SA_RES_ABORT_MENU = 3,
    SA_RES_NOT_READY = 4,
    SA_RES_BUSY = 5,
    SA_RES_BAD_MODE = 6,
    SA_RES_NO_LENS_DIST = 7,
    SA_RES_NO_SAVED_SLOT = 8,
    SA_RES_TIMEOUT = 9,
    SA_RES_RELEASE_TIMEOUT = 10,
    SA_RES_TB_NOT_BULB = 11,
    SA_RES_OTHER_OVERLAY = 12,
    SA_RES_DRIVE_ERR = 13,
    SA_RES_EXIT_MENU_FAIL = 14
};

struct sa_ops {
    void *ctx;
    /* Property-Manager model access (stock get/set). pm_get returns 1 if valid. */
    int  (*pm_get)(void *ctx, int proc, int *out);
    void (*pm_set)(void *ctx, int proc, int val);
    /* Lens distance readback; < 0 means unsupported / unavailable. */
    int  (*focus_dist)(void *ctx);
    /* Water-housing focus drive: arg1 in 1..5 (step tier), dir: 0=near, 1=far. */
    int  (*focus_swh)(void *ctx, int arg1, int dir);
    /* Capture status: 0 = idle, non-zero = exposing / busy / processing. */
    int  (*capture_status)(void *ctx);
    /* Exposure mode: 4 = M mode, < 0 = unknown. */
    int  (*exposure_mode)(void *ctx);
    /* Optional fallback to force-close a stuck shutter (may be NULL). */
    void (*stop_capture)(void *ctx, int mode);
    /* Inject BLE key state; 0 on success. */
    int  (*send_key)(void *ctx, uint32_t code, uint32_t state);
    /* 1 while Sony's native settings menu is open. */
    int  (*menu_is_open)(void *ctx);
    /* Non-blocking native menu-exit state machine (from menu_touch). */
    void (*menu_exit_begin)(void *ctx);
    int  (*menu_exit_step)(void *ctx, uint32_t now_ms);
    /* 1 if another overlay owns the screen (LUT sidebar / display-cal view). */
    int  (*other_overlay_busy)(void *ctx);
    /* Diagnostics log (tag, a, b, c); may be NULL. */
    void (*log_event)(void *ctx, const char *tag, uint32_t a, uint32_t b, uint32_t c);
    /* SA2 optional exposure-bias (native ticks) and LUT hooks (may be NULL). */
    int  (*ev_get)(void *ctx);
    int  (*ev_set)(void *ctx, int val);
    int  (*ev_step_type)(void *ctx);
    int  (*lut_count)(void *ctx);
    int  (*lut_get)(void *ctx);
    int  (*lut_set)(void *ctx, int idx);
};

enum sa_job_kind {
    SA_JOB_NONE = 0,
    SA_JOB_DOF,
    SA_JOB_FMEM,     /* tracked via fmem_on as well; job stays NONE during FMEM */
    SA_JOB_TB,
    SA_JOB_BRK,
    SA_JOB_IVL
};

struct sa_core {
    struct sa_ops ops;
    int ready_basic;          /* pm + shutter + key injection available */
    int ready_lens;           /* focus_dist + focus_swh also available */
    int removed;              /* set by sa_core_remove(): rejects new jobs */

    /* Saved user settings (RAM only). */
    unsigned step_opt;        /* 0..2 */
    unsigned tb_custom_idx;   /* 0..32 */
    unsigned tb_mode;         /* 0..2 */

    /* Focus memory slots (distance scale values; -1 = unset). */
    int fmem_dist[2];

    /* Persisted menu values. */
    int tb_sec_opt;           /* last selected TB seconds option (not off) */

    /* Worker-consumed UI requests (written by UI thread, read by worker). */
    volatile int req_dof_opt;         /* 0 = none, else 1..SA_DOF_OPT_COUNT-1 */
    volatile int req_dof_cancel;      /* 1 = abort DOF */
    volatile int req_fmem_go;         /* 0 = none, 1 = slot A, 2 = slot B */
    volatile int req_fmem_abort;      /* 1 = abort FMEM recall */
    volatile int req_tb_opt;          /* -1 = none, 0 = off/abort, >0 = seconds opt */
    volatile int req_tb_abort;        /* 1 = abort timed bulb */

    /* Active job state. */
    int job;                  /* enum sa_job_kind (NONE or DOF or TB) */
    uint32_t job_t0;          /* job start ms */
    uint32_t last_now_ms;     /* last worker tick timestamp */
    char msg[112];            /* human-readable status / last result (UTF-8) */
    int last_result_code;     /* enum sa_result_code */

    /* Generic MF / MF-assist save & restore (DOF). */
    int pm_saved;
    int pm_mf0;
    int pm_ma0;
    /* FMEM dedicated PM save slot. */
    int fmem_saved;
    int fmem_mf0;
    int fmem_ma0;
    /* TB MF lock for frames 2/3 (and star-trail). */
    int tb_mf_saved;
    int tb_mf0;

    /* Menu-exit tracking. */
    int exit_sm_active;

    /* DOF state (mirrors the camera-verified 100 ms phase machine). */
    unsigned ds_phase, ds_t, ds_last_tick_ms;
    unsigned ds_rem, ds_total, ds_leg, ds_k, ds_kk;
    unsigned ds_rep, ds_shoot, ds_ret_n, ds_ret_max;
    unsigned ds_moved, ds_same, ds_stuck, ds_wmiss, ds_near_wall;
    unsigned ds_far_only, ds_step_arg1, ds_ds_reps;
    unsigned ds_saved, ds_seen_idle, ds_capture_seen;
    int ds_dir, ds_center, ds_d0, ds_dprev;

    /* FMEM state. */
    unsigned fmem_on, fmem_t, fmem_n, fmem_stuck, fmem_slot;
    int fmem_target, fmem_d0, fmem_dprev;

    /* Timed BULB state. */
    unsigned tb_state;            /* internal sub-state (TB_ST_*) */
    unsigned tb_base_sec;         /* base exposure seconds T */
    unsigned tb_cur_sec;          /* current frame exposure seconds */
    unsigned tb_step;             /* HDR frame index 0,1,2 */
    uint32_t tb_phase_ms0;        /* ms timestamp for trigger/release sequencing */
    uint32_t tb_start_ms;         /* current exposure start ms */
    uint32_t tb_last_cs_check_ms; /* last captureStatus poll ms during exposure */
    uint32_t tb_stop_sent_ms;     /* when fallback stopCapture() was issued */
    unsigned tb_idle_checks;      /* consecutive idle observations */
    unsigned tb_rel_retry_done;   /* fallback stopCapture already sent */
    unsigned tb_busy_seen;        /* captureStatus went non-zero this frame */
    unsigned tb_gap_ms;           /* inter-frame gap ms */

    /* SA2 persisted settings. */
    unsigned progress_osd;        /* 1 = show corner progress overlay while running */
    unsigned dof_order;           /* 0 = two-way/far-only presets, 1 = linear near->far, 2 = linear far->near */
    unsigned brk_mode;            /* 0 = EV bracket, 1 = LUT bracket */
    unsigned brk_ev_step;         /* 0..2 -> 1/2/3 native EV ticks per step */
    unsigned brk_ev_num;          /* 0..2 -> 3/5/7 frames */
    unsigned brk_lut_num;         /* 0..3 -> 2/3/4/6 frames */
    unsigned ivl_count_opt;       /* 0..6 */
    unsigned ivl_sec_opt;         /* 0..10 (0 = current camera shutter) */
    unsigned ivl_gap_opt;         /* 0..6 */
    unsigned ivl_mf_lock;         /* 0/1 */

    /* SA2 worker requests. */
    volatile int req_brk_start;
    volatile int req_brk_abort;
    volatile int req_ivl_start;
    volatile int req_ivl_abort;

    /* DOF extra state for linear order modes. */
    unsigned ds_mode;             /* 0 = legacy, 1 = lin near->far, 2 = lin far->near */
    unsigned ds_shots_done;       /* actual completed frames this DOF run */

    /* Bracketing (EV / LUT) sub-machine. */
    int brk_saved;                /* 1 = saved EV or LUT must be restored on finish */
    int brk_ev0;                  /* saved exposure bias in native ticks */
    int brk_lut0;                 /* saved visible LUT index */
    unsigned brk_state, brk_total, brk_idx, brk_done;
    unsigned brk_busy_seen, brk_rel_retry_done;
    unsigned brk_gap_ms, brk_settle_ms;
    uint32_t brk_phase_ms0, brk_start_ms, brk_stop_sent_ms;

    /* Interval timer (timelapse) sub-machine. */
    unsigned ivl_state, ivl_total, ivl_done, ivl_cur_sec;
    unsigned ivl_idle_checks, ivl_busy_seen, ivl_rel_retry_done;
    uint32_t ivl_phase_ms0, ivl_start_ms, ivl_last_cs_check_ms, ivl_stop_sent_ms;
    uint32_t ivl_gap_ms;
};

/* Lifecycle. */
void sa_core_init(struct sa_core *c, const struct sa_ops *ops,
                  int ready_basic, int ready_lens);
void sa_core_tick(struct sa_core *c, uint32_t now_ms);
/* Emergency cleanup on module unload: release keys, restore camera params. */
void sa_core_remove(struct sa_core *c);

/* UI entry points (safe from menu hook thread; non-blocking). */
void sa_core_menu_set(struct sa_core *c, int item, int val);
int  sa_core_menu_get(const struct sa_core *c, int item);
void sa_core_menu_exec(struct sa_core *c, int action);
int  sa_core_item_grayout(const struct sa_core *c, int item);

/* Status / labels. */
const char *sa_core_status_msg(const struct sa_core *c);
void sa_core_dof_status_line(const struct sa_core *c, char *dst, unsigned cap);
void sa_core_fmem_guide(const struct sa_core *c, int slot, char *dst, unsigned cap);
void sa_core_tb_status_line(const struct sa_core *c, char *dst, unsigned cap);
void sa_core_brk_status_line(const struct sa_core *c, char *dst, unsigned cap);
void sa_core_ivl_status_line(const struct sa_core *c, char *dst, unsigned cap);
/* Returns 1 when a running job has active progress OSD data (and progress_osd is on).
 * *kind: 1=DOF, 2=TB, 3=BRK, 4=IVL; *total==0 for DOF means still waiting for center frame. */
int sa_core_progress_info(const struct sa_core *c, unsigned *done, unsigned *total, unsigned *kind);

/* Pure helpers (host-unit-tested). */
unsigned sa_tb_preset_seconds(unsigned opt);
unsigned sa_tb_custom_seconds(unsigned idx);
unsigned sa_tb_resolve_seconds(const struct sa_core *c, unsigned opt);
unsigned sa_tb_frame_seconds(unsigned base_sec, unsigned step);
unsigned sa_brk_ev_count(unsigned opt);
unsigned sa_brk_lut_count(unsigned opt);
int sa_brk_ev_step_ticks(unsigned step_opt, int step_type);
int sa_brk_ev_target(int ev0, unsigned shot_idx, unsigned count, int step_ticks, int lim);
unsigned sa_ivl_count(unsigned opt);
unsigned sa_ivl_sec_value(unsigned opt);
unsigned sa_ivl_gap_ms(unsigned opt);

#ifdef __cplusplus
}
#endif
#endif /* A7R3_SHOOT_ASSIST_CORE_H */
