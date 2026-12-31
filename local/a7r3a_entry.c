/* a7r3a_entry.c - A7R3A port entry point (owned by this port, not upstream).
 *
 * Why we own the entry instead of using upstream's entries/demo_native_tab7.c:
 *   1. preflight: before a single hook is written, verify every hard-coded
 *      offset against the *running* firmware and log the verdict. A wrong
 *      offset then shows up as SDK_PF_<name>=bad instead of a crash.
 *   2. staging: explicit addon_iN gates can isolate the proven core.  Optional
 *      modules are part of the complete default configuration and are never
 *      brought up by a partial bisect run.  Teardown is driven by what was
 *      actually installed, never by a gate file.
 *   3. the poisoned GetDispType hook is simply never installed.
 *
 * Gates (same paths as upstream, so tooling keeps working):
 *   /tmp_bt/addon_arm   must exist  -> arm
 *   /tmp_bt/addon_off   must not     -> disabled
 *   /tmp_bt/addon_quit  must not     -> unload on sight
 *   /tmp_bt/addon_nogesture / addon_nolut / addon_grid -> opt out
 */

#include "a7r3_sys.h"
#include "a7r3_fb.h"
#include "a7r3_input.h"
#include "a7r3_dual_hud.h"
#include "a7r3_pb_focus.h"
#include "a7r3_shutter_sfx.h"
#include "a7r3_menu_touch.h"
#include "a7r3_gesture.h"
#include "a7r3_frame_mask.h"
extern unsigned long a7r3_frame_mask_stat(int idx);
#include "a7r3_ev_dial.h"
#include "a7r3_display_cal.h"
#include "a7r3_config.h"
#include "a7r3_lut.h"
#include "a7r3_lut_view.h"
#include "a7r3_bulb14.h"
#include "a7r3_staple_track.h"
#include "a7r3_perf_fix.h"
#include "a7r3_wifi5g.h"
#include "a7r3_pb_wave.h"
#include "a7r3_rear_lcd60.h"
#include "a7r3_lv_wave.h"
#include "a7r3_audio_pos.h"
#include "a7r3_native_tab7.h"
#include "a7r3_shoot_assist.h"
#include "a7r3_focus_bracket.h"
#include "a7r3_focus_bracket_view.h"
#include "a7r3_double_exp.h"
#include "a7r3_radial_menu.h"
#include "a7r3a_offsets.h"
#include "a7r3a_lifecycle.h"

#define GATE_ARM  "/tmp_bt/addon_arm"
#define GATE_OFF  "/tmp_bt/addon_off"
#define GATE_QUIT "/tmp_bt/addon_quit"
#define GATE_GRID "/tmp_bt/addon_grid"
#define GATE_NOSFX "/tmp_bt/addon_nosfx"   /* A7R3A: UI-only bisect (no sfx) */
#define GATE_NOLVIEW "/tmp_bt/addon_nolview" /* V1.50: LUT stays, sidebar off */
#define GATE_DCAL "/tmp_bt/addon_dcal"     /* opt-in: direct VPH display calibration */
#define GATE_LUTDETAIL "/tmp_bt/addon_lutdetail" /* opt-in: LUT Detail (ABI>=3, default off) */
#define GATE_NOFOCUS "/tmp_bt/addon_nofocus" /* opt-out: old R3 focus-bracket menu */

extern int pthread_create(unsigned long *tid, const void *attr,
                          void *(*fn)(void *), void *arg)
    __attribute__((weak));
extern void pthread_exit(void *ret) __attribute__((weak, noreturn));
extern void (*signal(int, void (*)(int)))(int) __attribute__((weak));

/* ---------------------------------------------------------------- preflight
 * One row per hook the port installs. `off == 0` means the rebase marked the
 * entry REJECT and the feature is compiled out on purpose.
 */
struct pf_row {
    const char *lib;
    const char *name;
    unsigned long off;
};

static const struct pf_row PF[] = {
    /* libObj.so - GOT slots */
    { "libObj.so", "ioctl",           LIBOBJ_IOCTL_GOT },
    { "libObj.so", "osal_rcv",        LIBOBJ_OSAL_RCV_GOT },
    { "libObj.so", "osal_free",       LIBOBJ_OSAL_FREE_GOT },
    { "libObj.so", "osal_snd",        LIBOBJ_OSAL_SND_GOT },
    { "libObj.so", "getphy",          LIBOBJ_GET_PHY_GOT },
    { "libObj.so", "getev",           LIBOBJ_GET_EV_GOT },
    { "libObj.so", "setstring",       LIBOBJ_TEXT_SETSTR_ID_GOT },
    { "libObj.so", "getresid",        LIBOBJ_GET_RESID_GOT },
    { "libObj.so", "recdtor",         LIBOBJ_REC_DTOR_GOT },
    { "libObj.so", "playsingle",      LIBOBJ_PLAY_SINGLE_GOT },
    { "libObj.so", "objmsg_id",       LIBOBJ_OBJMSG_GETID_GOT },
    { "libObj.so", "objmsg_param",    LIBOBJ_OBJMSG_GETPRM_GOT },
    { "libObj.so", "backup_read",     LIBOBJ_BACKUP_READ_GOT },
    /* viewUnified2.so - vtable slots */
    { "viewUnified2.so", "mlt_update", VU2_MLT_UPDATE_SLOT },
    { "viewUnified2.so", "mlt_nav",    VU2_MLT_NAV_SLOT },
    { "viewUnified2.so", "mlt_cat",    VU2_MLT_CAT_SLOT },
    { "viewUnified2.so", "vs_d1",      VU2_VIEW_SETTING_D1_SLOT },
    { "viewUnified2.so", "vs_d0",      VU2_VIEW_SETTING_D0_SLOT },
    { "viewUnified2.so", "vs_ev",      VU2_VIEW_SETTING_EV_SLOT },
    { "viewUnified2.so", "cat_upd",    VU2_CAT_UPD_SLOT },
    { "viewUnified2.so", "cat_nav",    VU2_CAT_NAV_SLOT },
    { "viewUnified2.so", "grp_upd",    VU2_GRP_UPD_SLOT },
    { "viewUnified2.so", "grp_nav",    VU2_GRP_NAV_SLOT },
    { "viewUnified2.so", "vspb_d1",    VU2_VSPB_SLOT_DTOR1 },
    { "viewUnified2.so", "vspb_d0",    VU2_VSPB_SLOT_DTOR2 },
    { "viewUnified2.so", "vspb_open",  VU2_VSPB_SLOT_OPEN },
    { "viewUnified2.so", "vspb_close", VU2_VSPB_SLOT_CLOSE },
    { "viewUnified2.so", "vspb_exit",  VU2_VSPB_SLOT_EXIT },
    { "viewUnified2.so", "vspb_ev",    VU2_VSPB_SLOT_EV },
    { "viewUnified2.so", "vspb_act",   VU2_VSPB_SLOT_ACT },
    { "viewUnified2.so", "layout",     VU2_GET_LAYOUT_MODE_GOT },
    /* V1.40 perf_fix: one hookable slot per library */
    { "libObj.so", "pf_anim_init",   LIBOBJ_GOT_ANIM_INIT },
    { "viewUnified2.so", "pf_anim",  VU2_GOT_ANIM_START },
    /* libmpr.so */
};

