#include "a7r3_native_tab7.h"
#include "a7r3_dual_hud.h"
#include "a7r3_input.h"
#include "a7r3_menu_touch.h"
#include "a7r3_pb_focus.h"
#include "a7r3_shutter_sfx.h"
#include "a7r3_frame_mask.h"
#include "a7r3_lut.h"
#include "a7r3_lut_view.h"
#include "a7r3_bulb14.h"
#include "a7r3_staple_track.h"
#include "a7r3_perf_fix.h"
#include "a7r3_wifi5g.h"
#include "a7r3_focus_bracket.h"
#include "a7r3_sys.h"

/* crash breadcrumb: the last hook entered is logged by the SIGSEGV handler */
extern volatile unsigned long g_a7r3a_mark;
extern volatile unsigned long g_a7r3a_res;
#define T7_MARK(v) do { g_a7r3a_mark = (v); a7r3_dsb(); } while (0)

/* Verified A7R3 v3.10 viewUnified2.so & libObj.so offsets */
#define VU2_MENU_ROOT_OFF         0x00A51DB0UL  /* CARRIED: was 0x00A51C60 */
#define VU2_MLT_UPDATE_SLOT       0x008BCCC4UL  /* VERIFIED: was 0x008BCB7C */
#define VU2_MLT_UPDATE_REAL       0x0056F06DUL  /* CARRIED: was 0x0056EF3D */
#define VU2_MLT_PLACE_WGT_REAL    0x0056D84BUL  /* CARRIED: was 0x0056D71B */
#define VU2_MLT_GET_ROW_CNT_REAL  0x0056D6F3UL  /* CARRIED: was 0x0056D5C3 */
#define VU2_MLT_TAB_COUNT_OFF     0x1c8u
#define VU2_MLT_TAB_BG_OFF        0x960u
#define VU2_MLT_TAB6_ICON_OFF     0x1840u      /* 0xb80 + 6 * 0x220 */
#define VU2_MLT_TAB6_BAR_OFF      0x2720u      /* 0x1a60 + 6 * 0x220 */
#define GEN_ICON_SET_IMG_VT_IDX   (0x104u / 4u)
#define SONY_TAB_BG_6TAB          0x020cc146u

#define VU2_PROC_MGR_GUARD        0x00A48C5CUL  /* CARRIED: was 0x00A48B0C */
#define VU2_PROC_MGR_INST         0x00A48C60UL  /* CARRIED: was 0x00A48B10 */
#define VU2_PROC_MGR_VPTR         0x00867C28UL  /* CARRIED: was 0x00867AE0 */
#define PROC_MGR_VT_COPY_WORDS    28u          /* -2 RTTI/offset words + 26 slots */
#define VU2_POPUP_OPEN_GOT        0x008CC5BCUL  /* VERIFIED: was 0x008CC46C */
#define VU2_POPUP_OPEN_REAL       0x0053C9F5UL  /* VERIFIED: was 0x0053C8C5 */
#define VU2_POPUP_OPEN_PLT0       0x00152C84UL  /* VERIFIED: was 0x00152C38 */

#define LIBOBJ_TEXT_SETSTR_ID_GOT    0x0121ABB4UL  /* VERIFIED: was 0x0121AA9C */
#define LIBOBJ_TEXT_SETSTR_ID_REAL   0x005DBE89UL  /* VERIFIED: was 0x005DBE09 */
#define LIBOBJ_TEXT_SETSTR_CSTR_REAL 0x005DC021UL  /* VERIFIED: was 0x005DBFA1 */
#define LIBOBJ_ICON_SET_SCALING      0x003CFCCFUL  /* CARRIED: was 0x003CFC4F */
#define LIBOBJ_ICON_SET_FILTER       0x003CFF11UL  /* VERIFIED: was 0x003CFE91 */
#define LIBOBJ_RES_GET_IMG_SIZE      0x005C6465UL  /* VERIFIED: was 0x005C63E5 */

#define SONY_TAB7_BG_NORM            0x0205d9b5u
#define SONY_TAB7_FG_ICON            0x0205cb79u

/* Sony native string / icon IDs reused for ON/OFF option rows */
#define SONY_STR_ON               0x0204e109u
#define SONY_STR_OFF              0x0204e0d2u
#define SONY_ICON_ON              0x020ce47eu
#define SONY_ICON_OFF             0x020ce47cu
#define SONY_STAT_ON              0x020ce47du
#define SONY_STAT_OFF             0x020ce491u

/* Custom virtual proc_ids (far above Sony's 0x259 range) */
#define PROC_ID_EXT_BASE          0x7f01
#define PROC_ID_EXT_EV_SHIELD     0x7f01
#define PROC_ID_EXT_DUAL_HUD      0x7f02
#define PROC_ID_EXT_PB_FOCUS      0x7f03
#define PROC_ID_EXT_SFX_ENABLE    0x7f04
#define PROC_ID_EXT_SFX_VOL       0x7f05
#define PROC_ID_EXT_SFX_PREVIEW   0x7f06
#define PROC_ID_EXT_SFX_SELECT    0x7f07
#define PROC_ID_EXT_SFX_RESCAN    0x7f08
#define PROC_ID_EXT_RESET_ALL     0x7f09
#define PROC_ID_EXT_MENU_TOUCH    0x7f0a
#define PROC_ID_EXT_FRAME_MASK       0x7f0b
#define PROC_ID_EXT_FRAME_MASK_STYLE 0x7f0c
#define PROC_ID_EXT_LUT_SELECT       0x7f0d
#define PROC_ID_EXT_LUT_STRENGTH     0x7f0e
#define PROC_ID_EXT_LUT_CONTRAST     0x7f0f
#define PROC_ID_EXT_LUT_SAT          0x7f10
#define PROC_ID_EXT_LUT_FADE         0x7f11
#define PROC_ID_EXT_LUT_RESCAN       0x7f12
#define PROC_ID_EXT_SFX_SUBMENU      0x7f13  /* A7R3A: style-3 sub-menu roots */
#define PROC_ID_EXT_LUT_SUBMENU      0x7f14
#define PROC_ID_EXT_LUT_PACK         0x7f15  /* SD pack selector */
#define PROC_ID_EXT_LUT_HI           0x7f16  /* V1.40: LUT highlight axis */
#define PROC_ID_EXT_LUT_SH           0x7f17  /* V1.40: LUT shadow axis */
#define PROC_ID_EXT_PERF_FIX         0x7f18  /* V1.40: UI 60 fps toggle */
/* V1.50: live-view LUT sidebar (a7r3_lut_view) */
#define PROC_ID_EXT_LUTVIEW_OPEN     0x7f19
#define PROC_ID_EXT_LUTVIEW_KEY      0x7f1a
#define PROC_ID_EXT_LUTVIEW_SIDE     0x7f1b
#define PROC_ID_EXT_LUTVIEW_S1       0x7f1c
#define PROC_ID_EXT_BULB14           0x7f1d  /* V1.50: 14-bit BULB RAW */
#define PROC_ID_EXT_STAPLE           0x7f1e  /* STAPLE 追踪 AF */
#define PROC_ID_EXT_VERSION          0x7f1f  /* V1.73: read-only plugin version row */
#define PROC_ID_EXT_WIFI5G           0x7f21  /* V1.77: 5GHz Wi-Fi channel selector */
#define PROC_ID_EXT_FB_SUBMENU       0x7f22  /* V1.78: focus bracket sub-menu */
#define PROC_ID_EXT_FB_START         0x7f23
#define PROC_ID_EXT_FB_SHOTS         0x7f24
#define PROC_ID_EXT_FB_STEP          0x7f25
#define PROC_ID_EXT_FB_DIR           0x7f26
#define PROC_ID_EXT_FB_GROUP         0x7f27
#define PROC_ID_EXT_FB_RETURN        0x7f28
#define PROC_ID_EXT_MAX              0x7f28

/* Custom synthetic string resource IDs */
#define STR_SYN_BASE              0x7f010000u
/* Upper bound (exclusive) of the window tab7_text_setstr_hook() intercepts.
 * V1.78 shipped 0x220..0x25b while this bound was still 0x1ff, so every focus
 * bracket string fell through to the firmware, which has no such resource ->
 * the row rendered with an EMPTY title (no crash, no log).  Keep this >= the
 * highest id below, and _Static_assert guards it at compile time. */
#define STR_SYN_END               0x7f010400u
#define STR_SYN_TAB_TITLE         0x7f010001u
#define STR_SYN_EV_SHIELD_T       0x7f010002u
#define STR_SYN_EV_SHIELD_G       0x7f010003u
#define STR_SYN_DUAL_HUD_T        0x7f010004u
#define STR_SYN_DUAL_HUD_G        0x7f010005u
#define STR_SYN_PB_FOCUS_T        0x7f010006u
#define STR_SYN_PB_FOCUS_G        0x7f010007u
#define STR_SYN_SFX_EN_T          0x7f010008u
#define STR_SYN_SFX_EN_G          0x7f010009u
#define STR_SYN_SFX_VOL_T         0x7f01000au
#define STR_SYN_SFX_VOL_G         0x7f01000bu
#define STR_SYN_SFX_PREV_T        0x7f01000cu
#define STR_SYN_SFX_PREV_G        0x7f01000du
#define STR_SYN_SFX_SEL_T         0x7f01000eu
#define STR_SYN_SFX_SEL_G         0x7f01000fu
#define STR_SYN_SFX_SCAN_T        0x7f010010u
#define STR_SYN_SFX_SCAN_G        0x7f010011u
#define STR_SYN_RESET_T           0x7f010012u
#define STR_SYN_RESET_G           0x7f010013u
#define STR_SYN_VOL_LOW           0x7f010014u
#define STR_SYN_VOL_MID           0x7f010015u
#define STR_SYN_VOL_HIGH          0x7f010016u
#define STR_SYN_TOUCH_T           0x7f010017u
#define STR_SYN_TOUCH_G           0x7f010018u
#define STR_SYN_SFX_MODE_OFF      0x7f010019u
#define STR_SYN_SFX_MODE_MECH     0x7f01001au
#define STR_SYN_SFX_MODE_ESHUT    0x7f01001bu
#define STR_SYN_SFX_MODE_BOTH     0x7f01001cu
#define STR_SYN_SFX_SCAN_DONE     0x7f01001du
#define STR_SYN_SFX_SCAN_OK       0x7f01001eu
#define STR_SYN_PB_SMALL          0x7f01001fu
#define STR_SYN_PB_LARGE          0x7f010020u
#define STR_SYN_MASK_T            0x7f010021u
#define STR_SYN_MASK_G            0x7f010022u
#define STR_SYN_MASK_11           0x7f010023u
#define STR_SYN_MASK_235          0x7f010024u
#define STR_SYN_MASK_43           0x7f010025u
#define STR_SYN_MASK_STYLE_T      0x7f010026u
#define STR_SYN_MASK_STYLE_G      0x7f010027u
#define STR_SYN_MASK_STYLE_SEMI   0x7f010028u
#define STR_SYN_MASK_STYLE_SOLID  0x7f010029u
#define STR_SYN_MASK_STYLE_LINE   0x7f01002au
#define STR_SYN_LUT_SEL_T         0x7f01002bu
#define STR_SYN_LUT_SEL_G         0x7f01002cu
#define STR_SYN_LUT_STR_T         0x7f01002du
#define STR_SYN_LUT_STR_G         0x7f01002eu
#define STR_SYN_LUT_CON_T         0x7f01002fu
#define STR_SYN_LUT_CON_G         0x7f010030u
#define STR_SYN_LUT_SAT_T         0x7f010031u
#define STR_SYN_LUT_SAT_G         0x7f010032u
#define STR_SYN_LUT_FADE_T        0x7f010033u
#define STR_SYN_LUT_FADE_G        0x7f010034u
#define STR_SYN_LUT_SCAN_T        0x7f010035u
#define STR_SYN_LUT_SCAN_G        0x7f010036u
#define STR_SYN_LUT_SCAN_DONE     0x7f010037u
#define STR_SYN_LUT_SCAN_OK       0x7f010038u
#define STR_SYN_SFX_SUB_T         0x7f010039u /* A7R3A: sub-menu titles */
#define STR_SYN_SFX_SUB_G         0x7f01003au
#define STR_SYN_LUT_SUB_T         0x7f01003bu
#define STR_SYN_LUT_SUB_G         0x7f01003cu
#define STR_SYN_LUT_STR_BASE      0x7f010180u /* 20 items: 10%..200% (V1.50) */
#define STR_SYN_LUT_LVL_BASE      0x7f010050u /* 13 items: -6..+6 (all level axes) */
#define STR_SYN_LUT_FADE_BASE     0x7f010060u /* 10 items: 0..9 */
#define STR_SYN_SFX_ITEM_BASE     0x7f010080u /* up to 17 SFX items */
#define STR_SYN_LUT_ITEM_BASE     0x7f010100u /* 64 LUT rows: 0x100..0x140 is taken */
#define STR_SYN_LUT_PACK_T        0x7f0101a0u /* "SD 卡 LUT 包" */
#define STR_SYN_LUT_PACK_G        0x7f0101a1u
#define STR_SYN_LUT_PACK_BASE     0x7f0101a8u /* 0 = 全部, 1..8 = pack names */
/* V1.40: highlight / shadow axes, the UI 60 fps switch and the reset
 * confirmation.
 * WARNING: 0x7f010100..0x140 is the LUT row block (A7R3_LUT_MAX_TOTAL = 65).
 * An id inside that block resolves to a look name, so a *title* placed there
 * renders blank (that is exactly why 高光 lost its title in the first V1.40
 * build).  Keep every new id in 0x146..0x19f. */
#define STR_SYN_LUT_HI_T          0x7f010150u
#define STR_SYN_LUT_HI_G          0x7f010151u
#define STR_SYN_LUT_SH_T          0x7f010152u
#define STR_SYN_LUT_SH_G          0x7f010153u
#define STR_SYN_PERF_T            0x7f010154u
#define STR_SYN_PERF_G            0x7f010155u
#define STR_SYN_RESET_NO          0x7f010156u /* 取消 */
#define STR_SYN_RESET_OK          0x7f010157u /* 确定恢复全部默认 */

/* V1.50: 14-bit BULB RAW */
#define STR_SYN_BULB_T            0x7f010158u
#define STR_SYN_BULB_G            0x7f010159u

/* STAPLE 追踪 AF */
#define STR_SYN_STAPLE_T          0x7f01015au
#define STR_SYN_STAPLE_G          0x7f01015bu

/* V1.50: live-view LUT sidebar rows (keep clear of 0x100..0x140 and 0x1a0+) */
#define STR_SYN_LUTVIEW_OPEN_T    0x7f010160u
#define STR_SYN_LUTVIEW_OPEN_G    0x7f010161u
#define STR_SYN_LUTVIEW_KEY_T     0x7f010162u
#define STR_SYN_LUTVIEW_KEY_G     0x7f010163u
#define STR_SYN_LUTVIEW_SIDE_T    0x7f010164u
#define STR_SYN_LUTVIEW_SIDE_G    0x7f010165u
#define STR_SYN_LUTVIEW_S1_T      0x7f010166u
#define STR_SYN_LUTVIEW_S1_G      0x7f010167u
#define STR_SYN_LUTVIEW_KEY_BASE  0x7f010168u /* 7 items */
#define STR_SYN_LUTVIEW_SIDE_BASE 0x7f010170u /* 2 items */

/* V1.73: read-only plugin version row (0x172..0x19f is free; keep clear of the
 * LUT row block at 0x100..0x140 and of 0x1a0+). */
#define STR_SYN_VER_T             0x7f010172u
#define STR_SYN_VER_G             0x7f010173u

/* V1.77: 5GHz Wi-Fi row.  0x174 is free again (V1.76 removed the Fn-touch row);
 * 0x180..0x193 is the LUT strength block and 0x1a0..0x1b0 the LUT pack block,
 * so take the contiguous window 0x175..0x17b. */
