#ifndef A7R3_LUT_VIEW_H
#define A7R3_LUT_VIEW_H

#define A7R3_LUTVIEW_SHORTCUT_OFF   0
#define A7R3_LUTVIEW_SHORTCUT_FN    1
#define A7R3_LUTVIEW_SHORTCUT_MENU  2
#define A7R3_LUTVIEW_SHORTCUT_C1    3
#define A7R3_LUTVIEW_SHORTCUT_C2    4
#define A7R3_LUTVIEW_SHORTCUT_C3    5
#define A7R3_LUTVIEW_SHORTCUT_C4    6
#define A7R3_LUTVIEW_SHORTCUT_COUNT 7

#define A7R3_LUTVIEW_SIDE_LEFT      0
#define A7R3_LUTVIEW_SIDE_RIGHT     1
#define A7R3_LUTVIEW_SIDE_COUNT     2

int  a7r3_lut_view_install(void);
void a7r3_lut_view_remove(void);
int  a7r3_lut_view_is_ready(void);
int  a7r3_lut_view_is_open(void);

void a7r3_lut_view_request_open_from_menu(void);
int  a7r3_lut_view_get_shortcut(void);
void a7r3_lut_view_set_shortcut(int mode);
int  a7r3_lut_view_get_side(void);
void a7r3_lut_view_set_side(int side);
int  a7r3_lut_view_get_s1_exit(void);
void a7r3_lut_view_set_s1_exit(int enable);
void a7r3_lut_view_reset(void);
void a7r3_lut_view_tick(void);

#endif /* A7R3_LUT_VIEW_H */
