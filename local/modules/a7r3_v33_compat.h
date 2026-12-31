#ifndef A7R3_V33_COMPAT_H
#define A7R3_V33_COMPAT_H

/* Narrow adapters for optional V2.10 UI modules.  The radial menu is now a
 * real module (a7r3_radial_menu.c), so it is no longer stubbed here. */
int a7r3_dexp_browser_is_open(void);
int a7r3_disp_has_left_bar(void);

#endif
