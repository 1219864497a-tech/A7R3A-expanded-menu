#ifndef A7R3_V33_COMPAT_H
#define A7R3_V33_COMPAT_H

/* Narrow adapters for optional V2.10 UI modules that are not ported yet.
 * The live scope still hides for the native menu, Fn, WB, LUT and calibration
 * views directly through their existing local APIs. */
int a7r3_radial_menu_is_open(void);
int a7r3_dexp_browser_is_open(void);
int a7r3_disp_has_left_bar(void);

#endif
