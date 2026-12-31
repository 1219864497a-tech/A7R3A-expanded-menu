#include "a7r3_focus_bracket.h"
#include "a7r3_double_exp.h"
#include "a7r3_sys.h"
#include "a7r3_fb.h"
#include "a7r3_input.h"
#include "a7r3_shutter_sfx.h"
#include "a7r3_menu_touch.h"
#include "a7r3_focus_bracket_view.h"
#include "a7r3_native_tab7.h"
#include "a7r3_shoot_assist.h"
#include <stdint.h>

/* A7R3A fw1.00 offsets (R3 v3.10 source adapted 2026-12-24).
 * viewUnified2: R3 +0x120; libmpr: R3 -0xF498; libObj GOT: R3 +0x118;
 * PLT0: A7R3A 0xFC450.  Evidence: docs/FOCUS-BRACKET-R3A-RE-2026-12-24.md
 * and tools/verify_focus_bracket_r3a_offsets.py (historical commit 5eaae44).
 * R3's VU2_STEP_FOCUS_NEAR/FAR are unused by this code and are not A7R3A
 * exports, so they are intentionally omitted rather than guessed. */
#define VU2_WPH_FOCUS_DRIVE   0x002e8f0dUL /* CmnViewModelWrpCameraWPHFocusDrive::setFocusWaterHousing */
#define VU2_GET_FOCUS_MODE    0x003d1acdUL /* CmnViewModelWrpCameraFocus::getFocusMode */
#define VU2_SET_FOCUS_MODE    0x003d1a2dUL /* CmnViewModelWrpCameraFocus::setFocusMode */
#define VU2_GET_FOCUS_DIST    0x003d1d45UL /* CmnViewModelWrpCameraFocus::getFocusDistance */
#define VU2_START_STILL_CAP   0x003ce511UL /* CmnViewModelWrpStlRecCapture::startStillCapture */
#define VU2_SIRCS_CAPTURE     0x003ce55fUL /* CmnViewModelWrpStlRecCapture::sircsCapture */
#define VU2_STOP_STILL_CAP    0x003ce699UL /* CmnViewModelWrpStlRecCapture::stopCapture */
#define VU2_CAPTURE_STATUS    0x003ce801UL /* CmnViewModelWrpStlRecCapture::captureStatus */
#define VU2_START_CAP_UMREM   0x003ce851UL /* CmnViewModelWrpStlRecCapture::StartStillCaptureFromUMRem */

/* A7R3A libObj.so GOT & libmpr.so Thumb-2 offsets for photo grouping */
#define LIBOBJ_PLT0_OFF             0x000fc450UL
#define LIBOBJ_MPR_PREREG_DCF_GOT   0x0121b6c0UL
#define LIBOBJ_MPR_END_GROUP_GOT    0x0121bdb4UL
#define LIBOBJ_MPR_WRITE_STILL_GOT  0x0121c2f4UL
#define LIBOBJ_MPR_ENC_STILL_GOT    0x0121a7f8UL
#define LIBOBJ_MPR_MAKE_WSI_GOT     0x0121c4d0UL
#define LIBMPR_PREREG_DCF_REAL      0x00872bc1UL /* Thumb: MprIf::PreRegisterDcfContentSync(..., CategoryType, ulong, bool*) */
#define LIBMPR_END_GROUP_REAL       0x0086d609UL /* Thumb: MprIf::EndContentGrouping(MprIf::EndContentGroupingParam*) */
#define LIBMPR_WRITE_STILL_REAL     0x0086d56bUL /* Thumb: MprIf::WriteStill(WriteStillParam*, StillInfo*, ulong) */
#define LIBMPR_ENC_STILL_REAL       0x0086d4edUL /* Thumb: MprIf::EncodeStill(EncodeStillParam*) */
#define LIBMPR_MAKE_WSI_REAL        0x0086d645UL /* Thumb: MprIf::MakeWriteStillImage(WriteStillImageParam*, StillInfo*) */
#define MPR_CAT_CONTINUATION        1u
#define MPR_WS_PARAM_STRIDE         0x40u
#define FB_GRP_MAX_SLOTS            4u

#define FOCUS_MODE_MF         1

/* V2's around-focus direction calls the LEXP kernel S2 block to stop the
 * physical full-press from taking a centre photo.  A7R3A FL4 ABI3 has no LEXP
 * KCMD; A7R3_FB_DIR_COUNT=2 makes that branch unreachable.  Weak no-op keeps
 * the V2 source shape while the around option stays unexposed. */
extern void a7r3_long_exp_set_s2_on_block(int on);

extern int pthread_create(unsigned long *tid, const void *attr,
                          void *(*fn)(void *), void *arg)
    __attribute__((weak));

typedef void (*fb_step_fn)(void);
typedef void (*fb_wph_focus_fn)(int spd, int dir);
typedef int  (*fb_get_int_fn)(void);
typedef void (*fb_set_int_fn)(int);

struct mpr_end_group_param {
    unsigned long mmgr_id;
    uint32_t cat_type;
    uint32_t group_id;
};

struct fb_grp_slot {
    void *mpr_if;
    unsigned long mmgr_id;
};

typedef unsigned long (*mpr_prereg_dcf_fn)(
    void *mpr_if, unsigned long mmgr_id,
    uint32_t ltm_w0, uint32_t ltm_w1, uint32_t ltm_w2,
    uint32_t dcf_obj_info, uint32_t dir_no, uint32_t file_no,
    uint32_t group_type, uint32_t group_id, uint8_t *out_bool);

typedef unsigned long (*mpr_end_group_fn)(
    void *mpr_if, struct mpr_end_group_param *param);

typedef unsigned long (*mpr_write_still_fn)(
    void *mpr_if, void *params, void *still_info, unsigned long count);

typedef unsigned long (*mpr_enc_still_fn)(void *mpr_if, void *param);
typedef unsigned long (*mpr_make_wsi_fn)(void *mpr_if, void *param, void *still_info);

static const unsigned g_shots_table[A7R3_FB_SHOTS_COUNT] = {
    5u, 7u, 9u, 11u, 13u, 15u, 17u, 19u, 21u
};

static const int g_wph_spd_table[A7R3_FB_STEP_COUNT] = {
    2, 3, 4, 4, 5, 5, 6, 6, 6, 6
};

static const unsigned g_wph_pulse_table[A7R3_FB_STEP_COUNT] = {
    1u, 1u, 1u, 2u, 1u, 2u, 1u, 2u, 3u, 4u
};

static const unsigned g_wph_gap_table[A7R3_FB_STEP_COUNT] = {
    180u, 180u, 180u, 180u, 240u, 240u, 320u, 320u, 320u, 320u
};

static int g_fb_installed;
static volatile int g_fb_ready;
static volatile int g_fb_running;
static volatile int g_fb_cancel;
static volatile int g_fb_stop;
static volatile int g_fb_thread_running;
static volatile unsigned g_fb_start_seq;
static volatile unsigned g_fb_wake_seq;

/* Configurable parameters */
static volatile int g_cfg_shots_idx = 2;   /* 9 shots (V2 table: 5,7,9,...) */
static volatile int g_cfg_step_idx = 1;    /* 2 steps/shot */
static volatile int g_cfg_dir = 0;         /* 0 = Near->Far, 1 = Far->Near (around unexposed on ABI3) */
static volatile int g_cfg_auto_return = 1; /* ON */
/* A7R3A: keep MPR grouping OFF by default until the WriteStillParam/grouping
 * structure offsets are proven on this firmware.  User can opt in from menu. */
static volatile int g_cfg_group_photos = 0;/* ON: merge into native burst group */
static volatile int g_cfg_hud_sticky = 1;  /* ON: persistent compact N/M counter (fb.hud) */
static volatile int g_fb_done_count;       /* shots finished in the current sequence */
static volatile int g_fb_total_count;      /* target shots of the current/last sequence */

static int fb_hud_active(void)
{
    return g_cfg_hud_sticky && a7r3_focus_bracket_view_is_ready();
}

/* Resolved viewUnified2.so entry points */
static fb_wph_focus_fn g_wph_focus_drive;
static fb_get_int_fn   g_get_focus_mode;
static fb_set_int_fn   g_set_focus_mode;
static fb_get_int_fn   g_get_focus_dist;
static fb_get_int_fn   g_cap_status;
static fb_step_fn      g_start_cap_umrem;
static fb_set_int_fn   g_stop_cap;

/* Native camera setting "Auto Review" (自动检视): proc_id 0x44, value 3 = Off.
 * Temporarily force it off for the bracket sequence, then restore the original value. */
#define A7R3_NATIVE_PROC_AUTO_REVIEW 0x44
#define A7R3_AUTO_REVIEW_OFF         3

static int g_auto_review_saved = -1;
static int g_auto_review_changed;

