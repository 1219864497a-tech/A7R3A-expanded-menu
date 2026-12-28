/*
 * Camera platform layer for a7r3_shoot_assist_core.c on ILCE-7RM3A fw 1.00.
 *
 * Design constraints:
 *   - Zero strong undefined libc/libdl symbols: dlsym / dl_iterate_phdr are weak
 *     and we also parse PT_DYNAMIC / DT_HASH / DT_GNU_HASH directly from mapped
 *     ELF images, so dlopen with this repo's -nostdlib build keeps working.
 *   - No /dev/mem RTOS patching, no GOT hooking of osal_rcv_msg_tmo: timed BULB
 *     holds BLE S1+S2 via normal OSAL input messages and releases on schedule.
 *   - No Property-Manager writes on the Sony UI thread; only focus-memory SAVE
 *     (a read-only getFocusDistance() query) runs inline on UI request.
 */

#include "a7r3_shoot_assist.h"
#include "a7r3_shoot_assist_core.h"
#include "a7r3_sys.h"
#include "a7r3_input.h"
#include "a7r3_menu_touch.h"
#include "a7r3_lut_view.h"
#include "a7r3_display_cal.h"
#include "a7r3_native_tab7.h"
#include "a7r3_lut.h"
#include "a7r3_fb.h"
#include "a7r3_draw.h"
#include "a7r3_ev_dial.h"
#include "a7r3_config.h"

#include <stdint.h>

/* ---------------------------------------------------------------- weak libdl */

extern void *dlsym(void *handle, const char *symbol) __attribute__((weak));

struct sa_dl_phdr_info {
    uintptr_t addr;         /* dlpi_addr */
    const char *name;       /* dlpi_name */
    const void *phdr;       /* dlpi_phdr */
    uint16_t phnum;         /* dlpi_phnum */
};
extern int dl_iterate_phdr(int (*cb)(struct sa_dl_phdr_info *, size_t, void *),
                           void *data) __attribute__((weak));

/* OSAL primitives (same ABI as reference project ds_key / db_key). */
typedef int (*sa_osal_valloc_fn)(uint32_t qid, void **out, uint32_t size, int timeout);
typedef int (*sa_osal_snd_fn)(uint32_t qid, void *msg);

/* Camera wrappers (C++ mangled exports; static-like, no `this` required —
 * matches camera-verified calls in CamCorePilot reference product.c). */
typedef int (*sa_swh_fn)(signed char arg1, int dir);
typedef int (*sa_dist_fn)(void);
typedef int (*sa_cs_fn)(void);
typedef int (*sa_expmode_fn)(void);
typedef int (*sa_stopcap_fn)(int mode);
typedef void (*sa_evset_fn)(int bias, int mode, int is_attr);
typedef int  (*sa_evint_fn)(void);

static sa_swh_fn      g_fn_swh;
static sa_dist_fn     g_fn_dist;
static sa_cs_fn       g_fn_cs;
static sa_expmode_fn  g_fn_expmode;
static sa_stopcap_fn  g_fn_stopcap;
static sa_osal_valloc_fn g_fn_valloc;
static sa_osal_snd_fn    g_fn_snd;
static sa_evset_fn       g_fn_ev_set;
static sa_evint_fn       g_fn_ev_get;
static sa_evint_fn       g_fn_ev_step;

static uintptr_t sa_find_symbol(const char *name);

/* A7R3A fw1.00 viewUnified2.so verified offsets (Thumb +1). */
#define SA_VU2_EV_SET_BIAS   0x002c0315UL
#define SA_VU2_EV_GET_BIAS   0x002c03d1UL
#define SA_VU2_EV_GET_STEP   0x002c04a9UL