/* A slot is plausible when it is readable, 4-aligned and currently holds
 * something that looks like an address inside the same library. */
static int pf_check_one(const struct pf_row *r, unsigned long base)
{
    volatile unsigned long *p;
    unsigned long v;

    if (base == 0ul)
        return -1;                         /* library not loaded */
    if (r->off == 0ul)
        return -2;                         /* disabled by the rebase */
    p = (volatile unsigned long *)(uintptr_t)(base + r->off);
    if (!a7r3_pm_readable((const void *)p, 4u))
        return -3;
    v = *p;
    /* GOT slots legitimately point into OTHER libraries (imports), so the test
     * is "is this a readable address at all", not "is it inside this library" */
    if (v < 0x1000ul || !a7r3_pm_readable((const void *)(uintptr_t)v, 4u))
        return -4;                         /* not an address -> wrong slot */
    return 0;
}

/* ---------------------------------------------------------------- maps diag
 * a7r3_mod_base() scans /proc/self/maps. If the file is longer than its buffer
 * the tail is lost and later libraries look "not loaded". Log the real size and
 * whether the names are present at all, so we stop guessing.
 */
#define DIAG_MAX 262144
static char g_diag[DIAG_MAX];

static int diag_has(const char *p, long n, long at, const char *needle)
{
    int i;
    for (i = 0; needle[i]; i++) {
        if (at + i >= n || p[at + i] != needle[i])
            return 0;
    }
    return 1;
}

static void maps_diag(void)
{
    int fd = a7r3_open("/proc/self/maps", A7R3_O_RDONLY, 0);
    long n = 0, r, i;
    unsigned vu2 = 0, mpr = 0, vu7 = 0;

    if (fd < 0) {
        a7r3_log_str("SDK_MAPS_OPEN_FAIL\n");
        return;
    }
    while (n < DIAG_MAX - 1) {
        r = a7r3_read(fd, g_diag + n, (size_t)(DIAG_MAX - 1 - n));
        if (r <= 0)
            break;
        n += r;
    }
    a7r3_close(fd);
    g_diag[n] = 0;
    for (i = 0; i + 16 < n; i++) {
        if (diag_has(g_diag, n, i, "viewUnified2"))
            vu2++;
        if (diag_has(g_diag, n, i, "viewUnified7"))
            vu7++;
        if (diag_has(g_diag, n, i, "libmpr.so"))
            mpr++;
    }
    a7r3_log_hex("SDK_MAPS_N=", (unsigned long)n);
    a7r3_log_hex("SDK_MAPS_VU2=", (unsigned long)vu2);
    a7r3_log_hex("SDK_MAPS_VU7=", (unsigned long)vu7);
    a7r3_log_hex("SDK_MAPS_MPR=", (unsigned long)mpr);
}

static int preflight(void)
{
    unsigned i;
    int bad = 0;

    maps_diag();
    a7r3_log_hex("SDK_BASE_OBJ=", a7r3_mod_base("libObj.so"));
    a7r3_log_hex("SDK_BASE_VU2=", a7r3_mod_base("viewUnified2.so"));    a7r3_log_hex("SDK_BASE_VU7=", a7r3_mod_base("viewUnified7.so"));
    a7r3_log_hex("SDK_BASE_MPR=", a7r3_mod_base("libmpr.so"));
    a7r3_log_hex("SDK_BASE_SELF=", a7r3_mod_base("addon_ram"));
    a7r3_log_hex("SDK_BASE_BIZ=", a7r3_mod_base("libBizFw.so"));
    a7r3_log_hex("SDK_BASE_FSYS=", a7r3_mod_base("libInfraFsys.so"));
    a7r3_log_hex("SDK_BASE_BKP=", a7r3_mod_base("libbackup.so"));

    for (i = 0; i < sizeof(PF) / sizeof(PF[0]); i++) {
        unsigned long base = a7r3_mod_base(PF[i].lib);
        volatile unsigned long *p;
        unsigned long v = 0;
        int rc = 0;

        if (!base) {
            a7r3_log_str("SDK_PF_NOBASE=");
            a7r3_log_str(PF[i].lib);
            a7r3_log_str(" name=");
            a7r3_log_str(PF[i].name);
            a7r3_log_str("\n");
            bad++;
            continue;
        }
        p = (volatile unsigned long *)(uintptr_t)(base + PF[i].off);
        if (!a7r3_pm_readable((const void *)p, 4u))
            rc = -3;
        else {
            v = *p;
            /* imports point into other libraries: only require a readable address */
            if (v < 0x1000ul || !a7r3_pm_readable((const void *)(uintptr_t)v, 4u))
                rc = -4;
        }
        if (rc != 0) {
            a7r3_log_str("SDK_PF_BAD_AT=");
            a7r3_log_str(PF[i].name);
            a7r3_log_hex(" rc=", (unsigned long)rc);
            a7r3_log_hex(" base=", base);
            a7r3_log_hex(" off=", PF[i].off);
            a7r3_log_hex(" val=", v);
            bad++;
        }
    }
    a7r3_log_hex("SDK_PF_BAD=", (unsigned long)bad);
    return bad;
}

/* ---------------------------------------------------------------- tp probe
 * Touch is NOT hard-coded: a7r3_input.c:calibrate_touch() reads the whole
 * mapping out of the firmware's own InfraTp instance
 *     +0x30/+0x31 flip flags, +0x58/+0x5c logical W/H,
 *     +0x60/+0x64 offset, +0x68/+0x6c raw origin, +0x80/+0x84 scale (Q8).
 * So a different panel only changes the values, not the code. What must hold is
 * (a) this pointer, (b) that class layout. Both are logged here, read-only.
 */
#define LIBOBJ_INFRATP_PTR  0x012D4FD4UL