static void fb_disable_auto_review(void)
{
    int cur = -1;

    if (g_auto_review_saved >= 0)
        return;
    if (!a7r3_native_tab7_get_native_value(A7R3_NATIVE_PROC_AUTO_REVIEW, &cur)) {
        a7r3_log_str("SDK_FB_REVIEW_GET_FAIL\n");
        return;
    }
    g_auto_review_saved = cur;
    if (cur != A7R3_AUTO_REVIEW_OFF &&
        a7r3_native_tab7_set_native_value(A7R3_NATIVE_PROC_AUTO_REVIEW,
                                          A7R3_AUTO_REVIEW_OFF))
        g_auto_review_changed = 1;
    a7r3_log_hex("SDK_FB_REVIEW_OFF=",
                 ((unsigned long)(cur & 0xffff) << 16) |
                 (unsigned long)(g_auto_review_changed ? 1u : 0u));
    a7r3_dsb();
}

static void fb_restore_auto_review(void)
{
    if (g_auto_review_saved >= 0 && g_auto_review_changed) {
        int rc = a7r3_native_tab7_set_native_value(A7R3_NATIVE_PROC_AUTO_REVIEW,
                                                   g_auto_review_saved);
        a7r3_log_hex("SDK_FB_REVIEW_RESTORE=",
                     ((unsigned long)(g_auto_review_saved & 0xffff) << 8) |
                     (unsigned long)(rc ? 1u : 0u));
    }
    g_auto_review_saved = -1;
    g_auto_review_changed = 0;
    a7r3_dsb();
}

static volatile int g_fb_phys_s1_down;
static volatile int g_fb_phys_s2_down;
static volatile int g_fb_synth_shutter;
static volatile int g_fb_waiting_shutter;
/* Around-focus mode: consume one physical S2 full-press as the start trigger
 * (no photo is taken at the centre); the sequence then moves to its start point. */
static volatile int g_fb_center_arm;
static volatile int g_fb_center_trigger;

/* MPR photo grouping GOT hooks */
static volatile unsigned long *g_prereg_got;
static unsigned long g_orig_prereg_got;
static mpr_prereg_dcf_fn g_real_prereg_dcf;

static volatile unsigned long *g_endgrp_got;
static unsigned long g_orig_endgrp_got;
static mpr_end_group_fn g_real_end_grouping;

static volatile unsigned long *g_ws_got;
static unsigned long g_orig_ws_got;
static mpr_write_still_fn g_real_write_still;

static volatile unsigned long *g_enc_got;
static unsigned long g_orig_enc_got;
static mpr_enc_still_fn g_real_enc_still;

static volatile unsigned long *g_mwsi_got;
static unsigned long g_orig_mwsi_got;
static mpr_make_wsi_fn g_real_make_wsi;

static volatile unsigned g_enc_probe_hits;
static volatile unsigned g_mwsi_probe_hits;
static volatile unsigned g_ws_probe_hits;

static int g_grp_hooked;
static int g_ws_hooked;
static volatile int g_fb_grouping_active;
static uint32_t g_fb_group_id;
static unsigned g_fb_run_seq;
static volatile unsigned g_fb_post_log_until_ms;
static volatile unsigned g_fb_prereg_count;
static volatile unsigned g_fb_ws_seq;
static volatile unsigned g_fb_ws_total;
static struct fb_grp_slot g_fb_grp_slots[FB_GRP_MAX_SLOTS];
static volatile unsigned g_fb_grp_slot_cnt;

__attribute__((noinline))
static unsigned long fb_prereg_dcf_hook(
    void *mpr_if, unsigned long mmgr_id,
    uint32_t ltm_w0, uint32_t ltm_w1, uint32_t ltm_w2,
    uint32_t dcf_obj_info, uint32_t dir_no, uint32_t file_no,
    uint32_t group_type, uint32_t group_id, uint8_t *out_bool)
{
    uint32_t orig_type = group_type;
    uint32_t orig_id = group_id;
    unsigned long rc;
    int active = g_fb_grouping_active;

    a7r3_dexp_note_prereg(mpr_if, mmgr_id,
                          ltm_w0, ltm_w1, ltm_w2,
                          dcf_obj_info, dir_no, file_no);

    if (active) {
        unsigned i;
        int found = 0;
        unsigned cnt = g_fb_grp_slot_cnt;
        for (i = 0u; i < cnt && i < FB_GRP_MAX_SLOTS; i++) {
            if (g_fb_grp_slots[i].mpr_if == mpr_if &&
                g_fb_grp_slots[i].mmgr_id == mmgr_id) {
                found = 1;
                break;
            }
        }
        if (!found && cnt < FB_GRP_MAX_SLOTS) {
            g_fb_grp_slots[cnt].mpr_if = mpr_if;
            g_fb_grp_slots[cnt].mmgr_id = mmgr_id;
            a7r3_dsb();
            g_fb_grp_slot_cnt = cnt + 1u;
        }
        if (g_fb_group_id == 0u)
            g_fb_group_id = (orig_id != 0u) ? orig_id : (0x46420001u + g_fb_run_seq);
        group_type = MPR_CAT_CONTINUATION;
        group_id = g_fb_group_id;
        g_fb_prereg_count++;
        a7r3_dsb();
    }

    rc = g_real_prereg_dcf(mpr_if, mmgr_id,
                           ltm_w0, ltm_w1, ltm_w2,
                           dcf_obj_info, dir_no, file_no,
                           group_type, group_id, out_bool);
    if (active) {
        a7r3_log_hex("SDK_FB_PREREG=",
                     ((unsigned long)(g_fb_prereg_count & 0xffu) << 24) |
                     ((unsigned long)(orig_type & 0xfu) << 20) |
                     ((unsigned long)(dir_no & 0x3ffu) << 10) |
                     (unsigned long)(file_no & 0x3ffu));
        a7r3_log_hex("SDK_FB_PREREG_RC=",
                     ((rc & 0xffffUL) << 16) |
                     ((out_bool ? (unsigned long)(*out_bool) : 0xffUL) << 8) |
                     (mmgr_id & 0xffUL));
        if (orig_id != 0u)
            a7r3_log_hex("SDK_FB_PREREG_OID=", (unsigned long)orig_id);
    } else if (g_fb_post_log_until_ms != 0u) {
        unsigned until = g_fb_post_log_until_ms;
        if ((int)(until - a7r3_now_ms()) > 0) {
            a7r3_log_hex("SDK_FB_PREREG_LATE=",
                         ((unsigned long)(orig_type & 0xfu) << 20) |
                         ((unsigned long)(dir_no & 0x3ffu) << 10) |
                         (unsigned long)(file_no & 0x3ffu));
        } else {
            g_fb_post_log_until_ms = 0u;
        }
    }
    return rc;
}

__attribute__((noinline))
static unsigned long fb_end_group_hook(void *mpr_if, struct mpr_end_group_param *param)
{
    if (g_fb_grouping_active) {
        a7r3_log_hex("SDK_FB_ENDGRP_SUPP=", param ? (unsigned long)param->cat_type : 0xffUL);
        /* Non-zero skips MprAcsr::EndContentGrouping's infinite WaitSemaphore (0x989276),
         * allowing Shots #2..#N to enter PreRegisterDcfContentSync immediately. */
        return 5UL;
    }
    return g_real_end_grouping(mpr_if, param);
}

__attribute__((noinline))
static unsigned long fb_enc_still_probe(void *mpr_if, void *param)
{
    unsigned n = ++g_enc_probe_hits;
    if (n <= 4u) {
        a7r3_log_hex("PROBE_ENC_HIT=", (unsigned long)n);
        if (param && a7r3_pm_readable(param, 0x20u)) {
            const uint32_t *w = (const uint32_t *)param;
            a7r3_log_hex("PROBE_ENC_W0=", w[0]);
            a7r3_log_hex("PROBE_ENC_W1=", w[1]);
            a7r3_log_hex("PROBE_ENC_W2=", w[2]);
            a7r3_log_hex("PROBE_ENC_W3=", w[3]);
            a7r3_log_hex("PROBE_ENC_W4=", w[4]);
            a7r3_log_hex("PROBE_ENC_W5=", w[5]);
            a7r3_log_hex("PROBE_ENC_W6=", w[6]);
            a7r3_log_hex("PROBE_ENC_W7=", w[7]);
            if (w[0] && a7r3_pm_readable((const void *)(uintptr_t)w[0], 0x28u)) {
                const uint32_t *r = (const uint32_t *)(uintptr_t)w[0];
                a7r3_log_hex("PROBE_ENC_R0=", r[0]);
                a7r3_log_hex("PROBE_ENC_R1=", r[1]);
                a7r3_log_hex("PROBE_ENC_R2=", r[2]);
                a7r3_log_hex("PROBE_ENC_R3=", r[3]);
                a7r3_log_hex("PROBE_ENC_R4=", r[4]);
                a7r3_log_hex("PROBE_ENC_R5=", r[5]);
                a7r3_log_hex("PROBE_ENC_R6=", r[6]);
                a7r3_log_hex("PROBE_ENC_R7=", r[7]);
            }
        }
    }
    return g_real_enc_still(mpr_if, param);
}

