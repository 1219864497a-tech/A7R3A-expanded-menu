/* a7r3a_stubs.c - weak stubs for the optional modules.
 *
 * If gesture / frame_mask / lut are not compiled into the module (the -Core
 * build), the entry still references them. Without definitions the .so would
 * carry strong undefined symbols and dlopen(RTLD_NOW) would return NULL with
 * no useful error. Weak definitions make the missing feature a no-op instead.
 *
 * When the real module IS compiled in, its strong symbol wins automatically.
 */

#include <stdint.h>

#define WEAK __attribute__((weak))

/* ---- gesture --------------------------------------------------------- */
WEAK void a7r3_gesture_install(void) {}
WEAK void a7r3_gesture_remove(void) {}
WEAK void a7r3_gesture_set_enabled(int enable) { (void)enable; }
WEAK int  a7r3_gesture_get_enabled(void) { return 0; }
WEAK void a7r3_gesture_tick(void) {}

/* ---- frame mask ------------------------------------------------------ */
WEAK int  a7r3_frame_mask_install(void) { return -1; }
WEAK void a7r3_frame_mask_remove(void) {}
WEAK int  a7r3_frame_mask_is_ready(void) { return 0; }
WEAK void a7r3_frame_mask_set_ratio(int ratio) { (void)ratio; }
WEAK int  a7r3_frame_mask_get_ratio(void) { return 0; }
WEAK void a7r3_frame_mask_set_style(int style) { (void)style; }
WEAK int  a7r3_frame_mask_get_style(void) { return 0; }
WEAK void a7r3_frame_mask_tick(void) {}

/* ---- display calibration (opt-in; full build supplies the real module) -- */
WEAK int  a7r3_display_cal_install(void) { return -1; }
WEAK void a7r3_display_cal_remove(void) {}
WEAK int  a7r3_display_cal_is_ready(void) { return 0; }
WEAK int  a7r3_display_cal_get_enabled(void) { return 0; }
WEAK void a7r3_display_cal_set_enabled(int enable) { (void)enable; }
WEAK int  a7r3_display_cal_get_preset(void) { return 0; }
WEAK void a7r3_display_cal_set_preset(int preset) { (void)preset; }
WEAK int  a7r3_display_cal_get_param(int param) { (void)param; return 0; }
WEAK void a7r3_display_cal_set_param(int param, int val) { (void)param; (void)val; }
WEAK void a7r3_display_cal_reset(void) {}
WEAK void a7r3_display_cal_tick(void) {}
WEAK int  a7r3_display_cal_is_view_open(void) { return 0; }
WEAK int  a7r3_display_cal_get_shortcut(void) { return 0; }
WEAK void a7r3_display_cal_set_shortcut(int mode) { (void)mode; }
WEAK int  a7r3_display_cal_get_side(void) { return 0; }
WEAK void a7r3_display_cal_set_side(int side) { (void)side; }
WEAK int  a7r3_display_cal_get_s1_exit(void) { return 1; }
WEAK void a7r3_display_cal_set_s1_exit(int enable) { (void)enable; }
WEAK void a7r3_display_cal_request_open_from_menu(void) {}
WEAK void a7r3_display_cal_view_force_close(int save_cfg) { (void)save_cfg; }

/* ---- SD config persistence (full build only, opt-in) ------------------- */
WEAK int  a7r3_config_install(void) { return -1; }
WEAK void a7r3_config_remove(void) {}
WEAK void a7r3_config_tick(void) {}
WEAK int  a7r3_config_get_auto_save(void) { return 0; }
WEAK void a7r3_config_set_auto_save(int on) { (void)on; }
WEAK void a7r3_config_request_save_now(void) {}
WEAK void a7r3_config_guide(char *dst, unsigned cap) { if (dst && cap) dst[0] = '\0'; }

