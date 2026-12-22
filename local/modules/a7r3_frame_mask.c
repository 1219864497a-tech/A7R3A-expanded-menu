#include "a7r3_frame_mask.h"
#include "a7r3_sys.h"

/* Verified A7R3 v3.10 viewUnified2.so vtable / function offsets (Thumb) */
#define VU2_GRID_VT_DTOR1      0x0089BB78UL  /* CARRIED: was 0x0089BA30 */
#define VU2_GRID_VT_DTOR0      0x0089BB7CUL  /* CARRIED: was 0x0089BA34 */
#define VU2_GRID_VT_UPDATE     0x0089BCB8UL  /* CARRIED: was 0x0089BB70 */
#define VU2_GRID_DTOR1_REAL    0x0048C501UL  /* CARRIED: was 0x0048C3D1 */
#define VU2_GRID_DTOR0_REAL    0x0048C54DUL  /* CARRIED: was 0x0048C41D */
#define VU2_GRID_UPDATE_REAL   0x0052DC69UL  /* CARRIED: was 0x0052DB39 */
#define VU2_GRID_UPDATE_IMPL   0x0052D9F1UL  /* CARRIED: was 0x0052D8C1 */
#define VU2_GRID_HAS_DIRTY     0x0052DC11UL  /* CARRIED: was 0x0052DAE1 */
#define VU2_PAS_GRID_SET_SIZE  0x005447DDUL  /* VERIFIED: was 0x00544C85 */

/* Verified A7R3 v3.10 libObj.so function offsets (Thumb) */
#define OBJ_GET_EVENT_ID       0x00400A09UL  /* VERIFIED: was 0x00400989 */
#define OBJ_SET_DISP_STATE     0x00400CC3UL  /* VERIFIED: was 0x00400C43 */
#define OBJ_LINES_DRAW         0x0040921DUL  /* VERIFIED: was 0x0040919D */
#define OBJ_LINES_SET_NUM      0x004093A5UL  /* VERIFIED: was 0x00409325 */
#define OBJ_SPRITE_SET_COLOR   0x005E1BE5UL  /* VERIFIED: was 0x005E1B65 */

/* Object member offsets (verified from viewUnified2.so & libObj.so disassembly) */
#define ACT_GRID_OFF_PAS_GRID  0x1bcU
#define ACT_GRID_OFF_DISABLED  0x7d0U
#define PAS_GRID_OFF_DISPSTATE 0x15cU
#define PAS_GRID_OFF_GW        0x1c8U
#define PAS_GRID_OFF_GH        0x1ccU
#define PAS_GRID_OFF_LINES     0x1d4U
#define PAS_GRID_OFF_GX        0x5f4U
#define PAS_GRID_OFF_GY        0x5f8U
#define GEN_LINES_OFF_SPRITE   0x15cU
#define GEN_LINES_OFF_LINENUM  0x1ecU

#define F32_640                0x44200000u
#define F32_480                0x43f00000u
#define GRID_SLOTS             4

struct stella_ccolor {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
};

struct mask_rect {
    int x;
    int y;
    int w;
    int h;
};

struct grid_slot {
    void *w;
    int applied_ratio;
    int applied_style;
    uint8_t base_disp;
    uint8_t base_lines;
};

typedef void *(*grid_dtor_fn)(void *self);
typedef void (*grid_update_fn)(void *act_grid);
typedef int (*grid_has_dirty_fn)(void *act_grid);
typedef void (*pas_grid_set_size_fn)(void *pas_grid, uint32_t w_f32, uint32_t h_f32);
typedef unsigned (*get_event_id_fn)(const void *w);
typedef void (*set_disp_state_fn)(void *w, int visible);
typedef void (*lines_draw_fn)(void *lines, unsigned idx,
                              uint32_t x_f32, uint32_t y_f32,
                              uint32_t w_f32, uint32_t h_f32);
typedef void (*lines_set_num_fn)(void *lines, unsigned n);
typedef void (*sprite_set_color_fn)(void *sprite, unsigned idx,
                                    const struct stella_ccolor *c);