#define STR_SYN_WIFI5G_T          0x7f010175u
#define STR_SYN_WIFI5G_G          0x7f010176u
#define STR_SYN_WIFI5G_AUTO       0x7f010177u  /* 自动 */
#define STR_SYN_WIFI5G_CH36       0x7f010178u
#define STR_SYN_WIFI5G_CH44       0x7f010179u
#define STR_SYN_WIFI5G_CH149      0x7f01017au
#define STR_SYN_WIFI5G_CH161      0x7f01017bu

/* V1.78: 包围对焦（照上游 0x220..0x25b 原块；本仓到 0x1b0 为止都空着，
 * 0x200 以上整段未用，所以沿用上游编号，方便与上游对照。 */
#define STR_SYN_FB_SUB_T          0x7f010220u
#define STR_SYN_FB_SUB_G          0x7f010221u
#define STR_SYN_FB_START_T        0x7f010222u
#define STR_SYN_FB_START_G        0x7f010223u
#define STR_SYN_FB_SHOTS_T        0x7f010224u
#define STR_SYN_FB_SHOTS_G        0x7f010225u
#define STR_SYN_FB_STEP_T         0x7f010226u
#define STR_SYN_FB_STEP_G         0x7f010227u
#define STR_SYN_FB_DIR_T          0x7f010228u
#define STR_SYN_FB_DIR_G          0x7f010229u
#define STR_SYN_FB_DIR_FAR        0x7f01022au
#define STR_SYN_FB_DIR_NEAR       0x7f01022bu
#define STR_SYN_FB_RET_T          0x7f01022eu
#define STR_SYN_FB_RET_G          0x7f01022fu
#define STR_SYN_FB_SHOTS_BASE     0x7f010230u /* 8 items: 3..99 */
#define STR_SYN_FB_STEP_BASE      0x7f010240u /* 10 items: 1..10 */
#define STR_SYN_FB_GRP_T          0x7f01025au
#define STR_SYN_FB_GRP_G          0x7f01025bu

/* Compile-time guard against the V1.78 bug: an id outside STR_SYN_END is not
 * translated and the row renders with an empty title (silently). */
_Static_assert(STR_SYN_FB_GRP_G < STR_SYN_END, "focus bracket strings outside STR_SYN_END");
_Static_assert(STR_SYN_FB_SHOTS_BASE + A7R3_FB_SHOTS_COUNT <= STR_SYN_END, "fb shots labels outside STR_SYN_END");
_Static_assert(STR_SYN_FB_STEP_BASE + A7R3_FB_STEP_COUNT <= STR_SYN_END, "fb step labels outside STR_SYN_END");
_Static_assert(STR_SYN_WIFI5G_CH161 < STR_SYN_END, "wifi5g strings outside STR_SYN_END");
_Static_assert(STR_SYN_LUT_PACK_BASE + A7R3_LUT_MAX_PACKS + 1u <= STR_SYN_END, "lut pack labels outside STR_SYN_END");

/* Shown by that row; keep in sync with VERSION.txt. */
#define A7R3A_BUILD_VERSION       "V1.79"

/* Exact 40-byte A7R3 CmnViewSettingNode layout */
struct cmn_setting_prop_rec {
    int32_t key;
    int32_t kind;
    uint32_t value;
};

struct cmn_setting_props {
    const struct cmn_setting_prop_rec *recs;
    int count;
};

struct cmn_setting_node {
    unsigned vptr;
    void **children;
    int count;
    const struct cmn_setting_props *properties;
    void *parent;
    int depth;
    int selected;
    int selectable;
    int physical;
    unsigned state;
};

typedef int  (*mlt_update_fn)(void *self);
typedef void (*mlt_place_wgt_fn)(void *self, void *widget, const int16_t rect[4], int visible);
typedef int  (*mlt_get_row_cnt_fn)(void *self, int cat, int page);
typedef void (*gen_icon_set_img_fn)(void *icon, unsigned res_id, int flag);
typedef void (*gen_icon_set_bool_fn)(void *icon, int flag);
typedef void (*res_get_img_size_fn)(unsigned res_id, uint16_t *out_w, uint16_t *out_h);
typedef void (*text_setstr_id_fn)(void *sprite, unsigned res_id);
typedef void (*text_setstr_cstr_fn)(void *sprite, const char *utf8);
typedef int  (*popup_open_fn)(void *popup, void *open_info, void *node);

typedef int (*mgr_get_value_fn)(void *mgr, int proc_id, int *out_val);
typedef int (*mgr_set_value_fn)(void *mgr, int proc_id, int val);
typedef int (*mgr_query_fn)(void *mgr, int proc_id);
typedef int (*mgr_query_val_fn)(void *mgr, int proc_id, int val);
typedef int (*mgr_exec_fn)(void *mgr, int proc_id);

/* Hook state */
static int g_tab7_installed;
static unsigned long g_vu2_base;
static unsigned long g_obj_base;

static struct cmn_setting_node *g_root_node;
static void **g_orig_root_children;
static int g_orig_root_count;
static void *g_root_children7[7];

static volatile unsigned long *g_mlt_update_slot;
static unsigned long g_orig_mlt_update;
static mlt_update_fn g_real_mlt_update;
static mlt_place_wgt_fn g_mlt_place_wgt;
static mlt_get_row_cnt_fn g_mlt_get_row_cnt;
static gen_icon_set_bool_fn g_icon_set_scaling;
static gen_icon_set_bool_fn g_icon_set_filter;
static uint16_t g_tab7_fg_w;
static uint16_t g_tab7_fg_h;

static unsigned long g_mgr_vt_raw[PROC_MGR_VT_COPY_WORDS];
static volatile unsigned long *g_mgr_vptr_slot;
static unsigned long g_orig_mgr_vptr;
static mgr_get_value_fn g_real_get_value;
static mgr_set_value_fn g_real_set_value;
static mgr_query_fn     g_real_is_grayout;
static mgr_query_val_fn g_real_is_grayout_val;
static mgr_query_fn     g_real_is_disable;
static mgr_query_val_fn g_real_is_disable_val;
static mgr_exec_fn      g_real_exec;

static volatile unsigned long *g_text_setstr_got;
static unsigned long g_orig_text_setstr_got;
static text_setstr_id_fn g_real_text_setstr_id;
static text_setstr_cstr_fn g_real_text_setstr_cstr;

static volatile unsigned long *g_popup_open_got;
static unsigned long g_orig_popup_open_got;
static popup_open_fn g_real_popup_open;
static volatile int g_scan_popup_opening;
static char g_scan_popup_msg[64];
static char g_scan_row_msg[32];
static char g_lut_scan_popup_msg[64];
static char g_lut_scan_row_msg[32];
/* V1.73: plugin version row (title / status line) */
static char g_ver_title[40];
static char g_ver_guide[96];

static volatile unsigned g_mlt_hits;
static volatile unsigned g_mgr_hits;
static volatile unsigned g_text_hits;
static unsigned g_last_mlt_hits;
static unsigned g_last_mgr_hits;
static unsigned g_last_text_hits;

/* =========================================================================
 * Custom CmnViewSettingNode Tree for Tab 6 (2 Pages, 9 Native Setting Items)
 * ========================================================================= */

static const struct cmn_setting_prop_rec g_tab7_recs[] = {
    { 0x00, 0, 0xffffffffu },
    { 0x02, 0, SONY_TAB7_FG_ICON }, /* Foreground white icon overlay (paired with 0x0205d9b5/b7/b4) */
    { 0x06, 0, 0xffffffffu },
    { 0x13, 1, 2u },                /* Tab theme group */
    { 0x1d, 0, SONY_TAB7_BG_NORM }, /* Sony unused 7th tab background normal */
    { 0x1e, 0, 0x0205d9b7u },       /* Sony unused 7th tab background active */
    { 0x1f, 0, 0x0205d9b4u },       /* Sony unused 7th tab background highlight */
};
static const struct cmn_setting_props g_tab7_props = { g_tab7_recs, 7 };

static const struct cmn_setting_prop_rec g_page1_recs[] = {
    { 0x00, 0, STR_SYN_TAB_TITLE },
    { 0x06, 0, STR_SYN_TAB_TITLE },
    { 0x0b, 1, 1u },
};
static const struct cmn_setting_props g_page1_props = { g_page1_recs, 3 };

static const struct cmn_setting_prop_rec g_page2_recs[] = {
    { 0x00, 0, STR_SYN_TAB_TITLE },
    { 0x06, 0, STR_SYN_TAB_TITLE },
    { 0x0b, 1, 2u },
};
static const struct cmn_setting_props g_page2_props = { g_page2_recs, 3 };

static const struct cmn_setting_prop_rec g_page3_recs[] = {
    { 0x00, 0, STR_SYN_TAB_TITLE },
    { 0x06, 0, STR_SYN_TAB_TITLE },
    { 0x0b, 1, 3u },
};
static const struct cmn_setting_props g_page3_props = { g_page3_recs, 3 };

/* A7R3A: sub-menu page. The firmware renders a style-3 item as a native
 * PAS_MenuListCategorizedItem and lists this page's children. */
static const struct cmn_setting_prop_rec g_subpage_recs[] = {
    { 0x0b, 1, 2u },
};
static const struct cmn_setting_props g_subpage_props = { g_subpage_recs, 1 };

#define DECL_TOGGLE_ITEM(TAG, STR_T, STR_G, PROC_ID) \
    static const struct cmn_setting_prop_rec TAG##_recs[] = { \
        { 0x00, 0, (STR_T) }, \
        { 0x06, 0, (STR_G) }, \
        { 0x0b, 1, 2u }, \
        { 0x0c, 1, 0u }, /* style 0: level-2 option list popup */ \
        { 0x0e, 1, (uint32_t)(PROC_ID) }, \
        { 0x20, 1, 0u }, \
    }; \
    static const struct cmn_setting_props TAG##_props = { TAG##_recs, 6 };

#define DECL_EXEC_ITEM(TAG, STR_T, STR_G, PROC_ID) \
    static const struct cmn_setting_prop_rec TAG##_recs[] = { \
        { 0x00, 0, (STR_T) }, \
        { 0x06, 0, (STR_G) }, \
        { 0x0b, 1, 2u }, \
        { 0x0c, 1, 4u }, /* style 4: direct action item */ \
        { 0x0e, 1, (uint32_t)(PROC_ID) }, \
        { 0x20, 1, 0u }, \
    }; \
    static const struct cmn_setting_props TAG##_props = { TAG##_recs, 6 };

/* A7R3A: style 3 = native PAS_MenuListCategorizedItem. The child list is the
 * single page node whose children are the sub-menu rows. */
#define DECL_SUBMENU_ITEM(TAG, STR_T, STR_G, PROC_ID) \
    static const struct cmn_setting_prop_rec TAG##_recs[] = { \
        { 0x00, 0, (STR_T) }, \
        { 0x06, 0, (STR_G) }, \
        { 0x0b, 1, 0u }, \
        { 0x0c, 1, 3u }, /* style 3: categorized sub-menu */ \
        { 0x0e, 1, (uint32_t)(PROC_ID) }, \
    }; \
    static const struct cmn_setting_props TAG##_props = { TAG##_recs, 5 };

DECL_TOGGLE_ITEM(g_p1_ev,   STR_SYN_EV_SHIELD_T, STR_SYN_EV_SHIELD_G, PROC_ID_EXT_EV_SHIELD)
DECL_TOGGLE_ITEM(g_p1_dual, STR_SYN_DUAL_HUD_T,  STR_SYN_DUAL_HUD_G,  PROC_ID_EXT_DUAL_HUD)
DECL_TOGGLE_ITEM(g_p1_pb,   STR_SYN_PB_FOCUS_T,  STR_SYN_PB_FOCUS_G,  PROC_ID_EXT_PB_FOCUS)
DECL_TOGGLE_ITEM(g_p1_tch,  STR_SYN_TOUCH_T,     STR_SYN_TOUCH_G,     PROC_ID_EXT_MENU_TOUCH)
DECL_TOGGLE_ITEM(g_p1_perf, STR_SYN_PERF_T,      STR_SYN_PERF_G,      PROC_ID_EXT_PERF_FIX)
DECL_TOGGLE_ITEM(g_p1_bulb, STR_SYN_BULB_T,      STR_SYN_BULB_G,      PROC_ID_EXT_BULB14)
DECL_TOGGLE_ITEM(g_p2_staple, STR_SYN_STAPLE_T,  STR_SYN_STAPLE_G,    PROC_ID_EXT_STAPLE)
DECL_TOGGLE_ITEM(g_p1_sfx,  STR_SYN_SFX_EN_T,    STR_SYN_SFX_EN_G,    PROC_ID_EXT_SFX_ENABLE)
DECL_TOGGLE_ITEM(g_p1_vol,  STR_SYN_SFX_VOL_T,   STR_SYN_SFX_VOL_G,   PROC_ID_EXT_SFX_VOL)

DECL_TOGGLE_ITEM(g_p2_sel,  STR_SYN_SFX_SEL_T,   STR_SYN_SFX_SEL_G,   PROC_ID_EXT_SFX_SELECT)
DECL_EXEC_ITEM  (g_p2_prv,  STR_SYN_SFX_PREV_T,  STR_SYN_SFX_PREV_G,  PROC_ID_EXT_SFX_PREVIEW)
DECL_TOGGLE_ITEM(g_p2_scan,   STR_SYN_SFX_SCAN_T,   STR_SYN_SFX_SCAN_G,   PROC_ID_EXT_SFX_RESCAN)
DECL_TOGGLE_ITEM(g_p2_mask,   STR_SYN_MASK_T,       STR_SYN_MASK_G,       PROC_ID_EXT_FRAME_MASK)
DECL_TOGGLE_ITEM(g_p2_mstyle, STR_SYN_MASK_STYLE_T, STR_SYN_MASK_STYLE_G, PROC_ID_EXT_FRAME_MASK_STYLE)
/* V1.40: 恢复全部默认 -> style 0 选项弹窗（取消 / 确定恢复），防误触 */
DECL_TOGGLE_ITEM(g_p2_rst,    STR_SYN_RESET_T,      STR_SYN_RESET_G,      PROC_ID_EXT_RESET_ALL)
/* V1.73: read-only version row.  Style 4 = exec action item, but the exec hook
 * has a `default: return 1;` for extension ids, so pressing it does nothing
 * except log SDK_TAB7_EXEC. */
DECL_EXEC_ITEM  (g_p2_ver,    STR_SYN_VER_T,        STR_SYN_VER_G,        PROC_ID_EXT_VERSION)
/* V1.77: 5GHz Wi-Fi channel selector (upstream v3.10 a7r3_wifi5g). */
DECL_TOGGLE_ITEM(g_p2_wifi5g, STR_SYN_WIFI5G_T,     STR_SYN_WIFI5G_G,     PROC_ID_EXT_WIFI5G)

/* V1.78: 包围对焦 sub-menu (row + 1 page of 6) */
DECL_SUBMENU_ITEM(g_sub_fb_root, STR_SYN_FB_SUB_T, STR_SYN_FB_SUB_G, PROC_ID_EXT_FB_SUBMENU)
DECL_EXEC_ITEM  (g_fb_start,  STR_SYN_FB_START_T, STR_SYN_FB_START_G, PROC_ID_EXT_FB_START)
DECL_TOGGLE_ITEM(g_fb_shots,  STR_SYN_FB_SHOTS_T, STR_SYN_FB_SHOTS_G, PROC_ID_EXT_FB_SHOTS)
DECL_TOGGLE_ITEM(g_fb_step,   STR_SYN_FB_STEP_T,  STR_SYN_FB_STEP_G,  PROC_ID_EXT_FB_STEP)
DECL_TOGGLE_ITEM(g_fb_dir,    STR_SYN_FB_DIR_T,   STR_SYN_FB_DIR_G,   PROC_ID_EXT_FB_DIR)
DECL_TOGGLE_ITEM(g_fb_grp,    STR_SYN_FB_GRP_T,   STR_SYN_FB_GRP_G,   PROC_ID_EXT_FB_GROUP)
DECL_TOGGLE_ITEM(g_fb_ret,    STR_SYN_FB_RET_T,   STR_SYN_FB_RET_G,   PROC_ID_EXT_FB_RETURN)

