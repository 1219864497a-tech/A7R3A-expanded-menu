#include "a7r3_perf_fix.h"
#include "a7r3_sys.h"

/* Verified A7R3 v3.10 libObj.so offsets (Thumb, bit 0 = 1) */
#define LIBOBJ_PLT0_OFF             0x000fc3dcUL
#define LIBOBJ_WS_GET_INST          0x005cc8b9UL
#define LIBOBJ_SET_KEY_REPEAT       0x003c0e01UL
#define LIBOBJ_ANIM_START           0x003d6081UL
#define LIBOBJ_ANIM_INIT            0x003d63b3UL
#define LIBOBJ_FLEX_REQ_ANIM        0x004085f9UL
#define LIBOBJ_GRID_SCROLL_DIR      0x003d6ae7UL
#define LIBOBJ_GRID_SET_AREA        0x003d756dUL
#define LIBOBJ_GRID_SCROLL_IIB      0x003d8dcbUL

/* Verified A7R3 v3.10 viewUnified2.so & libObj.so GOT slots */
#define VU2_PLT0_OFF                0x00152c38UL
#define VU2_GOT_SET_KEY_REPEAT      0x008cb014UL
#define VU2_GOT_ANIM_START          0x008cb654UL
#define VU2_GOT_ANIM_INIT           0x008cbae8UL
#define VU2_GOT_FLEX_REQ_ANIM       0x008ccf14UL
#define VU2_GOT_GRID_SCROLL_DIR     0x008ccb28UL
#define VU2_GOT_GRID_SET_AREA       0x008cba2cUL
#define VU2_GOT_GRID_SCROLL_IIB     0x008cc2c4UL

#define LIBOBJ_GOT_ANIM_INIT        0x0121aff8UL
#define LIBOBJ_GOT_GRID_SET_AREA    0x0121af24UL

#define PF_MAX_REPEAT0              60
#define PF_MAX_REPEAT               25
#define PF_ANIM_CNT_OFF             0x170u
#define PF_ANIM_SANITY              0x1000u
#define PF_MAX_ANIM_FRAMES          4u

#define PF_GRID_INTERP_OFF          0x364u
#define PF_FLOAT_0_50               0x3F000000u
#define PF_FLOAT_0_65               0x3F266666u

#define PF_WS_FRAMESTEP_OFF         0x480u
#define PF_GOT_SLOT_COUNT           9u

typedef void *(*ws_get_inst_fn)(void);
typedef uint32_t (*set_key_repeat_fn)(int key_code, int stop, int repeat0, int repeat);
typedef void (*anim_start_fn)(void *self, int flag);
typedef void (*anim_init_fn)(void *self, int enable, uint32_t target, uint32_t frames);
typedef void (*flex_req_anim_fn)(void *self, uint32_t pt, uint32_t a, uint32_t b,
                                 uint32_t c, uint32_t d);
typedef void (*grid_scroll_dir_fn)(void *self, uint32_t dir, uint32_t mode, uint32_t step,
                                   uint32_t anim, uint32_t fval);
typedef void (*grid_set_area_fn)(void *self, int pos, uint32_t foff, uint32_t anim);
typedef void (*grid_scroll_iib_fn)(void *self, int x, int y, uint32_t anim);

static int g_pf_installed;
static int g_pf_ready;
static volatile int g_pf_enabled;

static int g_ws_patched;
static uint32_t g_ws_orig_step;

static ws_get_inst_fn     g_ws_get_inst;
static set_key_repeat_fn  g_real_set_key_repeat;
static anim_start_fn      g_real_anim_start;
static anim_init_fn       g_real_anim_init;
static flex_req_anim_fn   g_real_flex_req_anim;
static grid_scroll_dir_fn g_real_grid_scroll_dir;
static grid_set_area_fn   g_real_grid_set_area;
static grid_scroll_iib_fn g_real_grid_scroll_iib;

static volatile unsigned long *g_got_slots[PF_GOT_SLOT_COUNT];
static unsigned long g_got_orig[PF_GOT_SLOT_COUNT];

static uint32_t shorten_frames(uint32_t cur)
{
    uint32_t target = (cur * 43691u) >> 17; /* ~cur / 3 without __aeabi_uidiv */
    if (target < 2u)
        target = 2u;
    if (target > PF_MAX_ANIM_FRAMES)
        target = PF_MAX_ANIM_FRAMES;
    return target;
}

static void tune_anim_frames(void *self)
{
    volatile uint32_t *frames;
    uint32_t cur;

    if (!self)
        return;
    frames = (volatile uint32_t *)((uintptr_t)self + PF_ANIM_CNT_OFF);
    if (!a7r3_pm_writable((const void *)frames, 4u))
        return;
    cur = *frames;
    if (cur > PF_MAX_ANIM_FRAMES && cur < PF_ANIM_SANITY)
        *frames = shorten_frames(cur);
}

