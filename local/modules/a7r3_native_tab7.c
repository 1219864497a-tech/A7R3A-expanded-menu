#include "a7r3_native_tab7.h"
#include "a7r3_focus_bracket.h"
#include "a7r3_focus_bracket_view.h"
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
#include "a7r3_display_cal.h"
#include "a7r3_pb_wave.h"
#include "a7r3_rear_lcd60.h"
#include "a7r3_lv_wave.h"
#include "a7r3_shoot_assist.h"
#include "a7r3_shoot_assist_core.h"
extern int a7r3_frame_mask_is_ready(void);
#include "a7r3_ev_dial.h"
#include "a7r3_config.h"
#include "a7r3_double_exp.h"
#include "a7r3_radial_menu.h"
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
#define PROC_ID_EXT_PB_WAVE          0x7f22  /* V1.80: playback luma waveform */
#define PROC_ID_EXT_PBE_SUBMENU      0x7f23  /* V1.80: 相册显示增强 sub-menu */
#define PROC_ID_EXT_MASK_SUBMENU     0x7f24
#define PROC_ID_EXT_LV_WAVE          0x7f25  /* free slot; V2.10 live-view scope */
#define PROC_ID_EXT_DCAL_SUBMENU     0x7f2f
#define PROC_ID_EXT_DCAL_ENABLE      0x7f30
#define PROC_ID_EXT_DCAL_PRESET      0x7f31
#define PROC_ID_EXT_DCAL_TEMP        0x7f32
#define PROC_ID_EXT_DCAL_TINT        0x7f33
#define PROC_ID_EXT_DCAL_SAT         0x7f34
#define PROC_ID_EXT_DCAL_CONTRAST    0x7f35
#define PROC_ID_EXT_DCAL_GAMMA       0x7f36
#define PROC_ID_EXT_DCAL_RESET       0x7f37
/* V1.82: LUT Detail (PP Detail group).  The two style-3 rows (LUT细节 and
 * 详细调节) share the submenu id; style-3 ids are only queried for grayout. */
#define PROC_ID_EXT_LUTDETAIL_SUBMENU 0x7f38
#define PROC_ID_EXT_LUTDETAIL_LEVEL   0x7f39
#define PROC_ID_EXT_LUTDETAIL_MODE    0x7f3a
#define PROC_ID_EXT_LUTDETAIL_VH      0x7f3b
#define PROC_ID_EXT_LUTDETAIL_BW      0x7f3c
#define PROC_ID_EXT_LUTDETAIL_LIMIT   0x7f3d
#define PROC_ID_EXT_LUTDETAIL_CRISP   0x7f3e
#define PROC_ID_EXT_LUTDETAIL_HI      0x7f3f
#define PROC_ID_EXT_LUTDETAIL_ADJ_SUBMENU 0x7f40
/* Shoot-assist (page 4): Focus memory A-B / Timed BULB HDR / interval / bracket */
#define PROC_ID_EXT_SA_FMEM_SUB       0x7f44
#define PROC_ID_EXT_SA_FMEM_SAVE_A    0x7f45
#define PROC_ID_EXT_SA_FMEM_GO_A      0x7f46
#define PROC_ID_EXT_SA_FMEM_SAVE_B    0x7f47
#define PROC_ID_EXT_SA_FMEM_GO_B      0x7f48
#define PROC_ID_EXT_SA_TB_SUB         0x7f49
#define PROC_ID_EXT_SA_TB_SEC_OPT     0x7f4a
#define PROC_ID_EXT_SA_TB_CUSTOM_IDX  0x7f4b
#define PROC_ID_EXT_SA_TB_MODE        0x7f4c
#define PROC_ID_EXT_SA_STOP_ALL       0x7f4d
#define PROC_ID_EXT_SA_TB_STOP        0x7f4f
/* SA2: page-4 extensions, D/F controls on page 5 (0x7f50..0x7f63). */
#define PROC_ID_EXT_SA_PROGRESS       0x7f51
#define PROC_ID_EXT_SA_IVL_SUB        0x7f52
#define PROC_ID_EXT_SA_IVL_COUNT      0x7f53
#define PROC_ID_EXT_SA_IVL_SEC        0x7f54
#define PROC_ID_EXT_SA_IVL_GAP        0x7f55
#define PROC_ID_EXT_SA_IVL_MF         0x7f56
#define PROC_ID_EXT_SA_IVL_START      0x7f57
#define PROC_ID_EXT_SA_IVL_STOP       0x7f58
#define PROC_ID_EXT_SA_BRK_SUB        0x7f59
#define PROC_ID_EXT_SA_BRK_MODE       0x7f5a
#define PROC_ID_EXT_SA_BRK_EVSTEP     0x7f5b
#define PROC_ID_EXT_SA_BRK_EVNUM      0x7f5c
#define PROC_ID_EXT_SA_BRK_LNUM       0x7f5d
#define PROC_ID_EXT_SA_BRK_START      0x7f5e
#define PROC_ID_EXT_SA_BRK_STOP       0x7f5f
#define PROC_ID_EXT_EV_HOLD_KEY       0x7f60
#define PROC_ID_EXT_CFG_AUTOSAVE      0x7f61
#define PROC_ID_EXT_CFG_SAVE_NOW      0x7f62
#define PROC_ID_EXT_SA_RESET_DEFAULT  0x7f63
/* P1-1 dcal upgrade (kept from the V1.82/V1.83 tree, above the SA2 block). */
#define PROC_ID_EXT_DCAL_HUE         0x7f64
#define PROC_ID_EXT_DCAL_RGAIN       0x7f65
#define PROC_ID_EXT_DCAL_GGAIN       0x7f66
#define PROC_ID_EXT_DCAL_BGAIN       0x7f67
#define PROC_ID_EXT_DCAL_OPEN        0x7f68
#define PROC_ID_EXT_DCAL_SHORTCUT    0x7f69
#define PROC_ID_EXT_DCAL_SIDE        0x7f6a
#define PROC_ID_EXT_DCAL_S1          0x7f6b
/* V2 focus-bracket menu (structure/content from V2.22; ids of the classic
 * worktree port kept so the page-4 entry does not move).  V2's extra sidebar
 * rows live in free slots after the radial shortcut. */
#define PROC_ID_EXT_FB_SUBMENU       0x7f6c
#define PROC_ID_EXT_FB_START         0x7f6d
#define PROC_ID_EXT_FB_SHOTS         0x7f6e
#define PROC_ID_EXT_FB_STEP          0x7f6f
#define PROC_ID_EXT_FB_DIR           0x7f70
#define PROC_ID_EXT_FB_RETURN        0x7f71
#define PROC_ID_EXT_FB_GROUP         0x7f72
#define PROC_ID_EXT_BULB_OPT_SUBMENU 0x7f73
#define PROC_ID_EXT_REAR_LCD60        0x7f20  /* free slot between version and WiFi */
/* V2.10 in-camera double exposure (experimental, default off). */
#define PROC_ID_EXT_DEXP_SUBMENU     0x7f74
#define PROC_ID_EXT_DEXP_ENABLE      0x7f75
#define PROC_ID_EXT_DEXP_BLEND       0x7f76
#define PROC_ID_EXT_DEXP_GHOST       0x7f77
#define PROC_ID_EXT_DEXP_QUALITY     0x7f78
#define PROC_ID_EXT_DEXP_CLEAR       0x7f79
#define PROC_ID_EXT_DEXP_BROWSE      0x7f7a
#define PROC_ID_EXT_DEXP_HIDEKEY     0x7f7b
/* V2.10 circular quick menu shortcut selector (page 2 row 6). */
#define PROC_ID_EXT_RADIAL_SHORTCUT  0x7f7c
/* V2 focus-bracket sidebar rows. */
#define PROC_ID_EXT_FB_HUD           0x7f7d
#define PROC_ID_EXT_FB_SHORTCUT      0x7f7e
#define PROC_ID_EXT_FB_VIEW_OPEN     0x7f7f
#define PROC_ID_EXT_MAX               0x7f7f

/* Custom synthetic string resource IDs */
#define STR_SYN_BASE              0x7f010000u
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
#define STR_SYN_SFX_ITEM_BASE     0x7f010080u /* up to 64 SFX items (0x80..0xbf) */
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
#define STR_SYN_LUTVIEW_KEY_BASE  0x7f010168u /* 8 labels (shared with radial) */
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

/* V1.80: 相册显示增强（二级菜单 2 行）。
 * 取 0x1c0..0x1c5：0x180..0x193 是 LUT 强度块、0x1a0..0x1b0 是 LUT 包名块，
 * 上面的 wifi5g 用到 0x17b，所以这一段是干净的。 */
#define STR_SYN_PBE_SUB_T         0x7f0101c0u
#define STR_SYN_PBE_SUB_G         0x7f0101c1u
#define STR_SYN_PBWAVE_T          0x7f0101c2u
#define STR_SYN_PBWAVE_G          0x7f0101c3u
#define STR_SYN_PBWAVE_LUMA       0x7f0101c4u
#define STR_SYN_PBWAVE_PARADE     0x7f0101c5u
#define STR_SYN_RLCD60_T          0x7f01048bu
#define STR_SYN_RLCD60_G          0x7f01048cu
#define STR_SYN_LVWAVE_T          0x7f0104d0u
#define STR_SYN_LVWAVE_G          0x7f0104d1u
#define STR_SYN_LVWAVE_LUMA       0x7f0104d2u
#define STR_SYN_LVWAVE_PARADE     0x7f0104d3u
#define STR_SYN_LVWAVE_WAVEVEC    0x7f0104d4u
#define STR_SYN_LVWAVE_FALSECOLOR 0x7f0104d5u
#define STR_SYN_PBWAVE_WAVEVEC    0x7f01048du
#define STR_SYN_PBWAVE_FALSECOLOR 0x7f01048eu
#define STR_SYN_RADIAL_SHORTCUT_T 0x7f0104e0u
#define STR_SYN_RADIAL_SHORTCUT_G 0x7f0104e1u

/* V2.10 double exposure submenu (0x500..0x53f; free in this tree). */
#define STR_SYN_DEXP_SUB_T        0x7f010500u
#define STR_SYN_DEXP_SUB_G        0x7f010501u
#define STR_SYN_DEXP_EN_T         0x7f010502u
#define STR_SYN_DEXP_EN_G         0x7f010503u
#define STR_SYN_DEXP_BLEND_T      0x7f010504u
#define STR_SYN_DEXP_BLEND_G      0x7f010505u
#define STR_SYN_DEXP_GHOST_T      0x7f010506u
#define STR_SYN_DEXP_GHOST_G      0x7f010507u
#define STR_SYN_DEXP_QUAL_T       0x7f010508u
#define STR_SYN_DEXP_QUAL_G       0x7f010509u
#define STR_SYN_DEXP_CLR_T        0x7f01050au
#define STR_SYN_DEXP_CLR_G        0x7f01050bu
#define STR_SYN_DEXP_BR_T         0x7f01050cu
#define STR_SYN_DEXP_BR_G         0x7f01050du
#define STR_SYN_DEXP_HK_T         0x7f01050eu
#define STR_SYN_DEXP_HK_G         0x7f01050fu
#define STR_SYN_DEXP_EN_BASE      0x7f010510u /* 2 items: 关闭/开启 */
#define STR_SYN_DEXP_BLEND_BASE   0x7f010514u /* 5 items */
#define STR_SYN_DEXP_GHOST_BASE   0x7f010520u /* 4 items */
#define STR_SYN_DEXP_QUAL_BASE    0x7f010528u /* 3 items */
#define STR_SYN_DEXP_HK_BASE      0x7f010530u /* 6 items */

/* Shown by that row; keep in sync with VERSION.txt. */
#define A7R3A_BUILD_VERSION       "V1.80+SA2"

/* V1.81: screen calibration sub-menu (display_cal). */
#define STR_SYN_DCAL_SUB_T        0x7f010200u
#define STR_SYN_DCAL_SUB_G        0x7f010201u
#define STR_SYN_DCAL_ENABLE_T     0x7f010202u
#define STR_SYN_DCAL_ENABLE_G     0x7f010203u
#define STR_SYN_DCAL_PRESET_T     0x7f010204u
#define STR_SYN_DCAL_PRESET_G     0x7f010205u
#define STR_SYN_DCAL_TEMP_T       0x7f010206u
#define STR_SYN_DCAL_TEMP_G       0x7f010207u
#define STR_SYN_DCAL_TINT_T       0x7f010208u
#define STR_SYN_DCAL_TINT_G       0x7f010209u
#define STR_SYN_DCAL_SAT_T        0x7f01020au
#define STR_SYN_DCAL_SAT_G        0x7f01020bu
#define STR_SYN_DCAL_CONTRAST_T   0x7f01020cu
#define STR_SYN_DCAL_CONTRAST_G   0x7f01020du
#define STR_SYN_DCAL_GAMMA_T      0x7f01020eu
#define STR_SYN_DCAL_GAMMA_G      0x7f01020fu
#define STR_SYN_DCAL_RESET_T      0x7f010210u
#define STR_SYN_DCAL_RESET_G      0x7f010211u
#define STR_SYN_DCAL_PRESET_BASE  0x7f010220u /* 6 preset names */
#define STR_SYN_DCAL_LVL_BASE     0x7f010240u /* 61 levels: -30..+30 */

/* V1.82: LUT Detail menu strings.  DCAL's level labels end at 0x27c, so this
 * block takes 0x280..0x2c3 and stays clear of the LUT row block (0x100..0x140),
 * the strength/pack/PBE blocks and every other synthetic range. */
#define STR_SYN_LUTDET_T          0x7f010280u
#define STR_SYN_LUTDET_G          0x7f010281u
#define STR_SYN_LUTDET_ADJ_T      0x7f010282u
#define STR_SYN_LUTDET_ADJ_G      0x7f010283u
#define STR_SYN_LUTDET_LEVEL_T    0x7f010284u
#define STR_SYN_LUTDET_LEVEL_G    0x7f010285u
#define STR_SYN_LUTDET_MODE_T     0x7f010286u
#define STR_SYN_LUTDET_MODE_G     0x7f010287u
#define STR_SYN_LUTDET_VH_T       0x7f010288u
#define STR_SYN_LUTDET_VH_G       0x7f010289u
#define STR_SYN_LUTDET_BW_T       0x7f01028au
#define STR_SYN_LUTDET_BW_G       0x7f01028bu
#define STR_SYN_LUTDET_LIMIT_T    0x7f01028cu
#define STR_SYN_LUTDET_LIMIT_G    0x7f01028du
#define STR_SYN_LUTDET_CRISP_T    0x7f01028eu
#define STR_SYN_LUTDET_CRISP_G    0x7f01028fu
#define STR_SYN_LUTDET_HI_T       0x7f010290u
#define STR_SYN_LUTDET_HI_G       0x7f010291u

#define STR_SYN_LUTDET_LEVEL_BASE 0x7f010294u /* 15: -7..+7 */
#define STR_SYN_LUTDET_VH_BASE    0x7f0102a3u /* 5: -2..+2 */
#define STR_SYN_LUTDET_MODE_BASE  0x7f0102a8u /* 2: 自动 / 手动 */
#define STR_SYN_LUTDET_BW_BASE    0x7f0102aau /* 5: Type1..Type5 */
#define STR_SYN_LUTDET_LIMIT_BASE 0x7f0102afu /* 8: 0..7 */
#define STR_SYN_LUTDET_CRISP_BASE 0x7f0102b7u /* 8: 0..7 */
#define STR_SYN_LUTDET_HI_BASE    0x7f0102bfu /* 5: 0..4 */

/* P1-1 dcal upgrade strings (0x2c4..0x2dc; below the SA2 blocks at 0x300+). */
#define STR_SYN_DCAL_HUE_T        0x7f0102c4u
#define STR_SYN_DCAL_HUE_G        0x7f0102c5u
#define STR_SYN_DCAL_RGAIN_T      0x7f0102c6u
#define STR_SYN_DCAL_RGAIN_G      0x7f0102c7u
#define STR_SYN_DCAL_GGAIN_T      0x7f0102c8u
#define STR_SYN_DCAL_GGAIN_G      0x7f0102c9u
#define STR_SYN_DCAL_BGAIN_T      0x7f0102cau
#define STR_SYN_DCAL_BGAIN_G      0x7f0102cbu
#define STR_SYN_DCAL_OPEN_T       0x7f0102ccu
#define STR_SYN_DCAL_OPEN_G       0x7f0102cdu
#define STR_SYN_DCAL_KEY_T        0x7f0102ceu
#define STR_SYN_DCAL_KEY_G        0x7f0102cfu
#define STR_SYN_DCAL_SIDE_T       0x7f0102d0u
#define STR_SYN_DCAL_SIDE_G       0x7f0102d1u
#define STR_SYN_DCAL_S1_T         0x7f0102d2u
#define STR_SYN_DCAL_S1_G         0x7f0102d3u
#define STR_SYN_DCAL_KEY_BASE     0x7f0102d4u /* 7 shortcut labels */
#define STR_SYN_DCAL_SIDE_BASE    0x7f0102dbu /* 2 side labels */

/* V2 focus-bracket submenu.  0x1d4..0x1f5 kept from the classic port;
 * V2's new sidebar strings use the free 0x4e2..0x4e7 window, and the 9-entry
 * shots table / 10-entry step table moved to 0x540 / 0x550 so they no longer
 * overlap the DEXP block at 0x500..0x53f. */
#define STR_SYN_FB_SUB_T          0x7f0101d4u
#define STR_SYN_FB_SUB_G          0x7f0101d5u
#define STR_SYN_FB_START_T        0x7f0101d6u
#define STR_SYN_FB_START_G        0x7f0101d7u
#define STR_SYN_FB_SHOTS_T        0x7f0101d8u
#define STR_SYN_FB_SHOTS_G        0x7f0101d9u
#define STR_SYN_FB_STEP_T         0x7f0101dau
#define STR_SYN_FB_STEP_G         0x7f0101dbu
#define STR_SYN_FB_DIR_T          0x7f0101dcu
#define STR_SYN_FB_DIR_G          0x7f0101ddu
#define STR_SYN_FB_DIR_FAR        0x7f0101deu
#define STR_SYN_FB_DIR_NEAR       0x7f0101dfu
#define STR_SYN_FB_RET_T          0x7f0101e0u
#define STR_SYN_FB_RET_G          0x7f0101e1u
#define STR_SYN_FB_GRP_T          0x7f0101f4u
#define STR_SYN_FB_GRP_G          0x7f0101f5u
#define STR_SYN_FB_HUD_T          0x7f0104e2u
#define STR_SYN_FB_HUD_G          0x7f0104e3u
#define STR_SYN_FB_KEY_T          0x7f0104e4u
#define STR_SYN_FB_KEY_G          0x7f0104e5u
#define STR_SYN_FB_OPEN_T         0x7f0104e6u
#define STR_SYN_FB_OPEN_G         0x7f0104e7u
#define STR_SYN_FB_SHOTS_BASE     0x7f010540u /* 9 items: 5..21 */
#define STR_SYN_FB_STEP_BASE      0x7f010550u /* 10 items: 1..10 steps */

/* Shoot-assist (Tab7 page 4): 0x7f010300..0x7f0103f4 (tab7_text_setstr_hook
 * range limit raised from 0x7f0102ff to 0x7f0103ff). */
#define STR_SYN_SA_FMEM_SUB_T     0x7f010306u
#define STR_SYN_SA_FMEM_SUB_G     0x7f010307u
#define STR_SYN_SA_FMEM_SAVE_A_T  0x7f010308u
#define STR_SYN_SA_FMEM_GO_A_T    0x7f010309u
#define STR_SYN_SA_FMEM_SAVE_B_T  0x7f01030au
#define STR_SYN_SA_FMEM_GO_B_T    0x7f01030bu
#define STR_SYN_SA_TB_SUB_T       0x7f01030cu
#define STR_SYN_SA_TB_SEC_T       0x7f01030du
#define STR_SYN_SA_TB_SEC_G       0x7f01030eu
#define STR_SYN_SA_TB_CUST_T      0x7f01030fu
#define STR_SYN_SA_TB_CUST_G      0x7f010310u
#define STR_SYN_SA_TB_MODE_T      0x7f010311u
#define STR_SYN_SA_TB_MODE_G      0x7f010312u
#define STR_SYN_SA_TB_STOP_T      0x7f010313u
#define STR_SYN_SA_STOP_ALL_T     0x7f010314u
#define STR_SYN_SA_STOP_ALL_G     0x7f010315u

#define STR_SYN_SA_TB_SEC_BASE    0x7f010340u /* 14 items: 0x340..0x34d */
#define STR_SYN_SA_TB_CUST_BASE   0x7f010350u /* 33 items: 0x350..0x370 */
#define STR_SYN_SA_TB_MODE_BASE   0x7f010380u /* 3 items: 0x380..0x382 */

/* Dynamic guide strings: resolved at lookup time from sa_core live state. */
#define STR_SYN_SA_FMEM_A_LIVE    0x7f0103f1u
#define STR_SYN_SA_FMEM_B_LIVE    0x7f0103f2u
#define STR_SYN_SA_TB_LIVE        0x7f0103f3u
#define STR_SYN_SA_STATUS_MSG     0x7f0103f4u

/* SA2 synthetic strings: 0x7f010400..0x7f01043f fixed titles/guides,
 * 0x7f010440..0x7f010443 dynamic guides, 0x7f010450..0x7f010488 option labels.
 * tab7_text_setstr_hook upper bound raised to 0x7f0107ff. */