/* A7R3A: style-3 sub-menu roots (native PAS_MenuListCategorizedItem). */
DECL_SUBMENU_ITEM(g_sub_sfx_root, STR_SYN_SFX_SUB_T, STR_SYN_SFX_SUB_G, PROC_ID_EXT_SFX_SUBMENU)
DECL_SUBMENU_ITEM(g_sub_lut_root, STR_SYN_LUT_SUB_T, STR_SYN_LUT_SUB_G, PROC_ID_EXT_LUT_SUBMENU)

DECL_TOGGLE_ITEM(g_p3_lut_pack, STR_SYN_LUT_PACK_T, STR_SYN_LUT_PACK_G, PROC_ID_EXT_LUT_PACK)
DECL_TOGGLE_ITEM(g_p3_lut_sel,  STR_SYN_LUT_SEL_T,  STR_SYN_LUT_SEL_G,  PROC_ID_EXT_LUT_SELECT)
DECL_TOGGLE_ITEM(g_p3_lut_str,  STR_SYN_LUT_STR_T,  STR_SYN_LUT_STR_G,  PROC_ID_EXT_LUT_STRENGTH)
DECL_TOGGLE_ITEM(g_p3_lut_con,  STR_SYN_LUT_CON_T,  STR_SYN_LUT_CON_G,  PROC_ID_EXT_LUT_CONTRAST)
DECL_TOGGLE_ITEM(g_p3_lut_sat,  STR_SYN_LUT_SAT_T,  STR_SYN_LUT_SAT_G,  PROC_ID_EXT_LUT_SAT)
DECL_TOGGLE_ITEM(g_p3_lut_hi,   STR_SYN_LUT_HI_T,   STR_SYN_LUT_HI_G,   PROC_ID_EXT_LUT_HI)
DECL_TOGGLE_ITEM(g_p3_lut_sh,   STR_SYN_LUT_SH_T,   STR_SYN_LUT_SH_G,   PROC_ID_EXT_LUT_SH)
DECL_TOGGLE_ITEM(g_p3_lut_fade, STR_SYN_LUT_FADE_T, STR_SYN_LUT_FADE_G, PROC_ID_EXT_LUT_FADE)
DECL_TOGGLE_ITEM(g_p3_lut_scan, STR_SYN_LUT_SCAN_T, STR_SYN_LUT_SCAN_G, PROC_ID_EXT_LUT_RESCAN)

/* V1.50: live-view LUT sidebar rows (sub-menu page 1) */
DECL_EXEC_ITEM  (g_lutv_open, STR_SYN_LUTVIEW_OPEN_T, STR_SYN_LUTVIEW_OPEN_G, PROC_ID_EXT_LUTVIEW_OPEN)
DECL_TOGGLE_ITEM(g_lutv_key,  STR_SYN_LUTVIEW_KEY_T,  STR_SYN_LUTVIEW_KEY_G,  PROC_ID_EXT_LUTVIEW_KEY)
DECL_TOGGLE_ITEM(g_lutv_side, STR_SYN_LUTVIEW_SIDE_T, STR_SYN_LUTVIEW_SIDE_G, PROC_ID_EXT_LUTVIEW_SIDE)
DECL_TOGGLE_ITEM(g_lutv_s1,   STR_SYN_LUTVIEW_S1_T,   STR_SYN_LUTVIEW_S1_G,   PROC_ID_EXT_LUTVIEW_S1)

#define DECL_OPT_REC(TAG, STR_T, STR_G, ICON, STAT, VAL) \
    static const struct cmn_setting_prop_rec TAG##_recs[] = { \
        { 0x00, 0, (STR_T) }, \
        { 0x01, 0, (ICON) }, \
        { 0x05, 0, (STAT) }, \
        { 0x06, 0, (STR_G) }, \
        { 0x0b, 1, 0u }, \
        { 0x0c, 1, 1u }, \
        { 0x0f, 1, (uint32_t)(VAL) }, \
        { 0x10, 1, (uint32_t)(VAL) }, \
    }; \
    static const struct cmn_setting_props TAG##_props = { TAG##_recs, 8 };

/* Shared ON/OFF option children for binary toggles */
DECL_OPT_REC(g_opt_on_ev,   SONY_STR_ON,  STR_SYN_EV_SHIELD_G, SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_ev,  SONY_STR_OFF, STR_SYN_EV_SHIELD_G, SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_on_dh,   SONY_STR_ON,  STR_SYN_DUAL_HUD_G,  SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_dh,  SONY_STR_OFF, STR_SYN_DUAL_HUD_G,  SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_on_tch,  SONY_STR_ON,  STR_SYN_TOUCH_G,     SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_tch, SONY_STR_OFF, STR_SYN_TOUCH_G,     SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_on_perf,  SONY_STR_ON,  STR_SYN_PERF_G,      SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_perf, SONY_STR_OFF, STR_SYN_PERF_G,      SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_on_bulb,  SONY_STR_ON,  STR_SYN_BULB_G,      SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_bulb, SONY_STR_OFF, STR_SYN_BULB_G,      SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_on_staple,  SONY_STR_ON,  STR_SYN_STAPLE_G,  SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_staple, SONY_STR_OFF, STR_SYN_STAPLE_G,  SONY_ICON_OFF, SONY_STAT_OFF, 1u)
/* 恢复全部默认的确认弹窗：0 = 取消（默认光标位），1 = 执行 */
DECL_OPT_REC(g_opt_reset_no, STR_SYN_RESET_NO, STR_SYN_RESET_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_reset_ok, STR_SYN_RESET_OK, STR_SYN_RESET_G, 0u, 0u, 1u)
/* Live-view sidebar: half-press shutter exits the panel (0 = on, 1 = off) */
DECL_OPT_REC(g_opt_on_lutv_s1,  SONY_STR_ON,  STR_SYN_LUTVIEW_S1_G, SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_lutv_s1, SONY_STR_OFF, STR_SYN_LUTVIEW_S1_G, SONY_ICON_OFF, SONY_STAT_OFF, 1u)

/* Playback focus reticle style options (0=Off, 1=Small, 2=Large) */
DECL_OPT_REC(g_opt_pb_m0, STR_SYN_SFX_MODE_OFF, STR_SYN_PB_FOCUS_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_pb_m1, STR_SYN_PB_SMALL,     STR_SYN_PB_FOCUS_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_pb_m2, STR_SYN_PB_LARGE,     STR_SYN_PB_FOCUS_G, 0u, 0u, 2u)

/* Live-view framing mask options (0=Off, 1=4:3, 2=1:1, 3=2.35:1) */
DECL_OPT_REC(g_opt_mask_m0, STR_SYN_SFX_MODE_OFF, STR_SYN_MASK_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_mask_m1, STR_SYN_MASK_43,      STR_SYN_MASK_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_mask_m2, STR_SYN_MASK_11,      STR_SYN_MASK_G, 0u, 0u, 2u)
DECL_OPT_REC(g_opt_mask_m3, STR_SYN_MASK_235,     STR_SYN_MASK_G, 0u, 0u, 3u)

/* V1.77: 5GHz Wi-Fi (0=关闭, 1=自动, 2/3/4/5 = 信道 36/44/149/161) */
DECL_OPT_REC(g_opt_wifi5g_m0, STR_SYN_SFX_MODE_OFF, STR_SYN_WIFI5G_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_wifi5g_m1, STR_SYN_WIFI5G_AUTO,  STR_SYN_WIFI5G_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_wifi5g_m2, STR_SYN_WIFI5G_CH36,  STR_SYN_WIFI5G_G, 0u, 0u, 2u)
DECL_OPT_REC(g_opt_wifi5g_m3, STR_SYN_WIFI5G_CH44,  STR_SYN_WIFI5G_G, 0u, 0u, 3u)
DECL_OPT_REC(g_opt_wifi5g_m4, STR_SYN_WIFI5G_CH149, STR_SYN_WIFI5G_G, 0u, 0u, 4u)
DECL_OPT_REC(g_opt_wifi5g_m5, STR_SYN_WIFI5G_CH161, STR_SYN_WIFI5G_G, 0u, 0u, 5u)

/* V1.78: 包围对焦 direction / group / return options */
DECL_OPT_REC(g_opt_fb_dir_far,  STR_SYN_FB_DIR_FAR, STR_SYN_FB_DIR_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_fb_dir_near, STR_SYN_FB_DIR_NEAR, STR_SYN_FB_DIR_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_on_fb_grp,   SONY_STR_ON,  STR_SYN_FB_GRP_G, SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_fb_grp,  SONY_STR_OFF, STR_SYN_FB_GRP_G, SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_on_fb_ret,   SONY_STR_ON,  STR_SYN_FB_RET_G, SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_fb_ret,  SONY_STR_OFF, STR_SYN_FB_RET_G, SONY_ICON_OFF, SONY_STAT_OFF, 1u)

/* Live-view framing mask display style options (0=Semi, 1=Solid, 2=Line) */
DECL_OPT_REC(g_opt_mstyle_m0, STR_SYN_MASK_STYLE_SEMI,  STR_SYN_MASK_STYLE_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_mstyle_m1, STR_SYN_MASK_STYLE_SOLID, STR_SYN_MASK_STYLE_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_mstyle_m2, STR_SYN_MASK_STYLE_LINE,  STR_SYN_MASK_STYLE_G, 0u, 0u, 2u)

/* Shutter SFX mode options (0=Off, 1=Mech, 2=EShut, 3=Both) */
DECL_OPT_REC(g_opt_sfx_m0, STR_SYN_SFX_MODE_OFF,   STR_SYN_SFX_EN_G, 0u, 0u, A7R3_SFX_MODE_OFF)
DECL_OPT_REC(g_opt_sfx_m1, STR_SYN_SFX_MODE_MECH,  STR_SYN_SFX_EN_G, 0u, 0u, A7R3_SFX_MODE_MECH)
DECL_OPT_REC(g_opt_sfx_m2, STR_SYN_SFX_MODE_ESHUT, STR_SYN_SFX_EN_G, 0u, 0u, A7R3_SFX_MODE_ESHUT)
DECL_OPT_REC(g_opt_sfx_m3, STR_SYN_SFX_MODE_BOTH,  STR_SYN_SFX_EN_G, 0u, 0u, A7R3_SFX_MODE_BOTH)

/* SD scan completion options (2 children required for ViewSettingMenu Level-2 popup) */
DECL_OPT_REC(g_opt_scan_done,     STR_SYN_SFX_SCAN_DONE, STR_SYN_SFX_SCAN_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_scan_ok,       STR_SYN_SFX_SCAN_OK,   STR_SYN_SFX_SCAN_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_lut_scan_done, STR_SYN_LUT_SCAN_DONE, STR_SYN_LUT_SCAN_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_lut_scan_ok,   STR_SYN_LUT_SCAN_OK,   STR_SYN_LUT_SCAN_G, 0u, 0u, 1u)

/* Volume options (0=Low, 1=Mid, 2=High) */
DECL_OPT_REC(g_opt_vol0, STR_SYN_VOL_LOW,  STR_SYN_SFX_VOL_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_vol1, STR_SYN_VOL_MID,  STR_SYN_SFX_VOL_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_vol2, STR_SYN_VOL_HIGH, STR_SYN_SFX_VOL_G, 0u, 0u, 2u)

/* Sound track dynamic option table (0..16) */
static struct cmn_setting_prop_rec g_sfx_opt_recs[A7R3_SFX_MAX_TOTAL][8];
static struct cmn_setting_props g_sfx_opt_props[A7R3_SFX_MAX_TOTAL];
static struct cmn_setting_node g_sfx_opt_nodes[A7R3_SFX_MAX_TOTAL];
static void *g_sfx_opt_ptrs[A7R3_SFX_MAX_TOTAL];

/* LUT Page 3 dynamic option tables */
static struct cmn_setting_prop_rec g_lut_opt_recs[A7R3_LUT_MAX_TOTAL][8];
static struct cmn_setting_props g_lut_opt_props[A7R3_LUT_MAX_TOTAL];
static struct cmn_setting_node g_lut_opt_nodes[A7R3_LUT_MAX_TOTAL];
static void *g_lut_opt_ptrs[A7R3_LUT_MAX_TOTAL];

/* SD pack selector: 0 = all packs, 1..8 = one pack (names come from the card) */
static struct cmn_setting_prop_rec g_lut_pack_recs[A7R3_LUT_MAX_PACKS + 1][8];
static struct cmn_setting_props g_lut_pack_props[A7R3_LUT_MAX_PACKS + 1];
static struct cmn_setting_node g_lut_pack_nodes[A7R3_LUT_MAX_PACKS + 1];
static void *g_lut_pack_ptrs[A7R3_LUT_MAX_PACKS + 1];

static struct cmn_setting_prop_rec g_lut_str_recs[20][8];
static struct cmn_setting_props g_lut_str_props[20];
static struct cmn_setting_node g_lut_str_nodes[20];
static void *g_lut_str_ptrs[20];

static struct cmn_setting_prop_rec g_lut_con_recs[13][8];
static struct cmn_setting_props g_lut_con_props[13];
static struct cmn_setting_node g_lut_con_nodes[13];
static void *g_lut_con_ptrs[13];

static struct cmn_setting_prop_rec g_lut_sat_recs[13][8];
static struct cmn_setting_props g_lut_sat_props[13];
static struct cmn_setting_node g_lut_sat_nodes[13];
static void *g_lut_sat_ptrs[13];

static struct cmn_setting_prop_rec g_lut_hi_recs[13][8];
static struct cmn_setting_props g_lut_hi_props[13];
static struct cmn_setting_node g_lut_hi_nodes[13];
static void *g_lut_hi_ptrs[13];

static struct cmn_setting_prop_rec g_lut_sh_recs[13][8];
static struct cmn_setting_props g_lut_sh_props[13];
static struct cmn_setting_node g_lut_sh_nodes[13];
static void *g_lut_sh_ptrs[13];

static struct cmn_setting_prop_rec g_lut_fade_recs[10][8];
static struct cmn_setting_props g_lut_fade_props[10];
static struct cmn_setting_node g_lut_fade_nodes[10];
static void *g_lut_fade_ptrs[10];

static struct cmn_setting_node g_opt_nodes_onoff[8];
static void *g_ev_opt_ptrs[2]    = { &g_opt_nodes_onoff[0], &g_opt_nodes_onoff[1] };
static void *g_dh_opt_ptrs[2]    = { &g_opt_nodes_onoff[2], &g_opt_nodes_onoff[3] };
static void *g_tch_opt_ptrs[2]   = { &g_opt_nodes_onoff[4], &g_opt_nodes_onoff[5] };
static void *g_perf_opt_ptrs[2]  = { &g_opt_nodes_onoff[6], &g_opt_nodes_onoff[7] };
static struct cmn_setting_node g_bulb_opt_nodes[2];
static void *g_bulb_opt_ptrs[2] = { &g_bulb_opt_nodes[0], &g_bulb_opt_nodes[1] };
static struct cmn_setting_node g_staple_opt_nodes[2];
static void *g_staple_opt_ptrs[2] = { &g_staple_opt_nodes[0], &g_staple_opt_nodes[1] };
static struct cmn_setting_node g_reset_opt_nodes[2];
static void *g_reset_opt_ptrs[2] = { &g_reset_opt_nodes[0], &g_reset_opt_nodes[1] };

static struct cmn_setting_node g_pb_mode_nodes[3];
static void *g_pb_mode_ptrs[3]   = {
    &g_pb_mode_nodes[0], &g_pb_mode_nodes[1], &g_pb_mode_nodes[2]
};

static struct cmn_setting_node g_mask_mode_nodes[4];
static void *g_mask_mode_ptrs[4] = {
    &g_mask_mode_nodes[0], &g_mask_mode_nodes[1],
    &g_mask_mode_nodes[2], &g_mask_mode_nodes[3]
};

/* V1.77: 5GHz Wi-Fi 六档 */
static struct cmn_setting_node g_wifi5g_nodes[6];
static void *g_wifi5g_ptrs[6] = {
    &g_wifi5g_nodes[0], &g_wifi5g_nodes[1], &g_wifi5g_nodes[2],
    &g_wifi5g_nodes[3], &g_wifi5g_nodes[4], &g_wifi5g_nodes[5]
};

