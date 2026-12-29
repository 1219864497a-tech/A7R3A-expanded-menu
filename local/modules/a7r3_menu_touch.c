#include "a7r3_menu_touch.h"
#include "a7r3_gesture.h"
#include "a7r3_input.h"
#include "a7r3_touch_judge.h"
#include "a7r3_sys.h"

/* Verified A7R3 v3.10 viewUnified2.so RW vtable slots & targets */
#define VU2_CAUTION_WORD_OFF      0x00A6CE7CUL  /* CARRIED: was 0x00A6CD2C */

#define VU2_VIEW_SETTING_VPTR     0x008639D8UL  /* CARRIED: was 0x00863890 */
#define VU2_VIEW_SETTING_D1_SLOT  0x008639F8UL  /* VERIFIED: was 0x008638B0 */
#define VU2_VIEW_SETTING_D0_SLOT  0x008639FCUL  /* VERIFIED: was 0x008638B4 */
#define VU2_VIEW_SETTING_EV_SLOT  0x00863AC4UL  /* VERIFIED: was 0x0086397C */
#define VU2_VIEW_SETTING_D1_REAL  0x00207585UL  /* CARRIED: was 0x00207515 */
#define VU2_VIEW_SETTING_D0_REAL  0x002075F1UL  /* CARRIED: was 0x00207581 */
#define VU2_VIEW_SETTING_EV_REAL  0x00210BA1UL  /* VERIFIED: was 0x00210B31 */

#define VU2_MLT_VPTR              0x008BCB18UL  /* CARRIED: was 0x008BC9D0 */
#define VU2_MLT_NAV_SLOT          0x008BCCC8UL  /* VERIFIED: was 0x008BCB80 */
#define VU2_MLT_CAT_SLOT          0x008BCCCCUL  /* VERIFIED: was 0x008BCB84 */
#define VU2_MLT_NAV_REAL          0x0056E7CBUL  /* CARRIED: was 0x0056E69B */
#define VU2_MLT_CAT_REAL          0x0056E783UL  /* CARRIED: was 0x0056E653 */

#define VU2_CAT_VPTR              0x008BF1D0UL  /* CARRIED: was 0x008BF088 */
#define VU2_CAT_UPD_SLOT          0x008BF37CUL  /* VERIFIED: was 0x008BF234 */
#define VU2_CAT_NAV_SLOT          0x008BF380UL  /* VERIFIED: was 0x008BF238 */
#define VU2_CAT_UPD_REAL          0x0057DDF9UL  /* CARRIED: was 0x0057DCC9 */
#define VU2_CAT_NAV_REAL          0x0057D6FDUL  /* CARRIED: was 0x0057D5CD */

#define VU2_GRP_VPTR              0x008B4328UL  /* CARRIED: was 0x008B41E0 */
#define VU2_GRP_UPD_SLOT          0x008B44D4UL  /* VERIFIED: was 0x008B438C */
#define VU2_GRP_NAV_SLOT          0x008B44D8UL  /* VERIFIED: was 0x008B4390 */
#define VU2_GRP_UPD_REAL          0x0053884DUL  /* CARRIED: was 0x0053871D */
#define VU2_GRP_NAV_REAL          0x00538625UL  /* CARRIED: was 0x005384F5 */

#define VU2_BELT_VPTR             0x008B3C18UL  /* CARRIED: was 0x008B3AD0 */
#define VU2_POPUP_GET_CNT_REAL    0x0053BFC5UL  /* CARRIED: was 0x0053BE95 */
#define VU2_MLT_POPUP_OFF         0x0f7c8u
#define VU2_CAT_POPUP_OFF         0x0baa8u     /* A7R3A: categorized sub-menu */
/* PAS_MenuListPopup members, read straight out of R3A viewUnified2.so.
 * The two bytes are easy to mix up -- they are swapped in some notes:
 *   +0x630c  byte  first visible item (top).  convHltPosToItem 0x53bf4c
 *                  returns *(u8)(self+0x630c) + offset, so item = top + row.
 *   +0x630d  byte  highlight row inside the window (getHltPos 0x53bf20 ->
 *                  0x53bf14: ldrb [r0,#13]).
 *   +0x630e  byte  popup open (openMenuPopup sets 1, close clears).
 * Mixing these up makes a tap select a row that is off by the scroll offset. */
#define VU2_POPUP_TOP_REL         0x630cu
#define VU2_POPUP_HLT_REL         0x630du
#define VU2_POPUP_OPEN_REL        0x630eu
#define VU2_POPUP_ROWS            6

/* crash breadcrumb: the last hook entered is logged by the SIGSEGV handler */
extern volatile unsigned long g_a7r3a_mark;
#define MT_MARK(v) do { g_a7r3a_mark = (v); a7r3_dsb(); } while (0)

/* Verified A7R3 v3.10 viewUnified7.so (White Balance dedicated page) */
#define VU7_VIEW_WB_VPTR          0x0007DD10UL  /* CARRIED: was 0x0007DD10 */
#define VU7_VIEW_WB_D1_SLOT       0x0007DD30UL  /* CARRIED: was 0x0007DD30 */
#define VU7_VIEW_WB_D0_SLOT       0x0007DD34UL  /* CARRIED: was 0x0007DD34 */
#define VU7_VIEW_WB_EV_SLOT       0x0007DDFCUL  /* CARRIED: was 0x0007DDFC */
#define VU7_VIEW_WB_D1_REAL       0x0002A6F9UL  /* CARRIED: was 0x0002A6F9 */
#define VU7_VIEW_WB_D0_REAL       0x0002A741UL  /* CARRIED: was 0x0002A741 */
#define VU7_VIEW_WB_EV_REAL       0x0002D851UL  /* CARRIED: was 0x0002D851 */

/* Verified A7R3A viewUnified4.so (Fn Menu class ViewFnMenu).
 * Resolved by tools/resolve_table.py from this camera's own ELF:
 *   VPTR   <- _ZTV10ViewFnMenu + 8 (ViewFnMenu ctor 0x18B2FC stores it; the
 *             RTTI header at 0x294118 names it and the secondary vptr +0x180
 *             is stored at obj+0x28, matching the sub r0,#0x28 adjustor thunk)
 *   slots  <- relative-reloc slot, target in RX, word == REAL
 *   REALs  <- read back from the slot (ACT/EV also carry their TBH dispatcher) */
#define VU4_VIEW_FN_VPTR          0x00294120UL
#define VU4_VIEW_FN_D1_SLOT       0x00294140UL  /* +0x020 */
#define VU4_VIEW_FN_D0_SLOT       0x00294144UL  /* +0x024 */
#define VU4_VIEW_FN_EV_SLOT       0x0029420CUL  /* +0x0ec */
#define VU4_VIEW_FN_ACT_SLOT      0x00294218UL  /* +0x0f8 */
#define VU4_VIEW_FN_D1_REAL       0x001895F1UL  /* Thumb */
#define VU4_VIEW_FN_D0_REAL       0x0018966DUL  /* Thumb */
#define VU4_VIEW_FN_EV_REAL       0x0018FB61UL  /* Thumb */
#define VU4_VIEW_FN_ACT_REAL      0x0019447BUL  /* Thumb */
#define VU4_FN_CHECKER1_REAL      0x0018BD13UL  /* Thumb */
#define VU4_FN_UNHLT_REAL         0x0018BEF5UL  /* Thumb */
#define VU4_FN_OPEN_UPP_REAL      0x00192091UL  /* Thumb */
#define VU4_FN_UPD_ARW_REAL       0x0018CCF5UL  /* Thumb */

/* Verified A7R3A viewUnified2.so PAS_MenuSelectBeltFn helpers (exact dynsym) */
#define VU2_BELTFN_GET_ID_REAL    0x00554F87UL  /* Thumb */
#define VU2_BELTFN_GET_ID1_REAL   0x00554FADUL  /* Thumb */
#define VU2_BELTFN_STOP_AN_REAL   0x0055569DUL  /* Thumb */

struct mlt_nav_out {
    int cat;
    int page;
    int row;
    int pad;
    uint8_t ok;
    uint8_t pad2[3];
};

struct sub_nav_out {
    int page;
    int row;
    int pad;
    uint8_t ok;
    uint8_t pad2[3];
};

typedef void *(*view_dtor_fn)(void *self);
typedef int   (*view_event_fn)(void *self, void *ev, void *arg);
typedef struct mlt_nav_out *(*mlt_nav_fn)(struct mlt_nav_out *out, void *self, int dir);
typedef struct mlt_nav_out *(*mlt_cat_fn)(struct mlt_nav_out *out, void *self);
typedef int   (*wgt_upd_fn)(void *self);
typedef struct sub_nav_out *(*sub_nav_fn)(struct sub_nav_out *out, void *self, int dir);
typedef int   (*popup_cnt_fn)(void *popup_sub);
/* Fn belt (ViewFnMenu) call shapes, taken from upstream v3.10 */
typedef int   (*view_action_fn)(void *self, int action_id, void *arg);
typedef int   (*fn_checker_fn)(void *self);
typedef void  (*fn_void_fn)(void *self);
typedef int   (*beltfn_get_id_fn)(void *belt, int belt_id);
typedef void  (*beltfn_stop_fn)(void *belt);

enum {
    FN_CMD_NONE = 0,
    FN_CMD_SELECT_OPEN = 1,
    FN_CMD_DIAL_CCW = 2,
    FN_CMD_DIAL_CW = 3
};

struct slot_hook {
    volatile unsigned long *slot;
    unsigned long orig;
};

static int g_mt_installed;
static int g_wb_hooked;
static volatile int g_menu_touch_enabled;
static unsigned long g_vu2_base;
static unsigned long g_vu7_base;