#define STR_SYN_SA_PROG_T         0x7f010403u
#define STR_SYN_SA_PROG_G         0x7f010404u
#define STR_SYN_SA_IVL_SUB_T      0x7f010405u
#define STR_SYN_SA_IVL_SUB_G      0x7f010406u
#define STR_SYN_SA_IVL_COUNT_T    0x7f010407u
#define STR_SYN_SA_IVL_SEC_T      0x7f010408u
#define STR_SYN_SA_IVL_SEC_G      0x7f010409u
#define STR_SYN_SA_IVL_GAP_T      0x7f01040au
#define STR_SYN_SA_IVL_GAP_G      0x7f01040bu
#define STR_SYN_SA_IVL_MF_T       0x7f01040cu
#define STR_SYN_SA_IVL_MF_G       0x7f01040du
#define STR_SYN_SA_IVL_START_T    0x7f01040eu
#define STR_SYN_SA_IVL_START_G    0x7f01040fu
#define STR_SYN_SA_IVL_STOP_T     0x7f010410u
#define STR_SYN_SA_BRK_SUB_T      0x7f010411u
#define STR_SYN_SA_BRK_SUB_G      0x7f010412u
#define STR_SYN_SA_BRK_MODE_T     0x7f010413u
#define STR_SYN_SA_BRK_MODE_G     0x7f010414u
#define STR_SYN_SA_BRK_STEP_T     0x7f010415u
#define STR_SYN_SA_BRK_STEP_G     0x7f010416u
#define STR_SYN_SA_BRK_ENUM_T     0x7f010417u
#define STR_SYN_SA_BRK_ENUM_G     0x7f010418u
#define STR_SYN_SA_BRK_LNUM_T     0x7f010419u
#define STR_SYN_SA_BRK_LNUM_G     0x7f01041au
#define STR_SYN_SA_BRK_START_T    0x7f01041bu
#define STR_SYN_SA_BRK_START_G    0x7f01041cu
#define STR_SYN_SA_BRK_STOP_T     0x7f01041du
#define STR_SYN_EV_HOLD_T         0x7f01041eu
#define STR_SYN_EV_HOLD_G         0x7f01041fu
#define STR_SYN_CFG_AUTO_T        0x7f010420u
#define STR_SYN_CFG_AUTO_G        0x7f010421u
#define STR_SYN_CFG_SAVE_T        0x7f010422u
#define STR_SYN_CFG_SAVE_G        0x7f010423u
#define STR_SYN_SA_RESET_T        0x7f010424u
#define STR_SYN_SA_RESET_G        0x7f010425u
#define STR_SYN_SA_ONOFF_G        0x7f010426u

#define STR_SYN_EV_HOLD_LIVE      0x7f010440u
#define STR_SYN_CFG_LIVE          0x7f010441u
#define STR_SYN_SA_BRK_LIVE       0x7f010442u
#define STR_SYN_SA_IVL_LIVE       0x7f010443u

#define STR_SYN_SA_ONOFF_BASE     0x7f010453u /* 2: 0x453..0x454 (idx=value: 0=off, 1=on) */
#define STR_SYN_SA_IVL_COUNT_BASE 0x7f010455u /* 7: 0x455..0x45b */
#define STR_SYN_SA_IVL_SEC_BASE   0x7f01045cu /* 11: 0x45c..0x466 */
#define STR_SYN_SA_IVL_GAP_BASE   0x7f010467u /* 7: 0x467..0x46d */
#define STR_SYN_SA_BRK_MODE_BASE  0x7f01046eu /* 2: 0x46e..0x46f */
#define STR_SYN_SA_BRK_STEP_BASE  0x7f010470u /* 3: 0x470..0x472 */
#define STR_SYN_SA_BRK_ENUM_BASE  0x7f010473u /* 3: 0x473..0x475 */
#define STR_SYN_SA_BRK_LNUM_BASE  0x7f010476u /* 4: 0x476..0x479 */
#define STR_SYN_SA_BRK_START_BASE 0x7f01047au /* 2: 0x47a..0x47b */
#define STR_SYN_SA_IVL_START_BASE 0x7f01047cu /* 2: 0x47c..0x47d */
#define STR_SYN_EV_HOLD_BASE      0x7f01047eu /* 9: 0x47e..0x486 */
#define STR_SYN_SA_RESET_BASE     0x7f010487u /* 2: 0x487..0x488 */
#define STR_SYN_BULB_OPT_SUB_T    0x7f010489u
#define STR_SYN_BULB_OPT_SUB_G    0x7f01048au

static const char *const g_dcal_lvl_labels[61] = {
    "-30", "-29", "-28", "-27", "-26", "-25", "-24", "-23", "-22", "-21", "-20", "-19", "-18", "-17", "-16", "-15", "-14", "-13", "-12", "-11", "-10", "-9", "-8", "-7", "-6", "-5", "-4", "-3", "-2", "-1", "+0", "+1", "+2", "+3", "+4", "+5", "+6", "+7", "+8", "+9", "+10", "+11", "+12", "+13", "+14", "+15", "+16", "+17", "+18", "+19", "+20", "+21", "+22", "+23", "+24", "+25", "+26", "+27", "+28", "+29", "+30",
};
static const char *const g_dcal_preset_labels[6] = {
    "自定义", "D65 标准", "苹果 P3", "清晰冷白", "户外高对比", "低饱和"
};
/* P1-1: dcal sidebar shortcut / side option labels (same order as lut view). */
static const char *const g_dcal_key_labels[7] = {
    "关闭", "长按 Fn", "长按 MENU", "长按 C1", "长按 C2", "长按 C3", "长按 C4"
};
static const char *const g_dcal_side_labels[2] = { "左侧", "右侧" };

/* V2.10 double exposure option labels. */
static const char *const g_dexp_en_labels[2] = { "关闭", "开启" };
static const char *const g_dexp_blend_labels[A7R3_DEXP_BLEND_COUNT] = {
    "平均 (Average)", "叠加 (Add)", "滤色 (Screen)", "变亮 (Lighten)", "变暗 (Darken)"
};
static const char *const g_dexp_ghost_labels[A7R3_DEXP_GHOST_COUNT] = {
    "关闭", "25%", "40%", "55%"
};
static const char *const g_dexp_qual_labels[A7R3_DEXP_QUAL_COUNT] = {
    "标准 (85)", "精细 (92)", "超精细 (96)"
};
static const char *const g_dexp_hk_labels[A7R3_DEXP_HKEY_COUNT] = {
    "关闭", "C1", "C2", "C3", "C4(删除)", "AEL"
};

/* LUT Detail option labels (all ranges are contiguous under their BASE id). */
static const char *const g_lutdet_level_labels[15] = {
    "-7", "-6", "-5", "-4", "-3", "-2", "-1", "0",
    "+1", "+2", "+3", "+4", "+5", "+6", "+7"
};
static const char *const g_lutdet_vh_labels[5] = {
    "-2", "-1", "0", "+1", "+2"
};
static const char *const g_lutdet_mode_labels[2] = {
    "自动", "手动"
};
static const char *const g_lutdet_bw_labels[5] = {
    "Type1", "Type2", "Type3", "Type4", "Type5"
};
static const char *const g_lutdet_limit_labels[8] = {
    "0", "1", "2", "3", "4", "5", "6", "7"
};
static const char *const g_lutdet_crisp_labels[8] = {
    "0", "1", "2", "3", "4", "5", "6", "7"
};
static const char *const g_lutdet_hi_labels[5] = {
    "0", "1", "2", "3", "4"
};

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
static int g_tab7_lut_autoscan_done;
static int g_tab7_lut_autoscan_tries;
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

static const struct cmn_setting_prop_rec g_page4_recs[] = {
    { 0x00, 0, STR_SYN_TAB_TITLE },
    { 0x06, 0, STR_SYN_TAB_TITLE },
    { 0x0b, 1, 4u },
};
static const struct cmn_setting_props g_page4_props = { g_page4_recs, 3 };

static const struct cmn_setting_prop_rec g_page5_recs[] = {
    { 0x00, 0, STR_SYN_TAB_TITLE },
    { 0x06, 0, STR_SYN_TAB_TITLE },
    { 0x0b, 1, 5u },
};
static const struct cmn_setting_props g_page5_props = { g_page5_recs, 3 };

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
/* V2.10 circular quick-menu shortcut selector (page 2 row 6). */
DECL_TOGGLE_ITEM(g_p2_radial_key, STR_SYN_RADIAL_SHORTCUT_T, STR_SYN_RADIAL_SHORTCUT_G,
                 PROC_ID_EXT_RADIAL_SHORTCUT)

/* V1.80: 相册显示增强 —— 第 1 页第 3 行改成一个二级菜单（相册焦点 + 波形图），
 * 与上游结构一致：原来那一行「回放对焦」变成菜单里的第 1 项。 */
DECL_SUBMENU_ITEM(g_sub_pbe_root, STR_SYN_PBE_SUB_T, STR_SYN_PBE_SUB_G, PROC_ID_EXT_PBE_SUBMENU)
DECL_TOGGLE_ITEM(g_pbwave, STR_SYN_PBWAVE_T, STR_SYN_PBWAVE_G, PROC_ID_EXT_PB_WAVE)
DECL_TOGGLE_ITEM(g_rlcd60, STR_SYN_RLCD60_T, STR_SYN_RLCD60_G, PROC_ID_EXT_REAR_LCD60)
DECL_TOGGLE_ITEM(g_lvwave, STR_SYN_LVWAVE_T, STR_SYN_LVWAVE_G, PROC_ID_EXT_LV_WAVE)

/* A7R3A: style-3 sub-menu roots (native PAS_MenuListCategorizedItem). */
DECL_SUBMENU_ITEM(g_sub_mask_root, STR_SYN_MASK_T, STR_SYN_MASK_G, PROC_ID_EXT_MASK_SUBMENU)
DECL_SUBMENU_ITEM(g_sub_sfx_root, STR_SYN_SFX_SUB_T, STR_SYN_SFX_SUB_G, PROC_ID_EXT_SFX_SUBMENU)
DECL_SUBMENU_ITEM(g_sub_lut_root, STR_SYN_LUT_SUB_T, STR_SYN_LUT_SUB_G, PROC_ID_EXT_LUT_SUBMENU)
DECL_SUBMENU_ITEM(g_sub_dcal_root, STR_SYN_DCAL_SUB_T, STR_SYN_DCAL_SUB_G, PROC_ID_EXT_DCAL_SUBMENU)
/* V1.82: LUT 细节 submenu and its nested 详细调节 submenu (both one page). */
DECL_SUBMENU_ITEM(g_sub_lut_detail_root, STR_SYN_LUTDET_T, STR_SYN_LUTDET_G, PROC_ID_EXT_LUTDETAIL_SUBMENU)
DECL_SUBMENU_ITEM(g_sub_lut_detail_adj_root, STR_SYN_LUTDET_ADJ_T, STR_SYN_LUTDET_ADJ_G, PROC_ID_EXT_LUTDETAIL_ADJ_SUBMENU)

/* V2.10 in-camera double exposure (page 4 submenu, default off). */
DECL_SUBMENU_ITEM(g_sub_dexp_root, STR_SYN_DEXP_SUB_T, STR_SYN_DEXP_SUB_G, PROC_ID_EXT_DEXP_SUBMENU)
DECL_TOGGLE_ITEM(g_dexp_en,    STR_SYN_DEXP_EN_T,    STR_SYN_DEXP_EN_G,    PROC_ID_EXT_DEXP_ENABLE)
DECL_TOGGLE_ITEM(g_dexp_blend, STR_SYN_DEXP_BLEND_T, STR_SYN_DEXP_BLEND_G, PROC_ID_EXT_DEXP_BLEND)
DECL_TOGGLE_ITEM(g_dexp_ghost, STR_SYN_DEXP_GHOST_T, STR_SYN_DEXP_GHOST_G, PROC_ID_EXT_DEXP_GHOST)
DECL_TOGGLE_ITEM(g_dexp_qual,  STR_SYN_DEXP_QUAL_T,  STR_SYN_DEXP_QUAL_G,  PROC_ID_EXT_DEXP_QUALITY)
DECL_TOGGLE_ITEM(g_dexp_hk,    STR_SYN_DEXP_HK_T,    STR_SYN_DEXP_HK_G,    PROC_ID_EXT_DEXP_HIDEKEY)
DECL_EXEC_ITEM  (g_dexp_clr,   STR_SYN_DEXP_CLR_T,   STR_SYN_DEXP_CLR_G,   PROC_ID_EXT_DEXP_CLEAR)
DECL_EXEC_ITEM  (g_dexp_br,    STR_SYN_DEXP_BR_T,    STR_SYN_DEXP_BR_G,    PROC_ID_EXT_DEXP_BROWSE)

/* Shoot-assist page 4 (Tab7 第 4 页) */
DECL_SUBMENU_ITEM(g_sa_sub_tb,   STR_SYN_SA_TB_SUB_T,   STR_SYN_SA_TB_LIVE,   PROC_ID_EXT_SA_TB_SUB)
DECL_TOGGLE_ITEM (g_sa_tb_sec_row,   STR_SYN_SA_TB_SEC_T,   STR_SYN_SA_TB_SEC_G,   PROC_ID_EXT_SA_TB_SEC_OPT)
DECL_TOGGLE_ITEM (g_sa_tb_cust_row,  STR_SYN_SA_TB_CUST_T,  STR_SYN_SA_TB_CUST_G,  PROC_ID_EXT_SA_TB_CUSTOM_IDX)
DECL_TOGGLE_ITEM (g_sa_tb_mode_row,  STR_SYN_SA_TB_MODE_T,  STR_SYN_SA_TB_MODE_G,  PROC_ID_EXT_SA_TB_MODE)
DECL_EXEC_ITEM   (g_sa_tb_stop,  STR_SYN_SA_TB_STOP_T,  STR_SYN_SA_TB_LIVE,    PROC_ID_EXT_SA_TB_STOP)
DECL_EXEC_ITEM   (g_sa_stop_all, STR_SYN_SA_STOP_ALL_T, STR_SYN_SA_STATUS_MSG, PROC_ID_EXT_SA_STOP_ALL)

/* SA2 page 4 additions: interval timer.  Timed BULB moved under the
 * "B门选项" submenu; the progress-window toggle lives on page 4. */
DECL_SUBMENU_ITEM(g_sa_sub_ivl,  STR_SYN_SA_IVL_SUB_T,  STR_SYN_SA_IVL_LIVE, PROC_ID_EXT_SA_IVL_SUB)
DECL_TOGGLE_ITEM (g_sa_ivl_count_row, STR_SYN_SA_IVL_COUNT_T, STR_SYN_SA_IVL_LIVE,     PROC_ID_EXT_SA_IVL_COUNT)
DECL_TOGGLE_ITEM (g_sa_ivl_sec_row,   STR_SYN_SA_IVL_SEC_T,   STR_SYN_SA_IVL_SEC_G,    PROC_ID_EXT_SA_IVL_SEC)
DECL_TOGGLE_ITEM (g_sa_ivl_gap_row,   STR_SYN_SA_IVL_GAP_T,   STR_SYN_SA_IVL_GAP_G,    PROC_ID_EXT_SA_IVL_GAP)
DECL_TOGGLE_ITEM (g_sa_ivl_mf_row,    STR_SYN_SA_IVL_MF_T,    STR_SYN_SA_IVL_MF_G,     PROC_ID_EXT_SA_IVL_MF)
DECL_TOGGLE_ITEM (g_sa_ivl_start_row, STR_SYN_SA_IVL_START_T, STR_SYN_SA_IVL_LIVE,     PROC_ID_EXT_SA_IVL_START)
DECL_EXEC_ITEM   (g_sa_ivl_stop_row,  STR_SYN_SA_IVL_STOP_T,  STR_SYN_SA_IVL_LIVE,     PROC_ID_EXT_SA_IVL_STOP)

/* SA2 page 5: EV Hold + SD config persistence */
DECL_TOGGLE_ITEM(g_ev_hold_row,  STR_SYN_EV_HOLD_T,    STR_SYN_EV_HOLD_LIVE, PROC_ID_EXT_EV_HOLD_KEY)
DECL_TOGGLE_ITEM(g_cfg_auto_row, STR_SYN_CFG_AUTO_T,   STR_SYN_CFG_LIVE,    PROC_ID_EXT_CFG_AUTOSAVE)
DECL_EXEC_ITEM  (g_cfg_save_row, STR_SYN_CFG_SAVE_T,   STR_SYN_CFG_LIVE,    PROC_ID_EXT_CFG_SAVE_NOW)
DECL_TOGGLE_ITEM(g_sa_prog_row,  STR_SYN_SA_PROG_T,    STR_SYN_SA_PROG_G,   PROC_ID_EXT_SA_PROGRESS)

/* B门选项: BULB 14-bit RAW + timed BULB HDR in one submenu. */
DECL_SUBMENU_ITEM(g_sub_bulb_root, STR_SYN_BULB_OPT_SUB_T, STR_SYN_BULB_OPT_SUB_G,
                  PROC_ID_EXT_BULB_OPT_SUBMENU)

/* V1.81: screen calibration rows (menu pages 1/2) */
DECL_TOGGLE_ITEM(g_dcal_enable, STR_SYN_DCAL_ENABLE_T, STR_SYN_DCAL_ENABLE_G, PROC_ID_EXT_DCAL_ENABLE)
DECL_TOGGLE_ITEM(g_dcal_preset, STR_SYN_DCAL_PRESET_T, STR_SYN_DCAL_PRESET_G, PROC_ID_EXT_DCAL_PRESET)
DECL_TOGGLE_ITEM(g_dcal_temp,   STR_SYN_DCAL_TEMP_T,   STR_SYN_DCAL_TEMP_G,   PROC_ID_EXT_DCAL_TEMP)
DECL_TOGGLE_ITEM(g_dcal_tint,   STR_SYN_DCAL_TINT_T,   STR_SYN_DCAL_TINT_G,   PROC_ID_EXT_DCAL_TINT)
DECL_TOGGLE_ITEM(g_dcal_sat,    STR_SYN_DCAL_SAT_T,    STR_SYN_DCAL_SAT_G,    PROC_ID_EXT_DCAL_SAT)
DECL_TOGGLE_ITEM(g_dcal_con,    STR_SYN_DCAL_CONTRAST_T, STR_SYN_DCAL_CONTRAST_G, PROC_ID_EXT_DCAL_CONTRAST)
DECL_TOGGLE_ITEM(g_dcal_gamma,  STR_SYN_DCAL_GAMMA_T,  STR_SYN_DCAL_GAMMA_G,  PROC_ID_EXT_DCAL_GAMMA)
DECL_EXEC_ITEM  (g_dcal_reset,  STR_SYN_DCAL_RESET_T,  STR_SYN_DCAL_RESET_G,  PROC_ID_EXT_DCAL_RESET)
/* P1-1: new axes + live sidebar rows. */
DECL_TOGGLE_ITEM(g_dcal_hue,   STR_SYN_DCAL_HUE_T,   STR_SYN_DCAL_HUE_G,   PROC_ID_EXT_DCAL_HUE)
DECL_TOGGLE_ITEM(g_dcal_rgain, STR_SYN_DCAL_RGAIN_T, STR_SYN_DCAL_RGAIN_G, PROC_ID_EXT_DCAL_RGAIN)
DECL_TOGGLE_ITEM(g_dcal_ggain, STR_SYN_DCAL_GGAIN_T, STR_SYN_DCAL_GGAIN_G, PROC_ID_EXT_DCAL_GGAIN)
DECL_TOGGLE_ITEM(g_dcal_bgain, STR_SYN_DCAL_BGAIN_T, STR_SYN_DCAL_BGAIN_G, PROC_ID_EXT_DCAL_BGAIN)
DECL_EXEC_ITEM  (g_dcal_open,  STR_SYN_DCAL_OPEN_T,  STR_SYN_DCAL_OPEN_G,  PROC_ID_EXT_DCAL_OPEN)
DECL_TOGGLE_ITEM(g_dcal_key,   STR_SYN_DCAL_KEY_T,   STR_SYN_DCAL_KEY_G,   PROC_ID_EXT_DCAL_SHORTCUT)
DECL_TOGGLE_ITEM(g_dcal_side,  STR_SYN_DCAL_SIDE_T,  STR_SYN_DCAL_SIDE_G,  PROC_ID_EXT_DCAL_SIDE)
DECL_TOGGLE_ITEM(g_dcal_s1,    STR_SYN_DCAL_S1_T,    STR_SYN_DCAL_S1_G,    PROC_ID_EXT_DCAL_S1)

/* V2 focus-bracket submenu rows (own Tab7 page 6 in this tree). */
DECL_SUBMENU_ITEM(g_sub_fb_root, STR_SYN_FB_SUB_T, STR_SYN_FB_SUB_G, PROC_ID_EXT_FB_SUBMENU)
DECL_EXEC_ITEM  (g_fb_start, STR_SYN_FB_START_T, STR_SYN_FB_START_G, PROC_ID_EXT_FB_START)
DECL_TOGGLE_ITEM(g_fb_shots, STR_SYN_FB_SHOTS_T, STR_SYN_FB_SHOTS_G, PROC_ID_EXT_FB_SHOTS)
DECL_TOGGLE_ITEM(g_fb_step,  STR_SYN_FB_STEP_T,  STR_SYN_FB_STEP_G,  PROC_ID_EXT_FB_STEP)
DECL_TOGGLE_ITEM(g_fb_dir,   STR_SYN_FB_DIR_T,   STR_SYN_FB_DIR_G,   PROC_ID_EXT_FB_DIR)
DECL_TOGGLE_ITEM(g_fb_ret,   STR_SYN_FB_RET_T,   STR_SYN_FB_RET_G,   PROC_ID_EXT_FB_RETURN)
DECL_TOGGLE_ITEM(g_fb_grp,   STR_SYN_FB_GRP_T,   STR_SYN_FB_GRP_G,   PROC_ID_EXT_FB_GROUP)
DECL_TOGGLE_ITEM(g_fb_hud,   STR_SYN_FB_HUD_T,   STR_SYN_FB_HUD_G,   PROC_ID_EXT_FB_HUD)
DECL_TOGGLE_ITEM(g_fb_key,   STR_SYN_FB_KEY_T,   STR_SYN_FB_KEY_G,   PROC_ID_EXT_FB_SHORTCUT)
DECL_EXEC_ITEM  (g_fb_open,  STR_SYN_FB_OPEN_T,  STR_SYN_FB_OPEN_G,  PROC_ID_EXT_FB_VIEW_OPEN)

DECL_TOGGLE_ITEM(g_p3_lut_pack, STR_SYN_LUT_PACK_T, STR_SYN_LUT_PACK_G, PROC_ID_EXT_LUT_PACK)
DECL_TOGGLE_ITEM(g_p3_lut_sel,  STR_SYN_LUT_SEL_T,  STR_SYN_LUT_SEL_G,  PROC_ID_EXT_LUT_SELECT)
DECL_TOGGLE_ITEM(g_p3_lut_str,  STR_SYN_LUT_STR_T,  STR_SYN_LUT_STR_G,  PROC_ID_EXT_LUT_STRENGTH)
DECL_TOGGLE_ITEM(g_p3_lut_con,  STR_SYN_LUT_CON_T,  STR_SYN_LUT_CON_G,  PROC_ID_EXT_LUT_CONTRAST)
DECL_TOGGLE_ITEM(g_p3_lut_sat,  STR_SYN_LUT_SAT_T,  STR_SYN_LUT_SAT_G,  PROC_ID_EXT_LUT_SAT)
DECL_TOGGLE_ITEM(g_p3_lut_hi,   STR_SYN_LUT_HI_T,   STR_SYN_LUT_HI_G,   PROC_ID_EXT_LUT_HI)
DECL_TOGGLE_ITEM(g_p3_lut_sh,   STR_SYN_LUT_SH_T,   STR_SYN_LUT_SH_G,   PROC_ID_EXT_LUT_SH)
DECL_TOGGLE_ITEM(g_p3_lut_fade, STR_SYN_LUT_FADE_T, STR_SYN_LUT_FADE_G, PROC_ID_EXT_LUT_FADE)
DECL_TOGGLE_ITEM(g_p3_lut_scan, STR_SYN_LUT_SCAN_T, STR_SYN_LUT_SCAN_G, PROC_ID_EXT_LUT_RESCAN)