/* ---- EV hold-key exposure dial (opt-in; full build real module) -------- */
WEAK int  a7r3_ev_dial_install(void) { return -1; }
WEAK void a7r3_ev_dial_remove(void) {}
WEAK int  a7r3_ev_dial_is_ready(void) { return 0; }
WEAK int  a7r3_ev_dial_get_hold_key(void) { return 0; }
WEAK void a7r3_ev_dial_set_hold_key(int mode) { (void)mode; }
WEAK void a7r3_ev_dial_reset(void) {}
WEAK void a7r3_ev_dial_tick(void) {}
WEAK void a7r3_ev_dial_apply_hold_key(int mode) { (void)mode; }
WEAK void a7r3_ev_dial_retry_symbols(void) {}

/* ---- SA2 shoot assist (full build only; Core/Release keep these weak) --- */
WEAK int  a7r3_shoot_assist_install(void) { return -1; }
WEAK void a7r3_shoot_assist_tick(void) {}
WEAK void a7r3_shoot_assist_remove(void) {}
WEAK int  a7r3_shoot_assist_ready_basic(void) { return 0; }
WEAK int  a7r3_shoot_assist_ready_lens(void) { return 0; }
WEAK void a7r3_shoot_assist_menu_set(int item, int val) { (void)item; (void)val; }
WEAK int  a7r3_shoot_assist_menu_get(int item) { (void)item; return 0; }
WEAK void a7r3_shoot_assist_menu_exec(int action) { (void)action; }
WEAK int  a7r3_shoot_assist_item_grayout(int item) { (void)item; return 1; }
WEAK void a7r3_shoot_assist_abort_all(void) {}
WEAK void a7r3_shoot_assist_dof_status(char *dst, unsigned cap) { (void)dst; (void)cap; }
WEAK void a7r3_shoot_assist_fmem_guide(int slot, char *dst, unsigned cap) { (void)slot; (void)dst; (void)cap; }
WEAK void a7r3_shoot_assist_tb_status(char *dst, unsigned cap) { (void)dst; (void)cap; }
WEAK const char *a7r3_shoot_assist_status_msg(void) { return ""; }
WEAK uintptr_t a7r3_shoot_assist_find_symbol(const char *name) { (void)name; return 0u; }
WEAK int  a7r3_shoot_assist_is_installed(void) { return 0; }
WEAK int  a7r3_shoot_assist_is_busy(void) { return 0; }
WEAK void a7r3_shoot_assist_brk_status(char *dst, unsigned cap) { (void)dst; (void)cap; }
WEAK void a7r3_shoot_assist_ivl_status(char *dst, unsigned cap) { (void)dst; (void)cap; }
WEAK void a7r3_shoot_assist_reset_defaults(void) {}
WEAK unsigned sa_tb_custom_seconds(unsigned idx) { (void)idx; return 0u; }

/* ---- V2 focus-bracket menu (full build only; weak for Core/Release) ----- */
WEAK int  a7r3_focus_bracket_install(void) { return -1; }
WEAK void a7r3_focus_bracket_remove(void) {}
WEAK void a7r3_focus_bracket_reset(void) {}
WEAK int  a7r3_focus_bracket_is_ready(void) { return 0; }
WEAK int  a7r3_focus_bracket_is_running(void) { return 0; }
WEAK void a7r3_focus_bracket_start_or_stop(void) {}
WEAK int  a7r3_focus_bracket_get_shots_idx(void) { return 0; }
WEAK void a7r3_focus_bracket_set_shots_idx(int idx) { (void)idx; }
WEAK int  a7r3_focus_bracket_get_step_idx(void) { return 0; }
WEAK void a7r3_focus_bracket_set_step_idx(int idx) { (void)idx; }
WEAK int  a7r3_focus_bracket_get_dir(void) { return 0; }
WEAK void a7r3_focus_bracket_set_dir(int dir) { (void)dir; }
WEAK int  a7r3_focus_bracket_get_auto_return(void) { return 0; }
WEAK void a7r3_focus_bracket_set_auto_return(int on) { (void)on; }
WEAK int  a7r3_focus_bracket_get_group_photos(void) { return 0; }
WEAK void a7r3_focus_bracket_set_group_photos(int on) { (void)on; }
WEAK int  a7r3_focus_bracket_get_shots_count(void) { return 0; }
WEAK int  a7r3_focus_bracket_get_shots_count_at(int idx) { (void)idx; return 0; }
WEAK int  a7r3_focus_bracket_get_hud_sticky(void) { return 0; }
WEAK void a7r3_focus_bracket_set_hud_sticky(int on) { (void)on; }
WEAK int  a7r3_focus_bracket_get_done_count(void) { return 0; }
WEAK int  a7r3_focus_bracket_get_total_count(void) { return 0; }