static void tp_probe(void)
{
    unsigned long obj = a7r3_mod_base("/libObj.so");
    const void *tp;
    const char *p;

    if (!obj) {
        a7r3_log_str("SDK_TP_NO_LIBOBJ\n");
        return;
    }
    if (!a7r3_pm_readable((const void *)(obj + LIBOBJ_INFRATP_PTR), 4u)) {
        a7r3_log_str("SDK_TP_PTR_UNREADABLE\n");
        return;
    }
    tp = *(const void *const *)(obj + LIBOBJ_INFRATP_PTR);
    if (!tp || !a7r3_pm_readable(tp, 0x88u)) {
        a7r3_log_str("SDK_TP_PTR_NULL\n");
        return;
    }
    p = (const char *)tp;
    a7r3_log_hex("SDK_TP_W=", (unsigned long)*(const int *)(p + 0x58));
    a7r3_log_hex("SDK_TP_H=", (unsigned long)*(const int *)(p + 0x5c));
    a7r3_log_hex("SDK_TP_DX=", (unsigned long)*(const int *)(p + 0x60));
    a7r3_log_hex("SDK_TP_DY=", (unsigned long)*(const int *)(p + 0x64));
    a7r3_log_hex("SDK_TP_RX=", (unsigned long)*(const int *)(p + 0x68));
    a7r3_log_hex("SDK_TP_RY=", (unsigned long)*(const int *)(p + 0x6c));
    a7r3_log_hex("SDK_TP_SX=", (unsigned long)*(const int *)(p + 0x80));
    a7r3_log_hex("SDK_TP_SY=", (unsigned long)*(const int *)(p + 0x84));
    a7r3_log_hex("SDK_TP_FLIP=", (unsigned long)(((const unsigned char *)p)[0x30] |
                                                (((const unsigned char *)p)[0x31] << 8)));
}

/* Install switches, for bisecting a crash after the loader is proven good:
 *   /tmp_bt/addon_i1 .. addon_i7 are independent bits (none = install all):
 *   1 fb+ioctl  2 input  3 dual_hud  4 pb_focus  5 sfx  6 menu_touch  7 tab7
 */
static unsigned install_mask(void)
{
    static const char *const gates[7] = {
        "/tmp_bt/addon_i1", "/tmp_bt/addon_i2", "/tmp_bt/addon_i3", "/tmp_bt/addon_i4",
        "/tmp_bt/addon_i5", "/tmp_bt/addon_i6", "/tmp_bt/addon_i7"
    };
    unsigned m = 0;
    int i;
    for (i = 0; i < 7; i++)
        if (a7r3_file_exists(gates[i]))
            m |= (1u << i);
    return m;                   /* 0 = install everything */
}

/*
 * Undo exactly what this worker installed, in dependency order.  The same
 * routine is used for an explicit quit and for an aborted partial install.
 * The host must not delete /tmp_bt/addon_live until this has completed.
 */
static void retire_modules(unsigned *live)
{
    unsigned i;

    for (i = 0u; i < sizeof(A7R3A_TEARDOWN_ORDER) / sizeof(A7R3A_TEARDOWN_ORDER[0]); i++) {
        unsigned bit = A7R3A_TEARDOWN_ORDER[i];
        int deferred = 0;
        if ((*live & bit) == 0u)
            continue;
        switch (bit) {
        case A7R3A_LIFE_SHOOT:    a7r3_shoot_assist_remove();    break;
        case A7R3A_LIFE_FB_VIEW:  a7r3_focus_bracket_view_remove(); break;
        case A7R3A_LIFE_FOCUS_BRACKET: a7r3_focus_bracket_remove(); break;
        case A7R3A_LIFE_CONFIG:   a7r3_config_remove();          break;
        case A7R3A_LIFE_TAB7:     a7r3_native_tab7_remove();     break;
        case A7R3A_LIFE_RADIAL:   a7r3_radial_menu_remove();      break;
        case A7R3A_LIFE_DEXP:     a7r3_dexp_remove();            break;
        case A7R3A_LIFE_EVDIAL:   a7r3_ev_dial_remove();         break;
        case A7R3A_LIFE_DCAL:     a7r3_display_cal_remove();     break;
        case A7R3A_LIFE_MASK:     a7r3_frame_mask_remove();      break;
        case A7R3A_LIFE_WIFI5G:   a7r3_wifi5g_remove();          break;
        case A7R3A_LIFE_STAPLE:   a7r3_staple_track_remove();    break;
        case A7R3A_LIFE_BULB14:   a7r3_bulb14_remove();          break;
        case A7R3A_LIFE_LUT_VIEW: a7r3_lut_view_remove();        break;
        case A7R3A_LIFE_LUT:
            /* LUT_VIEW is already gone.  a7r3_lut_try_remove() restores PP
             * Detail / CS baselines and only then drops the look.  If DISARM
             * still fails after its bounded deep retry, keep the lifecycle
             * bit (and installed/armed state) so the quit loop can retry. */
            if (a7r3_lut_try_remove() != 0) {
                deferred = 1;
                a7r3_log_hex("SDK_TEARDOWN_LUT_DEFERRED=", 1UL);
            }
            break;
        case A7R3A_LIFE_GESTURE:  a7r3_gesture_remove();         break;
        case A7R3A_LIFE_PERF:     a7r3_perf_fix_remove();        break;
        case A7R3A_LIFE_TOUCH:    a7r3_menu_touch_remove();      break;
        case A7R3A_LIFE_SFX:      a7r3_shutter_sfx_uninstall();  break;
        case A7R3A_LIFE_PB_WAVE:  a7r3_pb_wave_remove();         break;
        case A7R3A_LIFE_REAR_LCD60:
            a7r3_rear_lcd60_set_enabled(0, 0);
            a7r3_rear_lcd60_remove();
            break;
        case A7R3A_LIFE_LV_WAVE:  a7r3_lv_wave_remove();         break;
        case A7R3A_LIFE_AUDIO_POS: a7r3_audio_pos_remove();       break;
        case A7R3A_LIFE_PB_FOCUS: a7r3_pb_focus_remove();        break;
        case A7R3A_LIFE_DUAL:     a7r3_dual_hud_remove();        break;
        case A7R3A_LIFE_INPUT:    a7r3_input_remove();           break;
        case A7R3A_LIFE_FB_HOOK:  a7r3_fb_remove_ioctl_hook();   break;
        case A7R3A_LIFE_FB_OPEN:  a7r3_fb_close();               break;
        default:                                                  break;
        }
        if (deferred) {
            a7r3_log_hex("SDK_TEARDOWN_KEEP=", (unsigned long)bit);
            a7r3_dsb();
            continue;
        }
        *live &= ~bit;
        a7r3_dsb();
    }
    a7r3_log_hex("SDK_TEARDOWN_REMAINDER=", (unsigned long)*live);
}

static void abort_init(unsigned *live, const char *where)
{
    a7r3_log_str("SDK_INIT_ABORT=");
    a7r3_log_str(where);
    a7r3_log_str("\n");
    retire_modules(live);
    /* All attempted modules have been retired; this copy stays mapped but
     * inert, so allow a corrected build to be loaded in the same boot. */
    a7r3_unlink("/tmp_bt/addon_live");
    a7r3_log_str("SDK_INIT_ABORTED\n");
}

