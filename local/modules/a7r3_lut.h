#ifndef A7R3_LUT_H
#define A7R3_LUT_H

#define A7R3_LUT_MAX_LOOKS 64
#define A7R3_LUT_MAX_TOTAL (1 + A7R3_LUT_MAX_LOOKS)
#define A7R3_LUT_MAX_PACKS 8

/* Menu slots = 64 (string ids 0x7f010100..0x7f010140, text hook range is
 * 0x7f010000..0x7f0101ff).  The kernel must accept the same count: see
 * A7R3_LUT_VISIBLE_LOOKS / A7R3_LUT_MAX_DYN_LOOKS in kmod/a7r3_fl4_abi.h. */

int  a7r3_lut_install(void);
void a7r3_lut_remove(void);
void a7r3_lut_reset(void);

int  a7r3_lut_is_ready(void);
int  a7r3_lut_count(void);
const char *a7r3_lut_get_name(int idx);

/* Kernel ABI version seen by the UI: 1 = 10-step strength (V1.40 kernel),
 * 2 = 20-step strength + per-look matrix flags (V1.50 kernel). */
#define A7R3_LUT_ABI_CURRENT 2
int  a7r3_lut_get_abi(void);
/* Highest strength index accepted by the loaded kernel (9 = 100%, 19 = 200%). */
int  a7r3_lut_strength_max(void);

/* SD pack selection: 0 = all packs merged, 1..N = that pack only.  The menu
 * shows these names; the look list is filtered by the current pack. */
int  a7r3_lut_pack_count(void);
const char *a7r3_lut_pack_name(int idx);
int  a7r3_lut_get_pack(void);
void a7r3_lut_set_pack(int idx);

int  a7r3_lut_get_selected(void);
void a7r3_lut_select(int idx);

int  a7r3_lut_get_strength(void);   /* 0..19 -> 10%..200% (0..9 when ABI 1) */
void a7r3_lut_set_strength(int idx);

int  a7r3_lut_get_contrast(void);   /* 0..12 -> -6..+6 */
void a7r3_lut_set_contrast(int idx);

int  a7r3_lut_get_sat(void);        /* 0..12 -> -6..+6 */
void a7r3_lut_set_sat(int idx);

int  a7r3_lut_get_highlights(void); /* 0..12 -> -6..+6 */
void a7r3_lut_set_highlights(int idx);

int  a7r3_lut_get_shadows(void);    /* 0..12 -> -6..+6 */
void a7r3_lut_set_shadows(int idx);

/* 1 when the selected/merged look is monochrome (saturation is forced to 0). */
int  a7r3_lut_is_mono(int idx);

int  a7r3_lut_get_fade(void);       /* 0..9 -> 0..9 */
void a7r3_lut_set_fade(int idx);

/* Synchronously scan SD /LUT & /ZVC (plus /tmp_bt/a7r3_looks.bin fallback).
 * Returns number of loaded looks (>= 0), or -1 if a7r3_fl4.ko is not loaded. */
int  a7r3_lut_rescan_sd_sync(void);

#endif /* A7R3_LUT_H */