static void boost_grid_interp(void *self)
{
    volatile uint32_t *rate;
    uint32_t cur;

    if (!self)
        return;
    rate = (volatile uint32_t *)((uintptr_t)self + PF_GRID_INTERP_OFF);
    if (!a7r3_pm_writable((const void *)rate, 4u))
        return;
    cur = *rate;
    if (cur > 0u && cur < PF_FLOAT_0_50)
        *rate = PF_FLOAT_0_65;
}

__attribute__((noinline))
static uint32_t hook_set_key_repeat(int key_code, int stop, int repeat0, int repeat)
{
    if (g_pf_enabled && stop == 0) {
        if (repeat0 > PF_MAX_REPEAT0)
            repeat0 = PF_MAX_REPEAT0;
        if (repeat > PF_MAX_REPEAT)
            repeat = PF_MAX_REPEAT;
    }
    return g_real_set_key_repeat(key_code, stop, repeat0, repeat);
}

__attribute__((noinline))
static void hook_anim_start(void *self, int flag)
{
    if (g_pf_enabled)
        tune_anim_frames(self);
    g_real_anim_start(self, flag);
}

__attribute__((noinline))
static void hook_anim_init(void *self, int enable, uint32_t target, uint32_t frames)
{
    if (g_pf_enabled && frames > PF_MAX_ANIM_FRAMES && frames < PF_ANIM_SANITY)
        frames = shorten_frames(frames);
    g_real_anim_init(self, enable, target, frames);
}

__attribute__((noinline))
static void hook_flex_req_anim(void *self, uint32_t pt, uint32_t a, uint32_t b,
                               uint32_t c, uint32_t d)
{
    if (g_pf_enabled)
        tune_anim_frames(self);
    g_real_flex_req_anim(self, pt, a, b, c, d);
}

__attribute__((noinline))
static void hook_grid_scroll_dir(void *self, uint32_t dir, uint32_t mode, uint32_t step,
                                 uint32_t anim, uint32_t fval)
{
    if (g_pf_enabled)
        boost_grid_interp(self);
    g_real_grid_scroll_dir(self, dir, mode, step, anim, fval);
}

__attribute__((noinline))
static void hook_grid_set_area(void *self, int pos, uint32_t foff, uint32_t anim)
{
    if (g_pf_enabled)
        boost_grid_interp(self);
    g_real_grid_set_area(self, pos, foff, anim);
}

__attribute__((noinline))
static void hook_grid_scroll_iib(void *self, int x, int y, uint32_t anim)
{
    if (g_pf_enabled)
        boost_grid_interp(self);
    g_real_grid_scroll_iib(self, x, y, anim);
}

static int install_got_slot(unsigned idx, unsigned long owner_base, unsigned long got_off,
                            unsigned long plt0_off, unsigned long real_va, unsigned long hook_va)
{
    volatile unsigned long *slot = (volatile unsigned long *)(owner_base + got_off);
    unsigned long cur;

    if (!a7r3_pm_writable((const void *)slot, 4u))
        return 0;
    cur = *slot;
    if (cur != real_va && cur != (owner_base + plt0_off))
        return 0;

    g_got_orig[idx] = cur;
    g_got_slots[idx] = slot;
    a7r3_dsb();
    *slot = hook_va;
    a7r3_dsb();
    return 1;
}

