#ifndef A7R3_DISPLAY_CAL_H
#define A7R3_DISPLAY_CAL_H

/* A7R3A rear-LCD/EVF-only display response calibration.
 * Source of the A7R3A constants and math: A7R3A-customized (GPL-3.0).
 * It is opt-in behind /tmp_bt/addon_dcal; see docs/PORT-V1.82-CANDIDATE.md.
 *
 * P1-1 (V1.83 offline candidate): the original five axes (temp / tint / sat /
 * contrast / gamma) and six presets are kept with their old numeric indices,
 * ranges and CONFIG.CFG keys.  Four new axes follow them: hue, R gain, G gain,
 * B gain.  All nine share the legacy -30..+30, 61-step slider domain.  The
 * live sidebar settings (shortcut / side / S1 exit) mirror the LUT sidebar. */

#define A7R3_DCAL_PRESET_CUSTOM    0
#define A7R3_DCAL_PRESET_D65       1
#define A7R3_DCAL_PRESET_APPLE_P3  2
#define A7R3_DCAL_PRESET_COOL      3
#define A7R3_DCAL_PRESET_OUTDOOR   4
#define A7R3_DCAL_PRESET_LOW_SAT   5
#define A7R3_DCAL_PRESET_COUNT     6

/* Do not renumber the first five: old CONFIG.CFG / presets rely on them. */
#define A7R3_DCAL_PARAM_TEMP       0
#define A7R3_DCAL_PARAM_TINT       1
#define A7R3_DCAL_PARAM_SAT        2
#define A7R3_DCAL_PARAM_CONTRAST   3
#define A7R3_DCAL_PARAM_GAMMA      4
#define A7R3_DCAL_PARAM_HUE        5
#define A7R3_DCAL_PARAM_RGAIN      6
#define A7R3_DCAL_PARAM_GGAIN      7
#define A7R3_DCAL_PARAM_BGAIN      8
#define A7R3_DCAL_PARAM_COUNT      9

/* Same legacy slider domain for every axis: -30..+30 (61 UI steps).
 * Hue maps that domain onto +/-10 degrees (R3 donor's +/-10 "hue" feel).
 * R/G/B gain: 1.0 + value * 0.02 (0.4 .. 1.6).  0 is always neutral. */
#define A7R3_DCAL_SLIDER_MIN     (-30)
#define A7R3_DCAL_SLIDER_MAX      30
#define A7R3_DCAL_SLIDER_STEPS   61
#define A7R3_DCAL_HUE_MAX_DEG    10

/* Live sidebar settings (same numbering as the LUT sidebar / EV hold key). */
#define A7R3_DCAL_SIDE_LEFT       0
#define A7R3_DCAL_SIDE_RIGHT      1
#define A7R3_DCAL_SIDE_COUNT      2

#define A7R3_DCAL_SHORTCUT_OFF    0
#define A7R3_DCAL_SHORTCUT_FN     1
#define A7R3_DCAL_SHORTCUT_MENU   2
#define A7R3_DCAL_SHORTCUT_C1     3
#define A7R3_DCAL_SHORTCUT_C2     4
#define A7R3_DCAL_SHORTCUT_C3     5
#define A7R3_DCAL_SHORTCUT_C4     6
#define A7R3_DCAL_SHORTCUT_COUNT  7

int  a7r3_display_cal_install(void);
void a7r3_display_cal_remove(void);
int  a7r3_display_cal_is_ready(void);
int  a7r3_display_cal_get_enabled(void);
void a7r3_display_cal_set_enabled(int enable);
int  a7r3_display_cal_get_preset(void);
void a7r3_display_cal_set_preset(int preset);
int  a7r3_display_cal_get_param(int param);
void a7r3_display_cal_set_param(int param, int val);
void a7r3_display_cal_reset(void);
void a7r3_display_cal_tick(void);
int  a7r3_display_cal_is_view_open(void);

int  a7r3_display_cal_get_shortcut(void);
void a7r3_display_cal_set_shortcut(int mode);
int  a7r3_display_cal_get_side(void);
void a7r3_display_cal_set_side(int side);
int  a7r3_display_cal_get_s1_exit(void);
void a7r3_display_cal_set_s1_exit(int enable);
void a7r3_display_cal_request_open_from_menu(void);
void a7r3_display_cal_view_force_close(int save_cfg);

#endif /* A7R3_DISPLAY_CAL_H */