/* ---------------------------------------------------------------- worker */
/* A fault inside a module install would otherwise kill the worker with no
 * trace on tmpfs; log it, then retire only this thread so the body survives. */
volatile unsigned long g_a7r3a_mark;   /* last hook entered (crash breadcrumb) */
volatile unsigned long g_a7r3a_res;    /* last resource id handed to SetString */

static void a7r3_fault_simple(int sig)
{
    a7r3_log_hex("SDK_FAULT=", (unsigned long)sig);
    a7r3_log_hex("SDK_FAULT_MARK=", (unsigned long)g_a7r3a_mark);
    a7r3_log_hex("SDK_FAULT_RES=", (unsigned long)g_a7r3a_res);
    if (pthread_exit)
        pthread_exit((void *)0);
    for (;;)
        ;
}

/* SA_SIGINFO handler: the kernel hands us siginfo and the faulting ucontext,
 * so the log carries the fault address and the ARM register frame instead of
 * a bare signal number.  We never return from it (no restorer needed). */
static void a7r3_fault_handler(int sig, void *si, void *uc)
{
    a7r3_log_hex("SDK_FAULT=", (unsigned long)sig);
    a7r3_log_hex("SDK_FAULT_MARK=", (unsigned long)g_a7r3a_mark);
    a7r3_log_hex("SDK_FAULT_RES=", (unsigned long)g_a7r3a_res);
    if (si)
        a7r3_log_hex("SDK_FAULT_ADDR=", *(const unsigned long *)((const char *)si + 12));
    if (uc) {
        const char *u = (const char *)uc;
        /* ARM sigcontext lives at uc_mcontext; log a small window so a wrong
         * struct offset still leaves one plausible code address behind. */
        a7r3_log_hex("SDK_FAULT_U84=", *(const unsigned long *)(u + 84));
        a7r3_log_hex("SDK_FAULT_U88=", *(const unsigned long *)(u + 88));
        a7r3_log_hex("SDK_FAULT_U92=", *(const unsigned long *)(u + 92));
        a7r3_log_hex("SDK_FAULT_U96=", *(const unsigned long *)(u + 96));
        a7r3_log_hex("SDK_FAULT_U100=", *(const unsigned long *)(u + 100));
    }
    if (pthread_exit)
        pthread_exit((void *)0);
    for (;;)
        ;
}

/* rt_sigaction (ARM nr 174).  Kernel-side struct:
 *   handler, flags, restorer, mask[2];  sigsetsize = 8. */
struct a7r3_ksigaction {
    void *handler;
    unsigned long flags;
    void *restorer;
    unsigned long mask[2];
};

static long a7r3_rt_sigaction(int sig, const struct a7r3_ksigaction *act)
{
    register long r7 __asm__("r7") = 174;
    register long r0 __asm__("r0") = sig;
    register long r1 __asm__("r1") = (long)act;
    register long r2 __asm__("r2") = 0;
    register long r3 __asm__("r3") = 8;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3) : "memory");
    return r0;
}

static void install_fault_handlers(void)
{
    static const int sigs[3] = { 11, 7, 4 };   /* SEGV, BUS, ILL */
    int i;
    for (i = 0; i < 3; i++) {
        struct a7r3_ksigaction sa;
        unsigned char *p = (unsigned char *)&sa;
        unsigned j;
        for (j = 0; j < sizeof(sa); j++)
            p[j] = 0;
        sa.handler = (void *)&a7r3_fault_handler;
        sa.flags = 0x4u;                       /* SA_SIGINFO */
        if (a7r3_rt_sigaction(sigs[i], &sa) < 0 && signal)
            signal(sigs[i], a7r3_fault_simple);
    }
}