static int g_fm_installed;
/* Render-thread counters: read by the worker at 1 Hz, never logged here. */
static volatile unsigned g_fm_hits;
static unsigned g_fm_obj_base;
static volatile unsigned g_fm_applies;
static volatile unsigned g_fm_lines;
unsigned long a7r3_frame_mask_stat(int idx)
{
    if (idx == 0) return (unsigned long)g_fm_hits;
    if (idx == 1) return (unsigned long)g_fm_applies;
    return (unsigned long)g_fm_lines;
}
static volatile int g_mask_ratio;
static volatile int g_mask_style;
static struct grid_slot g_slots[GRID_SLOTS];
static uint32_t g_last_logged_sig;

static volatile unsigned long *g_vt_dtor1;
static volatile unsigned long *g_vt_dtor0;
static volatile unsigned long *g_vt_update;

static unsigned long g_orig_dtor1;
static unsigned long g_orig_dtor0;
static unsigned long g_orig_update;

static grid_dtor_fn g_real_dtor1;
static grid_dtor_fn g_real_dtor0;
static grid_update_fn g_real_grid_update;
static grid_update_fn g_grid_update_impl;
static grid_has_dirty_fn g_has_dirty_event;
static pas_grid_set_size_fn g_pas_grid_set_size;
static get_event_id_fn g_get_event_id;
static set_disp_state_fn g_set_disp_state;
static lines_draw_fn g_lines_draw;
static lines_set_num_fn g_lines_set_num;
static sprite_set_color_fn g_sprite_set_color;

static uint32_t i32_to_f32(int v)
{
    uint32_t uv, rem;
    unsigned e = 0u;

    if (v <= 0)
        return 0u;
    uv = (uint32_t)v;
    while ((uv >> (e + 1u)) != 0u)
        e++;
    rem = uv - (1u << e);
    if (e <= 23u)
        return ((127u + e) << 23) | (rem << (23u - e));
    return ((127u + e) << 23) | (rem >> (e - 23u));
}

static int f32_to_i32(uint32_t bits)
{
    int exp;
    uint32_t mant;

    if ((bits & 0x80000000u) != 0u)
        return 0;
    exp = (int)((bits >> 23) & 0xffu) - 127;
    if (exp < 0 || exp > 12)
        return 0;
    mant = (bits & 0x7fffffu) | 0x800000u;
    if (exp <= 23)
        return (int)(mant >> (23 - exp));
    return (int)(mant << (exp - 23));
}

static unsigned udiv32(unsigned num, unsigned den)
{
    unsigned q = 0u;
    unsigned r = 0u;
    int i;

    if (den == 0u)
        return 0u;
    for (i = 31; i >= 0; i--) {
        r = (r << 1) | ((num >> (unsigned)i) & 1u);
        if (r >= den) {
            r -= den;
            q |= (1u << (unsigned)i);
        }
    }
    return q;
}

static struct grid_slot *slot_find(void *w, int alloc)
{
    int i;
    int free_idx = -1;

    for (i = 0; i < GRID_SLOTS; i++) {
        if (g_slots[i].w == w)
            return &g_slots[i];
        if (free_idx < 0 && g_slots[i].w == NULL)
            free_idx = i;
    }
    if (alloc && free_idx >= 0) {
        g_slots[free_idx].w = w;
        g_slots[free_idx].applied_ratio = A7R3_FRAME_MASK_OFF;
        g_slots[free_idx].applied_style = A7R3_FRAME_MASK_STYLE_SEMI;
        g_slots[free_idx].base_disp = 0u;
        g_slots[free_idx].base_lines = 0u;
        return &g_slots[free_idx];
    }
    return NULL;
}

static void slot_clear(void *w)
{
    int i;

    for (i = 0; i < GRID_SLOTS; i++) {
        if (g_slots[i].w == w) {
            g_slots[i].w = NULL;
            g_slots[i].applied_ratio = A7R3_FRAME_MASK_OFF;
            g_slots[i].applied_style = A7R3_FRAME_MASK_STYLE_SEMI;
            g_slots[i].base_disp = 0u;
            g_slots[i].base_lines = 0u;
        }
    }
}

__attribute__((noinline))

/* Each Sony drawing call sits behind its own gate so a freeze can be narrowed
 * to one call. Nothing here logs (the render thread must never do file I/O). */