/* Saved RW vtable slots for atomic uninstall */
static struct slot_hook g_hk_vsm_d1, g_hk_vsm_d0, g_hk_vsm_ev;
static struct slot_hook g_hk_mlt_nav, g_hk_mlt_cat;
static struct slot_hook g_hk_cat_upd, g_hk_cat_nav;
static struct slot_hook g_hk_grp_upd, g_hk_grp_nav;
static struct slot_hook g_hk_wb_d1, g_hk_wb_d0, g_hk_wb_ev;
static struct slot_hook g_hk_fn_d1, g_hk_fn_d0, g_hk_fn_ev, g_hk_fn_act;

static view_dtor_fn  g_real_vsm_d1, g_real_vsm_d0;
static view_event_fn g_real_vsm_ev;
static mlt_nav_fn    g_real_mlt_nav;
static mlt_cat_fn    g_real_mlt_cat;
static wgt_upd_fn    g_real_cat_upd, g_real_grp_upd;
static sub_nav_fn    g_real_cat_nav, g_real_grp_nav;
static view_dtor_fn  g_real_wb_d1, g_real_wb_d0;
static view_event_fn g_real_wb_ev;
static popup_cnt_fn  g_popup_get_cnt;

/* Fn belt (live-view 2x6 tile strip, viewUnified4 ViewFnMenu) */
static int g_fn_hooked;
static unsigned long g_vu4_base;
static view_dtor_fn   g_real_fn_d1, g_real_fn_d0;
static view_event_fn  g_real_fn_ev;
static view_action_fn g_real_fn_action;
static fn_checker_fn  g_fn_checker1;
static fn_void_fn     g_fn_unhighlight;
static fn_void_fn     g_fn_open_upper;
static fn_void_fn     g_fn_update_arrows;
static beltfn_get_id_fn g_beltfn_get_id;
static beltfn_get_id_fn g_beltfn_get_id1;
static beltfn_stop_fn   g_beltfn_stop_anim;
static volatile int g_fn_req_cmd;
static volatile int g_fn_req_tile = -1;
static volatile unsigned g_fn_hits;

/* Live Sony UI instance trackers (updated synchronously on Sony's UI thread) */
static void *volatile g_cur_setting_view;
static void *volatile g_cur_mlt;
static void *volatile g_cur_cat_wgt;
static void *volatile g_cur_grp_wgt;
static void *volatile g_cur_wb_view;
static void *volatile g_cur_fn_view;
static volatile int g_cur_mlt_row_cnt = -1;
static volatile int g_cur_popup_cnt = -1;

/* One-shot target overrides for 1-step native row / category jumps */
static volatile int g_req_mlt_cat;      /* 1..7, 0 = inactive */
static volatile int g_req_mlt_row = -1; /* 0..5, -1 = inactive */
static volatile int g_req_grp_row = -1; /* 0..5, -1 = inactive */

/* Diagnostics & bounce filter */
static volatile unsigned g_mt_taps;
static volatile unsigned g_mt_actions;
static unsigned g_last_mt_taps;
static unsigned g_last_mt_actions;
static unsigned g_last_tap_ms;
static int g_last_tap_x = -999;
static int g_last_tap_y = -999;

/* =========================================================================
 * Hook Helpers (Validate RW GOT/vtable slot before writing & restore cleanly)
 * ========================================================================= */

static int hook_vtable_slot(unsigned long mod_base, unsigned long slot_off,
                            unsigned long expected_off, struct slot_hook *rec,
                            void *hook_fn, void **out_real)
{
    volatile unsigned long *slot = (volatile unsigned long *)(mod_base + slot_off);
    unsigned long expected = mod_base + expected_off;
    if (!a7r3_pm_writable((const void *)slot, 4u))
        return -1;
    if (*slot != expected)
        return -2;
    rec->orig = *slot;
    rec->slot = slot;
    if (out_real)
        *out_real = (void *)(uintptr_t)expected;
    a7r3_dsb();
    *slot = (unsigned long)(uintptr_t)hook_fn;
    a7r3_dsb();
    return 0;
}

static void unhook_vtable_slot(struct slot_hook *rec)
{
    if (rec->slot && a7r3_pm_writable((const void *)rec->slot, 4u)) {
        *rec->slot = rec->orig;
        a7r3_dsb();
    }
    rec->slot = NULL;
    rec->orig = 0UL;
}

static void clear_setting_refs(void *self)
{
    if (g_cur_setting_view == self) {
        g_cur_setting_view = NULL;
        g_cur_mlt = NULL;
        g_cur_cat_wgt = NULL;
        g_cur_grp_wgt = NULL;
        g_cur_mlt_row_cnt = -1;
        g_cur_popup_cnt = -1;
        g_req_mlt_cat = 0;
        g_req_mlt_row = -1;
        g_req_grp_row = -1;
        a7r3_dsb();
    }
}

/* =========================================================================
 * Sony UI Thread Hooks (Lifecycle Tracking & 1-Step Target Computation)
 * ========================================================================= */

__attribute__((noinline))
static void *hook_vsm_d1(void *self)
{
    clear_setting_refs(self);
    return g_real_vsm_d1(self);
}

__attribute__((noinline))
static void *hook_vsm_d0(void *self)
{
    clear_setting_refs(self);
    return g_real_vsm_d0(self);
}

__attribute__((noinline))
static int hook_vsm_ev(void *self, void *ev, void *arg)
{
    int rc;
    MT_MARK(0x21);
    g_cur_setting_view = self;
    a7r3_dsb();
    rc = g_real_vsm_ev(self, ev, arg);
    if (self && a7r3_pm_readable(self, 0x148u)) {
        const uint8_t *vp = (const uint8_t *)self;
        int state = *(const int *)(vp + 0x04u);
        int level = *(const int *)(vp + 0x130u);
        const uint8_t *popup = NULL;

        if (state == 1 && level == 2) {
            const uint8_t *mlt = (const uint8_t *)g_cur_mlt;
            if (mlt &&
                a7r3_pm_readable(mlt, VU2_MLT_POPUP_OFF + VU2_POPUP_OPEN_REL + 8u) &&
                *(const unsigned long *)mlt == (g_vu2_base + VU2_MLT_VPTR))
                popup = mlt + VU2_MLT_POPUP_OFF;
        } else if (state == 5 && level == 4) {
            /* A7R3A: categorized sub-menu popup hangs off the cat widget. */
            const uint8_t *cat = (const uint8_t *)g_cur_cat_wgt;
            if (cat &&
                a7r3_pm_readable(cat, VU2_CAT_POPUP_OFF + VU2_POPUP_OPEN_REL + 8u) &&
                *(const unsigned long *)cat == (g_vu2_base + VU2_CAT_VPTR))
                popup = cat + VU2_CAT_POPUP_OFF;
        }

        if (popup && g_popup_get_cnt && state == 1 &&
            *(const uint8_t *)(popup + VU2_POPUP_OPEN_REL) == 1u) {
            /* Only the proven mlt popup is counted.  Calling the counter on the
             * categorized (cat) popup has never been proven on this body, and a
             * wrong function pointer there would crash; the hit-test still works
             * without a count (bounds check is simply skipped). */
            int cnt = g_popup_get_cnt((void *)(uintptr_t)popup);
            if (cnt >= 1 && cnt <= 64)
                g_cur_popup_cnt = cnt;
        } else {
            g_cur_popup_cnt = -1;
        }
    }
    return rc;
}

__attribute__((noinline))
static struct mlt_nav_out *hook_mlt_nav(struct mlt_nav_out *out, void *self, int dir)
{
    struct mlt_nav_out *ret = g_real_mlt_nav(out, self, dir);
    int want = g_req_mlt_row;
    if (want >= 0 && want <= 5 && ret && self) {
        ret->cat  = *(const int *)((const uint8_t *)self + 0x1d4u);
        ret->page = *(const int *)((const uint8_t *)self + 0x1d8u);
        ret->row  = want;
        ret->ok   = 1u;
        *((uint8_t *)self + 0x1bcu) = 0u;
        g_req_mlt_row = -1;
        a7r3_dsb();
    }
    return ret;
}

__attribute__((noinline))
static struct mlt_nav_out *hook_mlt_cat(struct mlt_nav_out *out, void *self)
{
    struct mlt_nav_out *ret = g_real_mlt_cat(out, self);
    int want = g_req_mlt_cat;
    if (want >= 1 && want <= 7 && ret && self) {
        ret->cat  = want;
        ret->page = 1;
        ret->row  = -1;
        ret->ok   = 1u;
        *((uint8_t *)self + 0x1e4u) = 0u;
        g_req_mlt_cat = 0;
        a7r3_dsb();
    }
    return ret;
}

__attribute__((noinline))
static int hook_cat_upd(void *self)
{
    MT_MARK(0x22);
    g_cur_cat_wgt = self;
    a7r3_dsb();
    return g_real_cat_upd(self);
}

__attribute__((noinline))
static struct sub_nav_out *hook_cat_nav(struct sub_nav_out *out, void *self, int dir)
{
    /* Passthrough: row selection is driven by real key clicks in
     * handle_custom_cat_step, so this hook must not rewrite the result. */
    MT_MARK(0x23);
    return g_real_cat_nav(out, self, dir);
}

__attribute__((noinline))
static int hook_grp_upd(void *self)
{
    g_cur_grp_wgt = self;
    a7r3_dsb();
    return g_real_grp_upd(self);
}