/* The V2 around-focus mode needs the FL4 LEXP S2 block, which A7R3A ABI3 does
 * not have.  A7R3_FB_DIR_COUNT=2 keeps that branch unreachable; this weak
 * no-op also keeps Core/Release linkable without V2's long-exp module. */
WEAK void a7r3_long_exp_set_s2_on_block(int on) { (void)on; }

/* ---- lut ------------------------------------------------------------- */
WEAK int  a7r3_lut_install(void) { return -1; }
WEAK void a7r3_lut_remove(void) {}
WEAK void a7r3_lut_reset(void) {}
WEAK int  a7r3_lut_is_ready(void) { return 0; }
WEAK int  a7r3_lut_count(void) { return 0; }
WEAK const char *a7r3_lut_get_name(int idx) { (void)idx; return (const char *)0; }
WEAK int  a7r3_lut_get_selected(void) { return 0; }
WEAK void a7r3_lut_select(int idx) { (void)idx; }
WEAK int  a7r3_lut_get_strength(void) { return 0; }
WEAK int  a7r3_lut_pack_count(void) { return 1; }
WEAK const char *a7r3_lut_pack_name(int idx) { (void)idx; return (const char *)0; }
WEAK int  a7r3_lut_get_pack(void) { return 0; }
WEAK void a7r3_lut_set_pack(int idx) { (void)idx; }
WEAK int  a7r3_lut_get_highlights(void) { return 6; }
WEAK void a7r3_lut_set_highlights(int idx) { (void)idx; }
WEAK int  a7r3_lut_get_shadows(void) { return 6; }
WEAK void a7r3_lut_set_shadows(int idx) { (void)idx; }
WEAK int  a7r3_lut_is_mono(int idx) { (void)idx; return 0; }
WEAK void a7r3_lut_set_strength(int idx) { (void)idx; }
WEAK int  a7r3_lut_get_contrast(void) { return 0; }
WEAK void a7r3_lut_set_contrast(int idx) { (void)idx; }
WEAK int  a7r3_lut_get_sat(void) { return 0; }
WEAK void a7r3_lut_set_sat(int idx) { (void)idx; }
WEAK int  a7r3_lut_get_fade(void) { return 0; }
WEAK void a7r3_lut_set_fade(int idx) { (void)idx; }
WEAK int  a7r3_lut_rescan_sd_sync(void) { return -1; }

/* ---- playback focus box (parked: its vtable hooks crash on this firmware) -- */
WEAK int  a7r3_pb_focus_install(void) { return -1; }
WEAK void a7r3_pb_focus_remove(void) {}
WEAK void a7r3_pb_focus_set_enabled(int enable) { (void)enable; }
WEAK int  a7r3_pb_focus_get_enabled(void) { return 0; }
WEAK void a7r3_pb_focus_tick(int force) { (void)force; }

/* ---- shutter sound (parked: install crashes on this firmware) ------------ */
WEAK int  a7r3_shutter_sfx_install(void) { return -1; }
WEAK void a7r3_shutter_sfx_uninstall(void) {}
WEAK void a7r3_shutter_sfx_set_enabled(int enable) { (void)enable; }
WEAK int  a7r3_shutter_sfx_get_enabled(void) { return 0; }
WEAK void a7r3_shutter_sfx_refresh_state(void) {}

