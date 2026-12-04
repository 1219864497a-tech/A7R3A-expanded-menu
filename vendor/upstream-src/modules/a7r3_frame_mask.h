#ifndef A7R3_FRAME_MASK_H
#define A7R3_FRAME_MASK_H

/* Framing mask overlay for live view: native GPU bars previewing a target
 * aspect ratio. */
#define A7R3_FRAME_MASK_OFF    0
#define A7R3_FRAME_MASK_4_3    1
#define A7R3_FRAME_MASK_1_1    2
#define A7R3_FRAME_MASK_235_1  3

/* Display styles for the framing mask. */
#define A7R3_FRAME_MASK_STYLE_SEMI  0
#define A7R3_FRAME_MASK_STYLE_SOLID 1
#define A7R3_FRAME_MASK_STYLE_LINE  2

int  a7r3_frame_mask_install(void);
void a7r3_frame_mask_remove(void);
void a7r3_frame_mask_set_ratio(int ratio);
int  a7r3_frame_mask_get_ratio(void);
void a7r3_frame_mask_set_style(int style);
int  a7r3_frame_mask_get_style(void);
void a7r3_frame_mask_tick(void);

#endif /* A7R3_FRAME_MASK_H */
