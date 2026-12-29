#ifndef A7R3_PB_FOCUS_H
#define A7R3_PB_FOCUS_H

/* Install / remove atomic hooks for Playback AF Focus Point Display.
 * Hooks libmpr FeaCore::SendCallback and libObj EnterStillPb/ExitStillPb GOTs. */
int  a7r3_pb_focus_install(void);
void a7r3_pb_focus_remove(void);

/* Reticle style mode: 0 = off, 1 = small plain frame, 2 = large brackets + dot. */
void a7r3_pb_focus_set_mode(int mode);
int  a7r3_pb_focus_get_mode(void);

/* Compatibility wrappers: enable maps to the large style. */
void a7r3_pb_focus_set_enabled(int enable);
int  a7r3_pb_focus_get_enabled(void);
/* Last decoded playback focus point, valid only in single-photo playback. */
int  a7r3_pb_focus_get_point(int *cx, int *cy);
int  a7r3_pb_focus_is_movie(void);

/* Worker-thread tick (safe for logging and OSD reticle updates). */
void a7r3_pb_focus_tick(int md3_open);

/* Forwarded from ViewBaseProduct::UserGetLayoutMode(dev == 2) hook. */
void a7r3_pb_focus_on_disp_mode(int mode);

/* Lock-free visibility check safe to call from GPU ioctl hook. */
int  a7r3_pb_focus_allow_stamp(void);

/* Context query for gesture module: 1 = single-photo playback, not enlarged. */
int  a7r3_pb_focus_in_playback(void);

/* Context query for gesture module: 1 = clean live view (no PB base, no
 * overlay hide, not enlarged / movie playback). Works with pb_focus disabled. */
int  a7r3_pb_focus_is_liveview(void);

/* Context query for gesture module: 1 = enlarged playback (ViewZoomPb) active. */
int  a7r3_pb_focus_in_enlarge(void);

/* Context query for gesture module: 1 = collapsed burst group cover (type == 2). */
int  a7r3_pb_focus_in_group_cover(void);

/* Context query for gesture module: 1 = inside an expanded burst group (type == 3). */
int  a7r3_pb_focus_in_group_inside(void);

/* V1.80: main-image geometry of the last PlayStillSingle callback; returns the
 * callback sequence number (increments once per new photo). */
unsigned a7r3_pb_focus_main_info(unsigned *w, unsigned *h, unsigned *rot,
                                 unsigned *orient);

#endif /* A7R3_PB_FOCUS_H */