static int sa_resolve_ev_symbols(void)
{
    uintptr_t set_a = (uintptr_t)g_fn_ev_set;
    uintptr_t get_a = (uintptr_t)g_fn_ev_get;
    uintptr_t step_a = (uintptr_t)g_fn_ev_step;
    unsigned long vu2;

    if (!set_a)
        set_a = sa_find_symbol("_ZN33CmnViewModelWrpCameraExposureBias15setExposureBiasEiib");
    if (!get_a)
        get_a = sa_find_symbol("_ZN33CmnViewModelWrpCameraExposureBias15getExposureBiasEv");
    if (!step_a)
        step_a = sa_find_symbol("_ZN33CmnViewModelWrpCameraExposureBias19getExposureBiasStepEv");

    vu2 = a7r3_mod_base("/viewUnified2.so");
    if (vu2) {
        if (!set_a) {
            const uint16_t *p = (const uint16_t *)(vu2 + (SA_VU2_EV_SET_BIAS & ~1UL));
            if (a7r3_pm_readable(p, 4u) && *p == 0xe92du)
                set_a = vu2 + SA_VU2_EV_SET_BIAS;
        }
        if (!get_a) {
            const uint16_t *p = (const uint16_t *)(vu2 + (SA_VU2_EV_GET_BIAS & ~1UL));
            if (a7r3_pm_readable(p, 4u) && *p == 0xb590u)
                get_a = vu2 + SA_VU2_EV_GET_BIAS;
        }
        if (!step_a) {
            const uint16_t *p = (const uint16_t *)(vu2 + (SA_VU2_EV_GET_STEP & ~1UL));
            if (a7r3_pm_readable(p, 4u) && *p == 0xb590u)
                step_a = vu2 + SA_VU2_EV_GET_STEP;
        }
    }

    g_fn_ev_set = (sa_evset_fn)set_a;
    g_fn_ev_get = (sa_evint_fn)get_a;
    g_fn_ev_step = (sa_evint_fn)step_a;
    return (set_a && get_a && step_a) ? 1 : 0;
}

uintptr_t a7r3_shoot_assist_find_symbol(const char *name)
{
    if (!name)
        return 0u;
    return sa_find_symbol(name);
}

/* ---------------------------------------------------------------- ELF lookup */

#define SA_PT_DYNAMIC     2u
#define SA_DT_NULL        0
#define SA_DT_HASH        4
#define SA_DT_STRTAB      5
#define SA_DT_SYMTAB      6
#define SA_DT_GNU_HASH    0x6ffffef5u

static int sa_streq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static uint32_t sa_sysv_hash(const char *s)
{
    uint32_t h = 0, g;
    while (*s) {
        h = (h << 4u) + (uint32_t)(unsigned char)*s++;
        g = h & 0xf0000000u;
        if (g)
            h ^= g >> 24;
        h &= ~g;
    }
    return h;
}

static uint32_t sa_gnu_hash(const char *s)
{
    uint32_t h = 5381u;
    while (*s)
        h = (h * 33u) + (uint32_t)(unsigned char)*s++;
    return h;
}

/* In glibc PT_DYNAMIC pointer entries are relocated in place, but some ELF
 * images keep link-time offsets: resolve whichever candidate is mapped. */
static uintptr_t sa_dyn_ptr(uintptr_t load_bias, uint32_t val)
{
    if (!val)
        return 0u;
    if (load_bias && val < load_bias) {
        uintptr_t rebased = load_bias + (uintptr_t)val;
        if (a7r3_pm_readable((const void *)rebased, 4u))
            return rebased;
    }
    return (uintptr_t)val;
}

struct sa_sym_req {
    const char *name;
    uintptr_t   addr;
};