/* V1.78: 包围对焦 option tables + sub-menu (1 page, 6 rows) */
static struct cmn_setting_prop_rec g_fb_shots_opt_recs[A7R3_FB_SHOTS_COUNT][8];
static struct cmn_setting_props g_fb_shots_opt_props[A7R3_FB_SHOTS_COUNT];
static struct cmn_setting_node g_fb_shots_opt_nodes[A7R3_FB_SHOTS_COUNT];
static void *g_fb_shots_ptrs[A7R3_FB_SHOTS_COUNT];

static struct cmn_setting_prop_rec g_fb_step_opt_recs[A7R3_FB_STEP_COUNT][8];
static struct cmn_setting_props g_fb_step_opt_props[A7R3_FB_STEP_COUNT];
static struct cmn_setting_node g_fb_step_opt_nodes[A7R3_FB_STEP_COUNT];
static void *g_fb_step_ptrs[A7R3_FB_STEP_COUNT];

static struct cmn_setting_node g_fb_dir_nodes[2];
static void *g_fb_dir_ptrs[2] = { &g_fb_dir_nodes[0], &g_fb_dir_nodes[1] };
static struct cmn_setting_node g_fb_grp_nodes[2];
static void *g_fb_grp_ptrs[2] = { &g_fb_grp_nodes[0], &g_fb_grp_nodes[1] };
static struct cmn_setting_node g_fb_ret_nodes[2];
static void *g_fb_ret_ptrs[2] = { &g_fb_ret_nodes[0], &g_fb_ret_nodes[1] };

static struct cmn_setting_node g_sub_fb_nodes[6];
static void *g_sub_fb_ptrs[6] = {
    &g_sub_fb_nodes[0], &g_sub_fb_nodes[1], &g_sub_fb_nodes[2],
    &g_sub_fb_nodes[3], &g_sub_fb_nodes[4], &g_sub_fb_nodes[5]
};
static struct cmn_setting_node g_sub_fb_page;
static void *g_sub_fb_page_ptrs[1] = { &g_sub_fb_page };

static struct cmn_setting_node g_mstyle_nodes[3];
static void *g_mstyle_ptrs[3] = {
    &g_mstyle_nodes[0], &g_mstyle_nodes[1], &g_mstyle_nodes[2]
};

static struct cmn_setting_node g_sfx_mode_nodes[4];
static void *g_sfx_mode_ptrs[4]  = {
    &g_sfx_mode_nodes[0], &g_sfx_mode_nodes[1],
    &g_sfx_mode_nodes[2], &g_sfx_mode_nodes[3]
};

static struct cmn_setting_node g_scan_opt_nodes[2];
static void *g_scan_opt_ptrs[2] = { &g_scan_opt_nodes[0], &g_scan_opt_nodes[1] };

static struct cmn_setting_node g_lut_scan_opt_nodes[2];
static void *g_lut_scan_opt_ptrs[2] = { &g_lut_scan_opt_nodes[0], &g_lut_scan_opt_nodes[1] };

static struct cmn_setting_node g_vol_nodes[3];
static void *g_vol_ptrs[3] = { &g_vol_nodes[0], &g_vol_nodes[1], &g_vol_nodes[2] };

/* ---- A7R3A page layout ---------------------------------------------------
 * page 1: EV shield / dual HUD / playback focus / touch / mask / mask style
 * page 2: SFX sub-menu, LUT sub-menu, LUT style, rescan LUT, reset all
 * ------------------------------------------------------------------------- */
static struct cmn_setting_node g_p1_nodes[6];
static void *g_p1_ptrs[6] = {
    &g_p1_nodes[0], &g_p1_nodes[1], &g_p1_nodes[2],
    &g_p1_nodes[3], &g_p1_nodes[4], &g_p1_nodes[5]
};

static struct cmn_setting_node g_p2_nodes[5];
static void *g_p2_ptrs[5] = {
    &g_p2_nodes[0], &g_p2_nodes[1], &g_p2_nodes[2], &g_p2_nodes[3], &g_p2_nodes[4]
};

/* 第 3 页：LUT 四项（子菜单 / SD 卡包 / 风格 / 刷新） */
static struct cmn_setting_node g_p3_nodes[5];
static void *g_p3_ptrs[5] = {
    &g_p3_nodes[0], &g_p3_nodes[1], &g_p3_nodes[2], &g_p3_nodes[3], &g_p3_nodes[4]
};

/* sub-menu rows: SFX (5) and LUT parameters (4) */
static struct cmn_setting_node g_sub_sfx_nodes[5];
static void *g_sub_sfx_ptrs[5] = {
    &g_sub_sfx_nodes[0], &g_sub_sfx_nodes[1], &g_sub_sfx_nodes[2],
    &g_sub_sfx_nodes[3], &g_sub_sfx_nodes[4]
};
static struct cmn_setting_node g_sub_sfx_page;
static void *g_sub_sfx_page_ptrs[1] = { &g_sub_sfx_page };

static struct cmn_setting_node g_sub_lut_nodes[6];
static void *g_sub_lut_ptrs[6] = {
    &g_sub_lut_nodes[0], &g_sub_lut_nodes[1], &g_sub_lut_nodes[2],
    &g_sub_lut_nodes[3], &g_sub_lut_nodes[4], &g_sub_lut_nodes[5]
};
/* V1.50: the LUT sub-menu is 2 pages, matching upstream v3.1:
 *   page 1 = live-view sidebar settings (open / shortcut / side / S1 exit)
 *   page 2 = the six tone/colour parameters */
static struct cmn_setting_node g_sub_lut_p1_nodes[4];
static void *g_sub_lut_p1_ptrs[4] = {
    &g_sub_lut_p1_nodes[0], &g_sub_lut_p1_nodes[1],
    &g_sub_lut_p1_nodes[2], &g_sub_lut_p1_nodes[3]
};
static struct cmn_setting_node g_sub_lut_pages[2];
static void *g_sub_lut_page_ptrs[2] = { &g_sub_lut_pages[0], &g_sub_lut_pages[1] };

/* Option tables for the sidebar settings rows. */
static struct cmn_setting_prop_rec g_lutv_keyopt_recs[7][8];
static struct cmn_setting_props g_lutv_keyopt_props[7];
static struct cmn_setting_node g_lutv_keyopt_nodes[7];
static void *g_lutv_keyopt_ptrs[7];

static struct cmn_setting_prop_rec g_lutv_sideopt_recs[2][8];
static struct cmn_setting_props g_lutv_sideopt_props[2];
static struct cmn_setting_node g_lutv_sideopt_nodes[2];
static void *g_lutv_sideopt_ptrs[2];

static struct cmn_setting_node g_lutv_s1_nodes[2];
static void *g_lutv_s1_ptrs[2] = { &g_lutv_s1_nodes[0], &g_lutv_s1_nodes[1] };

/* stable names used by the popup hook */
#define NODE_SFX_SEL   (&g_sub_sfx_nodes[1])
#define NODE_SFX_SCAN  (&g_sub_sfx_nodes[4])
#define NODE_LUT_PACK  (&g_p3_nodes[1])
#define NODE_LUT_SEL   (&g_p3_nodes[2])
#define NODE_LUT_SCAN  (&g_p3_nodes[3])

static struct cmn_setting_node g_page_nodes[3];
static void *g_tab7_page_ptrs[3] = {
    &g_page_nodes[0], &g_page_nodes[1], &g_page_nodes[2]
};

static struct cmn_setting_node g_tab7_node;

static void zero_node(struct cmn_setting_node *n, unsigned vptr,
                      void **children, int count,
                      const struct cmn_setting_props *props)
{
    n->vptr = vptr;
    n->children = children;
    n->count = count;
    n->properties = props;
    n->parent = NULL;
    n->depth = 0;
    n->selected = -1;
    n->selectable = 1;
    n->physical = -1;
    n->state = 0u;
}

static void init_seq_opt_table(unsigned node_vptr,
                               struct cmn_setting_prop_rec (*recs)[8],
                               struct cmn_setting_props *props,
                               struct cmn_setting_node *nodes,
                               void **ptrs,
                               unsigned count,
                               uint32_t str_base,
                               uint32_t guide_id)
{
    unsigned i;
    for (i = 0u; i < count; i++) {
        uint32_t sid = str_base + i;
        recs[i][0] = (struct cmn_setting_prop_rec){ 0x00, 0, sid };
        recs[i][1] = (struct cmn_setting_prop_rec){ 0x01, 0, 0u };
        recs[i][2] = (struct cmn_setting_prop_rec){ 0x05, 0, 0u };
        recs[i][3] = (struct cmn_setting_prop_rec){ 0x06, 0, guide_id };
        recs[i][4] = (struct cmn_setting_prop_rec){ 0x0b, 1, 0u };
        recs[i][5] = (struct cmn_setting_prop_rec){ 0x0c, 1, 1u };
        recs[i][6] = (struct cmn_setting_prop_rec){ 0x0f, 1, i };
        recs[i][7] = (struct cmn_setting_prop_rec){ 0x10, 1, i };
        props[i].recs = recs[i];
        props[i].count = 8;
        zero_node(&nodes[i], node_vptr, NULL, 0, &props[i]);
        ptrs[i] = &nodes[i];
    }
}

