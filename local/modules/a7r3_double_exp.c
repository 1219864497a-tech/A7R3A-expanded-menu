/*
 * In-camera double exposure, ported from V2.10 tag 48ea637
 * (build/src/modules/a7r3_double_exp.c; upstream Kevin v3.3 8edba59).
 *
 * A7R3A adaptations in this branch:
 *   - All whole-file and streaming SD access goes through a7r3_sd_file.c
 *     (strict /dev/mmc guard, path validation, paired drive locks).
 *   - DCIM scans skip drive A and require /dev/mmc, like the SD layer.
 *   - DmmCh::open gets the fourth (flags) argument required by the A7R3A
 *     libBizFw.so signature; the V2.10 declaration dropped it.
 *   - Install is fail-closed: missing runtime/SD symbols disable only this
 *     feature; default state stays OFF until the user enables it.
 *   - Unused MPR media-id/load/unload dead code was removed.
 */
#include "a7r3_double_exp.h"
#include "a7r3_sw_jpeg.h"
#include "a7r3_sd_file.h"
#include "a7r3_fb.h"
#include "a7r3_draw.h"
#include "a7r3_menu_touch.h"
#include "a7r3_pb_focus.h"
#include "a7r3_input.h"
#include "a7r3_sys.h"
#include <stdint.h>

/* Verified A7R3 v3.10 libBizFw.so DmmCh & AvbbcPhycMem offsets */
#define BIZ_DMMCH_CTOR         0x00035BA9UL  /* A7R3A PASS: was 0x00035BA9 */
#define BIZ_DMMCH_DTOR         0x00035B55UL  /* A7R3A CARRIED (research:A7R3A-customized-main:a7r3_shutter_sfx.c): was 0x00035B55 */
#define BIZ_DMMCH_ALLOC_NEW    0x00035C19UL  /* A7R3A CARRIED (research:A7R3A-customized-main:a7r3_shutter_sfx.c): was 0x00035C19 */
#define BIZ_DMMCH_OPEN         0x00035F31UL  /* A7R3A PASS: was 0x00035F31 */
#define BIZ_DMMCH_CLOSE        0x00036039UL  /* A7R3A PASS: was 0x00036039 */
#define BIZ_DMMCH_FREE         0x00036131UL  /* A7R3A PASS: was 0x00036131 */
#define BIZ_PHYCMEM_CTOR       0x0003179DUL  /* A7R3A CARRIED (research:A7R3A-customized-main:a7r3_shutter_sfx.c): was 0x0003179D */
#define BIZ_PHYCMEM_GETLOG     0x000315F5UL  /* A7R3A CARRIED (research:A7R3A-customized-main:a7r3_shutter_sfx.c): was 0x000315F5 */
#define BIZ_PHYCMEM_DTOR       0x00031715UL  /* A7R3A CARRIED (research:A7R3A-customized-main:a7r3_shutter_sfx.c): was 0x00031715 */
#define DMM_CLIENT_UNIT_ID     0x2bu
#define DMM_UNIT_SHOT1_YUV     0x000001bfu /* 84 MB verified live on ILCE-7RM3 v3.10 */
#define DMM_UNIT_ENC_HI        0x000003c4u /* 24 MB verified live (dual-core encode buf) */

/* Verified A7R3 v3.10 libInfraFsys.so + libInfraMediaCommon.so offsets */
#define FSYS_GET_DRV_FROM_PATH 0x00016AF1UL  /* A7R3A CARRIED (old-port-local:modules\a7r3_lut.c): was 0x00016AF1 */
#define FSYS_GET_DEV_MUTEX_ID  0x00016A11UL  /* A7R3A CARRIED (old-port-local:modules\a7r3_lut.c): was 0x00016A11 */
#define FSYS_UNLOCK_DEVICE     0x00024F09UL  /* A7R3A CARRIED (old-port-local:modules\a7r3_lut.c): was 0x00024F09 */
#define FSYS_GET_MOUNT_DRIVES  0x00017D71UL  /* A7R3A CARRIED (old-port-local:modules\a7r3_lut.c): was 0x00017D71 */
#define FSYS_SET_CONTEXT       0x0002501DUL  /* A7R3A CARRIED (old-port-local:modules\a7r3_lut.c): was 0x0002501D */
#define FSYS_PRFILE_FSFIRST    0x0002033DUL  /* A7R3A CARRIED (old-port-local:modules\a7r3_lut.c): was 0x0002033D */
#define FSYS_PRFILE_FSNEXT     0x00020531UL  /* A7R3A CARRIED (old-port-local:modules\a7r3_lut.c): was 0x00020531 */
#define MC_TNTFS_OPENDIR       0x0001A2B1UL  /* A7R3A PASS: was 0x0001A2B1 */
#define MC_TNTFS_CLOSEDIR      0x0001A3B5UL  /* A7R3A PASS: was 0x0001A3B5 */
#define MC_TNTFS_READDIR       0x0001A471UL  /* A7R3A PASS: was 0x0001A471 */

/* Verified A7R3 v3.10 viewUnified2.so gating getters */
#define VU2_GET_DRIVE_MODE     (a7r3_rt_func("viewUnified2.so", "_ZN30CmnViewModelWrpStlRecDriveMode18getDriveModeActValEv"))  /* A7R3A RT (sym): was 0x003C15D1 */
#define VU2_PARAMLIST_CTOR_PLT (a7r3_rt_plt("viewUnified2.so", "_ZN9ParamListC1Ej"))  /* A7R3A RT (sym): was 0x001584E8 */
#define VU2_PARAMLIST_DTOR_PLT (a7r3_rt_plt("viewUnified2.so", "_ZN9ParamListD1Ev"))  /* A7R3A RT (sym): was 0x00157DF4 */
#define VU2_MODEL_INST_PLT     0x001545c0UL /* ARM PLT: CmnModelAndTreeId::getInstance() */
#define VU2_MODEL_STILL_PLT    0x0015a4bcUL /* ARM PLT: getCurrentStillRecModelId() */
#define VU2_QUERY_MODEL_PLT    (a7r3_rt_plt("viewUnified2.so", "_ZN21CmnViewModelIfWrapper12getModelInfoEPKciP9ParamListPKS2_"))  /* A7R3A RT (sym): was 0x001592A8 */
#define VU2_CAPTURE_STATUS     (a7r3_rt_func("viewUnified2.so", "_ZN28CmnViewModelWrpStlRecCapture13captureStatusEv"))  /* A7R3A RT (sym): was 0x003CE6E1 */
#define VU2_PARAMLIST_FIND     0x0015CA7DUL  /* A7R3A CARRIED (r3a-libs 2026-12-13: +0x48): was 0x0015CA35 */
#define VU2_PARAMINT_GET       0x0015CA75UL  /* A7R3A CARRIED (r3a-libs 2026-12-13: +0x48): was 0x0015CA2D */
#define STL_QUAL_QUERY_ID      0x07
#define STL_QUAL_PARAM_ID      0x376

/* Active display device in RTOS RAM (verified in a7r3_rear_lcd60.c / a7r3_display_cal.c) */
#define VPH_DEV_PAGE_PA        0x04399000UL
#define VPH_DEV_OFF            0xA8Cu

/*
 * ACT_IconStillRecImageQuality (viewUnified2.so 0x529b5c..0x529b66) tests
 * param 0x376 against {1, 3, 4}. Exact mapping for RAW vs RAW+J vs JPEG
 * must be confirmed on live hardware via a7r3_dexp_get_diag().
 * Conservative gate: treat value 0 as pure RAW ONLY if verified; while unverified,
 * allow JPEG-producing check to log raw values and block when qual == g_raw_only_val
 * (default 0 — Sony A7R3 enum starts at RAW=0 or check live probe output!).
 */
#define DEXP_DRV_SINGLE        0
#define DEXP_QUAL_RAW_ONLY     0

/* Ghost preview geometry: native 1:1 640x426.
 *   Rear LCD (dev 0/1/2): top-aligned y=0..425 (Sony X-grid center verified at y=213).
 *   OLED EVF (dev 3/4):   vertically centered y=27..452 inside 640x480. */
#define GHOST_W                640u
#define GHOST_H                426u
#define GHOST_X                0
#define GHOST_Y_LCD            0
#define GHOST_Y_EVF            27

#define DEXP_BR_MAX_FILES      64u
#define DEXP_SESSION_MAX_NAMES 32u

/* Focus-bracket style opaque floating card (uses a7r3_fb_panel stack -> always on top of UI) */
#define DEXP_PANEL_W           132u
#define DEXP_PANEL_H           84u
#define DEXP_PANEL_X           18
#define DEXP_PANEL_Y           38

#define DEXP_COL_BG            A7R3_RGBA4444(1u, 1u, 2u, 0xfu)
#define DEXP_COL_BORDER        A7R3_RGBA4444(4u, 4u, 5u, 0xfu)
#define DEXP_COL_ACCENT        A7R3_RGBA4444(0xfu, 0xbu, 0x2u, 0xfu)
#define DEXP_COL_ACCENT_DIM    A7R3_RGBA4444(7u, 5u, 1u, 0xfu)
#define DEXP_COL_CYAN          A7R3_RGBA4444(4u, 12u, 15u, 0xfu)
#define DEXP_COL_GREEN         A7R3_RGBA4444(4u, 15u, 7u, 0xfu)
#define DEXP_COL_TEXT          A7R3_RGBA4444(0xfu, 0xfu, 0xfu, 0xfu)
#define DEXP_COL_DIM           A7R3_RGBA4444(10u, 10u, 11u, 0xfu)

enum {
    DEXP_PROG_IDLE = 0,
    DEXP_PROG_DEC1 = 1,
    DEXP_PROG_BLND = 2,
    DEXP_PROG_SAVE = 3,
    DEXP_PROG_DONE = 4
};

struct dmm_alc_unit {
    uint16_t flag;
    int16_t  ret_code;
    uint16_t unit_handle;
    uint16_t rsv0;
    uint32_t phy_addr_hi;
    uint32_t rsv1;
    uint32_t phy_addr;
    uint32_t size;
};

typedef void     (*dmm_ctor_fn)(void *self, uint16_t unit);
typedef void     (*dmm_dtor_fn)(void *self);
typedef int      (*dmm_alloc_new_fn)(void *self, void *out_alc, uint32_t unit_type,
                                     uint16_t num, uint32_t flags);
/* A7R3A libBizFw.so DmmCh::open(dmm_comp_open_unit*, uint16, uint16, uint32):
 * the fourth argument (flags) is live in r4; the V2.10 header dropped it.
 * The locally verified shutter-sfx path passes (handle, opt, 0). */
typedef int      (*dmm_open_fn)(void *self, void *out_resp, uint16_t unit_handle,
                                uint16_t opt, uint32_t flags);
typedef int      (*dmm_close_fn)(void *self, void *out_resp, uint16_t unit_handle, uint16_t opt);
typedef int      (*dmm_free_fn)(void *self, void *out_free, uint16_t unit_handle, uint16_t opt);
typedef void     (*phyc_ctor_fn)(void *self, uint32_t phy_addr, uint32_t size,
                                 int cache_mode, uint32_t unit_id);
typedef void    *(*phyc_getlog_fn)(void *self);
typedef void     (*phyc_dtor_fn)(void *self);

typedef int      (*fsys_get_drv_fn)(const char *path, void **out_drv);
typedef int      (*fsys_get_mutex_fn)(const void *dev_name);
typedef int      (*fsys_unlock_dev_fn)(int mutex_id);
typedef unsigned (*fsys_mount_drives_fn)(void);
typedef void     (*fsys_set_ctx_fn)(void *ctx);
typedef int      (*prfile_fsfirst_fn)(void *drv, const char *pat, uint32_t attr, void *info);
typedef int      (*prfile_fsnext_fn)(void *drv, void *info);
typedef void    *(*tntfs_opendir_fn)(const char *path);
typedef void    *(*tntfs_readdir_fn)(void *dir);
typedef int      (*tntfs_closedir_fn)(void *dir);

typedef int      (*vu2_get_int_fn)(void);
typedef void     (*vu2_pl_ctor_fn)(void *pl, unsigned sz);
typedef void     (*vu2_pl_dtor_fn)(void *pl);
typedef void    *(*vu2_model_inst_fn)(void);
typedef const char *(*vu2_model_id_fn)(void *inst);
typedef int      (*vu2_query_fn)(const char *model_id, int qid, void *pl, const void *opt);
typedef void    *(*vu2_pl_find_fn)(void *pl, int id);
typedef int      (*vu2_pi_get_fn)(void *param);

extern int pthread_create(unsigned long *tid, const void *attr,
                          void *(*fn)(void *), void *arg)
    __attribute__((weak));

static const int g_qual_values[A7R3_DEXP_QUAL_COUNT] = { 85, 92, 96 };
static const uint8_t g_ghost_alpha[A7R3_DEXP_GHOST_COUNT] = { 0u, 4u, 6u, 9u };

static int g_installed;
static volatile int g_enabled;
static volatile int g_state = A7R3_DEXP_ST_OFF;
static volatile int g_blend_mode = A7R3_DEXP_BLEND_AVG;
static volatile int g_qual_idx = A7R3_DEXP_QUAL_92;
static volatile int g_ghost_idx = A7R3_DEXP_GHOST_40;
static volatile int g_hide_key_mode = A7R3_DEXP_HKEY_C4;
static volatile int g_ghost_hold_hide;
static int          g_ghost_shown_y = -1;

/* Mini file browser state */
struct dexp_br_entry {
    char path[96];
    char name[16];
    char dch;
    uint8_t is_tntfs;
};
static struct dexp_br_entry g_br_list[DEXP_BR_MAX_FILES];
static unsigned g_br_count;
static int      g_br_idx;
static char     g_session_names[DEXP_SESSION_MAX_NAMES][16];
static unsigned g_session_name_cnt;

static volatile int g_br_open;
static volatile int g_br_req_open;
static volatile int g_br_req_close; /* 1 = normal close (MENU/ENTER/C4/X), 2 = shutter S1/S2 passthrough */
static volatile int g_br_req_delta; /* -1 prev, +1 next */
static int          g_br_enter_state; /* 0=idle, 1=wait menu_open, 2=settle menu, 3=open now */
static int          g_br_entered_menu; /* 1=we opened Sony Menu from Live View to pause LV */
static unsigned     g_br_enter_ms;
static struct a7r3_menu_exit_sm g_br_exit_sm;
static volatile int g_br_loading;
static volatile int g_br_load_pct;
static volatile int g_br_load_done;
static int          g_br_cur_loaded = -1;
static uint32_t     g_br_dec_w, g_br_dec_h, g_br_dec_orient;
static uint32_t     g_br_disp_w, g_br_disp_h, g_br_off_x, g_br_off_y;
static uint8_t      g_br_exif[4096];
static uint16_t     g_br_canvas[A7R3_FB_W * A7R3_FB_H] __attribute__((aligned(4)));
static int          g_panel_tp_down;
static int          g_br_tp_down;
static int          g_br_tp_x, g_br_tp_y;

static volatile unsigned g_ws_seq;
static unsigned g_ws_seen_seq;
static volatile unsigned g_ws_last_ms;
static volatile int g_worker_busy;
static volatile int g_cancel_req;
static volatile int g_ghost_dirty;
static volatile int g_ghost_visible;
static volatile int g_panel_visible;
static volatile int g_prog_phase;
static volatile int g_prog_pct;
static volatile unsigned g_done_until_ms;
static char g_last_saved_name[16];
static int g_panel_last_key = -1;
static uint16_t g_panel_px[DEXP_PANEL_W * DEXP_PANEL_H];
static unsigned g_last_poll_ms;
static int g_prev_cap_busy;
static int g_scan_retries;
static volatile int g_last_drv_mode = -1;
static volatile int g_last_img_qual = -1;

/* Resolved module pointers */
static dmm_ctor_fn      g_dmm_ctor;
static dmm_dtor_fn      g_dmm_dtor;
static dmm_alloc_new_fn g_dmm_alloc;
static dmm_open_fn      g_dmm_open;
static dmm_close_fn     g_dmm_close;
static dmm_free_fn      g_dmm_free;
static phyc_ctor_fn     g_phyc_ctor;
static phyc_getlog_fn   g_phyc_get;
static phyc_dtor_fn     g_phyc_dtor;

static fsys_get_drv_fn      g_fsys_get_drv;
static fsys_get_mutex_fn    g_fsys_get_mutex;
static fsys_unlock_dev_fn   g_fsys_unlock_dev;
static fsys_mount_drives_fn g_fsys_mount_drives;
static fsys_set_ctx_fn      g_fsys_set_ctx;
static prfile_fsfirst_fn    g_prfile_fsfirst;
static prfile_fsnext_fn     g_prfile_fsnext;
static tntfs_opendir_fn     g_tntfs_opendir;
static tntfs_readdir_fn     g_tntfs_readdir;
static tntfs_closedir_fn    g_tntfs_closedir;

static vu2_get_int_fn    g_get_drive_mode;
static vu2_get_int_fn    g_cap_status;
static vu2_pl_ctor_fn    g_pl_ctor;
static vu2_pl_dtor_fn    g_pl_dtor;
static vu2_query_fn      g_query_model;
static vu2_pl_find_fn    g_pl_find;
static vu2_pi_get_fn     g_pi_get;

static void *volatile         g_mpr_if;
static volatile unsigned long g_mpr_media_id;
static volatile uint32_t      g_prereg_ltm0, g_prereg_ltm1, g_prereg_ltm2;
static volatile uint32_t      g_prereg_obj_info;
static volatile uint32_t      g_prereg_dir_no, g_prereg_file_no;
static volatile int           g_prereg_valid;
static volatile int           g_ghost_logged;
static volatile unsigned      g_read_ms_acc;
static void                  *g_disp_dev_map;
static uint32_t               g_last_disp_dev = 0xffffffffu;
static volatile int           g_evf_eye_on;
static volatile int           g_evf_sw_pending;
static volatile unsigned      g_evf_sw_code;
static volatile unsigned      g_evf_sw_status;

/* Active DMM Shot 1 planar 4:2:2 buffer (allocated lazily while holding Shot 1) */
static int g_has_buf;
static uint8_t g_dmm_obj[0x40];
static uint8_t g_phyc_obj[0x40];
static struct dmm_alc_unit g_unit;
static uint8_t *g_va_yuv;

static uint32_t g_shot1_w;
static uint32_t g_shot1_h;
static uint32_t g_shot1_cstride;
static uint8_t *g_shot1_y;
static uint8_t *g_shot1_cb;
static uint8_t *g_shot1_cr;
static uint32_t g_shot1_exif_len;
static uint8_t  g_shot1_exif[SWJ_EXIF_MAX_BYTES];

static char g_ref_name[32];
static char g_shot1_dir[80];
static char g_shot1_dch;
static uint8_t g_shot1_is_tntfs;

/* Ghost overlay preview (RGBA4444, 4-byte aligned for 32-bit pair clears) */
static uint16_t g_ghost_px[GHOST_W * GHOST_H] __attribute__((aligned(4)));
/* Embedded 640x426 preview JPEG buffer (APP2 "DXP1\0\0" for instant <0.2s browsing).
 * Planar Y/Cb/Cr staging reuses g_br_canvas (1.2 MB > 545 KB) since g_br_open==0 while saving. */
#define DEXP_PREV_MAX_BYTES 65500u
static uint8_t  g_prev_jpg[DEXP_PREV_MAX_BYTES];
static uint8_t  g_find1[0x200];
static uint8_t  g_find2[0x200];
static uint32_t g_out_seq = 1u;

/* Job & FIFO pair queue (decouples instant MPF ghost + shooting from 42MP background decode) */
#define DEXP_PAIR_Q_CAP 4u
struct dexp_file_ref {
    char path[96];
    char dir[80];
    char name[32];
    char dch;
    uint8_t is_tntfs;
};
struct dexp_pair_job {
    struct dexp_file_ref s1;
    struct dexp_file_ref s2;
    int blend_mode;
    int quality;
    uint32_t prereg_no;
};
static volatile int          g_frame_state;   /* 0 = waiting Shot 1, 1 = Shot 1 taken (waiting Shot 2) */
static volatile int          g_ghost_ready;   /* 1 = g_ghost_px holds current Shot 1 preview */
static volatile int          g_ghost_req;     /* 1 = high-priority MPF ghost build requested */
static struct dexp_file_ref  g_ghost_req_job;
static struct dexp_file_ref  g_pending_s1;
static char                  g_cached_s1_path[96];
static char                  g_last_seen_name[32];
static struct dexp_pair_job  g_pair_q[DEXP_PAIR_Q_CAP];
static volatile unsigned     g_pq_head;
static volatile unsigned     g_pq_tail;
static uint32_t              g_mpf_dec_w, g_mpf_dec_h, g_mpf_orient;
static uint32_t              g_mpf_disp_w, g_mpf_disp_h, g_mpf_off_x, g_mpf_off_y;
static uint32_t              g_mpf_rem;

static unsigned pq_count(void)
{
    return (unsigned)(g_pq_tail - g_pq_head);
}