static void sa_search_image(uintptr_t load_bias, uintptr_t dyn_va, struct sa_sym_req *req)
{
    uintptr_t strtab = 0u, symtab = 0u, hash_va = 0u, gnu_hash_va = 0u;
    const volatile uint32_t *d = (const volatile uint32_t *)dyn_va;
    uint32_t i;

    if (!dyn_va || !a7r3_pm_readable((const void *)dyn_va, 16u))
        return;

    for (i = 0u; i < 2048u; i++) {
        uint32_t tag = d[i * 2u];
        uint32_t val = d[i * 2u + 1u];
        if (tag == (uint32_t)SA_DT_NULL)
            break;
        if (tag == (uint32_t)SA_DT_STRTAB)
            strtab = sa_dyn_ptr(load_bias, val);
        else if (tag == (uint32_t)SA_DT_SYMTAB)
            symtab = sa_dyn_ptr(load_bias, val);
        else if (tag == (uint32_t)SA_DT_HASH)
            hash_va = sa_dyn_ptr(load_bias, val);
        else if (tag == SA_DT_GNU_HASH)
            gnu_hash_va = sa_dyn_ptr(load_bias, val);
    }
    if (!strtab || !symtab || (!hash_va && !gnu_hash_va))
        return;

    if (hash_va && a7r3_pm_readable((const void *)hash_va, 8u)) {
        const uint32_t *h = (const uint32_t *)hash_va;
        uint32_t nbucket = h[0], nchain = h[1];
        const uint32_t *buckets = h + 2;
        const uint32_t *chains;
        uint32_t idx, steps = 0u;
        if (!nbucket || nbucket > 262144u || !nchain || nchain > 524288u)
            goto try_gnu;
        if (!a7r3_pm_readable(buckets, nbucket * 4u + 4u))
            goto try_gnu;
        chains = buckets + nbucket;
        idx = buckets[sa_sysv_hash(req->name) % nbucket];
        while (idx && idx < nchain && steps < nchain) {
            const uint8_t *sym = (const uint8_t *)symtab + (uintptr_t)idx * 16u;
            uint32_t st_name;
            uint16_t st_shndx;
            if (!a7r3_pm_readable(sym, 16u))
                break;
            st_name = *(const uint32_t *)(const void *)(sym + 0);
            st_shndx = *(const uint16_t *)(const void *)(sym + 14);
            if (st_shndx != 0u && st_name) {
                const char *nm = (const char *)strtab + st_name;
                if (a7r3_pm_readable(nm, 8u) && sa_streq(nm, req->name)) {
                    uint32_t st_value = *(const uint32_t *)(const void *)(sym + 4);
                    uintptr_t fn = load_bias + (uintptr_t)st_value;
                    if (st_value && a7r3_pm_readable((const void *)fn, 4u)) {
                        req->addr = fn;
                        return;
                    }
                }
            }
            if (!a7r3_pm_readable((const void *)(chains + idx), 4u))
                break;
            idx = chains[idx];
            steps++;
        }
    }

try_gnu:
    if (gnu_hash_va && a7r3_pm_readable((const void *)gnu_hash_va, 16u)) {
        const uint32_t *g = (const uint32_t *)gnu_hash_va;
        uint32_t nbuckets = g[0], symoffset = g[1], bloom_size = g[2], bloom_shift = g[3];
        uint32_t hash = sa_gnu_hash(req->name);
        const uint32_t *bloom = g + 4;
        const uint32_t *buckets, *chain;
        uint32_t b, it, max_it = 65536u;
        if (!nbuckets || nbuckets > 262144u || !bloom_size || bloom_size > 262144u)
            return;
        buckets = bloom + bloom_size;
        if (!a7r3_pm_readable(buckets, (nbuckets + 16u) * 4u))
            return;
        chain = buckets + nbuckets;
        if (bloom_size > 1u) {
            uint32_t w = bloom[(hash / 32u) % bloom_size];
            if (!(w & ((1u << (hash % 32u)) | (1u << ((hash >> bloom_shift) % 32u)))))
                return;
        }
        b = buckets[hash % nbuckets];
        if (b < symoffset)
            return;
        it = b - symoffset;
        while (it - (b - symoffset) < max_it) {
            uint32_t ch;
            const uint8_t *sym;
            uint32_t st_name;
            uint16_t st_shndx;
            const char *nm;
            uintptr_t sym_va = symtab + (uintptr_t)b * 16u;
            if (!a7r3_pm_readable((const void *)sym_va, 16u) ||
                !a7r3_pm_readable((const void *)(chain + it), 4u))
                break;
            ch = chain[it];
            sym = (const uint8_t *)sym_va;
            st_name = *(const uint32_t *)(const void *)(sym + 0);
            st_shndx = *(const uint16_t *)(const void *)(sym + 14);
            if (((ch ^ hash) & ~1u) == 0u && st_shndx != 0u && st_name) {
                nm = (const char *)strtab + st_name;
                if (a7r3_pm_readable(nm, 8u) && sa_streq(nm, req->name)) {
                    uint32_t st_value = *(const uint32_t *)(const void *)(sym + 4);
                    uintptr_t fn = load_bias + (uintptr_t)st_value;
                    if (st_value && a7r3_pm_readable((const void *)fn, 4u))
                        req->addr = fn;
                    return;
                }
            }
            if (ch & 1u)
                break;
            b++;
            it++;
        }
    }
}