static void build_native_tree_nodes(unsigned node_vptr)
{
    unsigned i;
    static const struct cmn_setting_props *const onoff_props[8] = {
        &g_opt_on_ev_props,  &g_opt_off_ev_props,
        &g_opt_on_dh_props,  &g_opt_off_dh_props,
        &g_opt_on_tch_props, &g_opt_off_tch_props,
        &g_opt_on_perf_props, &g_opt_off_perf_props,
    };

    for (i = 0u; i < 8u; i++)
        zero_node(&g_opt_nodes_onoff[i], node_vptr, NULL, 0, onoff_props[i]);

    zero_node(&g_pb_mode_nodes[0], node_vptr, NULL, 0, &g_opt_pb_m0_props);
    zero_node(&g_pb_mode_nodes[1], node_vptr, NULL, 0, &g_opt_pb_m1_props);
    zero_node(&g_pb_mode_nodes[2], node_vptr, NULL, 0, &g_opt_pb_m2_props);

    zero_node(&g_mask_mode_nodes[0], node_vptr, NULL, 0, &g_opt_mask_m0_props);
    zero_node(&g_mask_mode_nodes[1], node_vptr, NULL, 0, &g_opt_mask_m1_props);
    zero_node(&g_mask_mode_nodes[2], node_vptr, NULL, 0, &g_opt_mask_m2_props);
    zero_node(&g_mask_mode_nodes[3], node_vptr, NULL, 0, &g_opt_mask_m3_props);

    zero_node(&g_wifi5g_nodes[0], node_vptr, NULL, 0, &g_opt_wifi5g_m0_props);
    zero_node(&g_wifi5g_nodes[1], node_vptr, NULL, 0, &g_opt_wifi5g_m1_props);
    zero_node(&g_wifi5g_nodes[2], node_vptr, NULL, 0, &g_opt_wifi5g_m2_props);
    zero_node(&g_wifi5g_nodes[3], node_vptr, NULL, 0, &g_opt_wifi5g_m3_props);
    zero_node(&g_wifi5g_nodes[4], node_vptr, NULL, 0, &g_opt_wifi5g_m4_props);
    zero_node(&g_wifi5g_nodes[5], node_vptr, NULL, 0, &g_opt_wifi5g_m5_props);

    zero_node(&g_mstyle_nodes[0], node_vptr, NULL, 0, &g_opt_mstyle_m0_props);
    zero_node(&g_mstyle_nodes[1], node_vptr, NULL, 0, &g_opt_mstyle_m1_props);
    zero_node(&g_mstyle_nodes[2], node_vptr, NULL, 0, &g_opt_mstyle_m2_props);

    zero_node(&g_sfx_mode_nodes[0], node_vptr, NULL, 0, &g_opt_sfx_m0_props);
    zero_node(&g_sfx_mode_nodes[1], node_vptr, NULL, 0, &g_opt_sfx_m1_props);
    zero_node(&g_sfx_mode_nodes[2], node_vptr, NULL, 0, &g_opt_sfx_m2_props);
    zero_node(&g_sfx_mode_nodes[3], node_vptr, NULL, 0, &g_opt_sfx_m3_props);
    zero_node(&g_scan_opt_nodes[0], node_vptr, NULL, 0, &g_opt_scan_done_props);
    zero_node(&g_scan_opt_nodes[1], node_vptr, NULL, 0, &g_opt_scan_ok_props);
    zero_node(&g_lut_scan_opt_nodes[0], node_vptr, NULL, 0, &g_opt_lut_scan_done_props);
    zero_node(&g_lut_scan_opt_nodes[1], node_vptr, NULL, 0, &g_opt_lut_scan_ok_props);
    zero_node(&g_reset_opt_nodes[0], node_vptr, NULL, 0, &g_opt_reset_no_props);
    zero_node(&g_reset_opt_nodes[1], node_vptr, NULL, 0, &g_opt_reset_ok_props);

    zero_node(&g_vol_nodes[0], node_vptr, NULL, 0, &g_opt_vol0_props);
    zero_node(&g_vol_nodes[1], node_vptr, NULL, 0, &g_opt_vol1_props);
    zero_node(&g_vol_nodes[2], node_vptr, NULL, 0, &g_opt_vol2_props);

    init_seq_opt_table(node_vptr, g_sfx_opt_recs, g_sfx_opt_props,
                       g_sfx_opt_nodes, g_sfx_opt_ptrs,
                       A7R3_SFX_MAX_TOTAL, STR_SYN_SFX_ITEM_BASE, STR_SYN_SFX_SEL_G);
    init_seq_opt_table(node_vptr, g_lut_opt_recs, g_lut_opt_props,
                       g_lut_opt_nodes, g_lut_opt_ptrs,
                       A7R3_LUT_MAX_TOTAL, STR_SYN_LUT_ITEM_BASE, STR_SYN_LUT_SEL_G);
    init_seq_opt_table(node_vptr, g_lut_pack_recs, g_lut_pack_props,
                       g_lut_pack_nodes, g_lut_pack_ptrs,
                       A7R3_LUT_MAX_PACKS + 1, STR_SYN_LUT_PACK_BASE, STR_SYN_LUT_PACK_G);
    init_seq_opt_table(node_vptr, g_lut_str_recs, g_lut_str_props,
                       g_lut_str_nodes, g_lut_str_ptrs,
                       20u, STR_SYN_LUT_STR_BASE, STR_SYN_LUT_STR_G);
    init_seq_opt_table(node_vptr, g_lut_con_recs, g_lut_con_props,
                       g_lut_con_nodes, g_lut_con_ptrs,
                       13u, STR_SYN_LUT_LVL_BASE, STR_SYN_LUT_CON_G);
    init_seq_opt_table(node_vptr, g_lut_sat_recs, g_lut_sat_props,
                       g_lut_sat_nodes, g_lut_sat_ptrs,
                       13u, STR_SYN_LUT_LVL_BASE, STR_SYN_LUT_SAT_G);
    init_seq_opt_table(node_vptr, g_lut_hi_recs, g_lut_hi_props,
                       g_lut_hi_nodes, g_lut_hi_ptrs,
                       13u, STR_SYN_LUT_LVL_BASE, STR_SYN_LUT_HI_G);
    init_seq_opt_table(node_vptr, g_lut_sh_recs, g_lut_sh_props,
                       g_lut_sh_nodes, g_lut_sh_ptrs,
                       13u, STR_SYN_LUT_LVL_BASE, STR_SYN_LUT_SH_G);
    init_seq_opt_table(node_vptr, g_lut_fade_recs, g_lut_fade_props,
                       g_lut_fade_nodes, g_lut_fade_ptrs,
                       10u, STR_SYN_LUT_FADE_BASE, STR_SYN_LUT_FADE_G);
    init_seq_opt_table(node_vptr, g_lutv_keyopt_recs, g_lutv_keyopt_props,
                       g_lutv_keyopt_nodes, g_lutv_keyopt_ptrs,
                       7u, STR_SYN_LUTVIEW_KEY_BASE, STR_SYN_LUTVIEW_KEY_G);
    init_seq_opt_table(node_vptr, g_lutv_sideopt_recs, g_lutv_sideopt_props,
                       g_lutv_sideopt_nodes, g_lutv_sideopt_ptrs,
                       2u, STR_SYN_LUTVIEW_SIDE_BASE, STR_SYN_LUTVIEW_SIDE_G);
    /* V1.78: 包围对焦 张数(8 档) / 步幅(10 档) */
    init_seq_opt_table(node_vptr, g_fb_shots_opt_recs, g_fb_shots_opt_props,
                       g_fb_shots_opt_nodes, g_fb_shots_ptrs,
                       A7R3_FB_SHOTS_COUNT, STR_SYN_FB_SHOTS_BASE, STR_SYN_FB_SHOTS_G);
    init_seq_opt_table(node_vptr, g_fb_step_opt_recs, g_fb_step_opt_props,
                       g_fb_step_opt_nodes, g_fb_step_ptrs,
                       A7R3_FB_STEP_COUNT, STR_SYN_FB_STEP_BASE, STR_SYN_FB_STEP_G);

    /* page 1 */
    zero_node(&g_p1_nodes[0], node_vptr, g_ev_opt_ptrs,     2, &g_p1_ev_props);
    zero_node(&g_p1_nodes[1], node_vptr, g_dh_opt_ptrs,     2, &g_p1_dual_props);
    zero_node(&g_p1_nodes[2], node_vptr, g_pb_mode_ptrs,    3, &g_p1_pb_props);
    zero_node(&g_p1_nodes[3], node_vptr, g_tch_opt_ptrs,    2, &g_p1_tch_props);
    zero_node(&g_p1_nodes[4], node_vptr, g_perf_opt_ptrs,   2, &g_p1_perf_props);
    zero_node(&g_bulb_opt_nodes[0], node_vptr, NULL, 0, &g_opt_on_bulb_props);
    zero_node(&g_bulb_opt_nodes[1], node_vptr, NULL, 0, &g_opt_off_bulb_props);
    zero_node(&g_p1_nodes[5], node_vptr, g_bulb_opt_ptrs,   2, &g_p1_bulb_props);
    /* V1.3: frame mask + mask style are gone until the kernel side exists. */

    /* page 2: 快门音效子菜单 / STAPLE 增强 / 恢复全部默认 */
    zero_node(&g_staple_opt_nodes[0], node_vptr, NULL, 0, &g_opt_on_staple_props);
    zero_node(&g_staple_opt_nodes[1], node_vptr, NULL, 0, &g_opt_off_staple_props);
    zero_node(&g_p2_nodes[0], node_vptr, g_sub_sfx_page_ptrs, 1, &g_sub_sfx_root_props);
    zero_node(&g_p2_nodes[1], node_vptr, g_staple_opt_ptrs, 2, &g_p2_staple_props);
    zero_node(&g_p2_nodes[2], node_vptr, g_wifi5g_ptrs, 6, &g_p2_wifi5g_props);
    zero_node(&g_p2_nodes[3], node_vptr, g_reset_opt_ptrs, 2, &g_p2_rst_props);
    /* V1.73: read-only version row (no child options) */
    zero_node(&g_p2_nodes[4], node_vptr, NULL, 0, &g_p2_ver_props);

    /* page 3: LUT 参数与浮窗子菜单 / SD 卡 LUT 包 / LUT 风格 / 刷新 SD 卡 LUT 包 /
     * V1.78: 包围对焦设置（子菜单） */
    zero_node(&g_p3_nodes[0], node_vptr, g_sub_lut_page_ptrs, 2, &g_sub_lut_root_props);
    zero_node(&g_p3_nodes[1], node_vptr, g_lut_pack_ptrs, A7R3_LUT_MAX_PACKS + 1, &g_p3_lut_pack_props);
    zero_node(&g_p3_nodes[2], node_vptr, g_lut_opt_ptrs, A7R3_LUT_MAX_TOTAL, &g_p3_lut_sel_props);
    zero_node(&g_p3_nodes[3], node_vptr, g_lut_scan_opt_ptrs, 2, &g_p3_lut_scan_props);
    zero_node(&g_p3_nodes[4], node_vptr, g_sub_fb_page_ptrs, 1, &g_sub_fb_root_props);

    /* sub-menu rows */
    zero_node(&g_sub_sfx_nodes[0], node_vptr, g_sfx_mode_ptrs, 4, &g_p1_sfx_props);
    zero_node(&g_sub_sfx_nodes[1], node_vptr, g_sfx_opt_ptrs, A7R3_SFX_MAX_TOTAL, &g_p2_sel_props);
    zero_node(&g_sub_sfx_nodes[2], node_vptr, g_vol_ptrs,      3, &g_p1_vol_props);
    zero_node(&g_sub_sfx_nodes[3], node_vptr, NULL,            0, &g_p2_prv_props);
    zero_node(&g_sub_sfx_nodes[4], node_vptr, g_scan_opt_ptrs, 2, &g_p2_scan_props);
    zero_node(&g_sub_sfx_page, node_vptr, g_sub_sfx_ptrs, 5, &g_subpage_props);

    zero_node(&g_sub_lut_nodes[0], node_vptr, g_lut_str_ptrs,  20, &g_p3_lut_str_props);
    zero_node(&g_sub_lut_nodes[1], node_vptr, g_lut_con_ptrs,  13, &g_p3_lut_con_props);
    zero_node(&g_sub_lut_nodes[2], node_vptr, g_lut_sat_ptrs,  13, &g_p3_lut_sat_props);
    zero_node(&g_sub_lut_nodes[3], node_vptr, g_lut_hi_ptrs,   13, &g_p3_lut_hi_props);
    zero_node(&g_sub_lut_nodes[4], node_vptr, g_lut_sh_ptrs,   13, &g_p3_lut_sh_props);
    zero_node(&g_sub_lut_nodes[5], node_vptr, g_lut_fade_ptrs, 10, &g_p3_lut_fade_props);
    zero_node(&g_sub_lut_pages[1], node_vptr, g_sub_lut_ptrs, 6, &g_subpage_props);

    /* V1.50: sub-menu page 1 — live-view sidebar settings */
    zero_node(&g_lutv_s1_nodes[0], node_vptr, NULL, 0, &g_opt_on_lutv_s1_props);
    zero_node(&g_lutv_s1_nodes[1], node_vptr, NULL, 0, &g_opt_off_lutv_s1_props);
    zero_node(&g_sub_lut_p1_nodes[0], node_vptr, NULL,                  0, &g_lutv_open_props);
    zero_node(&g_sub_lut_p1_nodes[1], node_vptr, g_lutv_keyopt_ptrs,    7, &g_lutv_key_props);
    zero_node(&g_sub_lut_p1_nodes[2], node_vptr, g_lutv_sideopt_ptrs,   2, &g_lutv_side_props);
    zero_node(&g_sub_lut_p1_nodes[3], node_vptr, g_lutv_s1_ptrs,        2, &g_lutv_s1_props);
    zero_node(&g_sub_lut_pages[0], node_vptr, g_sub_lut_p1_ptrs, 4, &g_subpage_props);

    /* V1.78: 包围对焦：1 个子页 6 行（开始/停止、张数、步幅、方向、以组显示、回原点） */
    zero_node(&g_sub_fb_nodes[0], node_vptr, NULL,            0,                  &g_fb_start_props);
    zero_node(&g_sub_fb_nodes[1], node_vptr, g_fb_shots_ptrs, A7R3_FB_SHOTS_COUNT, &g_fb_shots_props);
    zero_node(&g_sub_fb_nodes[2], node_vptr, g_fb_step_ptrs,  A7R3_FB_STEP_COUNT,  &g_fb_step_props);
    zero_node(&g_sub_fb_nodes[3], node_vptr, g_fb_dir_ptrs,   2,                  &g_fb_dir_props);
    zero_node(&g_sub_fb_nodes[4], node_vptr, g_fb_grp_ptrs,   2,                  &g_fb_grp_props);
    zero_node(&g_sub_fb_nodes[5], node_vptr, g_fb_ret_ptrs,   2,                  &g_fb_ret_props);
    zero_node(&g_sub_fb_page, node_vptr, g_sub_fb_ptrs, 6, &g_subpage_props);
    zero_node(&g_fb_dir_nodes[0], node_vptr, NULL, 0, &g_opt_fb_dir_far_props);
    zero_node(&g_fb_dir_nodes[1], node_vptr, NULL, 0, &g_opt_fb_dir_near_props);
    zero_node(&g_fb_grp_nodes[0], node_vptr, NULL, 0, &g_opt_on_fb_grp_props);
    zero_node(&g_fb_grp_nodes[1], node_vptr, NULL, 0, &g_opt_off_fb_grp_props);
    zero_node(&g_fb_ret_nodes[0], node_vptr, NULL, 0, &g_opt_on_fb_ret_props);
    zero_node(&g_fb_ret_nodes[1], node_vptr, NULL, 0, &g_opt_off_fb_ret_props);

    zero_node(&g_page_nodes[0], node_vptr, g_p1_ptrs, 6, &g_page1_props);
    zero_node(&g_page_nodes[1], node_vptr, g_p2_ptrs, 5, &g_page2_props);
    zero_node(&g_page_nodes[2], node_vptr, g_p3_ptrs, 5, &g_page3_props);

    zero_node(&g_tab7_node, node_vptr, g_tab7_page_ptrs, 3, &g_tab7_props);
}

/* =========================================================================
 * Hook 1: TextSprite::SetString(res_id) -> resolve synthetic UTF-8 strings
 * ========================================================================= */

static unsigned append_cstr(char *dst, unsigned pos, unsigned cap, const char *s)
{
    while (*s && pos + 1u < cap)
        dst[pos++] = *s++;
    dst[pos] = '\0';
    return pos;
}

static unsigned append_uint(char *dst, unsigned pos, unsigned cap, unsigned val)
{
    static const unsigned p10[10] = {
        1000000000u, 100000000u, 10000000u, 1000000u, 100000u,
        10000u, 1000u, 100u, 10u, 1u
    };
    int started = 0;
    unsigned i;
    for (i = 0u; i < 10u; i++) {
        unsigned base = p10[i];
        unsigned d = 0u;
        while (val >= base) {
            val -= base;
            d++;
        }
        if (d > 0u || started || i == 9u) {
            started = 1;
            if (pos + 1u < cap)
                dst[pos++] = (char)('0' + d);
        }
    }
    dst[pos] = '\0';
    return pos;
}

static void format_scan_strings(int cnt)
{
    unsigned ucnt = (cnt < 0) ? 0u : (unsigned)cnt;
    unsigned pos;

    pos = append_uint(g_scan_row_msg, 0u, (unsigned)sizeof(g_scan_row_msg), ucnt);
    append_cstr(g_scan_row_msg, pos, (unsigned)sizeof(g_scan_row_msg), " 个音效");

    if (cnt > 0) {
        pos = append_cstr(g_scan_popup_msg, 0u, (unsigned)sizeof(g_scan_popup_msg), "刷新成功！找到 ");
        pos = append_uint(g_scan_popup_msg, pos, (unsigned)sizeof(g_scan_popup_msg), ucnt);
        append_cstr(g_scan_popup_msg, pos, (unsigned)sizeof(g_scan_popup_msg), " 个音效");
    } else {
        append_cstr(g_scan_popup_msg, 0u, (unsigned)sizeof(g_scan_popup_msg), "刷新成功（未找到WAV）");
    }
}

static void format_lut_scan_strings(int cnt)
{
    unsigned ucnt = (cnt <= 0) ? 0u : (unsigned)cnt;
    unsigned pos;

    if (!a7r3_lut_is_ready()) {
        append_cstr(g_lut_scan_row_msg, 0u, (unsigned)sizeof(g_lut_scan_row_msg), "未就绪");
        append_cstr(g_lut_scan_popup_msg, 0u, (unsigned)sizeof(g_lut_scan_popup_msg), "未加载 a7r3_fl4.ko 内核模块");
        return;
    }

    pos = append_uint(g_lut_scan_row_msg, 0u, (unsigned)sizeof(g_lut_scan_row_msg), ucnt);
    append_cstr(g_lut_scan_row_msg, pos, (unsigned)sizeof(g_lut_scan_row_msg), " 个LUT");

    if (cnt > 0) {
        pos = append_cstr(g_lut_scan_popup_msg, 0u, (unsigned)sizeof(g_lut_scan_popup_msg), "加载成功！共 ");
        pos = append_uint(g_lut_scan_popup_msg, pos, (unsigned)sizeof(g_lut_scan_popup_msg), ucnt);
        append_cstr(g_lut_scan_popup_msg, pos, (unsigned)sizeof(g_lut_scan_popup_msg), " 个 LUT");
    } else {
        append_cstr(g_lut_scan_popup_msg, 0u, (unsigned)sizeof(g_lut_scan_popup_msg), "未找到有效 LUT 包 (/LUT/)");
    }
}