/* V1.82: LUT Detail value rows (all style 0: Enter opens the option popup). */
DECL_TOGGLE_ITEM(g_lutdet_level, STR_SYN_LUTDET_LEVEL_T, STR_SYN_LUTDET_LEVEL_G, PROC_ID_EXT_LUTDETAIL_LEVEL)
DECL_TOGGLE_ITEM(g_lutdet_mode,  STR_SYN_LUTDET_MODE_T,  STR_SYN_LUTDET_MODE_G,  PROC_ID_EXT_LUTDETAIL_MODE)
DECL_TOGGLE_ITEM(g_lutdet_vh,    STR_SYN_LUTDET_VH_T,    STR_SYN_LUTDET_VH_G,    PROC_ID_EXT_LUTDETAIL_VH)
DECL_TOGGLE_ITEM(g_lutdet_bw,    STR_SYN_LUTDET_BW_T,    STR_SYN_LUTDET_BW_G,    PROC_ID_EXT_LUTDETAIL_BW)
DECL_TOGGLE_ITEM(g_lutdet_limit, STR_SYN_LUTDET_LIMIT_T, STR_SYN_LUTDET_LIMIT_G, PROC_ID_EXT_LUTDETAIL_LIMIT)
DECL_TOGGLE_ITEM(g_lutdet_crisp, STR_SYN_LUTDET_CRISP_T, STR_SYN_LUTDET_CRISP_G, PROC_ID_EXT_LUTDETAIL_CRISP)
DECL_TOGGLE_ITEM(g_lutdet_hi,    STR_SYN_LUTDET_HI_T,    STR_SYN_LUTDET_HI_G,    PROC_ID_EXT_LUTDETAIL_HI)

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
DECL_OPT_REC(g_opt_on_rlcd60,  SONY_STR_ON,  STR_SYN_RLCD60_G, SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_rlcd60, SONY_STR_OFF, STR_SYN_RLCD60_G, SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_lvwave_m0, STR_SYN_SFX_MODE_OFF,   STR_SYN_LVWAVE_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_lvwave_m1, STR_SYN_LVWAVE_LUMA,    STR_SYN_LVWAVE_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_lvwave_m2, STR_SYN_LVWAVE_PARADE,  STR_SYN_LVWAVE_G, 0u, 0u, 2u)
DECL_OPT_REC(g_opt_lvwave_m3, STR_SYN_LVWAVE_WAVEVEC, STR_SYN_LVWAVE_G, 0u, 0u, 3u)
DECL_OPT_REC(g_opt_lvwave_m4, STR_SYN_LVWAVE_FALSECOLOR, STR_SYN_LVWAVE_G, 0u, 0u, 4u)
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

/* Live-view framing mask options (0=Off, 1=1:1, 2=2.35:1).  The old 4:3
 * choice was removed: the A7R3A panel is 640x480 (4:3), so it never drew a
 * mask.  Stored CONFIG.CFG values 2/3 stay compatible with 1:1 / 2.35:1. */
DECL_OPT_REC(g_opt_mask_m0, STR_SYN_SFX_MODE_OFF, STR_SYN_MASK_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_mask_m2, STR_SYN_MASK_11,      STR_SYN_MASK_G, 0u, 0u, 2u)
DECL_OPT_REC(g_opt_mask_m3, STR_SYN_MASK_235,     STR_SYN_MASK_G, 0u, 0u, 3u)

/* V1.77: 5GHz Wi-Fi (0=关闭, 1=自动, 2/3/4/5 = 信道 36/44/149/161) */
DECL_OPT_REC(g_opt_wifi5g_m0, STR_SYN_SFX_MODE_OFF, STR_SYN_WIFI5G_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_wifi5g_m1, STR_SYN_WIFI5G_AUTO,  STR_SYN_WIFI5G_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_wifi5g_m2, STR_SYN_WIFI5G_CH36,  STR_SYN_WIFI5G_G, 0u, 0u, 2u)
DECL_OPT_REC(g_opt_wifi5g_m3, STR_SYN_WIFI5G_CH44,  STR_SYN_WIFI5G_G, 0u, 0u, 3u)
DECL_OPT_REC(g_opt_wifi5g_m4, STR_SYN_WIFI5G_CH149, STR_SYN_WIFI5G_G, 0u, 0u, 4u)
DECL_OPT_REC(g_opt_wifi5g_m5, STR_SYN_WIFI5G_CH161, STR_SYN_WIFI5G_G, 0u, 0u, 5u)
DECL_OPT_REC(g_opt_dcal_on,  SONY_STR_ON,  STR_SYN_DCAL_ENABLE_G, SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_dcal_off, SONY_STR_OFF, STR_SYN_DCAL_ENABLE_G, SONY_ICON_OFF, SONY_STAT_OFF, 1u)
/* P1-1: dcal sidebar half-press exit options (0 = on, 1 = off), like LUT. */
DECL_OPT_REC(g_opt_dcal_s1_on,  SONY_STR_ON,  STR_SYN_DCAL_S1_G, SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_dcal_s1_off, SONY_STR_OFF, STR_SYN_DCAL_S1_G, SONY_ICON_OFF, SONY_STAT_OFF, 1u)
/* Focus bracket booleans: option index 0 = ON, 1 = OFF. */
DECL_OPT_REC(g_opt_on_fb_ret,   SONY_STR_ON,  STR_SYN_FB_RET_G, SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_fb_ret,  SONY_STR_OFF, STR_SYN_FB_RET_G, SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_on_fb_grp,   SONY_STR_ON,  STR_SYN_FB_GRP_G, SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_fb_grp,  SONY_STR_OFF, STR_SYN_FB_GRP_G, SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_on_fb_hud,   SONY_STR_ON,  STR_SYN_FB_HUD_G, SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_fb_hud,  SONY_STR_OFF, STR_SYN_FB_HUD_G, SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_fb_dir_far,  STR_SYN_FB_DIR_FAR,  STR_SYN_FB_DIR_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_fb_dir_near, STR_SYN_FB_DIR_NEAR, STR_SYN_FB_DIR_G, 0u, 0u, 1u)

/* V1.80: 相册波形颜色（0=关闭, 1=绿色, 2=白色） */
DECL_OPT_REC(g_opt_pbwave_m0, STR_SYN_SFX_MODE_OFF,  STR_SYN_PBWAVE_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_pbwave_m1, STR_SYN_PBWAVE_LUMA,   STR_SYN_PBWAVE_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_pbwave_m2, STR_SYN_PBWAVE_PARADE, STR_SYN_PBWAVE_G, 0u, 0u, 2u)
DECL_OPT_REC(g_opt_pbwave_m3, STR_SYN_PBWAVE_WAVEVEC, STR_SYN_PBWAVE_G, 0u, 0u, 3u)
DECL_OPT_REC(g_opt_pbwave_m4, STR_SYN_PBWAVE_FALSECOLOR, STR_SYN_PBWAVE_G, 0u, 0u, 4u)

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

/* V1.81 screen calibration option tables */
static struct cmn_setting_prop_rec g_dcal_preset_opt_recs[A7R3_DCAL_PRESET_COUNT][8];
static struct cmn_setting_props g_dcal_preset_opt_props[A7R3_DCAL_PRESET_COUNT];
static struct cmn_setting_node g_dcal_preset_opt_nodes[A7R3_DCAL_PRESET_COUNT];
static void *g_dcal_preset_opt_ptrs[A7R3_DCAL_PRESET_COUNT];
static struct cmn_setting_prop_rec g_dcal_lvl_recs[A7R3_DCAL_PARAM_COUNT][A7R3_DCAL_SLIDER_STEPS][8];
static struct cmn_setting_props g_dcal_lvl_props[A7R3_DCAL_PARAM_COUNT][A7R3_DCAL_SLIDER_STEPS];
static struct cmn_setting_node g_dcal_lvl_nodes[A7R3_DCAL_PARAM_COUNT][A7R3_DCAL_SLIDER_STEPS];
static void *g_dcal_lvl_ptrs[A7R3_DCAL_PARAM_COUNT][A7R3_DCAL_SLIDER_STEPS];
static struct cmn_setting_node g_dcal_enable_nodes[2];
static void *g_dcal_enable_ptrs[2] = { &g_dcal_enable_nodes[0], &g_dcal_enable_nodes[1] };
/* P1-1: dcal live-sidebar settings option tables (shortcut / side / S1). */
static struct cmn_setting_prop_rec g_dcal_keyopt_recs[7][8];
static struct cmn_setting_props g_dcal_keyopt_props[7];
static struct cmn_setting_node g_dcal_keyopt_nodes[7];
static void *g_dcal_keyopt_ptrs[7];
static struct cmn_setting_prop_rec g_dcal_sideopt_recs[2][8];
static struct cmn_setting_props g_dcal_sideopt_props[2];
static struct cmn_setting_node g_dcal_sideopt_nodes[2];
static void *g_dcal_sideopt_ptrs[2];
static struct cmn_setting_node g_dcal_s1_nodes[2];
static void *g_dcal_s1_ptrs[2] = { &g_dcal_s1_nodes[0], &g_dcal_s1_nodes[1] };
/* R3 v3.1 focus-bracket submenu dynamic option tables. */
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
static struct cmn_setting_node g_fb_ret_nodes[2];
static void *g_fb_ret_opt_ptrs[2] = { &g_fb_ret_nodes[0], &g_fb_ret_nodes[1] };
static struct cmn_setting_node g_fb_grp_nodes[2];
static void *g_fb_grp_opt_ptrs[2] = { &g_fb_grp_nodes[0], &g_fb_grp_nodes[1] };
static struct cmn_setting_node g_fb_hud_nodes[2];
static void *g_fb_hud_opt_ptrs[2] = { &g_fb_hud_nodes[0], &g_fb_hud_nodes[1] };
/* V2: focus-bracket sidebar shortcut options (same labels as LUT sidebar). */
static struct cmn_setting_prop_rec g_fb_keyopt_recs[A7R3_FBVIEW_SHORTCUT_COUNT][8];
static struct cmn_setting_props g_fb_keyopt_props[A7R3_FBVIEW_SHORTCUT_COUNT];
static struct cmn_setting_node g_fb_keyopt_nodes[A7R3_FBVIEW_SHORTCUT_COUNT];
static void *g_fb_keyopt_ptrs[A7R3_FBVIEW_SHORTCUT_COUNT];
static struct cmn_setting_node g_sub_fb_p1_nodes[6];
static void *g_sub_fb_p1_ptrs[6] = {
    &g_sub_fb_p1_nodes[0], &g_sub_fb_p1_nodes[1], &g_sub_fb_p1_nodes[2],
    &g_sub_fb_p1_nodes[3], &g_sub_fb_p1_nodes[4], &g_sub_fb_p1_nodes[5]
};
static struct cmn_setting_node g_sub_fb_p2_nodes[3];
static void *g_sub_fb_p2_ptrs[3] = {
    &g_sub_fb_p2_nodes[0], &g_sub_fb_p2_nodes[1], &g_sub_fb_p2_nodes[2]
};
static struct cmn_setting_node g_sub_fb_pages[2];
static void *g_sub_fb_page_ptrs[2] = { &g_sub_fb_pages[0], &g_sub_fb_pages[1] };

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

static struct cmn_setting_node g_mask_mode_nodes[3];
static void *g_mask_mode_ptrs[3] = {
    &g_mask_mode_nodes[0], &g_mask_mode_nodes[1], &g_mask_mode_nodes[2]
};

/* V1.77: 5GHz Wi-Fi 六档 */
static struct cmn_setting_node g_wifi5g_nodes[6];
static void *g_wifi5g_ptrs[6] = {
    &g_wifi5g_nodes[0], &g_wifi5g_nodes[1], &g_wifi5g_nodes[2],
    &g_wifi5g_nodes[3], &g_wifi5g_nodes[4], &g_wifi5g_nodes[5]
};

/* V1.80: 相册显示增强 —— 波形三档 + 二级菜单（1 页 2 行） */
static struct cmn_setting_node g_pbwave_nodes[5];
static void *g_pbwave_ptrs[5] = {
    &g_pbwave_nodes[0], &g_pbwave_nodes[1], &g_pbwave_nodes[2],
    &g_pbwave_nodes[3], &g_pbwave_nodes[4]
};
static struct cmn_setting_node g_rlcd60_opt_nodes[2];
static void *g_rlcd60_opt_ptrs[2] = { &g_rlcd60_opt_nodes[0], &g_rlcd60_opt_nodes[1] };
static struct cmn_setting_node g_lvwave_nodes[5];
static void *g_lvwave_ptrs[5] = {
    &g_lvwave_nodes[0], &g_lvwave_nodes[1], &g_lvwave_nodes[2],
    &g_lvwave_nodes[3], &g_lvwave_nodes[4]
};
static struct cmn_setting_node g_sub_pbe_nodes[4];
static void *g_sub_pbe_ptrs[4] = {
    &g_sub_pbe_nodes[0], &g_sub_pbe_nodes[1], &g_sub_pbe_nodes[2],
    &g_sub_pbe_nodes[3]
};
static struct cmn_setting_node g_sub_pbe_page;
static void *g_sub_pbe_page_ptrs[1] = { &g_sub_pbe_page };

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

static struct cmn_setting_node g_p2_nodes[6];
static void *g_p2_ptrs[6] = {
    &g_p2_nodes[0], &g_p2_nodes[1], &g_p2_nodes[2], &g_p2_nodes[3], &g_p2_nodes[4],
    &g_p2_nodes[5]
};

/* V1.81: frame-mask sub-menu (2 rows, one page) */
static struct cmn_setting_node g_sub_mask_nodes[2];
static void *g_sub_mask_ptrs[2] = { &g_sub_mask_nodes[0], &g_sub_mask_nodes[1] };
static struct cmn_setting_node g_sub_mask_page;
static void *g_sub_mask_page_ptrs[1] = { &g_sub_mask_page };

/* 第 3 页：LUT 四项（子菜单 / SD 卡包 / 风格 / 刷新） */
static struct cmn_setting_node g_p3_nodes[6];
static void *g_p3_ptrs[6] = {
    &g_p3_nodes[0], &g_p3_nodes[1], &g_p3_nodes[2], &g_p3_nodes[3],
    &g_p3_nodes[4], &g_p3_nodes[5]
};

/* V1.81: display calibration sub-menu (4 pages, 4 rows each since P1-1).
 *   page 1 = enable / preset / temp / tint   (legacy)
 *   page 2 = sat / contrast / gamma / reset  (legacy)
 *   page 3 = hue / R gain / G gain / B gain  (new)
 *   page 4 = open sidebar / shortcut / side / S1 exit (new) */