static void *port_worker(void *arg)
{
    unsigned last_gate_ms = 0u;
    unsigned last_stat_ms = 0u;
    unsigned last_sfx_ms = 0u;
    unsigned last_wave_ms = 0u;
    unsigned quit_lut_tries = 0u;
    int want_gesture = 0, want_lut = 0, want_grid = 0, want_lview = 0;
    int want_dcal = 0;
    int want_focus = 0;
    int full_features;
    int default_config;
    int rc;
    /* Some optional modules lazily call a7r3_fb_open() themselves.  Track the
     * cleanup from the start so a partial gate mask cannot leave an mmap/fd. */
    unsigned live = A7R3A_LIFE_FB_OPEN;
    unsigned mask;

    (void)arg;

    a7r3_log_init("/tmp_bt/addon.log");
    a7r3_log_str("SDK_A7R3A_PORT_ALIVE\n");

    /* Catch a fault inside a module install and log it before the thread dies:
     * a crashed worker otherwise leaves no trace on tmpfs.  SA_SIGINFO wins
     * when the kernel accepts it, so the log also carries the fault address. */
    install_fault_handlers();
    a7r3_maps_reload();

    /* One instance per boot. Every dlopen leaves the previous copy resident
     * with its hooks still installed; injecting twice in one boot stacks them
     * and produces failures that look like bad offsets. */
    if (a7r3_file_exists("/tmp_bt/addon_live")) {
        a7r3_log_str("SDK_ALREADY_LOADED\n");
        return (void *)0;
    }

    rc = preflight();
    tp_probe();
    a7r3_log_hex("SDK_PREFLIGHT_BAD=", (unsigned long)rc);
    if (rc != 0) {
        /* Do not install a single hook when any preflight row is implausible.
         * No addon_live marker was written, so a corrected module may retry. */
        a7r3_log_str("SDK_PREFLIGHT_ABORT\n");
        return (void *)0;
    }

    /* dry run: prove the loader + preflight on the real firmware without
     * installing a single hook. Create /tmp_bt/addon_dry to use it. */
    if (a7r3_file_exists("/tmp_bt/addon_dry")) {
        a7r3_log_str("SDK_DRY_ONLY_OK\n");
        return (void *)0;
    }

    /* The live marker means "hooks were installed", not merely "constructor
     * ran".  Set it after read-only preflight/dry-run so those modes cannot
     * poison the rest of the boot with a false ALREADY_LOADED. */
    {
        int fd = a7r3_open("/tmp_bt/addon_live", A7R3_O_WRONLY | A7R3_O_CREAT, 0644);
        if (fd >= 0)
            a7r3_close(fd);
    }

    mask = install_mask();
    default_config = (mask == 0u);
    /* No gate = the full feature mask.  The two modules with recorded crash
     * reports (pb_focus, shutter_sfx) still require explicit iN gates below. */
    if (mask == 0u)
        mask = 0x7Fu;   /* i1 i2 i3 i4 i5 i6 i7 */
    a7r3_log_hex("SDK_INSTALL_MASK=", (unsigned long)mask);
    /* -Core / -Release link only a subset; their unincluded helpers are weak
     * stubs returning -1.  Do not treat those absent features as fatal install
     * failures.  Only the full build advertises the complete optional set. */
#ifdef A7R3A_FULL_BUILD
    full_features = a7r3a_lifecycle_full_default(mask);
#else
    full_features = 0;
#endif
    a7r3_log_hex("SDK_FULL_DEFAULT=", (unsigned long)full_features);

    if (mask == 0u || (mask & 1u)) {
        int ioctl_rc;
        int fb_rc = a7r3_fb_open();
        /* a7r3_fb_open() can leave a partial mmap/fd behind when it fails, so
         * record the attempt before testing the result: abort_init() then
         * reaches a7r3_fb_close() for the cleanup as well. */
        live |= A7R3A_LIFE_FB_OPEN;
        if (fb_rc != 0) {
            a7r3_log_str("SDK_FB_FAIL\n");
            /* addon_live was already created above; it must be removed on
             * every failure path or the boot is wedged as ALREADY_LOADED. */
            abort_init(&live, "fb_open");
            return (void *)0;
        }
        ioctl_rc = a7r3_fb_install_ioctl_hook();
        /* The panel compositor (LUT sidebar) runs inside this hook, so a silent
         * failure here would only show up much later as "no overlay". */
        a7r3_log_hex("SDK_IOCTL_RC=",
                     (ioctl_rc >= 0) ? 1UL : (unsigned long)(-ioctl_rc));
        if (ioctl_rc != 0) {
            abort_init(&live, "fb_hook");
            return (void *)0;
        }
        live |= A7R3A_LIFE_FB_HOOK;
        a7r3_fb_set_guard_active(0);
    }

    /* ---- proven core, one level at a time --------------------------- */
    if (mask == 0u || (mask & 2u)) {
        rc = a7r3_input_install();
        live |= A7R3A_LIFE_INPUT;
        if (rc != 0) {
            a7r3_log_hex("SDK_INPUT_INSTALL_ERR=", (unsigned long)(-rc));
            abort_init(&live, "input");
            return (void *)0;
        }
        a7r3_input_set_swallow(0, 0);
    }
    if (mask == 0u || (mask & 4u)) {
        rc = a7r3_dual_hud_install();
        live |= A7R3A_LIFE_DUAL;
        if (rc != 0) {
            a7r3_log_hex("SDK_DUAL_INSTALL_ERR=", (unsigned long)(-rc));
            abort_init(&live, "dual_hud");
            return (void *)0;
        }
    }
    if (mask == 0u || (mask & 8u)) {
        if (default_config) {
            /* Historical device tests recorded crashes from the VSPB hooks even
             * with GetDispType disabled.  Keep the code in the build, but do
             * not install it in the no-gate configuration until re-validated;
             * explicit addon_i4 gates remain the opt-in path. */
            a7r3_log_str("SDK_PB_SKIPPED_DEFAULT\n");
        } else {
            rc = a7r3_pb_focus_install();
            live |= A7R3A_LIFE_PB_FOCUS;
            if (rc != 0) {
                a7r3_log_hex("SDK_PB_INSTALL_ERR=", (unsigned long)(-rc));
                abort_init(&live, "pb_focus");
                return (void *)0;
            }
        }
    }

    /* ---- optional modules: complete default configuration only ------ */
    want_gesture = full_features && !a7r3_file_exists("/tmp_bt/addon_nogesture");
    want_lut     = full_features && !a7r3_file_exists("/tmp_bt/addon_nolut");
    want_lview   = want_lut && !a7r3_file_exists(GATE_NOLVIEW);
    want_grid    = full_features && a7r3_file_exists(GATE_GRID);
    want_dcal    = full_features && a7r3_file_exists(GATE_DCAL);
    /* 2026-12-28: the old R3 focus-bracket menu is now part of the default
     * full configuration (it was previously test-build-only in the worktree).
     * /tmp_bt/addon_nofocus opts out; the historical addon_focus gate is no
     * longer required. */
    want_focus = full_features && !a7r3_file_exists(GATE_NOFOCUS);
    a7r3_log_hex("SDK_WANT_GESTURE=", (unsigned long)want_gesture);
    a7r3_log_hex("SDK_WANT_LUT=", (unsigned long)want_lut);
    a7r3_log_hex("SDK_WANT_LVIEW=", (unsigned long)want_lview);
    a7r3_log_hex("SDK_WANT_GRID=", (unsigned long)want_grid);
    a7r3_log_hex("SDK_WANT_DCAL=", (unsigned long)want_dcal);
    a7r3_log_hex("SDK_WANT_FOCUS=", (unsigned long)want_focus);
    a7r3_log_hex("SDK_WANT_LUTDETAIL=", a7r3_file_exists(GATE_LUTDETAIL) ? 1UL : 0UL);

    /* V2.10 playback scope: install read-only mapping and its key/touch
     * callbacks in every full build.  Default mode is OFF.  Unlike the old
     * V1.80 waveform this also owns the touch route used by lv_wave. */
    if (full_features) {
        rc = a7r3_pb_wave_install();
        live |= A7R3A_LIFE_PB_WAVE;
        if (rc != 0 || !a7r3_pb_wave_is_ready()) {
            a7r3_log_hex("SDK_PBWAVE_DISABLED=", (unsigned long)(-rc));
            a7r3_pb_wave_remove();
            live &= ~A7R3A_LIFE_PB_WAVE;
        } else {
            a7r3_log_hex("SDK_PBWAVE_INSTALLED=", 1UL);
        }
    }
    /* V2.10 rear-LCD 60fps.  Its hook stays passive while the menu option is
     * off; the installer is fail-closed and never aborts the rest of the
     * feature set when the runtime resolver cannot prove both symbols. */
    if (full_features) {
        rc = a7r3_rear_lcd60_install();
        live |= A7R3A_LIFE_REAR_LCD60;
        if (rc != 0 || !a7r3_rear_lcd60_is_ready()) {
            a7r3_log_hex("SDK_RLCD60_DISABLED=", (unsigned long)(-rc));
            a7r3_rear_lcd60_remove();
            live &= ~A7R3A_LIFE_REAR_LCD60;
        } else {
            a7r3_log_hex("SDK_RLCD60_INSTALLED=", 1UL);
        }
    }
    /* V2.10 live-view scope.  The mode defaults to OFF; install only maps the
     * documented read-only scroll buffers.  A failed map disables just this
     * feature and never aborts the rest of the menu. */
    if (full_features) {
        rc = a7r3_audio_pos_install();
        live |= A7R3A_LIFE_AUDIO_POS;
        if (rc != 0) {
            a7r3_log_hex("SDK_AUDIOPOS_DISABLED=", (unsigned long)(-rc));
            a7r3_audio_pos_remove();
            live &= ~A7R3A_LIFE_AUDIO_POS;
        }
    }
    if (full_features) {
        rc = a7r3_lv_wave_install();
        live |= A7R3A_LIFE_LV_WAVE;
        if (rc != 0 || !a7r3_lv_wave_is_ready()) {
            a7r3_log_hex("SDK_LVWAVE_DISABLED=", (unsigned long)(-rc));
            a7r3_lv_wave_remove();
            live &= ~A7R3A_LIFE_LV_WAVE;
        } else {
            a7r3_log_hex("SDK_LVWAVE_INSTALLED=", 1UL);
        }
    }
    if (mask & 16u) {
        if (a7r3_file_exists(GATE_NOSFX)) {
            a7r3_log_str("SDK_SFX_SKIPPED\n");
        } else if (default_config && !want_focus) {
            /* Historical device tests recorded a crash inside the installer;
             * never enable it without an explicit gate opt-in. */
            a7r3_log_str("SDK_SFX_SKIPPED_DEFAULT\n");
        } else {
            rc = a7r3_shutter_sfx_install();
            live |= A7R3A_LIFE_SFX;
            if (rc != 0) {
                a7r3_log_hex("SDK_SFX_INSTALL_ERR=", (unsigned long)(-rc));
                abort_init(&live, "shutter_sfx");
                return (void *)0;
            }
            a7r3_shutter_sfx_refresh_state();
        }
    }
    if (mask & 32u) {
        rc = a7r3_menu_touch_install();
        live |= A7R3A_LIFE_TOUCH;
        if (rc != 0) {
            a7r3_log_hex("SDK_MTOUCH_INSTALL_ERR=", (unsigned long)(-rc));
            abort_init(&live, "menu_touch");
            return (void *)0;
        }
        /* Enable touch before the optional modules.  If one of them stalls
         * during install, the already-installed native UI input path is at
         * least left in its enabled state. */
        if (a7r3_menu_touch_get_enabled() == 0) {
            a7r3_menu_touch_set_enabled(1);
            a7r3_log_hex("SDK_MTOUCH_DEFAULT=", (unsigned long)a7r3_menu_touch_get_enabled());
            a7r3_log_hex("SDK_GESTURE_DEFAULT=", (unsigned long)a7r3_gesture_get_enabled());
        }
    }
    if (mask & 64u) {
        rc = a7r3_native_tab7_install();
        live |= A7R3A_LIFE_TAB7;
        if (rc != 0) {
            a7r3_log_hex("SDK_TAB7_INSTALL_ERR=", (unsigned long)(-rc));
            abort_init(&live, "native_tab7");
            return (void *)0;
        }
    }
    /* SA2 shoot-assist (景深合成 / 焦点记忆 A-B / 定时 B 门 / 延时 / EV-LUT 包围 /
     * EV Hold / SD 参数记忆).  Pure RAM.  Opt-out gate: /tmp_bt/addon_nosa.
     * It also owns ev_dial + config (installs/ticks/removes them). */
    if (!a7r3_file_exists("/tmp_bt/addon_nosa")) {
        rc = a7r3_shoot_assist_install();
        live |= A7R3A_LIFE_SHOOT;
        if (rc != 0) {
            a7r3_log_hex("SDK_SHOOT_INSTALL_ERR=", (unsigned long)(-rc));
            a7r3_shoot_assist_remove();
            live &= ~A7R3A_LIFE_SHOOT;
            a7r3_log_str("SDK_SHOOT_DISABLED\n");
        } else {
            a7r3_log_hex("SDK_SHOOT_INSTALLED=", 1UL);
        }
    } else {
        a7r3_log_str("SDK_SHOOT_SKIPPED_NOSA\n");
    }
    if (want_dcal) {
        rc = a7r3_display_cal_install();
        live |= A7R3A_LIFE_DCAL;
        if (rc != 0 || !a7r3_display_cal_is_ready()) {
            a7r3_log_hex("SDK_DCAL_INSTALL_ERR=", (unsigned long)(-rc));
            /* Optional direct-VPH feature: if /dev/mem is unavailable or the
             * display is in an unrecognised mode, disable only calibration.
             * Do not tear down the rest of the already-installed addon. */
            a7r3_display_cal_remove();
            live &= ~A7R3A_LIFE_DCAL;
            a7r3_log_str("SDK_DCAL_DISABLED\n");
            a7r3_dsb();
        } else {
            a7r3_log_hex("SDK_DCAL_INSTALLED=", 1UL);
        }
    } else if (full_features) {
        a7r3_log_str("SDK_DCAL_SKIPPED_OPT_IN\n");
    }
    if (full_features) {
        rc = a7r3_perf_fix_install();
        live |= A7R3A_LIFE_PERF;
        if (rc != 0 || !a7r3_perf_fix_is_ready()) {
            a7r3_log_str("SDK_PERF_NOT_READY\n");
            abort_init(&live, "perf_fix");
            return (void *)0;
        }
        a7r3_perf_fix_set_enabled(1);
        a7r3_log_hex("SDK_PERF_DEFAULT=", 1UL);
        a7r3_log_hex("SDK_PERF_EN=", (unsigned long)a7r3_perf_fix_get_enabled());
    }
    if (want_gesture) {
        a7r3_log_str("SDK_NEW_GESTURE_BEFORE\n");
        a7r3_gesture_install();
        live |= A7R3A_LIFE_GESTURE;
        /* install() leaves the module disabled by design; enable it for the
         * default configuration. */
        a7r3_gesture_set_enabled(1);
        a7r3_log_hex("SDK_GESTURE_EN=", (unsigned long)a7r3_gesture_get_enabled());
        a7r3_log_str("SDK_NEW_GESTURE_AFTER\n");
    }
    /* Install the independent SA-side switches BEFORE the LUT SD scan.
     * Issue #4: if a filesystem probe ever blocks, BULB14 / STAPLE / 5GHz
     * must already be live and the menu must not lose all of them. */
    if (full_features) {
        rc = a7r3_bulb14_install();
        live |= A7R3A_LIFE_BULB14;
        if (rc != 0) {
            a7r3_log_hex("SDK_BULB14_INSTALL_ERR=", (unsigned long)(-rc));
            abort_init(&live, "bulb14");
            return (void *)0;
        }
        rc = a7r3_staple_track_install();
        live |= A7R3A_LIFE_STAPLE;
        if (rc != 0) {
            a7r3_log_hex("SDK_STAPLE_INSTALL_ERR=", (unsigned long)(-rc));
            abort_init(&live, "staple_track");
            return (void *)0;
        }
        rc = a7r3_wifi5g_install();
        live |= A7R3A_LIFE_WIFI5G;
        if (rc != 0) {
            a7r3_log_hex("SDK_WIFI5G_INSTALL_ERR=", (unsigned long)(-rc));
            abort_init(&live, "wifi5g");
            return (void *)0;
        }
    }
    if (want_lut) {
        a7r3_log_str("SDK_NEW_LUT_BEFORE\n");
        rc = a7r3_lut_install();
        live |= A7R3A_LIFE_LUT;
        a7r3_log_str("SDK_NEW_LUT_AFTER\n");
        if (rc != 0) {
            a7r3_log_hex("SDK_LUT_INSTALL_ERR=", (unsigned long)(-rc));
            abort_init(&live, "lut");
            return (void *)0;
        }
        /* Idempotent gate check: ARMs only when the gate exists and the
         * loaded kernel reports ABI >= 3, then publishes the current Detail
         * group once.  Gate off leaves FL4 disarmed and writes no PP/CS. */
        a7r3_lut_detail_sync();
        if (want_lview) {
            a7r3_log_str("SDK_LUTVIEW_BEFORE\n");
            rc = a7r3_lut_view_install();
            live |= A7R3A_LIFE_LUT_VIEW;
            a7r3_log_str("SDK_LUTVIEW_AFTER\n");
            if (rc != 0) {
                a7r3_log_hex("SDK_LUTVIEW_INSTALL_ERR=", (unsigned long)(-rc));
                abort_init(&live, "lut_view");
                return (void *)0;
            }
        }
    }
    /* V2 focus bracket (包围对焦设置): the shutter-count source is the SFX
     * parse hook installed above for this default config. */
    if (want_focus) {
        rc = a7r3_focus_bracket_install();
        live |= A7R3A_LIFE_FOCUS_BRACKET;
        if (rc != 0 || !a7r3_focus_bracket_is_ready()) {
            a7r3_log_hex("SDK_FOCUS_INSTALL_ERR=", (unsigned long)(-rc));
            a7r3_focus_bracket_remove();
            live &= ~A7R3A_LIFE_FOCUS_BRACKET;
            a7r3_log_str("SDK_FOCUS_DISABLED\n");
        } else {
            a7r3_log_hex("SDK_FOCUS_INSTALLED=", 1UL);
        }
    }
    /* V2 focus-bracket sidebar: install only when the engine is ready.  It
     * drives the radial slot 4, the menu "open sidebar" row and the HUD. */
    if (live & A7R3A_LIFE_FOCUS_BRACKET) {
        rc = a7r3_focus_bracket_view_install();
        live |= A7R3A_LIFE_FB_VIEW;
        if (rc != 0 || !a7r3_focus_bracket_view_is_ready()) {
            a7r3_log_hex("SDK_FBVIEW_INSTALL_ERR=", (unsigned long)(-rc));
            a7r3_focus_bracket_view_remove();
            live &= ~A7R3A_LIFE_FB_VIEW;
            a7r3_log_hex("SDK_FBVIEW_INSTALLED=", 0UL);
        } else {
            a7r3_log_hex("SDK_FBVIEW_INSTALLED=", 1UL);
        }
    }
    /* V2.10 in-camera double exposure: optional, default off.  A failed
     * install disables only itself; the rest of the menu stays available. */
    if (full_features) {
        rc = a7r3_dexp_install();
        if (rc != 0 || !a7r3_dexp_is_ready()) {
            a7r3_log_hex("SDK_DEXP_INSTALL_ERR=", (unsigned long)(-rc));
            a7r3_dexp_remove();
            a7r3_log_hex("SDK_DEXP_INSTALLED=", 0UL);
        } else {
            live |= A7R3A_LIFE_DEXP;
            a7r3_log_hex("SDK_DEXP_INSTALLED=", 1UL);
        }
    }
    /* V2.10 circular quick menu.  Only the verified V2.10 core is wired;
     * DEXP sector omitted, focus-bracket slot 4 now backed by the real view. */
    if (full_features) {
        rc = a7r3_radial_menu_install();
        live |= A7R3A_LIFE_RADIAL;
        if (rc != 0 || !a7r3_radial_menu_is_ready()) {
            a7r3_log_hex("SDK_RADIAL_INSTALL_ERR=", (unsigned long)(-rc));
            a7r3_radial_menu_remove();
            live &= ~A7R3A_LIFE_RADIAL;
            a7r3_log_hex("SDK_RADIAL_INSTALLED=", 0UL);
        } else {
            a7r3_log_hex("SDK_RADIAL_INSTALLED=", 1UL);
        }
    }
    if (want_grid) {
        a7r3_log_str("SDK_NEW_GRID_BEFORE\n");
        rc = a7r3_frame_mask_install();
        live |= A7R3A_LIFE_MASK;
        a7r3_log_str("SDK_NEW_GRID_AFTER\n");
        if (rc != 0) {
            a7r3_log_hex("SDK_MASK_INSTALL_ERR=", (unsigned long)(-rc));
            abort_init(&live, "frame_mask");
            return (void *)0;
        }
        a7r3_log_hex("SDK_GRID_ENABLED=", 1UL);
    }
    /* Terminal success marker for the host-side admission gate.  It is only
     * reached after every module for this install mask has been attempted,
     * default touch has been enabled, and no abort path was taken. */
    a7r3_log_str("SDK_INSTALL_COMPLETE\n");

    for (;;) {
        unsigned now;
        unsigned mh = 0, gh = 0, th = 0;

        a7r3_nanosleep_ms(a7r3_menu_touch_get_enabled() ? 15u : 25u);
        now = a7r3_now_ms();

        /* 1 Hz telemetry: is the touch pipeline actually seeing anything, and
         * is the native tab hook being hit? Without this a "no reaction" report
         * is indistinguishable from "hooks never installed". */
        if ((unsigned)(now - last_stat_ms) >= 1000u) {
            unsigned taps = 0, acts = 0;
            last_stat_ms = now;
            a7r3_log_hex("SDK_MT_EN=", (unsigned long)a7r3_menu_touch_get_enabled());
            a7r3_log_hex("SDK_FNTOUCH_HOOKED=", (unsigned long)a7r3_menu_touch_fn_hooked());
            a7r3_log_hex("SDK_FNTOUCH_HITS=", (unsigned long)a7r3_menu_touch_fn_hits());
            a7r3_menu_touch_fn_report();
            if (a7r3_menu_touch_take_stats(&taps, &acts)) {
                a7r3_log_hex("SDK_MTOUCH_TAPS=", (unsigned long)taps);
                a7r3_log_hex("SDK_MTOUCH_ACTS=", (unsigned long)acts);
            }
            a7r3_native_tab7_take_stats(&mh, &gh, &th);
            a7r3_log_hex("SDK_TAB7_MLT_HITS=", (unsigned long)mh);
            a7r3_log_hex("SDK_TAB7_MGR_HITS=", (unsigned long)gh);
            a7r3_log_hex("SDK_TAB7_TXT_HITS=", (unsigned long)th);
        }

        if ((unsigned)(now - last_gate_ms) >= 200u) {
            last_gate_ms = now;
            if (a7r3_file_exists(GATE_QUIT)) {
                /* Unconditional teardown of everything this worker installed.
                 * Never gate cleanup on addon_new: optional features are part
                 * of the normal configuration. */
                retire_modules(&live);
                a7r3_log_hex("SDK_QUIT_LIVE=", (unsigned long)live);
                if (live != 0u && quit_lut_tries < 25u) {
                    /* LUT Detail DISARM is still failing (-16/-5): keep the
                     * worker alive for a bounded 5 s so the normal 200 ms LUT
                     * sync can retry with backoff.  On success the next pass
                     * clears the last lifecycle bit and quits normally. */
                    quit_lut_tries++;
                    a7r3_log_hex("SDK_QUIT_RETRY=", (unsigned long)quit_lut_tries);
                } else {
                    if (live != 0u)
                        a7r3_log_hex("SDK_QUIT_UNRESTORED=", (unsigned long)live);
                    /* The host waits for this acknowledgement before deleting
                     * the live marker or claiming that re-injection is safe. */
                    a7r3_unlink("/tmp_bt/addon_live");
                    a7r3_unlink(GATE_QUIT);
                    {
                        int fd = a7r3_open("/tmp_bt/addon_quit_done",
                                           A7R3_O_WRONLY | A7R3_O_CREAT, 0644);
                        if (fd >= 0)
                            a7r3_close(fd);
                    }
                    a7r3_log_str("SDK_A7R3A_PORT_QUIT\n");
                    return (void *)0;
                }
            }
            /* Live gate switch: removing /tmp_bt/addon_lutdetail sends DISARM
             * (restores PP/CS); adding it arms and publishes once. */
            if (live & A7R3A_LIFE_LUT)
                a7r3_lut_detail_sync();
        }

        if ((unsigned)(now - last_sfx_ms) >= 100u) {
            last_sfx_ms = now;
            a7r3_shutter_sfx_refresh_state();
        }

        if (want_gesture)
            a7r3_gesture_tick();
        if (want_lview)
            a7r3_lut_view_tick();
        if (want_grid)
            a7r3_frame_mask_tick();
        if (live & A7R3A_LIFE_DCAL)
            a7r3_display_cal_tick();
        if (live & A7R3A_LIFE_SHOOT)
            a7r3_shoot_assist_tick();     /* ticks its owned evdial + config too */
        a7r3_menu_touch_tick();
        /* pb_focus tick is optional: /tmp_bt/addon_notick keeps the hooks but
         * stops the 20 ms poll, to tell a bad hook apart from a bad poll. */
        if (!a7r3_file_exists("/tmp_bt/addon_notick"))
            a7r3_pb_focus_tick(0);
        /* V1.80: playback waveform ~100 ms (upstream cadence). */
        if ((unsigned)(now - last_wave_ms) >= 100u) {
            last_wave_ms = now;
            a7r3_pb_wave_tick();
        }
        a7r3_lv_wave_tick();
        a7r3_audio_pos_set_moved(a7r3_lv_wave_get_mode() != A7R3_LV_WAVE_OFF);
        if (live & A7R3A_LIFE_DEXP)
            a7r3_dexp_tick();
        if (live & A7R3A_LIFE_RADIAL)
            a7r3_radial_menu_tick();
        if (live & A7R3A_LIFE_FB_VIEW)
            a7r3_focus_bracket_view_tick();

        if (want_grid) {
            a7r3_log_hex("SDK_MASK_HITS=", a7r3_frame_mask_stat(0));
            a7r3_log_hex("SDK_MASK_APPS=", a7r3_frame_mask_stat(1));
            a7r3_log_hex("SDK_MASK_LINES=", a7r3_frame_mask_stat(2));
        }
        if (a7r3_native_tab7_take_stats(&mh, &gh, &th))
            a7r3_log_hex("SDK_TAB7_MLT_HITS=", (unsigned long)mh);
    }
}