static int sa_phdr_cb(struct sa_dl_phdr_info *info, size_t size, void *data)
{
    struct sa_sym_req *req = (struct sa_sym_req *)data;
    uint32_t i;
    uint16_t phnum;
    uintptr_t phdr;

    if (req->addr)
        return 1;   /* stop iteration once found */
    if (!info || size < 16u || !info->phdr)
        return 0;
    phnum = info->phnum;
    phdr = (uintptr_t)info->phdr;
    if (phnum > 512u || !a7r3_pm_readable((const void *)phdr, (uint32_t)phnum * 32u))
        return 0;

    for (i = 0u; i < phnum; i++) {
        const uint8_t *p = (const uint8_t *)phdr + i * 32u;
        uint32_t p_type = *(const uint32_t *)(const void *)(p + 0);
        if (p_type == SA_PT_DYNAMIC) {
            uint32_t p_vaddr = *(const uint32_t *)(const void *)(p + 8);
            uintptr_t dyn_va = info->addr + (uintptr_t)p_vaddr;
            sa_search_image(info->addr, dyn_va, req);
            break;
        }
    }
    return req->addr ? 1 : 0;
}

static uintptr_t sa_find_symbol(const char *name)
{
    void *p = 0;
    if (dlsym) {
        p = dlsym((void *)0, name);
        if (p && a7r3_pm_readable(p, 4u))
            return (uintptr_t)p;
    }
    if (dl_iterate_phdr) {
        struct sa_sym_req req;
        req.name = name;
        req.addr = 0u;
        dl_iterate_phdr(sa_phdr_cb, &req);
        if (req.addr)
            return req.addr;
    }
    return 0u;
}

static void sa_resolve_symbols(int force)
{
    if (!g_fn_swh || force)
        g_fn_swh = (sa_swh_fn)sa_find_symbol(
            "_ZN34CmnViewModelWrpCameraWPHFocusDrive20setFocusWaterHousingEai");
    if (!g_fn_dist || force)
        g_fn_dist = (sa_dist_fn)sa_find_symbol(
            "_ZN26CmnViewModelWrpCameraFocus16getFocusDistanceEv");
    if (!g_fn_cs || force)
        g_fn_cs = (sa_cs_fn)sa_find_symbol(
            "_ZN28CmnViewModelWrpStlRecCapture13captureStatusEv");
    if (!g_fn_expmode || force)
        g_fn_expmode = (sa_expmode_fn)sa_find_symbol(
            "_ZN33CmnViewModelWrpCameraExposureMode21getExposureModeActValEv");
    if (!g_fn_stopcap || force)
        g_fn_stopcap = (sa_stopcap_fn)sa_find_symbol(
            "_ZN28CmnViewModelWrpStlRecCapture11stopCaptureEi");
    if (!g_fn_valloc)
        g_fn_valloc = (sa_osal_valloc_fn)sa_find_symbol("osal_valloc_msg_wait");
    if (!g_fn_snd)
        g_fn_snd = (sa_osal_snd_fn)sa_find_symbol("osal_snd_msg");
}

/* ---------------------------------------------------------------- ops binding */

static struct sa_core g_sa;
static struct a7r3_menu_exit_sm g_menu_exit_sm;
static volatile int g_installed;
static unsigned g_last_sym_retry_ms;
static unsigned g_last_cfg_try_ms;

static int op_pm_get(void *ctx, int proc, int *out)
{
    (void)ctx;
    return a7r3_tab7_model_get(proc, out);
}

static void op_pm_set(void *ctx, int proc, int val)
{
    (void)ctx;
    a7r3_tab7_model_set(proc, val);
}

static int op_focus_dist(void *ctx)
{
    (void)ctx;
    if (!g_fn_dist)
        return -1;
    return g_fn_dist();
}

static int op_focus_swh(void *ctx, int arg1, int dir)
{
    (void)ctx;
    if (!g_fn_swh)
        return -1;
    return g_fn_swh((signed char)arg1, dir);
}

static int op_capture_status(void *ctx)
{
    (void)ctx;
    return g_fn_cs ? g_fn_cs() : 0;
}

static int op_exposure_mode(void *ctx)
{
    (void)ctx;
    return g_fn_expmode ? g_fn_expmode() : -1;
}

static void op_stop_capture(void *ctx, int mode)
{
    (void)ctx;
    if (g_fn_stopcap)
        (void)g_fn_stopcap(mode);
}