__attribute__((noinline))
static unsigned long fb_make_wsi_probe(void *mpr_if, void *param, void *still_info)
{
    unsigned n = ++g_mwsi_probe_hits;
    if (n <= 4u) {
        a7r3_log_hex("PROBE_MWSI_HIT=", (unsigned long)n);
        if (param && a7r3_pm_readable(param, 0x20u)) {
            const uint32_t *w = (const uint32_t *)param;
            a7r3_log_hex("PROBE_MWSI_P0=", w[0]);
            a7r3_log_hex("PROBE_MWSI_P1=", w[1]);
            a7r3_log_hex("PROBE_MWSI_P2=", w[2]);
            a7r3_log_hex("PROBE_MWSI_P3=", w[3]);
        }
        if (still_info && a7r3_pm_readable(still_info, 0x20u)) {
            const uint32_t *s = (const uint32_t *)still_info;
            a7r3_log_hex("PROBE_MWSI_S0=", s[0]);
            a7r3_log_hex("PROBE_MWSI_S1=", s[1]);
            a7r3_log_hex("PROBE_MWSI_S2=", s[2]);
            a7r3_log_hex("PROBE_MWSI_S3=", s[3]);
        }
    }
    return g_real_make_wsi(mpr_if, param, still_info);
}

__attribute__((noinline))
static unsigned long fb_write_still_hook(
    void *mpr_if, void *params, void *still_info, unsigned long count)
{
    unsigned long rc;
    int active = g_fb_grouping_active;

    if (active && params && count >= 1UL && count <= 2UL) {
        unsigned seq;
        unsigned tot;
        unsigned long k;

        g_fb_ws_seq++;
        a7r3_dsb();
        seq = g_fb_ws_seq;
        tot = g_fb_ws_total ? g_fb_ws_total : seq;
        if (seq > tot)
            tot = seq;

        for (k = 0UL; k < count; k++) {
            uint8_t *p = (uint8_t *)params + k * (unsigned long)MPR_WS_PARAM_STRIDE;
            uint32_t orig_cat = *(volatile uint32_t *)(p + 0x0c);
            uint32_t orig_seq = *(volatile uint32_t *)(p + 0x10);
            *(volatile uint32_t *)(p + 0x0c) = MPR_CAT_CONTINUATION;
            *(volatile uint32_t *)(p + 0x10) = (uint32_t)seq;
            *(volatile uint32_t *)(p + 0x14) = (uint32_t)tot;
            if (k == 0UL) {
                a7r3_log_hex("SDK_FB_WS=",
                             ((count & 0xfUL) << 28) |
                             ((unsigned long)(orig_cat & 0xfu) << 24) |
                             ((unsigned long)(seq & 0xffu) << 16) |
                             ((unsigned long)(tot & 0xffu) << 8) |
                             (unsigned long)(orig_seq & 0xffu));
            }
        }
        a7r3_dsb();
    }

    if (++g_ws_probe_hits <= 4u) {
        a7r3_log_hex("PROBE_WS_HIT=", (unsigned long)g_ws_probe_hits);
        a7r3_log_hex("PROBE_WS_CNT=", count);
        if (still_info && a7r3_pm_readable(still_info, 0x30u)) {
            const uint32_t *s = (const uint32_t *)still_info;
            a7r3_log_hex("PROBE_WS_S0=", s[0]);
            a7r3_log_hex("PROBE_WS_S1=", s[1]);
            a7r3_log_hex("PROBE_WS_S2=", s[2]);
            a7r3_log_hex("PROBE_WS_S3=", s[3]);
            a7r3_log_hex("PROBE_WS_S4=", s[4]);
            a7r3_log_hex("PROBE_WS_S5=", s[5]);
        }
    }
    rc = g_real_write_still(mpr_if, params, still_info, count);
    a7r3_dexp_on_write_still(mpr_if);
    if (active && rc != 0UL)
        a7r3_log_hex("SDK_FB_WS_RC=", rc);
    return rc;
}

static void remove_mpr_group_hooks(void)
{
    g_fb_grouping_active = 0;
    a7r3_dsb();
    if (g_prereg_got && a7r3_pm_writable((const void *)g_prereg_got, 4u)) {
        *g_prereg_got = g_orig_prereg_got;
        g_prereg_got = NULL;
    }
    if (g_endgrp_got && a7r3_pm_writable((const void *)g_endgrp_got, 4u)) {
        *g_endgrp_got = g_orig_endgrp_got;
        g_endgrp_got = NULL;
    }
    if (g_ws_got && a7r3_pm_writable((const void *)g_ws_got, 4u)) {
        *g_ws_got = g_orig_ws_got;
        g_ws_got = NULL;
    }
    if (g_enc_got && a7r3_pm_writable((const void *)g_enc_got, 4u)) {
        *g_enc_got = g_orig_enc_got;
        g_enc_got = NULL;
    }
    if (g_mwsi_got && a7r3_pm_writable((const void *)g_mwsi_got, 4u)) {
        *g_mwsi_got = g_orig_mwsi_got;
        g_mwsi_got = NULL;
    }
    a7r3_dsb();
    g_grp_hooked = 0;
    g_ws_hooked = 0;
}

static void install_mpr_group_hooks(void)
{
    unsigned long obj_base = a7r3_mod_base("/libObj.so");
    unsigned long mpr_base = a7r3_mod_base("/libmpr.so");
    volatile unsigned long *prereg_slot;
    volatile unsigned long *endgrp_slot;
    volatile unsigned long *ws_slot;
    unsigned long cur_prereg, cur_endgrp, cur_ws;
    unsigned long plt0, exp_prereg, exp_endgrp, exp_ws;
    unsigned long hook_mask = 0UL;

    if (!obj_base || !mpr_base) {
        a7r3_log_hex("SDK_FB_GRP_UNAVAIL=", obj_base ? 2UL : 1UL);
        return;
    }

    plt0 = obj_base + LIBOBJ_PLT0_OFF;
    prereg_slot = (volatile unsigned long *)(obj_base + LIBOBJ_MPR_PREREG_DCF_GOT);
    endgrp_slot = (volatile unsigned long *)(obj_base + LIBOBJ_MPR_END_GROUP_GOT);
    ws_slot     = (volatile unsigned long *)(obj_base + LIBOBJ_MPR_WRITE_STILL_GOT);

    if (a7r3_pm_writable((const void *)prereg_slot, 4u) &&
        a7r3_pm_writable((const void *)endgrp_slot, 4u)) {
        exp_prereg = mpr_base + LIBMPR_PREREG_DCF_REAL;
        exp_endgrp = mpr_base + LIBMPR_END_GROUP_REAL;
        cur_prereg = *prereg_slot;
        cur_endgrp = *endgrp_slot;

        if ((cur_prereg == plt0 || cur_prereg == exp_prereg) &&
            (cur_endgrp == plt0 || cur_endgrp == exp_endgrp)) {
            g_orig_prereg_got = cur_prereg;
            g_real_prereg_dcf = (mpr_prereg_dcf_fn)(uintptr_t)exp_prereg;
            g_orig_endgrp_got = cur_endgrp;
            g_real_end_grouping = (mpr_end_group_fn)(uintptr_t)exp_endgrp;

            a7r3_dsb();
            *prereg_slot = (unsigned long)(uintptr_t)&fb_prereg_dcf_hook;
            *endgrp_slot = (unsigned long)(uintptr_t)&fb_end_group_hook;
            a7r3_dsb();

            g_prereg_got = prereg_slot;
            g_endgrp_got = endgrp_slot;
            g_grp_hooked = 1;
            hook_mask |= 1UL;
        } else {
            a7r3_log_hex("SDK_FB_GRP_UNAVAIL=", cur_prereg);
            a7r3_log_hex("SDK_FB_GRP_UNAVAIL_END=", cur_endgrp);
        }
    } else {
        a7r3_log_hex("SDK_FB_GRP_UNAVAIL=", 3UL);
    }

    if (a7r3_pm_writable((const void *)ws_slot, 4u)) {
        exp_ws = mpr_base + LIBMPR_WRITE_STILL_REAL;
        cur_ws = *ws_slot;
        if (cur_ws == plt0 || cur_ws == exp_ws) {
            g_orig_ws_got = cur_ws;
            g_real_write_still = (mpr_write_still_fn)(uintptr_t)exp_ws;

            a7r3_dsb();
            *ws_slot = (unsigned long)(uintptr_t)&fb_write_still_hook;
            a7r3_dsb();

            g_ws_got = ws_slot;
            g_ws_hooked = 1;
            hook_mask |= 2UL;
        } else {
            a7r3_log_hex("SDK_FB_WS_UNAVAIL=", cur_ws);
        }
    } else {
        a7r3_log_hex("SDK_FB_WS_UNAVAIL=", 3UL);
    }

    {
        volatile unsigned long *enc_slot = (volatile unsigned long *)(obj_base + LIBOBJ_MPR_ENC_STILL_GOT);
        unsigned long exp_enc = mpr_base + LIBMPR_ENC_STILL_REAL;
        if (a7r3_pm_writable((const void *)enc_slot, 4u)) {
            unsigned long cur_enc = *enc_slot;
            if (cur_enc == plt0 || cur_enc == exp_enc) {
                g_orig_enc_got = cur_enc;
                g_real_enc_still = (mpr_enc_still_fn)(uintptr_t)exp_enc;
                a7r3_dsb();
                *enc_slot = (unsigned long)(uintptr_t)&fb_enc_still_probe;
                a7r3_dsb();
                g_enc_got = enc_slot;
                hook_mask |= 4UL;
            }
        }
    }
    {
        volatile unsigned long *mwsi_slot = (volatile unsigned long *)(obj_base + LIBOBJ_MPR_MAKE_WSI_GOT);
        unsigned long exp_mwsi = mpr_base + LIBMPR_MAKE_WSI_REAL;
        if (a7r3_pm_writable((const void *)mwsi_slot, 4u)) {
            unsigned long cur_mwsi = *mwsi_slot;
            if (cur_mwsi == plt0 || cur_mwsi == exp_mwsi) {
                g_orig_mwsi_got = cur_mwsi;
                g_real_make_wsi = (mpr_make_wsi_fn)(uintptr_t)exp_mwsi;
                a7r3_dsb();
                *mwsi_slot = (unsigned long)(uintptr_t)&fb_make_wsi_probe;
                a7r3_dsb();
                g_mwsi_got = mwsi_slot;
                hook_mask |= 8UL;
            }
        }
    }

    a7r3_log_hex("SDK_FB_GRP_HOOK=", hook_mask);
}