#ifndef A7R3A_FULL_BUILD
/*
 * -Core / -Release do not link a7r3_lut.c (a7r3a_stubs.c covers the old LUT
 * API).  Keep those builds linkable now that entry + native_tab7 reference
 * the ABI3 Detail helpers; in the full build the real module symbols win.
 */
#define A7R3A_LUTDET_WEAK __attribute__((weak))
A7R3A_LUTDET_WEAK int  a7r3_lut_detail_get_level(void) { return 0; }
A7R3A_LUTDET_WEAK void a7r3_lut_detail_set_level(int idx) { (void)idx; }
A7R3A_LUTDET_WEAK int  a7r3_lut_detail_get_mode(void) { return 0; }
A7R3A_LUTDET_WEAK void a7r3_lut_detail_set_mode(int idx) { (void)idx; }
A7R3A_LUTDET_WEAK int  a7r3_lut_detail_get_vh(void) { return 2; }
A7R3A_LUTDET_WEAK void a7r3_lut_detail_set_vh(int idx) { (void)idx; }
A7R3A_LUTDET_WEAK int  a7r3_lut_detail_get_bw(void) { return 0; }
A7R3A_LUTDET_WEAK void a7r3_lut_detail_set_bw(int idx) { (void)idx; }
A7R3A_LUTDET_WEAK int  a7r3_lut_detail_get_limit(void) { return 0; }
A7R3A_LUTDET_WEAK void a7r3_lut_detail_set_limit(int idx) { (void)idx; }
A7R3A_LUTDET_WEAK int  a7r3_lut_detail_get_crisp(void) { return 0; }
A7R3A_LUTDET_WEAK void a7r3_lut_detail_set_crisp(int idx) { (void)idx; }
A7R3A_LUTDET_WEAK int  a7r3_lut_detail_get_hi(void) { return 0; }
A7R3A_LUTDET_WEAK void a7r3_lut_detail_set_hi(int idx) { (void)idx; }
A7R3A_LUTDET_WEAK void a7r3_lut_detail_reset(void) {}
A7R3A_LUTDET_WEAK int  a7r3_lut_detail_available(void) { return 0; }
A7R3A_LUTDET_WEAK void a7r3_lut_detail_sync(void) {}
A7R3A_LUTDET_WEAK int  a7r3_lut_detail_disarm(void) { return 0; }
A7R3A_LUTDET_WEAK int  a7r3_lut_try_remove(void) { return 0; }
#endif /* !A7R3A_FULL_BUILD */

__attribute__((constructor)) static void a7r3a_port_ctor(void)
{
    unsigned long tid = 0;
    int (*volatile pcreate)(unsigned long *, const void *,
                            void *(*)(void *), void *) = pthread_create;

    if (!a7r3_comm_is_im())
        return;
    if (!a7r3_file_exists(GATE_ARM) || a7r3_file_exists(GATE_OFF))
        return;
    if (pcreate)
        pcreate(&tid, NULL, port_worker, NULL);
}
