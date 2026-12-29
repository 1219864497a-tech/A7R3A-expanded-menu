#ifndef A7R3_FB_HEADER_H
#define A7R3_FB_HEADER_H

#include <stdint.h>

#define A7R3_FB_W          640u
#define A7R3_FB_H          480u
#define A7R3_FB_PIXELS     (A7R3_FB_W * A7R3_FB_H)
#define A7R3_FB_BYTES      (A7R3_FB_PIXELS * 2u)

/* Sony ILCE-7RM3 (v3.10) real-hardware display framebuffers */
#define A7R3_PA_RENDER     0x202E0200UL /* 640x480 RGBA4444, 8x8 Morton tiled, bottom-up */
#define A7R3_PA_FLIP_A     0x23A80000UL /* 640x480 RGBA4444, linear row-major, top-down */
#define A7R3_PA_FLIP_B     0x23B16000UL /* 640x480 RGBA4444, linear row-major, top-down */

/* libObj.so writable .got slot for ioctl (GPU present wait/submit cmds 0xc0048211/2) */
#define A7R3_LIBOBJ_IOCTL_GOT     0x0121CBECUL  /* A7R3A CARRIED (old-port-local:core\a7r3_fb.h): was 0x0121CAD0 */
/* libObj.so writable .got.plt slot for C_DataflowInfra_StdData_OSD::SetEntry_OsdImageSizeInfo
 * (fires strictly 1:1 right before VDF scans out PA0 = flipA/flipB). */
#define A7R3_LIBOBJ_SET_ENTRY_GOT (a7r3_rt_got("libObj.so", "_ZN27C_DataflowInfra_StdData_OSD25SetEntry_OsdImageSizeInfoEP34C_DataflowInfra_Entry_OsdImageSize"))  /* A7R3A RT (got): was 0x0121A504 */

/* Convert logical top-down (x, y) into 8x8 Morton tiled bottom-up pixel index
 * used by A7R3's GPU render target (0x202E0200). */
static inline unsigned a7r3_morton_index(unsigned x, unsigned y)
{
    unsigned yy = (A7R3_FB_H - 1u) - y;
    unsigned rowbase = (yy >> 3) * (A7R3_FB_W >> 3); /* 80 tiles per tile-row */
    unsigned z = (x & 1u) | ((yy & 1u) << 1) | ((x & 2u) << 1) |
                 ((yy & 2u) << 2) | ((x & 4u) << 2) | ((yy & 4u) << 3);
    return (rowbase + (x >> 3)) * 64u + z;
}

/* Map /dev/mem with O_RDWR | O_SYNC (0x101002) for uncached hardware writes. */
int  a7r3_fb_open(void);
void a7r3_fb_close(void);

/* Convert a 640x480 linear RGBA4444 canvas into internal Morton + linear staging buffers. */
void a7r3_fb_pack_frame(const uint16_t *lin_rgba4444);

/* Write the packed full-screen frame to flipA, flipB, and render. */
void a7r3_fb_present_full(void);

/* Write only a sub-rectangle [x0..x0+w, y0..y0+h) directly onto flipA, flipB, and render.
 * Useful for drawing a corner entry button or floating popup over the native UI. */
void a7r3_fb_blit_rect(int x0, int y0, int w, int h,
                       const uint16_t *src_rgba4444, int src_stride);

/* Capture / restore the stock linear frame (flipA) for clean overlay open/close. */
int  a7r3_fb_grab_native(uint16_t *dst_lin);
void a7r3_fb_restore_native(const uint16_t *src_lin);

/* Pre-packed fast native save/restore (< 1 ms restore without re-packing). */
int  a7r3_fb_save_native(uint16_t *dst_lin_opt);
void a7r3_fb_restore_saved(void);

/* Repair any partial native GPU overwrites using 60-band coprime sampling + rotating exact sweep. */
unsigned a7r3_fb_repair_tick(void);

/* Atomic libObj.so ioctl .got hook: auto-repairs bands around GPU submit ioctls while active. */
int  a7r3_fb_install_ioctl_hook(void);
void a7r3_fb_remove_ioctl_hook(void);
void a7r3_fb_set_guard_active(int active);

