#ifndef A7R3_FOCUS_BRACKET_H
#define A7R3_FOCUS_BRACKET_H

#define A7R3_FB_SHOTS_COUNT 8
#define A7R3_FB_STEP_COUNT  10
#define A7R3_FB_DIR_COUNT   2

int  a7r3_focus_bracket_install(void);
void a7r3_focus_bracket_remove(void);
void a7r3_focus_bracket_reset(void);

int  a7r3_focus_bracket_is_ready(void);
int  a7r3_focus_bracket_is_running(void);
void a7r3_focus_bracket_start_or_stop(void);

int  a7r3_focus_bracket_get_shots_idx(void);
void a7r3_focus_bracket_set_shots_idx(int idx);
int  a7r3_focus_bracket_get_step_idx(void);
void a7r3_focus_bracket_set_step_idx(int idx);
int  a7r3_focus_bracket_get_dir(void);
void a7r3_focus_bracket_set_dir(int dir);
int  a7r3_focus_bracket_get_auto_return(void);
void a7r3_focus_bracket_set_auto_return(int on);
int  a7r3_focus_bracket_get_group_photos(void);
void a7r3_focus_bracket_set_group_photos(int on);

#endif /* A7R3_FOCUS_BRACKET_H */
