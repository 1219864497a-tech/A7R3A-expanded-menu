#ifndef A7R3_FOCUS_BRACKET_VIEW_H
#define A7R3_FOCUS_BRACKET_VIEW_H

#define A7R3_FBVIEW_SHORTCUT_OFF   0
#define A7R3_FBVIEW_SHORTCUT_FN    1
#define A7R3_FBVIEW_SHORTCUT_MENU  2
#define A7R3_FBVIEW_SHORTCUT_C1    3
#define A7R3_FBVIEW_SHORTCUT_C2    4
#define A7R3_FBVIEW_SHORTCUT_C3    5
#define A7R3_FBVIEW_SHORTCUT_C4    6
#define A7R3_FBVIEW_SHORTCUT_COUNT 7

int  a7r3_focus_bracket_view_install(void);
void a7r3_focus_bracket_view_remove(void);
int  a7r3_focus_bracket_view_is_ready(void);
int  a7r3_focus_bracket_view_is_open(void);

void a7r3_focus_bracket_view_request_open_from_menu(void);
void a7r3_focus_bracket_view_force_close(int save_cfg);
int  a7r3_focus_bracket_view_get_shortcut(void);
void a7r3_focus_bracket_view_set_shortcut(int mode);
void a7r3_focus_bracket_view_reset(void);
void a7r3_focus_bracket_view_tick(void);

#endif /* A7R3_FOCUS_BRACKET_VIEW_H */
