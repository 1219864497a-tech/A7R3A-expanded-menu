#ifndef A7R3_REAR_LCD60_H
#define A7R3_REAR_LCD60_H

int  a7r3_rear_lcd60_install(void);
void a7r3_rear_lcd60_remove(void);

int  a7r3_rear_lcd60_is_ready(void);
int  a7r3_rear_lcd60_get_enabled(void);
void a7r3_rear_lcd60_set_enabled(int on, int apply_live);
void a7r3_rear_lcd60_reset(void);

#endif /* A7R3_REAR_LCD60_H */
