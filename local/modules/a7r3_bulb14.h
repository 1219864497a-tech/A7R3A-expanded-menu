#ifndef A7R3_BULB14_H
#define A7R3_BULB14_H

/* 14-bit BULB RAW enable/disable (kernel side: 96-byte av-cam patch).
 *
 * The kernel module verifies the running image against the two known states
 * first: if neither matches, every command fails closed and the menu item is
 * greyed out.  Nothing is written until the user turns it on. */
int  a7r3_bulb14_install(void);
void a7r3_bulb14_remove(void);
int  a7r3_bulb14_is_ready(void);
int  a7r3_bulb14_get_enabled(void);
void a7r3_bulb14_set_enabled(int on);
void a7r3_bulb14_reset(void);

#endif /* A7R3_BULB14_H */