__attribute__((noinline))
static struct sub_nav_out *hook_grp_nav(struct sub_nav_out *out, void *self, int dir)
{
    struct sub_nav_out *ret = g_real_grp_nav(out, self, dir);
    int want = g_req_grp_row;
    if (want >= 0 && want <= 5 && ret && self) {
        ret->page = *(const int *)((const uint8_t *)self + 0x1c8u);
        ret->row  = want;
        ret->ok   = 1u;
        *((uint8_t *)self + 0x1d8u) = 0u;
        g_req_grp_row = -1;
        a7r3_dsb();
    }
    return ret;
}

__attribute__((noinline))
static void *hook_wb_d1(void *self)
{
    if (g_cur_wb_view == self) {
        g_cur_wb_view = NULL;
        a7r3_dsb();
    }
    return g_real_wb_d1(self);
}

__attribute__((noinline))
static void *hook_wb_d0(void *self)
{
    if (g_cur_wb_view == self) {
        g_cur_wb_view = NULL;
        a7r3_dsb();
    }
    return g_real_wb_d0(self);
}

__attribute__((noinline))
static int hook_wb_ev(void *self, void *ev, void *arg)
{
    g_cur_wb_view = self;
    a7r3_dsb();
    return g_real_wb_ev(self, ev, arg);
}

static void try_hook_wb(void)
{
    unsigned long wb_base;
    if (g_wb_hooked)
        return;
    wb_base = a7r3_mod_base("/viewUnified7.so");
    if (!wb_base)
        return;
    if (hook_vtable_slot(wb_base, VU7_VIEW_WB_D1_SLOT, VU7_VIEW_WB_D1_REAL,
                         &g_hk_wb_d1, (void *)&hook_wb_d1, (void **)&g_real_wb_d1) != 0 ||
        hook_vtable_slot(wb_base, VU7_VIEW_WB_D0_SLOT, VU7_VIEW_WB_D0_REAL,
                         &g_hk_wb_d0, (void *)&hook_wb_d0, (void **)&g_real_wb_d0) != 0 ||
        hook_vtable_slot(wb_base, VU7_VIEW_WB_EV_SLOT, VU7_VIEW_WB_EV_REAL,
                         &g_hk_wb_ev, (void *)&hook_wb_ev, (void **)&g_real_wb_ev) != 0) {
        unhook_vtable_slot(&g_hk_wb_d1);
        unhook_vtable_slot(&g_hk_wb_d0);
        unhook_vtable_slot(&g_hk_wb_ev);
        return;
    }
    g_vu7_base = wb_base;
    g_wb_hooked = 1;
    a7r3_log_hex("SDK_MTOUCH_WB_HOOK=", 1UL);
}

/* =========================================================================
 * Screenshot-Calibrated Hit Testing & Safe State-Guarded Input Dispatch
 *
 * Calibrated directly on A7R3 native 640x480 screenshots (old-menu-native.png):
 *  - Tab strip divider bottom: y=64; 7 tabs @ x=17,103,189,275,361,447,533 (w=91)
 *  - Title/page bar: y=65..124; left arrow area x=12..220, right/page area x=420..635
 *  - Main 6 rows: x=17..622, y=125..429 (50.8px pitch; row 1 box y=177..222)
 *  - Level-2 popup: outer [49, 21, 592, 456], inner rows x=97..544, y=91..396 (51px)
 *  - Custom-Key Function Assignment (state 6): side cols x<87 / x>=554, center 87..554
 *  - White Balance belt: x=0..114, y=51..386 (5 slots x 67px; center slot = 2)
 * ========================================================================= */

static int setting_view_valid(const uint8_t **out_vp)
{
    const void *v = g_cur_setting_view;
    if (!v || !a7r3_pm_readable(v, 0x148u))
        return 0;
    if (*(const unsigned long *)v != (g_vu2_base + VU2_VIEW_SETTING_VPTR))
        return 0;
    *out_vp = (const uint8_t *)v;
    return 1;
}

static int caution_active(void)
{
    const unsigned *p;
    if (!g_vu2_base)
        return 0;
    p = (const unsigned *)(g_vu2_base + VU2_CAUTION_WORD_OFF);
    if (!a7r3_pm_readable(p, 4u))
        return 0;
    return ((*p) & 0x4000u) != 0u;
}

static void drain_taps(void)
{
    int dx, dy;
    while (a7r3_input_poll_touch_tap(&dx, &dy)) {
    }
}

static int wait_int_eq(const volatile int *addr, int target, unsigned timeout_ms)
{
    unsigned start = a7r3_now_ms();
    while ((unsigned)(a7r3_now_ms() - start) < timeout_ms) {
        if (*addr == target)
            return 1;
        a7r3_nanosleep_ms(10u);
    }
    return (*addr == target);
}

/* touchfix candidate31: one MENU press, held 60 ms, then wait for the visible
 * menu state to change.  Never automatically press MENU again: the first press
 * may just be slow, and a second one would step back two levels. */
static void send_menu_back_and_wait(const uint8_t *vsm)
{
    unsigned start;
    int old_state = -1, old_level = -1, old_cat = -1, old_page = -1, old_row = -1;

    if (vsm && a7r3_pm_readable(vsm, 0x148u)) {
        old_state = *(const int *)(vsm + 0x04u);
        old_level = *(const int *)(vsm + 0x130u);
        old_cat = *(const int *)(vsm + 0x134u);
        old_page = *(const int *)(vsm + 0x138u);
        old_row = *(const int *)(vsm + 0x13cu);
    }
    a7r3_input_send_key_click(A7R3_KEY_MENU, 60u);
    if (!vsm) {
        a7r3_log_hex("SDK_MTOUCH_BACK_RX=", 1UL);
        return;
    }

    start = a7r3_now_ms();
    while ((unsigned)(a7r3_now_ms() - start) < 500u) {
        const uint8_t *cur = NULL;
        if (!setting_view_valid(&cur) || cur != vsm ||
            *(const int *)(cur + 0x04u) != old_state ||
            *(const int *)(cur + 0x130u) != old_level ||
            *(const int *)(cur + 0x134u) != old_cat ||
            *(const int *)(cur + 0x138u) != old_page ||
            *(const int *)(cur + 0x13cu) != old_row) {
            a7r3_log_hex("SDK_MTOUCH_BACK_RX=", 1UL);
            return;
        }
        a7r3_nanosleep_ms(10u);
    }
    a7r3_log_hex("SDK_MTOUCH_BACK_NOEFFECT=", 1UL);
}

/* =========================================================================
 * Fn belt (ViewFnMenu): live-view 2x6 tile touch selection
 *
 * Ported from upstream v3.10 (commit 84d19d1) and re-anchored to A7R3A through
 * tools/resolve_table.py.  This is an appended block: the settings-menu logic
 * above/below is not modified -- the tick loop only routes a tap here when the
 * native settings menu is not the active view.
 * ========================================================================= */

static void clear_fn_refs(void *self)
{
    if (g_cur_fn_view == self) {
        g_cur_fn_view = NULL;
        g_fn_req_cmd = FN_CMD_NONE;
        g_fn_req_tile = -1;
        a7r3_dsb();
    }
}

/* Upper-half label sync: the native select body does the same lookup
 * (mgr vt[0x24] by item_id) before opening the upper panel. */
static void fn_sync_upper_label(void *self, int item_id)
{
    uint8_t *vp = (uint8_t *)self;
    void *belt = *(void *const *)(vp + 0x148u);
    void *mgr  = *(void *const *)(vp + 0x130u);
    uint32_t belt_id = *(const uint32_t *)(vp + 0x1c4u);
    int menu_id = -1;
    void *node = NULL;
    void *label_node = NULL;
    const unsigned long *vt;

    if (!belt || !mgr || item_id == 0x09 || item_id == 0x0b || item_id == 0x4f)
        return;
    if (!a7r3_pm_readable(mgr, 4u))
        return;

    if (belt_id == 0u && g_beltfn_get_id)
        menu_id = g_beltfn_get_id(belt, 0);
    else if (belt_id == 1u && g_beltfn_get_id1)
        menu_id = g_beltfn_get_id1(belt, 1);
    if (menu_id < 0)
        return;

    vt = *(const unsigned long *const *)mgr;
    if (!a7r3_pm_readable(vt, 0x30u))
        return;
    {
        typedef void (*get_node_fn)(void *, int, void **);
        ((get_node_fn)(uintptr_t)vt[0x24u / 4u])(mgr, item_id, &node);
    }
    if (!node || !a7r3_pm_readable(node, 4u))
        return;

    vt = *(const unsigned long *const *)node;
    if (!a7r3_pm_readable(vt, 0xb0u))
        return;
    {
        typedef int (*has_sub_fn)(void *);
        if (((has_sub_fn)(uintptr_t)vt[0xacu / 4u])(node) != 0) {
            typedef void (*get_sub_fn)(void *, int, void **);
            ((get_sub_fn)(uintptr_t)vt[0x24u / 4u])(node, menu_id, &label_node);
        } else {
            label_node = node;
        }
    }
    if (!label_node || !a7r3_pm_readable(label_node, 4u))
        return;

    vt = *(const unsigned long *const *)label_node;
    if (!a7r3_pm_readable(vt, 0x84u))
        return;
    {
        typedef void (*get_str_fn)(void *, int, uint32_t *);
        uint32_t str_id = *(const uint32_t *)(vp + 0x378u);
        ((get_str_fn)(uintptr_t)vt[0x80u / 4u])(label_node, 0, &str_id);
        *(uint32_t *)(vp + 0x378u) = str_id;
    }
}

__attribute__((noinline))
static void *hook_fn_d1(void *self)
{
    MT_MARK(0x51);
    clear_fn_refs(self);
    return g_real_fn_d1(self);
}

__attribute__((noinline))
static void *hook_fn_d0(void *self)
{
    MT_MARK(0x52);
    clear_fn_refs(self);
    return g_real_fn_d0(self);
}

