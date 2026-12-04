#ifndef A7R3_LUT_H
#define A7R3_LUT_H

#define A7R3_LUT_MAX_LOOKS 18
#define A7R3_LUT_MAX_TOTAL (1 + A7R3_LUT_MAX_LOOKS)

int  a7r3_lut_install(void);
void a7r3_lut_remove(void);
void a7r3_lut_reset(void);

int  a7r3_lut_is_ready(void);
int  a7r3_lut_count(void);
const char *a7r3_lut_get_name(int idx);

int  a7r3_lut_get_selected(void);
void a7r3_lut_select(int idx);

int  a7r3_lut_get_strength(void);   /* 0..9 -> 10%..100% */
void a7r3_lut_set_strength(int idx);

int  a7r3_lut_get_contrast(void);   /* 0..6 -> -6,-4,-2,0,+2,+4,+6 */
void a7r3_lut_set_contrast(int idx);

int  a7r3_lut_get_sat(void);        /* 0..6 -> -6,-4,-2,0,+2,+4,+6 */
void a7r3_lut_set_sat(int idx);

int  a7r3_lut_get_fade(void);       /* 0..9 -> 0..9 */
void a7r3_lut_set_fade(int idx);

/* Synchronously scan SD /LUT & /ZVC (plus /tmp_bt/a7r3_looks.bin fallback).
 * Returns number of loaded looks (>= 0), or -1 if a7r3_fl4.ko is not loaded. */
int  a7r3_lut_rescan_sd_sync(void);

#endif /* A7R3_LUT_H */