/* ---- pb_focus API used by native_tab7 ---------------------------------- */
WEAK int  a7r3_pb_focus_allow_stamp(void) { return 0; }
WEAK int  a7r3_pb_focus_get_mode(void) { return 0; }
WEAK void a7r3_pb_focus_set_mode(int m) { (void)m; }
WEAK void a7r3_pb_focus_on_disp_mode(int m) { (void)m; }

/* ---- playback waveform (V1.80) ----------------------------------------- */
WEAK int  a7r3_pb_wave_install(void) { return -1; }
WEAK int  a7r3_pb_wave_is_ready(void) { return 0; }
WEAK void a7r3_pb_wave_remove(void) {}
WEAK void a7r3_pb_wave_tick(void) {}
WEAK void a7r3_pb_wave_set_mode(int mode) { (void)mode; }
WEAK int  a7r3_pb_wave_get_mode(void) { return 0; }
WEAK int  a7r3_pb_wave_is_enlarged(void) { return 0; }
WEAK void a7r3_pb_wave_note_layout(void *self, int dev, int mode)
{ (void)self; (void)dev; (void)mode; }
WEAK void a7r3_pb_wave_note_group_type(int t) { (void)t; }

/* ---- shutter sfx API used by native_tab7 ------------------------------- */
WEAK int  a7r3_shutter_sfx_count(void) { return 0; }
WEAK int  a7r3_shutter_sfx_get_mode(void) { return 0; }
WEAK void a7r3_shutter_sfx_set_mode(int m) { (void)m; }
WEAK int  a7r3_shutter_sfx_get_selected(void) { return 0; }
WEAK void a7r3_shutter_sfx_select(int i) { (void)i; }
WEAK int  a7r3_shutter_sfx_get_volume(void) { return 0; }
WEAK void a7r3_shutter_sfx_set_volume(int v) { (void)v; }
WEAK const char *a7r3_shutter_sfx_name(int i) { (void)i; return (const char *)0; }
WEAK void a7r3_shutter_sfx_preview(int i) { (void)i; }
WEAK int  a7r3_shutter_sfx_rescan_sd(void) { return -1; }
WEAK int  a7r3_shutter_sfx_rescan_sd_sync(void) { return -1; }
WEAK int  a7r3_shutter_sfx_sd_count(void) { return 0; }
WEAK void a7r3_shutter_sfx_reset(void) {}

/* ---- UI 60 fps (V1.40) ------------------------------------------------ */
WEAK int  a7r3_perf_fix_install(void) { return -1; }
WEAK void a7r3_perf_fix_remove(void) {}
WEAK int  a7r3_perf_fix_is_ready(void) { return 0; }
WEAK int  a7r3_perf_fix_get_enabled(void) { return 0; }
WEAK void a7r3_perf_fix_set_enabled(int on) { (void)on; }
WEAK void a7r3_perf_fix_reset(void) {}

/* frame_mask is stubbed in the release build; the stat probe too. */
WEAK unsigned long a7r3_frame_mask_stat(int idx) { (void)idx; return 0; }

/* ---- live-view LUT sidebar (V1.50) ------------------------------------ */
WEAK int  a7r3_lut_view_install(void) { return -1; }
WEAK void a7r3_lut_view_remove(void) {}
WEAK int  a7r3_lut_view_is_ready(void) { return 0; }
WEAK int  a7r3_lut_view_is_open(void) { return 0; }
WEAK void a7r3_lut_view_request_open_from_menu(void) {}
WEAK int  a7r3_lut_view_get_shortcut(void) { return 0; }
WEAK void a7r3_lut_view_set_shortcut(int mode) { (void)mode; }
WEAK int  a7r3_lut_view_get_side(void) { return 0; }
WEAK void a7r3_lut_view_set_side(int side) { (void)side; }
WEAK int  a7r3_lut_view_get_s1_exit(void) { return 1; }
WEAK void a7r3_lut_view_set_s1_exit(int enable) { (void)enable; }
WEAK void a7r3_lut_view_reset(void) {}
WEAK void a7r3_lut_view_tick(void) {}
WEAK int  a7r3_lut_get_abi(void) { return 1; }
WEAK int  a7r3_lut_strength_max(void) { return 9; }

