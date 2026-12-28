#ifndef A7R3_EV_DIAL_H
#define A7R3_EV_DIAL_H

#define A7R3_EV_HOLD_OFF   0
#define A7R3_EV_HOLD_FN    1
#define A7R3_EV_HOLD_MENU  2
#define A7R3_EV_HOLD_C1    3
#define A7R3_EV_HOLD_C2    4
#define A7R3_EV_HOLD_C3    5
#define A7R3_EV_HOLD_C4    6
#define A7R3_EV_HOLD_AEL   7
#define A7R3_EV_HOLD_REC   8
#define A7R3_EV_HOLD_COUNT 9

int  a7r3_ev_dial_install(void);
void a7r3_ev_dial_remove(void);
int  a7r3_ev_dial_is_ready(void);

int  a7r3_ev_dial_get_hold_key(void);
void a7r3_ev_dial_set_hold_key(int mode);
/* Set hold key with safe side effects: clear conflicting LUT shortcut and
 * auto-enable physical EV dial shield when a trigger key is chosen. */
void a7r3_ev_dial_apply_hold_key(int mode);
void a7r3_ev_dial_reset(void);
void a7r3_ev_dial_tick(void);
void a7r3_ev_dial_retry_symbols(void);

#endif /* A7R3_EV_DIAL_H */