static struct cmn_setting_node g_sub_dcal_p1_nodes[4];
static void *g_sub_dcal_p1_ptrs[4] = {
    &g_sub_dcal_p1_nodes[0], &g_sub_dcal_p1_nodes[1],
    &g_sub_dcal_p1_nodes[2], &g_sub_dcal_p1_nodes[3]
};
static struct cmn_setting_node g_sub_dcal_p2_nodes[4];
static void *g_sub_dcal_p2_ptrs[4] = {
    &g_sub_dcal_p2_nodes[0], &g_sub_dcal_p2_nodes[1],
    &g_sub_dcal_p2_nodes[2], &g_sub_dcal_p2_nodes[3]
};
static struct cmn_setting_node g_sub_dcal_p3_nodes[4];
static void *g_sub_dcal_p3_ptrs[4] = {
    &g_sub_dcal_p3_nodes[0], &g_sub_dcal_p3_nodes[1],
    &g_sub_dcal_p3_nodes[2], &g_sub_dcal_p3_nodes[3]
};
static struct cmn_setting_node g_sub_dcal_p4_nodes[4];
static void *g_sub_dcal_p4_ptrs[4] = {
    &g_sub_dcal_p4_nodes[0], &g_sub_dcal_p4_nodes[1],
    &g_sub_dcal_p4_nodes[2], &g_sub_dcal_p4_nodes[3]
};
static struct cmn_setting_node g_sub_dcal_pages[4];
static void *g_sub_dcal_page_ptrs[4] = {
    &g_sub_dcal_pages[0], &g_sub_dcal_pages[1],
    &g_sub_dcal_pages[2], &g_sub_dcal_pages[3]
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
/* V1.50/V1.82: the LUT sub-menu is 2 pages:
 *   page 1 = live-view sidebar settings (open / shortcut / side / S1 exit) +
 *            LUT细节 (5th row; page 2 is already full with six rows)
 *   page 2 = the six tone/colour parameters */
static struct cmn_setting_node g_sub_lut_detail_root;
static struct cmn_setting_node g_sub_lut_detail_adj_root;
static struct cmn_setting_node g_sub_fb_root; /* V2 focus-bracket submenu root */
static struct cmn_setting_node g_sub_lut_p1_nodes[4];
static void *g_sub_lut_p1_ptrs[4] = {
    &g_sub_lut_p1_nodes[0], &g_sub_lut_p1_nodes[1],
    &g_sub_lut_p1_nodes[2], &g_sub_lut_p1_nodes[3]
};
static struct cmn_setting_node g_sub_lut_pages[2];
static void *g_sub_lut_page_ptrs[2] = { &g_sub_lut_pages[0], &g_sub_lut_pages[1] };

/* V1.82: LUT Detail menus.  One 48-slot option arena covers:
 *   Level 15, Mode 2, V/H 5, B/W 5, Limit 8, Crispening 8, Hi-Light 5.
 * "LUT细节" is one page with two rows (level + 详细调节); "详细调节" is one
 * page with the six fields in the order required by PP Detail. */
enum {
    LUTDET_OPT_LEVEL = 0,
    LUTDET_OPT_MODE  = 15,
    LUTDET_OPT_VH    = 17,
    LUTDET_OPT_BW    = 22,
    LUTDET_OPT_LIMIT = 27,
    LUTDET_OPT_CRISP = 35,
    LUTDET_OPT_HI    = 43,
    LUTDET_OPT_COUNT = 48
};
static struct cmn_setting_prop_rec g_lutdet_opt_recs[LUTDET_OPT_COUNT][8];
static struct cmn_setting_props g_lutdet_opt_props[LUTDET_OPT_COUNT];
static struct cmn_setting_node g_lutdet_opt_nodes[LUTDET_OPT_COUNT];
static void *g_lutdet_opt_ptrs[LUTDET_OPT_COUNT];

static struct cmn_setting_node g_lutdet_level_row;
static struct cmn_setting_node g_lutdet_mode_row;
static struct cmn_setting_node g_lutdet_vh_row;
static struct cmn_setting_node g_lutdet_bw_row;
static struct cmn_setting_node g_lutdet_limit_row;
static struct cmn_setting_node g_lutdet_crisp_row;
static struct cmn_setting_node g_lutdet_hi_row;

static struct cmn_setting_node g_sub_lut_detail_page;
static struct cmn_setting_node g_sub_lut_detail_adj_page;
static void *g_sub_lut_detail_page_ptrs[2] = { &g_sub_lut_detail_page, &g_sub_lut_detail_adj_page };
static void *g_sub_lut_detail_row_ptrs[4] = {
    &g_lutdet_level_row, &g_lutdet_mode_row, &g_lutdet_vh_row, &g_lutdet_bw_row
};

static void *g_sub_lut_detail_adj_page_ptrs[1] = { &g_sub_lut_detail_adj_page };
static void *g_sub_lut_detail_field_ptrs[3] = {
    &g_lutdet_limit_row, &g_lutdet_crisp_row, &g_lutdet_hi_row
};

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

/* V2.10 circular quick-menu shortcut options (8 entries, shared key labels). */
static struct cmn_setting_prop_rec g_radial_key_recs[A7R3_RADIAL_SHORTCUT_COUNT][8];
static struct cmn_setting_props g_radial_key_props[A7R3_RADIAL_SHORTCUT_COUNT];
static struct cmn_setting_node g_radial_key_nodes[A7R3_RADIAL_SHORTCUT_COUNT];
static void *g_radial_key_ptrs[A7R3_RADIAL_SHORTCUT_COUNT];

/* stable names used by the popup hook */
#define NODE_SFX_SEL   (&g_sub_sfx_nodes[1])
#define NODE_SFX_SCAN  (&g_sub_sfx_nodes[4])
#define NODE_LUT_PACK  (&g_p3_nodes[1])
#define NODE_LUT_SEL   (&g_p3_nodes[2])
#define NODE_LUT_SCAN  (&g_p3_nodes[3])

/* Shoot-assist option arenas and page-4 / sub-menu nodes. */
static struct cmn_setting_prop_rec g_sa_tb_sec_recs[SA_TB_OPT_COUNT][8];
static struct cmn_setting_props g_sa_tb_sec_props[SA_TB_OPT_COUNT];
static struct cmn_setting_node g_sa_tb_sec_nodes[SA_TB_OPT_COUNT];
static void *g_sa_tb_sec_ptrs[SA_TB_OPT_COUNT];

static struct cmn_setting_prop_rec g_sa_tb_cust_recs[TB_CUSTOM_COUNT][8];
static struct cmn_setting_props g_sa_tb_cust_props[TB_CUSTOM_COUNT];
static struct cmn_setting_node g_sa_tb_cust_nodes[TB_CUSTOM_COUNT];
static void *g_sa_tb_cust_ptrs[TB_CUSTOM_COUNT];

static struct cmn_setting_prop_rec g_sa_tb_mode_recs[TB_MODE_COUNT][8];
static struct cmn_setting_props g_sa_tb_mode_props[TB_MODE_COUNT];
static struct cmn_setting_node g_sa_tb_mode_nodes[TB_MODE_COUNT];
static void *g_sa_tb_mode_ptrs[TB_MODE_COUNT];

#define DECL_SA_OPT_ARENA(TAG, N) \
static struct cmn_setting_prop_rec TAG##_recs[N][8]; \
static struct cmn_setting_props TAG##_props[N]; \
static struct cmn_setting_node TAG##_nodes[N]; \
static void *TAG##_ptrs[N]

DECL_SA_OPT_ARENA(g_sa_prog_opt, 2);
DECL_SA_OPT_ARENA(g_sa_ivl_count_opt, SA_IVL_COUNT_OPT_COUNT);
DECL_SA_OPT_ARENA(g_sa_ivl_sec_opt, SA_IVL_SEC_OPT_COUNT);
DECL_SA_OPT_ARENA(g_sa_ivl_gap_opt, SA_IVL_GAP_OPT_COUNT);
DECL_SA_OPT_ARENA(g_sa_ivl_mf_opt, 2);
DECL_SA_OPT_ARENA(g_sa_ivl_start_opt, 2);
DECL_SA_OPT_ARENA(g_ev_hold_opt, A7R3_EV_HOLD_COUNT);
DECL_SA_OPT_ARENA(g_cfg_auto_opt, 2);

#undef DECL_SA_OPT_ARENA

static struct cmn_setting_node g_sub_sa_ivl_nodes[6];
static void *g_sub_sa_ivl_ptrs[6] = {
    &g_sub_sa_ivl_nodes[0], &g_sub_sa_ivl_nodes[1], &g_sub_sa_ivl_nodes[2],
    &g_sub_sa_ivl_nodes[3], &g_sub_sa_ivl_nodes[4], &g_sub_sa_ivl_nodes[5]
};
static struct cmn_setting_node g_sub_sa_ivl_page;
static void *g_sub_sa_ivl_page_ptrs[1] = { &g_sub_sa_ivl_page };

static struct cmn_setting_node g_sub_sa_tb_nodes[4];
static void *g_sub_sa_tb_ptrs[4] = {
    &g_sub_sa_tb_nodes[0], &g_sub_sa_tb_nodes[1],
    &g_sub_sa_tb_nodes[2], &g_sub_sa_tb_nodes[3]
};
static struct cmn_setting_node g_sub_sa_tb_page;
static void *g_sub_sa_tb_page_ptrs[1] = { &g_sub_sa_tb_page };

/* B门选项 submenu: row 0 = BULB 14-bit RAW toggle, row 1 = timed BULB HDR. */
static struct cmn_setting_node g_sub_bulb_nodes[2];
static void *g_sub_bulb_ptrs[2] = { &g_sub_bulb_nodes[0], &g_sub_bulb_nodes[1] };
static struct cmn_setting_node g_sub_bulb_page;
static void *g_sub_bulb_page_ptrs[1] = { &g_sub_bulb_page };
static struct cmn_setting_node g_sub_bulb_root;

/* V2.10 double exposure submenu option tables (2/5/4/3/6 entries) + 7 rows. */
static struct cmn_setting_prop_rec g_dexp_en_opt_recs[2][8];
static struct cmn_setting_props g_dexp_en_opt_props[2];
static struct cmn_setting_node g_dexp_en_opt_nodes[2];
static void *g_dexp_en_opt_ptrs[2];
static struct cmn_setting_prop_rec g_dexp_blend_opt_recs[A7R3_DEXP_BLEND_COUNT][8];
static struct cmn_setting_props g_dexp_blend_opt_props[A7R3_DEXP_BLEND_COUNT];
static struct cmn_setting_node g_dexp_blend_opt_nodes[A7R3_DEXP_BLEND_COUNT];
static void *g_dexp_blend_opt_ptrs[A7R3_DEXP_BLEND_COUNT];
static struct cmn_setting_prop_rec g_dexp_ghost_opt_recs[A7R3_DEXP_GHOST_COUNT][8];
static struct cmn_setting_props g_dexp_ghost_opt_props[A7R3_DEXP_GHOST_COUNT];
static struct cmn_setting_node g_dexp_ghost_opt_nodes[A7R3_DEXP_GHOST_COUNT];
static void *g_dexp_ghost_opt_ptrs[A7R3_DEXP_GHOST_COUNT];
static struct cmn_setting_prop_rec g_dexp_qual_opt_recs[A7R3_DEXP_QUAL_COUNT][8];
static struct cmn_setting_props g_dexp_qual_opt_props[A7R3_DEXP_QUAL_COUNT];
static struct cmn_setting_node g_dexp_qual_opt_nodes[A7R3_DEXP_QUAL_COUNT];
static void *g_dexp_qual_opt_ptrs[A7R3_DEXP_QUAL_COUNT];
static struct cmn_setting_prop_rec g_dexp_hk_opt_recs[A7R3_DEXP_HKEY_COUNT][8];
static struct cmn_setting_props g_dexp_hk_opt_props[A7R3_DEXP_HKEY_COUNT];
static struct cmn_setting_node g_dexp_hk_opt_nodes[A7R3_DEXP_HKEY_COUNT];
static void *g_dexp_hk_opt_ptrs[A7R3_DEXP_HKEY_COUNT];
static struct cmn_setting_node g_sub_dexp_nodes[7];
static void *g_sub_dexp_ptrs[7] = {
    &g_sub_dexp_nodes[0], &g_sub_dexp_nodes[1], &g_sub_dexp_nodes[2],
    &g_sub_dexp_nodes[3], &g_sub_dexp_nodes[4], &g_sub_dexp_nodes[5],
    &g_sub_dexp_nodes[6]
};
static struct cmn_setting_node g_sub_dexp_page;
static void *g_sub_dexp_page_ptrs[1] = { &g_sub_dexp_page };
static struct cmn_setting_node g_sub_dexp_root;

static struct cmn_setting_node g_p4_nodes[3];
static void *g_p4_ptrs[6] = {
    &g_sub_fb_root, &g_sub_bulb_root, &g_p4_nodes[0],
    &g_p4_nodes[1], &g_p4_nodes[2], &g_sub_dexp_root
};

static struct cmn_setting_node g_p5_nodes[3];
static void *g_p5_ptrs[3] = {
    &g_p5_nodes[0], &g_p5_nodes[1], &g_p5_nodes[2]
};

static struct cmn_setting_node g_page_nodes[5];
static void *g_tab7_page_ptrs[5] = {
    &g_page_nodes[0], &g_page_nodes[1], &g_page_nodes[2],
    &g_page_nodes[3], &g_page_nodes[4]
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

    /* V1.80: 相册显示增强（相册焦点 + 波形图） */
    zero_node(&g_pbwave_nodes[0], node_vptr, NULL, 0, &g_opt_pbwave_m0_props);
    zero_node(&g_pbwave_nodes[1], node_vptr, NULL, 0, &g_opt_pbwave_m1_props);
    zero_node(&g_pbwave_nodes[2], node_vptr, NULL, 0, &g_opt_pbwave_m2_props);
    zero_node(&g_pbwave_nodes[3], node_vptr, NULL, 0, &g_opt_pbwave_m3_props);
    zero_node(&g_pbwave_nodes[4], node_vptr, NULL, 0, &g_opt_pbwave_m4_props);
    zero_node(&g_rlcd60_opt_nodes[0], node_vptr, NULL, 0, &g_opt_on_rlcd60_props);
    zero_node(&g_rlcd60_opt_nodes[1], node_vptr, NULL, 0, &g_opt_off_rlcd60_props);
    zero_node(&g_lvwave_nodes[0], node_vptr, NULL, 0, &g_opt_lvwave_m0_props);
    zero_node(&g_lvwave_nodes[1], node_vptr, NULL, 0, &g_opt_lvwave_m1_props);
    zero_node(&g_lvwave_nodes[2], node_vptr, NULL, 0, &g_opt_lvwave_m2_props);
    zero_node(&g_lvwave_nodes[3], node_vptr, NULL, 0, &g_opt_lvwave_m3_props);
    zero_node(&g_lvwave_nodes[4], node_vptr, NULL, 0, &g_opt_lvwave_m4_props);
    zero_node(&g_sub_pbe_nodes[0], node_vptr, g_pb_mode_ptrs, 3, &g_p1_pb_props);
    zero_node(&g_sub_pbe_nodes[1], node_vptr, g_pbwave_ptrs,  5, &g_pbwave_props);
    zero_node(&g_sub_pbe_nodes[2], node_vptr, g_rlcd60_opt_ptrs, 2, &g_rlcd60_props);
    zero_node(&g_sub_pbe_nodes[3], node_vptr, g_lvwave_ptrs, 5, &g_lvwave_props);
    zero_node(&g_sub_pbe_page, node_vptr, g_sub_pbe_ptrs, 4, &g_subpage_props);

    zero_node(&g_mask_mode_nodes[0], node_vptr, NULL, 0, &g_opt_mask_m0_props);
    zero_node(&g_mask_mode_nodes[1], node_vptr, NULL, 0, &g_opt_mask_m2_props);
    zero_node(&g_mask_mode_nodes[2], node_vptr, NULL, 0, &g_opt_mask_m3_props);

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
    init_seq_opt_table(node_vptr, g_radial_key_recs, g_radial_key_props,
                       g_radial_key_nodes, g_radial_key_ptrs,
                       A7R3_RADIAL_SHORTCUT_COUNT, STR_SYN_LUTVIEW_KEY_BASE,
                       STR_SYN_RADIAL_SHORTCUT_G);

    /* Shoot-assist option tables */
    init_seq_opt_table(node_vptr, g_sa_tb_sec_recs, g_sa_tb_sec_props,
                       g_sa_tb_sec_nodes, g_sa_tb_sec_ptrs,
                       SA_TB_OPT_COUNT, STR_SYN_SA_TB_SEC_BASE, STR_SYN_SA_TB_LIVE);
    init_seq_opt_table(node_vptr, g_sa_tb_cust_recs, g_sa_tb_cust_props,
                       g_sa_tb_cust_nodes, g_sa_tb_cust_ptrs,
                       TB_CUSTOM_COUNT, STR_SYN_SA_TB_CUST_BASE, STR_SYN_SA_TB_CUST_G);
    init_seq_opt_table(node_vptr, g_sa_tb_mode_recs, g_sa_tb_mode_props,
                       g_sa_tb_mode_nodes, g_sa_tb_mode_ptrs,
                       TB_MODE_COUNT, STR_SYN_SA_TB_MODE_BASE, STR_SYN_SA_TB_MODE_G);
    init_seq_opt_table(node_vptr, g_sa_prog_opt_recs, g_sa_prog_opt_props,
                       g_sa_prog_opt_nodes, g_sa_prog_opt_ptrs,
                       2u, STR_SYN_SA_ONOFF_BASE, STR_SYN_SA_PROG_G);
    init_seq_opt_table(node_vptr, g_sa_ivl_count_opt_recs, g_sa_ivl_count_opt_props,
                       g_sa_ivl_count_opt_nodes, g_sa_ivl_count_opt_ptrs,
                       SA_IVL_COUNT_OPT_COUNT, STR_SYN_SA_IVL_COUNT_BASE, STR_SYN_SA_IVL_LIVE);
    init_seq_opt_table(node_vptr, g_sa_ivl_sec_opt_recs, g_sa_ivl_sec_opt_props,
                       g_sa_ivl_sec_opt_nodes, g_sa_ivl_sec_opt_ptrs,
                       SA_IVL_SEC_OPT_COUNT, STR_SYN_SA_IVL_SEC_BASE, STR_SYN_SA_IVL_SEC_G);
    init_seq_opt_table(node_vptr, g_sa_ivl_gap_opt_recs, g_sa_ivl_gap_opt_props,
                       g_sa_ivl_gap_opt_nodes, g_sa_ivl_gap_opt_ptrs,
                       SA_IVL_GAP_OPT_COUNT, STR_SYN_SA_IVL_GAP_BASE, STR_SYN_SA_IVL_GAP_G);
    init_seq_opt_table(node_vptr, g_sa_ivl_mf_opt_recs, g_sa_ivl_mf_opt_props,
                       g_sa_ivl_mf_opt_nodes, g_sa_ivl_mf_opt_ptrs,
                       2u, STR_SYN_SA_ONOFF_BASE, STR_SYN_SA_IVL_MF_G);
    init_seq_opt_table(node_vptr, g_sa_ivl_start_opt_recs, g_sa_ivl_start_opt_props,
                       g_sa_ivl_start_opt_nodes, g_sa_ivl_start_opt_ptrs,
                       2u, STR_SYN_SA_IVL_START_BASE, STR_SYN_SA_IVL_START_G);
    init_seq_opt_table(node_vptr, g_ev_hold_opt_recs, g_ev_hold_opt_props,
                       g_ev_hold_opt_nodes, g_ev_hold_opt_ptrs,
                       A7R3_EV_HOLD_COUNT, STR_SYN_EV_HOLD_BASE, STR_SYN_EV_HOLD_LIVE);
    init_seq_opt_table(node_vptr, g_cfg_auto_opt_recs, g_cfg_auto_opt_props,
                       g_cfg_auto_opt_nodes, g_cfg_auto_opt_ptrs,
                       2u, STR_SYN_SA_ONOFF_BASE, STR_SYN_CFG_AUTO_G);
    /* V1.82: LUT Detail option tables (Level/Mode/VH/BW/Limit/Crisp/Hi). */
    init_seq_opt_table(node_vptr,
                       &g_lutdet_opt_recs[LUTDET_OPT_LEVEL],
                       &g_lutdet_opt_props[LUTDET_OPT_LEVEL],
                       &g_lutdet_opt_nodes[LUTDET_OPT_LEVEL],
                       &g_lutdet_opt_ptrs[LUTDET_OPT_LEVEL],
                       15u, STR_SYN_LUTDET_LEVEL_BASE, STR_SYN_LUTDET_LEVEL_G);
    init_seq_opt_table(node_vptr,
                       &g_lutdet_opt_recs[LUTDET_OPT_MODE],
                       &g_lutdet_opt_props[LUTDET_OPT_MODE],
                       &g_lutdet_opt_nodes[LUTDET_OPT_MODE],
                       &g_lutdet_opt_ptrs[LUTDET_OPT_MODE],
                       2u, STR_SYN_LUTDET_MODE_BASE, STR_SYN_LUTDET_MODE_G);
    init_seq_opt_table(node_vptr,
                       &g_lutdet_opt_recs[LUTDET_OPT_VH],
                       &g_lutdet_opt_props[LUTDET_OPT_VH],
                       &g_lutdet_opt_nodes[LUTDET_OPT_VH],
                       &g_lutdet_opt_ptrs[LUTDET_OPT_VH],
                       5u, STR_SYN_LUTDET_VH_BASE, STR_SYN_LUTDET_VH_G);
    init_seq_opt_table(node_vptr,
                       &g_lutdet_opt_recs[LUTDET_OPT_BW],
                       &g_lutdet_opt_props[LUTDET_OPT_BW],
                       &g_lutdet_opt_nodes[LUTDET_OPT_BW],
                       &g_lutdet_opt_ptrs[LUTDET_OPT_BW],
                       5u, STR_SYN_LUTDET_BW_BASE, STR_SYN_LUTDET_BW_G);
    init_seq_opt_table(node_vptr,
                       &g_lutdet_opt_recs[LUTDET_OPT_LIMIT],
                       &g_lutdet_opt_props[LUTDET_OPT_LIMIT],
                       &g_lutdet_opt_nodes[LUTDET_OPT_LIMIT],
                       &g_lutdet_opt_ptrs[LUTDET_OPT_LIMIT],
                       8u, STR_SYN_LUTDET_LIMIT_BASE, STR_SYN_LUTDET_LIMIT_G);
    init_seq_opt_table(node_vptr,
                       &g_lutdet_opt_recs[LUTDET_OPT_CRISP],
                       &g_lutdet_opt_props[LUTDET_OPT_CRISP],
                       &g_lutdet_opt_nodes[LUTDET_OPT_CRISP],
                       &g_lutdet_opt_ptrs[LUTDET_OPT_CRISP],
                       8u, STR_SYN_LUTDET_CRISP_BASE, STR_SYN_LUTDET_CRISP_G);
    init_seq_opt_table(node_vptr,
                       &g_lutdet_opt_recs[LUTDET_OPT_HI],
                       &g_lutdet_opt_props[LUTDET_OPT_HI],
                       &g_lutdet_opt_nodes[LUTDET_OPT_HI],
                       &g_lutdet_opt_ptrs[LUTDET_OPT_HI],
                       5u, STR_SYN_LUTDET_HI_BASE, STR_SYN_LUTDET_HI_G);

    /* V1.81: screen calibration option tables */
    init_seq_opt_table(node_vptr, g_dcal_preset_opt_recs, g_dcal_preset_opt_props,
                       g_dcal_preset_opt_nodes, g_dcal_preset_opt_ptrs,
                       A7R3_DCAL_PRESET_COUNT, STR_SYN_DCAL_PRESET_BASE, STR_SYN_DCAL_PRESET_G);
    {
        static const unsigned dcal_guides[A7R3_DCAL_PARAM_COUNT] = {
            STR_SYN_DCAL_TEMP_G, STR_SYN_DCAL_TINT_G, STR_SYN_DCAL_SAT_G,
            STR_SYN_DCAL_CONTRAST_G, STR_SYN_DCAL_GAMMA_G,
            STR_SYN_DCAL_HUE_G, STR_SYN_DCAL_RGAIN_G, STR_SYN_DCAL_GGAIN_G,
            STR_SYN_DCAL_BGAIN_G
        };
        for (unsigned i = 0u; i < (unsigned)A7R3_DCAL_PARAM_COUNT; i++)
            init_seq_opt_table(node_vptr, g_dcal_lvl_recs[i], g_dcal_lvl_props[i],
                               g_dcal_lvl_nodes[i], g_dcal_lvl_ptrs[i],
                               A7R3_DCAL_SLIDER_STEPS, STR_SYN_DCAL_LVL_BASE, dcal_guides[i]);
    }
    zero_node(&g_dcal_enable_nodes[0], node_vptr, NULL, 0, &g_opt_dcal_on_props);
    zero_node(&g_dcal_enable_nodes[1], node_vptr, NULL, 0, &g_opt_dcal_off_props);
    init_seq_opt_table(node_vptr, g_dcal_keyopt_recs, g_dcal_keyopt_props,
                       g_dcal_keyopt_nodes, g_dcal_keyopt_ptrs,
                       7u, STR_SYN_DCAL_KEY_BASE, STR_SYN_DCAL_KEY_G);
    init_seq_opt_table(node_vptr, g_dcal_sideopt_recs, g_dcal_sideopt_props,
                       g_dcal_sideopt_nodes, g_dcal_sideopt_ptrs,
                       2u, STR_SYN_DCAL_SIDE_BASE, STR_SYN_DCAL_SIDE_G);
    /* V2 focus-bracket option tables (9 shot counts, 10 step sizes). */
    init_seq_opt_table(node_vptr, g_fb_shots_opt_recs, g_fb_shots_opt_props,
                       g_fb_shots_opt_nodes, g_fb_shots_ptrs,
                       A7R3_FB_SHOTS_COUNT, STR_SYN_FB_SHOTS_BASE, STR_SYN_FB_SHOTS_G);
    init_seq_opt_table(node_vptr, g_fb_step_opt_recs, g_fb_step_opt_props,
                       g_fb_step_opt_nodes, g_fb_step_ptrs,
                       A7R3_FB_STEP_COUNT, STR_SYN_FB_STEP_BASE, STR_SYN_FB_STEP_G);
    init_seq_opt_table(node_vptr, g_fb_keyopt_recs, g_fb_keyopt_props,
                       g_fb_keyopt_nodes, g_fb_keyopt_ptrs,
                       A7R3_FBVIEW_SHORTCUT_COUNT, STR_SYN_LUTVIEW_KEY_BASE,
                       STR_SYN_FB_KEY_G);
    /* V2.10 double exposure option tables. */
    init_seq_opt_table(node_vptr, g_dexp_en_opt_recs, g_dexp_en_opt_props,
                       g_dexp_en_opt_nodes, g_dexp_en_opt_ptrs,
                       2, STR_SYN_DEXP_EN_BASE, STR_SYN_DEXP_EN_G);
    init_seq_opt_table(node_vptr, g_dexp_blend_opt_recs, g_dexp_blend_opt_props,
                       g_dexp_blend_opt_nodes, g_dexp_blend_opt_ptrs,
                       A7R3_DEXP_BLEND_COUNT, STR_SYN_DEXP_BLEND_BASE, STR_SYN_DEXP_BLEND_G);
    init_seq_opt_table(node_vptr, g_dexp_ghost_opt_recs, g_dexp_ghost_opt_props,
                       g_dexp_ghost_opt_nodes, g_dexp_ghost_opt_ptrs,
                       A7R3_DEXP_GHOST_COUNT, STR_SYN_DEXP_GHOST_BASE, STR_SYN_DEXP_GHOST_G);
    init_seq_opt_table(node_vptr, g_dexp_qual_opt_recs, g_dexp_qual_opt_props,
                       g_dexp_qual_opt_nodes, g_dexp_qual_opt_ptrs,
                       A7R3_DEXP_QUAL_COUNT, STR_SYN_DEXP_QUAL_BASE, STR_SYN_DEXP_QUAL_G);
    init_seq_opt_table(node_vptr, g_dexp_hk_opt_recs, g_dexp_hk_opt_props,
                       g_dexp_hk_opt_nodes, g_dexp_hk_opt_ptrs,
                       A7R3_DEXP_HKEY_COUNT, STR_SYN_DEXP_HK_BASE, STR_SYN_DEXP_HK_G);

    /* page 1 */
    zero_node(&g_p1_nodes[0], node_vptr, g_ev_opt_ptrs,     2, &g_p1_ev_props);
    zero_node(&g_p1_nodes[1], node_vptr, g_ev_hold_opt_ptrs, A7R3_EV_HOLD_COUNT, &g_ev_hold_row_props);
    zero_node(&g_p1_nodes[2], node_vptr, g_dh_opt_ptrs,     2, &g_p1_dual_props);
    zero_node(&g_p1_nodes[3], node_vptr, g_sub_pbe_page_ptrs, 1, &g_sub_pbe_root_props);
    zero_node(&g_p1_nodes[4], node_vptr, g_tch_opt_ptrs,    2, &g_p1_tch_props);
    zero_node(&g_p1_nodes[5], node_vptr, g_perf_opt_ptrs,   2, &g_p1_perf_props);
    zero_node(&g_bulb_opt_nodes[0], node_vptr, NULL, 0, &g_opt_on_bulb_props);
    zero_node(&g_bulb_opt_nodes[1], node_vptr, NULL, 0, &g_opt_off_bulb_props);
    /* V1.3: frame mask + mask style are gone until the kernel side exists. */

    /* page 2: 快门音效子菜单 / STAPLE 增强 / 5GHz WiFi / 恢复全部默认 / 画幅遮罩 / 圆盘菜单快捷键 */
    zero_node(&g_staple_opt_nodes[0], node_vptr, NULL, 0, &g_opt_on_staple_props);
    zero_node(&g_staple_opt_nodes[1], node_vptr, NULL, 0, &g_opt_off_staple_props);
    zero_node(&g_p2_nodes[0], node_vptr, g_sub_sfx_page_ptrs, 1, &g_sub_sfx_root_props);
    zero_node(&g_p2_nodes[1], node_vptr, g_staple_opt_ptrs, 2, &g_p2_staple_props);
    zero_node(&g_p2_nodes[2], node_vptr, g_wifi5g_ptrs, 6, &g_p2_wifi5g_props);
    zero_node(&g_p2_nodes[3], node_vptr, g_reset_opt_ptrs, 2, &g_p2_rst_props);
    /* V1.73: read-only version row (no child options) */
    zero_node(&g_p2_nodes[4], node_vptr, g_sub_mask_page_ptrs, 1, &g_sub_mask_root_props);
    zero_node(&g_p2_nodes[5], node_vptr, g_radial_key_ptrs,
              A7R3_RADIAL_SHORTCUT_COUNT, &g_p2_radial_key_props);
    zero_node(&g_sub_mask_nodes[0], node_vptr, g_mask_mode_ptrs, 3, &g_p2_mask_props);
    zero_node(&g_sub_mask_nodes[1], node_vptr, g_mstyle_ptrs, 3, &g_p2_mstyle_props);
    zero_node(&g_sub_mask_page, node_vptr, g_sub_mask_ptrs, 2, &g_subpage_props);

    /* page 3: LUT 参数与浮窗子菜单 / SD 卡 LUT 包 / LUT 风格 / 刷新 SD 卡 LUT 包 */
    zero_node(&g_p3_nodes[0], node_vptr, g_sub_lut_page_ptrs, 2, &g_sub_lut_root_props);
    zero_node(&g_p3_nodes[1], node_vptr, g_lut_pack_ptrs, A7R3_LUT_MAX_PACKS + 1, &g_p3_lut_pack_props);
    zero_node(&g_p3_nodes[2], node_vptr, g_lut_opt_ptrs, A7R3_LUT_MAX_TOTAL, &g_p3_lut_sel_props);
    zero_node(&g_p3_nodes[3], node_vptr, g_lut_scan_opt_ptrs, 2, &g_p3_lut_scan_props);
    zero_node(&g_p3_nodes[4], node_vptr, g_sub_dcal_page_ptrs, 4, &g_sub_dcal_root_props);
    zero_node(&g_p3_nodes[5], node_vptr, g_sub_lut_detail_page_ptrs, 2, &g_sub_lut_detail_root_props);

    /* V1.81: screen calibration sub-menu pages */
    zero_node(&g_sub_dcal_p1_nodes[0], node_vptr, g_dcal_enable_ptrs, 2, &g_dcal_enable_props);
    zero_node(&g_sub_dcal_p1_nodes[1], node_vptr, g_dcal_preset_opt_ptrs, A7R3_DCAL_PRESET_COUNT, &g_dcal_preset_props);
    zero_node(&g_sub_dcal_p1_nodes[2], node_vptr, g_dcal_lvl_ptrs[A7R3_DCAL_PARAM_TEMP], A7R3_DCAL_SLIDER_STEPS, &g_dcal_temp_props);
    zero_node(&g_sub_dcal_p1_nodes[3], node_vptr, g_dcal_lvl_ptrs[A7R3_DCAL_PARAM_TINT], A7R3_DCAL_SLIDER_STEPS, &g_dcal_tint_props);
    zero_node(&g_sub_dcal_pages[0], node_vptr, g_sub_dcal_p1_ptrs, 4, &g_subpage_props);
    zero_node(&g_sub_dcal_p2_nodes[0], node_vptr, g_dcal_lvl_ptrs[A7R3_DCAL_PARAM_SAT],  A7R3_DCAL_SLIDER_STEPS, &g_dcal_sat_props);
    zero_node(&g_sub_dcal_p2_nodes[1], node_vptr, g_dcal_lvl_ptrs[A7R3_DCAL_PARAM_CONTRAST], A7R3_DCAL_SLIDER_STEPS, &g_dcal_con_props);
    zero_node(&g_sub_dcal_p2_nodes[2], node_vptr, g_dcal_lvl_ptrs[A7R3_DCAL_PARAM_GAMMA], A7R3_DCAL_SLIDER_STEPS, &g_dcal_gamma_props);
    zero_node(&g_sub_dcal_p2_nodes[3], node_vptr, NULL, 0, &g_dcal_reset_props);
    zero_node(&g_sub_dcal_pages[1], node_vptr, g_sub_dcal_p2_ptrs, 4, &g_subpage_props);
    /* P1-1 page 3: new hue / R / G / B gain axes. */
    zero_node(&g_sub_dcal_p3_nodes[0], node_vptr, g_dcal_lvl_ptrs[A7R3_DCAL_PARAM_HUE], A7R3_DCAL_SLIDER_STEPS, &g_dcal_hue_props);
    zero_node(&g_sub_dcal_p3_nodes[1], node_vptr, g_dcal_lvl_ptrs[A7R3_DCAL_PARAM_RGAIN], A7R3_DCAL_SLIDER_STEPS, &g_dcal_rgain_props);
    zero_node(&g_sub_dcal_p3_nodes[2], node_vptr, g_dcal_lvl_ptrs[A7R3_DCAL_PARAM_GGAIN], A7R3_DCAL_SLIDER_STEPS, &g_dcal_ggain_props);
    zero_node(&g_sub_dcal_p3_nodes[3], node_vptr, g_dcal_lvl_ptrs[A7R3_DCAL_PARAM_BGAIN], A7R3_DCAL_SLIDER_STEPS, &g_dcal_bgain_props);
    zero_node(&g_sub_dcal_pages[2], node_vptr, g_sub_dcal_p3_ptrs, 4, &g_subpage_props);
    /* P1-1 page 4: live sidebar open / shortcut key / side / S1 exit. */
    zero_node(&g_dcal_s1_nodes[0], node_vptr, NULL, 0, &g_opt_dcal_s1_on_props);
    zero_node(&g_dcal_s1_nodes[1], node_vptr, NULL, 0, &g_opt_dcal_s1_off_props);
    zero_node(&g_sub_dcal_p4_nodes[0], node_vptr, NULL, 0, &g_dcal_open_props);
    zero_node(&g_sub_dcal_p4_nodes[1], node_vptr, g_dcal_keyopt_ptrs, 7, &g_dcal_key_props);
    zero_node(&g_sub_dcal_p4_nodes[2], node_vptr, g_dcal_sideopt_ptrs, 2, &g_dcal_side_props);
    zero_node(&g_sub_dcal_p4_nodes[3], node_vptr, g_dcal_s1_ptrs, 2, &g_dcal_s1_props);
    zero_node(&g_sub_dcal_pages[3], node_vptr, g_sub_dcal_p4_ptrs, 4, &g_subpage_props);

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

    /* V1.82: LUT Detail — one-page submenus and six-field page. */
    zero_node(&g_lutdet_level_row, node_vptr, &g_lutdet_opt_ptrs[LUTDET_OPT_LEVEL], 15, &g_lutdet_level_props);
    zero_node(&g_lutdet_mode_row,  node_vptr, &g_lutdet_opt_ptrs[LUTDET_OPT_MODE],   2, &g_lutdet_mode_props);
    zero_node(&g_lutdet_vh_row,    node_vptr, &g_lutdet_opt_ptrs[LUTDET_OPT_VH],     5, &g_lutdet_vh_props);
    zero_node(&g_lutdet_bw_row,    node_vptr, &g_lutdet_opt_ptrs[LUTDET_OPT_BW],     5, &g_lutdet_bw_props);
    zero_node(&g_lutdet_limit_row, node_vptr, &g_lutdet_opt_ptrs[LUTDET_OPT_LIMIT],  8, &g_lutdet_limit_props);
    zero_node(&g_lutdet_crisp_row, node_vptr, &g_lutdet_opt_ptrs[LUTDET_OPT_CRISP],  8, &g_lutdet_crisp_props);
    zero_node(&g_lutdet_hi_row,    node_vptr, &g_lutdet_opt_ptrs[LUTDET_OPT_HI],     5, &g_lutdet_hi_props);

    zero_node(&g_sub_lut_detail_page, node_vptr, g_sub_lut_detail_row_ptrs, 4, &g_subpage_props);
    zero_node(&g_sub_lut_detail_adj_page, node_vptr, g_sub_lut_detail_field_ptrs, 3, &g_subpage_props);
    zero_node(&g_sub_lut_detail_adj_root, node_vptr, g_sub_lut_detail_adj_page_ptrs, 1, &g_sub_lut_detail_adj_root_props);
    zero_node(&g_sub_lut_detail_root, node_vptr, g_sub_lut_detail_page_ptrs, 2, &g_sub_lut_detail_root_props);

    /* V2 focus-bracket submenu: page 1 = start/shots/step/dir/group/return,
     * page 2 = HUD sticky/shortcut/open sidebar.  Around-focus (V2 dir 2) is
     * intentionally omitted: it needs the V2 LEXP kernel S2 block that ABI3
     * does not have. */
    zero_node(&g_fb_dir_nodes[0], node_vptr, NULL, 0, &g_opt_fb_dir_far_props);
    zero_node(&g_fb_dir_nodes[1], node_vptr, NULL, 0, &g_opt_fb_dir_near_props);
    zero_node(&g_fb_ret_nodes[0], node_vptr, NULL, 0, &g_opt_on_fb_ret_props);
    zero_node(&g_fb_ret_nodes[1], node_vptr, NULL, 0, &g_opt_off_fb_ret_props);
    zero_node(&g_fb_grp_nodes[0], node_vptr, NULL, 0, &g_opt_on_fb_grp_props);
    zero_node(&g_fb_grp_nodes[1], node_vptr, NULL, 0, &g_opt_off_fb_grp_props);
    zero_node(&g_fb_hud_nodes[0], node_vptr, NULL, 0, &g_opt_on_fb_hud_props);
    zero_node(&g_fb_hud_nodes[1], node_vptr, NULL, 0, &g_opt_off_fb_hud_props);
    zero_node(&g_sub_fb_p1_nodes[0], node_vptr, NULL,              0,                   &g_fb_start_props);
    zero_node(&g_sub_fb_p1_nodes[1], node_vptr, g_fb_shots_ptrs,   A7R3_FB_SHOTS_COUNT, &g_fb_shots_props);
    zero_node(&g_sub_fb_p1_nodes[2], node_vptr, g_fb_step_ptrs,    A7R3_FB_STEP_COUNT,  &g_fb_step_props);
    zero_node(&g_sub_fb_p1_nodes[3], node_vptr, g_fb_dir_ptrs,     2,                   &g_fb_dir_props);
    zero_node(&g_sub_fb_p1_nodes[4], node_vptr, g_fb_grp_opt_ptrs, 2,                   &g_fb_grp_props);
    zero_node(&g_sub_fb_p1_nodes[5], node_vptr, g_fb_ret_opt_ptrs, 2,                   &g_fb_ret_props);
    zero_node(&g_sub_fb_pages[0], node_vptr, g_sub_fb_p1_ptrs, 6, &g_subpage_props);
    zero_node(&g_sub_fb_p2_nodes[0], node_vptr, g_fb_hud_opt_ptrs, 2, &g_fb_hud_props);
    zero_node(&g_sub_fb_p2_nodes[1], node_vptr, g_fb_keyopt_ptrs, A7R3_FBVIEW_SHORTCUT_COUNT, &g_fb_key_props);
    zero_node(&g_sub_fb_p2_nodes[2], node_vptr, NULL, 0, &g_fb_open_props);
    zero_node(&g_sub_fb_pages[1], node_vptr, g_sub_fb_p2_ptrs, 3, &g_subpage_props);
    zero_node(&g_sub_fb_root, node_vptr, g_sub_fb_page_ptrs, 2, &g_sub_fb_root_props);

    /* V1.50/V1.82: sub-menu page 1 — live-view sidebar settings + LUT细节 */
    zero_node(&g_lutv_s1_nodes[0], node_vptr, NULL, 0, &g_opt_on_lutv_s1_props);
    zero_node(&g_lutv_s1_nodes[1], node_vptr, NULL, 0, &g_opt_off_lutv_s1_props);
    zero_node(&g_sub_lut_p1_nodes[0], node_vptr, NULL,                  0, &g_lutv_open_props);
    zero_node(&g_sub_lut_p1_nodes[1], node_vptr, g_lutv_keyopt_ptrs,    7, &g_lutv_key_props);
    zero_node(&g_sub_lut_p1_nodes[2], node_vptr, g_lutv_sideopt_ptrs,   2, &g_lutv_side_props);
    zero_node(&g_sub_lut_p1_nodes[3], node_vptr, g_lutv_s1_ptrs,        2, &g_lutv_s1_props);
    zero_node(&g_sub_lut_pages[0], node_vptr, g_sub_lut_p1_ptrs, 4, &g_subpage_props);

    /* Shoot-assist: timed BULB HDR rows (under B门选项) and page-4 interval rows. */
    zero_node(&g_sub_sa_tb_nodes[0], node_vptr, g_sa_tb_sec_ptrs, SA_TB_OPT_COUNT, &g_sa_tb_sec_row_props);
    zero_node(&g_sub_sa_tb_nodes[1], node_vptr, g_sa_tb_cust_ptrs, TB_CUSTOM_COUNT, &g_sa_tb_cust_row_props);
    zero_node(&g_sub_sa_tb_nodes[2], node_vptr, g_sa_tb_mode_ptrs, TB_MODE_COUNT, &g_sa_tb_mode_row_props);
    zero_node(&g_sub_sa_tb_nodes[3], node_vptr, NULL, 0, &g_sa_tb_stop_props);
    zero_node(&g_sub_sa_tb_page, node_vptr, g_sub_sa_tb_ptrs, 4, &g_subpage_props);

    zero_node(&g_sub_sa_ivl_nodes[0], node_vptr, g_sa_ivl_count_opt_ptrs, SA_IVL_COUNT_OPT_COUNT, &g_sa_ivl_count_row_props);
    zero_node(&g_sub_sa_ivl_nodes[1], node_vptr, g_sa_ivl_sec_opt_ptrs, SA_IVL_SEC_OPT_COUNT, &g_sa_ivl_sec_row_props);
    zero_node(&g_sub_sa_ivl_nodes[2], node_vptr, g_sa_ivl_gap_opt_ptrs, SA_IVL_GAP_OPT_COUNT, &g_sa_ivl_gap_row_props);
    zero_node(&g_sub_sa_ivl_nodes[3], node_vptr, g_sa_ivl_mf_opt_ptrs, 2, &g_sa_ivl_mf_row_props);
    zero_node(&g_sub_sa_ivl_nodes[4], node_vptr, g_sa_ivl_start_opt_ptrs, 2, &g_sa_ivl_start_row_props);
    zero_node(&g_sub_sa_ivl_nodes[5], node_vptr, NULL, 0, &g_sa_ivl_stop_row_props);
    zero_node(&g_sub_sa_ivl_page, node_vptr, g_sub_sa_ivl_ptrs, 6, &g_subpage_props);

    /* Page 4: focus bracket / B门选项 / interval / progress / stop-all. */
    zero_node(&g_p4_nodes[0], node_vptr, g_sub_sa_ivl_page_ptrs, 1, &g_sa_sub_ivl_props);
    zero_node(&g_p4_nodes[1], node_vptr, g_sa_prog_opt_ptrs, 2, &g_sa_prog_row_props);
    zero_node(&g_p4_nodes[2], node_vptr, NULL, 0, &g_sa_stop_all_props);
    zero_node(&g_sub_bulb_nodes[0], node_vptr, g_bulb_opt_ptrs, 2, &g_p1_bulb_props);
    zero_node(&g_sub_bulb_nodes[1], node_vptr, g_sub_sa_tb_page_ptrs, 1, &g_sa_sub_tb_props);
    zero_node(&g_sub_bulb_page, node_vptr, g_sub_bulb_ptrs, 2, &g_subpage_props);
    zero_node(&g_sub_bulb_root, node_vptr, g_sub_bulb_page_ptrs, 1, &g_sub_bulb_root_props);
    /* V2.10 double exposure submenu (page 4 row 6). */
    zero_node(&g_sub_dexp_nodes[0], node_vptr, g_dexp_en_opt_ptrs,    2, &g_dexp_en_props);
    zero_node(&g_sub_dexp_nodes[1], node_vptr, g_dexp_blend_opt_ptrs, A7R3_DEXP_BLEND_COUNT, &g_dexp_blend_props);
    zero_node(&g_sub_dexp_nodes[2], node_vptr, g_dexp_ghost_opt_ptrs, A7R3_DEXP_GHOST_COUNT, &g_dexp_ghost_props);
    zero_node(&g_sub_dexp_nodes[3], node_vptr, g_dexp_qual_opt_ptrs,  A7R3_DEXP_QUAL_COUNT,  &g_dexp_qual_props);
    zero_node(&g_sub_dexp_nodes[4], node_vptr, g_dexp_hk_opt_ptrs,    A7R3_DEXP_HKEY_COUNT,  &g_dexp_hk_props);
    zero_node(&g_sub_dexp_nodes[5], node_vptr, NULL,                  0, &g_dexp_br_props);
    zero_node(&g_sub_dexp_nodes[6], node_vptr, NULL,                  0, &g_dexp_clr_props);
    zero_node(&g_sub_dexp_page, node_vptr, g_sub_dexp_ptrs, 7, &g_subpage_props);
    zero_node(&g_sub_dexp_root, node_vptr, g_sub_dexp_page_ptrs, 1, &g_sub_dexp_root_props);
    zero_node(&g_page_nodes[3], node_vptr, g_p4_ptrs, 6, &g_page4_props);

    /* Page 5: SD config auto-save / save-now / version. */
    zero_node(&g_p5_nodes[0], node_vptr, g_cfg_auto_opt_ptrs, 2, &g_cfg_auto_row_props);
    zero_node(&g_p5_nodes[1], node_vptr, NULL, 0, &g_cfg_save_row_props);
    zero_node(&g_p5_nodes[2], node_vptr, NULL, 0, &g_p2_ver_props);
    zero_node(&g_page_nodes[4], node_vptr, g_p5_ptrs, 3, &g_page5_props);

    zero_node(&g_page_nodes[0], node_vptr, g_p1_ptrs, 6, &g_page1_props);
    zero_node(&g_page_nodes[1], node_vptr, g_p2_ptrs, 6, &g_page2_props);
    zero_node(&g_page_nodes[2], node_vptr, g_p3_ptrs, 6, &g_page3_props);

    /* Fixed 5-page layout.  The duplicate SA2 direct-drive focus-bracket
     * entry, focus-memory A/B, bracketing, the page-5 EV-shield duplicate
     * and shoot-assist reset row were removed.  BULB 14-bit RAW and timed
     * BULB HDR now share the page-4 "B门选项" submenu. */
    zero_node(&g_tab7_node, node_vptr, g_tab7_page_ptrs, 5, &g_tab7_props);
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

/* V1.82: LUT Detail is a LUT-dependent adjustment: "LUT off" means no look
 * selected (get_selected() == 0), NOT merely "module installed".  a7r3_lut_is_ready()
 * stays true after install even when no look is selected. */
static int lut_detail_is_available(void)
{
    return a7r3_lut_is_ready() && a7r3_lut_get_selected() > 0 &&
           a7r3_lut_get_abi() >= 3 && a7r3_lut_detail_available();
}

static char g_sa_cust_lbl[TB_CUSTOM_COUNT][24];
static int g_sa_cust_lbl_ready;
static char g_sa_dyn_buf[128];
static char g_p5_dyn_buf[128];
static char g_cfg_dyn_buf[192];

static const char *sa_cust_label(unsigned idx)
{
    unsigned i;
    if (idx >= TB_CUSTOM_COUNT)
        return "";
    if (!g_sa_cust_lbl_ready) {
        for (i = 0u; i < TB_CUSTOM_COUNT; i++) {
            unsigned pos = append_uint(g_sa_cust_lbl[i], 0u, (unsigned)sizeof(g_sa_cust_lbl[i]),
                                       sa_tb_custom_seconds(i));
            append_cstr(g_sa_cust_lbl[i], pos, (unsigned)sizeof(g_sa_cust_lbl[i]), " 秒");
        }
        g_sa_cust_lbl_ready = 1u;
    }
    return g_sa_cust_lbl[idx];
}

static const char *lookup_synthetic_utf8(unsigned res_id)
{
    static const char *const onoff_opt_labels[2] = { "关闭", "开启" };
    static const char *const ivl_count_opt_labels[SA_IVL_COUNT_OPT_COUNT] = {
        "10 张", "30 张", "60 张", "100 张", "200 张", "300 张", "500 张"
    };
    static const char *const ivl_sec_opt_labels[SA_IVL_SEC_OPT_COUNT] = {
        "相机当前快门（普通快门点拍）", "BULB 1 秒", "BULB 2 秒", "BULB 3 秒",
        "BULB 5 秒", "BULB 8 秒", "BULB 10 秒", "BULB 15 秒", "BULB 20 秒",
        "BULB 30 秒", "BULB 60 秒"
    };
    static const char *const ivl_gap_opt_labels[SA_IVL_GAP_OPT_COUNT] = {
        "1 秒", "2 秒", "3 秒", "5 秒", "10 秒", "15 秒", "30 秒"
    };
    static const char *const brk_mode_opt_labels[SA_BRK_MODE_COUNT] = {
        "曝光补偿 EV 包围", "胶片 LUT 包围"
    };
    static const char *const brk_step_opt_labels[SA_BRK_STEP_OPT_COUNT] = {
        "1 刻度（0.33 / 0.5 EV）", "2 刻度（0.67 / 1.0 EV）", "3 刻度（1.0 / 1.5 EV）"
    };
    static const char *const brk_enum_opt_labels[SA_BRK_EV_NUM_OPT_COUNT] = {
        "3 张（-1 ~ +1 步）", "5 张（-2 ~ +2 步）", "7 张（-3 ~ +3 步）"
    };
    static const char *const brk_lnum_opt_labels[SA_BRK_LUT_NUM_OPT_COUNT] = {
        "2 张", "3 张", "4 张", "6 张"
    };
    static const char *const brk_start_opt_labels[2] = {
        "未开始 / 停止（当前）", "开始包围拍摄"
    };
    static const char *const ivl_start_opt_labels[2] = {
        "未开始 / 停止（当前）", "开始延时拍摄"
    };
    static const char *const ev_hold_opt_labels[A7R3_EV_HOLD_COUNT] = {
        "关闭（不启用长按调 EV）", "长按 Fn", "长按 MENU", "长按 C1", "长按 C2",
        "长按 C3", "长按 C4", "长按 AEL", "长按 录像键"
    };
    static const char *const sa_reset_opt_labels[2] = {
        "取消（保持当前参数）", "确认恢复拍摄辅助默认参数"
    };

    if (res_id >= STR_SYN_SA_ONOFF_BASE && res_id < STR_SYN_SA_ONOFF_BASE + 2u)
        return onoff_opt_labels[res_id - STR_SYN_SA_ONOFF_BASE];
    if (res_id >= STR_SYN_SA_IVL_COUNT_BASE && res_id < STR_SYN_SA_IVL_COUNT_BASE + SA_IVL_COUNT_OPT_COUNT)
        return ivl_count_opt_labels[res_id - STR_SYN_SA_IVL_COUNT_BASE];
    if (res_id >= STR_SYN_SA_IVL_SEC_BASE && res_id < STR_SYN_SA_IVL_SEC_BASE + SA_IVL_SEC_OPT_COUNT)
        return ivl_sec_opt_labels[res_id - STR_SYN_SA_IVL_SEC_BASE];
    if (res_id >= STR_SYN_SA_IVL_GAP_BASE && res_id < STR_SYN_SA_IVL_GAP_BASE + SA_IVL_GAP_OPT_COUNT)
        return ivl_gap_opt_labels[res_id - STR_SYN_SA_IVL_GAP_BASE];
    if (res_id >= STR_SYN_SA_BRK_MODE_BASE && res_id < STR_SYN_SA_BRK_MODE_BASE + SA_BRK_MODE_COUNT)
        return brk_mode_opt_labels[res_id - STR_SYN_SA_BRK_MODE_BASE];
    if (res_id >= STR_SYN_SA_BRK_STEP_BASE && res_id < STR_SYN_SA_BRK_STEP_BASE + SA_BRK_STEP_OPT_COUNT)
        return brk_step_opt_labels[res_id - STR_SYN_SA_BRK_STEP_BASE];
    if (res_id >= STR_SYN_SA_BRK_ENUM_BASE && res_id < STR_SYN_SA_BRK_ENUM_BASE + SA_BRK_EV_NUM_OPT_COUNT)
        return brk_enum_opt_labels[res_id - STR_SYN_SA_BRK_ENUM_BASE];
    if (res_id >= STR_SYN_SA_BRK_LNUM_BASE && res_id < STR_SYN_SA_BRK_LNUM_BASE + SA_BRK_LUT_NUM_OPT_COUNT)
        return brk_lnum_opt_labels[res_id - STR_SYN_SA_BRK_LNUM_BASE];
    if (res_id >= STR_SYN_SA_BRK_START_BASE && res_id < STR_SYN_SA_BRK_START_BASE + 2u)
        return brk_start_opt_labels[res_id - STR_SYN_SA_BRK_START_BASE];
    if (res_id >= STR_SYN_SA_IVL_START_BASE && res_id < STR_SYN_SA_IVL_START_BASE + 2u)
        return ivl_start_opt_labels[res_id - STR_SYN_SA_IVL_START_BASE];
    if (res_id >= STR_SYN_EV_HOLD_BASE && res_id < STR_SYN_EV_HOLD_BASE + A7R3_EV_HOLD_COUNT)
        return ev_hold_opt_labels[res_id - STR_SYN_EV_HOLD_BASE];
    if (res_id >= STR_SYN_SA_RESET_BASE && res_id < STR_SYN_SA_RESET_BASE + 2u)
        return sa_reset_opt_labels[res_id - STR_SYN_SA_RESET_BASE];
    static const char *const sa_tb_sec_labels[SA_TB_OPT_COUNT] = {
        "关闭 / 停止拍摄", "5 秒", "10 秒", "15 秒", "20 秒", "30 秒", "45 秒",
        "60 秒 (1 分钟)", "90 秒", "120 秒 (2 分钟)", "180 秒 (3 分钟)",
        "240 秒 (4 分钟)", "300 秒 (5 分钟)", "自定义秒数（由下行设定）"
    };
    static const char *const sa_tb_mode_labels[TB_MODE_COUNT] = {
        "单张定时曝光", "HDR 3 张（T/4 · T · 4T）", "星轨连拍循环（间隔 2 秒）"
    };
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
    static const char *const fb_shots_labels[A7R3_FB_SHOTS_COUNT] = {
        "5张", "7张", "9张", "11张", "13张", "15张", "17张", "19张", "21张"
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
    if (res_id >= STR_SYN_DCAL_PRESET_BASE && res_id < STR_SYN_DCAL_PRESET_BASE + A7R3_DCAL_PRESET_COUNT)
        return g_dcal_preset_labels[res_id - STR_SYN_DCAL_PRESET_BASE];
    if (res_id >= STR_SYN_DCAL_LVL_BASE && res_id < STR_SYN_DCAL_LVL_BASE + A7R3_DCAL_SLIDER_STEPS)
        return g_dcal_lvl_labels[res_id - STR_SYN_DCAL_LVL_BASE];
    if (res_id >= STR_SYN_DCAL_KEY_BASE && res_id < STR_SYN_DCAL_KEY_BASE + 7u)
        return g_dcal_key_labels[res_id - STR_SYN_DCAL_KEY_BASE];
    if (res_id >= STR_SYN_DCAL_SIDE_BASE && res_id < STR_SYN_DCAL_SIDE_BASE + 2u)
        return g_dcal_side_labels[res_id - STR_SYN_DCAL_SIDE_BASE];
    if (res_id >= STR_SYN_DEXP_EN_BASE && res_id < STR_SYN_DEXP_EN_BASE + 2u)
        return g_dexp_en_labels[res_id - STR_SYN_DEXP_EN_BASE];
    if (res_id >= STR_SYN_DEXP_BLEND_BASE &&
        res_id < STR_SYN_DEXP_BLEND_BASE + (unsigned)A7R3_DEXP_BLEND_COUNT)
        return g_dexp_blend_labels[res_id - STR_SYN_DEXP_BLEND_BASE];
    if (res_id >= STR_SYN_DEXP_GHOST_BASE &&
        res_id < STR_SYN_DEXP_GHOST_BASE + (unsigned)A7R3_DEXP_GHOST_COUNT)
        return g_dexp_ghost_labels[res_id - STR_SYN_DEXP_GHOST_BASE];
    if (res_id >= STR_SYN_DEXP_QUAL_BASE &&
        res_id < STR_SYN_DEXP_QUAL_BASE + (unsigned)A7R3_DEXP_QUAL_COUNT)
        return g_dexp_qual_labels[res_id - STR_SYN_DEXP_QUAL_BASE];
    if (res_id >= STR_SYN_DEXP_HK_BASE &&
        res_id < STR_SYN_DEXP_HK_BASE + (unsigned)A7R3_DEXP_HKEY_COUNT)
        return g_dexp_hk_labels[res_id - STR_SYN_DEXP_HK_BASE];
    if (res_id >= STR_SYN_LUTDET_LEVEL_BASE && res_id < STR_SYN_LUTDET_LEVEL_BASE + 15u)
        return g_lutdet_level_labels[res_id - STR_SYN_LUTDET_LEVEL_BASE];
    if (res_id >= STR_SYN_LUTDET_VH_BASE && res_id < STR_SYN_LUTDET_VH_BASE + 5u)
        return g_lutdet_vh_labels[res_id - STR_SYN_LUTDET_VH_BASE];
    if (res_id >= STR_SYN_LUTDET_MODE_BASE && res_id < STR_SYN_LUTDET_MODE_BASE + 2u)
        return g_lutdet_mode_labels[res_id - STR_SYN_LUTDET_MODE_BASE];
    if (res_id >= STR_SYN_LUTDET_BW_BASE && res_id < STR_SYN_LUTDET_BW_BASE + 5u)
        return g_lutdet_bw_labels[res_id - STR_SYN_LUTDET_BW_BASE];
    if (res_id >= STR_SYN_LUTDET_LIMIT_BASE && res_id < STR_SYN_LUTDET_LIMIT_BASE + 8u)
        return g_lutdet_limit_labels[res_id - STR_SYN_LUTDET_LIMIT_BASE];
    if (res_id >= STR_SYN_LUTDET_CRISP_BASE && res_id < STR_SYN_LUTDET_CRISP_BASE + 8u)
        return g_lutdet_crisp_labels[res_id - STR_SYN_LUTDET_CRISP_BASE];
    if (res_id >= STR_SYN_LUTDET_HI_BASE && res_id < STR_SYN_LUTDET_HI_BASE + 5u)
        return g_lutdet_hi_labels[res_id - STR_SYN_LUTDET_HI_BASE];
    if (res_id >= STR_SYN_SA_TB_SEC_BASE && res_id < STR_SYN_SA_TB_SEC_BASE + SA_TB_OPT_COUNT)
        return sa_tb_sec_labels[res_id - STR_SYN_SA_TB_SEC_BASE];
    if (res_id >= STR_SYN_SA_TB_CUST_BASE && res_id < STR_SYN_SA_TB_CUST_BASE + TB_CUSTOM_COUNT)
        return sa_cust_label(res_id - STR_SYN_SA_TB_CUST_BASE);
    if (res_id >= STR_SYN_SA_TB_MODE_BASE && res_id < STR_SYN_SA_TB_MODE_BASE + TB_MODE_COUNT)
        return sa_tb_mode_labels[res_id - STR_SYN_SA_TB_MODE_BASE];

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
    case STR_SYN_LUTVIEW_KEY_BASE + 7u: return "长按多选择器中央";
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
    case STR_SYN_MASK_G:            return "在实时取景画面叠加 1:1 或 2.35:1 构图遮罩";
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
    /* V1.80: 相册显示增强 */
    case STR_SYN_PBE_SUB_T:   return "显示增强";
    case STR_SYN_PBE_SUB_G:   return "进入二级菜单设置相册焦点、回放波形和实时取景显示";
    case STR_SYN_PBWAVE_T:    return "相册示波器";
    case STR_SYN_PBWAVE_G:
        return "相册 DISP 循环新增独立示波器页（无文字遮挡）；单击切换模式，双击放大或退出";
    case STR_SYN_PBWAVE_LUMA: return "亮度波形";
    case STR_SYN_PBWAVE_PARADE: return "RGB 分量图";
    case STR_SYN_PBWAVE_WAVEVEC: return "波形 + 矢量图";
    case STR_SYN_PBWAVE_FALSECOLOR: return "伪色曝光图";
    case STR_SYN_RLCD60_T: return "机背屏 60fps 取景";
    case STR_SYN_RLCD60_G:
        return a7r3_rear_lcd60_is_ready()
            ? "显示质量设为「高」时，在机背 LCD 解锁 60fps 实时取景；EVF 保持原质量"
            : "机背屏模块未就绪（A7R3A 符号或 GOT 校验不匹配），当前不可用";
    case STR_SYN_LVWAVE_T: return "实时取景示波器";
    case STR_SYN_LVWAVE_G:
        return a7r3_lv_wave_is_ready()
            ? "取景画面实时叠加示波器或伪色；单击小窗切换模式，双击放大或退出"
            : "实时取景模块未就绪（只读缓存映射失败或尚未安装），当前不可用";
    case STR_SYN_LVWAVE_LUMA:    return "实时亮度波形";
    case STR_SYN_LVWAVE_PARADE:  return "实时 RGB 分量图";
    case STR_SYN_LVWAVE_WAVEVEC: return "实时波形 + 矢量图";
    case STR_SYN_LVWAVE_FALSECOLOR: return "实时伪色曝光图";
    /* V2.10 圆盘快捷菜单 */
    case STR_SYN_RADIAL_SHORTCUT_T: return "圆盘菜单快捷键";
    case STR_SYN_RADIAL_SHORTCUT_G:
        return "设置在取景器长按哪个按键呼出圆盘菜单（Fn/MENU/C1~C4/多选择器中央，长按 0.45s）";
    /* V2.10 机内双重曝光（实验功能，默认关闭） */
    case STR_SYN_DEXP_SUB_T: return "机内双重曝光";
    case STR_SYN_DEXP_SUB_G:
        return "V2.10 移植，默认关闭；仅合成 JPEG（保留 RAW）；需单拍且开启 JPEG；纯 C 软解软编";
    case STR_SYN_DEXP_EN_T: return "双重曝光开关";
    case STR_SYN_DEXP_EN_G: {
        int reason = 0;
        if (!a7r3_dexp_is_ready())
            return "双重曝光模块未就绪（运行期依赖或 SD 层不可用），当前不可用";
        if (a7r3_dexp_get_state() == A7R3_DEXP_ST_WAIT_SHOT2)
            return "已拍第1张，正在显示重影，请拍第2张合成";
        if (a7r3_dexp_get_state() == A7R3_DEXP_ST_BUSY)
            return "正在软解/合成 JPEG，请稍候...";
        if (!a7r3_dexp_can_enable(&reason)) {
            if (reason == A7R3_DEXP_GATE_DRIVE)
                return "不可用：请先切换到单拍模式";
            if (reason == A7R3_DEXP_GATE_NO_JPEG)
                return "不可用：当前为纯 RAW，请开启 JPEG";
            return "不可用：拍摄状态未就绪";
        }
        return "开启后连续拍两张 JPEG 自动合成 DXP_XXXX.JPG（不覆盖原图与 RAW）";
    }
    case STR_SYN_DEXP_BLEND_T: return "混合模式";
    case STR_SYN_DEXP_BLEND_G:
        return "选择两张 JPEG 的 32 位整数 SWAR 混合方式（Add/Screen 自动保持色度中性）";
    case STR_SYN_DEXP_GHOST_T: return "重影透明度";
    case STR_SYN_DEXP_GHOST_G:
        return "拍摄第2张时在取景画面叠加的第1张半透明参考图透明度";
    case STR_SYN_DEXP_QUAL_T: return "合成 JPEG 画质";
    case STR_SYN_DEXP_QUAL_G:
        return "输出 DXP_XXXX.JPG 的压缩质量（保留第1张 EXIF，不覆盖原图与 RAW）";
    case STR_SYN_DEXP_CLR_T: return "清除第1张";
    case STR_SYN_DEXP_CLR_G:
        return "放弃当前缓存的第1张并释放 84 MB 内存，重新开始";
    case STR_SYN_DEXP_BR_T: return "查看合成图";
    case STR_SYN_DEXP_BR_G:
        return "打开微型浏览器查看双重曝光合成的 JPEG（也可点击取景浮窗直接进入）";
    case STR_SYN_DEXP_HK_T: return "长按隐藏叠影";
    case STR_SYN_DEXP_HK_G:
        return "按住此键暂时隐藏第1张重影便于构图，松开恢复显示";
    case STR_SYN_RESET_T:     return "恢复全部默认设置";
    case STR_SYN_RESET_G:     return "弹窗确认后，把增强开关、LUT 参数与细节、UI 加速恢复默认";
    case STR_SYN_RESET_NO:    return "取消";
    case STR_SYN_RESET_OK:    return "确定恢复全部默认";
    case STR_SYN_SFX_SUB_T:   return "快门音效设置";
    case STR_SYN_SFX_SUB_G:   return "进入二级菜单设置自定义快门音开关、音效选择、音量、试听与扫描";
    case STR_SYN_LUT_SUB_T:   return "LUT 参数调整";
    case STR_SYN_LUT_SUB_G:   return "进入二级菜单调节 LUT 强度、对比度、饱和度、高光、阴影与褪色";
    /* V1.82: LUT Detail (PP Detail group). */
    case STR_SYN_LUTDET_T:     return "LUT细节";
    case STR_SYN_LUTDET_G:
        return a7r3_lut_is_ready() && a7r3_lut_detail_available()
            ? "两页独立子菜单：等级/模式/VH/BW 与 限制/Crispening/高亮细节"
            : "需开启 /tmp_bt/addon_lutdetail 且内核 ABI>=3（默认关闭）";
    case STR_SYN_LUTDET_ADJ_T: return "详细调节";
    case STR_SYN_LUTDET_ADJ_G: return "PP Detail 六级调节：模式、V/H 平衡、B/W 平衡、限制、Crispening、高亮细节";
    case STR_SYN_LUTDET_LEVEL_T: return "细节等级";
    case STR_SYN_LUTDET_LEVEL_G: return "调整 LUT 的细节强度（-7 至 +7）";
    case STR_SYN_LUTDET_MODE_T:  return "模式";
    case STR_SYN_LUTDET_MODE_G:  return "自动：自动优化细节；手动：手动设定细节";
    case STR_SYN_LUTDET_VH_T:    return "V/H 平衡";
    case STR_SYN_LUTDET_VH_G:    return "负值偏向垂直（V），正值偏向水平（H）（-2 至 +2）";
    case STR_SYN_LUTDET_BW_T:    return "B/W 平衡";
    case STR_SYN_LUTDET_BW_G:    return "选择下方 DETAIL（B）与上方 DETAIL（W）的平衡（Type1 至 Type5）";
    case STR_SYN_LUTDET_LIMIT_T: return "限制";
    case STR_SYN_LUTDET_LIMIT_G: return "设定细节的限制等级（0 至 7，数值越高越不易受限）";
    case STR_SYN_LUTDET_CRISP_T: return "Crispening";
    case STR_SYN_LUTDET_CRISP_G: return "设定勾边清晰化等级（0 至 7）";
    case STR_SYN_LUTDET_HI_T:    return "高亮细节";
    case STR_SYN_LUTDET_HI_G:    return "设定高亮度区域的细节等级（0 至 4）";
    /* V1.81: screen calibration */
    case STR_SYN_DCAL_SUB_T:  return "屏幕校色";
    case STR_SYN_DCAL_SUB_G:  return "纯内存调节机背 LCD/EVF；切屏自动重施，不改 JPG/RAW";
    case STR_SYN_DCAL_ENABLE_T: return "启用屏幕校色";
    case STR_SYN_DCAL_ENABLE_G: return "仅作用机背 LCD/EVF 的校色；切换显示后自动按当前路径重施";
    case STR_SYN_DCAL_PRESET_T: return "配方预设";
    case STR_SYN_DCAL_PRESET_G: return "选择苹果 P3、D65 等校色配方；改参数后变为自定义";
    case STR_SYN_DCAL_TEMP_T:  return "色温";
    case STR_SYN_DCAL_TEMP_G:  return "负值偏冷蓝、正值偏暖黄（-30 至 +30）";
    case STR_SYN_DCAL_TINT_T:  return "色调";
    case STR_SYN_DCAL_TINT_G:  return "负值偏绿、正值偏品红（-30 至 +30）";
    case STR_SYN_DCAL_SAT_T:   return "饱和度";
    case STR_SYN_DCAL_SAT_G:   return "调整屏幕色彩饱和度（-30 至 +30）";
    case STR_SYN_DCAL_CONTRAST_T: return "对比度";
    case STR_SYN_DCAL_CONTRAST_G: return "调整屏幕中间调反差（-30 至 +30）";
    case STR_SYN_DCAL_GAMMA_T:  return "伽马";
    case STR_SYN_DCAL_GAMMA_G:  return "调整屏幕 Gamma（-30 至 +30）";
    case STR_SYN_DCAL_RESET_T:  return "恢复默认配方";
    case STR_SYN_DCAL_RESET_G:  return "关闭屏幕校色并恢复 Apple P3 默认参数";
    /* P1-1: new axes + live sidebar */
    case STR_SYN_DCAL_HUE_T:    return "色相";
    case STR_SYN_DCAL_HUE_G:    return "按亮度保持方式旋转屏幕色相（-30 至 +30，映射 ±10°）";
    case STR_SYN_DCAL_RGAIN_T:  return "红增益";
    case STR_SYN_DCAL_RGAIN_G:  return "单独调节红色通道增益（-30 至 +30，0 为中性）";
    case STR_SYN_DCAL_GGAIN_T:  return "绿增益";
    case STR_SYN_DCAL_GGAIN_G:  return "单独调节绿色通道增益（-30 至 +30，0 为中性）";
    case STR_SYN_DCAL_BGAIN_T:  return "蓝增益";
    case STR_SYN_DCAL_BGAIN_G:  return "单独调节蓝色通道增益（-30 至 +30，0 为中性）";
    case STR_SYN_DCAL_OPEN_T:   return "打开实时校色浮窗";
    case STR_SYN_DCAL_OPEN_G:
        return a7r3_display_cal_is_ready()
            ? "退回取景并弹出 1/4 屏侧边浮窗，直接调九轴校色"
            : "校色模块未就绪，当前不可用";
    case STR_SYN_DCAL_KEY_T:    return "校色浮窗唤出键";
    case STR_SYN_DCAL_KEY_G:
        return a7r3_display_cal_is_ready()
            ? "在取景页长按该键 0.45 秒唤出浮窗；与 LUT/EV 快捷键互斥"
            : "校色模块未就绪，当前不可用";
    case STR_SYN_DCAL_SIDE_T:   return "校色浮窗停靠位置";
    case STR_SYN_DCAL_SIDE_G:
        return a7r3_display_cal_is_ready() ? "选择浮窗停靠在屏幕左侧或右侧" : "校色模块未就绪，当前不可用";
    case STR_SYN_DCAL_S1_T:     return "半按快门退出校色浮窗";
    case STR_SYN_DCAL_S1_G:
        return a7r3_display_cal_is_ready()
            ? "开启后半按快门关闭浮窗，对焦事件照常透传"
            : "校色模块未就绪，当前不可用";
    /* V2 focus-bracket submenu strings. */
    case STR_SYN_FB_SUB_T:    return "包围对焦设置";
    case STR_SYN_FB_SUB_G:    return "进入二级菜单设置包围对焦张数、步幅、方向、间隔并启动拍摄";
    case STR_SYN_FB_START_T:
        return a7r3_focus_bracket_is_running() ? "停止包围对焦" : "开始包围对焦";
    case STR_SYN_FB_START_G:
        return "返回取景页并提示等待按快门，对好焦点按快门后自动开始包围对焦";
    case STR_SYN_FB_SHOTS_T:  return "拍摄张数";
    case STR_SYN_FB_SHOTS_G:  return "设置包围对焦序列的最大拍摄张数 (到限位自动停机)";
    case STR_SYN_FB_STEP_T:   return "对焦步幅";
    case STR_SYN_FB_STEP_G:   return "设置每两张照片之间步进马达移动的步数 (1 至 10 步)";
    case STR_SYN_FB_DIR_T:    return "步进方向";
    case STR_SYN_FB_DIR_G:    return "设置对焦点移动方向：由近到远或由远到近";
    case STR_SYN_FB_DIR_FAR:  return "近 -> 远";
    case STR_SYN_FB_DIR_NEAR: return "远 -> 近";
    case STR_SYN_FB_RET_T:    return "拍完回原点";
    case STR_SYN_FB_RET_G:    return "拍摄结束后自动退回起始焦点并恢复原对焦模式";
    case STR_SYN_FB_GRP_T:    return "照片以组显示";
    case STR_SYN_FB_GRP_G:    return "将同一次包围对焦拍摄的照片合并为原生连拍组（需开启相机连拍组显示）";
    case STR_SYN_FB_HUD_T:    return "拍摄时状态常驻";
    case STR_SYN_FB_HUD_G:    return "开始拍摄后自动显示张数计数并保持到拍摄结束（关闭则仅用短暂提示）";
    case STR_SYN_FB_KEY_T:    return "浮窗快捷键";
    case STR_SYN_FB_KEY_G:    return "设置在取景器长按哪个按键打开/关闭包围对焦浮窗（长按切换）";
    case STR_SYN_FB_OPEN_T:   return "打开包围对焦浮窗";
    case STR_SYN_FB_OPEN_G:   return "退出设置菜单并打开包围对焦侧栏（也可用长按快捷键唤出）";
    case STR_SYN_SA_FMEM_SUB_T:    return "焦点记忆 A/B";
    case STR_SYN_SA_FMEM_SUB_G:    return "记录当前镜头对焦刻度并闭环回位（需镜头距离回读）";
    case STR_SYN_SA_FMEM_SAVE_A_T: return "记录焦点 A";
    case STR_SYN_SA_FMEM_GO_A_T:   return "回到焦点 A";
    case STR_SYN_SA_FMEM_SAVE_B_T: return "记录焦点 B";
    case STR_SYN_SA_FMEM_GO_B_T:   return "回到焦点 B";
    case STR_SYN_SA_TB_SUB_T:      return "定时 B 门 HDR";
    case STR_SYN_SA_TB_SEC_T:      return "定时曝光秒数";
    case STR_SYN_SA_TB_SEC_G:      return "需 M 档且快门设为 BULB；第 2/3 张自动切 MF 锁焦防跑焦";
    case STR_SYN_SA_TB_CUST_T:     return "自定义秒数";
    case STR_SYN_SA_TB_CUST_G:     return "设定「自定义秒数」选项所用的秒数（1 至 600 秒）";
    case STR_SYN_SA_TB_MODE_T:     return "B 门拍摄模式";
    case STR_SYN_SA_TB_MODE_G:     return "单张 / HDR 3 张（自动锁焦并恢复）/ 星轨循环（开菜单停）";
    case STR_SYN_SA_TB_STOP_T:     return "停止定时 B 门";
    case STR_SYN_SA_STOP_ALL_T:    return "停止当前拍摄任务";
    case STR_SYN_SA_STOP_ALL_G:    return "中止进行中的景深/定时 B 门/焦点回位并恢复原对焦参数";
    case STR_SYN_SA_FMEM_A_LIVE:
        a7r3_shoot_assist_fmem_guide(0, g_sa_dyn_buf, (unsigned)sizeof(g_sa_dyn_buf));
        return g_sa_dyn_buf;
    case STR_SYN_SA_FMEM_B_LIVE:
        a7r3_shoot_assist_fmem_guide(1, g_sa_dyn_buf, (unsigned)sizeof(g_sa_dyn_buf));
        return g_sa_dyn_buf;
    case STR_SYN_SA_TB_LIVE:
        a7r3_shoot_assist_tb_status(g_sa_dyn_buf, (unsigned)sizeof(g_sa_dyn_buf));
        return g_sa_dyn_buf;
    case STR_SYN_SA_STATUS_MSG:
        return a7r3_shoot_assist_status_msg();
    case STR_SYN_BULB_OPT_SUB_T:   return "B门选项";
    case STR_SYN_BULB_OPT_SUB_G:   return "B门拍摄设置：14-bit RAW 与定时 B 门 HDR";
    case STR_SYN_SA_PROG_T:        return "拍摄进度小窗";
    case STR_SYN_SA_PROG_G:        return "拍摄时在屏幕左下角叠加当前张数与总张数（开菜单自动隐藏，不覆盖原生 OSD）";
    case STR_SYN_SA_IVL_SUB_T:     return "延时摄影间隔定时";
    case STR_SYN_SA_IVL_SUB_G:     return "设定总张数、单张曝光与间隔后自动连拍；开菜单或选停止即可安全结束";
    case STR_SYN_SA_IVL_COUNT_T:   return "延时总张数";
    case STR_SYN_SA_IVL_SEC_T:     return "单张曝光时间";
    case STR_SYN_SA_IVL_SEC_G:     return "「相机当前快门」用普通快门点拍（A/S/P/M 均可）；指定秒数走 BULB（需 M 档）";
    case STR_SYN_SA_IVL_GAP_T:     return "张间间隔";
    case STR_SYN_SA_IVL_GAP_G:     return "上一张曝光写卡完成后到下一张开拍前的等待秒数";
    case STR_SYN_SA_IVL_MF_T:      return "延时全程锁定对焦";
    case STR_SYN_SA_IVL_MF_G:      return "开启后开拍切 MF 锁定焦点，全部完成或中止后恢复原对焦模式";
    case STR_SYN_SA_IVL_START_T:   return "启动延时拍摄";
    case STR_SYN_SA_IVL_START_G:   return "选「开始延时拍摄」自动退菜单连拍；拍摄中按 MENU 或选第 1 项即安全停止";
    case STR_SYN_SA_IVL_STOP_T:    return "停止延时摄影";
    case STR_SYN_SA_BRK_SUB_T:     return "包围曝光 / 胶片包围";
    case STR_SYN_SA_BRK_SUB_G:     return "EV 包围或 LUT 胶片包围自动连拍，结束或中止自动恢复原补偿 / 原 LUT";
    case STR_SYN_SA_BRK_MODE_T:    return "包围模式";
    case STR_SYN_SA_BRK_MODE_G:    return "EV 包围偏移曝光补偿（建议 A/S/P 或自动 ISO 的 M 档）；LUT 包围逐张切换胶片滤镜";
    case STR_SYN_SA_BRK_STEP_T:    return "EV 步长刻度";
    case STR_SYN_SA_BRK_STEP_G:    return "以机身补偿刻度为单位（1/3 档机身每刻度 0.33EV，1/2 档机身每刻度 0.5EV）";
    case STR_SYN_SA_BRK_ENUM_T:    return "EV 包围张数";
    case STR_SYN_SA_BRK_ENUM_G:    return "按「负补偿 → 基准 → 正补偿」顺序拍摄，范围夹紧 ±5EV，结束恢复原补偿";
    case STR_SYN_SA_BRK_LNUM_T:    return "LUT 包围张数";
    case STR_SYN_SA_BRK_LNUM_G:    return "从当前已选 LUT 起依次轮换胶片 LUT（不含 0 号原片），结束恢复原选中 LUT";
    case STR_SYN_SA_BRK_START_T:   return "启动包围拍摄";
    case STR_SYN_SA_BRK_START_G:   return "选「开始包围拍摄」自动退菜单连拍；中途开菜单写完当前张即停并恢复参数";
    case STR_SYN_SA_BRK_STOP_T:    return "停止包围拍摄";
    case STR_SYN_EV_HOLD_T:        return "长按按键+拨轮调曝光补偿";
    case STR_SYN_EV_HOLD_G:        return "按住所选按键同时转拨轮调 EV（320ms 内短按透传原键功能；不依赖也不改动物理拨盘屏蔽）";
    case STR_SYN_CFG_AUTO_T:       return "参数自动保存到 SD 卡";
    case STR_SYN_CFG_AUTO_G:       return "参数改动后防抖写入 SD 卡 A7R3EXT\\CONFIG.CFG（只写 SD 卡 /dev/mmc，绝不写机身 Flash）";
    case STR_SYN_CFG_SAVE_T:       return "立即保存参数到 SD 卡";
    case STR_SYN_CFG_SAVE_G:       return "立即把当前扩展参数写入 SD 卡（重新注入扩展后自动恢复）";
    case STR_SYN_SA_RESET_T:       return "恢复拍摄辅助默认参数";
    case STR_SYN_SA_RESET_G:       return "仅恢复本扩展拍摄辅助菜单默认参数（不清焦点记忆 A/B、不改机身参数）";
    case STR_SYN_SA_ONOFF_G:       return "选择「开启」或「关闭」后按确定生效";
    case STR_SYN_EV_HOLD_LIVE: {
        static const char *const k_hold_names[A7R3_EV_HOLD_COUNT] = {
            "关闭", "Fn", "MENU", "C1", "C2", "C3", "C4", "AEL", "录像"
        };
        int hk = a7r3_ev_dial_get_hold_key();
        unsigned p = 0u;
        if (hk < 0 || hk >= A7R3_EV_HOLD_COUNT)
            hk = 0;
        g_p5_dyn_buf[0] = '\0';
        p = append_cstr(g_p5_dyn_buf, p, (unsigned)sizeof(g_p5_dyn_buf), "当前长按 ");
        p = append_cstr(g_p5_dyn_buf, p, (unsigned)sizeof(g_p5_dyn_buf), k_hold_names[hk]);
        p = append_cstr(g_p5_dyn_buf, p, (unsigned)sizeof(g_p5_dyn_buf), " | 物理拨盘屏蔽:");
        p = append_cstr(g_p5_dyn_buf, p, (unsigned)sizeof(g_p5_dyn_buf),
                        a7r3_input_get_ev_dial_shield() ? "开" : "关");
        p = append_cstr(g_p5_dyn_buf, p, (unsigned)sizeof(g_p5_dyn_buf), " | EV接口:");
        p = append_cstr(g_p5_dyn_buf, p, (unsigned)sizeof(g_p5_dyn_buf),
                        a7r3_ev_dial_is_ready() ? "就绪" : "未就绪");
        return g_p5_dyn_buf;
    }
    case STR_SYN_CFG_LIVE:
        a7r3_config_guide(g_cfg_dyn_buf, (unsigned)sizeof(g_cfg_dyn_buf));
        return g_cfg_dyn_buf;
    case STR_SYN_SA_BRK_LIVE:
        a7r3_shoot_assist_brk_status(g_sa_dyn_buf, (unsigned)sizeof(g_sa_dyn_buf));
        return g_sa_dyn_buf;
    case STR_SYN_SA_IVL_LIVE:
        a7r3_shoot_assist_ivl_status(g_sa_dyn_buf, (unsigned)sizeof(g_sa_dyn_buf));
        return g_sa_dyn_buf;
    case STR_SYN_VOL_LOW:     return "低";
    case STR_SYN_VOL_MID:     return "中";
    case STR_SYN_VOL_HIGH:    return "高";
    default:                  return NULL;
    }
}

/* 2026-12-28: show only the actually available SFX choices (1 builtin + N
 * SD files).  With the enlarged 63-file pool a fixed count would leave many
 * blank/gray rows after the real names; keep at least the builtin + the
 * "no SD WAV, tap refresh" placeholder. */
static void sfx_sync_opt_count(void)
{
    unsigned cnt = (unsigned)a7r3_shutter_sfx_count();
    if (cnt < 2u)
        cnt = 2u;
    if (cnt > (unsigned)A7R3_SFX_MAX_TOTAL)
        cnt = (unsigned)A7R3_SFX_MAX_TOTAL;
    if (NODE_SFX_SEL->count != (int)cnt)
        NODE_SFX_SEL->count = (int)cnt;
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
            sfx_sync_opt_count();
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
    if (node == NODE_SFX_SEL)
        sfx_sync_opt_count();
    if (node == NODE_LUT_PACK) {
        int n;

        /* LUT SD scan is deferred at install (92c3c58), so a fresh inject has
         * an empty catalog.  Auto-scan on opening SD LUT pack, exactly like
         * NODE_LUT_SEL below; the explicit scan row remains for re-scans. */
        if (a7r3_lut_count() <= 1) {
            int cnt = a7r3_lut_rescan_sd_sync();
            format_lut_scan_strings(cnt);
        }
        if (a7r3_lut_get_pack() >= a7r3_lut_pack_count())
            a7r3_lut_set_pack(0);
        n = a7r3_lut_pack_count();
        if (NODE_LUT_PACK->count != n)
            NODE_LUT_PACK->count = n;
        if (NODE_LUT_SEL->count != a7r3_lut_count())
            NODE_LUT_SEL->count = a7r3_lut_count();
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
    if (res_id >= STR_SYN_BASE && res_id <= 0x7f0107ffu && g_real_text_setstr_cstr) {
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
    int cur_cat_now = -1;

    /* touchfix candidate31: only scan when actually entering the 7th category
     * (the expanded menu / LUT page), not every time another category repaints. */
    if (self)
        cur_cat_now = *(const int *)((const uint8_t *)self + 0x1d4u);

    /* v2.4 LUT style list fix: the native page layout snapshots the LUT
     * option count/names when page 3 is first rendered.  If the SD catalog
     * is still empty at that point, the LUT style row stays stuck at
     * "关闭 + first item" until the page is left and re-entered.  Scan once
     * when Tab7 first appears, BEFORE the layout is built, so page 3 sees
     * the full catalog immediately.  (The explicit SD-pack/style scan hooks
     * remain as fallback for a card inserted later.) */
    if (cur_cat_now == 7 && !g_tab7_lut_autoscan_done &&
        a7r3_lut_is_ready() && a7r3_lut_count() <= 1 &&
        g_tab7_lut_autoscan_tries < 8) {
        int cnt;
        g_tab7_lut_autoscan_tries++;
        a7r3_log_hex("SDK_LUT_AUTOSCAN_TRY=", (unsigned long)(unsigned)g_tab7_lut_autoscan_tries);
        cnt = a7r3_lut_rescan_sd_sync();
        format_lut_scan_strings(cnt);
        /* v2.4.2: after a cold boot the SD filesystem may not be ready on
         * the first Tab7 entry.  Do NOT latch done on an empty result:
         * retry on subsequent MLT updates (bounded) so page 3 does not stay
         * cached at 2 rows ("关闭 + first look"). */
        if (cnt > 1 || a7r3_lut_count() > 1) {
            g_tab7_lut_autoscan_done = 1;
            a7r3_log_hex("SDK_LUT_AUTOSCAN_OK=", (unsigned long)(unsigned)cnt);
            if (NODE_LUT_SEL->count != a7r3_lut_count())
                NODE_LUT_SEL->count = a7r3_lut_count();
            if (NODE_LUT_PACK->count != a7r3_lut_pack_count())
                NODE_LUT_PACK->count = a7r3_lut_pack_count();
        } else if (g_tab7_lut_autoscan_tries >= 8) {
            g_tab7_lut_autoscan_done = 1;
            a7r3_log_hex("SDK_LUT_AUTOSCAN_GIVEUP=", (unsigned long)(unsigned)g_tab7_lut_autoscan_tries);
        }
    }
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

static int is_lut_detail_proc(int proc_id)
{
    return proc_id >= PROC_ID_EXT_LUTDETAIL_SUBMENU &&
           proc_id <= PROC_ID_EXT_LUTDETAIL_ADJ_SUBMENU;
}

static int is_fb_proc(int proc_id)
{
    return (proc_id >= PROC_ID_EXT_FB_SUBMENU && proc_id <= PROC_ID_EXT_FB_GROUP) ||
           (proc_id >= PROC_ID_EXT_FB_HUD && proc_id <= PROC_ID_EXT_FB_VIEW_OPEN);
}

static int is_lutview_proc(int proc_id)
{
    return proc_id >= PROC_ID_EXT_LUTVIEW_OPEN && proc_id <= PROC_ID_EXT_LUTVIEW_S1;
}

static int is_dcal_proc(int proc_id)
{
    return (proc_id >= PROC_ID_EXT_DCAL_SUBMENU && proc_id <= PROC_ID_EXT_DCAL_RESET) ||
           (proc_id >= PROC_ID_EXT_DCAL_HUE && proc_id <= PROC_ID_EXT_DCAL_S1);
}

static int is_sa_proc(int proc_id)
{
    return proc_id >= PROC_ID_EXT_SA_FMEM_SUB && proc_id <= PROC_ID_EXT_SA_BRK_STOP;
}

static int is_dexp_proc(int proc_id)
{
    return proc_id >= PROC_ID_EXT_DEXP_SUBMENU && proc_id <= PROC_ID_EXT_DEXP_HIDEKEY;
}

static int sa_item_for_proc(int proc_id)
{
    switch (proc_id) {
    case PROC_ID_EXT_SA_TB_SEC_OPT:    return SA_ITEM_TB_SEC_OPT;
    case PROC_ID_EXT_SA_TB_CUSTOM_IDX: return SA_ITEM_TB_CUSTOM_IDX;
    case PROC_ID_EXT_SA_TB_MODE:       return SA_ITEM_TB_MODE;
    case PROC_ID_EXT_SA_PROGRESS:      return SA_ITEM_PROGRESS_OSD;
    case PROC_ID_EXT_SA_IVL_COUNT:     return SA_ITEM_IVL_COUNT_OPT;
    case PROC_ID_EXT_SA_IVL_SEC:       return SA_ITEM_IVL_SEC_OPT;
    case PROC_ID_EXT_SA_IVL_GAP:       return SA_ITEM_IVL_GAP_OPT;
    case PROC_ID_EXT_SA_IVL_MF:        return SA_ITEM_IVL_MF_LOCK;
    case PROC_ID_EXT_SA_IVL_START:     return SA_ITEM_IVL_START;
    case PROC_ID_EXT_SA_BRK_MODE:      return SA_ITEM_BRK_MODE;
    case PROC_ID_EXT_SA_BRK_EVSTEP:    return SA_ITEM_BRK_EV_STEP;
    case PROC_ID_EXT_SA_BRK_EVNUM:     return SA_ITEM_BRK_EV_NUM;
    case PROC_ID_EXT_SA_BRK_LNUM:      return SA_ITEM_BRK_LUT_NUM;
    case PROC_ID_EXT_SA_BRK_START:     return SA_ITEM_BRK_START;
    default:                           return -1;
    }
}

static int sa_grayout_for_proc(int proc_id)
{
    int item = sa_item_for_proc(proc_id);
    return (item >= 0) ? a7r3_shoot_assist_item_grayout(item) : 0;
}

static void *g_mgr_self;

int a7r3_tab7_model_get(int proc_id, int *out_val)
{
    void *m;
    int rc;
    if (!out_val || !g_real_get_value)
        return 0;
    m = g_mgr_self ? g_mgr_self
                   : (void *)(uintptr_t)(g_vu2_base + VU2_PROC_MGR_INST);
    *out_val = 0x7fffffff;
    rc = g_real_get_value(m, proc_id, out_val);
    return (rc || *out_val != 0x7fffffff) ? 1 : 0;
}

void a7r3_tab7_model_set(int proc_id, int val)
{
    void *m;
    if (!g_real_set_value)
        return;
    m = g_mgr_self ? g_mgr_self
                   : (void *)(uintptr_t)(g_vu2_base + VU2_PROC_MGR_INST);
    (void)g_real_set_value(m, proc_id, val);
}

/* V2 focus-bracket compatibility wrappers (same manager bridge). */
int a7r3_native_tab7_get_native_value(int proc_id, int *out_val)
{
    return a7r3_tab7_model_get(proc_id, out_val);
}

int a7r3_native_tab7_set_native_value(int proc_id, int val)
{
    if (!g_real_set_value)
        return 0;
    a7r3_tab7_model_set(proc_id, val);
    return 1;
}

static void do_reset_all(void);

__attribute__((noinline))
static int mgr_get_value_hook(void *mgr, int proc_id, int *out_val)
{
    T7_MARK(0x31);
    if (mgr)
        g_mgr_self = mgr;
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
        case PROC_ID_EXT_PB_WAVE:
            *out_val = a7r3_pb_wave_get_mode();
            return 1;
        case PROC_ID_EXT_REAR_LCD60:
            *out_val = a7r3_rear_lcd60_get_enabled() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_LV_WAVE:
            *out_val = a7r3_lv_wave_get_mode();
            return 1;
        case PROC_ID_EXT_DEXP_ENABLE:
            *out_val = a7r3_dexp_get_enabled() ? 1 : 0;
            return 1;
        case PROC_ID_EXT_DEXP_BLEND:
            *out_val = a7r3_dexp_get_blend_mode();
            return 1;
        case PROC_ID_EXT_DEXP_GHOST:
            *out_val = a7r3_dexp_get_ghost_idx();
            return 1;
        case PROC_ID_EXT_DEXP_QUALITY:
            *out_val = a7r3_dexp_get_quality_idx();
            return 1;
        case PROC_ID_EXT_DEXP_HIDEKEY:
            *out_val = a7r3_dexp_get_hide_key();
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
        case PROC_ID_EXT_LUTDETAIL_LEVEL:
            *out_val = a7r3_lut_detail_get_level();
            return 1;
        case PROC_ID_EXT_LUTDETAIL_MODE:
            *out_val = a7r3_lut_detail_get_mode();
            return 1;
        case PROC_ID_EXT_LUTDETAIL_VH:
            *out_val = a7r3_lut_detail_get_vh();
            return 1;
        case PROC_ID_EXT_LUTDETAIL_BW:
            *out_val = a7r3_lut_detail_get_bw();
            return 1;
        case PROC_ID_EXT_LUTDETAIL_LIMIT:
            *out_val = a7r3_lut_detail_get_limit();
            return 1;
        case PROC_ID_EXT_LUTDETAIL_CRISP:
            *out_val = a7r3_lut_detail_get_crisp();
            return 1;
        case PROC_ID_EXT_LUTDETAIL_HI:
            *out_val = a7r3_lut_detail_get_hi();
            return 1;
        case PROC_ID_EXT_LUT_RESCAN:
            *out_val = 0;
            return 1;
        case PROC_ID_EXT_LUTVIEW_OPEN:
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
        case PROC_ID_EXT_FB_RETURN:
            *out_val = a7r3_focus_bracket_get_auto_return() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_FB_GROUP:
            *out_val = a7r3_focus_bracket_get_group_photos() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_FB_HUD:
            *out_val = a7r3_focus_bracket_get_hud_sticky() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_FB_SHORTCUT:
            *out_val = a7r3_focus_bracket_view_get_shortcut();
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
        case PROC_ID_EXT_DCAL_ENABLE:
            *out_val = a7r3_display_cal_get_enabled() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_DCAL_PRESET:
            *out_val = a7r3_display_cal_get_preset();
            return 1;
        case PROC_ID_EXT_DCAL_TEMP:
            *out_val = a7r3_display_cal_get_param(A7R3_DCAL_PARAM_TEMP) - A7R3_DCAL_SLIDER_MIN;
            return 1;
        case PROC_ID_EXT_DCAL_TINT:
            *out_val = a7r3_display_cal_get_param(A7R3_DCAL_PARAM_TINT) - A7R3_DCAL_SLIDER_MIN;
            return 1;
        case PROC_ID_EXT_DCAL_SAT:
            *out_val = a7r3_display_cal_get_param(A7R3_DCAL_PARAM_SAT) - A7R3_DCAL_SLIDER_MIN;
            return 1;
        case PROC_ID_EXT_DCAL_CONTRAST:
            *out_val = a7r3_display_cal_get_param(A7R3_DCAL_PARAM_CONTRAST) - A7R3_DCAL_SLIDER_MIN;
            return 1;
        case PROC_ID_EXT_DCAL_GAMMA:
            *out_val = a7r3_display_cal_get_param(A7R3_DCAL_PARAM_GAMMA) - A7R3_DCAL_SLIDER_MIN;
            return 1;
        case PROC_ID_EXT_DCAL_HUE:
            *out_val = a7r3_display_cal_get_param(A7R3_DCAL_PARAM_HUE) - A7R3_DCAL_SLIDER_MIN;
            return 1;
        case PROC_ID_EXT_DCAL_RGAIN:
            *out_val = a7r3_display_cal_get_param(A7R3_DCAL_PARAM_RGAIN) - A7R3_DCAL_SLIDER_MIN;
            return 1;
        case PROC_ID_EXT_DCAL_GGAIN:
            *out_val = a7r3_display_cal_get_param(A7R3_DCAL_PARAM_GGAIN) - A7R3_DCAL_SLIDER_MIN;
            return 1;
        case PROC_ID_EXT_DCAL_BGAIN:
            *out_val = a7r3_display_cal_get_param(A7R3_DCAL_PARAM_BGAIN) - A7R3_DCAL_SLIDER_MIN;
            return 1;
        case PROC_ID_EXT_DCAL_OPEN:
            *out_val = 0;
            return 1;
        case PROC_ID_EXT_DCAL_SHORTCUT:
            *out_val = a7r3_display_cal_get_shortcut();
            return 1;
        case PROC_ID_EXT_DCAL_SIDE:
            *out_val = a7r3_display_cal_get_side();
            return 1;
        case PROC_ID_EXT_DCAL_S1:
            *out_val = a7r3_display_cal_get_s1_exit() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_DCAL_RESET:
            *out_val = 0;
            return 1;
        case PROC_ID_EXT_EV_HOLD_KEY:
            *out_val = a7r3_ev_dial_get_hold_key();
            return 1;
        case PROC_ID_EXT_RADIAL_SHORTCUT:
            *out_val = a7r3_radial_menu_get_shortcut();
            return 1;
        case PROC_ID_EXT_CFG_AUTOSAVE:
            *out_val = a7r3_config_get_auto_save() ? 1 : 0;
            return 1;
        case PROC_ID_EXT_CFG_SAVE_NOW:
        case PROC_ID_EXT_SA_RESET_DEFAULT:
            *out_val = 0;
            return 1;
        default:
            if (is_sa_proc(proc_id)) {
                int item = sa_item_for_proc(proc_id);
                *out_val = (item >= 0) ? a7r3_shoot_assist_menu_get(item) : 0;
                return 1;
            }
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
    if (mgr)
        g_mgr_self = mgr;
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
        case PROC_ID_EXT_PB_WAVE:
            a7r3_pb_wave_set_mode(val);
            return 1;
        case PROC_ID_EXT_REAR_LCD60:
            a7r3_rear_lcd60_set_enabled(val == 0 ? 1 : 0, 1);
            return 1;
        case PROC_ID_EXT_LV_WAVE:
            a7r3_lv_wave_set_mode(val);
            return 1;
        case PROC_ID_EXT_DEXP_ENABLE:
            a7r3_dexp_set_enabled(val == 1 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_DEXP_BLEND:
            a7r3_dexp_set_blend_mode(val);
            return 1;
        case PROC_ID_EXT_DEXP_GHOST:
            a7r3_dexp_set_ghost_idx(val);
            return 1;
        case PROC_ID_EXT_DEXP_QUALITY:
            a7r3_dexp_set_quality_idx(val);
            return 1;
        case PROC_ID_EXT_DEXP_HIDEKEY:
            a7r3_dexp_set_hide_key(val);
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
        case PROC_ID_EXT_LUTDETAIL_LEVEL:
            a7r3_lut_detail_set_level(val);
            return 1;
        case PROC_ID_EXT_LUTDETAIL_MODE:
            a7r3_lut_detail_set_mode(val);
            return 1;
        case PROC_ID_EXT_LUTDETAIL_VH:
            a7r3_lut_detail_set_vh(val);
            return 1;
        case PROC_ID_EXT_LUTDETAIL_BW:
            a7r3_lut_detail_set_bw(val);
            return 1;
        case PROC_ID_EXT_LUTDETAIL_LIMIT:
            a7r3_lut_detail_set_limit(val);
            return 1;
        case PROC_ID_EXT_LUTDETAIL_CRISP:
            a7r3_lut_detail_set_crisp(val);
            return 1;
        case PROC_ID_EXT_LUTDETAIL_HI:
            a7r3_lut_detail_set_hi(val);
            return 1;
        case PROC_ID_EXT_LUT_RESCAN:
            return 1;
        case PROC_ID_EXT_LUTVIEW_OPEN:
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
        case PROC_ID_EXT_FB_RETURN:
            a7r3_focus_bracket_set_auto_return(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_FB_GROUP:
            a7r3_focus_bracket_set_group_photos(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_FB_HUD:
            a7r3_focus_bracket_set_hud_sticky(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_FB_SHORTCUT:
            if (val != 0 && a7r3_lut_view_is_ready() &&
                a7r3_lut_view_get_shortcut() == val)
                a7r3_lut_view_set_shortcut(A7R3_LUTVIEW_SHORTCUT_OFF);
            if (val != 0 && a7r3_display_cal_get_shortcut() == val)
                a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_OFF);
            if (val >= 1 && val <= 6 && a7r3_ev_dial_get_hold_key() == val)
                a7r3_ev_dial_set_hold_key(A7R3_EV_HOLD_OFF);
            if (val != 0 && a7r3_radial_menu_is_ready() &&
                a7r3_radial_menu_get_shortcut() == val)
                a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF);
            a7r3_focus_bracket_view_set_shortcut(val);
            return 1;
        case PROC_ID_EXT_LUTVIEW_KEY:
            if (val >= 1 && val <= 6 && a7r3_focus_bracket_view_get_shortcut() == val)
                a7r3_focus_bracket_view_set_shortcut(A7R3_FBVIEW_SHORTCUT_OFF);
            if (val >= 1 && val <= 6 && a7r3_ev_dial_get_hold_key() == val)
                a7r3_ev_dial_apply_hold_key(0);
            if (val >= 1 && val <= 6 && a7r3_display_cal_get_shortcut() == val)
                a7r3_display_cal_set_shortcut(0);
            if (val >= 1 && val <= 6 && a7r3_radial_menu_is_ready() &&
                a7r3_radial_menu_get_shortcut() == val)
                a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF);
            a7r3_lut_view_set_shortcut(val);
            return 1;
        case PROC_ID_EXT_LUTVIEW_SIDE:
            a7r3_lut_view_set_side(val);
            return 1;
        case PROC_ID_EXT_LUTVIEW_S1:
            a7r3_lut_view_set_s1_exit(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_EV_HOLD_KEY:
            if (val >= 1 && val <= 6 && a7r3_focus_bracket_view_get_shortcut() == val)
                a7r3_focus_bracket_view_set_shortcut(A7R3_FBVIEW_SHORTCUT_OFF);
            if (val >= 1 && val <= 6 && a7r3_display_cal_get_shortcut() == val)
                a7r3_display_cal_set_shortcut(0);
            if (val >= 1 && val <= 6 && a7r3_radial_menu_is_ready() &&
                a7r3_radial_menu_get_shortcut() == val)
                a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF);
            a7r3_ev_dial_apply_hold_key(val);
            return 1;
        case PROC_ID_EXT_RADIAL_SHORTCUT:
            if (val != 0 && a7r3_focus_bracket_view_get_shortcut() == val)
                a7r3_focus_bracket_view_set_shortcut(A7R3_FBVIEW_SHORTCUT_OFF);
            if (val != 0 && a7r3_lut_view_is_ready() &&
                a7r3_lut_view_get_shortcut() == val)
                a7r3_lut_view_set_shortcut(A7R3_LUTVIEW_SHORTCUT_OFF);
            if (val != 0 && a7r3_display_cal_is_ready() &&
                a7r3_display_cal_get_shortcut() == val)
                a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_OFF);
            if (val >= A7R3_EV_HOLD_FN && val <= A7R3_EV_HOLD_C4 &&
                a7r3_ev_dial_is_ready() && a7r3_ev_dial_get_hold_key() == val)
                a7r3_ev_dial_set_hold_key(A7R3_EV_HOLD_OFF);
            a7r3_radial_menu_set_shortcut(val);
            return 1;
        case PROC_ID_EXT_CFG_AUTOSAVE:
            a7r3_config_set_auto_save(val == 1 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_SA_RESET_DEFAULT:
            if (val == 1)
                a7r3_shoot_assist_reset_defaults();
            return 1;
        case PROC_ID_EXT_DCAL_ENABLE:
            a7r3_display_cal_set_enabled(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_DCAL_PRESET:
            a7r3_display_cal_set_preset(val);
            return 1;
        case PROC_ID_EXT_DCAL_TEMP:
            a7r3_display_cal_set_param(A7R3_DCAL_PARAM_TEMP, val + A7R3_DCAL_SLIDER_MIN);
            return 1;
        case PROC_ID_EXT_DCAL_TINT:
            a7r3_display_cal_set_param(A7R3_DCAL_PARAM_TINT, val + A7R3_DCAL_SLIDER_MIN);
            return 1;
        case PROC_ID_EXT_DCAL_SAT:
            a7r3_display_cal_set_param(A7R3_DCAL_PARAM_SAT, val + A7R3_DCAL_SLIDER_MIN);
            return 1;
        case PROC_ID_EXT_DCAL_CONTRAST:
            a7r3_display_cal_set_param(A7R3_DCAL_PARAM_CONTRAST, val + A7R3_DCAL_SLIDER_MIN);
            return 1;
        case PROC_ID_EXT_DCAL_GAMMA:
            a7r3_display_cal_set_param(A7R3_DCAL_PARAM_GAMMA, val + A7R3_DCAL_SLIDER_MIN);
            return 1;
        case PROC_ID_EXT_DCAL_HUE:
            a7r3_display_cal_set_param(A7R3_DCAL_PARAM_HUE, val + A7R3_DCAL_SLIDER_MIN);
            return 1;
        case PROC_ID_EXT_DCAL_RGAIN:
            a7r3_display_cal_set_param(A7R3_DCAL_PARAM_RGAIN, val + A7R3_DCAL_SLIDER_MIN);
            return 1;
        case PROC_ID_EXT_DCAL_GGAIN:
            a7r3_display_cal_set_param(A7R3_DCAL_PARAM_GGAIN, val + A7R3_DCAL_SLIDER_MIN);
            return 1;
        case PROC_ID_EXT_DCAL_BGAIN:
            a7r3_display_cal_set_param(A7R3_DCAL_PARAM_BGAIN, val + A7R3_DCAL_SLIDER_MIN);
            return 1;
        case PROC_ID_EXT_DCAL_SHORTCUT:
            /* One physical key has one owner: picking it for dcal clears the
             * same key on EV hold and on the LUT sidebar. */
            if (val >= 1 && val <= 6) {
                if (a7r3_focus_bracket_view_get_shortcut() == val)
                    a7r3_focus_bracket_view_set_shortcut(A7R3_FBVIEW_SHORTCUT_OFF);
                if (a7r3_ev_dial_get_hold_key() == val)
                    a7r3_ev_dial_set_hold_key(0);
                if (a7r3_lut_view_is_ready() && a7r3_lut_view_get_shortcut() == val)
                    a7r3_lut_view_set_shortcut(0);
                if (a7r3_radial_menu_is_ready() && a7r3_radial_menu_get_shortcut() == val)
                    a7r3_radial_menu_set_shortcut(A7R3_RADIAL_SHORTCUT_OFF);
            }
            a7r3_display_cal_set_shortcut(val);
            return 1;
        case PROC_ID_EXT_DCAL_SIDE:
            a7r3_display_cal_set_side(val);
            return 1;
        case PROC_ID_EXT_DCAL_S1:
            a7r3_display_cal_set_s1_exit(val == 0 ? 1 : 0);
            return 1;
        default:
            if (is_sa_proc(proc_id)) {
                int item = sa_item_for_proc(proc_id);
                /* The focus-bracket engine owns the lens while it runs: do
                 * not let any SA2 task (DOF/TB/interval/bracket) start or
                 * change parameters underneath it. */
                if (a7r3_focus_bracket_is_running())
                    return 1;
                if (item >= 0)
                    a7r3_shoot_assist_menu_set(item, val);
                return 1;
            }
            return 1;
        }
    }
    return g_real_set_value(mgr, proc_id, val);
}

__attribute__((noinline))
static int mgr_is_grayout_hook(void *mgr, int proc_id)
{
    T7_MARK(0x33);
    /* Cross-engine interlock (2026-12-28): 包围对焦 and SA2 直驱包围
     * share the lens; gray the other engine's rows while one is busy. */
    if (is_sa_proc(proc_id) && a7r3_focus_bracket_is_running())
        return 1;
    if (is_fb_proc(proc_id) && a7r3_shoot_assist_is_busy())
        return 1;
    if (proc_id == PROC_ID_EXT_DUAL_HUD && !a7r3_dual_hud_has_payload())
        return 1;
    if (is_lut_proc(proc_id) && !a7r3_lut_is_ready())
        return 1;
    if (is_fb_proc(proc_id) && !a7r3_focus_bracket_is_ready())
        return 1;
    if ((proc_id == PROC_ID_EXT_FB_HUD || proc_id == PROC_ID_EXT_FB_SHORTCUT ||
         proc_id == PROC_ID_EXT_FB_VIEW_OPEN) &&
        !a7r3_focus_bracket_view_is_ready())
        return 1;
    /* V1.82: LUT Detail is only usable while a LUT is actually selected. */
    if (is_lut_detail_proc(proc_id) && !lut_detail_is_available())
        return 1;
    if (proc_id == PROC_ID_EXT_PERF_FIX && !a7r3_perf_fix_is_ready())
        return 1;
    if (proc_id == PROC_ID_EXT_STAPLE && !a7r3_staple_track_is_ready())
        return 0;
    if (proc_id == PROC_ID_EXT_BULB14 && !a7r3_bulb14_is_ready())
        return 1;
    if (is_lutview_proc(proc_id) && !a7r3_lut_view_is_ready())
        return 1;
    if (is_dcal_proc(proc_id) && !a7r3_display_cal_is_ready())
        return 1;
    if (proc_id == PROC_ID_EXT_EV_HOLD_KEY)
        return !a7r3_ev_dial_is_ready();
    if (proc_id == PROC_ID_EXT_REAR_LCD60)
        return !a7r3_rear_lcd60_is_ready();
    if (proc_id == PROC_ID_EXT_LV_WAVE)
        return !a7r3_lv_wave_is_ready();
    if (proc_id == PROC_ID_EXT_PB_WAVE)
        return !a7r3_pb_wave_is_ready();
    if (proc_id == PROC_ID_EXT_RADIAL_SHORTCUT)
        return !a7r3_radial_menu_is_ready();
    if (is_dexp_proc(proc_id))
        return !a7r3_dexp_is_ready();
    if (is_sa_proc(proc_id))
        return sa_grayout_for_proc(proc_id);
    if ((proc_id == PROC_ID_EXT_MASK_SUBMENU ||
         proc_id == PROC_ID_EXT_FRAME_MASK || proc_id == PROC_ID_EXT_FRAME_MASK_STYLE) &&
        !a7r3_frame_mask_is_ready())
        return 1;
    if (is_ext_proc(proc_id))
        return 0;
    return g_real_is_grayout(mgr, proc_id);
}

__attribute__((noinline))
static int mgr_is_grayout_val_hook(void *mgr, int proc_id, int val)
{
    if (is_sa_proc(proc_id) && a7r3_focus_bracket_is_running())
        return 1;
    if (is_fb_proc(proc_id) && a7r3_shoot_assist_is_busy())
        return 1;
    if (proc_id == PROC_ID_EXT_DUAL_HUD && !a7r3_dual_hud_has_payload())
        return 1;
    if (is_lut_proc(proc_id) && !a7r3_lut_is_ready())
        return 1;
    if (is_fb_proc(proc_id) && !a7r3_focus_bracket_is_ready())
        return 1;
    if ((proc_id == PROC_ID_EXT_FB_HUD || proc_id == PROC_ID_EXT_FB_SHORTCUT ||
         proc_id == PROC_ID_EXT_FB_VIEW_OPEN) &&
        !a7r3_focus_bracket_view_is_ready())
        return 1;
    /* V1.82: LUT Detail is only usable while a LUT is actually selected. */
    if (is_lut_detail_proc(proc_id) && !lut_detail_is_available())
        return 1;
    if (proc_id == PROC_ID_EXT_PERF_FIX && !a7r3_perf_fix_is_ready())
        return 1;
    if (proc_id == PROC_ID_EXT_STAPLE && !a7r3_staple_track_is_ready())
        return 0;
    if (proc_id == PROC_ID_EXT_BULB14 && !a7r3_bulb14_is_ready())
        return 1;
    if (is_lutview_proc(proc_id) && !a7r3_lut_view_is_ready())
        return 1;
    if (is_dcal_proc(proc_id) && !a7r3_display_cal_is_ready())
        return 1;
    if (proc_id == PROC_ID_EXT_EV_HOLD_KEY)
        return !a7r3_ev_dial_is_ready();
    if (proc_id == PROC_ID_EXT_REAR_LCD60)
        return !a7r3_rear_lcd60_is_ready();
    if (proc_id == PROC_ID_EXT_LV_WAVE)
        return !a7r3_lv_wave_is_ready();
    if (proc_id == PROC_ID_EXT_PB_WAVE)
        return !a7r3_pb_wave_is_ready();
    if (proc_id == PROC_ID_EXT_RADIAL_SHORTCUT)
        return !a7r3_radial_menu_is_ready();
    if (is_dexp_proc(proc_id))
        return !a7r3_dexp_is_ready();
    if (is_sa_proc(proc_id))
        return sa_grayout_for_proc(proc_id);
    if ((proc_id == PROC_ID_EXT_MASK_SUBMENU ||
         proc_id == PROC_ID_EXT_FRAME_MASK || proc_id == PROC_ID_EXT_FRAME_MASK_STYLE) &&
        !a7r3_frame_mask_is_ready())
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
    a7r3_radial_menu_reset();
    a7r3_focus_bracket_reset();
    a7r3_focus_bracket_view_reset();
    a7r3_bulb14_reset();
    a7r3_staple_track_reset();
    a7r3_shutter_sfx_reset();
    a7r3_perf_fix_reset();
    a7r3_wifi5g_reset();
    a7r3_pb_wave_set_mode(0);
    a7r3_rear_lcd60_reset();
    a7r3_lv_wave_set_mode(0);
    a7r3_display_cal_reset();
    /* P1-1: global reset also puts the dcal sidebar back to its defaults
     * (shortcut off, left, S1 exit on). */
    a7r3_display_cal_set_shortcut(A7R3_DCAL_SHORTCUT_OFF);
    a7r3_display_cal_set_side(A7R3_DCAL_SIDE_LEFT);
    a7r3_display_cal_set_s1_exit(1);
    a7r3_shoot_assist_abort_all();
    a7r3_ev_dial_reset();
    a7r3_dexp_set_enabled(0);
    a7r3_shoot_assist_reset_defaults();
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
        case PROC_ID_EXT_FB_START:
            /* Cross-engine interlock: never start focus bracket while
             * any SA2 shoot-assist task is running. */
            if (!a7r3_shoot_assist_is_busy())
                a7r3_focus_bracket_start_or_stop();
            return 1;
        case PROC_ID_EXT_FB_VIEW_OPEN:
            a7r3_focus_bracket_view_request_open_from_menu();
            return 1;
        case PROC_ID_EXT_RESET_ALL:
            do_reset_all();
            return 1;
        case PROC_ID_EXT_LUTVIEW_OPEN:
            a7r3_lut_view_request_open_from_menu();
            a7r3_log_hex("SDK_TAB7_LVOPEN=", 1UL);
            return 1;
        case PROC_ID_EXT_DCAL_RESET:
            a7r3_display_cal_reset();
            return 1;
        case PROC_ID_EXT_DCAL_OPEN:
            a7r3_display_cal_request_open_from_menu();
            a7r3_log_hex("SDK_TAB7_DCOPEN=", 1UL);
            return 1;
        case PROC_ID_EXT_DEXP_CLEAR:
            a7r3_dexp_cancel_shot1();
            return 1;
        case PROC_ID_EXT_DEXP_BROWSE:
            a7r3_dexp_request_open_browser();
            return 1;
        case PROC_ID_EXT_SA_FMEM_SAVE_A:
            a7r3_shoot_assist_menu_exec(SA_EXEC_FMEM_SAVE_A);
            return 1;
        case PROC_ID_EXT_SA_FMEM_GO_A:
            a7r3_shoot_assist_menu_exec(SA_EXEC_FMEM_GO_A);
            return 1;
        case PROC_ID_EXT_SA_FMEM_SAVE_B:
            a7r3_shoot_assist_menu_exec(SA_EXEC_FMEM_SAVE_B);
            return 1;
        case PROC_ID_EXT_SA_FMEM_GO_B:
            a7r3_shoot_assist_menu_exec(SA_EXEC_FMEM_GO_B);
            return 1;
        case PROC_ID_EXT_SA_STOP_ALL:
            a7r3_shoot_assist_abort_all();
            /* "停止当前拍摄任务" also stops the focus bracket. */
            if (a7r3_focus_bracket_is_running())
                a7r3_focus_bracket_start_or_stop();
            return 1;
        case PROC_ID_EXT_SA_TB_STOP:
            a7r3_shoot_assist_menu_set(SA_ITEM_TB_SEC_OPT, 0);
            return 1;
        case PROC_ID_EXT_SA_IVL_STOP:
            a7r3_shoot_assist_menu_set(SA_ITEM_IVL_START, 0);
            return 1;
        case PROC_ID_EXT_SA_BRK_STOP:
            a7r3_shoot_assist_menu_set(SA_ITEM_BRK_START, 0);
            return 1;
        case PROC_ID_EXT_CFG_SAVE_NOW:
            a7r3_config_request_save_now();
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
