/* a7r3a_entry.c - A7R3A port entry point (owned by this port, not upstream).
 *
 * Why we own the entry instead of using upstream's entries/demo_native_tab7.c:
 *   1. preflight: before a single hook is written, verify every hard-coded
 *      offset against the *running* firmware and log the verdict. A wrong
 *      offset then shows up as SDK_PF_<name>=bad instead of a crash.
 *   2. staging: the six proven modules start first; the newer ones
 *      (gesture / frame mask / LUT) only start when /tmp_bt/addon_new exists,
 *      so a regression can be bisected without rebuilding.
 *   3. the poisoned GetDispType hook is simply never installed (see PORT-NOTES).
 *
 * Gates (same paths as upstream, so tooling keeps working):
 *   /tmp_bt/addon_arm   must exist  -> arm
 *   /tmp_bt/addon_off   must not     -> disabled
 *   /tmp_bt/addon_quit  must not     -> unload on sight
 *   /tmp_bt/addon_new   optional     -> enable gesture/frame_mask/lut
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
#include "a7r3_lut.h"
#include "a7r3_lut_view.h"
#include "a7r3_bulb14.h"
#include "a7r3_staple_track.h"
#include "a7r3_perf_fix.h"
#include "a7r3_wifi5g.h"
#include "a7r3_pb_wave.h"
#include "a7r3_native_tab7.h"
#include "a7r3a_offsets.h"

#define GATE_ARM  "/tmp_bt/addon_arm"
#define GATE_OFF  "/tmp_bt/addon_off"
#define GATE_QUIT "/tmp_bt/addon_quit"
#define GATE_NEW  "/tmp_bt/addon_new"
#define GATE_GRID "/tmp_bt/addon_grid"
#define GATE_NOSFX "/tmp_bt/addon_nosfx"   /* A7R3A: UI-only bisect (no sfx) */
#define GATE_NOLVIEW "/tmp_bt/addon_nolview" /* V1.50: LUT stays, sidebar off */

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

