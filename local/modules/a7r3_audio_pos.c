/* Multi-instance pure-RAM relocation for Sony's native ACT_AudioLevelMeter
 * (ILCE-7RM3 v3.10).
 *
 * Hooks the writable RW vtable slot viewUnified2.so + 0x008b2a90 (slot[80],
 * called per update on the UI thread) and invokes libObj.so's exported
 * ux::wgtsys::Widget::{getLocalPos, setLocalPos} directly on the UI thread.
 *
 * Tracks up to 8 distinct ACT_AudioLevelMeter instances so DISP switches stay
 * relocated seamlessly, and saves each instance's original (x, y) to restore
 * cleanly on disable or unload.
 */
#include "a7r3_audio_pos.h"
#include "a7r3_sys.h"

#define VU2_ACT_AUDIO_SLOT80   0x008B2BD8UL  /* A7R3A CARRIED (r3a-libs 2026-12-23: ACT_AudioLevelMeter vtable slot 80 (RTTI 0x8B2A80)): was 0x008B2A90 */
#define LIBOBJ_SET_POS_OFF     (a7r3_rt_func("libObj.so", "_ZN2ux6wgtsys6Widget11setLocalPosERKNS_4core7Vector2E"))  /* A7R3A RT (sym): was 0x005C8FE5 */
#define LIBOBJ_GET_POS_OFF     (a7r3_rt_func("libObj.so", "_ZNK2ux6wgtsys6Widget11getLocalPosEv"))  /* A7R3A RT (sym): was 0x005C8FF3 */

/* Verified live on ILCE-7RM3 v3.10 via 0x202e0200 capture:
 * widget (300.0f, 68.0f) renders CH1/CH2 fully unclipped at x=304..538, y=92..135. */
#define TARGET_X_BITS          0x43960000u  /* 300.0f */
#define TARGET_Y_BITS          0x42880000u  /*  68.0f */

#define MAX_INST               8u

typedef void (*act_slot80_fn)(void *self);
typedef void (*set_pos_fn)(void *widget, const uint32_t pos_bits[2]);
typedef const uint32_t *(*get_pos_fn)(const void *widget);

struct meter_slot {
    void    *ptr;
    uint32_t orig_x;
    uint32_t orig_y;
};

static volatile unsigned long *g_slot;
static act_slot80_fn           g_orig_fn;
static set_pos_fn              g_set_pos;
static get_pos_fn              g_get_pos;

static struct meter_slot       g_inst[MAX_INST];
static volatile unsigned       g_inst_cnt;
static volatile int            g_want_move;
static volatile int            g_lock;

static int find_slot_locked(const void *self, unsigned n)
{
    unsigned i;
    for (i = 0u; i < n; i++) {
        if (g_inst[i].ptr == self)
            return (int)i;
    }
    return -1;
}

static void sync_instance_pos(void *self, int want_move)
{
    const uint32_t *cp;
    uint32_t tx, ty;
    int idx = -1;
    unsigned n;

    if (!self || !g_get_pos || !g_set_pos || !a7r3_pm_writable(self, 0x60u))
        return;

    cp = g_get_pos(self);
    if (!cp)
        return;

    if (__sync_lock_test_and_set(&g_lock, 1) == 0) {
        n = g_inst_cnt;
        idx = find_slot_locked(self, n);
        if (idx < 0 && n < MAX_INST) {
            g_inst[n].ptr = self;
            g_inst[n].orig_x = cp[0];
            g_inst[n].orig_y = cp[1];
            a7r3_dsb();
            idx = (int)n;
            g_inst_cnt = n + 1u;
        }
        __sync_lock_release(&g_lock);
    }

    if (idx < 0)
        return;

    if (want_move) {
        tx = TARGET_X_BITS;
        ty = TARGET_Y_BITS;
    } else {
        tx = g_inst[idx].orig_x;
        ty = g_inst[idx].orig_y;
    }

    if (cp[0] != tx || cp[1] != ty) {
        uint32_t np[2] = { tx, ty };
        g_set_pos(self, np);
    }
}

static void hook_act_slot80(void *self)
{
    sync_instance_pos(self, g_want_move);
    g_orig_fn(self);
}

int a7r3_audio_pos_install(void)
{
    unsigned long vu2_base, obj_base;

    if (g_slot)
        return 0;

    vu2_base = a7r3_mod_base("/viewUnified2.so");
    obj_base = a7r3_mod_base("/libObj.so");
    if (!vu2_base || !obj_base) {
        a7r3_log_str("SDK_AUDIOPOS=NO_BASE\n");
        return -1;
    }

    g_slot = (volatile unsigned long *)(vu2_base + VU2_ACT_AUDIO_SLOT80);
    if (!a7r3_pm_writable((const void *)g_slot, 4u)) {
        g_slot = NULL;
        a7r3_log_str("SDK_AUDIOPOS=VT_RO\n");
        return -2;
    }
    if (*g_slot != (vu2_base + 0x004A2F21UL)) {
        a7r3_log_hex("SDK_AUDIOPOS=TARGET_MISMATCH=", *g_slot);
        g_slot = NULL;
        return -3;
    }

    g_set_pos = (set_pos_fn)(obj_base + LIBOBJ_SET_POS_OFF);
    g_get_pos = (get_pos_fn)(obj_base + LIBOBJ_GET_POS_OFF);
    if (!g_set_pos || !g_get_pos) {
        a7r3_log_str("SDK_AUDIOPOS=RT_MISS\n");
        g_set_pos = NULL;
        g_get_pos = NULL;
        g_slot = NULL;
        return -4;
    }
    g_inst_cnt = 0u;
    g_want_move = 0;
    g_lock = 0;
    g_orig_fn = (act_slot80_fn)(*g_slot);
    a7r3_dsb();
    *g_slot = (unsigned long)(uintptr_t)&hook_act_slot80;
    a7r3_dsb();
    a7r3_log_str("SDK_AUDIOPOS_OK\n");
    return 0;
}

void a7r3_audio_pos_set_moved(int moved)
{
    int v = moved ? 1 : 0;
    if (g_want_move != v) {
        g_want_move = v;
        a7r3_dsb();
    }
}

int a7r3_audio_pos_is_moved(void)
{
    return g_want_move;
}

void a7r3_audio_pos_remove(void)
{
    if (!g_slot)
        return;

    /* Restore strictly on the UI thread via hook_act_slot80 (never call
     * setLocalPos from the worker thread on potentially stale DISP instances). */
    g_want_move = 0;
    a7r3_dsb();
    a7r3_nanosleep_ms(180u);

    if (*g_slot == (unsigned long)(uintptr_t)&hook_act_slot80) {
        *g_slot = (unsigned long)(uintptr_t)g_orig_fn;
        a7r3_dsb();
    }
    a7r3_nanosleep_ms(40u);

    g_inst_cnt = 0u;
    g_slot = NULL;
    g_orig_fn = NULL;
    g_set_pos = NULL;
    g_get_pos = NULL;
}