__attribute__((noinline))
static int hook_fn_ev(void *self, void *ev, void *arg)
{
    MT_MARK(0x53);
    g_cur_fn_view = self;
    a7r3_dsb();
    return g_real_fn_ev(self, ev, arg);
}

/* The tap itself is executed here: the native belt only moves on an action id
 * driven by the firmware's own key/rear-dial handling, so the hook synthesises
 * action 0x00 for "select + open" and 0x07/0x08 for the two dial directions. */
__attribute__((noinline))
static int hook_fn_action(void *self, int action_id, void *arg)
{
    MT_MARK(0x54);
    g_cur_fn_view = self;
    a7r3_dsb();

    if (action_id == 0x00 && g_fn_req_cmd != FN_CMD_NONE) {
        int cmd = g_fn_req_cmd;
        int target = g_fn_req_tile;
        g_fn_req_cmd = FN_CMD_NONE;
        g_fn_req_tile = -1;
        a7r3_dsb();

        if (!self || !a7r3_pm_readable(self, 0x398u) ||
            *(const int *)((const uint8_t *)self + 0x04u) != 2)
            return 0;

        if (cmd == FN_CMD_DIAL_CCW || cmd == FN_CMD_DIAL_CW) {
            if (!g_fn_checker1 || g_fn_checker1(self) == 0) {
                const uint8_t *vp = (const uint8_t *)self;
                int cur_tile = *(const int *)(vp + 0x14cu);
                int item_id = (cur_tile >= 0 && cur_tile < 12)
                    ? *(const int *)(vp + 0x298u + (unsigned)cur_tile * 8u)
                    : -1;
                int is_scale = (item_id == 0x09 || item_id == 0x0b || item_id == 0x4f);
                int act = is_scale
                    ? ((cmd == FN_CMD_DIAL_CW) ? 0x08 : 0x07)
                    : ((cmd == FN_CMD_DIAL_CW) ? 0x07 : 0x08);
                return g_real_fn_action(self, act, arg);
            }
            return 0;
        }

        if (cmd == FN_CMD_SELECT_OPEN && target >= 0 && target < 12) {
            uint8_t *vp = (uint8_t *)self;
            int item_id = *(const int *)(vp + 0x298u + (unsigned)target * 8u);
            int cur_tile;

            if (item_id == -0xe1)
                return 0;

            cur_tile = *(const int *)(vp + 0x14cu);
            if (cur_tile != target) {
                if (*(const int *)(vp + 0x1c4u) <= 1 && *(vp + 0x1f1u) == 0u) {
                    void *belt = *(void *const *)(vp + 0x148u);
                    if (belt && g_beltfn_stop_anim)
                        g_beltfn_stop_anim(belt);
                    *(vp + 0x1f1u) = 1u;
                }
                if (g_fn_unhighlight)
                    g_fn_unhighlight(self);
                *(int *)(vp + 0x14cu) = (target + 1) % 12;
                a7r3_dsb();
                (void)g_real_fn_action(self, 0x00, arg);
                cur_tile = *(const int *)(vp + 0x14cu);
                if (cur_tile >= 0 && cur_tile < 12)
                    item_id = *(const int *)(vp + 0x298u + (unsigned)cur_tile * 8u);
            } else if (*(const int *)(vp + 0x360u) == 2) {
                return 0;
            }

            if (*(vp + 0x37cu) == 0u && *(vp + 0x1f3u) == 0u &&
                item_id != 0x18 && item_id != 0x27 &&
                (!g_fn_checker1 || g_fn_checker1(self) == 0) &&
                g_fn_open_upper && g_fn_update_arrows) {
                *(int *)(vp + 0x360u) = 2;
                *(int *)(vp + 0x1c4u) = 0;
                *(int *)(vp + 0x1fcu) = item_id;
                fn_sync_upper_label(self, item_id);
                g_fn_open_upper(self);
                g_fn_update_arrows(self);
                *(vp + 0x1f2u) = 0u;
                *(vp + 0x1f1u) = 1u;
                a7r3_dsb();
            }
            return 0;
        }
    }

    return g_real_fn_action(self, action_id, arg);
}

static int fn_view_valid(const uint8_t **out_vp)
{
    const void *v = g_cur_fn_view;
    if (!g_fn_hooked || !v || !a7r3_pm_readable(v, 0x398u))
        return 0;
    if (*(const unsigned long *)v != (g_vu4_base + VU4_VIEW_FN_VPTR))
        return 0;
    if (*(const int *)((const uint8_t *)v + 0x04u) != 2)
        return 0;
    if (out_vp)
        *out_vp = (const uint8_t *)v;
    return 1;
}

/* fail-closed: no /viewUnified4.so, or any slot not exactly what the table
 * says -> the Fn feature stays off and the existing menu touch is untouched. */
static int try_hook_fn(void)
{
    unsigned long fn_base;
    static int no_vu4_logged;

    if (g_fn_hooked)
        return 0;
    fn_base = a7r3_mod_base("/viewUnified4.so");
    if (!fn_base) {
        if (!no_vu4_logged) {
            no_vu4_logged = 1;      /* the tick polls every 250 ms; log once */
            a7r3_log_str("SDK_FNTOUCH_NO_VU4\n");
        }
        return -1;
    }
    if (hook_vtable_slot(fn_base, VU4_VIEW_FN_D1_SLOT, VU4_VIEW_FN_D1_REAL,
                         &g_hk_fn_d1, (void *)&hook_fn_d1, (void **)&g_real_fn_d1) != 0 ||
        hook_vtable_slot(fn_base, VU4_VIEW_FN_D0_SLOT, VU4_VIEW_FN_D0_REAL,
                         &g_hk_fn_d0, (void *)&hook_fn_d0, (void **)&g_real_fn_d0) != 0 ||
        hook_vtable_slot(fn_base, VU4_VIEW_FN_EV_SLOT, VU4_VIEW_FN_EV_REAL,
                         &g_hk_fn_ev, (void *)&hook_fn_ev, (void **)&g_real_fn_ev) != 0 ||
        hook_vtable_slot(fn_base, VU4_VIEW_FN_ACT_SLOT, VU4_VIEW_FN_ACT_REAL,
                         &g_hk_fn_act, (void *)&hook_fn_action, (void **)&g_real_fn_action) != 0) {
        unhook_vtable_slot(&g_hk_fn_d1);
        unhook_vtable_slot(&g_hk_fn_d0);
        unhook_vtable_slot(&g_hk_fn_ev);
        unhook_vtable_slot(&g_hk_fn_act);
        a7r3_log_str("SDK_FNTOUCH_MISMATCH\n");
        return -1;
    }
    g_fn_checker1      = (fn_checker_fn)(uintptr_t)(fn_base + VU4_FN_CHECKER1_REAL);
    g_fn_unhighlight   = (fn_void_fn)(uintptr_t)(fn_base + VU4_FN_UNHLT_REAL);
    g_fn_open_upper    = (fn_void_fn)(uintptr_t)(fn_base + VU4_FN_OPEN_UPP_REAL);
    g_fn_update_arrows = (fn_void_fn)(uintptr_t)(fn_base + VU4_FN_UPD_ARW_REAL);
    g_beltfn_get_id    = (beltfn_get_id_fn)(uintptr_t)(g_vu2_base + VU2_BELTFN_GET_ID_REAL);
    g_beltfn_get_id1   = (beltfn_get_id_fn)(uintptr_t)(g_vu2_base + VU2_BELTFN_GET_ID1_REAL);
    g_beltfn_stop_anim = (beltfn_stop_fn)(uintptr_t)(g_vu2_base + VU2_BELTFN_STOP_AN_REAL);
    g_vu4_base = fn_base;
    g_fn_hooked = 1;
    a7r3_log_hex("SDK_FNTOUCH_HOOK=", 1UL);
    return 0;
}

/* Calibrated on the upstream viewFnMenu.uxc layout (640x480):
 * row 0 y=304..366, row 1 y=367..428, six 107px columns, item ids at
 * fn+0x298 with an 8-byte stride, -0xE1 = empty tile.  The stride/base/empty
 * marker are also visible in the native select body at 0x1942C6. */
static int handle_fn_tap(const uint8_t *fn, int x, int y)
{
    int row, col, target, item_id;

    if (!fn || x < 0 || x >= 640 || y < 304 || y >= 429)
        return 0;

    row = (y < 367) ? 0 : 1;
    col = x / 107;
    if (col < 0)
        col = 0;
    else if (col > 5)
        col = 5;
    target = row * 6 + col;

    item_id = *(const int *)(fn + 0x298u + (unsigned)target * 8u);
    if (item_id == -0xe1)
        return 0;

    g_fn_req_tile = target;
    g_fn_req_cmd = FN_CMD_SELECT_OPEN;
    a7r3_dsb();
    a7r3_input_send_key_click(A7R3_KEY_LEFT, 15u);
    if (!wait_int_eq(&g_fn_req_cmd, FN_CMD_NONE, 180u)) {
        g_fn_req_cmd = FN_CMD_NONE;
        g_fn_req_tile = -1;
        a7r3_dsb();
        return 0;
    }
    return 1;
}

/* 1 = the Fn upper panel has been opened out of the tile strip (+0x360 == 2/3).
 * Note this is NOT "the tile strip is visible": while the strip is on screen
 * +0x360 is 1.  The tap path uses fn_view_valid() instead; this query exists for
 * the rear-dial gesture (A5) and for diagnostics. */
int a7r3_menu_touch_fn_belt_open(void)
{
    const uint8_t *fn = NULL;
    int sub;

    if (!g_mt_installed || !g_menu_touch_enabled || caution_active())
        return 0;
    if (!fn_view_valid(&fn))
        return 0;
    sub = *(const int *)(fn + 0x360u);
    return (sub == 2 || sub == 3) ? 1 : 0;
}