static int pq_push(const struct dexp_pair_job *p)
{
    unsigned h = g_pq_head, t = g_pq_tail;
    if ((unsigned)(t - h) >= DEXP_PAIR_Q_CAP)
        return -1;
    g_pair_q[t & (DEXP_PAIR_Q_CAP - 1u)] = *p;
    a7r3_dsb();
    g_pq_tail = t + 1u;
    a7r3_dsb();
    return 0;
}

static int pq_pop(struct dexp_pair_job *out)
{
    unsigned h = g_pq_head, t = g_pq_tail;
    if (h == t)
        return 0;
    *out = g_pair_q[h & (DEXP_PAIR_Q_CAP - 1u)];
    a7r3_dsb();
    g_pq_head = h + 1u;
    a7r3_dsb();
    return 1;
}

static void d_zmem(void *p, unsigned n)
{
    uint8_t *b = (uint8_t *)p;
    unsigned i;
    for (i = 0u; i < n; i++) b[i] = 0u;
}

static void d_copy_fast(uint8_t *dst, const uint8_t *src, uint32_t n)
{
    if (((((uintptr_t)dst) | ((uintptr_t)src)) & 3u) == 0u && n >= 4u) {
        uint32_t *dw = (uint32_t *)dst;
        const uint32_t *sw = (const uint32_t *)src;
        while (n >= 16u) {
            dw[0] = sw[0];
            dw[1] = sw[1];
            dw[2] = sw[2];
            dw[3] = sw[3];
            dw += 4;
            sw += 4;
            n -= 16u;
        }
        while (n >= 4u) {
            *dw++ = *sw++;
            n -= 4u;
        }
        dst = (uint8_t *)dw;
        src = (const uint8_t *)sw;
    }
    while (n > 0u) {
        *dst++ = *src++;
        n--;
    }
}

