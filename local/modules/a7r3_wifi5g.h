#ifndef A7R3_WIFI5G_H
#define A7R3_WIFI5G_H

#define A7R3_WIFI5G_MODE_OFF   0
#define A7R3_WIFI5G_MODE_AUTO  1
#define A7R3_WIFI5G_MODE_CH36  2
#define A7R3_WIFI5G_MODE_CH44  3
#define A7R3_WIFI5G_MODE_CH149 4
#define A7R3_WIFI5G_MODE_CH161 5
#define A7R3_WIFI5G_MODE_COUNT 6

int      a7r3_wifi5g_install(void);
void     a7r3_wifi5g_remove(void);
int      a7r3_wifi5g_is_ready(void);
int      a7r3_wifi5g_get_mode(void);
void     a7r3_wifi5g_set_mode(int mode);
unsigned a7r3_wifi5g_get_channel(void);
int      a7r3_wifi5g_get_enabled(void);
void     a7r3_wifi5g_set_enabled(int on);
void     a7r3_wifi5g_reset(void);

#endif /* A7R3_WIFI5G_H */