/* Any Fn view is open: the 2x6 tile strip AND either upper-panel state.
 * Gesture module uses this for swipe-down-to-close (fn_belt_open alone
 * intentionally excludes the tile strip). */
int a7r3_menu_touch_fn_open(void)
{
    const uint8_t *fn = NULL;
    if (!g_mt_installed || !g_menu_touch_enabled || caution_active())
        return 0;
    return fn_view_valid(&fn);
}

/* White-balance picker view is open. Gesture module uses this to suppress
 * the vertical Fn gesture while WB is being operated. */
int a7r3_menu_touch_wb_open(void)
{
    return (g_wb_hooked && g_cur_wb_view != NULL) ? 1 : 0;
}

int a7r3_menu_touch_fn_dial_step(int dir)
{
    if (!a7r3_menu_touch_fn_belt_open())
        return 0;
    g_fn_req_cmd = (dir > 0) ? FN_CMD_DIAL_CW : FN_CMD_DIAL_CCW;
    a7r3_dsb();
    a7r3_input_send_key_click(A7R3_KEY_LEFT, 12u);
    if (!wait_int_eq(&g_fn_req_cmd, FN_CMD_NONE, 120u)) {
        g_fn_req_cmd = FN_CMD_NONE;
        a7r3_dsb();
        return 0;
    }
    return 1;
}

int a7r3_menu_touch_fn_hooked(void) { return g_fn_hooked; }
unsigned a7r3_menu_touch_fn_hits(void) { return g_fn_hits; }

/* One-line-per-second diagnostic for the STAT block: the pointer proves the EV
 * hook fired; STATE (+0x04) gates fn_view_valid(); SUB (+0x360) gates
 * fn_belt_open().  Silent once the hooks are in and no Fn view is up. */
void a7r3_menu_touch_fn_report(void)
{
    const void *v = g_cur_fn_view;

    if (!v && g_fn_hooked)
        return;
    a7r3_log_hex("SDK_FNTOUCH_VIEW=", (unsigned long)(uintptr_t)v);
    if (!v || !a7r3_pm_readable(v, 0x398u))
        return;
    a7r3_log_hex("SDK_FNTOUCH_STATE=",
                 (unsigned long)*(const int *)((const uint8_t *)v + 0x04u));
    a7r3_log_hex("SDK_FNTOUCH_SUB=",
                 (unsigned long)*(const int *)((const uint8_t *)v + 0x360u));
    a7r3_log_hex("SDK_FNTOUCH_VALID=", (unsigned long)fn_view_valid(NULL));
}

static int is_bottom_right_back(int x, int y)
{
    /* touchfix candidate31: 120x50 corner only (x=520..639, y=430..479).
     * Older 160px-wide corner covered controls/text near the bottom-right of
     * the deepest menu page. */
    return (x >= 520 && x < 640 && y >= 430 && y < 480);
}

static int popup_cur_item(const uint8_t *popup)
{
    return (int)*(const volatile uint8_t *)(popup + VU2_POPUP_TOP_REL) +
           (int)*(const volatile uint8_t *)(popup + VU2_POPUP_HLT_REL);
}

static int wait_popup_item_eq(const uint8_t *popup, int target, unsigned timeout_ms)
{
    unsigned start = a7r3_now_ms();
    while ((unsigned)(a7r3_now_ms() - start) < timeout_ms) {
        if (popup_cur_item(popup) == target)
            return 1;
        a7r3_nanosleep_ms(10u);
    }
    return (popup_cur_item(popup) == target);
}

/* A7R3A: page a level-2 popup without selecting anything.
 * The firmware list scrolls only when the highlight moves, so one swipe is a
 * burst of UP/DOWN clicks (no ENTER).  Returns the number of rows moved. */
static int popup_scroll(const uint8_t *vsm, const uint8_t *popup,
                        int expect_state, int expect_level, int dir, int rows)
{
    int cur, done = 0, cnt = -1;

    if (!popup || rows <= 0 || rows > 6)
        return 0;
    cur = popup_cur_item(popup);
    /* The list WRAPS at the ends: one DOWN at the last item jumps back to the
     * first, which used to steal the highlight when a 6-row burst ran past the
     * end.  Read the item count first and never click past the last/first row. */
    if (g_popup_get_cnt && expect_state == 1 &&
        *(const volatile uint8_t *)(popup + VU2_POPUP_OPEN_REL) == 1u) {
        int c = g_popup_get_cnt((void *)(uintptr_t)popup);
        if (c >= 1 && c <= 1024)
            cnt = c;
    }
    while (done < rows) {
        int next_expect;
        unsigned key;

        if (*(const volatile int *)(vsm + 0x04u) != expect_state ||
            *(const volatile int *)(vsm + 0x130u) != expect_level ||
            *(const volatile uint8_t *)(popup + VU2_POPUP_OPEN_REL) != 1u ||
            caution_active())
            break;
        next_expect = (dir > 0) ? (cur + 1) : (cur - 1);
        if (next_expect < 0)
            break;
        if (cnt > 0 && next_expect >= cnt)
            break;                      /* already on the last item: stop */
        key = (dir > 0) ? A7R3_KEY_DOWN : A7R3_KEY_UP;
        a7r3_input_send_key_click(key, 16u);
        if (!wait_popup_item_eq(popup, next_expect, 120u)) {
            /* Unknown count and the list wrapped anyway: undo the wrap. */
            int now = popup_cur_item(popup);
            if (now != cur) {
                a7r3_input_send_key_click((dir > 0) ? A7R3_KEY_UP : A7R3_KEY_DOWN, 16u);
                wait_popup_item_eq(popup, cur, 120u);
            }
            break;
        }
        cur = popup_cur_item(popup);
        done++;
    }
    a7r3_log_hex("SDK_MTOUCH_SCROLL=",
                 ((unsigned long)(dir > 0 ? 1u : 0u) << 8) | (unsigned long)(unsigned)done);
    a7r3_log_hex("SDK_MTOUCH_PCNT=",
                 ((unsigned long)(unsigned)(cnt < 0 ? 0xffff : cnt) << 16) |
                 ((unsigned long)(unsigned)cur & 0xffffu));
    return done;
}

static int handle_popup_tap(const uint8_t *vsm, const uint8_t *popup,
                            int expect_state, int expect_level, int x, int y)
{
    int vis_row, top, max_vis, target, cur, step;

    MT_MARK(0x42);
    /* Outside the modal popup box, or the bottom-right touch-back corner:
     * MENU closes the popup (and exits the menu when nothing is open). */
    if (x < 49 || x >= 592 || y < 21 || y >= 456 || is_bottom_right_back(x, y)) {
        send_menu_back_and_wait(vsm);
        return 1;
    }

    /* Inside popup box but outside selectable rows (header/footer/padding) */
    if (x < 97 || x >= 544 || y < 91 || y >= 397)
        return 0;

    vis_row = (y - 91) / 51;
    if (vis_row < 0 || vis_row >= 6)
        return 0;

    max_vis = VU2_POPUP_ROWS;   /* A7R3A: +0x6300 is not a count */
    if (vis_row >= max_vis)
        return 0;

    top = (int)*(const uint8_t *)(popup + VU2_POPUP_TOP_REL);
    target = top + vis_row;
    if (g_cur_popup_cnt > 0 && target >= g_cur_popup_cnt)
        return 0;

    cur = popup_cur_item(popup);
    for (step = 0; step < 6 && cur != target; step++) {
        int next_expect;
        unsigned key;
        if (*(const volatile int *)(vsm + 0x04u) != expect_state ||
            *(const volatile int *)(vsm + 0x130u) != expect_level ||
            *(const volatile uint8_t *)(popup + VU2_POPUP_OPEN_REL) != 1u ||
            caution_active())
            return 0;
        key = (target > cur) ? A7R3_KEY_DOWN : A7R3_KEY_UP;
        next_expect = (target > cur) ? (cur + 1) : (cur - 1);
        a7r3_input_send_key_click(key, 18u);
        if (!wait_popup_item_eq(popup, next_expect, 160u))
            break;
        cur = popup_cur_item(popup);
    }

    if (popup_cur_item(popup) == target &&
        *(const volatile int *)(vsm + 0x04u) == expect_state &&
        *(const volatile int *)(vsm + 0x130u) == expect_level &&
        *(const volatile uint8_t *)(popup + VU2_POPUP_OPEN_REL) == 1u &&
        !caution_active()) {
        a7r3_input_send_key_click(A7R3_KEY_ENTER, 20u);
        return 1;
    }
    return 0;
}

