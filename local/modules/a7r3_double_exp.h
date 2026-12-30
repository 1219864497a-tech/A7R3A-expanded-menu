#ifndef A7R3_DOUBLE_EXP_H
#define A7R3_DOUBLE_EXP_H

#include <stdint.h>

/* Ported from V2.10 tag 48ea637 (upstream Kevin v3.3 8edba59).
 * Experimental on A7R3A: menu default is OFF; a7r3_dexp_is_ready() reports
 * whether install succeeded, and a failed install disables only this feature. */

/*
 * In-camera double exposure (JPEG-only composite; RAW/ARW untouched).
 *
 * Uses a pure-C integer-only streaming baseline JPEG codec (a7r3_sw_jpeg.c):
 *   - NO NEON, NO float/double, NO hardware JPEG IPC (zero reboot risk).
 *   - Allocates a single 84 MB DmmCh buffer (0x1bf, cached) only while Shot 1 is held.
 *   - Streaming 64 KB .bss SD read/write handles arbitrary JPEG sizes (36 MB+).
 *   - Strictly gated: can only be enabled when Drive Mode is Single Shooting AND
 *     JPEG output is enabled (JPEG or RAW+JPEG; blocked on pure RAW).
 */

#define A7R3_DEXP_BLEND_AVG      0
#define A7R3_DEXP_BLEND_ADD      1
#define A7R3_DEXP_BLEND_SCREEN   2
#define A7R3_DEXP_BLEND_LIGHTEN  3
#define A7R3_DEXP_BLEND_DARKEN   4
#define A7R3_DEXP_BLEND_COUNT    5

#define A7R3_DEXP_QUAL_85        0
#define A7R3_DEXP_QUAL_92        1
#define A7R3_DEXP_QUAL_96        2
#define A7R3_DEXP_QUAL_COUNT     3

#define A7R3_DEXP_GHOST_OFF      0
#define A7R3_DEXP_GHOST_25       1
#define A7R3_DEXP_GHOST_40       2
#define A7R3_DEXP_GHOST_55       3
#define A7R3_DEXP_GHOST_COUNT    4

/* Hold-to-hide ghost key options */
#define A7R3_DEXP_HKEY_OFF       0
#define A7R3_DEXP_HKEY_C1        1
#define A7R3_DEXP_HKEY_C2        2
#define A7R3_DEXP_HKEY_C3        3
#define A7R3_DEXP_HKEY_C4        4 /* C4 / Trash button (default) */
#define A7R3_DEXP_HKEY_AEL       5
#define A7R3_DEXP_HKEY_COUNT     6

#define A7R3_DEXP_ST_OFF         0
#define A7R3_DEXP_ST_WAIT_SHOT1  1
#define A7R3_DEXP_ST_WAIT_SHOT2  2
#define A7R3_DEXP_ST_BUSY        3

/* Gate failure reasons returned by a7r3_dexp_can_enable() */
#define A7R3_DEXP_GATE_OK        0
#define A7R3_DEXP_GATE_NOT_READY 1
#define A7R3_DEXP_GATE_DRIVE     2 /* Not Single Shooting */
#define A7R3_DEXP_GATE_NO_JPEG   3 /* Pure RAW (JPEG disabled) */

int  a7r3_dexp_install(void);
void a7r3_dexp_remove(void);
int  a7r3_dexp_is_ready(void);

int  a7r3_dexp_can_enable(int *out_reason);
int  a7r3_dexp_get_enabled(void);
void a7r3_dexp_set_enabled(int on);

int  a7r3_dexp_get_state(void);
void a7r3_dexp_cancel_shot1(void);

int  a7r3_dexp_get_blend_mode(void);
void a7r3_dexp_set_blend_mode(int mode);

int  a7r3_dexp_get_quality_idx(void);
void a7r3_dexp_set_quality_idx(int idx);

int  a7r3_dexp_get_ghost_idx(void);
void a7r3_dexp_set_ghost_idx(int idx);

int  a7r3_dexp_get_hide_key(void);
void a7r3_dexp_set_hide_key(int mode);

/* Built-in mini file browser for saved composite JPEGs (accessible from menu or panel tap). */
void a7r3_dexp_request_open_browser(void);
int  a7r3_dexp_browser_is_open(void);

/* True while Shot 1 ghost preview should own the shared fb overlay slot. */
int  a7r3_dexp_ghost_active(void);

/* Called from a7r3_focus_bracket.c's existing MPR GOT hooks. */
void a7r3_dexp_on_write_still(void *mpr_if);
void a7r3_dexp_note_mpr(void *mpr_if, unsigned long media_id);
void a7r3_dexp_note_prereg(void *mpr_if, unsigned long media_id,
                           uint32_t ltm_w0, uint32_t ltm_w1, uint32_t ltm_w2,
                           uint32_t dcf_obj_info, uint32_t dir_no, uint32_t file_no);

/* Periodic worker-thread tick (non-blocking state updates & ghost refresh). */
void a7r3_dexp_tick(void);

/* Read-only diagnostics for verifying live DriveMode & ImageQuality enum values. */
void a7r3_dexp_get_diag(int *out_drv_mode, int *out_img_qual);

#endif /* A7R3_DOUBLE_EXP_H */