/* Reference-verified BLE OSAL message on queue 0x007a0020; falls back to the
 * repo's own OSAL sender (libObj GOT-resolved) if dlsym is unavailable. */
static int op_send_key(void *ctx, uint32_t code, uint32_t state)
{
    (void)ctx;
    if (g_fn_valloc && g_fn_snd) {
        uint32_t *m = 0;
        int rc = g_fn_valloc(0x007a0020u, (void **)&m, 16u, 1);
        if (rc == 0 && m) {
            m[0] = 0u; m[1] = 0u; m[2] = 0u; m[3] = 0u;
            m[-1] = 0u;             /* sender tag 0, same as reference DB_TAG */
            m[0] = code;
            m[2] = state;
            a7r3_dsb();
            rc = g_fn_snd(0x007a0020u, (void *)m);
            if (rc == 0)
                return 0;
        }
    }
    return a7r3_input_send_key_state(code, state);
}

static int op_menu_is_open(void *ctx)
{
    (void)ctx;
    return a7r3_menu_touch_menu_open();
}

static void op_menu_exit_begin(void *ctx)
{
    (void)ctx;
    a7r3_menu_exit_begin(&g_menu_exit_sm);
}

static int op_menu_exit_step(void *ctx, uint32_t now_ms)
{
    (void)ctx;
    return a7r3_menu_exit_step(&g_menu_exit_sm, (unsigned)now_ms);
}

static int op_other_overlay_busy(void *ctx)
{
    (void)ctx;
    return (a7r3_lut_view_is_open() || a7r3_display_cal_is_view_open()) ? 1 : 0;
}

static void op_log_event(void *ctx, const char *tag, uint32_t a, uint32_t b, uint32_t c)
{
    (void)ctx;
    a7r3_log_str("SA_");
    a7r3_log_str(tag);
    a7r3_log_hex(" a=", (unsigned long)a);
    a7r3_log_hex(" b=", (unsigned long)b);
    a7r3_log_hex(" c=", (unsigned long)c);
}

static int op_ev_get(void *ctx)
{
    (void)ctx;
    return g_fn_ev_get ? g_fn_ev_get() : 0;
}

static int op_ev_set(void *ctx, int val)
{
    (void)ctx;
    if (!g_fn_ev_set)
        return -1;
    g_fn_ev_set(val, 2, 0);
    return 0;
}

static int op_ev_step_type(void *ctx)
{
    (void)ctx;
    return g_fn_ev_step ? g_fn_ev_step() : 1;
}

static int op_lut_count(void *ctx)
{
    (void)ctx;
    return a7r3_lut_is_ready() ? a7r3_lut_count() : 0;
}

static int op_lut_get(void *ctx)
{
    (void)ctx;
    return a7r3_lut_get_selected();
}

static int op_lut_set(void *ctx, int idx)
{
    (void)ctx;
    if (!a7r3_lut_is_ready())
        return -1;
    a7r3_lut_select(idx);
    return 0;
}

/* ---------------- Live progress corner overlay (RGBA4444 bitmap) --------- */
#define PROG_W 200
#define PROG_H 36

static uint16_t g_prog_pix[PROG_W * PROG_H];
static uint16_t g_prog_last[PROG_W * PROG_H];
static int g_prog_drawn;

static unsigned prog_u32(char *dst, unsigned pos, unsigned v)
{
    char tmp[10];
    unsigned n = 0u, i;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v && n < 10u);
    for (i = 0u; i < n; i++)
        dst[pos++] = tmp[n - 1u - i];
    dst[pos] = '\0';
    return pos;
}

static void prog_make_pair(char *l2, unsigned cap, const char *tag, unsigned done, unsigned total)
{
    unsigned p = 0u, k = 0u;
    while (tag[k] && p + 1u < cap)
        l2[p++] = tag[k++];
    l2[p] = '\0';
    p = prog_u32(l2, p, done);
    if (total > 0u) {
        if (p + 1u < cap) { l2[p++] = '/'; l2[p] = '\0'; }
        p = prog_u32(l2, p, total);
    }
}

