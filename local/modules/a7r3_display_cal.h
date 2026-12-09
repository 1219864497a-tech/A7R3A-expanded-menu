#ifndef A7R3_DISPLAY_CAL_H
#define A7R3_DISPLAY_CAL_H

/* Display-calibration is not ported to A7R3A yet.  The LUT sidebar only needs
 * to know whether the (future) calibration panel owns the overlay, so this
 * compatibility header exposes exactly that query.  When the real module is
 * ported, replace this file together with a7r3_display_cal_compat.c. */
int a7r3_display_cal_is_view_open(void);

#endif /* A7R3_DISPLAY_CAL_H */
