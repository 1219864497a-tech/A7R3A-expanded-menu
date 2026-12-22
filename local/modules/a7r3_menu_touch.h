#ifndef A7R3_MENU_TOUCH_H
#define A7R3_MENU_TOUCH_H

/* Pure-RAM in-process menu touch controller for A7R3 v3.10.
 * Zero .text patching and zero heap scanning: tracks active Sony UI views
 * via RW vtable hooks and injects native OSAL input queue events. */
int  a7r3_menu_touch_install(void);
void a7r3_menu_touch_remove(void);

void a7r3_menu_touch_set_enabled(int enable);
int  a7r3_menu_touch_get_enabled(void);

/* Invoked on Sony's UI thread from PAS_MenuListTab update hook to keep
 * the active category, subpage, and visible row count accurately synced. */
void a7r3_menu_touch_notify_mlt(void *mlt, int cur_cat, int cur_page, int cur_row_cnt);

/* Poll touch taps and drive menu navigation/confirm/cancel on worker thread. */
void a7r3_menu_touch_tick(void);

int  a7r3_menu_touch_take_stats(unsigned *out_taps, unsigned *out_actions);

/* Context query: 1 = native settings menu is currently open. */
int  a7r3_menu_touch_menu_open(void);

/* Fn belt (live-view 2x6 tile strip, viewUnified4 ViewFnMenu).  The tap itself
 * is executed from the action vtable hook; these are the cross-module queries. */
int  a7r3_menu_touch_fn_belt_open(void);   /* 1 = Fn belt has focus right now */
int  a7r3_menu_touch_fn_open(void);        /* 1 = any Fn view (strip or upper) */
int  a7r3_menu_touch_wb_open(void);        /* 1 = white-balance picker open */
int  a7r3_menu_touch_fn_dial_step(int dir);/* simulate rear dial on the belt (A5) */
int  a7r3_menu_touch_fn_hooked(void);      /* 1 = the four Fn slots are ours */
unsigned a7r3_menu_touch_fn_hits(void);    /* accepted Fn tile taps */
/* STAT diagnostic: view pointer / state / sub-state / valid, once per call. */
void a7r3_menu_touch_fn_report(void);

/* Non-blocking state machine to dismiss Sony's settings menu back to live view
 * (120ms debounce -> S1 -> REMOTE_S1 -> up to 3x MENU -> 200ms live-view settle).
 * Used by panels that are opened from inside the menu (LUT sidebar). */
struct a7r3_menu_exit_sm {
    volatile int state;
    unsigned ts_ms;
    int tries;
};

void a7r3_menu_exit_begin(struct a7r3_menu_exit_sm *sm);
void a7r3_menu_exit_cancel(struct a7r3_menu_exit_sm *sm);
/* Returns 1 once Sony's menu is closed and settled (ready to draw overlay). */
int  a7r3_menu_exit_step(struct a7r3_menu_exit_sm *sm, unsigned now_ms);

#endif /* A7R3_MENU_TOUCH_H */