static void prog_overlay_tick(void)
{
    unsigned done = 0u, total = 0u, kind = 0u;
    char l2[24];
    int show, i, same = 1;

    show = (!g_sa.removed && sa_core_progress_info(&g_sa, &done, &total, &kind) &&
            !(a7r3_menu_touch_menu_open()) &&
            !a7r3_lut_view_is_open() && !a7r3_display_cal_is_view_open()) ? 1 : 0;

    if (!show) {
        if (g_prog_drawn) {
            a7r3_fb_overlay_hide();
            g_prog_drawn = 0;
        }
        return;
    }

    for (i = 0; i < PROG_W * PROG_H; i++)
        g_prog_pix[i] = A7R3_RGBA4444(1, 1, 2, 0xf);
    a7r3_draw_stroke_rect_s(g_prog_pix, PROG_W, PROG_W, PROG_H,
                            0, 0, PROG_W, PROG_H, 2, A7R3_RGBA4444(4, 12, 10, 0xf));

    if (kind == 1u) {
        a7r3_draw_text_ascii_s(g_prog_pix, PROG_W, PROG_W, PROG_H,
                               8, 4, "FOCUS STACK", A7R3_RGBA4444(14, 14, 15, 0xf), 1);
        if (total == 0u) {
            a7r3_draw_text_ascii_s(g_prog_pix, PROG_W, PROG_W, PROG_H,
                                   8, 16, "PRESS S2", A7R3_RGBA4444(14, 13, 3, 0xf), 2);
        } else {
            prog_make_pair(l2, sizeof(l2), "", done, total);
            a7r3_draw_text_ascii_s(g_prog_pix, PROG_W, PROG_W, PROG_H,
                                   8, 16, l2, A7R3_RGBA4444(4, 15, 8, 0xf), 2);
        }
    } else if (kind == 2u) {
        a7r3_draw_text_ascii_s(g_prog_pix, PROG_W, PROG_W, PROG_H,
                               8, 4, total ? "TIMED BULB" : "STAR LOOP",
                               A7R3_RGBA4444(14, 14, 15, 0xf), 1);
        prog_make_pair(l2, sizeof(l2), "", done, total);
        a7r3_draw_text_ascii_s(g_prog_pix, PROG_W, PROG_W, PROG_H,
                               8, 16, l2, A7R3_RGBA4444(4, 15, 8, 0xf), 2);
    } else if (kind == 3u) {
        a7r3_draw_text_ascii_s(g_prog_pix, PROG_W, PROG_W, PROG_H,
                               8, 4, "BRACKETING", A7R3_RGBA4444(14, 14, 15, 0xf), 1);
        prog_make_pair(l2, sizeof(l2), "", done, total);
        a7r3_draw_text_ascii_s(g_prog_pix, PROG_W, PROG_W, PROG_H,
                               8, 16, l2, A7R3_RGBA4444(4, 15, 8, 0xf), 2);
    } else {
        a7r3_draw_text_ascii_s(g_prog_pix, PROG_W, PROG_W, PROG_H,
                               8, 4, "INTERVAL", A7R3_RGBA4444(14, 14, 15, 0xf), 1);
        prog_make_pair(l2, sizeof(l2), "", done, total);
        a7r3_draw_text_ascii_s(g_prog_pix, PROG_W, PROG_W, PROG_H,
                               8, 16, l2, A7R3_RGBA4444(4, 15, 8, 0xf), 2);
    }

    if (g_prog_drawn) {
        for (i = 0; i < PROG_W * PROG_H; i++) {
            if (g_prog_pix[i] != g_prog_last[i]) {
                same = 0;
                break;
            }
        }
    } else {
        same = 0;
    }
    if (!same) {
        a7r3_fb_overlay_set(16, 424, PROG_W, PROG_H, g_prog_pix);
        for (i = 0; i < PROG_W * PROG_H; i++)
            g_prog_last[i] = g_prog_pix[i];
        g_prog_drawn = 1;
    }
    a7r3_fb_overlay_pump();
}

static void sa_refresh_ready(void)
{
    int r_basic = (g_fn_cs != 0 && (g_fn_expmode != 0)) ? 1 : 0;
    int r_lens = (g_fn_swh != 0 && g_fn_dist != 0) ? 1 : 0;
    g_sa.ready_basic = r_basic;
    g_sa.ready_lens = r_basic && r_lens;
}