int a7r3_perf_fix_install(void)
{
    unsigned long obj_base, vu2_base;
    unsigned hits = 0u;

    if (g_pf_installed)
        return g_pf_ready ? 0 : -1;

    g_pf_installed = 1;
    g_pf_ready = 0;
    g_pf_enabled = 0;
    g_ws_patched = 0;

    obj_base = a7r3_mod_base("/libObj.so");
    vu2_base = a7r3_mod_base("/viewUnified2.so");
    if (!obj_base) {
        a7r3_log_str("SDK_PF_NO_LIBOBJ\n");
        return -1;
    }

    g_ws_get_inst          = (ws_get_inst_fn)    (obj_base + LIBOBJ_WS_GET_INST);
    g_real_set_key_repeat  = (set_key_repeat_fn) (obj_base + LIBOBJ_SET_KEY_REPEAT);
    g_real_anim_start      = (anim_start_fn)     (obj_base + LIBOBJ_ANIM_START);
    g_real_anim_init       = (anim_init_fn)      (obj_base + LIBOBJ_ANIM_INIT);
    g_real_flex_req_anim   = (flex_req_anim_fn)  (obj_base + LIBOBJ_FLEX_REQ_ANIM);
    g_real_grid_scroll_dir = (grid_scroll_dir_fn)(obj_base + LIBOBJ_GRID_SCROLL_DIR);
    g_real_grid_set_area   = (grid_set_area_fn)  (obj_base + LIBOBJ_GRID_SET_AREA);
    g_real_grid_scroll_iib = (grid_scroll_iib_fn)(obj_base + LIBOBJ_GRID_SCROLL_IIB);

    if (vu2_base) {
        hits += (unsigned)install_got_slot(0u, vu2_base, VU2_GOT_SET_KEY_REPEAT, VU2_PLT0_OFF,
            (unsigned long)g_real_set_key_repeat, (unsigned long)(uintptr_t)&hook_set_key_repeat);
        hits += (unsigned)install_got_slot(1u, vu2_base, VU2_GOT_ANIM_START, VU2_PLT0_OFF,
            (unsigned long)g_real_anim_start, (unsigned long)(uintptr_t)&hook_anim_start);
        hits += (unsigned)install_got_slot(2u, vu2_base, VU2_GOT_ANIM_INIT, VU2_PLT0_OFF,
            (unsigned long)g_real_anim_init, (unsigned long)(uintptr_t)&hook_anim_init);
        hits += (unsigned)install_got_slot(3u, vu2_base, VU2_GOT_FLEX_REQ_ANIM, VU2_PLT0_OFF,
            (unsigned long)g_real_flex_req_anim, (unsigned long)(uintptr_t)&hook_flex_req_anim);
        hits += (unsigned)install_got_slot(4u, vu2_base, VU2_GOT_GRID_SCROLL_DIR, VU2_PLT0_OFF,
            (unsigned long)g_real_grid_scroll_dir, (unsigned long)(uintptr_t)&hook_grid_scroll_dir);
        hits += (unsigned)install_got_slot(5u, vu2_base, VU2_GOT_GRID_SET_AREA, VU2_PLT0_OFF,
            (unsigned long)g_real_grid_set_area, (unsigned long)(uintptr_t)&hook_grid_set_area);
        hits += (unsigned)install_got_slot(6u, vu2_base, VU2_GOT_GRID_SCROLL_IIB, VU2_PLT0_OFF,
            (unsigned long)g_real_grid_scroll_iib, (unsigned long)(uintptr_t)&hook_grid_scroll_iib);
    }

    hits += (unsigned)install_got_slot(7u, obj_base, LIBOBJ_GOT_ANIM_INIT, LIBOBJ_PLT0_OFF,
        (unsigned long)g_real_anim_init, (unsigned long)(uintptr_t)&hook_anim_init);
    hits += (unsigned)install_got_slot(8u, obj_base, LIBOBJ_GOT_GRID_SET_AREA, LIBOBJ_PLT0_OFF,
        (unsigned long)g_real_grid_set_area, (unsigned long)(uintptr_t)&hook_grid_set_area);

    if (hits > 0u || a7r3_pm_readable((const void *)(obj_base + (LIBOBJ_WS_GET_INST & ~1UL)), 8u))
        g_pf_ready = 1;

    a7r3_log_hex("SDK_PF_INSTALL=", (unsigned long)hits);
    return g_pf_ready ? 0 : -1;
}

void a7r3_perf_fix_remove(void)
{
    unsigned i;

    if (!g_pf_installed)
        return;

    a7r3_perf_fix_set_enabled(0);

    for (i = 0u; i < PF_GOT_SLOT_COUNT; i++) {
        if (g_got_slots[i]) {
            *g_got_slots[i] = g_got_orig[i];
            g_got_slots[i] = NULL;
        }
    }
    a7r3_dsb();
    a7r3_nanosleep_ms(20u);

    g_pf_ready = 0;
    g_pf_installed = 0;
    a7r3_log_str("SDK_PF_REMOVED=1\n");
}

int a7r3_perf_fix_is_ready(void)
{
    return g_pf_ready;
}

int a7r3_perf_fix_get_enabled(void)
{
    return g_pf_enabled;
}

void a7r3_perf_fix_set_enabled(int on)
{
    void *ws;
    volatile uint32_t *step;

    if (!g_pf_ready)
        return;

    if (on) {
        g_pf_enabled = 1;
        ws = g_ws_get_inst ? g_ws_get_inst() : NULL;
        if (ws && !g_ws_patched) {
            step = (volatile uint32_t *)((uintptr_t)ws + PF_WS_FRAMESTEP_OFF);
            if (a7r3_pm_writable((const void *)step, 4u)) {
                g_ws_orig_step = *step;
                *step = 0u;
                a7r3_dsb();
                g_ws_patched = 1;
            }
        }
        a7r3_log_hex("SDK_PF_SET=", 1UL);
    } else {
        g_pf_enabled = 0;
        if (g_ws_patched) {
            ws = g_ws_get_inst ? g_ws_get_inst() : NULL;
            if (ws) {
                step = (volatile uint32_t *)((uintptr_t)ws + PF_WS_FRAMESTEP_OFF);
                if (a7r3_pm_writable((const void *)step, 4u)) {
                    *step = g_ws_orig_step;
                    a7r3_dsb();
                }
            }
            g_ws_patched = 0;
        }
        a7r3_log_hex("SDK_PF_SET=", 0UL);
    }
}

void a7r3_perf_fix_reset(void)
{
    a7r3_perf_fix_set_enabled(0);
}
