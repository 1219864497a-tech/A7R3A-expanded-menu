#ifndef A7R3_LV_WAVE_H
#define A7R3_LV_WAVE_H

#define A7R3_LV_WAVE_OFF        0
#define A7R3_LV_WAVE_LUMA       1
#define A7R3_LV_WAVE_PARADE     2
#define A7R3_LV_WAVE_VEC        3
#define A7R3_LV_WAVE_FALSE      4
#define A7R3_LV_WAVE_MODE_COUNT 5

int  a7r3_lv_wave_install(void);
int  a7r3_lv_wave_is_ready(void);
void a7r3_lv_wave_remove(void);

void a7r3_lv_wave_set_mode(int mode);
int  a7r3_lv_wave_get_mode(void);

void a7r3_lv_wave_tick(void);
int  a7r3_lv_wave_handle_touch(unsigned phase, int x, int y, unsigned ms);
void a7r3_lv_wave_clear_grab(void);

#endif /* A7R3_LV_WAVE_H */
