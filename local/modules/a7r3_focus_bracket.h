#ifndef A7R3_FOCUS_BRACKET_H
#define A7R3_FOCUS_BRACKET_H

#define A7R3_FB_SHOTS_COUNT 9
#define A7R3_FB_STEP_COUNT  10

#define A7R3_FB_DIR_NEAR_FAR 0  /* near -> far */
#define A7R3_FB_DIR_FAR_NEAR 1  /* far -> near */
#define A7R3_FB_DIR_AROUND   2  /* around the current focus point */
/* A7R3A FL4 ABI3 has no V2 LEXP kernel S2 block.  V2's around-focus mode needs
 * that block to stop the physical full-press from taking a centre photo, so it
 * is intentionally NOT exposed on A7R3A: only near->far and far->near count. */
#define A7R3_FB_DIR_COUNT    2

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

/* Actual table value (5..21) of the selected shot count. */
int  a7r3_focus_bracket_get_shots_count(void);
/* Shot count value (5..21) at an option index. */
int  a7r3_focus_bracket_get_shots_count_at(int idx);
/* Persistent compact shot counter during/after capture (fb.hud). */
int  a7r3_focus_bracket_get_hud_sticky(void);
void a7r3_focus_bracket_set_hud_sticky(int on);
/* Current sequence progress for the compact count window. */
int  a7r3_focus_bracket_get_done_count(void);
int  a7r3_focus_bracket_get_total_count(void);

#endif /* A7R3_FOCUS_BRACKET_H */
