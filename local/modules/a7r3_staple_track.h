#ifndef A7R3_STAPLE_TRACK_H
#define A7R3_STAPLE_TRACK_H

/* BT -> STAPLE 追踪 AF 的用户态开关。
 * 真正的补丁在 FL4 内核模块（FD_STAPLE）；这里只缓存状态并走 write() ABI。 */
int  a7r3_staple_track_install(void);
void a7r3_staple_track_remove(void);
void a7r3_staple_track_reset(void);

int  a7r3_staple_track_is_ready(void);
int  a7r3_staple_track_get_enabled(void);
void a7r3_staple_track_set_enabled(int on);
unsigned long a7r3_staple_track_get_hits(void);

#endif /* A7R3_STAPLE_TRACK_H */