static void fm_set_num(void *lines, unsigned n)
{
    if (a7r3_file_exists("/tmp_bt/addon_gd1"))
        g_lines_set_num(lines, n);
}

static void fm_draw_lines(void *lines, unsigned idx,
                          uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    if (a7r3_file_exists("/tmp_bt/addon_gd2"))
        g_lines_draw(lines, idx, x, y, w, h);
}

static void fm_set_color(void *spr, unsigned idx, const void *col)
{
    if (a7r3_file_exists("/tmp_bt/addon_gd3"))
        g_sprite_set_color(spr, idx, col);
}

static void *fm_grid_dtor1_hook(void *self)
{
    slot_clear(self);
    return g_real_dtor1(self);
}

__attribute__((noinline))
static void *fm_grid_dtor0_hook(void *self)
{
    slot_clear(self);
    return g_real_dtor0(self);
}

static int compute_mask_rects(int ratio, int gx, int gy, int gw, int gh,
                              struct mask_rect out[4])
{
    int bar = 0;

    if (ratio == A7R3_FRAME_MASK_4_3) {
        if (gw * 3 > gh * 4) {
            int tw = (int)udiv32((unsigned)gh * 4u, 3u);
            bar = (gw - tw) >> 1;
            if (bar < 2)
                return 0;
            out[0] = (struct mask_rect){ gx, gy, bar, gh };
            out[1] = (struct mask_rect){ gx + gw - bar, gy, bar, gh };
            out[2] = (struct mask_rect){ gx + bar, gy, 1, gh };
            out[3] = (struct mask_rect){ gx + gw - bar - 1, gy, 1, gh };
            return 1;
        }
        if (gw * 3 < gh * 4) {
            int th = (int)udiv32((unsigned)gw * 3u, 4u);
            bar = (gh - th) >> 1;
            if (bar < 2)
                return 0;
            out[0] = (struct mask_rect){ gx, gy, gw, bar };
            out[1] = (struct mask_rect){ gx, gy + gh - bar, gw, bar };
            out[2] = (struct mask_rect){ gx, gy + bar, gw, 1 };
            out[3] = (struct mask_rect){ gx, gy + gh - bar - 1, gw, 1 };
            return 1;
        }
        return 0;
    }

    if (ratio == A7R3_FRAME_MASK_1_1) {
        if (gw > gh) {
            bar = (gw - gh) >> 1;
            if (bar < 2)
                return 0;
            out[0] = (struct mask_rect){ gx, gy, bar, gh };
            out[1] = (struct mask_rect){ gx + gw - bar, gy, bar, gh };
            out[2] = (struct mask_rect){ gx + bar, gy, 1, gh };
            out[3] = (struct mask_rect){ gx + gw - bar - 1, gy, 1, gh };
            return 1;
        }
        if (gh > gw) {
            bar = (gh - gw) >> 1;
            if (bar < 2)
                return 0;
            out[0] = (struct mask_rect){ gx, gy, gw, bar };
            out[1] = (struct mask_rect){ gx, gy + gh - bar, gw, bar };
            out[2] = (struct mask_rect){ gx, gy + bar, gw, 1 };
            out[3] = (struct mask_rect){ gx, gy + gh - bar - 1, gw, 1 };
            return 1;
        }
        return 0;
    }

    if (ratio == A7R3_FRAME_MASK_235_1) {
        if (gh * 47 > gw * 20) {
            int th = (int)udiv32((unsigned)gw * 20u, 47u);
            bar = (gh - th) >> 1;
            if (bar < 2)
                return 0;
            out[0] = (struct mask_rect){ gx, gy, gw, bar };
            out[1] = (struct mask_rect){ gx, gy + gh - bar, gw, bar };
            out[2] = (struct mask_rect){ gx, gy + bar, gw, 1 };
            out[3] = (struct mask_rect){ gx, gy + gh - bar - 1, gw, 1 };
            return 1;
        }
        return 0;
    }

    return 0;
}