static void d_scopy(char *dst, const char *src, unsigned cap)
{
    unsigned i = 0u;
    while (i + 1u < cap && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static char d_lo(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int d_ends_jpg(const char *s)
{
    unsigned n = 0u;
    while (s[n]) n++;
    if (n < 4u) return 0;
    return d_lo(s[n - 4u]) == '.' && d_lo(s[n - 3u]) == 'j' &&
           d_lo(s[n - 2u]) == 'p' && d_lo(s[n - 1u]) == 'g';
}

static int d_str_eq_ci(const char *a, const char *b)
{
    unsigned i = 0u;
    while (a[i] && b[i]) {
        if (d_lo(a[i]) != d_lo(b[i])) return 0;
        i++;
    }
    return a[i] == '\0' && b[i] == '\0';
}

static int d_str_cmp_ci(const char *a, const char *b)
{
    unsigned i = 0u;
    while (a[i] && b[i]) {
        char ca = d_lo(a[i]), cb = d_lo(b[i]);
        if (ca != cb) return (int)(unsigned char)ca - (int)(unsigned char)cb;
        i++;
    }
    return (int)(unsigned char)d_lo(a[i]) - (int)(unsigned char)d_lo(b[i]);
}

static int d_starts_dxp(const char *s)
{
    return d_lo(s[0]) == 'd' && d_lo(s[1]) == 'x' &&
           d_lo(s[2]) == 'p' && s[3] == '_';
}

static uint32_t d_rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void d_fmt_dxp_name(char *dst, uint32_t idx)
{
    uint32_t d3 = 0u, d2 = 0u, d1 = 0u;
    while (idx >= 10000u) idx -= 10000u;
    while (idx >= 1000u) { idx -= 1000u; d3++; }
    while (idx >= 100u)  { idx -= 100u;  d2++; }
    while (idx >= 10u)   { idx -= 10u;   d1++; }
    dst[0] = 'D'; dst[1] = 'X'; dst[2] = 'P'; dst[3] = '_';
    dst[4] = (char)('0' + d3);
    dst[5] = (char)('0' + d2);
    dst[6] = (char)('0' + d1);
    dst[7] = (char)('0' + idx);
    dst[8] = '.'; dst[9] = 'J'; dst[10] = 'P'; dst[11] = 'G';
    dst[12] = '\0';
}

/* =========================================================================
 * Gating: strictly Single Shooting + JPEG enabled
 * ========================================================================= */
static int query_drive_mode(void)
{
    if (!g_get_drive_mode) return -1;
    return g_get_drive_mode();
}

static int query_img_quality(void)
{
    uint8_t pl[32];
    int val = -1;

    if (!g_pl_ctor || !g_pl_dtor || !g_query_model || !g_pl_find || !g_pi_get)
        return -1;

    d_zmem(pl, sizeof(pl));
    g_pl_ctor(pl, 0u);
    /* Verified from ACT_IconStillRecImageQuality (viewUnified2.so 0x529b88): "model/CAMERA" */
    if (g_query_model("model/CAMERA", STL_QUAL_QUERY_ID, pl, NULL) != 0) {
        void *p = g_pl_find(pl, STL_QUAL_PARAM_ID);
        if (p) val = g_pi_get(p);
    }
    g_pl_dtor(pl);
    return val;
}

int a7r3_dexp_can_enable(int *out_reason)
{
    int drv, qual;

    if (!g_installed || !a7r3_sd_file_ready() || !g_dmm_alloc) {
        if (out_reason) *out_reason = A7R3_DEXP_GATE_NOT_READY;
        return 0;
    }
    drv = query_drive_mode();
    qual = query_img_quality();
    if (drv != g_last_drv_mode || qual != g_last_img_qual) {
        a7r3_log_hex("DEXP_DRV=", (unsigned long)(uint32_t)drv);
        a7r3_log_hex("DEXP_QUAL=", (unsigned long)(uint32_t)qual);
    }
    g_last_drv_mode = drv;
    g_last_img_qual = qual;

    if (drv != DEXP_DRV_SINGLE) {
        if (out_reason) *out_reason = A7R3_DEXP_GATE_DRIVE;
        return 0;
    }
    if (qual == DEXP_QUAL_RAW_ONLY) {
        if (out_reason) *out_reason = A7R3_DEXP_GATE_NO_JPEG;
        return 0;
    }
    if (out_reason) *out_reason = A7R3_DEXP_GATE_OK;
    return 1;
}

void a7r3_dexp_get_diag(int *out_drv_mode, int *out_img_qual)
{
    int drv = query_drive_mode();
    int qual = query_img_quality();
    g_last_drv_mode = drv;
    g_last_img_qual = qual;
    if (out_drv_mode) *out_drv_mode = drv;
    if (out_img_qual) *out_img_qual = qual;
}

/* =========================================================================
 * DMM 84 MB Shot 1 buffer (cached O_RDWR — CPU-only, zero DMA!)
 * ========================================================================= */
static void dexp_free_buf(void)
{
    uint8_t resp[0x20];
    if (!g_has_buf) return;
    if (g_va_yuv) {
        g_phyc_dtor(g_phyc_obj);
        g_va_yuv = NULL;
    }
    d_zmem(resp, sizeof(resp));
    g_dmm_close(g_dmm_obj, resp, g_unit.unit_handle, 0u);
    d_zmem(resp, sizeof(resp));
    g_dmm_free(g_dmm_obj, resp, g_unit.unit_handle, 0u);
    g_dmm_dtor(g_dmm_obj);
    g_has_buf = 0;
    g_shot1_y = NULL;
    g_shot1_cb = NULL;
    g_shot1_cr = NULL;
    g_shot1_w = 0u;
    g_shot1_h = 0u;
    g_shot1_cstride = 0u;
    g_shot1_exif_len = 0u;
}

static int dexp_alloc_buf(void)
{
    uint8_t resp[0x20];
    if (g_has_buf) return 0;

    d_zmem(g_dmm_obj, sizeof(g_dmm_obj));
    g_dmm_ctor(g_dmm_obj, (uint16_t)DMM_CLIENT_UNIT_ID);

    d_zmem(&g_unit, sizeof(g_unit));
    if (g_dmm_alloc(g_dmm_obj, &g_unit, DMM_UNIT_SHOT1_YUV, 1u, 0u) != 0 ||
        g_unit.ret_code != 0 || !g_unit.unit_handle || g_unit.size < 84000000u) {
        a7r3_log_hex("DEXP_ALLOC_FAIL=", (unsigned long)(uint16_t)g_unit.ret_code);
        g_dmm_dtor(g_dmm_obj);
        return -1;
    }

    d_zmem(resp, sizeof(resp));
        g_dmm_open(g_dmm_obj, resp, g_unit.unit_handle, 0u, 0u);

    /* cache_mode=0 (O_RDWR cached) — pure CPU access, much faster than O_SYNC! */
    d_zmem(g_phyc_obj, sizeof(g_phyc_obj));
    g_phyc_ctor(g_phyc_obj, g_unit.phy_addr, g_unit.size, 0, (uint32_t)DMM_CLIENT_UNIT_ID);
    g_va_yuv = (uint8_t *)g_phyc_get(g_phyc_obj);
    if (!g_va_yuv) {
        d_zmem(resp, sizeof(resp));
        g_dmm_close(g_dmm_obj, resp, g_unit.unit_handle, 0u);
        d_zmem(resp, sizeof(resp));
        g_dmm_free(g_dmm_obj, resp, g_unit.unit_handle, 0u);
        g_dmm_dtor(g_dmm_obj);
        return -2;
    }
    g_has_buf = 1;
    a7r3_log_hex("DEXP_BUF_PA=", g_unit.phy_addr);
    a7r3_log_hex("DEXP_BUF_SZ=", g_unit.size);
    return 0;
}

/* =========================================================================
 * SD card scan & streaming read/write callbacks (64 KB .bss bounce inside swj)
 * ========================================================================= */
struct sd_io_ctx {
    struct a7r3_sd_stream stream;
    int     open;
};

static uint32_t d_udiv32(uint32_t n, uint32_t d)
{
    uint32_t q = 0u, r = 0u;
    int i;
    if (d == 0u) return 0u;
    for (i = 31; i >= 0; i--) {
        r = (r << 1) | ((n >> (unsigned)i) & 1u);
        if (r >= d) { r -= d; q |= (1u << (unsigned)i); }
    }
    return q;
}

static uint32_t d_rd16_be_le(const uint8_t *p, int be)
{
    return be ? (((uint32_t)p[0] << 8) | p[1]) : ((uint32_t)p[0] | ((uint32_t)p[1] << 8));
}

static uint32_t d_rd32_be_le(const uint8_t *p, int be)
{
    return be ? (((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3])
              : ((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}

static uint32_t d_parse_exif_orient(const uint8_t *buf, uint32_t len)
{
    uint32_t limit, i, tiff_off = 0xffffffffu, ifd0, n0;
    int be = 0;
    if (!buf || len < 16u) return 1u;
    limit = (len < 256u) ? len : 256u;
    for (i = 0u; i + 8u <= limit; i++) {
        if (buf[i] == 'I' && buf[i + 1u] == 'I' && buf[i + 2u] == 0x2au && buf[i + 3u] == 0x00u) {
            be = 0; tiff_off = i; break;
        }
        if (buf[i] == 'M' && buf[i + 1u] == 'M' && buf[i + 2u] == 0x00u && buf[i + 3u] == 0x2au) {
            be = 1; tiff_off = i; break;
        }
    }
    if (tiff_off == 0xffffffffu || tiff_off + 8u > len) return 1u;
    ifd0 = d_rd32_be_le(buf + tiff_off + 4u, be);
    if (ifd0 > len - tiff_off || len - tiff_off - ifd0 < 2u) return 1u;
    n0 = d_rd16_be_le(buf + tiff_off + ifd0, be);
    if (n0 > 64u) n0 = 64u;
    for (i = 0u; i < n0; i++) {
        uint32_t eoff = tiff_off + ifd0 + 2u + i * 12u;
        if (eoff + 12u > len) break;
        if (d_rd16_be_le(buf + eoff, be) == 0x0112u) {
            uint32_t o = d_rd16_be_le(buf + eoff + 8u, be);
            return (o == 1u || o == 3u || o == 6u || o == 8u) ? o : 1u;
        }
    }
    return 1u;
}

static int sd_read_cb(void *ctx, uint8_t *buf, uint32_t max_len)
{
    struct sd_io_ctx *io = (struct sd_io_ctx *)ctx;
    unsigned t0;
    int rc;
    if (!io || !io->open) return -1;
    t0 = a7r3_now_ms();
    rc = a7r3_sd_stream_read(&io->stream, buf, max_len);
    g_read_ms_acc += (a7r3_now_ms() - t0);
    return rc;
}

static int sd_seek_set(struct sd_io_ctx *io, uint32_t off)
{
    if (!io || !io->open) return -1;
    return a7r3_sd_stream_seek(&io->stream, off);
}

static int mpf_read_cb(void *ctx, uint8_t *buf, uint32_t max_len)
{
    int rc;
    if (g_mpf_rem == 0u) return 0;
    if (max_len > g_mpf_rem) max_len = g_mpf_rem;
    rc = sd_read_cb(ctx, buf, max_len);
    if (rc > 0)
        g_mpf_rem -= (uint32_t)rc;
    return rc;
}

static int sd_write_cb(void *ctx, const uint8_t *buf, uint32_t len)
{
    struct sd_io_ctx *io = (struct sd_io_ctx *)ctx;
    if (!io || !io->open) return -1;
    return a7r3_sd_stream_write(&io->stream, buf, len);
}

static int d_extract_num(const char *name)
{
    /* Extract trailing decimal digits before '.' (e.g. _DSC5790.JPG -> 5790) */
    int len = 0, i, end, val = -1, mul = 1;
    while (name[len]) len++;
    end = len;
    for (i = len - 1; i >= 0; i--) {
        if (name[i] == '.') { end = i; break; }
    }
    for (i = end - 1; i >= 0 && name[i] >= '0' && name[i] <= '9'; i--) {
        if (val < 0) val = 0;
        val += (int)(name[i] - '0') * mul;
        mul *= 10;
    }
    return val;
}

static int find_latest_jpg(char *out_path, unsigned path_cap,
                           char *out_dir, unsigned dir_cap,
                           char *out_name, unsigned name_cap,
                           char *out_dch, char *out_pf, uint8_t *out_tntfs,
                           int log_info)
{
    unsigned drives;
    int di;
    char gbest_path[96], gbest_dir[80], gbest_name[32];
    char gbest_dch = 'A', gbest_pf = 'E';
    uint8_t gbest_tntfs = 0u;
    int gbest_num = -1;
    unsigned total_dirs = 0u;

    if (!g_fsys_mount_drives || !g_fsys_get_drv || !g_fsys_get_mutex || !g_fsys_unlock_dev)
        return -1;
    drives = g_fsys_mount_drives();
    if (!drives) drives = 0x7u;

    gbest_path[0] = '\0'; gbest_dir[0] = '\0'; gbest_name[0] = '\0';

    /* Drive A is the internal flash on A7R3A; scan only SD/MMC mounts. */
    for (di = 1; di < 26; di++) {
        char dch = (char)('A' + di);
        char root[8];
        void *drv = NULL;
        int mtx = 0;
        const uint32_t *st;
        uint8_t fs_type;
        const char *dev_name;

        if (!(drives & (1u << (unsigned)di))) continue;
        root[0] = dch; root[1] = ':'; root[2] = '\\'; root[3] = '\0';
        if (g_fsys_get_drv(root, &drv) != 0 || !drv || !a7r3_pm_readable(drv, 0x980u))
            continue;
        mtx = g_fsys_get_mutex((const uint8_t *)drv + 0x954);
        st = *(const uint32_t *const *)((const uint8_t *)drv + 0x135c);
        dev_name = (const char *)drv + 0x954;
        if (!st || !a7r3_pm_readable(st, 4u) || ((*st) & 0x140u) != 0u ||
            !a7r3_pm_readable(dev_name, 8u) || !a7r3_bytes_eq(dev_name, "/dev/mmc", 8u)) {
            g_fsys_unlock_dev(mtx);
            continue;
        }
        fs_type = *((const uint8_t *)drv + 0x920);

        if (fs_type != 0x10u) {
            char pf = *((const char *)drv + 0x0a);
            char pat[48];
            char top1[32], top2[32];
            unsigned nsub = 0u, si;
            int rc;
            top1[0] = '\0'; top2[0] = '\0';
            if (pf < 'A' || pf > 'Z') pf = dch;
            pat[0] = pf; pat[1] = ':'; pat[2] = '\\';
            pat[3] = 'D'; pat[4] = 'C'; pat[5] = 'I'; pat[6] = 'M';
            pat[7] = '\\'; pat[8] = '*'; pat[9] = '\0';
            if (a7r3_pm_writable((uint8_t *)drv + 0x254, 1u))
                ((uint8_t *)drv)[0x254] = 0u;
            d_zmem(g_find1, sizeof(g_find1));
            rc = g_prfile_fsfirst(drv, pat, 0x80u, g_find1);
            if (rc != 0 && (pf == 'A' || pf == 'C' || pf == 'E')) {
                char pf_alt = (char)(pf + 1);
                pat[0] = pf_alt;
                if (a7r3_pm_writable((uint8_t *)drv + 0x254, 1u))
                    ((uint8_t *)drv)[0x254] = 0u;
                d_zmem(g_find1, sizeof(g_find1));
                rc = g_prfile_fsfirst(drv, pat, 0x80u, g_find1);
                if (rc == 0) pf = pf_alt;
            }
            /* Track the newest 2 DCIM subfolders across ALL folders (no 8-dir limit!) */
            while (rc == 0 && nsub < 256u) {
                const char *dname = *(const char *const *)g_find1;
                uint8_t attr = g_find1[0x26];
                if (dname && a7r3_pm_readable(dname, 1u) && (attr & 0x10u) && dname[0] != '.') {
                    nsub++;
                    if (!top1[0] || d_str_cmp_ci(dname, top1) > 0) {
                        d_scopy(top2, top1, sizeof(top2));
                        d_scopy(top1, dname, sizeof(top1));
                    } else if (!top2[0] || d_str_cmp_ci(dname, top2) > 0) {
                        d_scopy(top2, dname, sizeof(top2));
                    }
                }
                rc = g_prfile_fsnext(drv, g_find1);
            }
            total_dirs += nsub;
            for (si = 0u; si < 2u; si++) {
                const char *sd = (si == 0u) ? top1 : top2;
                char dirbuf[80], fpat[96];
                unsigned k = 0u, count = 0u;
                int rc2;
                if (!sd[0]) continue;
                dirbuf[k++] = pf; dirbuf[k++] = ':'; dirbuf[k++] = '\\';
                dirbuf[k++] = 'D'; dirbuf[k++] = 'C'; dirbuf[k++] = 'I'; dirbuf[k++] = 'M'; dirbuf[k++] = '\\';
                d_scopy(dirbuf + k, sd, sizeof(dirbuf) - k);
                d_scopy(fpat, dirbuf, sizeof(fpat) - 3u);
                k = 0u; while (fpat[k]) k++;
                fpat[k++] = '\\'; fpat[k++] = '*'; fpat[k] = '\0';
                if (a7r3_pm_writable((uint8_t *)drv + 0x254, 1u))
                    ((uint8_t *)drv)[0x254] = 0u;
                d_zmem(g_find2, sizeof(g_find2));
                rc2 = g_prfile_fsfirst(drv, fpat, 0x80u, g_find2);
                while (rc2 == 0 && count < 9999u) {
                    const char *fname = *(const char *const *)g_find2;
                    uint8_t fattr = g_find2[0x26];
                    uint32_t fsz = d_rd_le32(g_find2 + 0x08);
                    count++;
                    if (fname && a7r3_pm_readable(fname, 1u) && !(fattr & 0x10u) &&
                        fname[0] != '.' && d_ends_jpg(fname) && !d_starts_dxp(fname) && fsz > 1000u) {
                        int fnum = d_extract_num(fname);
                        int better = 0;
                        if (!gbest_name[0]) {
                            better = 1;
                        } else if (d_str_cmp_ci(dirbuf, gbest_dir) > 0) {
                            better = 1;
                        } else if (d_str_eq_ci(dirbuf, gbest_dir)) {
                            if (fnum >= 0 && gbest_num >= 0 && fnum != gbest_num)
                                better = (fnum > gbest_num);
                            else
                                better = (d_str_cmp_ci(fname, gbest_name) > 0);
                        }
                        if (better) {
                            unsigned p = 0u;
                            d_scopy(gbest_dir, dirbuf, sizeof(gbest_dir));
                            d_scopy(gbest_path, dirbuf, sizeof(gbest_path) - 2u);
                            while (gbest_path[p]) p++;
                            gbest_path[p++] = '\\';
                            d_scopy(gbest_path + p, fname, sizeof(gbest_path) - p);
                            d_scopy(gbest_name, fname, sizeof(gbest_name));
                            gbest_dch = dch;
                            gbest_pf = pf;
                            gbest_tntfs = 0u;
                            gbest_num = fnum;
                        }
                    }
                    rc2 = g_prfile_fsnext(drv, g_find2);
                }
            }
            g_fsys_unlock_dev(mtx);
        } else if (g_tntfs_opendir && g_tntfs_readdir && g_tntfs_closedir) {
            char dpath[48], top1[32], top2[32];
            void *dir;
            unsigned si;
            top1[0] = '\0'; top2[0] = '\0';
            dpath[0] = dch; dpath[1] = ':'; dpath[2] = '\\';
            dpath[3] = 'D'; dpath[4] = 'C'; dpath[5] = 'I'; dpath[6] = 'M'; dpath[7] = '\0';
            dir = g_tntfs_opendir(dpath);
            if (dir) {
                for (;;) {
                    const uint8_t *ent = (const uint8_t *)g_tntfs_readdir(dir);
                    const char *dname;
                    if (!ent || !a7r3_pm_readable(ent, 0x14u)) break;
                    dname = (const char *)(ent + 0x13);
                    if (ent[0x12] != 4u || dname[0] == '.' || !dname[0]) continue;
                    total_dirs++;
                    if (!top1[0] || d_str_cmp_ci(dname, top1) > 0) {
                        d_scopy(top2, top1, sizeof(top2));
                        d_scopy(top1, dname, sizeof(top1));
                    } else if (!top2[0] || d_str_cmp_ci(dname, top2) > 0) {
                        d_scopy(top2, dname, sizeof(top2));
                    }
                }
                g_tntfs_closedir(dir);
            }
            for (si = 0u; si < 2u; si++) {
                const char *sd = (si == 0u) ? top1 : top2;
                char sub[80];
                void *sdir;
                unsigned k = 0u;
                if (!sd[0]) continue;
                d_scopy(sub, dpath, sizeof(sub) - 2u);
                while (sub[k]) k++;
                sub[k++] = '\\';
                d_scopy(sub + k, sd, sizeof(sub) - k);
                sdir = g_tntfs_opendir(sub);
                if (sdir) {
                    for (;;) {
                        const uint8_t *fe = (const uint8_t *)g_tntfs_readdir(sdir);
                        const char *fname;
                        if (!fe || !a7r3_pm_readable(fe, 0x14u)) break;
                        fname = (const char *)(fe + 0x13);
                        if (fe[0x12] == 4u || fname[0] == '.' || !fname[0]) continue;
                        if (d_ends_jpg(fname) && !d_starts_dxp(fname)) {
                            int fnum = d_extract_num(fname);
                            int better = 0;
                            if (!gbest_name[0]) better = 1;
                            else if (d_str_cmp_ci(sub, gbest_dir) > 0) better = 1;
                            else if (d_str_eq_ci(sub, gbest_dir)) {
                                if (fnum >= 0 && gbest_num >= 0 && fnum != gbest_num)
                                    better = (fnum > gbest_num);
                                else
                                    better = (d_str_cmp_ci(fname, gbest_name) > 0);
                            }
                            if (better) {
                                unsigned p = 0u;
                                d_scopy(gbest_dir, sub, sizeof(gbest_dir));
                                d_scopy(gbest_path, sub, sizeof(gbest_path) - 2u);
                                while (gbest_path[p]) p++;
                                gbest_path[p++] = '\\';
                                d_scopy(gbest_path + p, fname, sizeof(gbest_path) - p);
                                d_scopy(gbest_name, fname, sizeof(gbest_name));
                                gbest_dch = dch;
                                gbest_pf = dch;
                                gbest_tntfs = 1u;
                                gbest_num = fnum;
                            }
                        }
                    }
                    g_tntfs_closedir(sdir);
                }
            }
            g_fsys_unlock_dev(mtx);
        } else {
            g_fsys_unlock_dev(mtx);
        }
    }

    if (log_info) {
        a7r3_log_hex("DEXP_DIRS=", (unsigned long)total_dirs);
        if (gbest_path[0]) {
            a7r3_log_str("DEXP_BEST="); a7r3_log_str(gbest_path); a7r3_log_str("\n");
        } else {
            a7r3_log_str("DEXP_BEST=NONE\n");
        }
    }

    if (gbest_path[0]) {
        d_scopy(out_path, gbest_path, path_cap);
        d_scopy(out_dir, gbest_dir, dir_cap);
        d_scopy(out_name, gbest_name, name_cap);
        if (out_dch) *out_dch = gbest_dch;
        *out_pf = gbest_pf;
        *out_tntfs = gbest_tntfs;
        return 0;
    }
    return -1;
}

/* Streaming open/close through the shared SD-only layer.  The layer owns the
 * /dev/mmc guard, per-drive lock, path validation and PrFILE2/TNTFS ABI
 * selection; the worker only sees a validated handle. */
static int sd_io_open_read(struct sd_io_ctx *io, const char *path, char dch)
{
    if (!io || !path) return -1;
    d_zmem(io, sizeof(*io));
    if (a7r3_sd_stream_open_read(&io->stream, dch, path) != 0)
        return -1;
    io->open = 1;
    return 0;
}

static int sd_io_open_write(struct sd_io_ctx *io, const char *path, char dch)
{
    if (!io || !path) return -1;
    d_zmem(io, sizeof(*io));
    if (a7r3_sd_stream_open_write(&io->stream, dch, path, NULL) != 0)
        return -1;
    io->open = 1;
    return 0;
}

static void sd_io_close(struct sd_io_ctx *io)
{
    if (!io) return;
    if (io->open) {
        a7r3_sd_stream_close(&io->stream);
        io->open = 0;
    }
}

static int dexp_pct_u32(uint32_t cur, uint32_t total)
{
    uint32_t scaled, pct = 0u;
    if (total == 0u) return 0;
    if (cur >= total) return 100;
    /* Multiply by 100 then count subtractions (called at most ~700x per photo). */
    scaled = cur * 100u;
    while (scaled >= total && pct < 100u) {
        scaled -= total;
        pct++;
    }
    return (int)pct;
}

static const char *blend_short_name(int mode)
{
    switch (mode) {
    case A7R3_DEXP_BLEND_ADD:     return "ADD";
    case A7R3_DEXP_BLEND_SCREEN:  return "SCR";
    case A7R3_DEXP_BLEND_LIGHTEN: return "LGT";
    case A7R3_DEXP_BLEND_DARKEN:  return "DRK";
    default:                      return "AVG";
    }
}

static void fmt_u3_pct(char *dst, int pct)
{
    int v = pct;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (v == 100) {
        dst[0] = '1'; dst[1] = '0'; dst[2] = '0'; dst[3] = '%'; dst[4] = '\0';
    } else if (v >= 10) {
        int tens = 0;
        while (v >= 10) { v -= 10; tens++; }
        dst[0] = (char)('0' + tens);
        dst[1] = (char)('0' + v);
        dst[2] = '%';
        dst[3] = '\0';
    } else {
        dst[0] = (char)('0' + v);
        dst[1] = '%';
        dst[2] = '\0';
    }
}

static void append_str(char *dst, unsigned cap, const char *src)
{
    unsigned k = 0u, i = 0u;
    while (k < cap && dst[k]) k++;
    while (k + 1u < cap && src[i]) dst[k++] = src[i++];
    if (cap > 0u) dst[k] = '\0';
}

static void render_panel(int st, int phase, int pct, int mode, int force)
{
    const int W = (int)DEXP_PANEL_W;
    const int H = (int)DEXP_PANEL_H;
    int menu_open = a7r3_menu_touch_menu_open();
    char big[8];
    char sub[24];
    char pbuf[8];
    uint16_t border, accent, bar_fg;
    int key, show_bar = 0, bar_pct = pct, tx, n;

    if ((!g_enabled && phase != DEXP_PROG_DONE) || menu_open) {
        if (g_panel_visible) {
            a7r3_fb_panel_hide();
            g_panel_visible = 0;
            g_panel_last_key = -1;
        }
        return;
    }

    key = (st << 20) | (phase << 16) | (mode << 12) | ((int)(pq_count() & 0xfu) << 8) | (pct & 0xff);
    if (!force && g_panel_visible && key == g_panel_last_key)
        return;
    g_panel_last_key = key;

    border = DEXP_COL_ACCENT_DIM;
    accent = DEXP_COL_CYAN;
    bar_fg = DEXP_COL_CYAN;
    big[0] = '\0';
    sub[0] = '\0';

    if (phase == DEXP_PROG_DONE) {
        accent = DEXP_COL_GREEN;
        bar_fg = DEXP_COL_GREEN;
        append_str(big, sizeof(big), "2/2");
        append_str(sub, sizeof(sub), g_last_saved_name[0] ? g_last_saved_name : "DONE");
        show_bar = 1;
        bar_pct = 100;
    } else if (st == A7R3_DEXP_ST_BUSY) {
        if (phase == DEXP_PROG_DEC1) {
            accent = DEXP_COL_CYAN;
            bar_fg = DEXP_COL_CYAN;
            append_str(big, sizeof(big), "1/2");
            append_str(sub, sizeof(sub), "DEC1 ");
        } else if (phase == DEXP_PROG_BLND) {
            accent = DEXP_COL_ACCENT;
            bar_fg = DEXP_COL_ACCENT;
            append_str(big, sizeof(big), "2/2");
            append_str(sub, sizeof(sub), "BLND ");
        } else {
            accent = DEXP_COL_GREEN;
            bar_fg = DEXP_COL_GREEN;
            append_str(big, sizeof(big), "2/2");
            append_str(sub, sizeof(sub), "SAVE ");
        }
        fmt_u3_pct(pbuf, pct);
        append_str(sub, sizeof(sub), pbuf);
        show_bar = 1;
    } else if (st == A7R3_DEXP_ST_WAIT_SHOT2) {
        accent = DEXP_COL_ACCENT;
        append_str(big, sizeof(big), "2/2");
        append_str(sub, sizeof(sub), "GHOST  ");
        append_str(sub, sizeof(sub), blend_short_name(mode));
    } else {
        accent = DEXP_COL_CYAN;
        append_str(big, sizeof(big), "1/2");
        append_str(sub, sizeof(sub), "READY  ");
        append_str(sub, sizeof(sub), blend_short_name(mode));
    }

    a7r3_draw_fill_rect_s(g_panel_px, W, W, H, 0, 0, W, H, DEXP_COL_BG);
    a7r3_draw_stroke_rect_s(g_panel_px, W, W, H, 0, 0, W, H, 2, border);
    a7r3_draw_fill_rect_s(g_panel_px, W, W, H, 0, 0, 3, H, accent);

    /* Header tag */
    a7r3_draw_text_ascii_s(g_panel_px, W, W, H, 10, 6, "DEXP", DEXP_COL_DIM, 1);
    {
        unsigned qn = pq_count();
        if (qn > 0u) {
            char qb[8];
            qb[0] = 'Q'; qb[1] = ':'; qb[2] = (char)('0' + (qn < 9u ? qn : 9u)); qb[3] = '\0';
            a7r3_draw_text_ascii_s(g_panel_px, W, W, H, W - 26, 6, qb, DEXP_COL_ACCENT, 1);
        } else {
            a7r3_draw_text_ascii_s(g_panel_px, W, W, H, W - 26, 6, blend_short_name(mode), accent, 1);
        }
    }

    /* Large Focus-Bracket style shot counter ("1/2" / "2/2") */
    n = 0; while (big[n]) n++;
    tx = (W - n * 18) / 2;
    if (tx < 8) tx = 8;
    a7r3_draw_text_ascii_s(g_panel_px, W, W, H, tx, 20, big, DEXP_COL_TEXT, 3);

    /* Status line */
    n = 0; while (sub[n]) n++;
    tx = (W - n * 6) / 2;
    if (tx < 6) tx = 6;
    a7r3_draw_text_ascii_s(g_panel_px, W, W, H, tx, 49, sub, DEXP_COL_TEXT, 1);

    /* Progress bar (shown during DEC1 / BLND / SAVE / DONE) */
    if (show_bar) {
        int bx = 10, by = 64, bw = W - 20, bh = 10;
        int fill_w = 0;
        if (bar_pct < 0) bar_pct = 0;
        if (bar_pct > 100) bar_pct = 100;
        if (bar_pct > 0) {
            uint32_t tmp = (uint32_t)bar_pct * (uint32_t)(bw - 2);
            while (tmp >= 100u) { tmp -= 100u; fill_w++; }
        }
        a7r3_draw_stroke_rect_s(g_panel_px, W, W, H, bx, by, bw, bh, 1, DEXP_COL_DIM);
        if (fill_w > 0)
            a7r3_draw_fill_rect_s(g_panel_px, W, W, H, bx + 1, by + 1, fill_w, bh - 2, bar_fg);
    } else {
        const char *hint = (st == A7R3_DEXP_ST_WAIT_SHOT2) ? "SHOOT 2ND JPG" : "SHOOT 1ST JPG";
        n = 0; while (hint[n]) n++;
        tx = (W - n * 6) / 2;
        a7r3_draw_text_ascii_s(g_panel_px, W, W, H, tx, 61, hint, DEXP_COL_DIM, 1);
        a7r3_draw_text_ascii_s(g_panel_px, W, W, H, W - 40, 72, "[VIEW]", DEXP_COL_ACCENT, 1);
    }

    a7r3_fb_panel_set(DEXP_PANEL_X, DEXP_PANEL_Y, W, H, g_panel_px);
    a7r3_fb_panel_pump();
    g_panel_visible = 1;
}

/* =========================================================================
 * Decode callbacks for Shot 1 (store + build ghost) and Shot 2 (in-place SWAR)
 * ========================================================================= */
static int on_shot1_row(void *ctx, uint32_t y_top, uint32_t rows, uint32_t width,
                        const uint8_t *y_row, const uint8_t *cb_row, const uint8_t *cr_row)
{
    uint32_t cw = (width + 1u) >> 1;
    uint32_t r;
    (void)ctx;
    if (g_cancel_req) return -1;
    if (!g_shot1_y || y_top + rows > g_shot1_h || width != g_shot1_w)
        return -1;

    for (r = 0u; r < rows; r++) {
        uint8_t *dy  = g_shot1_y  + (y_top + r) * g_shot1_w;
        uint8_t *dcb = g_shot1_cb + (y_top + r) * g_shot1_cstride;
        uint8_t *dcr = g_shot1_cr + (y_top + r) * g_shot1_cstride;
        const uint8_t *sy  = y_row  + r * width;
        const uint8_t *scb = cb_row + r * cw;
        const uint8_t *scr = cr_row + r * cw;
        d_copy_fast(dy,  sy,  width);
        d_copy_fast(dcb, scb, cw);
        d_copy_fast(dcr, scr, cw);
    }
    g_prog_pct = dexp_pct_u32(y_top + rows, g_shot1_h);
    return 0;
}

static int on_shot2_row(void *ctx, uint32_t y_top, uint32_t rows, uint32_t width,
                        const uint8_t *y_row, const uint8_t *cb_row, const uint8_t *cr_row)
{
    uint32_t cw = (width + 1u) >> 1;
    uint32_t r;
    int mode = g_blend_mode;
    /* Keep chroma neutral under Add/Screen to prevent color casts. */
    int c_mode = (mode == SWJ_BLEND_ADD || mode == SWJ_BLEND_SCREEN)
                     ? SWJ_BLEND_AVERAGE : mode;
    (void)ctx;
    if (g_cancel_req) return -1;
    if (!g_shot1_y || width != g_shot1_w || y_top + rows > g_shot1_h)
        return -1;

    for (r = 0u; r < rows; r++) {
        uint8_t *dy  = g_shot1_y  + (y_top + r) * g_shot1_w;
        uint8_t *dcb = g_shot1_cb + (y_top + r) * g_shot1_cstride;
        uint8_t *dcr = g_shot1_cr + (y_top + r) * g_shot1_cstride;
        swj_blend_plane_swar(dy,  y_row  + r * width, width, mode,   128u);
        swj_blend_plane_swar(dcb, cb_row + r * cw,    cw,    c_mode, 128u);
        swj_blend_plane_swar(dcr, cr_row + r * cw,    cw,    c_mode, 128u);
    }
    g_prog_pct = dexp_pct_u32(y_top + rows, g_shot1_h);
    return 0;
}

static void build_ghost_preview(void)
{
    uint32_t orient, rw, rh, disp_w, disp_h, off_x, off_y;
    uint32_t dx, dy, i, total = GHOST_W * GHOST_H;
    uint32_t step_x, step_y;
    uint8_t alpha = g_ghost_alpha[g_ghost_idx];

    if (!g_shot1_y || !g_shot1_w || !g_shot1_h || alpha == 0u)
        return;

    /* Clear canvas to transparent 0 (keeps portrait letterbox / margins clean) */
    for (i = 0u; i < total; i += 2u)
        *(uint32_t *)(g_ghost_px + i) = 0u;

    orient = d_parse_exif_orient(g_shot1_exif, g_shot1_exif_len);
    a7r3_log_hex("DEXP_ORIENT=", (unsigned long)orient);

    if (orient == 6u || orient == 8u) {
        rw = g_shot1_h;
        rh = g_shot1_w;
    } else {
        rw = g_shot1_w;
        rh = g_shot1_h;
    }

    if (rw * GHOST_H >= rh * GHOST_W) {
        disp_w = GHOST_W;
        disp_h = d_udiv32(GHOST_W * rh, rw);
        if (disp_h < 1u) disp_h = 1u;
        if (disp_h > GHOST_H) disp_h = GHOST_H;
        off_x = 0u;
        off_y = (GHOST_H - disp_h) >> 1;
    } else {
        disp_h = GHOST_H;
        disp_w = d_udiv32(GHOST_H * rw, rh);
        if (disp_w < 1u) disp_w = 1u;
        if (disp_w > GHOST_W) disp_w = GHOST_W;
        off_x = (GHOST_W - disp_w) >> 1;
        off_y = 0u;
    }

    /* 16.16 fixed-point mapping + 2x2 box-filter average for crisp, alias-free 1:1 ghost */
    step_x = d_udiv32(rw << 16, disp_w);
    step_y = d_udiv32(rh << 16, disp_h);
    uint32_t hx = step_x >> 2;
    uint32_t hy = step_y >> 2;
    uint32_t max_sx = g_shot1_w - 1u;
    uint32_t max_sy = g_shot1_h - 1u;

    for (dy = 0u; dy < disp_h; dy++) {
        uint32_t v_fp = dy * step_y + (step_y >> 1);
        uint16_t *dst = g_ghost_px + (off_y + dy) * GHOST_W + off_x;
        for (dx = 0u; dx < disp_w; dx++) {
            uint32_t u_fp = dx * step_x + (step_x >> 1);
            uint32_t u0 = (u_fp > hx) ? ((u_fp - hx) >> 16) : 0u;
            uint32_t u1 = (u_fp + hx) >> 16;
            uint32_t v0 = (v_fp > hy) ? ((v_fp - hy) >> 16) : 0u;
            uint32_t v1 = (v_fp + hy) >> 16;
            uint32_t sx0, sx1, sy0, sy1;
            int32_t y, cb, cr, r, g, b;

            if (orient == 6u) {
                /* 90 deg CW: display (u, v) -> src (v, h-1-u) */
                sx0 = v0; sx1 = v1;
                sy0 = (u1 < max_sy) ? (max_sy - u1) : 0u;
                sy1 = (u0 < max_sy) ? (max_sy - u0) : 0u;
            } else if (orient == 8u) {
                /* 270 deg CW: display (u, v) -> src (w-1-v, u) */
                sx0 = (v1 < max_sx) ? (max_sx - v1) : 0u;
                sx1 = (v0 < max_sx) ? (max_sx - v0) : 0u;
                sy0 = u0; sy1 = u1;
            } else if (orient == 3u) {
                sx0 = (u1 < max_sx) ? (max_sx - u1) : 0u;
                sx1 = (u0 < max_sx) ? (max_sx - u0) : 0u;
                sy0 = (v1 < max_sy) ? (max_sy - v1) : 0u;
                sy1 = (v0 < max_sy) ? (max_sy - v0) : 0u;
            } else {
                sx0 = u0; sx1 = u1;
                sy0 = v0; sy1 = v1;
            }
            if (sx0 > max_sx) sx0 = max_sx;
            if (sx1 > max_sx) sx1 = max_sx;
            if (sy0 > max_sy) sy0 = max_sy;
            if (sy1 > max_sy) sy1 = max_sy;

            {
                const uint8_t *py0  = g_shot1_y  + sy0 * g_shot1_w;
                const uint8_t *py1  = g_shot1_y  + sy1 * g_shot1_w;
                const uint8_t *pcb0 = g_shot1_cb + sy0 * g_shot1_cstride;
                const uint8_t *pcb1 = g_shot1_cb + sy1 * g_shot1_cstride;
                const uint8_t *pcr0 = g_shot1_cr + sy0 * g_shot1_cstride;
                const uint8_t *pcr1 = g_shot1_cr + sy1 * g_shot1_cstride;
                uint32_t cx0 = sx0 >> 1, cx1 = sx1 >> 1;
                y  = (int32_t)(((uint32_t)py0[sx0] + py0[sx1] + py1[sx0] + py1[sx1] + 2u) >> 2);
                cb = (int32_t)(((uint32_t)pcb0[cx0] + pcb0[cx1] + pcb1[cx0] + pcb1[cx1] + 2u) >> 2) - 128;
                cr = (int32_t)(((uint32_t)pcr0[cx0] + pcr0[cx1] + pcr1[cx0] + pcr1[cx1] + 2u) >> 2) - 128;
            }

            /* BT.601 integer YCbCr -> RGB888 -> RGBA4444 */
            r = y + ((359 * cr + 128) >> 8);
            g = y - ((88 * cb + 183 * cr + 128) >> 8);
            b = y + ((454 * cb + 128) >> 8);
            if (r < 0) r = 0; else if (r > 255) r = 255;
            if (g < 0) g = 0; else if (g > 255) g = 255;
            if (b < 0) b = 0; else if (b > 255) b = 255;
            dst[dx] = (uint16_t)(((uint32_t)(r >> 4) << 12) |
                                 ((uint32_t)(g >> 4) << 8)  |
                                 ((uint32_t)(b >> 4) << 4)  |
                                 (uint32_t)alpha);
        }
    }
    g_ghost_dirty = 1;
}

static struct swj_enc_slot g_enc_slot0;
static struct swj_enc_slot g_enc_slot1;
static uint8_t g_enc_bounce[SWJ_IO_BUF_BYTES];

struct mem_wr_ctx {
    uint8_t *base;
    uint32_t cap;
    uint32_t len;
};

static int mem_wr_cb(void *ctx, const uint8_t *buf, uint32_t len)
{
    struct mem_wr_ctx *m = (struct mem_wr_ctx *)ctx;
    if (!m || m->len + len > m->cap) return -1;
    d_copy_fast(m->base + m->len, buf, len);
    m->len += len;
    return (int)len;
}

struct enc_bot_job {
    uint32_t w, h, cs, my_start, my_end, dri_rows, rst_phase;
    int quality;
    struct mem_wr_ctx mw;
    volatile int rc;
    volatile int done;
};
static struct enc_bot_job g_enc_bot;

static void *enc_bot_worker(void *arg)
{
    struct enc_bot_job *j = (struct enc_bot_job *)arg;
    j->rc = swj_enc_encode_rows(&g_enc_slot1, j->w, j->h,
                                j->my_start, j->my_end,
                                g_shot1_y, j->w,
                                g_shot1_cb, g_shot1_cr, j->cs,
                                j->quality, j->dri_rows, j->rst_phase, 1,
                                mem_wr_cb, &j->mw);
    a7r3_dsb();
    j->done = 1;
    a7r3_futex_wake((volatile unsigned *)&j->done);
    return NULL;
}

struct mem_rd_ctx {
    const uint8_t *base;
    uint32_t len;
    uint32_t pos;
};

static int mem_rd_cb(void *ctx, uint8_t *buf, uint32_t max_len)
{
    struct mem_rd_ctx *m = (struct mem_rd_ctx *)ctx;
    uint32_t rem;
    if (!m || m->pos >= m->len) return 0;
    rem = m->len - m->pos;
    if (rem > max_len) rem = max_len;
    d_copy_fast(buf, m->base + m->pos, rem);
    m->pos += rem;
    return (int)rem;
}

static uint32_t build_embedded_preview(void)
{
    uint32_t orient, rw, rh, pw, ph, step_x, step_y, hx, hy, max_sx, max_sy;
    uint32_t dx, dy, cs;
    uint8_t *prev_y  = (uint8_t *)g_br_canvas;
    uint8_t *prev_cb = prev_y + (GHOST_W * GHOST_H);
    uint8_t *prev_cr = prev_cb + ((GHOST_W >> 1) * GHOST_H);
    struct mem_wr_ctx mw;
    int q, rc;

    if (!g_shot1_y || !g_shot1_w || !g_shot1_h)
        return 0u;
    orient = d_parse_exif_orient(g_shot1_exif, g_shot1_exif_len);
    if (orient == 6u || orient == 8u) {
        rw = g_shot1_h;
        rh = g_shot1_w;
    } else {
        rw = g_shot1_w;
        rh = g_shot1_h;
    }
    if (rw * GHOST_H >= rh * GHOST_W) {
        pw = GHOST_W;
        ph = d_udiv32(GHOST_W * rh, rw) & ~1u;
        if (ph < 16u) ph = 16u;
        if (ph > GHOST_H) ph = GHOST_H;
    } else {
        ph = GHOST_H;
        pw = d_udiv32(GHOST_H * rw, rh) & ~1u;
        if (pw < 16u) pw = 16u;
        if (pw > GHOST_W) pw = GHOST_W;
    }
    cs = pw >> 1;
    step_x = d_udiv32(rw << 16, pw);
    step_y = d_udiv32(rh << 16, ph);
    hx = step_x >> 2;
    hy = step_y >> 2;
    max_sx = g_shot1_w - 1u;
    max_sy = g_shot1_h - 1u;

    for (dy = 0u; dy < ph; dy++) {
        uint32_t v_fp = dy * step_y + (step_y >> 1);
        uint32_t v0 = (v_fp > hy) ? ((v_fp - hy) >> 16) : 0u;
        uint32_t v1 = (v_fp + hy) >> 16;
        uint8_t *oy = prev_y + dy * pw;
        uint8_t *ocb = prev_cb + dy * cs;
        uint8_t *ocr = prev_cr + dy * cs;
        for (dx = 0u; dx < pw; dx++) {
            uint32_t u_fp = dx * step_x + (step_x >> 1);
            uint32_t u0 = (u_fp > hx) ? ((u_fp - hx) >> 16) : 0u;
            uint32_t u1 = (u_fp + hx) >> 16;
            uint32_t sx0, sx1, sy0, sy1, cx0, cx1;
            const uint8_t *py0, *py1;
            if (orient == 6u) {
                sx0 = v0; sx1 = v1;
                sy0 = (u1 < max_sy) ? (max_sy - u1) : 0u;
                sy1 = (u0 < max_sy) ? (max_sy - u0) : 0u;
            } else if (orient == 8u) {
                sx0 = (v1 < max_sx) ? (max_sx - v1) : 0u;
                sx1 = (v0 < max_sx) ? (max_sx - v0) : 0u;
                sy0 = u0; sy1 = u1;
            } else if (orient == 3u) {
                sx0 = (u1 < max_sx) ? (max_sx - u1) : 0u;
                sx1 = (u0 < max_sx) ? (max_sx - u0) : 0u;
                sy0 = (v1 < max_sy) ? (max_sy - v1) : 0u;
                sy1 = (v0 < max_sy) ? (max_sy - v0) : 0u;
            } else {
                sx0 = u0; sx1 = u1;
                sy0 = v0; sy1 = v1;
            }
            if (sx0 > max_sx) sx0 = max_sx;
            if (sx1 > max_sx) sx1 = max_sx;
            if (sy0 > max_sy) sy0 = max_sy;
            if (sy1 > max_sy) sy1 = max_sy;
            py0 = g_shot1_y + sy0 * g_shot1_w;
            py1 = g_shot1_y + sy1 * g_shot1_w;
            oy[dx] = (uint8_t)(((uint32_t)py0[sx0] + py0[sx1] + py1[sx0] + py1[sx1] + 2u) >> 2);
            if ((dx & 1u) == 0u) {
                const uint8_t *pcb0 = g_shot1_cb + sy0 * g_shot1_cstride;
                const uint8_t *pcb1 = g_shot1_cb + sy1 * g_shot1_cstride;
                const uint8_t *pcr0 = g_shot1_cr + sy0 * g_shot1_cstride;
                const uint8_t *pcr1 = g_shot1_cr + sy1 * g_shot1_cstride;
                cx0 = sx0 >> 1; cx1 = sx1 >> 1;
                ocb[dx >> 1] = (uint8_t)(((uint32_t)pcb0[cx0] + pcb0[cx1] + pcb1[cx0] + pcb1[cx1] + 2u) >> 2);
                ocr[dx >> 1] = (uint8_t)(((uint32_t)pcr0[cx0] + pcr0[cx1] + pcr1[cx0] + pcr1[cx1] + 2u) >> 2);
            }
        }
    }

    for (q = 78; q >= 50; q -= 24) {
        mw.base = g_prev_jpg;
        mw.cap = DEXP_PREV_MAX_BYTES;
        mw.len = 0u;
        rc = swj_encode_422_stream(pw, ph, prev_y, pw, prev_cb, prev_cr, cs,
                                   q, NULL, 0u, mem_wr_cb, &mw);
        if (rc == SWJ_OK && mw.len > 16u && mw.len <= DEXP_PREV_MAX_BYTES)
            return mw.len;
    }
    return 0u;
}

struct enc_prog_ctx {
    struct sd_io_ctx *io;
    uint32_t est_total;
    uint32_t written;
    uint32_t skip_soi;
    int      base_pct;
    int      span_pct;
};

static int enc_prog_wr_cb(void *ctx, const uint8_t *buf, uint32_t len)
{
    struct enc_prog_ctx *p = (struct enc_prog_ctx *)ctx;
    uint32_t orig_len = len;
    int rc;
    if (p->skip_soi > 0u) {
        uint32_t drop = (len < p->skip_soi) ? len : p->skip_soi;
        buf += drop;
        len -= drop;
        p->skip_soi -= drop;
        if (len == 0u)
            return (int)orig_len;
    }
    rc = sd_write_cb(p->io, buf, len);
    if (rc < 0)
        return rc;
    p->written += (uint32_t)rc;
    {
        int sub = dexp_pct_u32(p->written, p->est_total);
        int v = p->base_pct + (int)((uint32_t)(sub * p->span_pct) >> 7); /* approx /128 -> <= base+span */
        if (v > 99) v = 99;
        g_prog_pct = v;
    }
    return (int)orig_len;
}

static int encode_composite_jpeg(struct sd_io_ctx *io, int quality)
{
    uint32_t mcus_x = (g_shot1_w + 15u) >> 4;
    uint32_t mcus_y = (g_shot1_h + 7u) >> 3;
    const uint32_t dri_rows = 64u;
    uint32_t half_blocks = (mcus_y >> 1) >> 6; /* floor((mcus_y/2) / 64) */
    uint32_t mid_my = half_blocks * dri_rows;
    uint32_t dri_mcus = mcus_x * dri_rows;
    uint32_t prev_len;
    struct enc_prog_ctx pc;
    pc.io = io;
    /* Rough size estimate for smooth bar: ~0.25..0.5 byte/px depending on Q */
    pc.est_total = (g_shot1_w * g_shot1_h) >> 2;
    if (quality >= 95) pc.est_total = (g_shot1_w * g_shot1_h) >> 1;
    if (pc.est_total < 65536u) pc.est_total = 65536u;
    pc.written = 0u;
    pc.skip_soi = 0u;
    pc.base_pct = 5;
    pc.span_pct = 90;

    /* Prepend SOI + APP2("DXP1\0\0" + 640x426 preview JPEG) for instant mini-browser loads. */
    prev_len = build_embedded_preview();
    if (prev_len > 0u) {
        uint32_t seg_len = 8u + prev_len;
        if (seg_len <= 65535u) {
            uint8_t hdr[12];
            hdr[0] = 0xffu; hdr[1] = 0xd8u; /* SOI */
            hdr[2] = 0xffu; hdr[3] = 0xe2u; /* APP2 */
            hdr[4] = (uint8_t)((seg_len >> 8) & 0xffu);
            hdr[5] = (uint8_t)(seg_len & 0xffu);
            hdr[6] = 'D'; hdr[7] = 'X'; hdr[8] = 'P'; hdr[9] = '1';
            hdr[10] = 0u; hdr[11] = 0u;
            if (sd_write_cb(io, hdr, 12u) == 12 &&
                sd_write_cb(io, g_prev_jpg, prev_len) == (int)prev_len) {
                pc.skip_soi = 2u;
                a7r3_log_hex("DEXP_PREV_LEN=", (unsigned long)prev_len);
            }
        }
    }

    /* Try dual-core parallel encode when we have >= 2 restart blocks and 0x3c4 fits */
    if (pthread_create && half_blocks >= 1u && mid_my < mcus_y &&
        dri_mcus > 0u && dri_mcus <= 65535u) {
        uint8_t hi_phyc[0x40], resp[0x20];
        struct dmm_alc_unit u_hi;
        d_zmem(&u_hi, sizeof(u_hi));
        if (g_dmm_alloc(g_dmm_obj, &u_hi, DMM_UNIT_ENC_HI, 1u, 0u) == 0 &&
            u_hi.ret_code == 0 && u_hi.unit_handle && u_hi.size >= 4000000u) {
            uint8_t *va_hi;
            d_zmem(resp, sizeof(resp));
        g_dmm_open(g_dmm_obj, resp, u_hi.unit_handle, 0u, 0u);
            d_zmem(hi_phyc, sizeof(hi_phyc));
            g_phyc_ctor(hi_phyc, u_hi.phy_addr, u_hi.size, 0, (uint32_t)DMM_CLIENT_UNIT_ID);
            va_hi = (uint8_t *)g_phyc_get(hi_phyc);
            if (va_hi) {
                unsigned long tid = 0UL;
                int rc0, rc_hdr, ok = 0;
                g_enc_bot.w = g_shot1_w;
                g_enc_bot.h = g_shot1_h;
                g_enc_bot.cs = g_shot1_cstride;
                g_enc_bot.my_start = mid_my;
                g_enc_bot.my_end = mcus_y;
                g_enc_bot.dri_rows = dri_rows;
                g_enc_bot.rst_phase = half_blocks;
                g_enc_bot.quality = quality;
                g_enc_bot.mw.base = va_hi;
                g_enc_bot.mw.cap = u_hi.size;
                g_enc_bot.mw.len = 0u;
                g_enc_bot.rc = SWJ_ERR_IO;
                g_enc_bot.done = 0;

                rc_hdr = swj_enc_write_header(g_shot1_w, g_shot1_h, quality,
                                              (uint16_t)dri_mcus,
                                              g_shot1_exif, g_shot1_exif_len,
                                              enc_prog_wr_cb, &pc);
                if (rc_hdr == SWJ_OK && pthread_create(&tid, NULL, enc_bot_worker, &g_enc_bot) == 0) {
                    a7r3_log_str("DEXP_ENC_2CORE\n");
                    rc0 = swj_enc_encode_rows(&g_enc_slot0, g_shot1_w, g_shot1_h,
                                              0u, mid_my,
                                              g_shot1_y, g_shot1_w,
                                              g_shot1_cb, g_shot1_cr, g_shot1_cstride,
                                              quality, dri_rows, 0u, 0,
                                              enc_prog_wr_cb, &pc);
                    while (!g_enc_bot.done)
                        a7r3_futex_wait((volatile unsigned *)&g_enc_bot.done, 0u, 50u);
                    if (rc0 == SWJ_OK && g_enc_bot.rc == SWJ_OK) {
                        uint32_t off = 0u, total = g_enc_bot.mw.len;
                        ok = 1;
                        g_prog_pct = 70;
                        /* Bounce from cached DMM RAM via .bss buffer into pf2_fwrite */
                        while (off < total) {
                            uint32_t chunk = total - off;
                            if (chunk > (uint32_t)sizeof(g_enc_bounce))
                                chunk = (uint32_t)sizeof(g_enc_bounce);
                            d_copy_fast(g_enc_bounce, va_hi + off, chunk);
                            if (sd_write_cb(io, g_enc_bounce, chunk) != (int)chunk) {
                                ok = 0;
                                break;
                            }
                            off += chunk;
                            g_prog_pct = 70 + (int)((uint32_t)dexp_pct_u32(off, total) * 30u >> 7);
                        }
                    }
                    g_phyc_dtor(hi_phyc);
                    d_zmem(resp, sizeof(resp)); g_dmm_close(g_dmm_obj, resp, u_hi.unit_handle, 0u);
                    d_zmem(resp, sizeof(resp)); g_dmm_free(g_dmm_obj, resp, u_hi.unit_handle, 0u);
                    return ok ? SWJ_OK : SWJ_ERR_IO;
                }
                g_phyc_dtor(hi_phyc);
            }
            d_zmem(resp, sizeof(resp)); g_dmm_close(g_dmm_obj, resp, u_hi.unit_handle, 0u);
            d_zmem(resp, sizeof(resp)); g_dmm_free(g_dmm_obj, resp, u_hi.unit_handle, 0u);
        }
    }

    return swj_encode_422_stream(g_shot1_w, g_shot1_h,
                                 g_shot1_y, g_shot1_w,
                                 g_shot1_cb, g_shot1_cr, g_shot1_cstride,
                                 quality, g_shot1_exif, g_shot1_exif_len,
                                 enc_prog_wr_cb, &pc);
}

/* Streaming SOF0/SOF1 header dimension reader (uses .bss g_enc_bounce, handles large APP1/APP2). */
static int scan_sof_dims(struct sd_io_ctx *io, uint32_t *out_w, uint32_t *out_h)
{
    uint32_t pos = 0u, len = 0u;
    int eof = 0;
    uint32_t seen = 0u;

    /* Helper macro-free local loop via inline refill */
    #define SOF_GET(var) do { \
        if (pos >= len) { \
            int _n; \
            if (eof || seen >= 0x400000u) return -1; \
            _n = sd_read_cb(io, g_enc_bounce, sizeof(g_enc_bounce)); \
            if (_n <= 0) { eof = 1; return -1; } \
            pos = 0u; len = (uint32_t)_n; seen += (uint32_t)_n; \
        } \
        (var) = g_enc_bounce[pos++]; \
    } while (0)

    {
        uint8_t b0, b1;
        SOF_GET(b0); SOF_GET(b1);
        if (b0 != 0xffu || b1 != 0xd8u) return -2;
        for (;;) {
            uint8_t m, l0, l1;
            uint32_t slen, rem;
            do { SOF_GET(m); } while (m != 0xffu);
            do { SOF_GET(m); } while (m == 0xffu);
            if (m == 0xd9u || m == 0xdau) return -3;
            if (m == 0x01u || (m >= 0xd0u && m <= 0xd7u)) continue;
            SOF_GET(l0); SOF_GET(l1);
            slen = ((uint32_t)l0 << 8) | (uint32_t)l1;
            if (slen < 2u) return -4;
            rem = slen - 2u;
            if ((m == 0xc0u || m == 0xc1u) && rem >= 5u) {
                uint8_t p, h0, h1, w0, w1;
                SOF_GET(p); SOF_GET(h0); SOF_GET(h1); SOF_GET(w0); SOF_GET(w1);
                (void)p;
                *out_h = ((uint32_t)h0 << 8) | (uint32_t)h1;
                *out_w = ((uint32_t)w0 << 8) | (uint32_t)w1;
                return 0;
            }
            while (rem > 0u) {
                uint32_t avail = len - pos;
                if (avail == 0u) {
                    int _n;
                    if (eof || seen >= 0x400000u) return -5;
                    _n = sd_read_cb(io, g_enc_bounce, sizeof(g_enc_bounce));
                    if (_n <= 0) { eof = 1; return -5; }
                    pos = 0u; len = (uint32_t)_n; seen += (uint32_t)_n;
                    avail = len;
                }
                if (avail >= rem) { pos += rem; rem = 0u; }
                else { pos += avail; rem -= avail; }
            }
        }
    }
    #undef SOF_GET
}

static void idx_add_and_save(const char *path);

/* Parse APP1 EXIF Orientation + APP2("MPF\0") embedded screennail (typically 1616x1080). */
static int parse_mpf_loc(struct sd_io_ctx *io, uint32_t *out_off, uint32_t *out_len, uint32_t *out_orient)
{
    uint32_t pos = 0u, len = 0u, file_pos = 0u;
    int eof = 0, got_mpf = 0;
    *out_off = 0u;
    *out_len = 0u;
    *out_orient = 1u;

    #define MPF_GET(var) do { \
        if (pos >= len) { \
            int _n; \
            if (eof || file_pos >= 0x40000u) return got_mpf ? 0 : -1; \
            _n = sd_read_cb(io, g_enc_bounce, sizeof(g_enc_bounce)); \
            if (_n <= 0) { eof = 1; return got_mpf ? 0 : -1; } \
            pos = 0u; len = (uint32_t)_n; \
        } \
        (var) = g_enc_bounce[pos++]; \
        file_pos++; \
    } while (0)

    {
        uint8_t b0, b1;
        MPF_GET(b0); MPF_GET(b1);
        if (b0 != 0xffu || b1 != 0xd8u) return -2;
        for (;;) {
            uint8_t m, l0, l1;
            uint32_t slen, rem, seg_file_off;
            do { MPF_GET(m); } while (m != 0xffu);
            do { MPF_GET(m); } while (m == 0xffu);
            if (m == 0xd9u || m == 0xdau) return got_mpf ? 0 : -3;
            if (m == 0x01u || (m >= 0xd0u && m <= 0xd7u)) continue;
            MPF_GET(l0); MPF_GET(l1);
            slen = ((uint32_t)l0 << 8) | (uint32_t)l1;
            if (slen < 2u) return -4;
            rem = slen - 2u;
            seg_file_off = file_pos;
            if ((m == 0xe1u || m == 0xe2u) && rem >= 16u && rem <= 65536u) {
                uint32_t cap = (rem < sizeof(g_prev_jpg)) ? rem : (uint32_t)sizeof(g_prev_jpg);
                uint32_t k;
                for (k = 0u; k < cap; k++)
                    MPF_GET(g_prev_jpg[k]);
                rem -= cap;
                if (m == 0xe1u && cap >= 16u &&
                    g_prev_jpg[0] == 'E' && g_prev_jpg[1] == 'x' &&
                    g_prev_jpg[2] == 'i' && g_prev_jpg[3] == 'f' &&
                    g_prev_jpg[4] == 0u && g_prev_jpg[5] == 0u) {
                    *out_orient = d_parse_exif_orient(g_prev_jpg, cap);
                } else if (m == 0xe2u && cap >= 24u &&
                           g_prev_jpg[0] == 'M' && g_prev_jpg[1] == 'P' &&
                           g_prev_jpg[2] == 'F' && g_prev_jpg[3] == 0u) {
                    const uint8_t *t = g_prev_jpg + 4u;
                    uint32_t tlen = cap - 4u;
                    uint32_t tiff_file_off = seg_file_off + 4u;
                    int be = -1;
                    if (t[0] == 'I' && t[1] == 'I' && t[2] == 0x2au && t[3] == 0u) be = 0;
                    else if (t[0] == 'M' && t[1] == 'M' && t[2] == 0u && t[3] == 0x2au) be = 1;
                    if (be >= 0) {
                        uint32_t ifd0 = d_rd32_be_le(t + 4u, be);
                        if (ifd0 + 2u <= tlen) {
                            uint32_t n0 = d_rd16_be_le(t + ifd0, be);
                            uint32_t ei;
                            if (n0 > 32u) n0 = 32u;
                            for (ei = 0u; ei < n0; ei++) {
                                uint32_t eo = ifd0 + 2u + ei * 12u;
                                uint32_t tag, cnt, voff;
                                if (eo + 12u > tlen) break;
                                tag = d_rd16_be_le(t + eo, be);
                                cnt = d_rd32_be_le(t + eo + 4u, be);
                                voff = d_rd32_be_le(t + eo + 8u, be);
                                if (tag == 0xb002u && cnt >= 32u && voff + cnt <= tlen) {
                                    uint32_t nimg = cnt >> 4;
                                    uint32_t ii, best_sz = 0u, best_off = 0u;
                                    if (nimg > 6u) nimg = 6u;
                                    for (ii = 1u; ii < nimg; ii++) {
                                        const uint8_t *me = t + voff + (ii << 4);
                                        uint32_t isz = d_rd32_be_le(me + 4u, be);
                                        uint32_t iof = d_rd32_be_le(me + 8u, be);
                                        if (isz >= 4096u && isz <= 4000000u && iof > 0u && iof < 0x4000000u) {
                                            if (isz > best_sz) {
                                                best_sz = isz;
                                                best_off = tiff_file_off + iof;
                                            }
                                        }
                                    }
                                    if (best_sz > 0u) {
                                        *out_off = best_off;
                                        *out_len = best_sz;
                                        got_mpf = 1;
                                    }
                                }
                            }
                        }
                    }
                }
            }
            while (rem > 0u) {
                uint32_t avail = len - pos;
                if (avail == 0u) {
                    int _n;
                    if (eof || file_pos >= 0x40000u) return got_mpf ? 0 : -5;
                    _n = sd_read_cb(io, g_enc_bounce, sizeof(g_enc_bounce));
                    if (_n <= 0) { eof = 1; return got_mpf ? 0 : -5; }
                    pos = 0u; len = (uint32_t)_n;
                    avail = len;
                }
                if (avail >= rem) { pos += rem; file_pos += rem; rem = 0u; }
                else { pos += avail; file_pos += avail; rem -= avail; }
            }
        }
    }
    #undef MPF_GET
}

static int on_mpf_row(void *ctx, uint32_t y_top, uint32_t rows, uint32_t width,
                      const uint8_t *y_row, const uint8_t *cb_row, const uint8_t *cr_row)
{
    uint32_t cw = (width + 1u) >> 1;
    uint32_t dy, dx;
    uint8_t alpha = g_ghost_alpha[g_ghost_idx];
    uint32_t max_sx = g_mpf_dec_w - 1u;
    uint32_t max_sy = g_mpf_dec_h - 1u;
    (void)ctx;
    if (g_cancel_req || !g_mpf_disp_w || !g_mpf_disp_h || alpha == 0u)
        return g_cancel_req ? -1 : 0;

    if (g_mpf_orient == 1u || g_mpf_orient == 3u) {
        /* Fast row-direct path for normal landscape (1) and 180-deg (3) MPF previews */
        for (dy = 0u; dy < g_mpf_disp_h; dy++) {
            uint32_t vy = (g_mpf_orient == 3u) ? (g_mpf_disp_h - 1u - dy) : dy;
            uint32_t sy = d_udiv32(vy * g_mpf_dec_h, g_mpf_disp_h);
            if (sy < y_top || sy >= y_top + rows) continue;
            {
                uint32_t rr = sy - y_top;
                const uint8_t *py  = y_row  + rr * width;
                const uint8_t *pcb = cb_row + rr * cw;
                const uint8_t *pcr = cr_row + rr * cw;
                uint16_t *dst = g_ghost_px + (g_mpf_off_y + dy) * GHOST_W + g_mpf_off_x;
                for (dx = 0u; dx < g_mpf_disp_w; dx++) {
                    uint32_t ux = (g_mpf_orient == 3u) ? (g_mpf_disp_w - 1u - dx) : dx;
                    uint32_t sx = d_udiv32(ux * g_mpf_dec_w, g_mpf_disp_w);
                    if (sx > max_sx) sx = max_sx;
                    {
                        uint32_t cx = sx >> 1;
                        int32_t y  = (int32_t)py[sx];
                        int32_t cb = (int32_t)pcb[cx] - 128;
                        int32_t cr = (int32_t)pcr[cx] - 128;
                        int32_t r = y + ((359 * cr + 128) >> 8);
                        int32_t g = y - ((88 * cb + 183 * cr + 128) >> 8);
                        int32_t b = y + ((454 * cb + 128) >> 8);
                        if (r < 0) r = 0; else if (r > 255) r = 255;
                        if (g < 0) g = 0; else if (g > 255) g = 255;
                        if (b < 0) b = 0; else if (b > 255) b = 255;
                        dst[dx] = (uint16_t)(((uint32_t)(r >> 4) << 12) |
                                             ((uint32_t)(g >> 4) << 8)  |
                                             ((uint32_t)(b >> 4) << 4)  |
                                             (uint32_t)alpha);
                    }
                }
            }
        }
    } else {
        /* Portrait 90/270 deg: display (dx, dy) maps across source columns as strip arrives */
        for (dy = 0u; dy < g_mpf_disp_h; dy++) {
            uint16_t *dst = g_ghost_px + (g_mpf_off_y + dy) * GHOST_W + g_mpf_off_x;
            for (dx = 0u; dx < g_mpf_disp_w; dx++) {
                uint32_t sx, sy;
                if (g_mpf_orient == 6u) {
                    sx = d_udiv32(dy * g_mpf_dec_w, g_mpf_disp_h);
                    sy = max_sy - d_udiv32(dx * g_mpf_dec_h, g_mpf_disp_w);
                } else {
                    sx = max_sx - d_udiv32(dy * g_mpf_dec_w, g_mpf_disp_h);
                    sy = d_udiv32(dx * g_mpf_dec_h, g_mpf_disp_w);
                }
                if (sy < y_top || sy >= y_top + rows) continue;
                if (sx > max_sx) sx = max_sx;
                {
                    uint32_t rr = sy - y_top;
                    uint32_t cx = sx >> 1;
                    int32_t y  = (int32_t)y_row[rr * width + sx];
                    int32_t cb = (int32_t)cb_row[rr * cw + cx] - 128;
                    int32_t cr = (int32_t)cr_row[rr * cw + cx] - 128;
                    int32_t r = y + ((359 * cr + 128) >> 8);
                    int32_t g = y - ((88 * cb + 183 * cr + 128) >> 8);
                    int32_t b = y + ((454 * cb + 128) >> 8);
                    if (r < 0) r = 0; else if (r > 255) r = 255;
                    if (g < 0) g = 0; else if (g > 255) g = 255;
                    if (b < 0) b = 0; else if (b > 255) b = 255;
                    dst[dx] = (uint16_t)(((uint32_t)(r >> 4) << 12) |
                                         ((uint32_t)(g >> 4) << 8)  |
                                         ((uint32_t)(b >> 4) << 4)  |
                                         (uint32_t)alpha);
                }
            }
        }
    }
    return 0;
}

static int build_ghost_from_mpf(const struct dexp_file_ref *ref)
{
    struct sd_io_ctx io;
    struct swj_dec_info info;
    uint32_t mpf_off = 0u, mpf_len = 0u, orient = 1u, pw = 0u, ph = 0u, rw, rh, i;
    int rc;
    unsigned t0 = a7r3_now_ms();

    if (!ref || !ref->path[0] || g_ghost_idx == A7R3_DEXP_GHOST_OFF)
        return -1;

    if (sd_io_open_read(&io, ref->path, ref->dch) != 0)
        return -3;
    rc = parse_mpf_loc(&io, &mpf_off, &mpf_len, &orient);
    if (rc != 0 || mpf_off == 0u || mpf_len < 4096u) {
        sd_io_close(&io);
        a7r3_log_hex("DEXP_MPF_MISS=", (unsigned long)(uint32_t)rc);
        return -4;
    }
    if (sd_seek_set(&io, mpf_off) != 0) {
        sd_io_close(&io);
        a7r3_log_str("DEXP_MPF_SEEK_ERR\n");
        return -5;
    }
    if (scan_sof_dims(&io, &pw, &ph) != 0 || !pw || !ph) {
        sd_io_close(&io);
        a7r3_log_str("DEXP_MPF_SOF_ERR\n");
        return -6;
    }
    if (sd_seek_set(&io, mpf_off) != 0) {
        sd_io_close(&io);
        return -7;
    }

    for (i = 0u; i < GHOST_W * GHOST_H; i += 2u)
        *(uint32_t *)(g_ghost_px + i) = 0u;

    g_mpf_dec_w = pw;
    g_mpf_dec_h = ph;
    g_mpf_orient = orient;
    if (orient == 6u || orient == 8u) { rw = ph; rh = pw; }
    else { rw = pw; rh = ph; }
    if (rw * GHOST_H >= rh * GHOST_W) {
        g_mpf_disp_w = GHOST_W;
        g_mpf_disp_h = d_udiv32(GHOST_W * rh, rw);
        if (g_mpf_disp_h < 1u) g_mpf_disp_h = 1u;
        if (g_mpf_disp_h > GHOST_H) g_mpf_disp_h = GHOST_H;
        g_mpf_off_x = 0u;
        g_mpf_off_y = (GHOST_H - g_mpf_disp_h) >> 1;
    } else {
        g_mpf_disp_h = GHOST_H;
        g_mpf_disp_w = d_udiv32(GHOST_H * rw, rh);
        if (g_mpf_disp_w < 1u) g_mpf_disp_w = 1u;
        if (g_mpf_disp_w > GHOST_W) g_mpf_disp_w = GHOST_W;
        g_mpf_off_x = (GHOST_W - g_mpf_disp_w) >> 1;
        g_mpf_off_y = 0u;
    }

    g_mpf_rem = mpf_len;
    d_zmem(&info, sizeof(info));
    rc = swj_decode_stream(mpf_read_cb, &io, on_mpf_row, NULL, NULL, 0u, &info);
    sd_io_close(&io);
    if (rc != SWJ_OK) {
        a7r3_log_hex("DEXP_MPF_DEC_ERR=", (unsigned long)(uint32_t)rc);
        return -8;
    }
    a7r3_log_hex("DEXP_MPF_OFF=", (unsigned long)mpf_off);
    a7r3_log_hex("DEXP_MPF_LEN=", (unsigned long)mpf_len);
    a7r3_log_hex("DEXP_MPF_WH=", (pw << 16) | (ph & 0xffffu));
    a7r3_log_hex("DEXP_MPF_MS=", (unsigned long)(a7r3_now_ms() - t0));
    g_ghost_dirty = 1;
    g_ghost_logged = 0;
    g_ghost_ready = 1;
    return 0;
}

static int decode_shot1_full(const struct dexp_file_ref *s1)
{
    struct sd_io_ctx io;
    struct swj_dec_info info;
    uint32_t pw = 0u, ph = 0u;
    int rc;

    if (dexp_alloc_buf() != 0) {
        a7r3_fb_toast_show("DEXP RAM ERR", 2500u);
        return -1;
    }
    if (sd_io_open_read(&io, s1->path, s1->dch) != 0) {
        dexp_free_buf();
        a7r3_log_str("DEXP_OPEN1_ERR\n");
        return -2;
    }
    g_shot1_w = 0u;
    g_shot1_h = 0u;
    g_shot1_exif_len = 0u;
    rc = scan_sof_dims(&io, &pw, &ph);
    sd_io_close(&io);
    a7r3_log_hex("DEXP_SOF_RC=", (unsigned long)(uint32_t)rc);
    a7r3_log_hex("DEXP_SOF_WH=", (pw << 16) | (ph & 0xffffu));
    if (rc != 0 || !pw || !ph || pw > SWJ_MAX_WIDTH || ph > SWJ_MAX_HEIGHT) {
        dexp_free_buf();
        return -3;
    }
    {
        uint32_t cs = (pw + 1u) >> 1;
        uint32_t y_bytes = pw * ph;
        uint32_t c_bytes = cs * ph;
        if (y_bytes + c_bytes * 2u > g_unit.size) {
            dexp_free_buf();
            return -4;
        }
        g_shot1_w = pw;
        g_shot1_h = ph;
        g_shot1_cstride = cs;
        g_shot1_y  = g_va_yuv;
        g_shot1_cb = g_va_yuv + y_bytes;
        g_shot1_cr = g_shot1_cb + c_bytes;
    }

    if (sd_io_open_read(&io, s1->path, s1->dch) != 0) {
        dexp_free_buf();
        return -5;
    }
    d_zmem(&info, sizeof(info));
    {
        unsigned t0;
        g_read_ms_acc = 0u;
        t0 = a7r3_now_ms();
        rc = swj_decode_stream(sd_read_cb, &io, on_shot1_row, NULL,
                               g_shot1_exif, sizeof(g_shot1_exif), &info);
        a7r3_log_hex("DEXP_DEC1_MS=", (unsigned long)(a7r3_now_ms() - t0));
        a7r3_log_hex("DEXP_RD1_MS=", (unsigned long)g_read_ms_acc);
        a7r3_log_hex("DEXP_DRI=", (unsigned long)info.dri);
    }
    sd_io_close(&io);
    if (rc != SWJ_OK) {
        a7r3_log_hex("DEXP_DEC1_ERR=", (unsigned long)(uint32_t)rc);
        dexp_free_buf();
        return -6;
    }
    g_shot1_exif_len = info.exif_len;
    d_scopy(g_ref_name, s1->name, sizeof(g_ref_name));
    d_scopy(g_shot1_dir, s1->dir, sizeof(g_shot1_dir));
    g_shot1_dch = s1->dch;
    g_shot1_is_tntfs = s1->is_tntfs;
    d_scopy(g_cached_s1_path, s1->path, sizeof(g_cached_s1_path));
    return 0;
}

static void process_pair(const struct dexp_pair_job *pair)
{
    struct sd_io_ctx io;
    struct swj_dec_info info;
    int rc;
    int saved_blend = g_blend_mode;

    a7r3_log_str("DEXP_PAIR_START\n");
    g_state = A7R3_DEXP_ST_BUSY;
    g_prog_pct = 0;

    if (!g_has_buf || !d_str_eq_ci(g_cached_s1_path, pair->s1.path)) {
        g_prog_phase = DEXP_PROG_DEC1;
        a7r3_fb_toast_show("DEXP DECODING 1...", 1500u);
        if (decode_shot1_full(&pair->s1) != 0) {
            a7r3_fb_toast_show("DEXP DEC1 ERR", 2500u);
            g_cached_s1_path[0] = '\0';
            return;
        }
    } else {
        a7r3_log_str("DEXP_SHOT1_CACHED\n");
    }

    /* Shot 2: stream-decode directly into cached Shot 1 via in-place SWAR blend */
    g_prog_phase = DEXP_PROG_BLND;
    g_prog_pct = 0;
    g_cached_s1_path[0] = '\0'; /* Shot 1 buffer is about to be mutated in-place */
    g_blend_mode = pair->blend_mode;
    a7r3_fb_toast_show("DEXP BLENDING...", 1500u);

    if (sd_io_open_read(&io, pair->s2.path, pair->s2.dch) != 0) {
        g_blend_mode = saved_blend;
        a7r3_fb_toast_show("DEXP OPEN2 ERR", 2500u);
        dexp_free_buf();
        return;
    }
    d_zmem(&info, sizeof(info));
    {
        unsigned t0;
        g_read_ms_acc = 0u;
        t0 = a7r3_now_ms();
        rc = swj_decode_stream(sd_read_cb, &io, on_shot2_row, NULL, NULL, 0u, &info);
        a7r3_log_hex("DEXP_DEC2_MS=", (unsigned long)(a7r3_now_ms() - t0));
        a7r3_log_hex("DEXP_RD2_MS=", (unsigned long)g_read_ms_acc);
    }
    sd_io_close(&io);
    g_blend_mode = saved_blend;
    if (rc != SWJ_OK) {
        a7r3_log_hex("DEXP_DEC2_ERR=", (unsigned long)(uint32_t)rc);
        a7r3_fb_toast_show("DEXP DIM/DEC2 ERR", 2500u);
        dexp_free_buf();
        return;
    }

    /* Encode composite JPEG with embedded APP2("DXP1\0\0") preview & collision-safe name */
    {
        char out_name[16], out_path[96];
        unsigned p = 0u;
        /* Always save composites as unique DXP_XXXX.JPG so they can NEVER collide with or
         * overwrite Sony's _DSCxxxx.JPG when the user shoots during background blending,
         * and find_latest_jpg() automatically skips them. */
        {
            unsigned tries;
            if (g_out_seq < 1u || g_out_seq > 9999u) g_out_seq = 1u;
            for (tries = 0u; tries < 9999u; tries++) {
                uint32_t cand = g_out_seq++;
                if (g_out_seq > 9999u) g_out_seq = 1u;
                d_fmt_dxp_name(out_name, cand);
                p = 0u;
                d_scopy(out_path, pair->s1.dir, sizeof(out_path) - 2u);
                while (out_path[p]) p++;
                out_path[p++] = '\\';
                d_scopy(out_path + p, out_name, sizeof(out_path) - p);
                if (sd_io_open_read(&io, out_path, pair->s1.dch) != 0)
                    break;
                sd_io_close(&io);
            }
        }

        if (g_cap_status) {
            unsigned tw = a7r3_now_ms();
            while (g_cap_status() != 0 && (unsigned)(a7r3_now_ms() - tw) < 4000u)
                a7r3_nanosleep_ms(40u);
        }

        g_prog_phase = DEXP_PROG_SAVE;
        g_prog_pct = 0;
        if (sd_io_open_write(&io, out_path, pair->s1.dch) != 0) {
            g_prog_phase = DEXP_PROG_IDLE;
            a7r3_fb_toast_show("DEXP SAVE OPEN ERR", 2500u);
        } else {
            {
                unsigned te = a7r3_now_ms();
                rc = encode_composite_jpeg(&io, pair->quality);
                a7r3_log_hex("DEXP_ENC_MS=", (unsigned long)(a7r3_now_ms() - te));
            }
            sd_io_close(&io);
            if (rc == SWJ_OK) {
                d_scopy(g_last_saved_name, out_name, sizeof(g_last_saved_name));
                if (g_session_name_cnt < DEXP_SESSION_MAX_NAMES)
                    d_scopy(g_session_names[g_session_name_cnt++], out_name, 16u);
                idx_add_and_save(out_path);
                g_prog_phase = DEXP_PROG_DONE;
                g_prog_pct = 100;
                g_done_until_ms = a7r3_now_ms() + 2600u;
                a7r3_log_str("DEXP_SAVED="); a7r3_log_str(out_path); a7r3_log_str("\n");
                a7r3_fb_toast_show(out_name, 2500u);
            } else {
                g_prog_phase = DEXP_PROG_IDLE;
                a7r3_log_hex("DEXP_ENC_ERR=", (unsigned long)(uint32_t)rc);
                a7r3_fb_toast_show("DEXP ENC ERR", 2500u);
            }
        }
    }
    dexp_free_buf();
}

static void *dexp_worker(void *arg)
{
    (void)arg;
    for (;;) {
        if (g_ghost_req) {
            struct dexp_file_ref gref = g_ghost_req_job;
            g_ghost_req = 0;
            a7r3_dsb();
            a7r3_log_str("DEXP_GHOST_START\n");
            if (build_ghost_from_mpf(&gref) == 0) {
                a7r3_log_str("DEXP_GHOST_MPF_OK\n");
                a7r3_fb_toast_show("GHOST READY - SHOOT 2", 1500u);
            } else {
                /* Fallback: decode Shot 1 full now and build ghost from YCbCr buffer */
                g_prog_phase = DEXP_PROG_DEC1;
                g_prog_pct = 0;
                if (decode_shot1_full(&gref) == 0) {
                    build_ghost_preview();
                    g_ghost_logged = 0;
                    g_ghost_ready = 1;
                    g_prog_phase = DEXP_PROG_IDLE;
                    a7r3_log_str("DEXP_GHOST_FULL_OK\n");
                    a7r3_fb_toast_show("SHOT 1 OK - SHOOT 2", 1500u);
                } else {
                    g_prog_phase = DEXP_PROG_IDLE;
                    a7r3_fb_toast_show("DEXP GHOST ERR", 2000u);
                }
            }
            continue;
        }

        {
            struct dexp_pair_job pair;
            if (pq_pop(&pair)) {
                process_pair(&pair);
                if (pq_count() == 0u && g_frame_state == 0)
                    g_state = g_enabled ? A7R3_DEXP_ST_WAIT_SHOT1 : A7R3_DEXP_ST_OFF;
                else if (g_frame_state == 1)
                    g_state = A7R3_DEXP_ST_WAIT_SHOT2;
                continue;
            }
        }

        /* Idle background pre-decode of current Shot 1 while user composes Shot 2 */
        if (g_frame_state == 1 && g_pending_s1.path[0] && !g_cancel_req &&
            (!g_has_buf || !d_str_eq_ci(g_cached_s1_path, g_pending_s1.path))) {
            struct dexp_file_ref s1 = g_pending_s1;
            a7r3_log_str("DEXP_PREDEC1_START\n");
            g_prog_phase = DEXP_PROG_DEC1;
            g_prog_pct = 0;
            if (decode_shot1_full(&s1) == 0) {
                if (!g_ghost_ready) {
                    build_ghost_preview();
                    g_ghost_logged = 0;
                    g_ghost_ready = 1;
                }
                a7r3_log_str("DEXP_PREDEC1_OK\n");
            }
            g_prog_phase = DEXP_PROG_IDLE;
            g_prog_pct = 0;
            continue;
        }

        if (pq_count() == 0u && g_frame_state == 0 && g_has_buf) {
            dexp_free_buf();
            g_cached_s1_path[0] = '\0';
        }
        g_state = g_enabled ? (g_frame_state ? A7R3_DEXP_ST_WAIT_SHOT2 : A7R3_DEXP_ST_WAIT_SHOT1)
                            : A7R3_DEXP_ST_OFF;
        if (!g_ghost_req && g_pq_head == g_pq_tail) {
            g_worker_busy = 0;
            a7r3_dsb();
            break;
        }
    }
    return NULL;
}

static void dexp_wake_worker(void)
{
    unsigned long tid = 0UL;
    if (g_worker_busy || !pthread_create)
        return;
    g_worker_busy = 1;
    a7r3_dsb();
    if (pthread_create(&tid, NULL, dexp_worker, NULL) != 0)
        g_worker_busy = 0;
}

/* =========================================================================
 * Built-in mini file browser (persistent A7R3EXT\DEXP_IDX.TXT + DXP1 auto-detect)
 * ========================================================================= */
#define DEXP_IDX_DIR     "A7R3EXT"
#define DEXP_IDX_REL     "A7R3EXT\\DEXP_IDX.TXT"
#define DEXP_IDX_MAX     64u
#define DEXP_IDX_BUF_CAP 4096u

static char     g_idx_paths[DEXP_IDX_MAX][96];
static unsigned g_idx_count;
static uint8_t  g_idx_buf[DEXP_IDX_BUF_CAP];
static struct dexp_br_entry g_recent_jpg[16];
static unsigned g_recent_cnt;

static int idx_contains(const char *path)
{
    unsigned i;
    for (i = 0u; i < g_idx_count; i++) {
        if (d_str_eq_ci(g_idx_paths[i], path))
            return 1;
    }
    return 0;
}

static void idx_push_mem(const char *path)
{
    unsigned i;
    if (!path || !path[0] || idx_contains(path))
        return;
    if (g_idx_count >= DEXP_IDX_MAX) {
        for (i = 1u; i < DEXP_IDX_MAX; i++)
            d_scopy(g_idx_paths[i - 1u], g_idx_paths[i], sizeof(g_idx_paths[0]));
        g_idx_count = DEXP_IDX_MAX - 1u;
    }
    d_scopy(g_idx_paths[g_idx_count++], path, sizeof(g_idx_paths[0]));
}

static void idx_load(void)
{
    int n = a7r3_sd_file_read(DEXP_IDX_REL, g_idx_buf, DEXP_IDX_BUF_CAP - 1u);
    int i = 0;
    g_idx_count = 0u;
    if (n <= 0)
        return;
    g_idx_buf[n] = '\0';
    while (i < n) {
        char line[96];
        unsigned k = 0u;
        while (i < n && (g_idx_buf[i] == '\r' || g_idx_buf[i] == '\n' || g_idx_buf[i] == ' '))
            i++;
        while (i < n && g_idx_buf[i] != '\r' && g_idx_buf[i] != '\n') {
            if (k + 1u < sizeof(line))
                line[k++] = (char)g_idx_buf[i];
            i++;
        }
        line[k] = '\0';
        if (k >= 5u)
            idx_push_mem(line);
    }
    a7r3_log_hex("DEXP_IDX_CNT=", (unsigned long)g_idx_count);
}

static void idx_save(void)
{
    unsigned i, pos = 0u;
    int wr;
    for (i = 0u; i < g_idx_count; i++) {
        const char *s = g_idx_paths[i];
        unsigned k = 0u;
        while (s[k] && pos + 2u < DEXP_IDX_BUF_CAP)
            g_idx_buf[pos++] = (uint8_t)s[k++];
        if (pos + 1u < DEXP_IDX_BUF_CAP)
            g_idx_buf[pos++] = (uint8_t)'\n';
    }
    wr = a7r3_sd_file_write(DEXP_IDX_DIR, DEXP_IDX_REL, g_idx_buf, pos);
    a7r3_log_hex("DEXP_IDX_WR=", (unsigned long)(uint32_t)wr);
}

static void idx_add_and_save(const char *path)
{
    if (!path || !path[0])
        return;
    if (g_idx_count == 0u)
        idx_load();
    if (!idx_contains(path)) {
        idx_push_mem(path);
        idx_save();
    }
}

static int br_list_contains(const char *path)
{
    unsigned i;
    for (i = 0u; i < g_br_count; i++) {
        if (d_str_eq_ci(g_br_list[i].path, path))
            return 1;
    }
    return 0;
}

static int br_entry_matches(const char *full_path, const char *fname)
{
    unsigned i;
    if (!d_ends_jpg(fname)) return 0;
    if (d_starts_dxp(fname)) return 1;
    for (i = 0u; i < g_session_name_cnt; i++) {
        if (d_str_eq_ci(fname, g_session_names[i]))
            return 1;
    }
    for (i = 0u; i < g_idx_count; i++) {
        if (d_str_eq_ci(g_idx_paths[i], full_path) || d_str_eq_ci(g_idx_paths[i], fname))
            return 1;
    }
    return 0;
}

static void recent_jpg_offer(const char *path, const char *name, char dch, uint8_t is_tntfs)
{
    unsigned i, pos;
    if (g_recent_cnt < 16u) {
        pos = g_recent_cnt++;
    } else {
        /* Find oldest (lexicographically smallest) entry and replace if newer */
        unsigned min_i = 0u;
        for (i = 1u; i < 16u; i++) {
            if (d_str_cmp_ci(g_recent_jpg[i].path, g_recent_jpg[min_i].path) < 0)
                min_i = i;
        }
        if (d_str_cmp_ci(path, g_recent_jpg[min_i].path) <= 0)
            return;
        pos = min_i;
    }
    d_scopy(g_recent_jpg[pos].path, path, sizeof(g_recent_jpg[0].path));
    d_scopy(g_recent_jpg[pos].name, name, sizeof(g_recent_jpg[0].name));
    g_recent_jpg[pos].dch = dch;
    g_recent_jpg[pos].is_tntfs = is_tntfs;
}

static int file_has_dxp1_header(const struct dexp_br_entry *e)
{
    struct sd_io_ctx io;
    uint8_t hdr[16];
    int n;
    if (sd_io_open_read(&io, e->path, e->dch) != 0)
        return 0;
    n = sd_read_cb(&io, hdr, 12u);
    sd_io_close(&io);
    if (n < 12)
        return 0;
    return (hdr[0] == 0xffu && hdr[1] == 0xd8u &&
            hdr[2] == 0xffu && hdr[3] == 0xe2u &&
            hdr[6] == 'D' && hdr[7] == 'X' &&
            hdr[8] == 'P' && hdr[9] == '1' &&
            hdr[10] == 0u && hdr[11] == 0u);
}

static void br_scan_files(void)
{
    unsigned drives;
    int di, idx_dirty = 0;
    g_br_count = 0u;
    g_recent_cnt = 0u;
    idx_load();
    if (!g_fsys_mount_drives || !g_fsys_get_drv || !g_fsys_get_mutex || !g_fsys_unlock_dev)
        return;
    drives = g_fsys_mount_drives();
    if (!drives) drives = 0x7u;

    for (di = 1; di < 26 && g_br_count < DEXP_BR_MAX_FILES; di++) {
        char dch = (char)('A' + di);
        char root[8];
        void *drv = NULL;
        int mtx;
        const uint32_t *st;
        const char *dev_name;
        uint8_t fs_type;

        if (!(drives & (1u << (unsigned)di))) continue;
        root[0] = dch; root[1] = ':'; root[2] = '\\'; root[3] = '\0';
        if (g_fsys_get_drv(root, &drv) != 0 || !drv || !a7r3_pm_readable(drv, 0x980u))
            continue;
        mtx = g_fsys_get_mutex((const uint8_t *)drv + 0x954);
        st = *(const uint32_t *const *)((const uint8_t *)drv + 0x135c);
        dev_name = (const char *)drv + 0x954;
        if (!st || !a7r3_pm_readable(st, 4u) || ((*st) & 0x140u) != 0u ||
            !a7r3_pm_readable(dev_name, 8u) || !a7r3_bytes_eq(dev_name, "/dev/mmc", 8u)) {
            g_fsys_unlock_dev(mtx);
            continue;
        }
        fs_type = *((const uint8_t *)drv + 0x920);
        if (fs_type != 0x10u) {
            char pf = *((const char *)drv + 0x0a);
            char pat[48];
            char top1[32], top2[32];
            unsigned si;
            int rc;
            top1[0] = '\0'; top2[0] = '\0';
            if (pf < 'A' || pf > 'Z') pf = dch;
            pat[0] = pf; pat[1] = ':'; pat[2] = '\\';
            pat[3] = 'D'; pat[4] = 'C'; pat[5] = 'I'; pat[6] = 'M';
            pat[7] = '\\'; pat[8] = '*'; pat[9] = '\0';
            if (a7r3_pm_writable((uint8_t *)drv + 0x254, 1u))
                ((uint8_t *)drv)[0x254] = 0u;
            d_zmem(g_find1, sizeof(g_find1));
            rc = g_prfile_fsfirst(drv, pat, 0x80u, g_find1);
            if (rc != 0 && (pf == 'A' || pf == 'C' || pf == 'E')) {
                char pf_alt = (char)(pf + 1);
                pat[0] = pf_alt;
                if (a7r3_pm_writable((uint8_t *)drv + 0x254, 1u))
                    ((uint8_t *)drv)[0x254] = 0u;
                d_zmem(g_find1, sizeof(g_find1));
                rc = g_prfile_fsfirst(drv, pat, 0x80u, g_find1);
                if (rc == 0) pf = pf_alt;
            }
            while (rc == 0) {
                const char *dname = *(const char *const *)g_find1;
                uint8_t attr = g_find1[0x26];
                if (dname && a7r3_pm_readable(dname, 1u) && (attr & 0x10u) && dname[0] != '.') {
                    if (!top1[0] || d_str_cmp_ci(dname, top1) > 0) {
                        d_scopy(top2, top1, sizeof(top2));
                        d_scopy(top1, dname, sizeof(top1));
                    } else if (!top2[0] || d_str_cmp_ci(dname, top2) > 0) {
                        d_scopy(top2, dname, sizeof(top2));
                    }
                }
                rc = g_prfile_fsnext(drv, g_find1);
            }
            for (si = 0u; si < 2u; si++) {
                const char *sd = (si == 0u) ? top1 : top2;
                char dirbuf[80], fpat[96];
                unsigned k = 0u;
                int rc2;
                if (!sd[0]) continue;
                dirbuf[k++] = pf; dirbuf[k++] = ':'; dirbuf[k++] = '\\';
                dirbuf[k++] = 'D'; dirbuf[k++] = 'C'; dirbuf[k++] = 'I'; dirbuf[k++] = 'M'; dirbuf[k++] = '\\';
                d_scopy(dirbuf + k, sd, sizeof(dirbuf) - k);
                d_scopy(fpat, dirbuf, sizeof(fpat) - 3u);
                k = 0u; while (fpat[k]) k++;
                fpat[k++] = '\\'; fpat[k++] = '*'; fpat[k] = '\0';
                if (a7r3_pm_writable((uint8_t *)drv + 0x254, 1u))
                    ((uint8_t *)drv)[0x254] = 0u;
                d_zmem(g_find2, sizeof(g_find2));
                rc2 = g_prfile_fsfirst(drv, fpat, 0x80u, g_find2);
                while (rc2 == 0 && g_br_count < DEXP_BR_MAX_FILES) {
                    const char *fname = *(const char *const *)g_find2;
                    uint8_t fattr = g_find2[0x26];
                    if (fname && a7r3_pm_readable(fname, 1u) && !(fattr & 0x10u) &&
                        fname[0] != '.' && d_ends_jpg(fname)) {
                        char fullp[96];
                        unsigned p = 0u;
                        d_scopy(fullp, dirbuf, sizeof(fullp) - 2u);
                        while (fullp[p]) p++;
                        fullp[p++] = '\\';
                        d_scopy(fullp + p, fname, sizeof(fullp) - p);
                        if (br_entry_matches(fullp, fname)) {
                            if (!br_list_contains(fullp)) {
                                struct dexp_br_entry *e = &g_br_list[g_br_count++];
                                d_scopy(e->path, fullp, sizeof(e->path));
                                d_scopy(e->name, fname, sizeof(e->name));
                                e->dch = dch;
                                e->is_tntfs = 0u;
                            }
                        } else {
                            recent_jpg_offer(fullp, fname, dch, 0u);
                        }
                    }
                    rc2 = g_prfile_fsnext(drv, g_find2);
                }
            }
        } else if (g_tntfs_opendir && g_tntfs_readdir && g_tntfs_closedir) {
            /* A7R3A: TNTFS cards use drive letters directly and the
             * libInfraMediaCommon directory API.  Ported from V2.10's
             * find_latest_jpg TNTFS branch so the browser also sees
             * composites saved on exFAT/TNTFS cards. */
            char dpath[48], top1[32], top2[32];
            void *dir;
            unsigned si;
            top1[0] = '\0'; top2[0] = '\0';
            dpath[0] = dch; dpath[1] = ':'; dpath[2] = '\\';
            dpath[3] = 'D'; dpath[4] = 'C'; dpath[5] = 'I'; dpath[6] = 'M'; dpath[7] = '\0';
            dir = g_tntfs_opendir(dpath);
            if (dir) {
                for (;;) {
                    const uint8_t *ent = (const uint8_t *)g_tntfs_readdir(dir);
                    const char *dname;
                    if (!ent || !a7r3_pm_readable(ent, 0x14u)) break;
                    dname = (const char *)(ent + 0x13);
                    if (ent[0x12] != 4u || dname[0] == '.' || !dname[0]) continue;
                    if (!top1[0] || d_str_cmp_ci(dname, top1) > 0) {
                        d_scopy(top2, top1, sizeof(top2));
                        d_scopy(top1, dname, sizeof(top1));
                    } else if (!top2[0] || d_str_cmp_ci(dname, top2) > 0) {
                        d_scopy(top2, dname, sizeof(top2));
                    }
                }
                g_tntfs_closedir(dir);
            }
            for (si = 0u; si < 2u && g_br_count < DEXP_BR_MAX_FILES; si++) {
                const char *sd = (si == 0u) ? top1 : top2;
                char sub[80];
                void *sdir;
                unsigned k = 0u;
                if (!sd[0]) continue;
                d_scopy(sub, dpath, sizeof(sub) - 2u);
                while (sub[k]) k++;
                sub[k++] = '\\';
                d_scopy(sub + k, sd, sizeof(sub) - k);
                sdir = g_tntfs_opendir(sub);
                if (!sdir) continue;
                for (;;) {
                    const uint8_t *fe = (const uint8_t *)g_tntfs_readdir(sdir);
                    const char *fname;
                    if (!fe || !a7r3_pm_readable(fe, 0x14u)) break;
                    fname = (const char *)(fe + 0x13);
                    if (fe[0x12] == 4u || fname[0] == '.' || !fname[0] ||
                        !d_ends_jpg(fname))
                        continue;
                    {
                        char fullp[96];
                        unsigned p = 0u;
                        d_scopy(fullp, sub, sizeof(fullp) - 2u);
                        while (fullp[p]) p++;
                        fullp[p++] = '\\';
                        d_scopy(fullp + p, fname, sizeof(fullp) - p);
                        if (br_entry_matches(fullp, fname)) {
                            if (!br_list_contains(fullp) &&
                                g_br_count < DEXP_BR_MAX_FILES) {
                                struct dexp_br_entry *e = &g_br_list[g_br_count++];
                                d_scopy(e->path, fullp, sizeof(e->path));
                                d_scopy(e->name, fname, sizeof(e->name));
                                e->dch = dch;
                                e->is_tntfs = 1u;
                            }
                        } else {
                            recent_jpg_offer(fullp, fname, dch, 1u);
                        }
                    }
                }
                g_tntfs_closedir(sdir);
            }
        }
        g_fsys_unlock_dev(mtx);
    }

    /* Auto-recover any recent composites tagged with APP2("DXP1\0\0") not yet in DEXP_IDX.TXT */
    {
        unsigned i;
        for (i = 0u; i < g_recent_cnt && g_br_count < DEXP_BR_MAX_FILES; i++) {
            if (!br_list_contains(g_recent_jpg[i].path) &&
                file_has_dxp1_header(&g_recent_jpg[i])) {
                g_br_list[g_br_count++] = g_recent_jpg[i];
                if (!idx_contains(g_recent_jpg[i].path)) {
                    idx_push_mem(g_recent_jpg[i].path);
                    idx_dirty = 1;
                }
            }
        }
        if (idx_dirty)
            idx_save();
    }

    /* Simple insertion sort: newest path/name first */
    {
        unsigned i, j;
        for (i = 1u; i < g_br_count; i++) {
            struct dexp_br_entry tmp = g_br_list[i];
            j = i;
            while (j > 0u && d_str_cmp_ci(g_br_list[j - 1u].path, tmp.path) < 0) {
                g_br_list[j] = g_br_list[j - 1u];
                j--;
            }
            g_br_list[j] = tmp;
        }
    }
    a7r3_log_hex("DEXP_BR_COUNT=", (unsigned long)g_br_count);
}

static void br_draw_chrome(const char *status_msg)
{
    int bar_y = 426;
    char info[48];
    a7r3_draw_fill_rect(g_br_canvas, 0, bar_y, (int)A7R3_FB_W, (int)A7R3_FB_H - bar_y, DEXP_COL_BG);
    a7r3_draw_fill_rect(g_br_canvas, 0, bar_y, (int)A7R3_FB_W, 2, DEXP_COL_ACCENT_DIM);

    /* Close button (top-right, larger hit target & scale-3 X) */
    a7r3_draw_fill_rect(g_br_canvas, 580, 6, 52, 36, A7R3_RGBA4444(2u, 2u, 3u, 0xeu));
    a7r3_draw_stroke_rect(g_br_canvas, 580, 6, 52, 36, 1, DEXP_COL_BORDER);
    a7r3_draw_text_ascii(g_br_canvas, 598, 13, "X", DEXP_COL_TEXT, 3);

    /* Prev / Next buttons (scale-2 labels, 12x14 px per char) */
    a7r3_draw_fill_rect(g_br_canvas, 8, bar_y + 7, 104, 40, A7R3_RGBA4444(2u, 2u, 3u, 0xfu));
    a7r3_draw_stroke_rect(g_br_canvas, 8, bar_y + 7, 104, 40, 1, DEXP_COL_BORDER);
    a7r3_draw_text_ascii(g_br_canvas, 31, bar_y + 20, "< PRV", DEXP_COL_TEXT, 2);

    a7r3_draw_fill_rect(g_br_canvas, 528, bar_y + 7, 104, 40, A7R3_RGBA4444(2u, 2u, 3u, 0xfu));
    a7r3_draw_stroke_rect(g_br_canvas, 528, bar_y + 7, 104, 40, 1, DEXP_COL_BORDER);
    a7r3_draw_text_ascii(g_br_canvas, 551, bar_y + 20, "NXT >", DEXP_COL_TEXT, 2);

    info[0] = '\0';
    if (status_msg && status_msg[0]) {
        append_str(info, sizeof(info), status_msg);
    } else if (g_br_count == 0u) {
        append_str(info, sizeof(info), "NO DEXP PHOTOS");
        a7r3_draw_text_ascii(g_br_canvas, 194, 200, "NO DEXP PHOTOS", DEXP_COL_DIM, 3);
    } else {
        char nb[12];
        int v = g_br_idx + 1, k = 0;
        if (v >= 10) { int t = 0; while (v >= 10) { v -= 10; t++; } nb[k++] = (char)('0' + t); }
        nb[k++] = (char)('0' + v);
        nb[k++] = '/';
        v = (int)g_br_count;
        if (v >= 10) { int t = 0; while (v >= 10) { v -= 10; t++; } nb[k++] = (char)('0' + t); }
        nb[k++] = (char)('0' + v);
        nb[k] = '\0';
        append_str(info, sizeof(info), nb);
        append_str(info, sizeof(info), "  ");
        append_str(info, sizeof(info), g_br_list[g_br_idx].name);
    }
    {
        int n = 0, tw, tx;
        while (info[n]) n++;
        tw = (n > 0) ? (n * 12 - 2) : 0;
        tx = ((int)A7R3_FB_W - tw) / 2;
        if (tx < 118) tx = 118;
        a7r3_draw_text_ascii(g_br_canvas, tx, bar_y + 20, info, DEXP_COL_TEXT, 2);
    }
}

static void br_present(void)
{
    a7r3_fb_pack_frame(g_br_canvas);
    a7r3_fb_present_full();
}

static int on_br_row(void *ctx, uint32_t y_top, uint32_t rows, uint32_t width,
                     const uint8_t *y_row, const uint8_t *cb_row, const uint8_t *cr_row)
{
    uint32_t cw = (width + 1u) >> 1;
    uint32_t dy, dx;
    (void)ctx;
    if (!g_br_open || g_br_req_close || g_br_req_delta) return -1;
    if (!g_br_dec_w || !g_br_dec_h) return -1;

    /* Map source MCU strip directly onto 640x426 canvas (portrait or landscape) */
    for (dy = 0u; dy < g_br_disp_h; dy++) {
        uint32_t sy = d_udiv32(dy * g_br_dec_h, g_br_disp_h);
        if (sy < y_top || sy >= y_top + rows) continue;
        {
            uint32_t rr = sy - y_top;
            const uint8_t *py  = y_row  + rr * width;
            const uint8_t *pcb = cb_row + rr * cw;
            const uint8_t *pcr = cr_row + rr * cw;
            uint16_t *dst = g_br_canvas + (g_br_off_y + dy) * A7R3_FB_W + g_br_off_x;
            uint32_t sx = 0u, acc = 0u;
            for (dx = 0u; dx < g_br_disp_w; dx++) {
                uint32_t cx = sx >> 1;
                int32_t y  = (int32_t)py[sx];
                int32_t cb = (int32_t)pcb[cx] - 128;
                int32_t cr = (int32_t)pcr[cx] - 128;
                int32_t r = y + ((359 * cr + 128) >> 8);
                int32_t g = y - ((88 * cb + 183 * cr + 128) >> 8);
                int32_t b = y + ((454 * cb + 128) >> 8);
                if (r < 0) r = 0; else if (r > 255) r = 255;
                if (g < 0) g = 0; else if (g > 255) g = 255;
                if (b < 0) b = 0; else if (b > 255) b = 255;
                dst[dx] = A7R3_RGBA4444(r >> 4, g >> 4, b >> 4, 0xfu);
                acc += width;
                while (acc >= g_br_disp_w) { acc -= g_br_disp_w; sx++; }
                if (sx >= width) sx = width - 1u;
            }
        }
    }
    g_br_load_pct = dexp_pct_u32(y_top + rows, g_br_dec_h);
    return 0;
}

static void br_fit_dims(uint32_t pw, uint32_t ph)
{
    g_br_dec_w = pw;
    g_br_dec_h = ph;
    g_br_dec_orient = 1u;
    if (pw * 426u >= ph * 640u) {
        g_br_disp_w = 640u;
        g_br_disp_h = d_udiv32(640u * ph, pw);
        if (g_br_disp_h < 1u) g_br_disp_h = 1u;
        if (g_br_disp_h > 426u) g_br_disp_h = 426u;
        g_br_off_x = 0u;
        g_br_off_y = (426u - g_br_disp_h) >> 1;
    } else {
        g_br_disp_h = 426u;
        g_br_disp_w = d_udiv32(426u * pw, ph);
        if (g_br_disp_w < 1u) g_br_disp_w = 1u;
        if (g_br_disp_w > 640u) g_br_disp_w = 640u;
        g_br_off_x = (640u - g_br_disp_w) >> 1;
        g_br_off_y = 0u;
    }
}

static int br_read_embedded_prev(struct sd_io_ctx *io, uint32_t *out_len)
{
    int n = sd_read_cb(io, g_enc_bounce, sizeof(g_enc_bounce));
    uint32_t seg_len, prev_len, avail, copied = 0u;
    *out_len = 0u;
    if (n < 16)
        return -1;
    if (g_enc_bounce[0] != 0xffu || g_enc_bounce[1] != 0xd8u ||
        g_enc_bounce[2] != 0xffu || g_enc_bounce[3] != 0xe2u)
        return -1;
    if (g_enc_bounce[6] != 'D' || g_enc_bounce[7] != 'X' ||
        g_enc_bounce[8] != 'P' || g_enc_bounce[9] != '1' ||
        g_enc_bounce[10] != 0u || g_enc_bounce[11] != 0u)
        return -1;
    seg_len = ((uint32_t)g_enc_bounce[4] << 8) | (uint32_t)g_enc_bounce[5];
    if (seg_len < 24u)
        return -1;
    prev_len = seg_len - 8u;
    if (prev_len > DEXP_PREV_MAX_BYTES)
        return -1;
    avail = (uint32_t)n - 12u;
    if (avail > prev_len) avail = prev_len;
    d_copy_fast(g_prev_jpg, g_enc_bounce + 12, avail);
    copied = avail;
    while (copied < prev_len) {
        uint32_t want = prev_len - copied;
        int r;
        if (want > (uint32_t)sizeof(g_enc_bounce))
            want = (uint32_t)sizeof(g_enc_bounce);
        r = sd_read_cb(io, g_enc_bounce, want);
        if (r <= 0)
            return -1;
        d_copy_fast(g_prev_jpg + copied, g_enc_bounce, (uint32_t)r);
        copied += (uint32_t)r;
    }
    *out_len = prev_len;
    return 0;
}

static void *br_load_worker(void *arg)
{
    int idx = (int)(uintptr_t)arg;
    struct sd_io_ctx io;
    struct swj_dec_info info;
    uint32_t pw = 0u, ph = 0u, prev_len = 0u;
    unsigned t0 = a7r3_now_ms();
    int rc, fast_ok = 0;

    if (idx < 0 || (unsigned)idx >= g_br_count) {
        g_br_loading = 0;
        g_br_load_done = 1;
        return NULL;
    }

    a7r3_draw_fill_rect(g_br_canvas, 0, 0, (int)A7R3_FB_W, 426, A7R3_RGBA4444(0u, 0u, 0u, 0xfu));
    g_br_load_pct = 0;

    /* Fast path: read embedded APP2 "DXP1\0\0" 640x426 preview JPEG (<0.2s, zero full decode). */
    if (sd_io_open_read(&io, g_br_list[idx].path, g_br_list[idx].dch) != 0) {
        br_draw_chrome("OPEN ERR");
        g_br_loading = 0;
        g_br_load_done = 1;
        return NULL;
    }
    if (br_read_embedded_prev(&io, &prev_len) == 0 && prev_len > 16u) {
        uint32_t p = 2u;
        sd_io_close(&io);
        /* Parse SOF0/SOF1 dims inside in-memory g_prev_jpg */
        while (p + 8u < prev_len) {
            uint8_t m;
            uint32_t sl;
            while (p < prev_len && g_prev_jpg[p] != 0xffu) p++;
            while (p < prev_len && g_prev_jpg[p] == 0xffu) p++;
            if (p >= prev_len) break;
            m = g_prev_jpg[p++];
            if (m == 0xd9u || m == 0xdau) break;
            if (m == 0x01u || (m >= 0xd0u && m <= 0xd7u)) continue;
            if (p + 2u > prev_len) break;
            sl = ((uint32_t)g_prev_jpg[p] << 8) | (uint32_t)g_prev_jpg[p + 1u];
            if ((m == 0xc0u || m == 0xc1u) && p + 7u <= prev_len) {
                ph = ((uint32_t)g_prev_jpg[p + 3u] << 8) | (uint32_t)g_prev_jpg[p + 4u];
                pw = ((uint32_t)g_prev_jpg[p + 5u] << 8) | (uint32_t)g_prev_jpg[p + 6u];
                break;
            }
            if (sl < 2u) break;
            p += sl;
        }
        if (pw > 0u && ph > 0u) {
            struct mem_rd_ctx mr;
            mr.base = g_prev_jpg;
            mr.len = prev_len;
            mr.pos = 0u;
            br_fit_dims(pw, ph);
            d_zmem(&info, sizeof(info));
            rc = swj_decode_stream(mem_rd_cb, &mr, on_br_row, NULL, NULL, 0u, &info);
            if (rc == SWJ_OK) {
                fast_ok = 1;
                g_br_cur_loaded = idx;
                br_draw_chrome(NULL);
            } else if (rc == SWJ_ERR_ABORT) {
                g_br_loading = 0;
                g_br_load_done = 1;
                return NULL;
            }
        }
        if (fast_ok) {
            a7r3_log_hex("DEXP_BR_FAST=", 1UL);
            a7r3_log_hex("DEXP_BR_MS=", (unsigned long)(a7r3_now_ms() - t0));
            g_br_loading = 0;
            g_br_load_done = 1;
            return NULL;
        }
    } else {
        sd_io_close(&io);
    }

    /* Fallback path: older composites without APP2 preview -> full stream decode */
    pw = 0u; ph = 0u;
    if (sd_io_open_read(&io, g_br_list[idx].path, g_br_list[idx].dch) != 0) {
        br_draw_chrome("OPEN ERR");
        g_br_loading = 0;
        g_br_load_done = 1;
        return NULL;
    }
    if (scan_sof_dims(&io, &pw, &ph) != 0 || !pw || !ph) {
        sd_io_close(&io);
        br_draw_chrome("FORMAT ERR");
        g_br_loading = 0;
        g_br_load_done = 1;
        return NULL;
    }
    sd_io_close(&io);
    br_fit_dims(pw, ph);

    if (sd_io_open_read(&io, g_br_list[idx].path, g_br_list[idx].dch) != 0) {
        g_br_loading = 0;
        g_br_load_done = 1;
        return NULL;
    }
    d_zmem(&info, sizeof(info));
    rc = swj_decode_stream(sd_read_cb, &io, on_br_row, NULL, g_br_exif, sizeof(g_br_exif), &info);
    sd_io_close(&io);
    if (rc == SWJ_OK) {
        g_br_cur_loaded = idx;
        br_draw_chrome(NULL);
    } else if (rc != SWJ_ERR_ABORT) {
        br_draw_chrome("DECODE ERR");
    }
    a7r3_log_hex("DEXP_BR_FAST=", 0UL);
    a7r3_log_hex("DEXP_BR_MS=", (unsigned long)(a7r3_now_ms() - t0));
    g_br_loading = 0;
    g_br_load_done = 1;
    return NULL;
}

static int dexp_match_hide_key(unsigned code)
{
    switch (g_hide_key_mode) {
    case A7R3_DEXP_HKEY_C1:  return code == A7R3_KEY_C1 || code == A7R3_KEY_VG_C1;
    case A7R3_DEXP_HKEY_C2:  return code == A7R3_KEY_C2 || code == A7R3_KEY_VG_C2;
    case A7R3_DEXP_HKEY_C3:  return code == A7R3_KEY_C3 || code == A7R3_KEY_VG_C3;
    case A7R3_DEXP_HKEY_C4:  return code == A7R3_KEY_C4;
    case A7R3_DEXP_HKEY_AEL: return code == A7R3_KEY_AEL || code == A7R3_KEY_VG_AEL;
    default:                 return 0;
    }
}

static int dexp_key_cb(unsigned code, unsigned status)
{
    if (!g_installed) return 0;

    if (g_br_open) {
        if (code == A7R3_KEY_S1 || code == A7R3_KEY_REMOTE_S1 ||
            code == A7R3_KEY_S2 || code == A7R3_KEY_REMOTE_S2) {
            if (status == 1u)
                g_br_req_close = 2; /* Sony Menu's own S1 handler exits Menu -> Live View */
            return 0; /* pass shutter through to Sony so it returns cleanly to Live View */
        }
        if (status != 1u) return 1; /* consume releases too */
        if (code == A7R3_KEY_LEFT || code == A7R3_KEY_UP)
            g_br_req_delta = -1;
        else if (code == A7R3_KEY_RIGHT || code == A7R3_KEY_DOWN)
            g_br_req_delta = 1;
        else if (code == A7R3_KEY_MENU || code == A7R3_KEY_ENTER || code == A7R3_KEY_C4)
            g_br_req_close = 1;
        return 1;
    }

    /* Passive display-switch / EVF eye-sensor tracking (always return 0). */
    if (a7r3_input_is_display_switch(code)) {
        g_evf_sw_code = code;
        g_evf_sw_status = status;
        g_evf_sw_pending = 1;
        if (code == A7R3_KEY_EYE_CONTACT || code == A7R3_KEY_FINDER_LCD)
            g_evf_eye_on = (status != 0u) ? 1 : 0;
        a7r3_dsb();
        return 0;
    }

    /* Hold-to-hide ghost key while framing Shot 2 (works even during background pre-decode) */
    if (g_hide_key_mode != A7R3_DEXP_HKEY_OFF &&
        g_frame_state == 1 && g_ghost_ready &&
        g_ghost_idx != A7R3_DEXP_GHOST_OFF &&
        !a7r3_menu_touch_menu_open() &&
        dexp_match_hide_key(code)) {
        g_ghost_hold_hide = (status != 0u) ? 1 : 0;
        a7r3_dsb();
        return 1;
    }
    return 0;
}

static int dexp_touch_cb(int x, int y, int phase, unsigned ms)
{
    (void)ms;
    if (!g_installed) return 0;

    if (g_br_open) {
        if (phase == 1) {
            g_br_tp_down = 1;
            g_br_tp_x = x;
            g_br_tp_y = y;
        } else if (phase == 0 && g_br_tp_down) {
            int dx = x - g_br_tp_x;
            int dy = y - g_br_tp_y;
            int ady = (dy < 0) ? -dy : dy;
            g_br_tp_down = 0;
            if (dx <= -55 && ady < 120) {
                g_br_req_delta = 1;  /* swipe left -> next */
            } else if (dx >= 55 && ady < 120) {
                g_br_req_delta = -1; /* swipe right -> prev */
            } else if (g_br_tp_x >= 556 && g_br_tp_y <= 60) {
                g_br_req_close = 1;
            } else if (g_br_tp_x < 160 || (g_br_tp_y >= 420 && g_br_tp_x < 240)) {
                g_br_req_delta = -1;
            } else if (g_br_tp_x > 480 || (g_br_tp_y >= 420 && g_br_tp_x > 400)) {
                g_br_req_delta = 1;
            }
        }
        return 1;
    }

    /* Tap DEXP floating card to open the mini composite browser */
    if (g_panel_visible && g_state != A7R3_DEXP_ST_BUSY && !a7r3_menu_touch_menu_open()) {
        int in_card = (x >= DEXP_PANEL_X && x < DEXP_PANEL_X + (int)DEXP_PANEL_W &&
                       y >= DEXP_PANEL_Y && y < DEXP_PANEL_Y + (int)DEXP_PANEL_H);
        if (phase == 1 && in_card) {
            g_panel_tp_down = 1;
            return 1;
        }
        if (g_panel_tp_down) {
            if (phase == 0) {
                g_panel_tp_down = 0;
                if (in_card)
                    g_br_req_open = 1;
            }
            return 1;
        }
    } else {
        g_panel_tp_down = 0;
    }
    return 0;
}

/* =========================================================================
 * Public API
 * ========================================================================= */
int a7r3_dexp_install(void)
{
    unsigned long biz, fsys, mc, vu2;
    if (g_installed) return 0;
    if (g_worker_busy) return -1;

    biz  = a7r3_mod_base("/libBizFw.so");
    fsys = a7r3_mod_base("/libInfraFsys.so");
    mc   = a7r3_mod_base("/libInfraMediaCommon.so");
    vu2  = a7r3_mod_base("/viewUnified2.so");
    if (!biz || !fsys || !mc || !vu2) {
        a7r3_log_hex("SDK_DEXP_NO_MOD=",
                     (biz ? 1UL : 0UL) | (fsys ? 2UL : 0UL) |
                     (mc ? 4UL : 0UL) | (vu2 ? 8UL : 0UL));
        return -1;
    }

    g_dmm_ctor  = (dmm_ctor_fn)(biz + BIZ_DMMCH_CTOR);
    g_dmm_dtor  = (dmm_dtor_fn)(biz + BIZ_DMMCH_DTOR);
    g_dmm_alloc = (dmm_alloc_new_fn)(biz + BIZ_DMMCH_ALLOC_NEW);
    g_dmm_open  = (dmm_open_fn)(biz + BIZ_DMMCH_OPEN);
    g_dmm_close = (dmm_close_fn)(biz + BIZ_DMMCH_CLOSE);
    g_dmm_free  = (dmm_free_fn)(biz + BIZ_DMMCH_FREE);
    g_phyc_ctor = (phyc_ctor_fn)(biz + BIZ_PHYCMEM_CTOR);
    g_phyc_get  = (phyc_getlog_fn)(biz + BIZ_PHYCMEM_GETLOG);
    g_phyc_dtor = (phyc_dtor_fn)(biz + BIZ_PHYCMEM_DTOR);

    g_fsys_get_drv      = (fsys_get_drv_fn)(fsys + FSYS_GET_DRV_FROM_PATH);
    g_fsys_get_mutex    = (fsys_get_mutex_fn)(fsys + FSYS_GET_DEV_MUTEX_ID);
    g_fsys_unlock_dev   = (fsys_unlock_dev_fn)(fsys + FSYS_UNLOCK_DEVICE);
    g_fsys_mount_drives = (fsys_mount_drives_fn)(fsys + FSYS_GET_MOUNT_DRIVES);
    g_fsys_set_ctx      = (fsys_set_ctx_fn)(fsys + FSYS_SET_CONTEXT);
    g_prfile_fsfirst    = (prfile_fsfirst_fn)(fsys + FSYS_PRFILE_FSFIRST);
    g_prfile_fsnext     = (prfile_fsnext_fn)(fsys + FSYS_PRFILE_FSNEXT);
    g_tntfs_opendir     = (tntfs_opendir_fn)(mc + MC_TNTFS_OPENDIR);
    g_tntfs_readdir     = (tntfs_readdir_fn)(mc + MC_TNTFS_READDIR);
    g_tntfs_closedir    = (tntfs_closedir_fn)(mc + MC_TNTFS_CLOSEDIR);
    g_get_drive_mode    = (vu2_get_int_fn)(vu2 + VU2_GET_DRIVE_MODE);
    g_cap_status        = (vu2_get_int_fn)(vu2 + VU2_CAPTURE_STATUS);
    g_pl_ctor           = (vu2_pl_ctor_fn)(vu2 + VU2_PARAMLIST_CTOR_PLT);
    g_pl_dtor           = (vu2_pl_dtor_fn)(vu2 + VU2_PARAMLIST_DTOR_PLT);
    g_query_model       = (vu2_query_fn)(vu2 + VU2_QUERY_MODEL_PLT);
    g_pl_find           = (vu2_pl_find_fn)(vu2 + VU2_PARAMLIST_FIND);
    g_pi_get            = (vu2_pi_get_fn)(vu2 + VU2_PARAMINT_GET);

    /* Fail closed: a missing runtime symbol disables only double exposure,
     * leaving the rest of the menu and every local feature untouched. */
    if (!g_dmm_ctor || !g_dmm_dtor || !g_dmm_alloc || !g_dmm_open ||
        !g_dmm_close || !g_dmm_free || !g_phyc_ctor || !g_phyc_get ||
        !g_phyc_dtor || !g_fsys_get_drv || !g_fsys_get_mutex ||
        !g_fsys_unlock_dev || !g_fsys_set_ctx || !g_fsys_mount_drives ||
        !g_prfile_fsfirst || !g_prfile_fsnext || !g_tntfs_opendir ||
        !g_tntfs_readdir || !g_tntfs_closedir || !g_get_drive_mode ||
        !g_cap_status || !g_pl_ctor || !g_pl_dtor || !g_query_model ||
        !g_pl_find || !g_pi_get) {
        a7r3_log_str("SDK_DEXP_DEPS_MISSING\n");
        return -1;
    }
    if (a7r3_sd_file_init() != 0) {
        a7r3_log_str("SDK_DEXP_SD_UNAVAIL\n");
        return -1;
    }

    if (!g_disp_dev_map) {
        int fd = a7r3_open("/dev/mem", A7R3_O_RDONLY, 0);
        if (fd >= 0) {
            void *m = a7r3_mmap2(NULL, 4096u, A7R3_PROT_READ, A7R3_MAP_SHARED,
                                 fd, VPH_DEV_PAGE_PA >> 12);
            a7r3_close(fd);
            if (m && (unsigned long)m < 0xfffff000UL)
                g_disp_dev_map = m;
        }
    }

    g_installed = 1;
    a7r3_input_set_dexp_key_cb(dexp_key_cb);
    a7r3_input_set_dexp_touch_cb(dexp_touch_cb);
    a7r3_log_str("SDK_DEXP_INSTALLED\n");
    return 0;
}

int a7r3_dexp_is_ready(void)
{
    return g_installed ? 1 : 0;
}

void a7r3_dexp_remove(void)
{
    g_cancel_req = 1;
    g_enabled = 0;
    g_ghost_hold_hide = 0;
    g_br_enter_state = 0;
    g_br_entered_menu = 0;
    a7r3_menu_exit_cancel(&g_br_exit_sm);
    a7r3_input_set_dexp_key_cb(NULL);
    a7r3_input_set_dexp_touch_cb(NULL);
    if (g_br_open) {
        g_br_open = 0;
        a7r3_fb_set_guard_active(0);
        a7r3_input_set_swallow(0, 0);
        a7r3_fb_restore_saved();
    }
    if (g_ghost_visible) {
        a7r3_fb_ghost_hide();
        a7r3_fb_ghost_pump();
        g_ghost_visible = 0;
    }
    if (g_panel_visible) {
        a7r3_fb_panel_hide();
        g_panel_visible = 0;
    }
    g_prog_phase = DEXP_PROG_IDLE;
    g_prog_pct = 0;
    g_panel_last_key = -1;
    if (!g_worker_busy)
        dexp_free_buf();
    if (g_disp_dev_map) {
        a7r3_munmap(g_disp_dev_map, 4096u);
        g_disp_dev_map = NULL;
    }
    g_state = A7R3_DEXP_ST_OFF;
    g_installed = 0;
}

int a7r3_dexp_get_enabled(void) { return g_enabled; }

void a7r3_dexp_set_enabled(int on)
{
    if (!on) {
        g_enabled = 0;
        g_cancel_req = 1;
        g_frame_state = 0;
        g_ghost_ready = 0;
        g_ghost_req = 0;
        if (g_ghost_visible) {
            a7r3_fb_ghost_hide();
            a7r3_fb_ghost_pump();
            g_ghost_visible = 0;
            g_ghost_shown_y = -1;
        }
        if (!g_worker_busy) {
            dexp_free_buf();
            g_cached_s1_path[0] = '\0';
            g_state = A7R3_DEXP_ST_OFF;
        }
        return;
    }
    {
        int reason = 0;
        if (!a7r3_dexp_can_enable(&reason)) {
            g_enabled = 0;
            g_state = A7R3_DEXP_ST_OFF;
            if (reason == A7R3_DEXP_GATE_DRIVE)
                a7r3_fb_toast_show("SINGLE SHOT ONLY", 2000u);
            else if (reason == A7R3_DEXP_GATE_NO_JPEG)
                a7r3_fb_toast_show("ENABLE JPEG FIRST", 2000u);
            return;
        }
    }
    g_cancel_req = 0;
    g_enabled = 1;
    g_ws_seen_seq = g_ws_seq;
    {
        char p[96], d[80], n[32], dch = 'A', pf = 'E';
        uint8_t tf = 0u;
        if (find_latest_jpg(p, sizeof(p), d, sizeof(d), n, sizeof(n), &dch, &pf, &tf, 1) == 0) {
            d_scopy(g_ref_name, n, sizeof(g_ref_name));
            d_scopy(g_last_seen_name, n, sizeof(g_last_seen_name));
            a7r3_log_str("DEXP_REF="); a7r3_log_str(g_ref_name); a7r3_log_str("\n");
        } else {
            g_ref_name[0] = '\0';
            g_last_seen_name[0] = '\0';
            a7r3_log_str("DEXP_REF=NONE\n");
        }
    }
    g_last_poll_ms = a7r3_now_ms();
    g_prev_cap_busy = 0;
    g_scan_retries = 0;
    if (!g_has_buf)
        g_state = A7R3_DEXP_ST_WAIT_SHOT1;
    a7r3_log_str("DEXP_ARMED\n");
    a7r3_fb_toast_show("DEXP ON: SHOOT 1", 2000u);
}

int a7r3_dexp_get_state(void) { return g_state; }

void a7r3_dexp_cancel_shot1(void)
{
    g_cancel_req = 1;
    g_frame_state = 0;
    g_ghost_ready = 0;
    g_ghost_req = 0;
    g_pending_s1.path[0] = '\0';
    if (g_ghost_visible) {
        a7r3_fb_ghost_hide();
        a7r3_fb_ghost_pump();
        g_ghost_visible = 0;
    }
    if (!g_worker_busy) {
        dexp_free_buf();
        g_cached_s1_path[0] = '\0';
        g_ref_name[0] = '\0';
        g_state = g_enabled ? A7R3_DEXP_ST_WAIT_SHOT1 : A7R3_DEXP_ST_OFF;
        a7r3_fb_toast_show("SHOT 1 CLEARED", 1500u);
    }
}

int a7r3_dexp_get_blend_mode(void) { return g_blend_mode; }
void a7r3_dexp_set_blend_mode(int mode)
{
    if (mode >= 0 && mode < A7R3_DEXP_BLEND_COUNT) g_blend_mode = mode;
}

int a7r3_dexp_get_quality_idx(void) { return g_qual_idx; }
void a7r3_dexp_set_quality_idx(int idx)
{
    if (idx >= 0 && idx < A7R3_DEXP_QUAL_COUNT) g_qual_idx = idx;
}

int a7r3_dexp_get_ghost_idx(void) { return g_ghost_idx; }
void a7r3_dexp_set_ghost_idx(int idx)
{
    if (idx < 0 || idx >= A7R3_DEXP_GHOST_COUNT) return;
    g_ghost_idx = idx;
    if (idx == A7R3_DEXP_GHOST_OFF) {
        if (g_ghost_visible) {
            a7r3_fb_ghost_hide();
            a7r3_fb_ghost_pump();
            g_ghost_visible = 0;
        }
    } else if (g_frame_state == 1 && g_has_buf && d_str_eq_ci(g_cached_s1_path, g_pending_s1.path)) {
        build_ghost_preview();
        g_ghost_ready = 1;
    } else if (g_frame_state == 1 && g_pending_s1.path[0]) {
        g_ghost_req_job = g_pending_s1;
        g_ghost_req = 1;
        dexp_wake_worker();
    }
}

int a7r3_dexp_get_hide_key(void) { return g_hide_key_mode; }
void a7r3_dexp_set_hide_key(int mode)
{
    if (mode >= 0 && mode < A7R3_DEXP_HKEY_COUNT) {
        g_hide_key_mode = mode;
        g_ghost_hold_hide = 0;
    }
}

void a7r3_dexp_request_open_browser(void)
{
    if (!g_installed) return;
    g_br_req_open = 1;
    a7r3_dsb();
}

int a7r3_dexp_browser_is_open(void)
{
    return g_br_open || g_br_enter_state != 0;
}

static int read_active_disp_dev(void)
{
    uint32_t dev;
    if (!g_disp_dev_map)
        return 0;
    dev = *(const volatile uint32_t *)((const uint8_t *)g_disp_dev_map + VPH_DEV_OFF);
    if (dev != g_last_disp_dev) {
        g_last_disp_dev = dev;
        a7r3_log_hex("DEXP_DISP_DEV=", (unsigned long)dev);
    }
    return (int)dev;
}

int a7r3_dexp_ghost_active(void)
{
    return g_installed &&
           !g_br_open &&
           !g_ghost_hold_hide &&
           g_frame_state == 1 &&
           g_ghost_ready &&
           g_ghost_idx != A7R3_DEXP_GHOST_OFF &&
           a7r3_pb_focus_is_liveview() &&
           !a7r3_menu_touch_menu_open();
}

void a7r3_dexp_note_mpr(void *mpr_if, unsigned long media_id)
{
    if (mpr_if)
        g_mpr_if = mpr_if;
    if (media_id)
        g_mpr_media_id = media_id;
}

void a7r3_dexp_note_prereg(void *mpr_if, unsigned long media_id,
                           uint32_t ltm_w0, uint32_t ltm_w1, uint32_t ltm_w2,
                           uint32_t dcf_obj_info, uint32_t dir_no, uint32_t file_no)
{
    if (mpr_if)
        g_mpr_if = mpr_if;
    if (media_id)
        g_mpr_media_id = media_id;
    g_prereg_ltm0 = ltm_w0;
    g_prereg_ltm1 = ltm_w1;
    g_prereg_ltm2 = ltm_w2;
    g_prereg_obj_info = dcf_obj_info;
    g_prereg_dir_no = dir_no;
    g_prereg_file_no = file_no;
    g_prereg_valid = 1;
    a7r3_dsb();
}

void a7r3_dexp_on_write_still(void *mpr_if)
{
    if (mpr_if)
        g_mpr_if = mpr_if;
    if (!g_enabled) return;
    g_ws_seq++;
    g_ws_last_ms = a7r3_now_ms();
    a7r3_log_hex("DEXP_WS_HIT=", (unsigned long)g_ws_seq);
    a7r3_dsb();
}

void a7r3_dexp_tick(void)
{
    unsigned now = a7r3_now_ms();
    int ghost_ok;

    if (!g_installed) return;

    /* Clear expired DONE banner */
    if (g_prog_phase == DEXP_PROG_DONE && (int)(now - g_done_until_ms) >= 0) {
        g_prog_phase = DEXP_PROG_IDLE;
        g_prog_pct = 0;
    }

    /* Step any pending Menu-exit back to Live View after closing card-launched browser */
    (void)a7r3_menu_exit_step(&g_br_exit_sm, now);

    /* Handle mini file browser entry:
     * When opened from the floating card in Live View, first pause Live View by
     * entering Sony's static Menu mode (zero GPU flip contention & clean S1 exit). */
    if (g_br_req_open && !g_br_open && g_br_enter_state == 0 && !g_worker_busy) {
        g_br_req_open = 0;
        g_br_req_close = 0;
        g_br_req_delta = 0;
        g_ghost_hold_hide = 0;
        a7r3_menu_exit_cancel(&g_br_exit_sm);
        if (g_ghost_visible || a7r3_fb_ghost_is_on()) {
            a7r3_fb_ghost_hide();
            a7r3_fb_ghost_pump();
            g_ghost_visible = 0;
            g_ghost_shown_y = -1;
        }
        if (g_panel_visible) {
            a7r3_fb_panel_hide();
            a7r3_fb_panel_pump();
            g_panel_visible = 0;
            g_panel_last_key = -1;
        }
        /* Hide waveform overlay before entering Menu / saving native frame. */
        a7r3_fb_overlay_hide();
        a7r3_fb_overlay_pump();
        if (a7r3_menu_touch_menu_open()) {
            g_br_entered_menu = 0;
            g_br_enter_state = 3;
        } else {
            g_br_entered_menu = 1;
            g_br_enter_state = 1;
            g_br_enter_ms = now;
            (void)a7r3_input_send_key_click_passthrough(A7R3_KEY_MENU, 25u);
            return;
        }
    }

    if (g_br_enter_state == 1) {
        if (a7r3_menu_touch_menu_open()) {
            g_br_enter_state = 2;
            g_br_enter_ms = now;
        } else if ((unsigned)(now - g_br_enter_ms) >= 1200u) {
            g_br_entered_menu = 0;
            g_br_enter_state = 3;
        } else {
            return;
        }
    }
    if (g_br_enter_state == 2) {
        if ((unsigned)(now - g_br_enter_ms) >= 220u)
            g_br_enter_state = 3;
        else
            return;
    }
    if (g_br_enter_state == 3) {
        g_br_enter_state = 0;
        a7r3_fb_overlay_hide();
        a7r3_fb_overlay_pump();
        a7r3_fb_save_native(NULL);
        a7r3_fb_set_guard_active(1);
        a7r3_input_set_swallow(1, 1);
        g_br_open = 1;
        g_br_cur_loaded = -1;
        br_scan_files();
        g_br_idx = 0;
        a7r3_draw_clear(g_br_canvas, A7R3_RGBA4444(0u, 0u, 0u, 0xfu));
        if (g_br_count == 0u) {
            br_draw_chrome(NULL);
            br_present();
        } else {
            unsigned long tid = 0UL;
            br_draw_chrome("LOADING...");
            br_present();
            g_br_loading = 1;
            g_br_load_done = 0;
            if (!pthread_create || pthread_create(&tid, NULL, br_load_worker, (void *)(uintptr_t)g_br_idx) != 0)
                g_br_loading = 0;
        }
        return;
    }

    if (g_br_open) {
        if (g_br_req_close) {
            if (!g_br_loading) {
                int close_kind = g_br_req_close;
                int need_exit_menu = (g_br_entered_menu && close_kind == 1);
                g_br_req_close = 0;
                g_br_entered_menu = 0;
                g_br_open = 0;
                a7r3_fb_set_guard_active(0);
                a7r3_input_set_swallow(0, 0);
                a7r3_fb_restore_saved();
                g_panel_last_key = -1;
                g_ghost_shown_y = -1;
                if (need_exit_menu)
                    a7r3_menu_exit_begin(&g_br_exit_sm);
            }
            return;
        }
        if (g_br_load_done) {
            g_br_load_done = 0;
            br_present();
        }
        if (g_br_req_delta && !g_br_loading && g_br_count > 1u) {
            int d = g_br_req_delta;
            unsigned long tid = 0UL;
            g_br_req_delta = 0;
            g_br_idx += d;
            if (g_br_idx < 0) g_br_idx = (int)g_br_count - 1;
            if ((unsigned)g_br_idx >= g_br_count) g_br_idx = 0;
            br_draw_chrome("LOADING...");
            br_present();
            g_br_loading = 1;
            g_br_load_done = 0;
            if (!pthread_create || pthread_create(&tid, NULL, br_load_worker, (void *)(uintptr_t)g_br_idx) != 0)
                g_br_loading = 0;
        }
        return;
    }

    /* Update crisp 1:1 ghost overlay (auto-adapts Y offset between Rear LCD and OLED EVF) */
    if (g_evf_sw_pending) {
        unsigned sc = g_evf_sw_code, ss = g_evf_sw_status;
        g_evf_sw_pending = 0;
        a7r3_log_hex("DEXP_SW=", ((sc & 0xffffUL) << 8) | (ss & 0xffUL));
    }
    if (g_enabled)
        (void)read_active_disp_dev();
    ghost_ok = a7r3_dexp_ghost_active();
    if (ghost_ok) {
        int dev = read_active_disp_dev();
        int is_evf = (dev == 3 || dev == 4 || g_evf_eye_on);
        int cur_gy = is_evf ? GHOST_Y_EVF : GHOST_Y_LCD;
        if (g_ghost_dirty || !g_ghost_visible || cur_gy != g_ghost_shown_y) {
            int grc = a7r3_fb_ghost_set(GHOST_X, cur_gy, (int)GHOST_W, (int)GHOST_H, g_ghost_px);
            if (cur_gy != g_ghost_shown_y)
                a7r3_log_hex("DEXP_GHOST_Y=", (unsigned long)(uint32_t)cur_gy);
            if (!g_ghost_logged) {
                g_ghost_logged = 1;
                a7r3_log_hex("DEXP_GHOST_RC=", (unsigned long)(uint32_t)grc);
                a7r3_log_hex("DEXP_GHOST_PX0=", (unsigned long)g_ghost_px[(GHOST_H / 2u) * GHOST_W + (GHOST_W / 2u)]);
            }
            if (grc == 0) {
                g_ghost_dirty = 0;
                g_ghost_shown_y = cur_gy;
                a7r3_fb_ghost_pump();
                g_ghost_visible = 1;
            }
        }
    } else if (g_ghost_visible || a7r3_fb_ghost_is_on()) {
        a7r3_fb_ghost_hide();
        a7r3_fb_ghost_pump();
        g_ghost_visible = 0;
        g_ghost_shown_y = -1;
    }

    /* Update Focus-Bracket style floating panel AFTER overlay pump so it stays strictly on top.
     * Drive busy/progress display from g_prog_phase (not g_state) so shooting a new Shot 1
     * mid-blend never freezes the progress bar animation! */
    {
        int ph = g_prog_phase;
        int disp_st = (ph == DEXP_PROG_DEC1 || ph == DEXP_PROG_BLND || ph == DEXP_PROG_SAVE)
                          ? A7R3_DEXP_ST_BUSY
                          : (g_frame_state ? A7R3_DEXP_ST_WAIT_SHOT2 : A7R3_DEXP_ST_WAIT_SHOT1);
        render_panel(disp_st, ph, g_prog_pct, g_blend_mode, 0);
    }

    if (!g_enabled) return;

    /* Trigger 1: MprIf::WriteStill hook fired -> arm bounded retries (works even while worker is busy!) */
    if (g_ws_seq != g_ws_seen_seq) {
        g_ws_seen_seq = g_ws_seq;
        g_scan_retries = 4;
        g_last_poll_ms = now;
    }

    /* Trigger 2: captureStatus() falling edge (busy -> idle) */
    if (g_cap_status) {
        int busy = (g_cap_status() != 0);
        if (g_prev_cap_busy && !busy && g_scan_retries == 0) {
            g_scan_retries = 4;
            g_last_poll_ms = now;
        }
        g_prev_cap_busy = busy;
    }

    if (g_scan_retries > 0 && (unsigned)(now - g_last_poll_ms) >= 650u) {
        char path[96], dir[80], name[32], dch = 'A', pf = 'E';
        uint8_t tf = 0u;
        int reason = 0;

        g_last_poll_ms = now;
        g_scan_retries--;
        if (!a7r3_dexp_can_enable(&reason)) {
            g_scan_retries = 0;
            if (reason == A7R3_DEXP_GATE_DRIVE)
                a7r3_fb_toast_show("DEXP: SINGLE SHOT ONLY", 2000u);
            else if (reason == A7R3_DEXP_GATE_NO_JPEG)
                a7r3_fb_toast_show("DEXP: ENABLE JPEG", 2000u);
            return;
        }

        if (find_latest_jpg(path, sizeof(path), dir, sizeof(dir), name, sizeof(name), &dch, &pf, &tf, (g_scan_retries == 3)) == 0 &&
            (!g_last_seen_name[0] || !d_str_eq_ci(name, g_last_seen_name))) {
            struct dexp_file_ref fref;
            a7r3_log_str("DEXP_NEW_JPG="); a7r3_log_str(name); a7r3_log_str("\n");
            g_scan_retries = 0;
            g_cancel_req = 0;
            d_scopy(fref.path, path, sizeof(fref.path));
            d_scopy(fref.dir, dir, sizeof(fref.dir));
            d_scopy(fref.name, name, sizeof(fref.name));
            fref.dch = dch;
            fref.is_tntfs = tf;
            d_scopy(g_last_seen_name, name, sizeof(g_last_seen_name));

            if (g_frame_state == 0) {
                /* Shot 1: immediately request ~0.8s MPF screennail ghost, then idle pre-decode 42MP */
                g_pending_s1 = fref;
                g_ghost_req_job = fref;
                g_ghost_ready = 0;
                g_ghost_req = 1;
                g_frame_state = 1;
                g_state = A7R3_DEXP_ST_WAIT_SHOT2;
                a7r3_dsb();
                dexp_wake_worker();
            } else {
                /* Shot 2: hide ghost immediately, enqueue pair into FIFO, let user shoot next pair! */
                struct dexp_pair_job pair;
                pair.s1 = g_pending_s1;
                pair.s2 = fref;
                pair.blend_mode = g_blend_mode;
                pair.quality = g_qual_values[g_qual_idx];
                pair.prereg_no = g_prereg_valid ? g_prereg_file_no : 0u;
                if (pq_push(&pair) == 0) {
                    g_ghost_ready = 0;
                    g_ghost_req = 0;
                    g_frame_state = 0;
                    g_pending_s1.path[0] = '\0';
                    a7r3_log_hex("DEXP_QUEUED=", (unsigned long)pq_count());
                    a7r3_fb_toast_show("QUEUED FOR BLEND", 1200u);
                    a7r3_dsb();
                    dexp_wake_worker();
                } else {
                    a7r3_fb_toast_show("DEXP QUEUE FULL", 2000u);
                }
            }
        }
    }
}
