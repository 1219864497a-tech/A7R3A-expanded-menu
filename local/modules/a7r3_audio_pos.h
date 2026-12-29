#ifndef A7R3_AUDIO_POS_H
#define A7R3_AUDIO_POS_H

/* Multi-instance pure-RAM relocation of Sony's native ACT_AudioLevelMeter.
 *
 * When enabled (e.g. while the bottom-left live waveform overlay is active),
 * moves every live ACT_AudioLevelMeter instance out of the bottom-left corner
 * to (300, 68) — rendering CH1/CH2 cleanly in the upper-right framing zone
 * (x=304..538, y=92..135) without covering the waveform or native edge icons.
 * Original coordinates of all tracked instances are restored when disabled or
 * removed.
 */

int  a7r3_audio_pos_install(void);
void a7r3_audio_pos_remove(void);
void a7r3_audio_pos_set_moved(int moved);
int  a7r3_audio_pos_is_moved(void);

#endif /* A7R3_AUDIO_POS_H */
