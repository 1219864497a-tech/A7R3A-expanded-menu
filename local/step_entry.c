/* step_entry.c - staged bisect probe for the post-dlopen crash.
 *
 * Build with -DSTEP=n:
 *   1  constructor: log one line, return (no thread)
 *   2  + worker thread that logs
 *   3  + a7r3_maps_reload()
 *   4  + preflight of the 32 hook slots
 *   5  + touch (InfraTp) probe
 *
 * Each step logs a marker BEFORE doing the risky work, so the last marker in
 * /tmp_bt/addon.log tells us exactly which step died (when the log survives).
 */

#include "a7r3_sys.h"
#include "a7r3a_offsets.h"

#ifndef STEP
#define STEP 1
#endif

#define GATE_ARM "/tmp_bt/addon_arm"

extern int pthread_create(unsigned long *tid, const void *attr,
                          void *(*fn)(void *), void *arg)
    __attribute__((weak));

#define LIBOBJ_INFRATP_PTR 0x012D4FD4UL

struct pf1 { const char *lib; unsigned long off; };

static const struct pf1 PFS[] = {
    { "libObj.so", LIBOBJ_IOCTL_GOT },
    { "libObj.so", LIBOBJ_TEXT_SETSTR_ID_GOT },
    { "libObj.so", LIBOBJ_GET_PHY_GOT },
    { "viewUnified2.so", VU2_MLT_UPDATE_SLOT },
    { "viewUnified2.so", VU2_VSPB_SLOT_OPEN },
    { "libmpr.so", MPR_PLAY_SINGLE_REAL },
};

static void step_preflight(void)
{
    unsigned i, bad = 0;
    for (i = 0; i < sizeof(PFS) / sizeof(PFS[0]); i++) {
        unsigned long base = a7r3_mod_base(PFS[i].lib);
        if (!base) { bad++; continue; }
        {
            volatile unsigned long *p = (volatile unsigned long *)(uintptr_t)(base + PFS[i].off);
            if (!a7r3_pm_readable((const void *)p, 4u)) { bad++; continue; }
            (void)*p;
        }
    }
    a7r3_log_str("SDK_STEP4_PF_DONE\n");
    a7r3_log_hex("SDK_STEP4_BAD=", (unsigned long)bad);
}

static void step_tp(void)
{
    unsigned long obj = a7r3_mod_base("/libObj.so");
    const void *tp;
    if (!obj) { a7r3_log_str("SDK_STEP5_NO_OBJ\n"); return; }
    if (!a7r3_pm_readable((const void *)(obj + LIBOBJ_INFRATP_PTR), 4u)) {
        a7r3_log_str("SDK_STEP5_PTR_UNREADABLE\n");
        return;
    }
    tp = *(const void *const *)(obj + LIBOBJ_INFRATP_PTR);
    if (!tp || !a7r3_pm_readable(tp, 0x88u)) {
        a7r3_log_str("SDK_STEP5_PTR_NULL\n");
        return;
    }
    a7r3_log_hex("SDK_TP_W=", (unsigned long)*(const int *)((const char *)tp + 0x58));
    a7r3_log_hex("SDK_TP_H=", (unsigned long)*(const int *)((const char *)tp + 0x5c));
    a7r3_log_hex("SDK_TP_SX=", (unsigned long)*(const int *)((const char *)tp + 0x80));
    a7r3_log_hex("SDK_TP_SY=", (unsigned long)*(const int *)((const char *)tp + 0x84));
    a7r3_log_str("SDK_STEP5_TP_DONE\n");
}

static void *step_worker(void *arg)
{
    (void)arg;
#if STEP >= 2
    a7r3_log_str("SDK_STEP2_THREAD\n");
#endif
#if STEP >= 3
    a7r3_maps_reload();
    a7r3_log_str("SDK_STEP3_MAPS\n");
#endif
#if STEP >= 4
    step_preflight();
#endif
#if STEP >= 5
    step_tp();
#endif
    a7r3_log_str("SDK_STEP_DONE\n");
    return (void *)0;
}

__attribute__((constructor)) static void step_ctor(void)
{
    unsigned long tid = 0;
    int (*volatile pc)(unsigned long *, const void *,
                       void *(*)(void *), void *) = pthread_create;

#if STEP >= 1
    a7r3_log_init("/tmp_bt/addon.log");
    a7r3_log_str("SDK_STEP1_CTOR\n");
#endif
#if STEP >= 2
    if (!a7r3_comm_is_im())
        return;
    if (!a7r3_file_exists(GATE_ARM))
        return;
    if (pc)
        pc(&tid, NULL, step_worker, NULL);
#endif
}