static void wake_fb_worker(void)
{
    g_fb_wake_seq++;
    a7r3_dsb();
    a7r3_futex_wake(&g_fb_wake_seq);
}

static int clamp_idx(int idx, int count)
{
    if (idx < 0)
        return 0;
    if (idx >= count)
        return count - 1;
    return idx;
}

static unsigned fmt_str(char *dst, unsigned pos, unsigned cap, const char *s)
{
    while (*s && pos + 1u < cap)
        dst[pos++] = *s++;
    dst[pos] = '\0';
    return pos;
}

static unsigned fmt_uint(char *dst, unsigned pos, unsigned cap, unsigned val)
{
    static const unsigned p10[5] = { 10000u, 1000u, 100u, 10u, 1u };
    int started = 0;
    unsigned i;
    for (i = 0u; i < 5u; i++) {
        unsigned base = p10[i];
        unsigned d = 0u;
        while (val >= base) {
            val -= base;
            d++;
        }
        if (d > 0u || started || i == 4u) {
            started = 1;
            if (pos + 1u < cap)
                dst[pos++] = (char)('0' + d);
        }
    }
    dst[pos] = '\0';
    return pos;
}

static unsigned fmt_int(char *dst, unsigned pos, unsigned cap, int val)
{
    unsigned u;
    if (val < 0) {
        pos = fmt_str(dst, pos, cap, "-");
        u = (unsigned)(-(val + 1)) + 1u;
    } else {
        u = (unsigned)val;
    }
    return fmt_uint(dst, pos, cap, u);
}

static void fmt_shot_toast(char *buf, unsigned cap, unsigned cur, unsigned total)
{
    unsigned pos = 0u;
    pos = fmt_str(buf, pos, cap, "FB ");
    pos = fmt_uint(buf, pos, cap, cur);
    pos = fmt_str(buf, pos, cap, "/");
    pos = fmt_uint(buf, pos, cap, total);
    fmt_str(buf, pos, cap, " [MENU STOP]");
}

static void fmt_diag_toast(char *buf, unsigned cap, const char *label,
                           int is_err, unsigned done, unsigned total,
                           int method, int st,
                           int orig_m, int cur_m, int s_dist, int l_dist)
{
    unsigned pos = 0u;
    pos = fmt_str(buf, pos, cap, label);
    if (is_err) {
        pos = fmt_str(buf, pos, cap, " T");
        pos = fmt_int(buf, pos, cap, method);
        pos = fmt_str(buf, pos, cap, " ST=");
        pos = fmt_int(buf, pos, cap, st);
    } else {
        pos = fmt_str(buf, pos, cap, " ");
        pos = fmt_uint(buf, pos, cap, done);
        pos = fmt_str(buf, pos, cap, "/");
        pos = fmt_uint(buf, pos, cap, total);
        pos = fmt_str(buf, pos, cap, " T");
        pos = fmt_int(buf, pos, cap, method);
    }
    pos = fmt_str(buf, pos, cap, "\nM=");
    pos = fmt_int(buf, pos, cap, orig_m);
    pos = fmt_str(buf, pos, cap, "->");
    pos = fmt_int(buf, pos, cap, cur_m);
    pos = fmt_str(buf, pos, cap, " D=");
    pos = fmt_int(buf, pos, cap, s_dist);
    pos = fmt_str(buf, pos, cap, "->");
    fmt_int(buf, pos, cap, l_dist);
}

static int sleep_stop_ms(unsigned total_ms)
{
    unsigned elapsed = 0u;
    while (elapsed < total_ms) {
        unsigned slice = total_ms - elapsed;
        if (slice > 25u)
            slice = 25u;
        if (g_fb_stop)
            return 1;
        a7r3_nanosleep_ms(slice);
        elapsed += slice;
    }
    return g_fb_stop ? 1 : 0;
}

static int sleep_cancellable_ms(unsigned total_ms)
{
    unsigned elapsed = 0u;
    while (elapsed < total_ms) {
        unsigned slice = total_ms - elapsed;
        if (slice > 25u)
            slice = 25u;
        if (g_fb_cancel || g_fb_stop)
            return 1;
        a7r3_nanosleep_ms(slice);
        elapsed += slice;
    }
    return (g_fb_cancel || g_fb_stop) ? 1 : 0;
}

static int fb_key_intercept_cb(unsigned code, unsigned status)
{
    if (code == A7R3_KEY_MENU && g_fb_running) {
        if (status == 1u && !g_fb_cancel) {
            g_fb_cancel = 1;
            a7r3_dsb();
            a7r3_log_str("SDK_FB_CANCEL_KEY\n");
        }
        return 1;
    }
    if (g_fb_center_arm) {
        a7r3_log_hex("SDK_FB_ARMKEY=",
                     ((unsigned long)(code & 0xffffffu) << 8) |
                     (unsigned long)(status & 0xffu));
        /* S2_ON is blocked at RTOS (no S2 key event reaches us), so the
         * physical shutter half-press S1 is used as the start trigger.
         * It is passed through so the lens can autofocus first. */
        if (code == A7R3_KEY_S1 && status != 0u) {
            g_fb_center_arm = 0;
            g_fb_center_trigger = 1;
            a7r3_dsb();
            /* fall through to the generic S1-down tracking below */
        } else if (code == A7R3_KEY_S2 && status == 1u) {
            g_fb_center_arm = 0;
            g_fb_center_trigger = 1;
            a7r3_dsb();
            return 1;
        }
    }
    if ((code == A7R3_KEY_S1 || code == A7R3_KEY_S2) && !g_fb_synth_shutter) {
        if (code == A7R3_KEY_S1)
            g_fb_phys_s1_down = (status != 0u) ? 1 : 0;
        else
            g_fb_phys_s2_down = (status != 0u) ? 1 : 0;
        a7r3_dsb();
    }
    return 0;
}

static int wait_camera_idle(unsigned timeout_ms)
{
    unsigned t0 = a7r3_now_ms();
    while ((unsigned)(a7r3_now_ms() - t0) < timeout_ms) {
        if (g_fb_cancel || g_fb_stop)
            return -1;
        if (g_cap_status() == 0)
            return 0;
        a7r3_nanosleep_ms(25u);
    }
    return (g_cap_status() == 0) ? 0 : -1;
}

static int wait_menu_closed_ms(unsigned max_ms)
{
    unsigned elapsed = 0u;
    while (elapsed < max_ms) {
        if (g_fb_stop)
            return -1;
        if (!a7r3_menu_touch_menu_open())
            return 1;
        a7r3_nanosleep_ms(20u);
        elapsed += 20u;
    }
    return a7r3_menu_touch_menu_open() ? 0 : 1;
}

static void release_trigger_method(int method)
{
    if (method == 1) {
        (void)a7r3_input_send_key_state(A7R3_KEY_REMOTE_S2, 0u);
        a7r3_nanosleep_ms(20u);
        (void)a7r3_input_send_key_state(A7R3_KEY_REMOTE_S1, 0u);
    } else if (method == 2) {
        (void)a7r3_input_send_key_state(A7R3_KEY_S2, 0u);
        a7r3_nanosleep_ms(20u);
        (void)a7r3_input_send_key_state(A7R3_KEY_S1, 0u);
    } else if (method == 3) {
        if (g_stop_cap)
            g_stop_cap(4);
        a7r3_nanosleep_ms(20u);
        (void)a7r3_input_send_key_state(A7R3_KEY_S1, 0u);
    }
    g_fb_synth_shutter = 0;
    a7r3_dsb();
}