static const char *lookup_synthetic_utf8(unsigned res_id)
{
    /* ABI v2: 20 steps, 10%..200% (was 10 entries while the range check and the
     * option table already used 20 -- lut_lvl_labels sits right behind this
     * array in .rodata, so index 10..19 used to read back -6..+3). */
    static const char *const lut_str_labels[20] = {
        "10%",  "20%",  "30%",  "40%",  "50%",  "60%",  "70%",  "80%",  "90%",  "100%",
        "110%", "120%", "130%", "140%", "150%", "160%", "170%", "180%", "190%", "200%"
    };
    static const char *const lut_lvl_labels[13] = {
        "-6", "-5", "-4", "-3", "-2", "-1", "0",
        "+1", "+2", "+3", "+4", "+5", "+6"
    };
    static const char *const lut_fade_labels[10] = {
        "0", "1", "2", "3", "4", "5", "6", "7", "8", "9"
    };
    /* V1.78: focus bracket labels (values match a7r3_focus_bracket's tables) */
    static const char *const fb_shots_labels[A7R3_FB_SHOTS_COUNT] = {
        "3张", "5张", "10张", "15张", "20张", "30张", "50张", "99张"
    };
    static const char *const fb_step_labels[A7R3_FB_STEP_COUNT] = {
        "1 步", "2 步", "3 步", "4 步", "5 步",
        "6 步", "7 步", "8 步", "9 步", "10 步"
    };

    if (res_id >= STR_SYN_SFX_ITEM_BASE &&
        res_id < STR_SYN_SFX_ITEM_BASE + A7R3_SFX_MAX_TOTAL) {
        int idx = (int)(res_id - STR_SYN_SFX_ITEM_BASE);
        return a7r3_shutter_sfx_name(idx);
    }
    if (res_id >= STR_SYN_LUT_ITEM_BASE &&
        res_id < STR_SYN_LUT_ITEM_BASE + A7R3_LUT_MAX_TOTAL) {
        int idx = (int)(res_id - STR_SYN_LUT_ITEM_BASE);
        if (idx >= a7r3_lut_count())
            return a7r3_lut_pack_count() > 1 ? "" : "未找到LUT(点此重扫)";
        return a7r3_lut_get_name(idx);
    }
    if (res_id >= STR_SYN_LUT_PACK_BASE &&
        res_id < STR_SYN_LUT_PACK_BASE + A7R3_LUT_MAX_PACKS + 1u)
        return a7r3_lut_pack_name((int)(res_id - STR_SYN_LUT_PACK_BASE));
    if (res_id >= STR_SYN_LUT_STR_BASE && res_id < STR_SYN_LUT_STR_BASE + 20u)
        return lut_str_labels[res_id - STR_SYN_LUT_STR_BASE];
    if (res_id >= STR_SYN_LUT_LVL_BASE && res_id < STR_SYN_LUT_LVL_BASE + 13u)
        return lut_lvl_labels[res_id - STR_SYN_LUT_LVL_BASE];
    if (res_id >= STR_SYN_LUT_FADE_BASE && res_id < STR_SYN_LUT_FADE_BASE + 10u)
        return lut_fade_labels[res_id - STR_SYN_LUT_FADE_BASE];
    if (res_id >= STR_SYN_FB_SHOTS_BASE &&
        res_id < STR_SYN_FB_SHOTS_BASE + (unsigned)A7R3_FB_SHOTS_COUNT)
        return fb_shots_labels[res_id - STR_SYN_FB_SHOTS_BASE];
    if (res_id >= STR_SYN_FB_STEP_BASE &&
        res_id < STR_SYN_FB_STEP_BASE + (unsigned)A7R3_FB_STEP_COUNT)
        return fb_step_labels[res_id - STR_SYN_FB_STEP_BASE];

    switch (res_id) {
    case STR_SYN_TAB_TITLE:   return "拓展菜单";
    case STR_SYN_EV_SHIELD_T: return "屏蔽曝光补偿波轮";
    case STR_SYN_EV_SHIELD_G: return "将物理曝光补偿拨盘输入始终固定为 0";
    case STR_SYN_DUAL_HUD_T:  return "水平仪与直方图同显";
    case STR_SYN_DUAL_HUD_G:
        return a7r3_dual_hud_has_payload()
            ? "在电子水平仪模式下同步显示实时直方图"
            : "未加载运行期双显载荷，当前为透传模式";
    case STR_SYN_PB_FOCUS_T:  return "相册显示焦点位置";
    case STR_SYN_PB_FOCUS_G:  return "回放照片时在画面上叠加标注对焦点位置";
    case STR_SYN_PB_SMALL:    return "小";
    case STR_SYN_PB_LARGE:    return "大";
    case STR_SYN_TOUCH_T:     return "菜单触摸控制";
    case STR_SYN_TOUCH_G:     return "开启后支持菜单触摸、左右滑动翻页与回放双指缩放";
    case STR_SYN_SFX_EN_T:    return "快门自定义音效";
    case STR_SYN_SFX_EN_G:    return "设置自定义快门音在机械快门或电子快门下的触发模式";
    case STR_SYN_SFX_MODE_OFF:   return "关闭";
    case STR_SYN_SFX_MODE_MECH:  return "机械快门启用";
    case STR_SYN_SFX_MODE_ESHUT: return "电子快门启用";
    case STR_SYN_SFX_MODE_BOTH:  return "均启用";
    case STR_SYN_SFX_VOL_T:   return "快门音效音量";
    case STR_SYN_SFX_VOL_G:   return "调节机身扬声器播放自定义快门音的音量";
    case STR_SYN_SFX_PREV_T:  return "试听当前快门音效";
    case STR_SYN_SFX_PREV_G:  return "立即通过机身扬声器试听当前选择的快门音效";
    case STR_SYN_SFX_SEL_T:   return "选择快门音效";
    case STR_SYN_SFX_SEL_G:   return "选择内置或内存卡 /SHUTTER_SFX/ 目录中的 WAV 音效";
    case STR_SYN_SFX_SCAN_T:  return "刷新SD卡音效列表";
    case STR_SYN_SFX_SCAN_G:  return "重新扫描卡1/卡2 /SHUTTER_SFX/ 下的 PCM WAV 文件";
    case STR_SYN_SFX_SCAN_DONE: {
        /* A7R3A: do not probe g_last_mlt here.  Inside a categorized sub-menu
         * that pointer goes stale, and mlt+0x15ad6 then lands in unmapped
         * memory -- that was the SIGSEGV at 0x10652ade (mlt was 0x104FD008). */
        if (g_scan_popup_opening) {
            if (g_scan_popup_msg[0] == '\0')
                format_scan_strings(a7r3_shutter_sfx_sd_count());
            return g_scan_popup_msg;
        }
        format_scan_strings(a7r3_shutter_sfx_sd_count());
        return g_scan_row_msg;
    }
    case STR_SYN_SFX_SCAN_OK: return "确定";
    case STR_SYN_LUT_SCAN_DONE: {
        int cnt = a7r3_lut_count() - 1;
        format_lut_scan_strings(cnt);
        return g_scan_popup_opening ? g_lut_scan_popup_msg : g_lut_scan_row_msg;
    }
    case STR_SYN_LUT_SCAN_OK: return "确定";
    case STR_SYN_LUT_PACK_T:  return "SD 卡 LUT 包";
    case STR_SYN_LUT_PACK_G:
        return a7r3_lut_pack_count() > 1
            ? "选择要使用的滤镜包（读取卡内 /LUT/ 或 /ZVC/ 的 *.bin）"
            : "未找到滤镜包，请把 *.bin 放到卡的 /LUT/ 目录";
    case STR_SYN_LUT_SEL_T:   return "自定义 LUT 风格";
    case STR_SYN_LUT_SEL_G:
        return a7r3_lut_is_ready()
            ? "在取景与直出JPEG实时应用 SD 卡 /LUT/ 或 /ZVC/ 滤镜包"
            : "未加载 a7r3_fl4.ko 内核模块，当前不可用";
    case STR_SYN_LUT_STR_T:   return "LUT 强度";
    case STR_SYN_LUT_STR_G:
        return a7r3_lut_is_ready() ? "调整当前 LUT 与原厂色彩的混合强度 (10%-200%)" : "未加载 a7r3_fl4.ko 内核模块，当前不可用";
    case STR_SYN_LUT_CON_T:   return "LUT 对比度";
    case STR_SYN_LUT_CON_G:
        return a7r3_lut_is_ready() ? "调整 LUT 色调对比度微调 (-6 至 +6)" : "未加载 a7r3_fl4.ko 内核模块，当前不可用";
    case STR_SYN_LUT_SAT_T:   return "LUT 饱和度";
    case STR_SYN_LUT_SAT_G:
        return a7r3_lut_is_ready() ? "调整 LUT 色彩饱和度微调 (-6 至 +6)" : "未加载 a7r3_fl4.ko 内核模块，当前不可用";
    case STR_SYN_LUT_FADE_T:  return "LUT 褪色";
    case STR_SYN_LUT_FADE_G:
        return a7r3_lut_is_ready() ? "提升暗部黑位营造胶片褪色感 (0 至 9)" : "未加载 a7r3_fl4.ko 内核模块，当前不可用";
    case STR_SYN_LUT_HI_T:    return "LUT 高光";
    case STR_SYN_LUT_HI_G:
        return a7r3_lut_is_ready() ? "调整 LUT 的高光滚降 (-6 至 +6)" : "未加载 a7r3_fl4.ko 内核模块，当前不可用";
    case STR_SYN_LUT_SH_T:    return "LUT 阴影";
    case STR_SYN_LUT_SH_G:
        return a7r3_lut_is_ready() ? "调整 LUT 的阴影抬升 (-6 至 +6)" : "未加载 a7r3_fl4.ko 内核模块，当前不可用";
    /* V1.50: live-view sidebar */
    case STR_SYN_LUTVIEW_OPEN_T: return "打开实时 LUT 浮窗";
    case STR_SYN_LUTVIEW_OPEN_G:
        return a7r3_lut_view_is_ready()
            ? "退回取景并弹出 1/4 屏侧边浮窗，直接调风格与全部参数"
            : "浮窗模块未就绪，当前不可用";
    case STR_SYN_LUTVIEW_KEY_T:  return "浮窗唤出键";
    case STR_SYN_LUTVIEW_KEY_G:
        return a7r3_lut_view_is_ready()
            ? "在取景页长按该键 0.45 秒唤出浮窗，再长按关闭"
            : "浮窗模块未就绪，当前不可用";
    case STR_SYN_LUTVIEW_SIDE_T: return "浮窗停靠位置";
    case STR_SYN_LUTVIEW_SIDE_G:
        return a7r3_lut_view_is_ready() ? "选择浮窗停靠在屏幕左侧或右侧" : "浮窗模块未就绪，当前不可用";
    case STR_SYN_LUTVIEW_S1_T:   return "半按快门退出浮窗";
    case STR_SYN_LUTVIEW_S1_G:
        return a7r3_lut_view_is_ready() ? "开启后半按快门关闭浮窗，对焦事件照常透传" : "浮窗模块未就绪，当前不可用";
    case STR_SYN_LUTVIEW_KEY_BASE + 0u: return "关闭";
    case STR_SYN_LUTVIEW_KEY_BASE + 1u: return "长按 Fn";
    case STR_SYN_LUTVIEW_KEY_BASE + 2u: return "长按 MENU";
    case STR_SYN_LUTVIEW_KEY_BASE + 3u: return "长按 C1";
    case STR_SYN_LUTVIEW_KEY_BASE + 4u: return "长按 C2";
    case STR_SYN_LUTVIEW_KEY_BASE + 5u: return "长按 C3";
    case STR_SYN_LUTVIEW_KEY_BASE + 6u: return "长按 C4";
    case STR_SYN_LUTVIEW_SIDE_BASE + 0u: return "左侧";
    case STR_SYN_LUTVIEW_SIDE_BASE + 1u: return "右侧";
    /* V1.73: read-only version row.  The title is always visible; the guide line
     * is what the row shows when highlighted, so it doubles as a status readout
     * (kernel ABI + whether menu touch is on). */
    case STR_SYN_VER_T: {
        unsigned pos = append_cstr(g_ver_title, 0u, (unsigned)sizeof(g_ver_title), "插件版本 ");
        append_cstr(g_ver_title, pos, (unsigned)sizeof(g_ver_title), A7R3A_BUILD_VERSION);
        return g_ver_title;
    }
    case STR_SYN_VER_G: {
        unsigned pos = append_cstr(g_ver_guide, 0u, (unsigned)sizeof(g_ver_guide), "内核 ABI ");
        pos = append_uint(g_ver_guide, pos, (unsigned)sizeof(g_ver_guide),
                          (unsigned)a7r3_lut_get_abi());
        pos = append_cstr(g_ver_guide, pos, (unsigned)sizeof(g_ver_guide), " · 菜单触摸");
        append_cstr(g_ver_guide, pos, (unsigned)sizeof(g_ver_guide),
                    a7r3_menu_touch_get_enabled() ? "开" : "关");
        return g_ver_guide;
    }
    case STR_SYN_BULB_T:      return "B门 14-bit RAW";
    case STR_SYN_BULB_G:
        return a7r3_bulb14_is_ready()
            ? "纯内存解锁 B 门 14-bit RAW；开启长曝降噪时自动回落 12-bit"
            : "内核模块未就绪或站点不匹配，当前不可用";
    case STR_SYN_STAPLE_T:    return "STAPLE 增强";
    case STR_SYN_STAPLE_G:
        return a7r3_staple_track_is_ready()
            ? "用 STAPLE 替换 Bayes Tracker 做主体跟踪（纯内存，关闭即还原）"
            : "内核模块未就绪或站点不匹配，当前不可用";
    case STR_SYN_PERF_T:      return "UI 60fps 加速";
    case STR_SYN_PERF_G:
        return a7r3_perf_fix_is_ready()
            ? "缩短菜单过场动画与按键连发延迟，界面与滚动更跟手"
            : "UI 加速模块未就绪（钩子未装上），当前不可用";
    case STR_SYN_LUT_SCAN_T:  return "刷新SD卡LUT包";
    case STR_SYN_LUT_SCAN_G:
        return a7r3_lut_is_ready() ? "扫描卡1/卡2 /LUT/ 与 /ZVC/ 目录下的 LUT 滤镜包" : "未加载 a7r3_fl4.ko 内核模块，当前不可用";
    case STR_SYN_MASK_T:            return "实时取景画幅遮罩";
    case STR_SYN_MASK_G:            return "在实时取景画面叠加 4:3、1:1 或 2.35:1 构图遮罩";
    case STR_SYN_MASK_43:           return "4:3";
    case STR_SYN_MASK_11:           return "1:1";
    case STR_SYN_MASK_235:          return "2.35:1";
    case STR_SYN_MASK_STYLE_T:      return "遮罩显示样式";
    case STR_SYN_MASK_STYLE_G:      return "设置画幅遮罩的显示风格：半透明黑边、纯黑遮罩或仅显示框线";
    case STR_SYN_MASK_STYLE_SEMI:   return "半透明";
    case STR_SYN_MASK_STYLE_SOLID:  return "纯黑";
    case STR_SYN_MASK_STYLE_LINE:   return "仅框线";
    /* V1.77: 5GHz Wi-Fi */
    case STR_SYN_WIFI5G_T:          return "5GHz WiFi";
    case STR_SYN_WIFI5G_G:
        return a7r3_wifi5g_is_ready()
            ? "纯内存切换 5GHz 热点与信道：免重启、免写盘，改完重开传输生效"
            : "Wi-Fi 模块未就绪（库或字节位点不匹配），当前不可用";
    case STR_SYN_WIFI5G_AUTO:       return "自动";
    case STR_SYN_WIFI5G_CH36:       return "信道 36";
    case STR_SYN_WIFI5G_CH44:       return "信道 44";
    case STR_SYN_WIFI5G_CH149:      return "信道 149";
    case STR_SYN_WIFI5G_CH161:      return "信道 161";
    /* V1.78: 包围对焦 */
    case STR_SYN_FB_SUB_T:    return "包围对焦设置";
    case STR_SYN_FB_SUB_G:    return "进入二级菜单设置包围对焦张数、步幅、方向并启动拍摄";
    case STR_SYN_FB_START_T:
        return a7r3_focus_bracket_is_running() ? "停止包围对焦" : "开始包围对焦";
    case STR_SYN_FB_START_G:
        return a7r3_focus_bracket_is_ready()
            ? "返回取景页并提示等待按快门，对好焦点按快门后自动开始包围对焦"
            : "对焦模块未就绪（焦点/拍摄 API 未解析），当前不可用";
    case STR_SYN_FB_SHOTS_T:  return "拍摄张数";
    case STR_SYN_FB_SHOTS_G:  return "设置包围对焦序列的最大拍摄张数（到限位自动停机）";
    case STR_SYN_FB_STEP_T:   return "对焦步幅";
    case STR_SYN_FB_STEP_G:   return "设置每两张照片之间步进马达移动的步数（1 至 10 步）";
    case STR_SYN_FB_DIR_T:    return "步进方向";
    case STR_SYN_FB_DIR_G:    return "设置对焦点移动方向：由近到远或由远到近";
    case STR_SYN_FB_DIR_FAR:  return "近 -> 远";
    case STR_SYN_FB_DIR_NEAR: return "远 -> 近";
    case STR_SYN_FB_RET_T:    return "拍完回原点";
    case STR_SYN_FB_RET_G:    return "拍摄结束后自动退回起始焦点并恢复原对焦模式";
    case STR_SYN_FB_GRP_T:    return "照片以组显示";
    case STR_SYN_FB_GRP_G:    return "将同一次包围对焦拍摄的照片合并为原生连拍组（需开启相机连拍组显示）";
    case STR_SYN_RESET_T:     return "恢复全部默认设置";
    case STR_SYN_RESET_G:     return "弹窗确认后，把增强开关、LUT 参数与 UI 加速恢复默认";
    case STR_SYN_RESET_NO:    return "取消";
    case STR_SYN_RESET_OK:    return "确定恢复全部默认";
    case STR_SYN_SFX_SUB_T:   return "快门音效设置";
    case STR_SYN_SFX_SUB_G:   return "进入二级菜单设置自定义快门音开关、音效选择、音量、试听与扫描";
    case STR_SYN_LUT_SUB_T:   return "LUT 参数调整";
    case STR_SYN_LUT_SUB_G:   return "进入二级菜单调节 LUT 强度、对比度、饱和度、高光、阴影与褪色";
    case STR_SYN_VOL_LOW:     return "低";
    case STR_SYN_VOL_MID:     return "中";
    case STR_SYN_VOL_HIGH:    return "高";
    default:                  return NULL;
    }
}