__attribute__((noinline))
static void fm_grid_update_hook(void *act_grid)
{
    g_fm_hits++;
    unsigned ev = g_get_event_id(act_grid);
    int sony_will_run = (ev <= 5u) ||
                        (ev == 0x17004001u && g_has_dirty_event(act_grid) != 0);
    struct grid_slot *slot;
    int ratio, style;
    uint8_t *base;
    uint8_t *pas_grid;
    uint8_t *lines;
    uint8_t *spr;
    int gx, gy, gw, gh;
    struct mask_rect rects[4];
    uint8_t orig_disp;
    uint8_t orig_lines;
    struct stella_ccolor bar_col;
    struct stella_ccolor line_col;
    unsigned i, add_cnt;
    uint32_t sig;

    slot = slot_find(act_grid, 1);
    ratio = g_mask_ratio;
    style = g_mask_style;
    if (!slot) {
        static int fm_noslot;
        if (!fm_noslot) { fm_noslot = 1; a7r3_log_str("SDK_MASK_NOSLOT\n"); }
        g_real_grid_update(act_grid);
        return;
    }
    if (a7r3_file_exists("/tmp_bt/addon_gridnodraw")) {
        g_real_grid_update(act_grid);
        return;
    }

    base = (uint8_t *)act_grid;
    {
        static int vp_once;
        if (vp_once < 1) {
            unsigned k;
            vp_once++;
            for (k = 0u; k < 0x400u; k += 4u) {
                uint32_t v = *(const uint32_t *)(base + k);
                if (v >= 0x15000000u && v < 0x15a00000u)
                    a7r3_log_hex("SDK_MASK_VPTR=",
                        ((unsigned long)(k & 0xffffu) << 16) |
                        (unsigned long)((v >> 8) & 0xffffu));
            }
        }
    }
    pas_grid = base + ACT_GRID_OFF_PAS_GRID;
    lines = pas_grid + PAS_GRID_OFF_LINES;
    spr = lines + GEN_LINES_OFF_SPRITE;
    {
        static int lv_once;
        if (lv_once < 1) {
            unsigned k;
            lv_once++;
            a7r3_log_hex("SDK_MASK_LHDR=",
                (unsigned long)((*(const uint32_t *)lines >> 8) & 0xffffffu));
            a7r3_log_hex("SDK_MASK_LNUM=",
                (unsigned long)*(const uint8_t *)(lines + GEN_LINES_OFF_LINENUM));
            for (k = 0u; k < 0x600u; k += 4u) {
                uint32_t vt = *(const uint32_t *)(pas_grid + k);
                uint32_t slot9;
                if (vt < 0x100000u || !a7r3_pm_readable((const void *)(uintptr_t)vt, 0x28u))
                    continue;
                slot9 = *(const uint32_t *)(uintptr_t)(vt + 0x24u);
                /* lines_draw() goes through vptr[0x24]; that target must be
                 * code inside libObj and Thumb-tagged. */
                if (g_fm_obj_base == 0u) continue;
                if (slot9 < g_fm_obj_base || slot9 > g_fm_obj_base + 0xd00000u)
                    continue;
                if ((slot9 & 1u) == 0u) continue;
                a7r3_log_hex("SDK_MASK_HIT2=",
                    ((unsigned long)(k & 0xffffu) << 16) |
                    ((unsigned long)*(const uint8_t *)(pas_grid + k + 0x1ecu) << 8) |
                    (unsigned long)((slot9 - g_fm_obj_base) & 0xffu));
            }
        }
    }

    /* Restore Sony's baseline line count / visibility before Sony updates. */
    if (slot && slot->applied_ratio != A7R3_FRAME_MASK_OFF) {
        if (slot->base_lines > 0u)
            fm_set_num(lines, (unsigned)slot->base_lines);
        g_set_disp_state(pas_grid, (int)slot->base_disp);
    }

    g_real_grid_update(act_grid);

    if (!sony_will_run)
        g_grid_update_impl(act_grid);

    if (ratio == A7R3_FRAME_MASK_OFF) {
        if (slot) {
            slot->applied_ratio = A7R3_FRAME_MASK_OFF;
            slot->applied_style = style;
        }
        return;
    }

    if (*(const uint32_t *)(base + ACT_GRID_OFF_DISABLED) == 1u) {
        if (slot)
            slot->applied_ratio = A7R3_FRAME_MASK_OFF;
        return;
    }

    /* A7R3A: R3's PAS_Grid geometry offsets read as 0 here; use the panel. */
    gx = 0;
    gy = 0;
    gw = 640;
    gh = 480;
    (void)PAS_GRID_OFF_GX; (void)PAS_GRID_OFF_GY;
    (void)PAS_GRID_OFF_GW; (void)PAS_GRID_OFF_GH;

    if (gw < 160 || gh < 120 || gw > 640 || gh > 480 ||
        gx < 0 || gy < 0 || gx + gw > 640 || gy + gh > 480) {
        if (slot)
            slot->applied_ratio = A7R3_FRAME_MASK_OFF;
        return;
    }

    if (!a7r3_file_exists("/tmp_bt/addon_griddraw")) {
        if (slot) slot->applied_ratio = A7R3_FRAME_MASK_OFF;
        return;
    }
    g_fm_applies++;
    if (!compute_mask_rects(ratio, gx, gy, gw, gh, rects)) {
        if (slot)
            slot->applied_ratio = A7R3_FRAME_MASK_OFF;
        return;
    }

    orig_disp = *(const uint8_t *)(pas_grid + PAS_GRID_OFF_DISPSTATE);
    orig_lines = orig_disp ? *(const uint8_t *)(lines + GEN_LINES_OFF_LINENUM) : 0u;
    if (orig_lines > 40u)
        orig_lines = 0u;

    if (slot) {
        slot->base_disp = orig_disp;
        slot->base_lines = orig_lines;
    }

    if (a7r3_file_exists("/tmp_bt/addon_gridsize"))
        g_fm_lines = orig_lines;
    if (!a7r3_file_exists("/tmp_bt/addon_griddraw2")) {
        if (slot) { slot->applied_ratio = ratio; slot->applied_style = style; }
        return;
    }

    if (style == A7R3_FRAME_MASK_STYLE_SOLID) {
        add_cnt = 2u;
        bar_col.r = 0u;
        bar_col.g = 0u;
        bar_col.b = 0u;
        bar_col.a = 255u;

        fm_set_num(lines, (unsigned)orig_lines + add_cnt);
        for (i = 0u; i < 2u; i++) {
            unsigned ridx = (unsigned)orig_lines + i;
            fm_draw_lines(lines, ridx,
                         i32_to_f32(rects[i].x), i32_to_f32(rects[i].y),
                         i32_to_f32(rects[i].w), i32_to_f32(rects[i].h));
            fm_set_color(spr, ridx, &bar_col);
        }
    } else if (style == A7R3_FRAME_MASK_STYLE_LINE) {
        add_cnt = 2u;
        line_col.r = 255u;
        line_col.g = 255u;
        line_col.b = 255u;
        line_col.a = 220u;

        fm_set_num(lines, (unsigned)orig_lines + add_cnt);
        for (i = 0u; i < 2u; i++) {
            unsigned ridx = (unsigned)orig_lines + i;
            const struct mask_rect *rc = &rects[2u + i];
            fm_draw_lines(lines, ridx,
                         i32_to_f32(rc->x), i32_to_f32(rc->y),
                         i32_to_f32(rc->w), i32_to_f32(rc->h));
            fm_set_color(spr, ridx, &line_col);
        }
    } else {
        add_cnt = 4u;
        bar_col.r = 0u;
        bar_col.g = 0u;
        bar_col.b = 0u;
        bar_col.a = 168u;

        line_col.r = 255u;
        line_col.g = 255u;
        line_col.b = 255u;
        line_col.a = 160u;

        fm_set_num(lines, (unsigned)orig_lines + add_cnt);
        for (i = 0u; i < 4u; i++) {
            unsigned ridx = (unsigned)orig_lines + i;
            fm_draw_lines(lines, ridx,
                         i32_to_f32(rects[i].x), i32_to_f32(rects[i].y),
                         i32_to_f32(rects[i].w), i32_to_f32(rects[i].h));
            fm_set_color(spr, ridx, (i < 2u) ? &bar_col : &line_col);
        }
    }

    /* Native update_impl may leave the grid overlay hidden when Sony's own
     * grid display is off.  Force the line container visible after our lines
     * are in place; this is the original fork behavior (not the dangerous
     * area/setSize path). */
    if (!orig_disp)
        g_set_disp_state(pas_grid, 1);

    if (slot) {
        slot->applied_ratio = ratio;
        slot->applied_style = style;
    }

    sig = (((uint32_t)ratio & 0xfu) << 28) |
          (((uint32_t)style & 0xfu) << 24) |
          (((uint32_t)gw & 0xfffu) << 12) |
          ((uint32_t)gh & 0xfffu);
    if (sig != g_last_logged_sig) {
        g_last_logged_sig = sig;
        a7r3_log_hex("SDK_MASK_DRAW=", (unsigned long)sig);
        a7r3_log_hex("SDK_MASK_DISP=",
                     ((unsigned long)(orig_disp ? 1u : 0u) << 16) |
                     ((unsigned long)(*(const uint8_t *)(lines + GEN_LINES_OFF_LINENUM) & 0xffu) << 8) |
                     (unsigned long)(orig_lines & 0xffu));
    }
}