/* ---- 14-bit BULB RAW (V1.50) ------------------------------------------ */
WEAK int  a7r3_bulb14_install(void) { return -1; }
WEAK void a7r3_bulb14_remove(void) {}
WEAK int  a7r3_bulb14_is_ready(void) { return 0; }
WEAK int  a7r3_bulb14_get_enabled(void) { return 0; }
WEAK void a7r3_bulb14_set_enabled(int on) { (void)on; }
WEAK void a7r3_bulb14_reset(void) {}

/* ---- STAPLE 追踪 AF ---------------------------------------------------- */
WEAK int  a7r3_staple_track_install(void) { return -1; }
WEAK void a7r3_staple_track_remove(void) {}
WEAK void a7r3_staple_track_reset(void) {}
WEAK int  a7r3_staple_track_is_ready(void) { return 0; }
WEAK int  a7r3_staple_track_get_enabled(void) { return 0; }
WEAK void a7r3_staple_track_set_enabled(int on) { (void)on; }
WEAK unsigned long a7r3_staple_track_get_hits(void) { return 0UL; }

/* ---- 5GHz WiFi (V1.77) ------------------------------------------------- */
WEAK int  a7r3_wifi5g_install(void) { return -1; }
WEAK void a7r3_wifi5g_remove(void) {}
WEAK int  a7r3_wifi5g_is_ready(void) { return 0; }
WEAK int  a7r3_wifi5g_get_mode(void) { return 0; }
WEAK void a7r3_wifi5g_set_mode(int mode) { (void)mode; }
WEAK unsigned a7r3_wifi5g_get_channel(void) { return 0u; }
WEAK int  a7r3_wifi5g_get_enabled(void) { return 0; }
WEAK void a7r3_wifi5g_set_enabled(int on) { (void)on; }
WEAK void a7r3_wifi5g_reset(void) {}

/* ---- V2.10 rear LCD 60fps (optional in Core/Release builds) ----------- */
WEAK int  a7r3_rear_lcd60_install(void) { return -1; }
WEAK void a7r3_rear_lcd60_remove(void) {}
WEAK int  a7r3_rear_lcd60_is_ready(void) { return 0; }
WEAK int  a7r3_rear_lcd60_get_enabled(void) { return 0; }
WEAK void a7r3_rear_lcd60_set_enabled(int on, int apply_live)
{ (void)on; (void)apply_live; }
WEAK void a7r3_rear_lcd60_reset(void) {}

/* ---- V2.10 live-view scope (optional in Core/Release builds) ----------- */
WEAK int  a7r3_lv_wave_install(void) { return -1; }
WEAK void a7r3_lv_wave_remove(void) {}
WEAK int  a7r3_lv_wave_is_ready(void) { return 0; }
WEAK void a7r3_lv_wave_set_mode(int mode) { (void)mode; }
WEAK int  a7r3_lv_wave_get_mode(void) { return 0; }
WEAK void a7r3_lv_wave_tick(void) {}
WEAK int  a7r3_lv_wave_handle_touch(unsigned phase, int x, int y, unsigned ms)
{ (void)phase; (void)x; (void)y; (void)ms; return 0; }
WEAK void a7r3_lv_wave_clear_grab(void) {}

/* ---- V2.10 audio-meter relocation (optional in Core/Release builds) ---- */
WEAK int  a7r3_audio_pos_install(void) { return -1; }
WEAK void a7r3_audio_pos_remove(void) {}
WEAK void a7r3_audio_pos_set_moved(int moved) { (void)moved; }
WEAK int  a7r3_audio_pos_is_moved(void) { return 0; }