__attribute__((noinline))
static int tab7_popup_open_hook(void *popup, void *open_info, void *node)
{
    T7_MARK(0x35);
    a7r3_log_hex("SDK_TAB7_POPUP_HIT=",
                 (unsigned long)(node == NODE_SFX_SCAN ? 2u : (node == NODE_SFX_SEL ? 1u : 0u)));
    if (node == NODE_SFX_SCAN || node == NODE_LUT_SCAN) {
        int rc;
        if (node == NODE_SFX_SCAN) {
            int cnt = a7r3_shutter_sfx_rescan_sd_sync();
            format_scan_strings(cnt);
        } else {
            int cnt = a7r3_lut_rescan_sd_sync();
            format_lut_scan_strings(cnt);
        }
        g_scan_popup_opening = 1;
        a7r3_dsb();
        rc = g_real_popup_open(popup, open_info, node);
        g_scan_popup_opening = 0;
        a7r3_dsb();
        return rc;
    }
    if (node == NODE_SFX_SEL && a7r3_shutter_sfx_sd_count() == 0) {
        int cnt = a7r3_shutter_sfx_rescan_sd_sync();
        format_scan_strings(cnt);
    }
    if (node == NODE_LUT_PACK) {
        int n = a7r3_lut_pack_count();
        if (NODE_LUT_PACK->count != n)
            NODE_LUT_PACK->count = n;
    }
    if (node == NODE_LUT_SEL) {
        if (a7r3_lut_count() <= 1) {
            int cnt = a7r3_lut_rescan_sd_sync();
            format_lut_scan_strings(cnt);
        }
        if (NODE_LUT_SEL->count != a7r3_lut_count())
            NODE_LUT_SEL->count = a7r3_lut_count();
    }
    return g_real_popup_open(popup, open_info, node);
}

__attribute__((noinline))
static void tab7_text_setstr_hook(void *sprite, unsigned res_id)
{
    T7_MARK(0x36);
    if (res_id >= STR_SYN_BASE && res_id < STR_SYN_END && g_real_text_setstr_cstr) {
        const char *utf8 = lookup_synthetic_utf8(res_id);
        /* A synthetic id must never reach the firmware as an id: its resource
         * table has no such entry, and indexing it with 0x7f01xxxx jumps into
         * unmapped memory.  An unknown synthetic id degrades to "?". */
        if (!utf8)
            utf8 = "?";
        g_a7r3a_res = res_id;
        T7_MARK(0x361);
        g_text_hits++;
        g_real_text_setstr_cstr(sprite, utf8);
        return;
    }
    g_a7r3a_res = res_id;
    T7_MARK(0x362);
    g_real_text_setstr_id(sprite, res_id);
}

/* =========================================================================
 * Hook 2: PAS_MenuListTab layout update -> place reserved 7th tab widget
 * ========================================================================= */

__attribute__((noinline))
static int tab7_mlt_update_hook(void *self)
{
    int rc;
    T7_MARK(0x37);
    rc = g_real_mlt_update(self);
    if (self)
    if (self && g_mlt_place_wgt) {
        int tab_cnt = *(const int *)((const uint8_t *)self + VU2_MLT_TAB_COUNT_OFF);
        if (g_mlt_get_row_cnt) {
            int cur_cat = *(const int *)((const uint8_t *)self + 0x1d4u);
            int cur_page = *(const int *)((const uint8_t *)self + 0x1d8u);
            int row_cnt = g_mlt_get_row_cnt(self, cur_cat, cur_page);
            a7r3_menu_touch_notify_mlt(self, cur_cat, cur_page, row_cnt);
        }
        if (tab_cnt >= 7) {
            static const int16_t rect_tab6[4] = { 533, 0, 91, 66 };
            int16_t rect_bar6[4] = { 533, 0, 91, 66 };
            void *w_icon = (void *)((uint8_t *)self + VU2_MLT_TAB6_ICON_OFF);
            void *w_bar  = (void *)((uint8_t *)self + VU2_MLT_TAB6_BAR_OFF);
            void *w_bg   = (void *)((uint8_t *)self + VU2_MLT_TAB_BG_OFF);

            if (g_icon_set_scaling)
                g_icon_set_scaling(w_icon, 1);
            if (g_icon_set_filter)
                g_icon_set_filter(w_icon, 1);
            g_mlt_place_wgt(self, w_icon, rect_tab6, 1);

            if (g_tab7_fg_w > 0u && g_tab7_fg_w <= 160u &&
                g_tab7_fg_h > 0u && g_tab7_fg_h <= 100u) {
                rect_bar6[0] = (int16_t)(533 + ((91 - (int)g_tab7_fg_w) / 2));
                rect_bar6[1] = (int16_t)((66 - (int)g_tab7_fg_h) / 2);
                rect_bar6[2] = (int16_t)g_tab7_fg_w;
                rect_bar6[3] = (int16_t)g_tab7_fg_h;
            }
            if (g_icon_set_scaling)
                g_icon_set_scaling(w_bar, 0);
            g_mlt_place_wgt(self, w_bar, rect_bar6, 1);

            if (a7r3_pm_readable(w_bg, 4u)) {
                const unsigned long *vt = (const unsigned long *)(uintptr_t)(*(const unsigned long *)w_bg);
                if (vt && a7r3_pm_readable(vt, (GEN_ICON_SET_IMG_VT_IDX + 1u) * 4u)) {
                    gen_icon_set_img_fn set_img = (gen_icon_set_img_fn)vt[GEN_ICON_SET_IMG_VT_IDX];
                    if (set_img)
                        set_img(w_bg, SONY_TAB_BG_6TAB, 0);
                }
            }
            g_mlt_hits++;
        }
    }
    return rc;
}

/* =========================================================================
 * Hook 3: CmnViewProcessDataMgr vtable -> pure-RAM get/set/disable/exec
 * ========================================================================= */

static int is_ext_proc(int proc_id)
{
    return proc_id >= PROC_ID_EXT_BASE && proc_id <= PROC_ID_EXT_MAX;
}

static int is_lut_proc(int proc_id)
{
    return (proc_id >= PROC_ID_EXT_LUT_SELECT && proc_id <= PROC_ID_EXT_LUT_RESCAN) ||
           proc_id == PROC_ID_EXT_LUT_PACK ||
           proc_id == PROC_ID_EXT_LUT_HI || proc_id == PROC_ID_EXT_LUT_SH;
}

static int is_lutview_proc(int proc_id)
{
    return proc_id >= PROC_ID_EXT_LUTVIEW_OPEN && proc_id <= PROC_ID_EXT_LUTVIEW_S1;
}

static void do_reset_all(void);

__attribute__((noinline))
static int mgr_get_value_hook(void *mgr, int proc_id, int *out_val)
{
    T7_MARK(0x31);
    if (is_ext_proc(proc_id)) {
        g_mgr_hits++;
        if (!out_val)
            return 0;
        switch (proc_id) {
        case PROC_ID_EXT_EV_SHIELD:
            *out_val = a7r3_input_get_ev_dial_shield() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_DUAL_HUD:
            *out_val = a7r3_dual_hud_get_enabled() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_PB_FOCUS:
            *out_val = a7r3_pb_focus_get_mode();
            return 1;
        case PROC_ID_EXT_MENU_TOUCH:
            *out_val = a7r3_menu_touch_get_enabled() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_PERF_FIX:
            *out_val = a7r3_perf_fix_get_enabled() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_BULB14:
            *out_val = a7r3_bulb14_get_enabled() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_STAPLE:
            *out_val = a7r3_staple_track_get_enabled() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_SFX_ENABLE:
            *out_val = a7r3_shutter_sfx_get_mode();
            return 1;
        case PROC_ID_EXT_SFX_VOL:
            *out_val = a7r3_shutter_sfx_get_volume();
            return 1;
        case PROC_ID_EXT_SFX_SELECT:
            *out_val = a7r3_shutter_sfx_get_selected();
            return 1;
        case PROC_ID_EXT_SFX_RESCAN:
            *out_val = 0;
            return 1;
        case PROC_ID_EXT_RESET_ALL:
            *out_val = 0;   /* 弹窗默认停在「取消」 */
            return 1;
        case PROC_ID_EXT_FRAME_MASK:
            *out_val = a7r3_frame_mask_get_ratio();
            return 1;
        case PROC_ID_EXT_FRAME_MASK_STYLE:
            *out_val = a7r3_frame_mask_get_style();
            return 1;
        case PROC_ID_EXT_WIFI5G:
            *out_val = a7r3_wifi5g_get_mode();
            return 1;
        case PROC_ID_EXT_FB_START:
            *out_val = 0;
            return 1;
        case PROC_ID_EXT_FB_SHOTS:
            *out_val = a7r3_focus_bracket_get_shots_idx();
            return 1;
        case PROC_ID_EXT_FB_STEP:
            *out_val = a7r3_focus_bracket_get_step_idx();
            return 1;
        case PROC_ID_EXT_FB_DIR:
            *out_val = a7r3_focus_bracket_get_dir();
            return 1;
        case PROC_ID_EXT_FB_GROUP:
            *out_val = a7r3_focus_bracket_get_group_photos() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_FB_RETURN:
            *out_val = a7r3_focus_bracket_get_auto_return() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_LUT_PACK:
            *out_val = a7r3_lut_get_pack();
            return 1;
        case PROC_ID_EXT_LUT_SELECT:
            *out_val = a7r3_lut_get_selected();
            return 1;
        case PROC_ID_EXT_LUT_STRENGTH:
            *out_val = a7r3_lut_get_strength();
            return 1;
        case PROC_ID_EXT_LUT_CONTRAST:
            *out_val = a7r3_lut_get_contrast();
            return 1;
        case PROC_ID_EXT_LUT_SAT:
            *out_val = a7r3_lut_get_sat();
            return 1;
        case PROC_ID_EXT_LUT_HI:
            *out_val = a7r3_lut_get_highlights();
            return 1;
        case PROC_ID_EXT_LUT_SH:
            *out_val = a7r3_lut_get_shadows();
            return 1;
        case PROC_ID_EXT_LUT_FADE:
            *out_val = a7r3_lut_get_fade();
            return 1;
        case PROC_ID_EXT_LUT_RESCAN:
            *out_val = 0;
            return 1;
        case PROC_ID_EXT_LUTVIEW_OPEN:
            *out_val = 0;
            return 1;
        case PROC_ID_EXT_LUTVIEW_KEY:
            *out_val = a7r3_lut_view_get_shortcut();
            return 1;
        case PROC_ID_EXT_LUTVIEW_SIDE:
            *out_val = a7r3_lut_view_get_side();
            return 1;
        case PROC_ID_EXT_LUTVIEW_S1:
            *out_val = a7r3_lut_view_get_s1_exit() ? 0 : 1;
            return 1;
        default:
            *out_val = 0;
            return 1;
        }
    }
    return g_real_get_value(mgr, proc_id, out_val);
}