static int try_trigger_method(int method, unsigned shot_idx,
                              unsigned wait_trig_ms, int *out_st)
{
    unsigned seq0 = a7r3_shutter_sfx_get_shot_seq();
    unsigned prereg0 = g_fb_prereg_count;
    unsigned t0 = a7r3_now_ms();
    unsigned rel_ms = 200u;
    int saw_seq = 0;
    int saw_busy = 0;
    int released = 0;

    if (method == 3 && (!g_start_cap_umrem || !g_stop_cap))
        return -2;

    g_fb_synth_shutter = 1;
    a7r3_dsb();

    if (method == 1) {
        (void)a7r3_input_send_key_state(A7R3_KEY_REMOTE_S1, 1u);
        if (sleep_cancellable_ms(100u)) {
            (void)a7r3_input_send_key_state(A7R3_KEY_REMOTE_S1, 0u);
            g_fb_synth_shutter = 0;
            a7r3_dsb();
            return -1;
        }
        (void)a7r3_input_send_key_state(A7R3_KEY_REMOTE_S2, 1u);
        rel_ms = 220u;
    } else if (method == 2) {
        (void)a7r3_input_send_key_state(A7R3_KEY_S1, 1u);
        if (sleep_cancellable_ms(150u)) {
            (void)a7r3_input_send_key_state(A7R3_KEY_S1, 0u);
            g_fb_synth_shutter = 0;
            a7r3_dsb();
            return -1;
        }
        (void)a7r3_input_send_key_state(A7R3_KEY_S2, 1u);
        rel_ms = 200u;
    } else {
        (void)a7r3_input_send_key_state(A7R3_KEY_S1, 1u);
        if (sleep_cancellable_ms(150u)) {
            (void)a7r3_input_send_key_state(A7R3_KEY_S1, 0u);
            g_fb_synth_shutter = 0;
            a7r3_dsb();
            return -1;
        }
        g_start_cap_umrem();
        rel_ms = 220u;
    }

    for (;;) {
        unsigned elapsed = (unsigned)(a7r3_now_ms() - t0);
        unsigned seq_now;
        int st;

        if (g_fb_cancel || g_fb_stop) {
            if (!released)
                release_trigger_method(method);
            return -1;
        }

        seq_now = a7r3_shutter_sfx_get_shot_seq();
        st = g_cap_status();
        if (out_st)
            *out_st = st;
        if (seq_now != seq0 || g_fb_prereg_count != prereg0)
            saw_seq = 1;
        if (st != 0)
            saw_busy = 1;

        if (!released && (saw_seq || elapsed >= rel_ms)) {
            release_trigger_method(method);
            released = 1;
        }

        if (released && saw_seq && st == 0) {
            a7r3_log_hex("SDK_FB_SHOT=",
                         ((unsigned long)(shot_idx & 0xffu) << 24) |
                         ((unsigned long)(method & 0xfu) << 20) |
                         ((unsigned long)(saw_seq ? 1u : 0u) << 16) |
                         ((unsigned long)(saw_busy ? 1u : 0u) << 12) |
                         ((unsigned long)((a7r3_shutter_sfx_get_shot_seq() - seq0) & 0xfu) << 8) |
                         (unsigned long)(st & 0xffu));
            (void)sleep_cancellable_ms(120u);
            return 0;
        }
        if (released && saw_busy && st == 0 && !saw_seq && elapsed >= 1200u) {
            a7r3_log_hex("SDK_FB_FALSE_BUSY=",
                         ((unsigned long)(shot_idx & 0xffu) << 24) |
                         ((unsigned long)(method & 0xfu) << 20) |
                         (unsigned long)(elapsed & 0xffffu));
            return -2;
        }
        if (!saw_seq && !saw_busy && elapsed >= wait_trig_ms) {
            if (!released)
                release_trigger_method(method);
            a7r3_log_hex("SDK_FB_NO_TRIG=",
                         ((unsigned long)(method & 0xff) << 24) |
                         ((unsigned long)(shot_idx & 0xff) << 16) |
                         (unsigned long)st);
            return -2;
        }
        if (elapsed >= 20000u) {
            if (!released)
                release_trigger_method(method);
            a7r3_log_hex("SDK_FB_CAP_TMO=",
                         ((unsigned long)(method & 0xff) << 24) |
                         ((unsigned long)(shot_idx & 0xff) << 16) |
                         (unsigned long)st);
            return -3;
        }
        a7r3_nanosleep_ms(20u);
    }
}

static int trigger_and_wait_shot(unsigned shot_idx, int *io_method, int *out_last_st)
{
    int m;
    int st = g_cap_status();

    if (out_last_st)
        *out_last_st = st;
    if (wait_camera_idle(2500u) != 0) {
        st = g_cap_status();
        if (out_last_st)
            *out_last_st = st;
        a7r3_log_hex("SDK_FB_BUSY_BEFORE=", (unsigned long)shot_idx);
        return -1;
    }
    if (sleep_cancellable_ms(80u))
        return -1;

    if (*io_method != 0) {
        int attempt;
        int rc = -2;
        for (attempt = 0; attempt < 3; attempt++) {
            rc = try_trigger_method(*io_method, shot_idx, 2500u, out_last_st);
            if (rc == 0 || rc != -2)
                return rc;
            if (wait_camera_idle(1500u) != 0)
                return -1;
            if (sleep_cancellable_ms(220u))
                return -1;
        }
        return rc;
    }

    for (m = 1; m <= 3; m++) {
        int rc = try_trigger_method(m, shot_idx, 1100u, out_last_st);
        if (rc == 0) {
            *io_method = m;
            a7r3_log_hex("SDK_FB_TRIG_METHOD=", (unsigned long)m);
            return 0;
        }
        if (rc != -2)
            return rc;
        if (wait_camera_idle(600u) != 0)
            return -1;
    }
    return -2;
}

static int wait_user_center_trigger(unsigned *out_first_shots)
{
    g_fb_center_trigger = 0;
    g_fb_center_arm = 1;
    a7r3_dsb();
    a7r3_fb_toast_show("PRESS SHUTTER TO START\nFOCUS NOW [MENU CANCEL]", 60000u);

    for (;;) {
        if (g_fb_cancel || g_fb_stop) {
            g_fb_center_arm = 0;
            a7r3_dsb();
            a7r3_fb_toast_hide();
            return -1;
        }
        if (g_fb_center_trigger)
            break;
        a7r3_nanosleep_ms(20u);
    }

    g_fb_center_arm = 0;
    g_fb_center_trigger = 0;
    a7r3_dsb();
    a7r3_fb_toast_hide();
    if (out_first_shots)
        *out_first_shots = 0u;
    a7r3_log_hex("SDK_FB_CENTER_TRIG=", 1UL);

    /* The trigger is the S1 half-press: give the lens time to finish its AF
     * drive so the centre focus distance is stable before locking MF. */
    {
        unsigned t0 = a7r3_now_ms();
        unsigned stable = 0u;
        int dprev = g_get_focus_dist();
        while ((unsigned)(a7r3_now_ms() - t0) < 1500u) {
            int dnow;
            if (g_fb_cancel || g_fb_stop)
                return -1;
            a7r3_nanosleep_ms(30u);
            dnow = g_get_focus_dist();
            if (dnow > 0 && dnow == dprev)
                stable += 30u;
            else
                stable = 0u;
            dprev = dnow;
            if (stable >= 180u)
                break;
        }
        a7r3_log_hex("SDK_FB_FOCUS_SETTLE=", (unsigned long)stable);
    }

    /* Keep S2_ON blocked until the shutter is fully released. Otherwise the
     * user's follow-through full-press after the S1 trigger would take a photo. */
    {
        unsigned tr = a7r3_now_ms();
        while (g_fb_phys_s1_down &&
               (unsigned)(a7r3_now_ms() - tr) < 8000u) {
            if (g_fb_cancel || g_fb_stop)
                return -1;
            a7r3_nanosleep_ms(20u);
        }
        a7r3_nanosleep_ms(80u);
        a7r3_log_hex("SDK_FB_SHUTTER_REL=",
                     (unsigned long)((a7r3_now_ms() - tr) & 0xffffu));
    }
    return 0;
}