int a7r3_shoot_assist_install(void)
{
    struct sa_ops ops;
    if (g_installed)
        return 0;

    a7r3_maps_reload();
    sa_resolve_symbols(0);

    ops.ctx = 0;
    ops.pm_get = op_pm_get;
    ops.pm_set = op_pm_set;
    ops.focus_dist = op_focus_dist;
    ops.focus_swh = op_focus_swh;
    ops.capture_status = op_capture_status;
    ops.exposure_mode = op_exposure_mode;
    ops.stop_capture = op_stop_capture;
    ops.send_key = op_send_key;
    ops.menu_is_open = op_menu_is_open;
    ops.menu_exit_begin = op_menu_exit_begin;
    ops.menu_exit_step = op_menu_exit_step;
    ops.other_overlay_busy = op_other_overlay_busy;
    ops.log_event = op_log_event;
    ops.ev_get = op_ev_get;
    ops.ev_set = op_ev_set;
    ops.ev_step_type = op_ev_step_type;
    ops.lut_count = op_lut_count;
    ops.lut_get = op_lut_get;
    ops.lut_set = op_lut_set;

    sa_resolve_ev_symbols();
    g_prog_drawn = 0;

    g_menu_exit_sm.state = 0;
    g_menu_exit_sm.ts_ms = 0;
    g_menu_exit_sm.tries = 0;

    /* Temporary basic=1 while probing symbol availability via sa_core flags;
     * sa_refresh_ready() immediately overwrites with exact symbol verdict. */
    sa_core_init(&g_sa, &ops, 1, (g_fn_swh && g_fn_dist) ? 1 : 0);
    sa_refresh_ready();
    g_last_sym_retry_ms = a7r3_now_ms();
    g_installed = 1;
    a7r3_ev_dial_install();

    a7r3_log_hex("SA_READY_BASIC=", (unsigned long)g_sa.ready_basic);
    a7r3_log_hex("SA_READY_EV=", (unsigned long)((g_fn_ev_set && g_fn_ev_get && g_fn_ev_step) ? 1u : 0u));
    a7r3_log_hex("SA_READY_LENS=", (unsigned long)g_sa.ready_lens);
    a7r3_log_hex("SA_FN_SWH=", (unsigned long)(uintptr_t)g_fn_swh);
    a7r3_log_hex("SA_FN_DIST=", (unsigned long)(uintptr_t)g_fn_dist);
    a7r3_log_hex("SA_FN_CS=", (unsigned long)(uintptr_t)g_fn_cs);
    return 0;
}

void a7r3_shoot_assist_tick(void)
{
    static uint32_t g_tick_t0;
    static int g_cfg_ok;
    uint32_t now;
    if (!g_installed || g_sa.removed)
        return;
    now = (uint32_t)a7r3_now_ms();
    if (!g_tick_t0)
        g_tick_t0 = now ? now : 1u;

    /* Lazy retry: C++ wrapper symbols may only become visible after cold-boot
     * relocation; re-resolve every 2 s until ready (incl. ExposureBias). */
    if ((!g_sa.ready_basic || !g_sa.ready_lens || !g_fn_ev_set || !g_fn_ev_get || !g_fn_ev_step) &&
        (uint32_t)(now - g_last_sym_retry_ms) >= 2000u) {
        g_last_sym_retry_ms = now;
        a7r3_maps_reload();
        sa_resolve_symbols(0);
        (void)sa_resolve_ev_symbols();
        sa_refresh_ready();
        a7r3_ev_dial_retry_symbols();
    }
    sa_core_tick(&g_sa, now);
    a7r3_ev_dial_tick();

    /* SD config: load once ~2.5 s after worker start, after entry.c has finished
     * installing LUT / LUT-view / display-cal / perf modules. */
    if (!g_cfg_ok && (uint32_t)(now - g_tick_t0) >= 2500u &&
        (uint32_t)(now - g_last_cfg_try_ms) >= 3000u) {
        g_last_cfg_try_ms = now;
        if (a7r3_config_install() == 0)
            g_cfg_ok = 1;
    }
    a7r3_config_tick();
    prog_overlay_tick();
}

void a7r3_shoot_assist_remove(void)
{
    if (!g_installed)
        return;
    /* Unhook input callback first so no new EV-hold events arrive. */
    a7r3_ev_dial_remove();
    sa_core_remove(&g_sa);
    a7r3_menu_exit_cancel(&g_menu_exit_sm);
    if (g_prog_drawn) {
        a7r3_fb_overlay_hide();
        g_prog_drawn = 0;
    }
    /* Flush config last while tab7/model hooks and module setters are intact. */
    a7r3_config_remove();
    g_installed = 0;
}