static int handle_main_menu_tap(const uint8_t *vsm, const uint8_t *mlt, int x, int y)
{
    static const int16_t tab_x[7][2] = {
        {  17, 104 }, { 105, 190 }, { 191, 276 }, { 277, 362 },
        { 363, 448 }, { 449, 534 }, { 535, 624 },
    };

    /* 1. Top 7 category tabs (y = 0..64) */
    if (y >= 0 && y < 65) {
        int t;
        for (t = 0; t < 7; t++) {
            if (x >= tab_x[t][0] && x <= tab_x[t][1]) {
                int want_cat = t + 1;
                const volatile int *cat_ptr = (const volatile int *)(vsm + 0x134u);
                if (*cat_ptr != want_cat) {
                    g_req_mlt_cat = want_cat;
                    a7r3_dsb();
                    a7r3_input_send_key_click(A7R3_KEY_FN, 20u);
                    (void)wait_int_eq(cat_ptr, want_cat, 260u);
                    g_req_mlt_cat = 0;
                    a7r3_dsb();
                }
                return 1;
            }
        }
        return 0;
    }

    /* 2. Header subpage bar (y = 65..124): left & right zones */
    if (y >= 65 && y < 125) {
        if (x >= 12 && x <= 220) {
            a7r3_input_send_key_click(A7R3_KEY_LEFT, 20u);
            return 1;
        }
        if (x >= 420 && x <= 635) {
            a7r3_input_send_key_click(A7R3_KEY_RIGHT, 20u);
            return 1;
        }
        return 0;
    }

    /* 3. Main 6 list rows (x = 17..622, y = 125..429) */
    if (x >= 17 && x <= 622 && y >= 125 && y <= 429) {
        int row = ((y - 125) * 6) / 305;
        const volatile int *row_ptr = (const volatile int *)(vsm + 0x13cu);
        int max_rows = g_cur_mlt_row_cnt;
        (void)mlt;
        if (row < 0 || row >= 6)
            return 0;
        if (max_rows > 0 && row >= max_rows)
            return 0;
        if (*row_ptr != row) {
            g_req_mlt_row = row;
            a7r3_dsb();
            a7r3_input_send_key_click(A7R3_KEY_UP, 18u);
            if (!wait_int_eq(row_ptr, row, 260u)) {
                g_req_mlt_row = -1;
                a7r3_dsb();
                return 0;
            }
            g_req_mlt_row = -1;
            a7r3_dsb();
        }
        if (*(const volatile int *)(vsm + 0x04u) == 1 &&
            *(const volatile int *)(vsm + 0x130u) == 1 &&
            *row_ptr == row) {
            a7r3_input_send_key_click(A7R3_KEY_ENTER, 20u);
            return 1;
        }
    }
    return 0;
}

/* A7R3A: read-only row selection for the categorized list.
 * Steps the highlight with real key clicks and verifies it through the row
 * index, but never asks hook_cat_nav to overwrite the widget.  If the member
 * offsets differ on this body the verification simply fails and nothing is
 * confirmed, so the worst case is "tap does nothing". */
static int handle_custom_cat_step(const uint8_t *vsm, const uint8_t *cat, int x, int y)
{
    int page_rows, row, cur, step;
    const volatile int *row_ptr;

    MT_MARK(0x44);

    if (y >= 65 && y < 125) {
        if (x >= 12 && x <= 220) {
            a7r3_input_send_key_click(A7R3_KEY_LEFT, 20u);
            return 1;
        }
        if (x >= 420 && x <= 635) {
            a7r3_input_send_key_click(A7R3_KEY_RIGHT, 20u);
            return 1;
        }
        return 0;
    }
    if (!(x >= 17 && x <= 622 && y >= 125 && y <= 429))
        return 0;

    row = ((y - 125) * 6) / 305;
    page_rows = *(const int *)(cat + 0x1c8u);
    row_ptr = (const volatile int *)(cat + 0x1d0u);
    if (row < 0 || row >= 6 || page_rows <= 0 || row >= page_rows)
        return 0;

    cur = *row_ptr;
    if (cur < 0 || cur > 5)
        return 0;
    for (step = 0; step < 6 && cur != row; step++) {
        unsigned key = (row > cur) ? A7R3_KEY_DOWN : A7R3_KEY_UP;
        int next = (row > cur) ? (cur + 1) : (cur - 1);
        if (*(const volatile int *)(vsm + 0x04u) != 5 ||
            *(const volatile int *)(vsm + 0x130u) != 3 ||
            caution_active())
            return 0;
        a7r3_input_send_key_click(key, 16u);
        if (!wait_int_eq(row_ptr, next, 140u))
            break;
        cur = *row_ptr;
    }
    if (*row_ptr == row &&
        *(const volatile int *)(vsm + 0x04u) == 5 &&
        *(const volatile int *)(vsm + 0x130u) == 3 &&
        !caution_active()) {
        a7r3_input_send_key_click(A7R3_KEY_ENTER, 20u);
        return 1;
    }
    return 0;
}

static int handle_custom_grp_tap(int x, int y)
{
    const uint8_t *grp = (const uint8_t *)g_cur_grp_wgt;
    int page_rows;
    const volatile int *row_ptr;

    if (!grp || !a7r3_pm_readable(grp, 0x1e0u) ||
        *(const unsigned long *)grp != (g_vu2_base + VU2_GRP_VPTR))
        return 0;

    if (y < 125 || y > 429)
        return 0;

    /* Dedicated full-height left/right arrow columns (calibrated x<87, x>=554) */
    if (x < 87) {
        a7r3_input_send_key_click(A7R3_KEY_LEFT, 20u);
        return 1;
    }
    if (x >= 554) {
        a7r3_input_send_key_click(A7R3_KEY_RIGHT, 20u);
        return 1;
    }

    /* Center option rows */
    {
        int row = ((y - 125) * 6) / 305;
        page_rows = *(const int *)(grp + 0x1c4u);
        row_ptr = (const volatile int *)(grp + 0x1ccu);
        if (row < 0 || row >= 6 || page_rows <= 0 || row >= page_rows)
            return 0;
        if (*row_ptr != row) {
            g_req_grp_row = row;
            a7r3_dsb();
            a7r3_input_send_key_click(A7R3_KEY_UP, 18u);
            if (!wait_int_eq(row_ptr, row, 260u)) {
                g_req_grp_row = -1;
                a7r3_dsb();
                return 0;
            }
            g_req_grp_row = -1;
            a7r3_dsb();
        }
        if (*row_ptr == row) {
            a7r3_input_send_key_click(A7R3_KEY_ENTER, 20u);
            return 1;
        }
    }
    return 0;
}

static int handle_wb_tap(int x, int y)
{
    const uint8_t *wb = (const uint8_t *)g_cur_wb_view;
    const uint8_t *belt;
    int list_num, raw_pos, cur_pos, slot, delta, target, step;

    if (!g_wb_hooked || !wb || !a7r3_pm_readable(wb, 0x1a0u))
        return 0;
    if (*(const unsigned long *)wb != (g_vu7_base + VU7_VIEW_WB_VPTR) ||
        *(const int *)(wb + 0x04u) != 1)
        return 0;

    belt = *(const uint8_t *const *)(wb + 0x194u);
    if (!belt || !a7r3_pm_readable(belt, 0x0b20u) ||
        *(const unsigned long *)belt != (g_vu2_base + VU2_BELT_VPTR))
        return 0;

    list_num = *(const int *)(belt + 0x0af8u);
    raw_pos  = *(const int *)(belt + 0x0b18u);
    if (list_num != 18 || raw_pos < 0 || raw_pos >= 72)
        return 0;
    cur_pos = raw_pos % 18;
    if (cur_pos < 0 || cur_pos >= 16)
        return 0;

    /* Left White Balance list belt: x=0..113, y=51..385 (5 slots x 67px) */
    if (x < 0 || x >= 114 || y < 51 || y >= 386)
        return 0;
    slot = (y - 51) / 67;
    if (slot < 0 || slot >= 5)
        return 0;
    delta = slot - 2;
    if (delta == 0) {
        a7r3_input_send_key_click(A7R3_KEY_ENTER, 20u);
        return 1;
    }

    target = cur_pos + delta;
    if (target < 0 || target >= 16)
        return 0;

    for (step = 0; step < 2 && cur_pos != target; step++) {
        unsigned key;
        int next_pos, start, cur2;
        if (*(const unsigned long *)wb != (g_vu7_base + VU7_VIEW_WB_VPTR) ||
            *(const int *)(wb + 0x04u) != 1)
            return 0;
        key = (target > cur_pos) ? A7R3_KEY_DOWN : A7R3_KEY_UP;
        next_pos = (target > cur_pos) ? (cur_pos + 1) : (cur_pos - 1);
        a7r3_input_send_key_click(key, 18u);
        start = (int)a7r3_now_ms();
        while ((int)(a7r3_now_ms() - (unsigned)start) < 160) {
            cur2 = (*(const int *)(belt + 0x0b18u)) % 18;
            if (cur2 == next_pos)
                break;
            a7r3_nanosleep_ms(10u);
        }
        cur_pos = (*(const int *)(belt + 0x0b18u)) % 18;
        if (cur_pos != next_pos)
            break;
    }
    return (cur_pos == target) ? 1 : 0;
}