static void preflight(void)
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
    int new_features;
    int want_gesture = 0, want_lut = 0, want_grid = 0, want_lview = 0;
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
    } else {
        int fd = a7r3_open("/tmp_bt/addon_live", A7R3_O_WRONLY | A7R3_O_CREAT, 0644);
        if (fd >= 0)
            a7r3_close(fd);
    }

    preflight();
    tp_probe();

    /* dry run: prove the loader + preflight on the real firmware without
     * installing a single hook. Create /tmp_bt/addon_dry to use it. */
    if (a7r3_file_exists("/tmp_bt/addon_dry")) {
        a7r3_log_str("SDK_DRY_ONLY_OK\n");
        return (void *)0;
    }

    mask = install_mask();
    /* no gate at all = everything proven on the device, shutter sound included. */
    if (mask == 0u)
        mask = 0x7Fu;   /* i1 i2 i3 i4 i5 i6 i7 - sfx is proven now */
    a7r3_log_hex("SDK_INSTALL_MASK=", (unsigned long)mask);

    if (mask == 0u || (mask & 1u)) {
        int ioctl_rc;
        if (a7r3_fb_open() != 0) {
            a7r3_log_str("SDK_FB_FAIL\n");
            return (void *)0;
        }
        ioctl_rc = a7r3_fb_install_ioctl_hook();
        /* The panel compositor (LUT sidebar) runs inside this hook, so a silent
         * failure here would only show up much later as "no overlay". */
        a7r3_log_hex("SDK_IOCTL_RC=",
                     (ioctl_rc >= 0) ? 1UL : (unsigned long)(-ioctl_rc));
        a7r3_fb_set_guard_active(0);
    }

    /* ---- proven core, one level at a time --------------------------- */
    if (mask == 0u || (mask & 2u)) {
        a7r3_input_install();
        a7r3_input_set_swallow(0, 0);
    }
    if (mask == 0u || (mask & 4u))
        a7r3_dual_hud_install();
    if (mask == 0u || (mask & 8u))
        a7r3_pb_focus_install();
    /* V1.80: 相册显示增强的波形图。只读映射 /dev/mem（回放缓冲 + VPH 页），
     * 靠 fb 叠加层绘制；默认关闭，由菜单开启。需要 pb_focus 的回放状态与
     * fb ioctl 钩子，所以放在两者之后。 */
    if (mask == 0u || ((mask & 8u) && (mask & 1u)))
        a7r3_pb_wave_install();
    if (mask == 0u || (mask & 16u)) {
        /* A7R3A: /tmp_bt/addon_nosfx keeps the whole menu but never installs
         * the shutter-sound module, so "menu/touch broken" and "sfx broken"
         * can be told apart in one boot. */
        if (a7r3_file_exists(GATE_NOSFX)) {
            a7r3_log_str("SDK_SFX_SKIPPED\n");
        } else {
            a7r3_shutter_sfx_install();
            a7r3_shutter_sfx_refresh_state();
        }
    }
    if (mask == 0u || (mask & 32u))
        a7r3_menu_touch_install();
    if (mask == 0u || (mask & 64u)) {
        if (a7r3_native_tab7_install() != 0)
            a7r3_log_str("SDK_TAB7_INSTALL_ERR\n");
    }
    /* V1.50 UI 60 fps: on by default (user request).  The 7th-tab switch still
     * turns it off, and a module whose hooks failed to install stays inert
     * because set_enabled() checks readiness. */
    a7r3_perf_fix_install();
    if (a7r3_perf_fix_is_ready()) {
        a7r3_perf_fix_set_enabled(1);
        a7r3_log_hex("SDK_PERF_DEFAULT=", 1UL);
        a7r3_log_hex("SDK_PERF_EN=", (unsigned long)a7r3_perf_fix_get_enabled());
    } else {
        a7r3_log_str("SDK_PERF_NOT_READY\n");
    }

    /* ---- newer modules, opt-in -------------------------------------- */
    new_features = a7r3_file_exists(GATE_NEW);
    /* gesture / lut are on by default: they are proven-safe and the 7th-tab
     * items look "disabled" when the module is not installed. Opt out with
     * addon_nogesture / addon_nolut; frame mask stays opt-in (offsets pending). */
    want_gesture = !a7r3_file_exists("/tmp_bt/addon_nogesture");
    /* LUT stays opt-in: its SD scan still calls into the camera FS stack and
     * has crashed on this firmware. Use -Gates lut only when debugging it. */
    /* LUT is on by default now: the drive acquisition follows the shutter-sound
     * pattern (proven on this body) and listing needs no kernel module. Opt out
     * with addon_nolut. */
    want_lut     = !a7r3_file_exists("/tmp_bt/addon_nolut");
    want_grid    = a7r3_file_exists(GATE_GRID);
    a7r3_log_hex("SDK_WANT_GESTURE=", (unsigned long)want_gesture);
    a7r3_log_hex("SDK_WANT_LUT=", (unsigned long)want_lut);
    a7r3_log_hex("SDK_WANT_GRID=", (unsigned long)want_grid);
    /* Enable touch (and gesture) BEFORE the optional modules: if one of them
     * stalls, the UI must still come up with touch working. */
    if ((mask == 0u || (mask & 32u)) && a7r3_menu_touch_get_enabled() == 0) {
        a7r3_menu_touch_set_enabled(1);
        a7r3_log_hex("SDK_MTOUCH_DEFAULT=", (unsigned long)a7r3_menu_touch_get_enabled());
        a7r3_log_hex("SDK_GESTURE_DEFAULT=", (unsigned long)a7r3_gesture_get_enabled());
    }
    if (want_gesture) {
        a7r3_log_str("SDK_NEW_GESTURE_BEFORE\n");
        a7r3_gesture_install();
        /* install() leaves the module disabled by design; the switch lives in
         * the 7th tab. Enable it here so a bare gate run is testable. */
        a7r3_gesture_set_enabled(1);
        a7r3_log_hex("SDK_GESTURE_EN=", (unsigned long)a7r3_gesture_get_enabled());
        a7r3_log_str("SDK_NEW_GESTURE_AFTER\n");
    }
    if (want_lut) {
        a7r3_log_str("SDK_NEW_LUT_BEFORE\n");
        a7r3_lut_install();
        a7r3_log_str("SDK_NEW_LUT_AFTER\n");
        /* V1.50: the sidebar needs the frame buffer + input hooks, so it only
         * comes up when i1 and i2 are in the mask and addon_nolview is absent. */
        want_lview = want_lut &&
                     (mask == 0u || ((mask & 1u) && (mask & 2u))) &&
                     !a7r3_file_exists(GATE_NOLVIEW);
        a7r3_log_hex("SDK_WANT_LVIEW=", (unsigned long)want_lview);
        if (want_lview) {
            a7r3_log_str("SDK_LUTVIEW_BEFORE\n");
            a7r3_lut_view_install();
            a7r3_log_str("SDK_LUTVIEW_AFTER\n");
        }
    }
    /* 14-bit BULB RAW: the user-space half only caches state; the kernel module
     * verifies the running image before touching the 96-byte block. */
    a7r3_bulb14_install();
    /* STAPLE 追踪 AF：内核侧才真正改内存，这里只登记状态（默认关）。 */
    a7r3_staple_track_install();
    /* V1.77: 5GHz Wi-Fi。只挂 GOT 槽与三处 .text imm8，未开启时全程透传；
     * 库或字节位点不符时 install() 内部置 ready=0，菜单行自动置灰。 */
    a7r3_wifi5g_install();
    /* frame mask still has 8 unverified offsets; it fails closed on its own
     * (SDK_MASK_MISMATCH) but we keep it behind its own gate anyway. */
    /* Touch and gesture share one tap stream: enabling touch also enables
     * gesture. Do it once, after every install, so a fresh injection is usable
     * without touching the 7th-tab switches first. */
    if ((mask == 0u || (mask & 32u)) && a7r3_menu_touch_get_enabled() == 0) {
        a7r3_menu_touch_set_enabled(1);
        a7r3_log_hex("SDK_MTOUCH_DEFAULT=", (unsigned long)a7r3_menu_touch_get_enabled());
        a7r3_log_hex("SDK_GESTURE_DEFAULT=", (unsigned long)a7r3_gesture_get_enabled());
    }

    if (want_grid) {
        a7r3_log_str("SDK_NEW_GRID_BEFORE\n");
        a7r3_frame_mask_install();
        a7r3_log_str("SDK_NEW_GRID_AFTER\n");
        a7r3_log_hex("SDK_GRID_ENABLED=", 1UL);
    }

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
                a7r3_input_set_ev_dial_shield(0);
                a7r3_dual_hud_set_enabled(0);
                a7r3_pb_focus_set_enabled(0);
                a7r3_shutter_sfx_set_enabled(0);
                a7r3_menu_touch_set_enabled(0);
                a7r3_perf_fix_remove();
                if (new_features) {
                    a7r3_gesture_set_enabled(0);
                    a7r3_lut_select(0);
                    if (want_lview)
                        a7r3_lut_view_remove();
                    a7r3_bulb14_remove();
                    a7r3_staple_track_remove();
                    a7r3_wifi5g_remove();
                    a7r3_native_tab7_remove();
                    a7r3_lut_remove();
                    a7r3_gesture_remove();
                } else {
                    a7r3_native_tab7_remove();
                }
                a7r3_menu_touch_remove();
                a7r3_shutter_sfx_uninstall();
                a7r3_pb_focus_remove();
                a7r3_pb_wave_remove();
                a7r3_dual_hud_remove();
                a7r3_input_remove();
                a7r3_fb_remove_ioctl_hook();
                a7r3_fb_close();
                a7r3_log_str("SDK_A7R3A_PORT_QUIT\n");
                return (void *)0;
            }
        }

        if ((unsigned)(now - last_sfx_ms) >= 500u) {
            last_sfx_ms = now;
            a7r3_shutter_sfx_refresh_state();
        }

        if (want_gesture)
            a7r3_gesture_tick();
        if (want_lview)
            a7r3_lut_view_tick();
        if (want_grid)
            a7r3_frame_mask_tick();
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

        if (want_grid) {
            a7r3_log_hex("SDK_MASK_HITS=", a7r3_frame_mask_stat(0));
            a7r3_log_hex("SDK_MASK_APPS=", a7r3_frame_mask_stat(1));
            a7r3_log_hex("SDK_MASK_LINES=", a7r3_frame_mask_stat(2));
        }
        if (a7r3_native_tab7_take_stats(&mh, &gh, &th))
            a7r3_log_hex("SDK_TAB7_MLT_HITS=", (unsigned long)mh);
    }
}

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
