int a7r3_shoot_assist_ready_basic(void) { return g_installed && g_sa.ready_basic; }
int a7r3_shoot_assist_ready_lens(void)  { return g_installed && g_sa.ready_lens; }

void a7r3_shoot_assist_menu_set(int item, int val)
{
    if (g_installed)
        sa_core_menu_set(&g_sa, item, val);
}

int a7r3_shoot_assist_menu_get(int item)
{
    return g_installed ? sa_core_menu_get(&g_sa, item) : 0;
}

void a7r3_shoot_assist_menu_exec(int action)
{
    if (g_installed)
        sa_core_menu_exec(&g_sa, action);
}

int a7r3_shoot_assist_item_grayout(int item)
{
    if (!g_installed)
        return 1;
    return sa_core_item_grayout(&g_sa, item);
}

void a7r3_shoot_assist_abort_all(void)
{
    if (g_installed)
        sa_core_menu_exec(&g_sa, SA_EXEC_STOP_ALL);
}

void a7r3_shoot_assist_dof_status(char *dst, unsigned cap)
{
    if (!g_installed) {
        if (dst && cap)
            dst[0] = '\0';
        return;
    }
    sa_core_dof_status_line(&g_sa, dst, cap);
}

void a7r3_shoot_assist_fmem_guide(int slot, char *dst, unsigned cap)
{
    if (!g_installed) {
        if (dst && cap)
            dst[0] = '\0';
        return;
    }
    sa_core_fmem_guide(&g_sa, slot, dst, cap);
}

void a7r3_shoot_assist_tb_status(char *dst, unsigned cap)
{
    if (!g_installed) {
        if (dst && cap)
            dst[0] = '\0';
        return;
    }
    sa_core_tb_status_line(&g_sa, dst, cap);
}

const char *a7r3_shoot_assist_status_msg(void)
{
    return g_installed ? sa_core_status_msg(&g_sa) : "拍摄辅助未初始化";
}

int a7r3_shoot_assist_is_installed(void)
{
    return g_installed ? 1 : 0;
}

int a7r3_shoot_assist_is_busy(void)
{
    if (!g_installed || g_sa.removed)
        return 0;
    return (g_sa.job != SA_JOB_NONE || g_sa.fmem_on) ? 1 : 0;
}

void a7r3_shoot_assist_brk_status(char *dst, unsigned cap)
{
    if (!g_installed) {
        if (dst && cap)
            dst[0] = '\0';
        return;
    }
    sa_core_brk_status_line(&g_sa, dst, cap);
}

void a7r3_shoot_assist_ivl_status(char *dst, unsigned cap)
{
    if (!g_installed) {
        if (dst && cap)
            dst[0] = '\0';
        return;
    }
    sa_core_ivl_status_line(&g_sa, dst, cap);
}

void a7r3_shoot_assist_reset_defaults(void)
{
    if (!g_installed)
        return;
    sa_core_menu_set(&g_sa, SA_ITEM_STEP_OPT, 1);
    sa_core_menu_set(&g_sa, SA_ITEM_DOF_ORDER, 0);
    sa_core_menu_set(&g_sa, SA_ITEM_PROGRESS_OSD, 1);
    sa_core_menu_set(&g_sa, SA_ITEM_TB_MODE, TB_MODE_SINGLE);
    sa_core_menu_set(&g_sa, SA_ITEM_TB_CUSTOM_IDX, 17);
    sa_core_menu_set(&g_sa, SA_ITEM_BRK_MODE, 0);
    sa_core_menu_set(&g_sa, SA_ITEM_BRK_EV_STEP, 0);
    sa_core_menu_set(&g_sa, SA_ITEM_BRK_EV_NUM, 0);
    sa_core_menu_set(&g_sa, SA_ITEM_BRK_LUT_NUM, 1);
    sa_core_menu_set(&g_sa, SA_ITEM_IVL_COUNT_OPT, 2);
    sa_core_menu_set(&g_sa, SA_ITEM_IVL_SEC_OPT, 0);
    sa_core_menu_set(&g_sa, SA_ITEM_IVL_GAP_OPT, 1);
    sa_core_menu_set(&g_sa, SA_ITEM_IVL_MF_LOCK, 1);
}
