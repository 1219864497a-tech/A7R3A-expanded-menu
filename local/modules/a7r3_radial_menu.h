#ifndef A7R3_RADIAL_MENU_H
#define A7R3_RADIAL_MENU_H

#define A7R3_RADIAL_SHORTCUT_OFF   0
#define A7R3_RADIAL_SHORTCUT_FN    1
#define A7R3_RADIAL_SHORTCUT_MENU  2
#define A7R3_RADIAL_SHORTCUT_C1    3
#define A7R3_RADIAL_SHORTCUT_C2    4
#define A7R3_RADIAL_SHORTCUT_C3    5
#define A7R3_RADIAL_SHORTCUT_C4    6
#define A7R3_RADIAL_SHORTCUT_CENTER_LONG 7
#define A7R3_RADIAL_SHORTCUT_COUNT 8

int  a7r3_radial_menu_install(void);
void a7r3_radial_menu_remove(void);
int  a7r3_radial_menu_is_ready(void);
int  a7r3_radial_menu_is_open(void);

int  a7r3_radial_menu_get_shortcut(void);
void a7r3_radial_menu_set_shortcut(int mode);
void a7r3_radial_menu_reset(void);
void a7r3_radial_menu_tick(void);

#endif /* A7R3_RADIAL_MENU_H */