static int wait_user_first_shot(unsigned *out_first_shots)
{
    unsigned seq0 = a7r3_shutter_sfx_get_shot_seq();
    unsigned t_rel;
    int popup_dismissed = 0;
    unsigned delta;
    char msg[64];
    unsigned mpos = 0u;
    unsigned t_show;

    g_fb_waiting_shutter = 1;
    a7r3_dsb();
    /* A7R3A 2026-12-27 (kept from the classic port): the on-device test showed
     * that a two-line prompt was not visible during the real sequence; use one
     * ASCII line and a longer duration. */
    mpos = fmt_str(msg, mpos, (unsigned)sizeof(msg), "1/");
    mpos = fmt_uint(msg, mpos, (unsigned)sizeof(msg), (unsigned)a7r3_focus_bracket_get_shots_count());
    mpos = fmt_str(msg, mpos, (unsigned)sizeof(msg), " FOCUS #1 PRESS SHUTTER");
    a7r3_fb_toast_show(msg, 60000u);
    t_show = a7r3_now_ms();
    a7r3_log_hex("SDK_FB_TOAST_FIRST=", 1UL);

    for (;;) {
        unsigned seq_now;
        int st;

        if (g_fb_cancel || g_fb_stop) {
            g_fb_waiting_shutter = 0;
            a7r3_dsb();
            a7r3_fb_toast_hide();
            return -1;
        }

        /* Ignore a leftover S1/S2 event from the synthetic menu-exit click
         * during the first 400 ms, otherwise the prompt is hidden immediately
         * before the user can read it. */
        if (!popup_dismissed && (g_fb_phys_s1_down || g_fb_phys_s2_down) &&
            (unsigned)(a7r3_now_ms() - t_show) >= 400u) {
            a7r3_fb_toast_hide();
            popup_dismissed = 1;
        }

        seq_now = a7r3_shutter_sfx_get_shot_seq();
        st = g_cap_status();
        if (seq_now != seq0 || st != 0)
            break;

        a7r3_nanosleep_ms(20u);
    }

    g_fb_waiting_shutter = 0;
    a7r3_dsb();
    if (!popup_dismissed)
        a7r3_fb_toast_hide();

    if (wait_camera_idle(20000u) != 0)
        return -1;

    t_rel = a7r3_now_ms();
    while ((g_fb_phys_s2_down || g_fb_phys_s1_down) &&
           (unsigned)(a7r3_now_ms() - t_rel) < 3000u) {
        if (g_fb_cancel || g_fb_stop)
            return -1;
        a7r3_nanosleep_ms(20u);
    }

    if (sleep_cancellable_ms(150u))
        return -1;

    delta = a7r3_shutter_sfx_get_shot_seq() - seq0;
    *out_first_shots = (delta >= 1u) ? delta : 1u;
    a7r3_log_hex("SDK_FB_SHOT1_OK=", (unsigned long)*out_first_shots);
    return 0;
}

static int step_focus_pulse_settled(int spd, int dir, int *out_dist)
{
    unsigned min_ms = (spd >= 6) ? 220u : ((spd == 5) ? 160u : 130u);
    unsigned max_ms = (spd >= 6) ? 550u : ((spd == 5) ? 360u : 260u);
    unsigned stable_req = (spd >= 6) ? 120u : 100u;
    int d_prev = g_get_focus_dist();
    unsigned t0 = a7r3_now_ms();
    unsigned stable_ms = 0u;
    int moved = 0;

    g_wph_focus_drive(spd, dir);

    for (;;) {
        unsigned elapsed;
        int d_now;

        if (g_fb_cancel || g_fb_stop) {
            if (out_dist)
                *out_dist = d_prev;
            return -1;
        }
        a7r3_nanosleep_ms(20u);
        d_now = g_get_focus_dist();
        elapsed = (unsigned)(a7r3_now_ms() - t0);

        if (d_now != d_prev) {
            moved = 1;
            d_prev = d_now;
            stable_ms = 0u;
        } else {
            stable_ms += 20u;
        }

        if (moved && elapsed >= min_ms && stable_ms >= stable_req)
            break;
        if (!moved && elapsed >= max_ms)
            break;
        if (elapsed >= max_ms + 300u)
            break;
    }
    if (out_dist)
        *out_dist = d_prev;
    return 0;
}