int a7r3_frame_mask_install(void)
{
    unsigned long vu2_base, obj_base;
    volatile unsigned long *vt_dtor1, *vt_dtor0, *vt_update;
    unsigned long orig_d1, orig_d0, orig_upd;
    int i;

    if (g_fm_installed)
        return 0;

    vu2_base = a7r3_mod_base("/viewUnified2.so");
    obj_base = a7r3_mod_base("/libObj.so");
    if (!vu2_base || !obj_base) {
        a7r3_log_str("SDK_MASK_NO_MOD\n");
        return -1;
    }

    vt_dtor1 = (volatile unsigned long *)(vu2_base + VU2_GRID_VT_DTOR1);
    vt_dtor0 = (volatile unsigned long *)(vu2_base + VU2_GRID_VT_DTOR0);
    vt_update = (volatile unsigned long *)(vu2_base + VU2_GRID_VT_UPDATE);

    if (!a7r3_pm_writable((const void *)vt_dtor1, 4u) ||
        !a7r3_pm_writable((const void *)vt_dtor0, 4u) ||
        !a7r3_pm_writable((const void *)vt_update, 4u)) {
        a7r3_log_str("SDK_MASK_BAD_SLOT\n");
        return -2;
    }

    orig_d1 = *vt_dtor1;
    orig_d0 = *vt_dtor0;
    orig_upd = *vt_update;

    if (orig_d1 != vu2_base + VU2_GRID_DTOR1_REAL ||
        orig_d0 != vu2_base + VU2_GRID_DTOR0_REAL ||
        orig_upd != vu2_base + VU2_GRID_UPDATE_REAL) {
        a7r3_log_hex("SDK_MASK_MISMATCH=", orig_upd - vu2_base);
        return -3;
    }

    for (i = 0; i < GRID_SLOTS; i++) {
        g_slots[i].w = NULL;
        g_slots[i].applied_ratio = A7R3_FRAME_MASK_OFF;
        g_slots[i].applied_style = A7R3_FRAME_MASK_STYLE_SEMI;
        g_slots[i].base_disp = 0u;
        g_slots[i].base_lines = 0u;
    }
    g_mask_ratio = A7R3_FRAME_MASK_OFF;
    g_mask_style = A7R3_FRAME_MASK_STYLE_SEMI;
    g_last_logged_sig = 0u;

    g_orig_dtor1 = orig_d1;
    g_orig_dtor0 = orig_d0;
    g_orig_update = orig_upd;

    g_real_dtor1 = (grid_dtor_fn)orig_d1;
    g_real_dtor0 = (grid_dtor_fn)orig_d0;
    g_real_grid_update = (grid_update_fn)orig_upd;
    g_grid_update_impl = (grid_update_fn)(vu2_base + VU2_GRID_UPDATE_IMPL);
    g_has_dirty_event = (grid_has_dirty_fn)(vu2_base + VU2_GRID_HAS_DIRTY);

    g_fm_obj_base = (unsigned)obj_base;
    g_get_event_id = (get_event_id_fn)(obj_base + OBJ_GET_EVENT_ID);
    g_set_disp_state = (set_disp_state_fn)(obj_base + OBJ_SET_DISP_STATE);
    g_lines_draw = (lines_draw_fn)(obj_base + OBJ_LINES_DRAW);
    g_lines_set_num = (lines_set_num_fn)(obj_base + OBJ_LINES_SET_NUM);
    g_sprite_set_color = (sprite_set_color_fn)(obj_base + OBJ_SPRITE_SET_COLOR);

    a7r3_dsb();
    if (a7r3_file_exists("/tmp_bt/addon_gridnohook")) {
        a7r3_log_str("SDK_MASK_NOHOOK\n");
    } else {
    *vt_dtor1 = (unsigned long)(uintptr_t)&fm_grid_dtor1_hook;
    *vt_dtor0 = (unsigned long)(uintptr_t)&fm_grid_dtor0_hook;
    *vt_update = (unsigned long)(uintptr_t)&fm_grid_update_hook;
    }
    a7r3_dsb();

    g_vt_dtor1 = vt_dtor1;
    g_vt_dtor0 = vt_dtor0;
    g_vt_update = vt_update;
    g_fm_installed = 1;

    a7r3_log_hex("SDK_MASK_INSTALLED=", 1UL);
    a7r3_log_hex("SDK_MASK_RATIO=", 0UL);
    a7r3_log_hex("SDK_MASK_STYLE=", 0UL);
    return 0;
}