static void process_one_tap(int x, int y)
{
    const uint8_t *vsm = NULL;
    int acted = 0;
    unsigned dbg = 0u;

    MT_MARK(0x41);
    if (setting_view_valid(&vsm)) {
        int state = *(const int *)(vsm + 0x04u);
        int level = *(const int *)(vsm + 0x130u);
        dbg = (1u << 24) | (((unsigned)state & 0xffu) << 16) | (((unsigned)level & 0xffu) << 8);

        if (caution_active()) {
            dbg |= 0x80000000u;
            if (x >= 0 && x < 640 && y >= 0 && y < 480) {
                a7r3_input_send_key_click(A7R3_KEY_ENTER, 20u);
                acted = 1;
            }
        } else if (is_bottom_right_back(x, y)) {
            /* touchfix candidate31: 120x50 corner, 60ms MENU + wait, no retry. */
            dbg |= 0x20000000u;
            send_menu_back_and_wait(vsm);
            acted = 1;
        } else if (state == 1) {
            const uint8_t *mlt = (const uint8_t *)g_cur_mlt;
            if (mlt &&
                a7r3_pm_readable(mlt, VU2_MLT_POPUP_OFF + VU2_POPUP_OPEN_REL + 8u) &&
                *(const unsigned long *)mlt == (g_vu2_base + VU2_MLT_VPTR)) {
                const uint8_t *popup = mlt + VU2_MLT_POPUP_OFF;
                int popup_open = (*(const uint8_t *)(popup + VU2_POPUP_OPEN_REL) == 1u);
                if (popup_open)
                    dbg |= 0x40000000u;
                if (level == 2 && popup_open) {
                    acted = handle_popup_tap(vsm, popup, 1, 2, x, y);
                } else if (level == 1 && !popup_open) {
                    acted = handle_main_menu_tap(vsm, mlt, x, y);
                }
            }
        } else if (state == 5) {
            /* A7R3A: categorized sub-menu (level 3 = list, level 4 = popup). */
            const uint8_t *cat = (const uint8_t *)g_cur_cat_wgt;
            if (cat &&
                a7r3_pm_readable(cat, VU2_CAT_POPUP_OFF + VU2_POPUP_OPEN_REL + 8u) &&
                *(const unsigned long *)cat == (g_vu2_base + VU2_CAT_VPTR)) {
                const uint8_t *popup = cat + VU2_CAT_POPUP_OFF;
                int popup_open = (*(const uint8_t *)(popup + VU2_POPUP_OPEN_REL) == 1u);
                if (popup_open)
                    dbg |= 0x40000000u;
                if (level == 4 && popup_open) {
                    acted = handle_popup_tap(vsm, popup, 5, 4, x, y);
                } else if (level == 3 && !popup_open) {
                    /* A7R3A: read-only row selection; the firmware's own nav
                     * result is never rewritten (that needed unverified member
                     * offsets and is what used to crash this body). */
                    acted = handle_custom_cat_step(vsm, cat, x, y);
                }
            }
        } else if (state == 6) {
            acted = handle_custom_grp_tap(x, y);
        }
    } else if (g_wb_hooked && g_cur_wb_view) {
        dbg = 0x02000000u;
        if (!caution_active()) {
            const uint8_t *wb = (const uint8_t *)g_cur_wb_view;
            if (is_bottom_right_back(x, y) &&
                a7r3_pm_readable(wb, 0x1a0u) &&
                *(const unsigned long *)wb == (g_vu7_base + VU7_VIEW_WB_VPTR) &&
                *(const int *)(wb + 0x04u) == 1) {
                dbg |= 0x20000000u;
                send_menu_back_and_wait(NULL);
                acted = 1;
            } else {
                acted = handle_wb_tap(x, y);
            }
        }
    }

    dbg |= ((unsigned)acted & 0xffu);
    a7r3_log_hex("SDK_MTOUCH_TAP=", ((unsigned long)(unsigned)x << 16) | ((unsigned)y & 0xffffu));
    a7r3_log_hex("SDK_MTOUCH_RES=", (unsigned long)dbg);

    if (acted) {
        g_mt_actions++;
        drain_taps(); /* Never leak one tap into a newly opened layer */
    }
}

/* =========================================================================
 * Public API
 * ========================================================================= */

int a7r3_menu_touch_install(void)
{
    unsigned long vu2;

    if (g_mt_installed)
        return 0;

    vu2 = a7r3_mod_base("/viewUnified2.so");
    if (!vu2) {
        a7r3_log_str("SDK_MTOUCH_NO_VU2\n");
        return -1;
    }
    g_vu2_base = vu2;
    g_popup_get_cnt = (popup_cnt_fn)(vu2 + VU2_POPUP_GET_CNT_REAL);

    if (hook_vtable_slot(vu2, VU2_VIEW_SETTING_D1_SLOT, VU2_VIEW_SETTING_D1_REAL,
                         &g_hk_vsm_d1, (void *)&hook_vsm_d1, (void **)&g_real_vsm_d1) != 0 ||
        hook_vtable_slot(vu2, VU2_VIEW_SETTING_D0_SLOT, VU2_VIEW_SETTING_D0_REAL,
                         &g_hk_vsm_d0, (void *)&hook_vsm_d0, (void **)&g_real_vsm_d0) != 0 ||
        hook_vtable_slot(vu2, VU2_VIEW_SETTING_EV_SLOT, VU2_VIEW_SETTING_EV_REAL,
                         &g_hk_vsm_ev, (void *)&hook_vsm_ev, (void **)&g_real_vsm_ev) != 0 ||
        hook_vtable_slot(vu2, VU2_MLT_NAV_SLOT, VU2_MLT_NAV_REAL,
                         &g_hk_mlt_nav, (void *)&hook_mlt_nav, (void **)&g_real_mlt_nav) != 0 ||
        hook_vtable_slot(vu2, VU2_MLT_CAT_SLOT, VU2_MLT_CAT_REAL,
                         &g_hk_mlt_cat, (void *)&hook_mlt_cat, (void **)&g_real_mlt_cat) != 0 ||
        hook_vtable_slot(vu2, VU2_CAT_UPD_SLOT, VU2_CAT_UPD_REAL,
                         &g_hk_cat_upd, (void *)&hook_cat_upd, (void **)&g_real_cat_upd) != 0 ||
        hook_vtable_slot(vu2, VU2_CAT_NAV_SLOT, VU2_CAT_NAV_REAL,
                         &g_hk_cat_nav, (void *)&hook_cat_nav, (void **)&g_real_cat_nav) != 0 ||
        hook_vtable_slot(vu2, VU2_GRP_UPD_SLOT, VU2_GRP_UPD_REAL,
                         &g_hk_grp_upd, (void *)&hook_grp_upd, (void **)&g_real_grp_upd) != 0 ||
        hook_vtable_slot(vu2, VU2_GRP_NAV_SLOT, VU2_GRP_NAV_REAL,
                         &g_hk_grp_nav, (void *)&hook_grp_nav, (void **)&g_real_grp_nav) != 0) {
        a7r3_log_str("SDK_MTOUCH_HOOK_MISMATCH\n");
        a7r3_menu_touch_remove();
        return -2;
    }

    try_hook_wb();
    g_mt_installed = 1;
    a7r3_log_hex("SDK_MTOUCH_HOOKS=", 1UL);
    /* Fn belt is a sub-feature: failing here must not disable menu touch. */
    (void)try_hook_fn();
    return 0;
}

void a7r3_menu_touch_remove(void)
{
    a7r3_menu_touch_set_enabled(0);
    a7r3_input_set_menu_touch_swallow(0);

    unhook_vtable_slot(&g_hk_fn_act);
    unhook_vtable_slot(&g_hk_fn_ev);
    unhook_vtable_slot(&g_hk_fn_d0);
    unhook_vtable_slot(&g_hk_fn_d1);
    g_fn_hooked = 0;

    unhook_vtable_slot(&g_hk_wb_ev);
    unhook_vtable_slot(&g_hk_wb_d0);
    unhook_vtable_slot(&g_hk_wb_d1);
    g_wb_hooked = 0;

    unhook_vtable_slot(&g_hk_grp_nav);
    unhook_vtable_slot(&g_hk_grp_upd);
    unhook_vtable_slot(&g_hk_cat_nav);
    unhook_vtable_slot(&g_hk_cat_upd);
    unhook_vtable_slot(&g_hk_mlt_cat);
    unhook_vtable_slot(&g_hk_mlt_nav);
    unhook_vtable_slot(&g_hk_vsm_ev);
    unhook_vtable_slot(&g_hk_vsm_d0);
    unhook_vtable_slot(&g_hk_vsm_d1);

    g_cur_setting_view = NULL;
    g_cur_mlt = NULL;
    g_cur_cat_wgt = NULL;
    g_cur_grp_wgt = NULL;
    g_cur_wb_view = NULL;
    g_cur_fn_view = NULL;
    g_fn_req_cmd = FN_CMD_NONE;
    g_fn_req_tile = -1;
    a7r3_dsb();
    a7r3_nanosleep_ms(30u);

    if (g_mt_installed) {
        a7r3_log_hex("SDK_MTOUCH_RESTORED=", 1UL);
        a7r3_log_hex("SDK_FNTOUCH_REMOVED=", (unsigned long)g_fn_hits);
        g_mt_installed = 0;
    }
}

void a7r3_menu_touch_set_enabled(int enable)
{
    int on = enable ? 1 : 0;
    if (on == g_menu_touch_enabled)
        return;
    g_menu_touch_enabled = on;
    if (!on)
        a7r3_input_set_menu_touch_swallow(0);
    a7r3_input_set_touch_tap_watch(on);
    a7r3_gesture_set_enabled(on);
    drain_taps();
    a7r3_dsb();
    a7r3_log_hex("SDK_MTOUCH_EN=", (unsigned long)on);
}

int a7r3_menu_touch_get_enabled(void)
{
    return g_menu_touch_enabled;
}

void a7r3_menu_touch_notify_mlt(void *mlt, int cur_cat, int cur_page, int cur_row_cnt)
{
    (void)cur_cat;
    (void)cur_page;
    g_cur_mlt = mlt;
    g_cur_mlt_row_cnt = cur_row_cnt;
    a7r3_dsb();
}

/* A7R3A: which level-2 popup (if any) is open right now.  Fills the view, the
 * popup base and the (state, level) pair the popup hit-test must guard on. */