static void run_focus_bracket_sequence(void)
{
    unsigned total_shots = g_shots_table[clamp_idx(g_cfg_shots_idx, A7R3_FB_SHOTS_COUNT)];
    unsigned steps_per_shot = (unsigned)(clamp_idx(g_cfg_step_idx, A7R3_FB_STEP_COUNT) + 1);
    int drive_spd = g_wph_spd_table[clamp_idx(g_cfg_step_idx, A7R3_FB_STEP_COUNT)];
    unsigned drive_pulses = g_wph_pulse_table[clamp_idx(g_cfg_step_idx, A7R3_FB_STEP_COUNT)];
    unsigned drive_gap_ms = g_wph_gap_table[clamp_idx(g_cfg_step_idx, A7R3_FB_STEP_COUNT)];
    int is_around = (g_cfg_dir == A7R3_FB_DIR_AROUND);
    int dir = (g_cfg_dir == A7R3_FB_DIR_FAR_NEAR) ? 1 : 0; /* sweep direction; around uses near->far */
    int fwd_dir = (dir == 0) ? 1 : 0; /* WPH: 0 = Near, 1 = Far */
    int rev_dir = (dir == 0) ? 0 : 1;
    int auto_ret = g_cfg_auto_return ? 1 : 0;
    int want_group = (g_cfg_group_photos && (g_grp_hooked || g_ws_hooked)) ? 1 : 0;
    int center_net_pulses = 0; /* signed displacement from the centre point, in drive pulses */

    if (is_around && (total_shots & 1u) == 0u)
        total_shots--; /* around mode needs an odd count (centre + equal sides) */

    int orig_mode = 0;
    int mode_after_mf = 0;
    int switched_mf = 0;
    int start_dist = 0;
    int last_dist = 0;
    int dist_ever_changed = 0;
    int same_dist_streak = 0;
    int grouping_armed = 0;
    int trig_method = 0;
    int last_st = 0;
    unsigned first_shots = 0u;
    unsigned shots_done = 0u;
    unsigned steps_moved = 0u;
    int hit_limit = 0;
    int shutter_err = 0;
    unsigned shot;
    unsigned attempt;
    unsigned exit_how = 0u;
    char msg[64];

    g_fb_cancel = 0;
    g_fb_phys_s1_down = 0;
    g_fb_phys_s2_down = 0;
    g_fb_synth_shutter = 0;
    g_fb_waiting_shutter = 0;
    g_fb_running = 1;
    g_fb_done_count = 0;
    g_fb_total_count = (int)total_shots;
    a7r3_dsb();

    /* Exit menu directly to Live View BEFORE registering MENU intercept callback:
     * S1 half-press dismisses any menu depth in 1 step; REMOTE_S1 / MENU are fallbacks. */
    if (a7r3_menu_touch_menu_open()) {
        (void)a7r3_input_send_key_click(A7R3_KEY_S1, 50u);
        if (wait_menu_closed_ms(380u) < 0)
            goto cleanup;
        exit_how = 1u;
    }
    if (a7r3_menu_touch_menu_open()) {
        (void)a7r3_input_send_key_click(A7R3_KEY_REMOTE_S1, 50u);
        if (wait_menu_closed_ms(320u) < 0)
            goto cleanup;
        exit_how = 2u;
    }
    for (attempt = 0u; attempt < 3u && a7r3_menu_touch_menu_open(); attempt++) {
        (void)a7r3_input_send_key_click(A7R3_KEY_MENU, 60u);
        if (wait_menu_closed_ms(280u) < 0)
            goto cleanup;
        exit_how = 3u + attempt;
    }
    a7r3_log_hex("SDK_FB_MENU_EXIT=",
                 ((unsigned long)exit_how << 8) |
                 (unsigned long)(a7r3_menu_touch_menu_open() ? 1u : 0u));
    if (sleep_stop_ms(250u))
        goto cleanup;

    /* Turn off the camera's Auto Review setting for this sequence
     * (restored to the saved value at cleanup). */
    fb_disable_auto_review();

    g_fb_cancel = 0;
    a7r3_dsb();
    a7r3_input_set_key_intercept_cb(fb_key_intercept_cb);

    if (want_group) {
        g_fb_run_seq++;
        g_fb_group_id = 0u;
        g_fb_post_log_until_ms = 0u;
        g_fb_grp_slot_cnt = 0u;
        g_fb_prereg_count = 0u;
        g_fb_ws_seq = 0u;
        g_fb_ws_total = total_shots;
        a7r3_dsb();
        g_fb_grouping_active = 1;
        a7r3_dsb();
        grouping_armed = 1;
    }

    if (is_around) {
        /* Suppress the RTOS S2_ON handler while waiting for the trigger, so the
         * physical full-press cannot take a photo at the centre point. */
        a7r3_long_exp_set_s2_on_block(1);
        a7r3_nanosleep_ms(60u);
        if (wait_user_center_trigger(&first_shots) != 0) {
            a7r3_long_exp_set_s2_on_block(0);
            goto cleanup;
        }
        a7r3_long_exp_set_s2_on_block(0);
        shots_done = 0u;
    } else {
        if (wait_user_first_shot(&first_shots) != 0)
            goto cleanup;
        shots_done = first_shots;
    }
    g_fb_done_count = (int)shots_done;
    a7r3_dsb();

    if (wait_camera_idle(3000u) != 0)
        goto cleanup;
    if (sleep_cancellable_ms(200u))
        goto cleanup;

    orig_mode = g_get_focus_mode();
    mode_after_mf = orig_mode;
    start_dist = g_get_focus_dist();
    last_dist = start_dist;
    a7r3_log_hex("SDK_FB_START_CFG=",
                 ((unsigned long)(total_shots & 0xffu) << 24) |
                 ((unsigned long)(steps_per_shot & 0xffu) << 16) |
                 ((unsigned long)(dir & 1) << 8) |
                 ((unsigned long)orig_mode & 0xffu));
    a7r3_log_hex("SDK_FB_START_DIST=", (unsigned long)start_dist);

    if (orig_mode != FOCUS_MODE_MF) {
        unsigned mf_try;
        switched_mf = 1;
        for (mf_try = 1u; mf_try <= 8u; mf_try++) {
            if (wait_camera_idle(1500u) != 0)
                goto cleanup;
            g_set_focus_mode(FOCUS_MODE_MF);
            if (sleep_cancellable_ms(200u))
                goto cleanup;
            mode_after_mf = g_get_focus_mode();
            if (mode_after_mf == FOCUS_MODE_MF)
                break;
        }
        a7r3_log_hex("SDK_FB_MODE_AFTER_MF=",
                     ((unsigned long)(mf_try & 0xffu) << 8) |
                     ((unsigned long)mode_after_mf & 0xffu));
    }

    if (start_dist <= 0 || start_dist >= 0x1000000) {
        int refreshed_dist = g_get_focus_dist();
        if (refreshed_dist > 0 && refreshed_dist < 0x1000000) {
            start_dist = refreshed_dist;
            last_dist = refreshed_dist;
        }
    }

    /* Around-focus mode: move from the current (centre) focus point to the
     * nearest bracket position first; the first shot is taken there. */
    if (is_around) {
        unsigned need = (total_shots / 2u) * drive_pulses;
        unsigned p;
        int cur_dist = last_dist;

        a7r3_log_hex("SDK_FB_CENTER_PRE=",
                     ((unsigned long)(total_shots & 0xffu) << 16) |
                     ((unsigned long)(need & 0xffu) << 8) |
                     (unsigned long)(drive_pulses & 0xffu));
        for (p = 0u; p < need; p++) {
            if (g_fb_cancel || g_fb_stop)
                break;
            if (step_focus_pulse_settled(drive_spd, 0, &cur_dist) != 0)
                break;
            center_net_pulses--;
            steps_moved++;
            if (cur_dist > 0 && cur_dist != last_dist) {
                dist_ever_changed = 1;
                same_dist_streak = 0;
            } else if (dist_ever_changed && cur_dist == last_dist) {
                same_dist_streak++;
                if (same_dist_streak >= 2) {
                    /* Near-side limit: keep the plan, just shoot from the reached position. */
                    a7r3_log_hex("SDK_FB_NEAR_LIMIT=", (unsigned long)cur_dist);
                    break;
                }
            }
            if (cur_dist > 0)
                last_dist = cur_dist;
        }
        if (g_fb_cancel || g_fb_stop)
            goto cleanup;
        if (sleep_cancellable_ms(100u))
            goto cleanup;
        cur_dist = g_get_focus_dist();
        if (cur_dist > 0 && cur_dist < 0x1000000)
            last_dist = cur_dist;
        a7r3_log_hex("SDK_FB_CENTER_START=", (unsigned long)last_dist);
    }

    for (shot = shots_done; shot < total_shots; shot++) {
        int trc;
        unsigned p;

        if (g_fb_cancel || g_fb_stop)
            break;

        if (!is_around || shot > 0u) {
            int cur_dist = last_dist;
            for (p = 0u; p < drive_pulses; p++) {
                if (g_fb_cancel || g_fb_stop)
                    break;
                steps_moved++;
                if (step_focus_pulse_settled(drive_spd, fwd_dir, &cur_dist) != 0)
                    break;
                if (is_around)
                    center_net_pulses++;
            }
            if (g_fb_cancel || g_fb_stop)
                break;
            if (sleep_cancellable_ms(100u))
                break;
            cur_dist = g_get_focus_dist();
            a7r3_log_hex("SDK_FB_STEP_DIST=", (unsigned long)cur_dist);
            if (dist_ever_changed && cur_dist >= 0x1000000 && last_dist >= 0x1000000) {
                hit_limit = 1;
                a7r3_log_hex("SDK_FB_LIMIT_DIST=", (unsigned long)cur_dist);
                break;
            }
            if (cur_dist > 0 && cur_dist != last_dist) {
                dist_ever_changed = 1;
                same_dist_streak = 0;
            } else if (dist_ever_changed && cur_dist == last_dist) {
                same_dist_streak++;
                if (same_dist_streak >= 2) {
                    hit_limit = 1;
                    a7r3_log_hex("SDK_FB_LIMIT_DIST=", (unsigned long)cur_dist);
                    break;
                }
            }
            last_dist = cur_dist;
        }

        fmt_shot_toast(msg, (unsigned)sizeof(msg), shot + 1u, total_shots);
        if (!fb_hud_active())
            a7r3_fb_toast_show(msg, 1200u);

        trc = trigger_and_wait_shot(shot, &trig_method, &last_st);
        if (trc != 0) {
            if (!g_fb_cancel && !g_fb_stop)
                shutter_err = 1;
            break;
        }
        shots_done++;
        g_fb_done_count = (int)shots_done;
        a7r3_dsb();
        a7r3_log_hex("SDK_FB_POST_DIST=", (unsigned long)g_get_focus_dist());
    }

cleanup:
    g_fb_waiting_shutter = 0;
    g_fb_synth_shutter = 0;
    g_fb_done_count = (int)shots_done;
    a7r3_long_exp_set_s2_on_block(0);
    a7r3_dsb();
    if (grouping_armed) {
        if (shots_done > 0u && !g_fb_stop) {
            unsigned t_wait = a7r3_now_ms();
            while ((unsigned)(a7r3_now_ms() - t_wait) < 5000u && !g_fb_stop) {
                unsigned slots = g_fb_grp_slot_cnt ? g_fb_grp_slot_cnt : 1u;
                unsigned exp_prereg = shots_done * slots;
                if (g_cap_status() == 0 && g_fb_prereg_count >= exp_prereg)
                    break;
                a7r3_nanosleep_ms(25u);
            }
            (void)sleep_stop_ms(350u);
        }
        g_fb_grouping_active = 0;
        g_fb_post_log_until_ms = a7r3_now_ms() + 5000u;
        a7r3_dsb();
        a7r3_log_hex("SDK_FB_GRP_WAIT=",
                     ((unsigned long)(shots_done & 0xffu) << 16) |
                     (unsigned long)(g_fb_prereg_count & 0xffffu));

        if (shots_done > 0u && !g_fb_stop && g_fb_grp_slot_cnt > 0u && g_real_end_grouping) {
            unsigned i;
            unsigned cnt = g_fb_grp_slot_cnt;
            if (cnt > FB_GRP_MAX_SLOTS)
                cnt = FB_GRP_MAX_SLOTS;
            for (i = 0u; i < cnt; i++) {
                struct mpr_end_group_param ep;
                unsigned long rc;
                ep.mmgr_id = g_fb_grp_slots[i].mmgr_id;
                ep.cat_type = MPR_CAT_CONTINUATION;
                ep.group_id = g_fb_group_id;
                rc = g_real_end_grouping(g_fb_grp_slots[i].mpr_if, &ep);
                a7r3_log_hex("SDK_FB_GRP_END=",
                             ((unsigned long)(g_fb_prereg_count & 0xffffu) << 16) |
                             ((unsigned long)(i & 0xffu) << 8) |
                             (rc & 0xffUL));
            }
        }
    }

    if (auto_ret && !g_fb_stop) {
        unsigned s;
        if (is_around) {
            if (center_net_pulses != 0) {
                unsigned cnt = (center_net_pulses > 0) ? (unsigned)center_net_pulses
                                                       : (unsigned)(-center_net_pulses);
                int back_dir = (center_net_pulses > 0) ? rev_dir : fwd_dir;
                if (!fb_hud_active())
                    a7r3_fb_toast_show("FB RETURN...", 2000u);
                for (s = 0u; s < cnt && !g_fb_stop; s++) {
                    g_wph_focus_drive(drive_spd, back_dir);
                    a7r3_nanosleep_ms(drive_gap_ms);
                }
                a7r3_log_hex("SDK_FB_CENTER_RETURN=", (unsigned long)cnt);
            }
        } else if (steps_moved > 0u) {
            if (!fb_hud_active())
                a7r3_fb_toast_show("FB RETURN...", 2000u);
            for (s = 0u; s < steps_moved && !g_fb_stop; s++) {
                g_wph_focus_drive(drive_spd, rev_dir);
                a7r3_nanosleep_ms(drive_gap_ms);
            }
        }
    }

    if (switched_mf && !g_fb_stop)
        g_set_focus_mode(orig_mode);

    (void)sleep_cancellable_ms(120u);
    a7r3_input_set_key_intercept_cb(NULL);
    g_fb_running = 0;
    a7r3_dsb();
    fb_restore_auto_review();

    a7r3_log_hex("SDK_FB_FINISH=",
                 ((unsigned long)(shots_done & 0xffu) << 24) |
                 ((unsigned long)(steps_moved & 0xffffu) << 8) |
                 (unsigned long)((shutter_err ? 4u : 0u) |
                                 (hit_limit ? 2u : 0u) |
                                 (g_fb_cancel ? 1u : 0u)));

    if (!g_fb_stop && !fb_hud_active()) {
        if (shutter_err) {
            fmt_diag_toast(msg, (unsigned)sizeof(msg), "FB ERR S2", 1,
                           shots_done, total_shots, trig_method, last_st,
                           orig_mode, mode_after_mf, start_dist, last_dist);
            a7r3_fb_toast_show(msg, 3500u);
        } else if (g_fb_cancel) {
            fmt_diag_toast(msg, (unsigned)sizeof(msg), "FB CANCEL", 0,
                           shots_done, total_shots, trig_method, last_st,
                           orig_mode, mode_after_mf, start_dist, last_dist);
            a7r3_fb_toast_show(msg, 3500u);
        } else if (hit_limit) {
            fmt_diag_toast(msg, (unsigned)sizeof(msg), "FB LIMIT", 0,
                           shots_done, total_shots, trig_method, last_st,
                           orig_mode, mode_after_mf, start_dist, last_dist);
            a7r3_fb_toast_show(msg, 3500u);
        } else {
            fmt_diag_toast(msg, (unsigned)sizeof(msg), "FB DONE", 0,
                           shots_done, total_shots, trig_method, last_st,
                           orig_mode, mode_after_mf, start_dist, last_dist);
            a7r3_fb_toast_show(msg, 3500u);
        }
    }
}