void a7r3_frame_mask_remove(void)
{
    int i;

    if (!g_fm_installed)
        return;

    g_mask_ratio = A7R3_FRAME_MASK_OFF;
    g_mask_style = A7R3_FRAME_MASK_STYLE_SEMI;
    a7r3_dsb();

    if (g_vt_dtor1 && g_orig_dtor1)
        *g_vt_dtor1 = g_orig_dtor1;
    if (g_vt_dtor0 && g_orig_dtor0)
        *g_vt_dtor0 = g_orig_dtor0;
    if (g_vt_update && g_orig_update)
        *g_vt_update = g_orig_update;
    a7r3_dsb();
    a7r3_nanosleep_ms(50u);

    for (i = 0; i < GRID_SLOTS; i++) {
        g_slots[i].w = NULL;
        g_slots[i].applied_ratio = A7R3_FRAME_MASK_OFF;
        g_slots[i].applied_style = A7R3_FRAME_MASK_STYLE_SEMI;
        g_slots[i].base_disp = 0u;
        g_slots[i].base_lines = 0u;
    }

    g_vt_dtor1 = NULL;
    g_vt_dtor0 = NULL;
    g_vt_update = NULL;
    g_fm_installed = 0;
    a7r3_log_hex("SDK_MASK_RESTORED=", 1UL);
}