/* Passive GPU surface PA sniffing (no writes) after a display switch. */
void a7r3_fb_arm_pa_probe(unsigned budget);
int  a7r3_fb_pop_probed_pa(unsigned long *out_pa);

/* Lightweight pixel-exact transparent AF reticle overlay for playback mode.
 * style 0 = corner brackets + center dot, style 1 = plain full frame, no dot. */
void a7r3_fb_pb_box_show(int cx, int cy, int half_w, int half_h, int style);
void a7r3_fb_pb_box_hide(void);

/* Called right after a native GPU submit: keep the reticle on top only while the
 * native UI has not painted over it. Suppression is armed synchronously from the
 * input hook when a non-navigation key is seen, so a popup opened by that key is
 * not polluted before the box is repainted. */
void a7r3_fb_pb_box_native_draw(void);
void a7r3_fb_pb_box_suppress(void);
int  a7r3_fb_pb_box_is_suppressed(void);
int  a7r3_fb_pb_box_is_active(void);

/* Transient status box in the middle of the screen (plugin feedback, ASCII text only: 5x7 font).
 * Safe to call from any thread. The box is painted after each GPU present for `ms` milliseconds;
 * the native pixels under it are restored when it expires. Needs the present ioctl hook installed. */
void a7r3_fb_toast_show(const char *text, unsigned ms);
void a7r3_fb_toast_hide(void);

/* Persistent opaque sidebar/panel overlay (max 176x424). Safe from any thread.
 * Painted after each GPU present while active; underlying pixels restored on hide(). */
void a7r3_fb_panel_set(int x0, int y0, int w, int h, const uint16_t *src_rgba4444);
void a7r3_fb_panel_hide(void);
void a7r3_fb_panel_drop(void);
int  a7r3_fb_panel_is_active(void);
void a7r3_fb_panel_pump(void);

/* Persistent bitmap overlay (e.g. waveform), max 640x320 (204800 px). `pix` is w*h RGBA4444 row-major
 * and is copied. Safe to call from any thread; painted after each GPU present (hook must be installed)
 * and repainted only when the native UI overwrote it. The native pixels under it are saved on the first
 * paint and written back on hide. Updates must keep the same rect; a different rect hides the old one first. */
#define A7R3_FB_OVL_MAX_W      640u
#define A7R3_FB_OVL_MAX_H      320u
#define A7R3_FB_OVL_MAX_PIXELS (A7R3_FB_OVL_MAX_W * A7R3_FB_OVL_MAX_H)
int  a7r3_fb_overlay_set(int x, int y, int w, int h, const uint16_t *pix);   /* 0 ok, -1 busy/bad arg */
int  a7r3_fb_overlay_set_scaled(int x, int y, int w, int h, int scale, const uint16_t *pix);
void a7r3_fb_overlay_hide(void);
/* Apply staged set/hide now (worker thread); needed when the UI is static and no present ioctl follows. */
void a7r3_fb_overlay_pump(void);
int  a7r3_fb_overlay_set_fast(int x, int y, int w, int h, int scale, const uint16_t *pix);
unsigned a7r3_fb_last_ioctl_ms(void);

/* Secondary 1:1 badge overlay slot (e.g. sharpness score badge at bottom-right). */
#define A7R3_FB_BADGE_MAX_W      160u
#define A7R3_FB_BADGE_MAX_H      32u
#define A7R3_FB_BADGE_MAX_PIXELS (A7R3_FB_BADGE_MAX_W * A7R3_FB_BADGE_MAX_H)
int  a7r3_fb_badge_set(int x, int y, int w, int h, const uint16_t *pix);
void a7r3_fb_badge_hide(void);

/* Dedicated 1:1 semi-transparent ghost preview slot (up to 640x480, zero extra copy).
 * Caller must keep `pix` buffer alive until a7r3_fb_ghost_hide() finishes.
 * Writes only into transparent (0) pixels using 32-bit pairs and 8-band partial repaints. */
int  a7r3_fb_ghost_set(int x, int y, int w, int h, const uint16_t *pix);
void a7r3_fb_ghost_hide(void);
void a7r3_fb_ghost_pump(void);
int  a7r3_fb_ghost_is_on(void);

#endif /* A7R3_FB_HEADER_H */