static void *fb_worker(void *arg)
{
    unsigned last_start = g_fb_start_seq;
    (void)arg;
    g_fb_thread_running = 1;
    a7r3_dsb();

    while (!g_fb_stop) {
        unsigned w;
        if (g_fb_start_seq != last_start) {
            last_start = g_fb_start_seq;
            if (g_fb_ready && !g_fb_stop)
                run_focus_bracket_sequence();
        }
        w = g_fb_wake_seq;
        a7r3_dsb();
        if (!g_fb_stop && g_fb_start_seq == last_start)
            a7r3_futex_wait(&g_fb_wake_seq, w, 0u);
    }

    g_fb_thread_running = 0;
    a7r3_dsb();
    return NULL;
}

int a7r3_focus_bracket_install(void)
{
    unsigned long vu2_base;
    unsigned long tid = 0;
    int (*volatile pcreate)(unsigned long *, const void *,
                            void *(*)(void *), void *) = pthread_create;

    if (g_fb_installed)
        return 0;

    vu2_base = a7r3_mod_base("/viewUnified2.so");
    if (!vu2_base) {
        a7r3_log_str("SDK_FB_NO_VU2\n");
        return -1;
    }

    g_wph_focus_drive = (fb_wph_focus_fn)(uintptr_t)(vu2_base + VU2_WPH_FOCUS_DRIVE);
    g_get_focus_mode  = (fb_get_int_fn)(uintptr_t)(vu2_base + VU2_GET_FOCUS_MODE);
    g_set_focus_mode  = (fb_set_int_fn)(uintptr_t)(vu2_base + VU2_SET_FOCUS_MODE);
    g_get_focus_dist  = (fb_get_int_fn)(uintptr_t)(vu2_base + VU2_GET_FOCUS_DIST);
    g_cap_status      = (fb_get_int_fn)(uintptr_t)(vu2_base + VU2_CAPTURE_STATUS);
    g_start_cap_umrem = (fb_step_fn)(uintptr_t)(vu2_base + VU2_START_CAP_UMREM);
    g_stop_cap        = (fb_set_int_fn)(uintptr_t)(vu2_base + VU2_STOP_STILL_CAP);

    install_mpr_group_hooks();

    g_fb_stop = 0;
    g_fb_cancel = 0;
    g_fb_running = 0;
    g_fb_ready = 1;
    g_fb_installed = 1;
    a7r3_dsb();

    if (pcreate) {
        if (pcreate(&tid, NULL, fb_worker, NULL) != 0) {
            a7r3_log_str("SDK_FB_THREAD_ERR\n");
        } else {
            /* A7R3A 2026-12-27 thread-start fix (keep from the classic port):
             * the entry checks is_ready() right after install returns, but the
             * new thread sets g_fb_thread_running only when first scheduled.
             * Without this wait the entry raced, called remove(), and left the
             * menu grey.  Wait up to 500 ms for the worker to confirm. */
            unsigned spin;
            for (spin = 0u; spin < 100u && !g_fb_thread_running; spin++)
                a7r3_nanosleep_ms(5u);
        }
    } else {
        a7r3_log_str("SDK_FB_NO_PTHREAD\n");
    }

    a7r3_log_hex("SDK_FB_THREAD_RUNNING=", (unsigned long)g_fb_thread_running);
    a7r3_log_hex("SDK_FB_READY=", 1UL);
    return 0;
}

void a7r3_focus_bracket_remove(void)
{
    int spin;
    if (!g_fb_installed)
        return;
    g_fb_stop = 1;
    g_fb_cancel = 1;
    a7r3_dsb();
    wake_fb_worker();
    for (spin = 0; spin < 150; spin++) {
        if (!g_fb_thread_running)
            break;
        a7r3_nanosleep_ms(10u);
    }
    a7r3_input_set_key_intercept_cb(NULL);
    remove_mpr_group_hooks();
    g_fb_running = 0;
    g_fb_ready = 0;
    g_fb_installed = 0;
    a7r3_dsb();
    a7r3_log_hex("SDK_FB_REMOVED=", 1UL);
}

void a7r3_focus_bracket_reset(void)
{
    g_cfg_shots_idx = 2;
    g_cfg_step_idx = 1;
    g_cfg_dir = 0;
    g_cfg_auto_return = 1;
    g_cfg_group_photos = 0; /* A7R3A: off until MPR grouping is proven */
    g_cfg_hud_sticky = 1;
    a7r3_dsb();
}

int a7r3_focus_bracket_is_ready(void)
{
    return g_fb_ready && g_fb_thread_running;
}

int a7r3_focus_bracket_is_running(void)
{
    return g_fb_running;
}

void a7r3_focus_bracket_start_or_stop(void)
{
    a7r3_log_hex("SDK_FB_EXEC_REQ=",
                 ((unsigned long)(g_fb_ready ? 1u : 0u) << 8) |
                 ((unsigned long)(g_fb_thread_running ? 1u : 0u) << 4) |
                 (unsigned long)(g_fb_running ? 1u : 0u));
    if (!g_fb_ready || !g_fb_thread_running)
        return;
    if (g_fb_running) {
        g_fb_cancel = 1;
        a7r3_dsb();
        return;
    }
    /* A view/sidebar START bypasses the menu grayout; never start while an
     * SA2 shoot-assist task is running (the lens is owned by that engine). */
    if (a7r3_shoot_assist_is_busy()) {
        a7r3_fb_toast_show("FB BUSY - STOP SA TASK", 1600u);
        return;
    }
    a7r3_fb_toast_show("FB STARTING...", 1200u);
    g_fb_start_seq++;
    wake_fb_worker();
}

int a7r3_focus_bracket_get_shots_idx(void)
{
    return g_cfg_shots_idx;
}

void a7r3_focus_bracket_set_shots_idx(int idx)
{
    g_cfg_shots_idx = clamp_idx(idx, A7R3_FB_SHOTS_COUNT);
    a7r3_dsb();
}

int a7r3_focus_bracket_get_step_idx(void)
{
    return g_cfg_step_idx;
}

void a7r3_focus_bracket_set_step_idx(int idx)
{
    g_cfg_step_idx = clamp_idx(idx, A7R3_FB_STEP_COUNT);
    a7r3_dsb();
}

int a7r3_focus_bracket_get_dir(void)
{
    return g_cfg_dir;
}

void a7r3_focus_bracket_set_dir(int dir)
{
    g_cfg_dir = clamp_idx(dir, A7R3_FB_DIR_COUNT);
    a7r3_dsb();
}

int a7r3_focus_bracket_get_auto_return(void)
{
    return g_cfg_auto_return;
}

void a7r3_focus_bracket_set_auto_return(int on)
{
    g_cfg_auto_return = on ? 1 : 0;
    a7r3_dsb();
}

int a7r3_focus_bracket_get_group_photos(void)
{
    return g_cfg_group_photos;
}

void a7r3_focus_bracket_set_group_photos(int on)
{
    g_cfg_group_photos = on ? 1 : 0;
    a7r3_dsb();
}

int a7r3_focus_bracket_get_shots_count(void)
{
    return (int)g_shots_table[clamp_idx(g_cfg_shots_idx, A7R3_FB_SHOTS_COUNT)];
}

int a7r3_focus_bracket_get_shots_count_at(int idx)
{
    return (int)g_shots_table[clamp_idx(idx, A7R3_FB_SHOTS_COUNT)];
}

int a7r3_focus_bracket_get_hud_sticky(void)
{
    return g_cfg_hud_sticky;
}

void a7r3_focus_bracket_set_hud_sticky(int on)
{
    g_cfg_hud_sticky = on ? 1 : 0;
    a7r3_dsb();
}

int a7r3_focus_bracket_get_done_count(void)
{
    return g_fb_done_count;
}

int a7r3_focus_bracket_get_total_count(void)
{
    if (g_fb_total_count > 0)
        return g_fb_total_count;
    return a7r3_focus_bracket_get_shots_count();
}