/* ---- V2.10 in-camera double exposure (full build only, default off) ---- */
WEAK int  a7r3_dexp_install(void) { return -1; }
WEAK void a7r3_dexp_remove(void) {}
WEAK int  a7r3_dexp_is_ready(void) { return 0; }
WEAK int  a7r3_dexp_can_enable(int *out_reason)
{ if (out_reason) *out_reason = 1; return 0; }
WEAK int  a7r3_dexp_get_enabled(void) { return 0; }
WEAK void a7r3_dexp_set_enabled(int on) { (void)on; }
WEAK int  a7r3_dexp_get_state(void) { return 0; }
WEAK void a7r3_dexp_cancel_shot1(void) {}
WEAK int  a7r3_dexp_get_blend_mode(void) { return 0; }
WEAK void a7r3_dexp_set_blend_mode(int mode) { (void)mode; }
WEAK int  a7r3_dexp_get_quality_idx(void) { return 1; }
WEAK void a7r3_dexp_set_quality_idx(int idx) { (void)idx; }
WEAK int  a7r3_dexp_get_ghost_idx(void) { return 2; }
WEAK void a7r3_dexp_set_ghost_idx(int idx) { (void)idx; }
WEAK int  a7r3_dexp_get_hide_key(void) { return 4; }
WEAK void a7r3_dexp_set_hide_key(int mode) { (void)mode; }
WEAK void a7r3_dexp_request_open_browser(void) {}
WEAK int  a7r3_dexp_browser_is_open(void) { return 0; }
WEAK int  a7r3_dexp_ghost_active(void) { return 0; }
WEAK void a7r3_dexp_on_write_still(void *mpr_if) { (void)mpr_if; }
WEAK void a7r3_dexp_note_mpr(void *mpr_if, unsigned long media_id)
{ (void)mpr_if; (void)media_id; }
WEAK void a7r3_dexp_note_prereg(void *mpr_if, unsigned long media_id,
                                uint32_t ltm_w0, uint32_t ltm_w1, uint32_t ltm_w2,
                                uint32_t dcf_obj_info, uint32_t dir_no, uint32_t file_no)
{ (void)mpr_if; (void)media_id; (void)ltm_w0; (void)ltm_w1; (void)ltm_w2;
  (void)dcf_obj_info; (void)dir_no; (void)file_no; }
WEAK void a7r3_dexp_tick(void) {}
WEAK void a7r3_dexp_get_diag(int *out_drv_mode, int *out_img_qual)
{ if (out_drv_mode) *out_drv_mode = -1; if (out_img_qual) *out_img_qual = -1; }

/* ---- V2.10 circular quick menu (full build only) ----------------------- */
WEAK int  a7r3_radial_menu_install(void) { return -1; }
WEAK void a7r3_radial_menu_remove(void) {}
WEAK int  a7r3_radial_menu_is_ready(void) { return 0; }
WEAK int  a7r3_radial_menu_is_open(void) { return 0; }
WEAK int  a7r3_radial_menu_get_shortcut(void) { return 0; }
WEAK void a7r3_radial_menu_set_shortcut(int mode) { (void)mode; }
WEAK void a7r3_radial_menu_reset(void) {}
WEAK void a7r3_radial_menu_tick(void) {}

/* ---- V2 focus-bracket sidebar (full build only; weak for Core/Release) -- */
WEAK int  a7r3_focus_bracket_view_install(void) { return -1; }
WEAK void a7r3_focus_bracket_view_remove(void) {}
WEAK int  a7r3_focus_bracket_view_is_ready(void) { return 0; }
WEAK int  a7r3_focus_bracket_view_is_open(void) { return 0; }
WEAK void a7r3_focus_bracket_view_request_open_from_menu(void) {}
WEAK void a7r3_focus_bracket_view_force_close(int save_cfg) { (void)save_cfg; }
WEAK int  a7r3_focus_bracket_view_get_shortcut(void) { return 0; }
WEAK void a7r3_focus_bracket_view_set_shortcut(int mode) { (void)mode; }
WEAK void a7r3_focus_bracket_view_reset(void) {}
WEAK void a7r3_focus_bracket_view_tick(void) {}
