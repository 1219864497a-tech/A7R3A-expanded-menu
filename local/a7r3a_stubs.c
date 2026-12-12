/* a7r3a_stubs.c - weak stubs for the optional modules.
 *
 * If gesture / frame_mask / lut are not compiled into the module (the -Core
 * build), the entry still references them. Without definitions the .so would
 * carry strong undefined symbols and dlopen(RTLD_NOW) would return NULL with
 * no useful error. Weak definitions make the missing feature a no-op instead.
 *
 * When the real module IS compiled in, its strong symbol wins automatically.
 */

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
WEAK void a7r3_frame_mask_set_ratio(int ratio) { (void)ratio; }
WEAK int  a7r3_frame_mask_get_ratio(void) { return 0; }
WEAK void a7r3_frame_mask_set_style(int style) { (void)style; }
WEAK int  a7r3_frame_mask_get_style(void) { return 0; }
WEAK void a7r3_frame_mask_tick(void) {}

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

/* ---- focus bracketing (V1.78) ------------------------------------------ */
WEAK int  a7r3_focus_bracket_install(void) { return -1; }
WEAK void a7r3_focus_bracket_remove(void) {}
WEAK void a7r3_focus_bracket_reset(void) {}
WEAK int  a7r3_focus_bracket_is_ready(void) { return 0; }
WEAK int  a7r3_focus_bracket_is_running(void) { return 0; }
WEAK void a7r3_focus_bracket_start_or_stop(void) {}
WEAK int  a7r3_focus_bracket_get_shots_idx(void) { return 2; }
WEAK void a7r3_focus_bracket_set_shots_idx(int idx) { (void)idx; }
WEAK int  a7r3_focus_bracket_get_step_idx(void) { return 1; }
WEAK void a7r3_focus_bracket_set_step_idx(int idx) { (void)idx; }
WEAK int  a7r3_focus_bracket_get_dir(void) { return 0; }
WEAK void a7r3_focus_bracket_set_dir(int dir) { (void)dir; }
WEAK int  a7r3_focus_bracket_get_auto_return(void) { return 1; }
WEAK void a7r3_focus_bracket_set_auto_return(int on) { (void)on; }
WEAK int  a7r3_focus_bracket_get_group_photos(void) { return 1; }
WEAK void a7r3_focus_bracket_set_group_photos(int on) { (void)on; }
