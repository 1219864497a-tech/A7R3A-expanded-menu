#ifndef A7R3_PERF_FIX_H
#define A7R3_PERF_FIX_H

int  a7r3_perf_fix_install(void);
void a7r3_perf_fix_remove(void);
int  a7r3_perf_fix_is_ready(void);
int  a7r3_perf_fix_get_enabled(void);
void a7r3_perf_fix_set_enabled(int on);
void a7r3_perf_fix_reset(void);

#endif /* A7R3_PERF_FIX_H */
