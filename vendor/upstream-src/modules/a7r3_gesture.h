#ifndef A7R3_GESTURE_H
#define A7R3_GESTURE_H

/* Touch gesture recognition: horizontal swipe for photo/page navigation and
 * two-finger pinch-to-zoom in still playback.
 * Runs on worker thread, consumes raw multi-finger stream from a7r3_input. */
void a7r3_gesture_install(void);
void a7r3_gesture_remove(void);
void a7r3_gesture_set_enabled(int enable);
int  a7r3_gesture_get_enabled(void);
void a7r3_gesture_tick(void);

#endif /* A7R3_GESTURE_H */