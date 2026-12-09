/* Compatibility stub: display calibration (a7r3_display_cal) is not part of the
 * A7R3A port yet, so the panel is never considered open.  Keeping this in its
 * own translation unit makes it obvious what to delete when the real module
 * lands. */
int a7r3_display_cal_is_view_open(void)
{
    return 0;
}