static int current_popup(const uint8_t **out_view, const uint8_t **out_popup,
                         int *out_state, int *out_level)
{
    const uint8_t *vsm = NULL;
    int state, level;

    if (!setting_view_valid(&vsm))
        return 0;
    state = *(const int *)(vsm + 0x04u);
    level = *(const int *)(vsm + 0x130u);

    if (state == 1 && level == 2) {
        const uint8_t *mlt = (const uint8_t *)g_cur_mlt;
        if (mlt &&
            a7r3_pm_readable(mlt, VU2_MLT_POPUP_OFF + VU2_POPUP_OPEN_REL + 8u) &&
            *(const unsigned long *)mlt == (g_vu2_base + VU2_MLT_VPTR) &&
            *(const uint8_t *)(mlt + VU2_MLT_POPUP_OFF + VU2_POPUP_OPEN_REL) == 1u) {
            *out_view = vsm;
            *out_popup = mlt + VU2_MLT_POPUP_OFF;
            *out_state = 1;
            *out_level = 2;
            return 1;
        }
    } else if (state == 5 && level == 4) {
        const uint8_t *cat = (const uint8_t *)g_cur_cat_wgt;
        if (cat &&
            a7r3_pm_readable(cat, VU2_CAT_POPUP_OFF + VU2_POPUP_OPEN_REL + 8u) &&
            *(const unsigned long *)cat == (g_vu2_base + VU2_CAT_VPTR) &&
            *(const uint8_t *)(cat + VU2_CAT_POPUP_OFF + VU2_POPUP_OPEN_REL) == 1u) {
            *out_view = vsm;
            *out_popup = cat + VU2_CAT_POPUP_OFF;
            *out_state = 5;
            *out_level = 4;
            return 1;
        }
    }
    return 0;
}

void a7r3_menu_touch_tick(void)
{
    static unsigned last_wb_probe_ms;
    static unsigned last_fn_probe_ms;
    int x = 0, y = 0, x0 = 0, y0 = 0;
    unsigned now;

    if (!g_mt_installed || !g_menu_touch_enabled)
        return;

    /* touchfix candidate31: while the settings menu is visible, consume the
     * raw touch in a7r3_input.c after capturing its tap; native UI must not
     * also act on the same physical touch.  Cleared as soon as the menu closes. */
    {
        const uint8_t *swallow_vp = NULL;
        a7r3_input_set_menu_touch_swallow(
            g_cur_setting_view && setting_view_valid(&swallow_vp) ? 1 : 0);
    }

    now = a7r3_now_ms();
    if (!g_wb_hooked && (unsigned)(now - last_wb_probe_ms) >= 500u) {
        last_wb_probe_ms = now;
        try_hook_wb();
    }
    if (!g_fn_hooked && (unsigned)(now - last_fn_probe_ms) >= 250u) {
        last_fn_probe_ms = now;
        (void)try_hook_fn();
    }

    while (a7r3_input_poll_touch_tap_ex(&x, &y, &x0, &y0)) {
        int dx = x - g_last_tap_x;
        int dy = y - g_last_tap_y;
        int sx = x - x0;             /* whole-finger travel   */
        int sy = y - y0;
        int swipe_dir = 0;
        const uint8_t *setting_vp = NULL;
        const uint8_t *fn_vp = NULL;

        now = a7r3_now_ms();
        g_mt_taps++;

        /* A7R3A: vertical swipe = one popup page (6 rows), never a tap. */
        if (a7r3_tap_is_vertical_popup_swipe(sx, sy, &swipe_dir)) {
            const uint8_t *vsm = NULL, *popup = NULL;
            int st = 0, lv = 0;
            if (current_popup(&vsm, &popup, &st, &lv)) {
                g_mt_actions++;
                a7r3_log_hex("SDK_MTOUCH_SWIPE=",
                             ((unsigned long)(unsigned)(swipe_dir > 0 ? 1 : 0) << 16) |
                             ((unsigned long)(unsigned)(sy < 0 ? -sy : sy) & 0xffffu));
                popup_scroll(vsm, popup, st, lv, swipe_dir, 6);
                g_last_tap_ms = 0u;      /* do not dedupe the next tap */
                drain_taps();
            }
            continue;
        }

        /* touchfix: a released touch that travelled farther than the tap
         * threshold is a swipe.  The gesture module already turned it into
         * LEFT/RIGHT (settings menu), Fn vertical open/close, or the A5 rear
         * dial; do not additionally synthesise a tap on the row under the
         * finger.  This runs before the Fn path so upper-panel horizontal
         * swipes and vertical swipe-down-to-close never select a tile. */
        if (!a7r3_tap_travel_ok(x0, y0, x, y)) {
            a7r3_log_hex("SDK_MTOUCH_DROP=",
                         ((unsigned long)(unsigned)x0 << 16) |
                         ((unsigned long)(unsigned)y0 & 0xffffu));
            a7r3_log_hex("SDK_MTOUCH_DROP2=",
                         ((unsigned long)(unsigned)x << 16) |
                         ((unsigned long)(unsigned)y & 0xffffu));
            continue;
        }

        /* Fn belt has the focus: handle the tap here and never fall through into
         * the settings-menu / swipe logic, otherwise one tap acts twice.
         *
         * The gate is fn_view_valid() (vptr + state==2), exactly like upstream's
         * tap path.  It is deliberately NOT fn_belt_open(): on this firmware
         * +0x360 is 1 while the tile strip is on screen and 2 once the upper
         * panel has been opened (the native select body at 0x1942C6 writes 1
         * after opening it), so sub==2/3 means "upper panel open", not "belt
         * visible" -- gating on it dropped every tap (measured: SUB only ever
         * 0 or 1 while the strip was up). */
        if (!setting_view_valid(&setting_vp) && fn_view_valid(&fn_vp)) {
            int acted;
            MT_MARK(0x55);
            acted = handle_fn_tap(fn_vp, x, y);
            if (acted) {
                g_mt_actions++;
                g_fn_hits++;
            }
            a7r3_log_hex("SDK_FNTOUCH_TAP=",
                         ((unsigned long)(unsigned)x << 16) | ((unsigned)y & 0xffffu));
            a7r3_log_hex("SDK_FNTOUCH_RES=", (unsigned long)acted);
            drain_taps();
            continue;
        }

        /* touchfix candidate31: top category-tab taps are never merged away;
         * a quick second tap on a tab must be delivered (the tab still waits
         * for the native page redraw, so it is not an instant switch). */
        if (y >= 65 && dx >= -4 && dx <= 4 && dy >= -4 && dy <= 4 &&
            (unsigned)(now - g_last_tap_ms) < 350u) {
            continue;
        }
        g_last_tap_x = x;
        g_last_tap_y = y;
        g_last_tap_ms = now;
        process_one_tap(x, y);
        break;
    }
}

int a7r3_menu_touch_take_stats(unsigned *out_taps, unsigned *out_actions)
{
    unsigned t = g_mt_taps;
    unsigned a = g_mt_actions;
    if (t == g_last_mt_taps && a == g_last_mt_actions)
        return 0;
    g_last_mt_taps = t;
    g_last_mt_actions = a;
    if (out_taps)
        *out_taps = t;
    if (out_actions)
        *out_actions = a;
    return 1;
}

int a7r3_menu_touch_menu_open(void)
{
    return g_cur_setting_view != NULL;
}

/* ---- menu exit state machine (ported from upstream v3.1) ------------------ */
void a7r3_menu_exit_begin(struct a7r3_menu_exit_sm *sm)
{
    if (!sm)
        return;
    sm->ts_ms = a7r3_now_ms();
    sm->tries = 0;
    a7r3_dsb();
    sm->state = 1;
    a7r3_dsb();
}

void a7r3_menu_exit_cancel(struct a7r3_menu_exit_sm *sm)
{
    if (!sm)
        return;
    sm->state = 0;
    a7r3_dsb();
}

int a7r3_menu_exit_step(struct a7r3_menu_exit_sm *sm, unsigned now_ms)
{
    if (!sm || sm->state == 0)
        return 0;

    switch (sm->state) {
    case 1:
        if ((unsigned)(now_ms - sm->ts_ms) >= 120u) {
            if (!a7r3_menu_touch_menu_open()) {
                sm->ts_ms = now_ms;
                sm->state = 5;
            } else {
                sm->ts_ms = now_ms;
                sm->state = 2;
                a7r3_dsb();
                (void)a7r3_input_send_key_click_passthrough(A7R3_KEY_S1, 50u);
            }
            a7r3_dsb();
        }
        return 0;

    case 2:
        if (!a7r3_menu_touch_menu_open()) {
            sm->ts_ms = now_ms;
            sm->state = 5;
            a7r3_dsb();
        } else if ((unsigned)(now_ms - sm->ts_ms) >= 380u) {
            sm->ts_ms = now_ms;
            sm->state = 3;
            a7r3_dsb();
            (void)a7r3_input_send_key_click_passthrough(A7R3_KEY_REMOTE_S1, 50u);
        }
        return 0;

    case 3:
        if (!a7r3_menu_touch_menu_open()) {
            sm->ts_ms = now_ms;
            sm->state = 5;
            a7r3_dsb();
        } else if ((unsigned)(now_ms - sm->ts_ms) >= 320u) {
            sm->tries = 0;
            sm->ts_ms = now_ms;
            sm->state = 4;
            a7r3_dsb();
            (void)a7r3_input_send_key_click_passthrough(A7R3_KEY_MENU, 60u);
        }
        return 0;

    case 4:
        if (!a7r3_menu_touch_menu_open()) {
            sm->ts_ms = now_ms;
            sm->state = 5;
            a7r3_dsb();
        } else if ((unsigned)(now_ms - sm->ts_ms) >= 280u) {
            sm->tries++;
            if (sm->tries < 3) {
                sm->ts_ms = now_ms;
                a7r3_dsb();
                (void)a7r3_input_send_key_click_passthrough(A7R3_KEY_MENU, 60u);
            } else {
                sm->state = 0;
                a7r3_dsb();
                a7r3_log_str("SDK_MENU_EXIT_FAIL=1\n");
            }
        }
        return 0;

    case 5:
        if ((unsigned)(now_ms - sm->ts_ms) >= 200u) {
            sm->state = 0;
            a7r3_dsb();
            return 1;
        }
        return 0;

    default:
        sm->state = 0;
        a7r3_dsb();
        return 0;
    }
}