__attribute__((noinline))
static int mgr_set_value_hook(void *mgr, int proc_id, int val)
{
    T7_MARK(0x32);
    if (is_ext_proc(proc_id)) {
        g_mgr_hits++;
        a7r3_log_hex("SDK_TAB7_SET=", ((unsigned long)(unsigned)proc_id << 16) | ((unsigned)val & 0xffffu));
        switch (proc_id) {
        case PROC_ID_EXT_EV_SHIELD:
            a7r3_input_set_ev_dial_shield(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_DUAL_HUD:
            a7r3_dual_hud_set_enabled(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_PB_FOCUS:
            a7r3_pb_focus_set_mode(val);
            return 1;
        case PROC_ID_EXT_MENU_TOUCH:
            a7r3_menu_touch_set_enabled(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_PERF_FIX:
            a7r3_perf_fix_set_enabled(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_BULB14:
            a7r3_bulb14_set_enabled(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_STAPLE:
            a7r3_staple_track_set_enabled(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_RESET_ALL:
            if (val == 1)
                do_reset_all();
            return 1;
        case PROC_ID_EXT_SFX_ENABLE:
            a7r3_shutter_sfx_set_mode(val);
            return 1;
        case PROC_ID_EXT_SFX_VOL:
            a7r3_shutter_sfx_set_volume(val);
            return 1;
        case PROC_ID_EXT_SFX_SELECT:
            if (val >= a7r3_shutter_sfx_count()) {
                int cnt = a7r3_shutter_sfx_rescan_sd_sync();
                format_scan_strings(cnt);
                a7r3_shutter_sfx_select(0);
            } else {
                a7r3_shutter_sfx_select(val);
            }
            return 1;
        case PROC_ID_EXT_SFX_RESCAN:
            return 1;
        case PROC_ID_EXT_FRAME_MASK:
            a7r3_frame_mask_set_ratio(val);
            return 1;
        case PROC_ID_EXT_FRAME_MASK_STYLE:
            a7r3_frame_mask_set_style(val);
            return 1;
        case PROC_ID_EXT_WIFI5G:
            a7r3_wifi5g_set_mode(val);
            return 1;
        case PROC_ID_EXT_FB_SHOTS:
            a7r3_focus_bracket_set_shots_idx(val);
            return 1;
        case PROC_ID_EXT_FB_STEP:
            a7r3_focus_bracket_set_step_idx(val);
            return 1;
        case PROC_ID_EXT_FB_DIR:
            a7r3_focus_bracket_set_dir(val);
            return 1;
        case PROC_ID_EXT_FB_GROUP:
            a7r3_focus_bracket_set_group_photos(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_FB_RETURN:
            a7r3_focus_bracket_set_auto_return(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_LUT_PACK:
            a7r3_lut_set_pack(val);
            return 1;
        case PROC_ID_EXT_LUT_SELECT:
            if (val >= a7r3_lut_count()) {
                int cnt = a7r3_lut_rescan_sd_sync();
                format_lut_scan_strings(cnt);
                a7r3_lut_select(0);
            } else {
                a7r3_lut_select(val);
            }
            return 1;
        case PROC_ID_EXT_LUT_STRENGTH:
            a7r3_lut_set_strength(val);
            return 1;
        case PROC_ID_EXT_LUT_CONTRAST:
            a7r3_lut_set_contrast(val);
            return 1;
        case PROC_ID_EXT_LUT_SAT:
            a7r3_lut_set_sat(val);
            return 1;
        case PROC_ID_EXT_LUT_HI:
            a7r3_lut_set_highlights(val);
            return 1;
        case PROC_ID_EXT_LUT_SH:
            a7r3_lut_set_shadows(val);
            return 1;
        case PROC_ID_EXT_LUT_FADE:
            a7r3_lut_set_fade(val);
            return 1;
        case PROC_ID_EXT_LUT_RESCAN:
            return 1;
        case PROC_ID_EXT_LUTVIEW_OPEN:
            return 1;
        case PROC_ID_EXT_LUTVIEW_KEY:
            a7r3_lut_view_set_shortcut(val);
            return 1;
        case PROC_ID_EXT_LUTVIEW_SIDE:
            a7r3_lut_view_set_side(val);
            return 1;
        case PROC_ID_EXT_LUTVIEW_S1:
            a7r3_lut_view_set_s1_exit(val == 0 ? 1 : 0);
            return 1;
        default:
            return 1;
        }
    }
    return g_real_set_value(mgr, proc_id, val);
}

__attribute__((noinline))
static int mgr_is_grayout_hook(void *mgr, int proc_id)
{
    T7_MARK(0x33);
    if (proc_id == PROC_ID_EXT_DUAL_HUD && !a7r3_dual_hud_has_payload())
        return 1;
    if (is_lut_proc(proc_id) && !a7r3_lut_is_ready())
        return 1;
    if (proc_id == PROC_ID_EXT_PERF_FIX && !a7r3_perf_fix_is_ready())
        return 1;
    if (proc_id == PROC_ID_EXT_STAPLE && !a7r3_staple_track_is_ready())
        return 0;
    if (proc_id == PROC_ID_EXT_BULB14 && !a7r3_bulb14_is_ready())
        return 1;
    if (is_lutview_proc(proc_id) && !a7r3_lut_view_is_ready())
        return 1;
    if (is_ext_proc(proc_id))
        return 0;
    return g_real_is_grayout(mgr, proc_id);
}

__attribute__((noinline))
static int mgr_is_grayout_val_hook(void *mgr, int proc_id, int val)
{
    if (proc_id == PROC_ID_EXT_DUAL_HUD && !a7r3_dual_hud_has_payload())
        return 1;
    if (is_lut_proc(proc_id) && !a7r3_lut_is_ready())
        return 1;
    if (proc_id == PROC_ID_EXT_PERF_FIX && !a7r3_perf_fix_is_ready())
        return 1;
    if (proc_id == PROC_ID_EXT_STAPLE && !a7r3_staple_track_is_ready())
        return 0;
    if (proc_id == PROC_ID_EXT_BULB14 && !a7r3_bulb14_is_ready())
        return 1;
    if (is_lutview_proc(proc_id) && !a7r3_lut_view_is_ready())
        return 1;
    if (is_ext_proc(proc_id))
        return 0;
    return g_real_is_grayout_val(mgr, proc_id, val);
}

__attribute__((noinline))
static int mgr_is_disable_hook(void *mgr, int proc_id)
{
    if (is_ext_proc(proc_id))
        return 0;
    return g_real_is_disable(mgr, proc_id);
}

__attribute__((noinline))
static int mgr_is_disable_val_hook(void *mgr, int proc_id, int val)
{
    if (proc_id == PROC_ID_EXT_SFX_SELECT) {
        int cnt = a7r3_shutter_sfx_count();
        int vis = (cnt < 2) ? 2 : cnt;
        return (val >= 0 && val < vis) ? 0 : 1;
    }
    if (proc_id == PROC_ID_EXT_LUT_SELECT) {
        int cnt = a7r3_lut_count();
        int vis = (cnt < 2) ? 2 : cnt;
        return (val >= 0 && val < vis) ? 0 : 1;
    }
    if (proc_id == PROC_ID_EXT_LUT_STRENGTH) {
        /* With an older kernel (ABI 1) 110%..200% cannot be applied: gray out. */
        int max_i = a7r3_lut_strength_max();
        return (val >= 0 && val <= max_i) ? 0 : 1;
    }
    if (is_ext_proc(proc_id))
        return 0;
    return g_real_is_disable_val(mgr, proc_id, val);
}

static void do_reset_all(void)
{
    a7r3_input_set_ev_dial_shield(0);
    a7r3_dual_hud_set_enabled(0);
    a7r3_pb_focus_set_mode(0);
    a7r3_menu_touch_set_enabled(0);
    a7r3_frame_mask_set_ratio(0);
    a7r3_frame_mask_set_style(0);
    a7r3_lut_reset();
    a7r3_lut_view_reset();
    a7r3_bulb14_reset();
    a7r3_staple_track_reset();
    a7r3_shutter_sfx_reset();
    a7r3_perf_fix_reset();
    a7r3_wifi5g_reset();
    a7r3_focus_bracket_reset();
    /* V1.50: UI 60 fps is the default state, so "restore all defaults" turns it
     * back on (perf_fix_reset() itself restores the module's stock state). */
    if (a7r3_perf_fix_is_ready())
        a7r3_perf_fix_set_enabled(1);
    a7r3_log_hex("SDK_TAB7_RESET=", 1UL);
}

__attribute__((noinline))
static int mgr_exec_hook(void *mgr, int proc_id)
{
    T7_MARK(0x34);
    if (is_ext_proc(proc_id)) {
        g_mgr_hits++;
        a7r3_log_hex("SDK_TAB7_EXEC=", (unsigned long)(unsigned)proc_id);
        switch (proc_id) {
        case PROC_ID_EXT_SFX_PREVIEW:
            a7r3_shutter_sfx_preview();
            return 1;
        case PROC_ID_EXT_SFX_RESCAN:
            a7r3_shutter_sfx_rescan_sd();
            return 1;
        case PROC_ID_EXT_RESET_ALL:
            do_reset_all();
            return 1;
        case PROC_ID_EXT_LUTVIEW_OPEN:
            a7r3_lut_view_request_open_from_menu();
            a7r3_log_hex("SDK_TAB7_LVOPEN=", 1UL);
            return 1;
        case PROC_ID_EXT_FB_START:
            a7r3_focus_bracket_start_or_stop();
            a7r3_log_hex("SDK_TAB7_FBSTART=", (unsigned long)(a7r3_focus_bracket_is_running() ? 1u : 0u));
            return 1;
        default:
            return 1;
        }
    }
    return g_real_exec(mgr, proc_id);
}

/* =========================================================================
 * Public Install / Remove / Diagnostics
 * ========================================================================= */

int a7r3_native_tab7_install(void)
{
    unsigned long vu2_base, obj_base;
    struct cmn_setting_node *root;
    volatile unsigned char *mgr_guard;
    volatile unsigned long *mgr_inst;
    volatile unsigned long *mlt_slot;
    volatile unsigned long *text_slot;
    const unsigned long *orig_mgr_vt;
    unsigned i;

    if (g_tab7_installed)
        return 0;

    vu2_base = a7r3_mod_base("/viewUnified2.so");
    obj_base = a7r3_mod_base("/libObj.so");
    if (!vu2_base || !obj_base) {
        a7r3_log_str("SDK_TAB7_NO_MOD\n");
        return -1;
    }
    g_vu2_base = vu2_base;
    g_obj_base = obj_base;
    g_icon_set_scaling = (gen_icon_set_bool_fn)(obj_base + LIBOBJ_ICON_SET_SCALING);
    g_icon_set_filter  = (gen_icon_set_bool_fn)(obj_base + LIBOBJ_ICON_SET_FILTER);

    {
        res_get_img_size_fn get_sz = (res_get_img_size_fn)(obj_base + LIBOBJ_RES_GET_IMG_SIZE);
        uint16_t bg_w = 0u, bg_h = 0u, ref_w = 0u, ref_h = 0u;
        g_tab7_fg_w = 0u;
        g_tab7_fg_h = 0u;
        get_sz(SONY_TAB7_BG_NORM, &bg_w, &bg_h);
        get_sz(SONY_TAB7_FG_ICON, &g_tab7_fg_w, &g_tab7_fg_h);
        get_sz(0x020cc117u, &ref_w, &ref_h);
        a7r3_log_hex("SDK_TAB7_BG_SZ=", ((unsigned long)bg_w << 16) | bg_h);
        a7r3_log_hex("SDK_TAB7_FG_SZ=", ((unsigned long)g_tab7_fg_w << 16) | g_tab7_fg_h);
        a7r3_log_hex("SDK_TAB7_REF_SZ=", ((unsigned long)ref_w << 16) | ref_h);
    }

    /* 1. Verify CmnViewSettingNode menu root */
    root = (struct cmn_setting_node *)(vu2_base + VU2_MENU_ROOT_OFF);
    if (!a7r3_pm_writable(root, sizeof(*root)) ||
        root->count != 6 || !root->children ||
        !a7r3_pm_readable(root->children, 6u * sizeof(void *))) {
        a7r3_log_str("SDK_TAB7_BAD_ROOT\n");
        return -2;
    }

    /* 2. Hook TextSprite::SetString(res_id) GOT in libObj.so */
    text_slot = (volatile unsigned long *)(obj_base + LIBOBJ_TEXT_SETSTR_ID_GOT);
    if (!a7r3_pm_writable((const void *)text_slot, 4u)) {
        a7r3_log_str("SDK_TAB7_BAD_TEXT_GOT\n");
        return -3;
    }
    g_orig_text_setstr_got = *text_slot;
    g_real_text_setstr_id = (text_setstr_id_fn)(obj_base + LIBOBJ_TEXT_SETSTR_ID_REAL);
    g_real_text_setstr_cstr = (text_setstr_cstr_fn)(obj_base + LIBOBJ_TEXT_SETSTR_CSTR_REAL);
    a7r3_dsb();
    *text_slot = (unsigned long)(uintptr_t)&tab7_text_setstr_hook;
    a7r3_dsb();
    g_text_setstr_got = text_slot;
    a7r3_log_hex("SDK_TAB7_TEXT_HOOK=", 1UL);

    /* 3. Hook CmnViewProcessDataMgr singleton vptr in viewUnified2.so */
    mgr_guard = (volatile unsigned char *)(vu2_base + VU2_PROC_MGR_GUARD);
    mgr_inst  = (volatile unsigned long *)(vu2_base + VU2_PROC_MGR_INST);
    if (!a7r3_pm_readable((const void *)mgr_guard, 8u) ||
        (*mgr_guard & 1u) == 0u ||
        !a7r3_pm_writable((const void *)mgr_inst, 4u) ||
        *mgr_inst != (vu2_base + VU2_PROC_MGR_VPTR)) {
        a7r3_log_hex("SDK_TAB7_MGR_ERR=", a7r3_pm_readable((const void *)mgr_inst, 4u) ? *mgr_inst : 0UL);
        a7r3_native_tab7_remove();
        return -4;
    }
    orig_mgr_vt = (const unsigned long *)(vu2_base + VU2_PROC_MGR_VPTR - 8UL);
    if (!a7r3_pm_readable(orig_mgr_vt, PROC_MGR_VT_COPY_WORDS * 4u)) {
        a7r3_native_tab7_remove();
        return -4;
    }
    for (i = 0u; i < PROC_MGR_VT_COPY_WORDS; i++)
        g_mgr_vt_raw[i] = orig_mgr_vt[i];

    g_real_get_value      = (mgr_get_value_fn)orig_mgr_vt[2u + 3u];
    g_real_is_grayout     = (mgr_query_fn)    orig_mgr_vt[2u + 9u];
    g_real_is_grayout_val = (mgr_query_val_fn)orig_mgr_vt[2u + 11u];
    g_real_is_disable     = (mgr_query_fn)    orig_mgr_vt[2u + 13u];
    g_real_is_disable_val = (mgr_query_val_fn)orig_mgr_vt[2u + 14u];
    g_real_set_value      = (mgr_set_value_fn)orig_mgr_vt[2u + 17u];
    g_real_exec           = (mgr_exec_fn)     orig_mgr_vt[2u + 21u];

    g_mgr_vt_raw[2u + 3u]  = (unsigned long)(uintptr_t)&mgr_get_value_hook;
    g_mgr_vt_raw[2u + 9u]  = (unsigned long)(uintptr_t)&mgr_is_grayout_hook;
    g_mgr_vt_raw[2u + 11u] = (unsigned long)(uintptr_t)&mgr_is_grayout_val_hook;
    g_mgr_vt_raw[2u + 13u] = (unsigned long)(uintptr_t)&mgr_is_disable_hook;
    g_mgr_vt_raw[2u + 14u] = (unsigned long)(uintptr_t)&mgr_is_disable_val_hook;
    g_mgr_vt_raw[2u + 17u] = (unsigned long)(uintptr_t)&mgr_set_value_hook;
    g_mgr_vt_raw[2u + 21u] = (unsigned long)(uintptr_t)&mgr_exec_hook;

    g_orig_mgr_vptr = *mgr_inst;
    g_mgr_vptr_slot = mgr_inst;
    a7r3_dsb();
    *mgr_inst = (unsigned long)(uintptr_t)&g_mgr_vt_raw[2];
    a7r3_dsb();
    a7r3_log_hex("SDK_TAB7_MGR_HOOK=", 1UL);

    /* 4. Hook PAS_MenuListTab layout updater vtable slot */
    mlt_slot = (volatile unsigned long *)(vu2_base + VU2_MLT_UPDATE_SLOT);
    if (!a7r3_pm_writable((const void *)mlt_slot, 4u) ||
        *mlt_slot != (vu2_base + VU2_MLT_UPDATE_REAL)) {
        a7r3_log_hex("SDK_TAB7_MLT_MISMATCH=", a7r3_pm_readable((const void *)mlt_slot, 4u) ? *mlt_slot : 0UL);
        a7r3_native_tab7_remove();
        return -5;
    }
    g_orig_mlt_update = *mlt_slot;
    g_real_mlt_update = (mlt_update_fn)(vu2_base + VU2_MLT_UPDATE_REAL);
    g_mlt_place_wgt = (mlt_place_wgt_fn)(vu2_base + VU2_MLT_PLACE_WGT_REAL);
    g_mlt_get_row_cnt = (mlt_get_row_cnt_fn)(vu2_base + VU2_MLT_GET_ROW_CNT_REAL);
    a7r3_dsb();
    *mlt_slot = (unsigned long)(uintptr_t)&tab7_mlt_update_hook;
    a7r3_dsb();
    g_mlt_update_slot = mlt_slot;
    a7r3_log_hex("SDK_TAB7_MLT_HOOK=", 1UL);

    /* 4b. Hook PAS_MenuListPopup::openMenuPopup GOT in viewUnified2.so */
    {
        volatile unsigned long *pop_slot =
            (volatile unsigned long *)(vu2_base + VU2_POPUP_OPEN_GOT);
        unsigned long cur_pop = 0UL;
        if (!a7r3_pm_writable((const void *)pop_slot, 4u)) {
            a7r3_log_hex("SDK_TAB7_POPUP_MISMATCH=", 0UL);
            a7r3_native_tab7_remove();
            return -6;
        }
        cur_pop = *pop_slot;
        /* R_ARM_JUMP_SLOT may still point to .plt[0] before first popup open on cold boot. */
        if (cur_pop != (vu2_base + VU2_POPUP_OPEN_REAL) &&
            cur_pop != (vu2_base + VU2_POPUP_OPEN_PLT0)) {
            a7r3_log_hex("SDK_TAB7_POPUP_MISMATCH=", cur_pop);
            a7r3_native_tab7_remove();
            return -6;
        }
        g_orig_popup_open_got = cur_pop;
        g_real_popup_open = (popup_open_fn)(uintptr_t)(vu2_base + VU2_POPUP_OPEN_REAL);
        a7r3_dsb();
        *pop_slot = (unsigned long)(uintptr_t)&tab7_popup_open_hook;
        a7r3_dsb();
        g_popup_open_got = pop_slot;
        a7r3_log_hex("SDK_TAB7_POPUP_HOOK=", 1UL);
    }

    /* 5. Build native sub-tree & extend menu root from 6 to 7 tabs */
    build_native_tree_nodes(root->vptr);
    for (i = 0u; i < 6u; i++)
        g_root_children7[i] = root->children[i];
    g_root_children7[6] = &g_tab7_node;

    g_orig_root_children = root->children;
    g_orig_root_count = root->count;
    g_root_node = root;

    a7r3_dsb();
    root->children = g_root_children7;
    a7r3_dsb();
    root->count = 7;
    a7r3_dsb();

    g_tab7_installed = 1;
    a7r3_log_hex("SDK_TAB7_INSTALLED=", 1UL);
    return 0;
}

void a7r3_native_tab7_remove(void)
{
    if (g_root_node && g_orig_root_children) {
        if (g_root_node->selected >= 6)
            g_root_node->selected = 0;
        g_root_node->count = g_orig_root_count;
        a7r3_dsb();
        g_root_node->children = g_orig_root_children;
        a7r3_dsb();
        g_root_node = NULL;
        g_orig_root_children = NULL;
    }

    if (g_popup_open_got) {
        *g_popup_open_got = g_orig_popup_open_got;
        g_popup_open_got = NULL;
    }
    g_scan_popup_opening = 0;

    if (g_mlt_update_slot) {
        *g_mlt_update_slot = g_orig_mlt_update;
        g_mlt_update_slot = NULL;
    }
    if (g_mgr_vptr_slot) {
        *g_mgr_vptr_slot = g_orig_mgr_vptr;
        g_mgr_vptr_slot = NULL;
    }
    if (g_text_setstr_got) {
        *g_text_setstr_got = g_orig_text_setstr_got;
        g_text_setstr_got = NULL;
    }

    a7r3_dsb();
    a7r3_nanosleep_ms(30u);

    if (g_tab7_installed) {
        a7r3_log_hex("SDK_TAB7_RESTORED=", 1UL);
        g_tab7_installed = 0;
    }
}

int a7r3_native_tab7_take_stats(unsigned *out_mlt_hits, unsigned *out_mgr_hits,
                                unsigned *out_text_hits)
{
    unsigned m = g_mlt_hits;
    unsigned g = g_mgr_hits;
    unsigned t = g_text_hits;
    if (m == g_last_mlt_hits && g == g_last_mgr_hits && t == g_last_text_hits)
        return 0;
    g_last_mlt_hits = m;
    g_last_mgr_hits = g;
    g_last_text_hits = t;
    if (out_mlt_hits)
        *out_mlt_hits = m;
    if (out_mgr_hits)
        *out_mgr_hits = g;
    if (out_text_hits)
        *out_text_hits = t;
    return 1;
}
