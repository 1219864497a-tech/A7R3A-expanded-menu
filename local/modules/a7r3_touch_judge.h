#ifndef A7R3_TOUCH_JUDGE_H
#define A7R3_TOUCH_JUDGE_H

/* Pure tap-vs-swipe classifier shared by the menu-touch worker.
 *
 * A tap starts at (x0,y0) on the first press and is delivered at (x,y) on
 * release.  A finger that travels more than this many pixels on either axis
 * is a swipe, not a click: horizontal moves belong to the gesture module,
 * vertical moves to the popup pager / Fn vertical swipe.  Without this test a
 * horizontal swipe on the settings menu still synthesised a click and could
 * open the row under the finger. */
#define A7R3_TAP_MAX_TRAVEL_PX 10

static inline int a7r3_tap_travel_ok(int x0, int y0, int x, int y)
{
    int dx = x - x0;
    int dy = y - y0;

    if (dx < 0)
        dx = -dx;
    if (dy < 0)
        dy = -dy;
    return dx <= A7R3_TAP_MAX_TRAVEL_PX &&
           dy <= A7R3_TAP_MAX_TRAVEL_PX;
}

/* Vertical popup pager: one decisive vertical swipe, not a diagonal jitter.
 * `dir` is +1 when the finger moved up (next page), -1 when it moved down. */
static inline int a7r3_tap_is_vertical_popup_swipe(int sx, int sy, int *dir)
{
    int ax = sx < 0 ? -sx : sx;
    int ay = sy < 0 ? -sy : sy;

    if (ay < 40 || ay <= (ax * 2))
        return 0;
    if (dir)
        *dir = (sy < 0) ? 1 : -1;
    return 1;
}

#endif /* A7R3_TOUCH_JUDGE_H */