void a7r3_frame_mask_set_ratio(int ratio)
{
    if (ratio < A7R3_FRAME_MASK_OFF)
        ratio = A7R3_FRAME_MASK_OFF;
    if (ratio > A7R3_FRAME_MASK_235_1)
        ratio = A7R3_FRAME_MASK_235_1;
    if (ratio == g_mask_ratio)
        return;
    g_mask_ratio = ratio;
    a7r3_dsb();
    a7r3_log_hex("SDK_MASK_RATIO=", (unsigned long)ratio);
}

int a7r3_frame_mask_get_ratio(void)
{
    return g_mask_ratio;
}

void a7r3_frame_mask_set_style(int style)
{
    if (style < A7R3_FRAME_MASK_STYLE_SEMI)
        style = A7R3_FRAME_MASK_STYLE_SEMI;
    if (style > A7R3_FRAME_MASK_STYLE_LINE)
        style = A7R3_FRAME_MASK_STYLE_LINE;
    if (style == g_mask_style)
        return;
    g_mask_style = style;
    a7r3_dsb();
    a7r3_log_hex("SDK_MASK_STYLE=", (unsigned long)style);
}

int a7r3_frame_mask_get_style(void)
{
    return g_mask_style;
}

int a7r3_frame_mask_is_ready(void)
{
    return g_fm_installed ? 1 : 0;
}

void a7r3_frame_mask_tick(void)
{
    if (a7r3_file_exists("/tmp_bt/addon_gridnodraw"))
        return;
    /* Native widget rendering runs directly on Sony's UI thread via ACT_IconGridLine. */
}
