#ifndef A7R3_FEATURES_H
#define A7R3_FEATURES_H

/*
 * Compile-time feature switches for customizable pure-RAM builds.
 * Single source of truth: tools/features_manifest.json.
 * Default value for every feature is 1 (full build, 100% backwards-compatible).
 * Pass -DA7R3_FEAT_<NAME>=0 via tools/build_addon.py --features/--profile
 * to exclude a module's .c file and link lightweight no-op stubs instead.
 */

#ifndef A7R3_FEAT_PB_FOCUS
#define A7R3_FEAT_PB_FOCUS 1
#endif
#ifndef A7R3_FEAT_MENU_TOUCH
#define A7R3_FEAT_MENU_TOUCH 1
#endif
#ifndef A7R3_FEAT_DISP_STATE
#define A7R3_FEAT_DISP_STATE 1
#endif
#ifndef A7R3_FEAT_DUAL_HUD
#define A7R3_FEAT_DUAL_HUD 1
#endif
#ifndef A7R3_FEAT_PB_WAVE
#define A7R3_FEAT_PB_WAVE 1
#endif
#ifndef A7R3_FEAT_LV_WAVE
#define A7R3_FEAT_LV_WAVE 1
#endif
#ifndef A7R3_FEAT_AUDIO_POS
#define A7R3_FEAT_AUDIO_POS 1
#endif
#ifndef A7R3_FEAT_FRAME_MASK
#define A7R3_FEAT_FRAME_MASK 1
#endif
#ifndef A7R3_FEAT_GESTURE
#define A7R3_FEAT_GESTURE 1
#endif
#ifndef A7R3_FEAT_RADIAL_MENU
#define A7R3_FEAT_RADIAL_MENU 1
#endif
#ifndef A7R3_FEAT_DOUBLE_EXP
#define A7R3_FEAT_DOUBLE_EXP 1
#endif
#ifndef A7R3_FEAT_FOCUS_BRACKET
#define A7R3_FEAT_FOCUS_BRACKET 1
#endif
#ifndef A7R3_FEAT_BULB14
#define A7R3_FEAT_BULB14 1
#endif
#ifndef A7R3_FEAT_ASPECT43
#define A7R3_FEAT_ASPECT43 1
#endif
#ifndef A7R3_FEAT_LONG_EXP
#define A7R3_FEAT_LONG_EXP 1
#endif
#ifndef A7R3_FEAT_EV_DIAL
#define A7R3_FEAT_EV_DIAL 1
#endif
#ifndef A7R3_FEAT_STAPLE_TRACK
#define A7R3_FEAT_STAPLE_TRACK 1
#endif
#ifndef A7R3_FEAT_REAR_LCD60
#define A7R3_FEAT_REAR_LCD60 1
#endif
#ifndef A7R3_FEAT_LUT
#define A7R3_FEAT_LUT 1
#endif
#ifndef A7R3_FEAT_DISPLAY_CAL
#define A7R3_FEAT_DISPLAY_CAL 1
#endif
#ifndef A7R3_FEAT_VIDEO_MOD
#define A7R3_FEAT_VIDEO_MOD 1
#endif
#ifndef A7R3_FEAT_WIFI5G
#define A7R3_FEAT_WIFI5G 1
#endif
#ifndef A7R3_FEAT_PERF_FIX
#define A7R3_FEAT_PERF_FIX 1
#endif
#ifndef A7R3_FEAT_AI_BRIDGE
#define A7R3_FEAT_AI_BRIDGE 1
#endif

#endif /* A7R3_FEATURES_H */
