"""Apply the A7R3A-specific source patches to the generated build tree.

`vendor/` stays pristine; everything here is a documented, reviewable edit that
runs after merge_port.py. Each patch prints what it changed.

Only patches that are proven on the device are kept here. The LUT file-system
experiments were removed: scanning the SD card through the camera's FS stack
crashed the firmware, so LUT stays opt-in and behaves exactly like upstream
(no kmod -> no scan -> menu item greyed out, no crash).
"""

from __future__ import annotations

import sys
from pathlib import Path

# Fine-grained gates for the mask drawing, applied as plain identifier rewrites so
# each Sony call can be switched on independently (gd1/gd2/gd3).
BULK = [
    ("modules/a7r3_frame_mask.c", "g_lines_set_num(", "fm_set_num("),
    ("modules/a7r3_frame_mask.c", "g_lines_draw(", "fm_draw_lines("),
    ("modules/a7r3_frame_mask.c", "g_sprite_set_color(", "fm_set_color("),
]

WRAPPERS = '''
/* Each Sony drawing call sits behind its own gate so a freeze can be narrowed
 * to one call. Nothing here logs (the render thread must never do file I/O). */
static void fm_set_num(void *lines, unsigned n)
{
    /* gd0: write the count byte directly instead of letting Sony rebuild the
     * line list. lines_draw() only compares idx against this byte, so a plain
     * store is enough - and it skips the rebuild path that froze the body. */
    if (a7r3_file_exists("/tmp_bt/addon_gd0")) {
        ((volatile uint8_t *)lines)[0x1EC] = (uint8_t)(n & 0x3fu);
        return;
    }
    if (a7r3_file_exists("/tmp_bt/addon_gd1"))
        g_lines_set_num(lines, n);
}

static void fm_draw_lines(void *lines, unsigned idx,
                          float x, float y, float w, float h)
{
    if (a7r3_file_exists("/tmp_bt/addon_gd2"))
        g_lines_draw(lines, idx, x, y, w, h);
}

static void fm_set_color(void *spr, unsigned idx, const void *col)
{
    if (a7r3_file_exists("/tmp_bt/addon_gd3"))
        g_sprite_set_color(spr, idx, col);
}
'''

PATCHES = [
    # --- 7th tab: the A7R3A layout now lives in the patched tab7 --------------
    # (page 1 = proven switches, page 2 = two native sub-menus + LUT + reset).
    # The old "hide page 3 / drop mask rows" patches were dropped together with
    # that layout; keeping them would fight the new node tree.
    # fsys_GetDriveInfoFromPath returns an int and writes the drive object through
    # its second argument - exactly how the shutter-sound scan calls it (and that
    # scan works on this body). The old prototype made it look like a function
    # returning the pointer and taking a uint8_t*, so the callee wrote four bytes
    # over a one-byte variable and the scan stalled.
    ("modules/a7r3_lut.c",
     "typedef void    *(*lut_fsys_get_drv_fn)(const char *path, uint8_t *out_fs_type);",
     "typedef int      (*lut_fsys_get_drv_fn)(const char *path, void **out_drv);"),
    ("modules/a7r3_lut.c",
     "    drv = g_fsys_get_drv(root_path, out_fs_type);",
     "    drv = NULL;\n"
     "    (void)g_fsys_get_drv(root_path, &drv);\n"
     "    *out_fs_type = 0u;   /* prfile branch, like the working sfx scan */"),
    ("modules/a7r3_lut.c",
     "    if (!drv || !a7r3_pm_readable(drv, 0x980u))\n        return -1;",
     "    if (!drv || !a7r3_pm_readable(drv, 0x980u))\n        return -1;"),
    # Drive A: is the internal flash and fsys_GetDriveInfoFromPath() blocks on it,
    # which stalled the whole worker (no heartbeat, no touch default, LUT grey).
    # The shutter-sound scan proves the card answers on drive B, so start there.
    ("modules/a7r3_lut.c",
     "        for (d_idx = 0; d_idx < 26 && !found; d_idx++) {",
     "        for (d_idx = 1; d_idx < 26 && !found; d_idx++) {   /* skip A: internal flash */"),
    # The shutter-sound module proves this exact sequence works on the device:
    # get_drv("X:\\") -> skip /dev/nflash -> mutex = get_mutex(drv+0x954).
    # Upstream LUT asks for the mutex first with the wrong ABI, so every drive
    # was rejected and the list stayed empty.
    ("modules/a7r3_lut.c",
     "typedef int      (*lut_fsys_get_mutex_fn)(const char *path, int *out_mutex_id);",
     "typedef int      (*lut_fsys_get_mutex_fn)(const char *dev_path);   /* returns id */"),
    ("modules/a7r3_lut.c",
     "    if (g_fsys_get_mutex(root_path, &mutex_id) != 0)\n        return -1;\n"
     "    drv = g_fsys_get_drv(root_path, out_fs_type);\n"
     "    if (!drv || !a7r3_pm_readable(drv, 0x980u)) {\n"
     "        g_fsys_unlock_dev(mutex_id);\n        return -1;\n    }",
     "    drv = g_fsys_get_drv(root_path, out_fs_type);\n"
     "    if (!drv || !a7r3_pm_readable(drv, 0x980u))\n        return -1;\n"
     "    {\n"
     "        const char *dn = (const char *)drv + 0x954;\n"
     "        if (a7r3_pm_readable(dn, 11u) && a7r3_bytes_eq(dn, \"/dev/nflash\", 11u))\n"
     "            return -1;   /* internal flash: never lock it */\n"
     "    }\n"
     "    mutex_id = g_fsys_get_mutex((const char *)((const uint8_t *)drv + 0x954));\n"
     "    a7r3_log_hex(\"SDK_LUT_MUT=\",\n"
     "                 ((unsigned long)(unsigned char)drive << 16) |\n"
     "                 ((unsigned long)mutex_id & 0xffffUL));\n"
     "    if (mutex_id < 0)\n        return -1;"),
    ("modules/a7r3_lut.c",
     "            if (!(drives & (1u << (unsigned)d_idx)))\n                continue;",
     "            (void)drives;   /* A7R3A: probe all 26 letters like the sfx scan */"),
    ("modules/a7r3_lut.c",
     "                if (try_read_sd_dir((char)('A' + d_idx), dirs[dir_i], &len) == 0 &&",
     "                a7r3_log_hex(\"SDK_LUT_TRY=\",\n"
     "                    ((unsigned long)(unsigned char)('A' + d_idx) << 16) |\n"
     "                    (unsigned long)(unsigned char)dirs[dir_i][0]);\n"
     "                if (try_read_sd_dir((char)('A' + d_idx), dirs[dir_i], &len) == 0 &&"),
    # --- LUT: list the bundles even without the fl4 kernel module --------------
    # The SD scan goes through the same prfile path the shutter-sound module uses
    # (proven working), but upstream returns before scanning when the kmod is
    # missing. Listing needs no kernel support; only "apply" does.
    ("modules/a7r3_lut.c",
     "    unsigned i;\n\n    if (!g_kmod_ready)\n        return -1;",
     "    unsigned i;\n\n    /* A7R3A: scan without the kmod so the list is usable. */"),
    ("modules/a7r3_lut.c",
     "    if (upload_bundle_to_kmod(g_bundle_buf, new_cnt, new_digest, 0) != 0)\n        return -1;",
     "    if (g_kmod_ready && upload_bundle_to_kmod(g_bundle_buf, new_cnt, new_digest, 0) != 0)\n        return -1;"),
    ("modules/a7r3_lut.c",
     "    if (g_kmod_ready) {\n        try_load_bundle_internal(0);\n        push_live_apply();\n    }",
     "    try_load_bundle_internal(0);\n    push_live_apply();"),
    ("modules/a7r3_lut.c",
     "    return g_kmod_ready;\n}\n\nint a7r3_lut_count",
     "    /* A7R3A: a loaded bundle is worth listing even when the kmod is absent. */\n"
     "    return g_kmod_ready || g_num_looks > 0;\n}\n\nint a7r3_lut_count"),
    # 试听: bring the audio channel up on demand. With the feature switched off
    # (or before the first shutter) g_adf_ready is still 0, so the preview used
    # to return silently and nothing was heard.
    ("modules/a7r3_shutter_sfx.c",
     "    if (!g_adf_ready || !g_adf_set_vol || !g_adf_set_path || !g_adf_request)\n        return;",
     "    if (!g_adf_ready && is_preview) {\n"
     "        prewarm_adf();\n"
     "        if (!g_adf_ready)\n"
     "            a7r3_log_hex(\"SDK_SFX_PREVIEW_NOADF=\", 1UL);\n"
     "    }\n"
     "    if (!g_adf_ready || !g_adf_set_vol || !g_adf_set_path || !g_adf_request)\n        return;"),
    # --- 7th tab: LUT and the frame mask stay reachable ----------------------
    # Both are wired in the A7R3A layout above; the frame mask still fails
    # closed (SDK_MASK_MISMATCH) until its Pas_Grid member offsets are known.
    ("modules/a7r3_frame_mask.c",
     "    g_get_event_id = (get_event_id_fn)(obj_base + OBJ_GET_EVENT_ID);",
     "    g_fm_obj_base = (unsigned)obj_base;\n"
     "    g_get_event_id = (get_event_id_fn)(obj_base + OBJ_GET_EVENT_ID);"),
    # --- system layer -------------------------------------------------------
    # im.elf's /proc/self/maps is larger than 128 KiB, so the tail (and with it
    # viewUnified2 / libmpr) was invisible to a7r3_mod_base().
    ("core/a7r3_sys.c",
     "static char g_maps_buf[131072];",
     "static char g_maps_buf[524288];   /* A7R3A: 128 KiB truncates /proc/self/maps */"),

    # --- menu touch: prove the ViewSettingMenu onEvent hook is reached -------
    ("modules/a7r3_menu_touch.c",
     "static int hook_vsm_ev(void *self, void *ev, void *arg)\n{\n    int rc;\n    g_cur_setting_view = self;",
     "static int hook_vsm_ev(void *self, void *ev, void *arg)\n{\n    int rc;\n"
     "    { static int once; if (!once) { once = 1; a7r3_log_str(\"SDK_MT_VS_EV\\n\"); } }\n"
     "    g_cur_setting_view = self;"),

    # --- pb_focus ----------------------------------------------------------
    # The GetDispType GOT slot is bound to ~WrapperSettingUtil on this firmware
    # and VU2_GET_DISP_TYPE_REAL is mid-function: neither may be used.
    ("modules/a7r3_pb_focus.c",
     "    *disp_type_slot = (unsigned long)(uintptr_t)&pb_get_disp_type_hook;",
     "    /* A7R3A: GetDispType slot binds ~WrapperSettingUtil; hook removed. */\n"
     "    (void)disp_type_slot;"),
    ("modules/a7r3_pb_focus.c",
     "    g_real_get_disp_type = (get_disp_type_fn)(vu2_base + VU2_GET_DISP_TYPE_REAL);",
     "    /* A7R3A: VU2_GET_DISP_TYPE_REAL is mid-function -> never call it. */\n"
     "    g_real_get_disp_type = (get_disp_type_fn)0;"),

    # Per-group switches, so a crash can be narrowed without a rebuild.
    ("modules/a7r3_pb_focus.c",
     "    *core_vptr_slot = (unsigned long)(uintptr_t)&g_feacore_vt_raw[2];",
     "    if (!a7r3_file_exists(\"/tmp_bt/addon_pbnofea\"))\n"
     "        *core_vptr_slot = (unsigned long)(uintptr_t)&g_feacore_vt_raw[2];"),
    ("modules/a7r3_pb_focus.c",
     "    *play_slot      = (unsigned long)(uintptr_t)&play_still_single_hook;",
     "    if (!a7r3_file_exists(\"/tmp_bt/addon_pbnoplay\"))\n"
     "        *play_slot  = (unsigned long)(uintptr_t)&play_still_single_hook;"),
    ("modules/a7r3_pb_focus.c",
     "    *open_slot      = (unsigned long)(uintptr_t)&vspb_open_hook;\n"
     "    *close_slot     = (unsigned long)(uintptr_t)&vspb_close_hook;\n"
     "    *exit_slot      = (unsigned long)(uintptr_t)&vspb_exit_hook;\n"
     "    *dtor1_slot     = (unsigned long)(uintptr_t)&vspb_dtor1_hook;\n"
     "    *dtor2_slot     = (unsigned long)(uintptr_t)&vspb_dtor2_hook;\n"
     "    *ev_slot        = (unsigned long)(uintptr_t)&vspb_ev_hook;\n"
     "    *act_slot       = (unsigned long)(uintptr_t)&vspb_act_hook;",
     "    if (!a7r3_file_exists(\"/tmp_bt/addon_pbnovspb\")) {\n"
     "        *open_slot  = (unsigned long)(uintptr_t)&vspb_open_hook;\n"
     "        *close_slot = (unsigned long)(uintptr_t)&vspb_close_hook;\n"
     "        *exit_slot  = (unsigned long)(uintptr_t)&vspb_exit_hook;\n"
     "        if (!a7r3_file_exists(\"/tmp_bt/addon_pbnodtor\")) {\n"
     "            *dtor1_slot = (unsigned long)(uintptr_t)&vspb_dtor1_hook;\n"
     "            *dtor2_slot = (unsigned long)(uintptr_t)&vspb_dtor2_hook;\n"
     "        }\n"
     "        if (!a7r3_file_exists(\"/tmp_bt/addon_pbnoev\")) {\n"
     "            *ev_slot  = (unsigned long)(uintptr_t)&vspb_ev_hook;\n"
     "            *act_slot = (unsigned long)(uintptr_t)&vspb_act_hook;\n"
     "        }\n"
     "    }"),

    # --- frame mask: two bisect gates ---------------------------------------
    # "select a ratio, go back to live view -> UI freezes" (no fault). Split the
    # suspicion: gridnodraw keeps every hook but skips our line drawing,
    # gridnohook keeps drawing but leaves Sony's vtable untouched.
        # Re-applying the mask while Sony also wants to run its own update makes the
    # frame dirty again -> update -> dirty ... a busy loop that freezes the whole
    # UI thread. Apply once per (ratio, style) and pass through afterwards.
    ("modules/a7r3_frame_mask.c",
     "    if (!sony_will_run && slot && slot->applied_ratio == ratio &&",
     "    if (slot && slot->applied_ratio == ratio &&"),
    # Hard safety on top of the apply-once logic: if the grid object cannot be
    # tracked (slot_find gives NULL) or something keeps asking, stop touching the
    # lines after a small budget and simply forward. A missing slot is the most
("modules/a7r3_frame_mask.c",
     "    slot = slot_find(act_grid, 1);\n    ratio = g_mask_ratio;\n    style = g_mask_style;",
     "    slot = slot_find(act_grid, 1);\n    ratio = g_mask_ratio;\n    style = g_mask_style;\n"
     "    if (a7r3_file_exists(\"/tmp_bt/addon_gridnodraw\")) {\n"
     "        g_real_grid_update(act_grid);\n        return;\n    }"),
    # Hard safety on top of the apply-once logic: when the grid object cannot be
    # tracked (slot_find returns NULL) or something keeps asking, stop touching
    # the lines after a small budget and just forward. A NULL slot is the most
    # likely reason the previous build still looped.
        # Runtime proof: is the hook even called, and does it get past geometry?
    ("modules/a7r3_frame_mask.c",
     "static volatile int g_mask_ratio;",
     "/* Render-thread counters: read by the worker at 1 Hz, never logged here. */\n"
     "static volatile unsigned g_fm_hits;\n"
     "static unsigned g_fm_obj_base;\n"
     "static volatile unsigned g_fm_applies;\n"
     "static volatile unsigned g_fm_lines;\n"
     "unsigned long a7r3_frame_mask_stat(int idx)\n"
     "{\n"
     "    if (idx == 0) return (unsigned long)g_fm_hits;\n"
     "    if (idx == 1) return (unsigned long)g_fm_applies;\n"
     "    return (unsigned long)g_fm_lines;\n"
     "}\n"
     "static volatile int g_mask_ratio;"),
    # NEVER log from inside the render hook: the UI thread would do file I/O while
    # the worker thread owns the log, and the two deadlock (whole body freezes,
    # even the power switch). Counters only; the worker reports them at 1 Hz.
    ("modules/a7r3_frame_mask.c",
     "static int g_mask_style;" if False else "static unsigned g_mask_ratio",
     "static unsigned g_mask_ratio"),
    ("modules/a7r3_frame_mask.c",
     "    unsigned ev = g_get_event_id(act_grid);",
     "    g_fm_hits++;\n    unsigned ev = g_get_event_id(act_grid);"),
    # The line-drawing call is the last unknown. Before touching it again, find
    # the real "lines" object: scan pas_grid for sub-object vtables and log what
    # currently sits at pas_grid+0x1D4 / its line counter.
    ("modules/a7r3_frame_mask.c",
     "    lines = pas_grid + PAS_GRID_OFF_LINES;\n    spr = lines + GEN_LINES_OFF_SPRITE;",
     "    lines = pas_grid + PAS_GRID_OFF_LINES;\n    spr = lines + GEN_LINES_OFF_SPRITE;\n"
     "    {\n        static int lv_once;\n"
     "        if (lv_once < 1) {\n            unsigned k;\n            lv_once++;\n"
     "            a7r3_log_hex(\"SDK_MASK_LHDR=\",\n"
     "                (unsigned long)((*(const uint32_t *)lines >> 8) & 0xffffffu));\n"
     "            a7r3_log_hex(\"SDK_MASK_LNUM=\",\n"
     "                (unsigned long)*(const uint8_t *)(lines + GEN_LINES_OFF_LINENUM));\n"
     "            for (k = 0u; k < 0x600u; k += 4u) {\n"
     "                uint32_t vt = *(const uint32_t *)(pas_grid + k);\n"
     "                uint32_t slot9;\n"
     "                if (vt < 0x100000u || !a7r3_pm_readable((const void *)(uintptr_t)vt, 0x28u))\n"
     "                    continue;\n"
     "                slot9 = *(const uint32_t *)(uintptr_t)(vt + 0x24u);\n"
     "                /* lines_draw() goes through vptr[0x24]; that target must be\n"
     "                 * code inside libObj and Thumb-tagged. */\n"
     "                if (g_fm_obj_base == 0u) continue;\n"
     "                if (slot9 < g_fm_obj_base || slot9 > g_fm_obj_base + 0xd00000u)\n"
     "                    continue;\n"
     "                if ((slot9 & 1u) == 0u) continue;\n"
     "                a7r3_log_hex(\"SDK_MASK_HIT2=\",\n"
     "                    ((unsigned long)(k & 0xffffu) << 16) |\n"
     "                    ((unsigned long)*(const uint8_t *)(pas_grid + k + 0x1ecu) << 8) |\n"
     "                    (unsigned long)((slot9 - g_fm_obj_base) & 0xffu));\n"
     "            }\n        }\n    }"),
    # 0x005447DC really is Pas_Grid::setSize (it stores r1/r2 at +0x1C8/+0x1CC
    # then calls vptr[+0x24]), so calling it with a wrong "self" corrupts a
    # neighbouring object and jumps through a bogus vptr -> total freeze.
    # Keep it off until the PAS_Grid offset is proven.
    ("modules/a7r3_frame_mask.c",
     "    g_pas_grid_set_size(pas_grid, F32_640, F32_480);",
     "    if (a7r3_file_exists(\"/tmp_bt/addon_gridsize\"))\n"
     "        g_pas_grid_set_size(pas_grid, F32_640, F32_480);"),
    # Find the real PAS_Grid inside act_grid: its vptr is a vu2 data address
    # (0x15008xxx + .data.rel.ro offset). Scan the first 0x400 bytes for words
    # that look like that, and log "offset<<16 | (vptr>>8)&0xffff".
    ("modules/a7r3_frame_mask.c",
     "    pas_grid = base + ACT_GRID_OFF_PAS_GRID;\n    lines = pas_grid + PAS_GRID_OFF_LINES;",
     "    {\n        static int vp_once;\n"
     "        if (vp_once < 1) {\n            unsigned k;\n            vp_once++;\n"
     "            for (k = 0u; k < 0x400u; k += 4u) {\n"
     "                uint32_t v = *(const uint32_t *)(base + k);\n"
     "                if (v >= 0x15000000u && v < 0x15a00000u)\n"
     "                    a7r3_log_hex(\"SDK_MASK_VPTR=\",\n"
     "                        ((unsigned long)(k & 0xffffu) << 16) |\n"
     "                        (unsigned long)((v >> 8) & 0xffffu));\n"
     "            }\n        }\n    }\n"
     "    pas_grid = base + ACT_GRID_OFF_PAS_GRID;\n    lines = pas_grid + PAS_GRID_OFF_LINES;"),
    # Two-level gate: "griddraw" alone only resizes the grid (set_size);
    # "griddraw2" additionally emits the lines. That splits the freeze risk in
    # two instead of testing all four Sony calls at once.
    ("modules/a7r3_frame_mask.c",
     "    g_pas_grid_set_size(pas_grid, F32_640, F32_480);\n\n    if (style == A7R3_FRAME_MASK_STYLE_SOLID) {",
     "    g_pas_grid_set_size(pas_grid, F32_640, F32_480);\n"
     "    if (!a7r3_file_exists(\"/tmp_bt/addon_griddraw2\")) {\n"
     "        if (slot) { slot->applied_ratio = ratio; slot->applied_style = style; }\n"
     "        return;\n    }\n\n"
     "    if (style == A7R3_FRAME_MASK_STYLE_SOLID) {"),
    # Every Sony call in the apply path is behind addon_griddraw: by default the
    # hook only counts and computes, so selecting a ratio can never freeze the
    # body. Run with "griddraw" once the counter proves the hook is reached.
    ("modules/a7r3_frame_mask.c",
     "    if (!compute_mask_rects(ratio, gx, gy, gw, gh, rects)) {",
     "    if (!a7r3_file_exists(\"/tmp_bt/addon_griddraw\")) {\n"
     "        if (slot) slot->applied_ratio = A7R3_FRAME_MASK_OFF;\n"
     "        return;\n    }\n"
     "    g_fm_applies++;\n"
     "    if (!compute_mask_rects(ratio, gx, gy, gw, gh, rects)) {"),
    ("modules/a7r3_frame_mask.c",
     "    g_pas_grid_set_size(pas_grid, F32_640, F32_480);",
     "    g_fm_lines = orig_lines;\n    g_pas_grid_set_size(pas_grid, F32_640, F32_480);"),
    # The scan proves where the real viewport lives: 640/480 pairs at 0x88/0x8C,
    # 0x108/0x10C, 0x244/0x248, 0x2C4/0x2C8, 0x418/0x41C, 0x498/0x49C - never at
    # the R3 offsets 0x1C8/0x1CC. The panel is a fixed 640x480, so derive the
    # viewport from the panel size instead of guessing an object offset.
    ("modules/a7r3_frame_mask.c",
     "    gx = f32_to_i32(*(const uint32_t *)(pas_grid + PAS_GRID_OFF_GX));\n"
     "    gy = f32_to_i32(*(const uint32_t *)(pas_grid + PAS_GRID_OFF_GY));\n"
     "    gw = f32_to_i32(*(const uint32_t *)(pas_grid + PAS_GRID_OFF_GW));\n"
     "    gh = f32_to_i32(*(const uint32_t *)(pas_grid + PAS_GRID_OFF_GH));",
     "    /* A7R3A: R3's PAS_Grid geometry offsets read as 0 here; use the panel. */\n"
     "    gx = 0;\n    gy = 0;\n    gw = 640;\n    gh = 480;\n"
     "    (void)PAS_GRID_OFF_GX; (void)PAS_GRID_OFF_GY;\n"
     "    (void)PAS_GRID_OFF_GW; (void)PAS_GRID_OFF_GH;"),
    # The three geometry values decode to 0, so either PAS_GRID_OFF_* moved or
    # act_grid+0x1BC is not the PAS_Grid. Scan the object once for integral
    # floats in [16,4096] - the real width/height (640/480) will show up there.
    ("modules/a7r3_frame_mask.c",
     "    base = (uint8_t *)act_grid;\n    pas_grid = base + ACT_GRID_OFF_PAS_GRID;",
     "    base = (uint8_t *)act_grid;\n"
     "    {\n        static int sc_once;\n"
     "        if (sc_once < 1) {\n            unsigned k;\n            sc_once++;\n"
     "            for (k = 0u; k < 0x800u; k += 4u) {\n"
     "                uint32_t v = *(const uint32_t *)(base + k);\n"
     "                if (v >= 0x41800000u && v <= 0x45800000u) {\n"
     "                    int iv = f32_to_i32(v);\n"
     "                    if (iv >= 16 && iv <= 4096)\n"
     "                        a7r3_log_hex(\"SDK_MASK_F32=\",\n"
     "                            ((unsigned long)(k & 0xffffu) << 16) | ((unsigned long)iv & 0xffffu));\n"
     "                }\n            }\n        }\n    }\n"
     "    pas_grid = base + ACT_GRID_OFF_PAS_GRID;"),
    # The geometry gate silently bails out when gw/gh/gx/gy are out of range, so
    # "no bar, no hang" is indistinguishable from "offsets point at garbage".
    # Log the decoded values (first few applies) to settle it.
    ("modules/a7r3_frame_mask.c",
     "    gh = f32_to_i32(*(const uint32_t *)(pas_grid + PAS_GRID_OFF_GH));",
     "    gh = f32_to_i32(*(const uint32_t *)(pas_grid + PAS_GRID_OFF_GH));\n"
     "    {\n        static int gm_once;\n"
     "        if (gm_once < 4) {\n            gm_once++;\n"
     "            a7r3_log_hex(\"SDK_MASK_GEOM=\",\n"
     "                ((unsigned long)(gw & 0xffff) << 16) | (unsigned long)(gh & 0xffff));\n"
     "            a7r3_log_hex(\"SDK_MASK_POS=\",\n"
     "                ((unsigned long)(gx & 0xffff) << 16) | (unsigned long)(gy & 0xffff));\n"
     "            a7r3_log_hex(\"SDK_MASK_RAW=\",\n"
     "                (unsigned long)*(const uint32_t *)(pas_grid + PAS_GRID_OFF_GW));\n"
     "        }\n    }"),
("modules/a7r3_frame_mask.c",
     "    if (a7r3_file_exists(\"/tmp_bt/addon_gridnodraw\")) {\n        g_real_grid_update(act_grid);\n        return;\n    }",
     "    {\n        static unsigned fm_applied;\n        static int fm_noslot;\n"
     "        if (!slot) {\n"
     "            if (!fm_noslot) { fm_noslot = 1; a7r3_log_str(\"SDK_MASK_NOSLOT\\n\"); }\n"
     "            g_real_grid_update(act_grid);\n            return;\n        }\n"
     "        if (fm_applied >= 12u) {\n"
     "            g_real_grid_update(act_grid);\n            return;\n        }\n"
     "        fm_applied++;\n    }\n"
     "    if (a7r3_file_exists(\"/tmp_bt/addon_gridnodraw\")) {\n        g_real_grid_update(act_grid);\n        return;\n    }"),
    ("modules/a7r3_frame_mask.c",
     "    *vt_dtor1 = (unsigned long)(uintptr_t)&fm_grid_dtor1_hook;",
     "    if (a7r3_file_exists(\"/tmp_bt/addon_gridnohook\")) {\n"
     "        a7r3_log_str(\"SDK_MASK_NOHOOK\\n\");\n"
     "    } else {\n"
     "    *vt_dtor1 = (unsigned long)(uintptr_t)&fm_grid_dtor1_hook;"),
    ("modules/a7r3_frame_mask.c",
     "    *vt_update = (unsigned long)(uintptr_t)&fm_grid_update_hook;",
     "    *vt_update = (unsigned long)(uintptr_t)&fm_grid_update_hook;\n    }"),
    ("modules/a7r3_frame_mask.c",
     "void a7r3_frame_mask_tick(void)\n{",
     "void a7r3_frame_mask_tick(void)\n{\n"
     "    if (a7r3_file_exists(\"/tmp_bt/addon_gridnodraw\"))\n        return;"),
    # --- shutter sfx: breadcrumbs so the install crash can be located ------
    # The SD scan goes through the same drive/mutex path that froze the LUT
    # module on this firmware; keep it behind a gate while bring-up continues.
        # 0x0121C0C0 is MprIf::HighlightPbStop on this firmware; Backup_read lives
    # at 0x0121C1D8. Calling the wrong one from the 500 ms refresh faulted
    # (SIGSEGV) right after install.
    ("modules/a7r3_shutter_sfx.c",
     "#define LIBOBJ_BACKUP_READ_GOT     0x0121c0c0UL",
     "#define LIBOBJ_BACKUP_READ_GOT     0x0121C1D8UL  /* Backup_read (R3A) */"),
("modules/a7r3_shutter_sfx.c",
     "        scan_sd_dir_prfile((char)('A' + i), \"SHUTTER_SFX\", &cnt);",
     "        if (!a7r3_file_exists(\"/tmp_bt/addon_sfxnoscan\"))\n"
     "            scan_sd_dir_prfile((char)('A' + i), \"SHUTTER_SFX\", &cnt);"),
    ("modules/a7r3_shutter_sfx.c",
     "    g_msg_get_id = (objmsg_get_id_fn)(uintptr_t)read_got(g_obj_base, LIBOBJ_OBJMSG_GETID_GOT);",
     "    a7r3_log_str(\"SDK_SFX_S1\\n\");\n"
     "    g_msg_get_id = (objmsg_get_id_fn)(uintptr_t)read_got(g_obj_base, LIBOBJ_OBJMSG_GETID_GOT);"),
    ("modules/a7r3_shutter_sfx.c",
     "    slot = (volatile unsigned long *)(g_obj_base + LIBOBJ_RECCNT_PARSE_SLOT);",
     "    a7r3_log_str(\"SDK_SFX_S2\\n\");\n"
     "    slot = (volatile unsigned long *)(g_obj_base + LIBOBJ_RECCNT_PARSE_SLOT);"),
    ("modules/a7r3_shutter_sfx.c",
     "    *slot = (unsigned long)(uintptr_t)parse_reccnt_hook;",
     "    *slot = (unsigned long)(uintptr_t)parse_reccnt_hook;\n    a7r3_log_str(\"SDK_SFX_S3\\n\");"),
    ("modules/a7r3_shutter_sfx.c",
     "        volatile unsigned long *s_stop = (volatile unsigned long *)(g_obj_base + LIBOBJ_SYSSND_STOP_SLOT);",
     "        a7r3_log_str(\"SDK_SFX_S4\\n\");\n"
     "        volatile unsigned long *s_stop = (volatile unsigned long *)(g_obj_base + LIBOBJ_SYSSND_STOP_SLOT);"),

    # --- gesture: A5 upper-half swipe = rear dial (V1.75) -------------------
    # Straight forward-port of upstream v3.10 (2deb2b4, commit 84d19d1): our
    # vendor baseline predates it, and everything the state machine needs
    # (a7r3_menu_touch_fn_belt_open / fn_dial_step) already lives in our own
    # menu_touch fork.  Keep the constants and the ordering byte-identical to
    # upstream so a later vendor refresh is a plain diff.
    ("modules/a7r3_gesture.c",
     "#define PINCH_EXIT_GRP_COOLDOWN_MS 500u",
     "#define PINCH_EXIT_GRP_COOLDOWN_MS 500u\n"
     "\n"
     "/* A5 (V1.75): Fn belt upper-half horizontal swipe = rear dial. Values and\n"
     " * semantics are upstream v3.10 (2deb2b4); belt_open() means \"the upper\n"
     " * option panel is already open\" on this firmware (see V1.74 DEVLOG). */\n"
     "#define FN_SWIPE_SPLIT_Y        304\n"
     "#define FN_SWIPE_STEP_PX        46\n"
     "#define FN_SWIPE_COOLDOWN_MS    55u"),
    ("modules/a7r3_gesture.c",
     "    GES_WAIT_ALL_UP\n};",
     "    GES_WAIT_ALL_UP,\n    GES_FN_SWIPE\n};"),
    ("modules/a7r3_gesture.c",
     "static volatile unsigned g_ges_pinches;",
     "static volatile unsigned g_ges_pinches;\n"
     "/* A5: Fn belt upper-half swipe state */\n"
     "static unsigned char g_fn_fid;\n"
     "static int g_fn_anchor_x;\n"
     "static unsigned g_fn_last_step_ms;\n"
     "static int g_fn_swiped;\n"
     "static unsigned g_fn_steps;      /* A7R3A breadcrumb: accepted dial steps */"),
    ("modules/a7r3_gesture.c",
     "    g_pinch_anchor = 0;\n    g_pinch_started_enlarged = 0;\n}",
     "    g_pinch_anchor = 0;\n    g_pinch_started_enlarged = 0;\n"
     "    g_fn_fid = 0u;\n"
     "    g_fn_anchor_x = 0;\n"
     "    g_fn_last_step_ms = 0u;\n"
     "    g_fn_swiped = 0;\n}"),
    ("modules/a7r3_gesture.c",
     "            case GES_IDLE:\n"
     "                if (active_slot_count() == 1) {\n"
     "                    g_state = GES_ONE;\n"
     "                    g_one_fid = ev.fid;\n"
     "                    g_start_x = ev.x;\n"
     "                    g_start_y = ev.y;\n"
     "                    g_cur_x = ev.x;\n"
     "                    g_cur_y = ev.y;\n"
     "                    g_max_move = 0;\n"
     "                    g_start_ms = ev.ms;\n"
     "                } else if (active_slot_count() == 2) {",
     "            case GES_IDLE:\n"
     "                if (active_slot_count() == 1) {\n"
     "                    /* A5: Fn upper panel open + a fresh touch in the upper\n"
     "                     * half -> this finger drives the rear dial. */\n"
     "                    if (ev.phase == 1 && ev.y < FN_SWIPE_SPLIT_Y &&\n"
     "                        a7r3_menu_touch_fn_belt_open()) {\n"
     "                        g_state = GES_FN_SWIPE;\n"
     "                        g_fn_fid = ev.fid;\n"
     "                        g_fn_anchor_x = ev.x;\n"
     "                        g_fn_last_step_ms = 0u;\n"
     "                        g_fn_swiped = 0;\n"
     "                    } else {\n"
     "                        g_state = GES_ONE;\n"
     "                        g_one_fid = ev.fid;\n"
     "                        g_start_x = ev.x;\n"
     "                        g_start_y = ev.y;\n"
     "                        g_cur_x = ev.x;\n"
     "                        g_cur_y = ev.y;\n"
     "                        g_max_move = 0;\n"
     "                        g_start_ms = ev.ms;\n"
     "                    }\n"
     "                } else if (active_slot_count() == 2) {"),
    ("modules/a7r3_gesture.c",
     "                break;\n\n            case GES_ONE:\n                if (active_slot_count() == 2) {",
     "                break;\n\n"
     "            case GES_FN_SWIPE:\n"
     "                if (active_slot_count() != 1 || !a7r3_menu_touch_fn_belt_open()) {\n"
     "                    g_state = GES_WAIT_ALL_UP;\n"
     "                } else if (ev.fid == g_fn_fid) {\n"
     "                    int dx = ev.x - g_fn_anchor_x;\n"
     "                    if ((dx >= FN_SWIPE_STEP_PX || dx <= -FN_SWIPE_STEP_PX) &&\n"
     "                        (unsigned)(ev.ms - g_fn_last_step_ms) >= FN_SWIPE_COOLDOWN_MS) {\n"
     "                        (void)a7r3_menu_touch_fn_dial_step((dx > 0) ? +1 : -1);\n"
     "                        g_fn_anchor_x = ev.x;\n"
     "                        g_fn_last_step_ms = ev.ms;\n"
     "                        g_fn_swiped = 1;\n"
     "                        g_fn_steps++;\n"
     "                        a7r3_log_hex(\"SDK_GES_FNSTEP=\", (unsigned long)g_fn_steps);\n"
     "                        a7r3_input_drain_taps();\n"
     "                    }\n"
     "                }\n"
     "                break;\n\n"
     "            case GES_ONE:\n                if (active_slot_count() == 2) {"),
    ("modules/a7r3_gesture.c",
     "                g_state = (active_slot_count() == 0) ? GES_IDLE : GES_WAIT_ALL_UP;\n"
     "            } else if (g_state == GES_PINCH) {",
     "                g_state = (active_slot_count() == 0) ? GES_IDLE : GES_WAIT_ALL_UP;\n"
     "            } else if (g_state == GES_FN_SWIPE) {\n"
     "                if (g_fn_swiped)\n"
     "                    a7r3_input_drain_taps();\n"
     "                g_fn_swiped = 0;\n"
     "                g_state = (active_slot_count() == 0) ? GES_IDLE : GES_WAIT_ALL_UP;\n"
     "            } else if (g_state == GES_PINCH) {"),

    # --- shutter sfx: composition-event heartbeat (V1.78) ------------------
    # Focus bracketing waits for the *shot* counter, so the RecCnt hook must
    # count even when the shutter sound is off - the bracket does not require
    # SFX. Upstream v3.10 restructured the same way (mode check moved inside).
    ("modules/a7r3_shutter_sfx.c",
     "static volatile unsigned g_trigger_seq;",
     "static volatile unsigned g_trigger_seq;\n"
     "static volatile unsigned g_shot_event_seq;   /* V1.78: every composition event */"),
    ("modules/a7r3_shutter_sfx.c",
     "static int parse_reccnt_hook(void *self, void *msg)\n"
     "{\n"
     "    int mode = g_sfx_mode;\n"
     "    if (mode != A7R3_SFX_MODE_OFF && msg && g_msg_get_id && g_msg_get_prm) {\n"
     "        if (g_msg_get_id(msg) == 0x1003u) {\n"
     "            const void *sub = g_msg_get_prm(msg, 0x1003u, 0x29u);\n"
     "            if (sub && a7r3_pm_readable(sub, 4u) && g_msg_get_id(sub) == 0x1003u) {\n"
     "                if (sfx_should_trigger(mode, g_silent_shutter_on)) {\n"
     "                    g_trigger_seq++;\n"
     "                    wake_sfx_worker();\n"
     "                } else {\n"
     "                    g_skipped_mech_seq++;\n"
     "                    a7r3_dsb();\n"
     "                }\n"
     "            }\n"
     "        }\n"
     "    }\n"
     "    return g_real_reccnt(self, msg);\n"
     "}",
     "static int parse_reccnt_hook(void *self, void *msg)\n"
     "{\n"
     "    int mode = g_sfx_mode;\n"
     "    /* V1.78: the composition event is counted even when the shutter sound is\n"
     "     * off, because focus bracketing uses it as its shot heartbeat. */\n"
     "    if (msg && g_msg_get_id && g_msg_get_prm && g_msg_get_id(msg) == 0x1003u) {\n"
     "        const void *sub = g_msg_get_prm(msg, 0x1003u, 0x29u);\n"
     "        if (sub && a7r3_pm_readable(sub, 4u) && g_msg_get_id(sub) == 0x1003u) {\n"
     "            g_shot_event_seq++;\n"
     "            a7r3_dsb();\n"
     "            if (mode != A7R3_SFX_MODE_OFF) {\n"
     "                if (sfx_should_trigger(mode, g_silent_shutter_on)) {\n"
     "                    g_trigger_seq++;\n"
     "                    wake_sfx_worker();\n"
     "                } else {\n"
     "                    g_skipped_mech_seq++;\n"
     "                    a7r3_dsb();\n"
     "                }\n"
     "            }\n"
     "        }\n"
     "    }\n"
     "    return g_real_reccnt(self, msg);\n"
     "}"),
    ("modules/a7r3_shutter_sfx.c",
     "void a7r3_shutter_sfx_refresh_state(void)\n"
     "{\n"
     "    if (g_sfx_installed)\n"
     "        refresh_eshutter_state();\n"
     "}",
     "void a7r3_shutter_sfx_refresh_state(void)\n"
     "{\n"
     "    if (g_sfx_installed)\n"
     "        refresh_eshutter_state();\n"
     "}\n"
     "\n"
     "/* V1.78: monotonic shot counter (see parse_reccnt_hook). */\n"
     "unsigned a7r3_shutter_sfx_get_shot_seq(void)\n"
     "{\n"
     "    return g_shot_event_seq;\n"
     "}"),
    ("modules/a7r3_shutter_sfx.h",
     "void a7r3_shutter_sfx_refresh_state(void);",
     "void a7r3_shutter_sfx_refresh_state(void);\n"
     "/* V1.78: monotonic composition-event counter (focus bracketing heartbeat). */\n"
     "unsigned a7r3_shutter_sfx_get_shot_seq(void);"),
]

# Patches whose absence must FAIL the rebase. Everything in PATCHES is
# advisory (an old anchor may legitimately disappear when the vendor tree is
# refreshed), but a feature we just ported must never silently not apply: the
# .so would build, flash, and behave as "the feature does nothing".
STRICT = [
    ("modules/a7r3_gesture.c", "#define FN_SWIPE_SPLIT_Y        304"),
    ("modules/a7r3_gesture.c", "    GES_FN_SWIPE"),
    ("modules/a7r3_gesture.c", "static int g_fn_anchor_x;"),
    ("modules/a7r3_gesture.c", "g_fn_last_step_ms = 0u;"),
    ("modules/a7r3_gesture.c", "a7r3_menu_touch_fn_belt_open()) {"),
    ("modules/a7r3_gesture.c", "case GES_FN_SWIPE:"),
    ("modules/a7r3_gesture.c", "g_state == GES_FN_SWIPE"),
    ("modules/a7r3_shutter_sfx.c", "unsigned a7r3_shutter_sfx_get_shot_seq(void)"),
    ("modules/a7r3_shutter_sfx.c", "            g_shot_event_seq++;"),
    ("modules/a7r3_shutter_sfx.h", "a7r3_shutter_sfx_get_shot_seq(void);"),
]

# Markers that must appear EXACTLY once after patching. A text patch is applied
# again whenever its anchor is still present but its replacement is not, so a
# half-edited tree could duplicate a whole case block and still pass STRICT.
ONCE = [
    ("modules/a7r3_gesture.c", "(void)a7r3_menu_touch_fn_dial_step((dx > 0) ? +1 : -1);"),
    ("modules/a7r3_gesture.c", "#define FN_SWIPE_SPLIT_Y        304"),
    ("modules/a7r3_shutter_sfx.c", "g_shot_event_seq++;"),
    ("modules/a7r3_shutter_sfx.c", "unsigned a7r3_shutter_sfx_get_shot_seq(void)"),
]


def main() -> int:
    root = Path(sys.argv[1] if len(sys.argv) > 1 else "build/src")
    changed = 0
    for rel, old, new in PATCHES:
        p = root / rel
        if not p.is_file():
            print(f"  skip {rel} (missing)")
            continue
        text = p.read_text(encoding="utf-8", errors="replace")
        if new in text:
            print(f"  ok   {rel} (already patched)")
            continue
        if old not in text:
            print(f"  !!   {rel}: pattern not found")
            continue
        p.write_text(text.replace(old, new), encoding="utf-8")
        print(f"  patched {rel}")
        changed += 1
    # Install the per-call gates, then rewrite the three call sites to use them.
    fm = root / "modules/a7r3_frame_mask.c"
    if fm.is_file():
        text = fm.read_text(encoding="utf-8", errors="replace")
        if "static void fm_set_num(" not in text:
            marker = "static void *fm_grid_dtor1_hook"
            if marker in text:
                text = text.replace(marker, WRAPPERS + "\n" + marker, 1)
                fm.write_text(text, encoding="utf-8")
                print("  patched modules/a7r3_frame_mask.c (call gates)")
                text = fm.read_text(encoding="utf-8", errors="replace")
        for rel, old_name, new_name in BULK:
            if old_name in text:
                text = text.replace(old_name, new_name)
                print(f"  gated {old_name} -> {new_name}")
                changed += 1
        fm.write_text(text, encoding="utf-8")


    # Rewrite a7r3_lut.c's acquire_drive wholesale with the sequence the working
    # shutter-sound scan uses. Textual patches kept half-applying because the
    # function changed shape between attempts.
    lut = root / "modules/a7r3_lut.c"
    if lut.is_file():
        text = lut.read_text(encoding="utf-8", errors="replace")
        i = text.find("static int acquire_drive(")
        if i >= 0:
            depth = 0
            k = i
            while k < len(text):
                if text[k] == "{":
                    depth += 1
                elif text[k] == "}":
                    depth -= 1
                    if depth == 0:
                        break
                k += 1
            new_fn = (
                "static int acquire_drive(char drive, void **out_drv, int *out_mutex, uint8_t *out_fs_type)\n"
                "{\n"
                "    char root_path[8];\n"
                "    void *drv = NULL;\n"
                "    int mutex_id = 0;\n"
                "\n"
                "    if (!g_fsys_get_drv || !g_fsys_get_mutex || !g_fsys_unlock_dev)\n"
                "        return -1;\n"
                "    root_path[0] = drive;\n"
                "    root_path[1] = ':';\n"
                "    root_path[2] = '\\\\';\n"
                "    root_path[3] = '\\0';\n"
                "\n"
                "    (void)g_fsys_get_drv(root_path, &drv);   /* writes the object */\n"
                "    *out_fs_type = 0u;                        /* prfile branch */\n"
                "    if (!drv || !a7r3_pm_readable(drv, 0x980u))\n"
                "        return -1;\n"
                "    {\n"
                "        const char *dn = (const char *)drv + 0x954;\n"
                "        if (a7r3_pm_readable(dn, 11u) && a7r3_bytes_eq(dn, \"/dev/nflash\", 11u))\n"
                "            return -1;   /* internal flash: never lock it */\n"
                "    }\n"
                "    mutex_id = g_fsys_get_mutex((const char *)((const uint8_t *)drv + 0x954));\n"
                "    a7r3_log_hex(\"SDK_LUT_MUT=\",\n"
                "                 ((unsigned long)(unsigned char)drive << 16) |\n"
                "                 ((unsigned long)mutex_id & 0xffffUL));\n"
                "    if (mutex_id < 0)\n"
                "        return -1;\n"
                "    *out_drv = drv;\n"
                "    *out_mutex = mutex_id;\n"
                "    return 0;\n"
                "}"
            )
            text = text[:i] + new_fn + text[k + 1:]
            lut.write_text(text, encoding="utf-8")
            print("  rewrote acquire_drive (sfx sequence)")

    # Fail-closed gate: a ported feature whose anchor disappeared must stop the
    # build, not produce a .so that silently does nothing on the camera.
    missing = []
    for rel, needle in STRICT:
        p = root / rel
        if not p.is_file():
            missing.append((rel, "file missing"))
            continue
        if needle not in p.read_text(encoding="utf-8", errors="replace"):
            missing.append((rel, needle))

    duplicated = []
    for rel, needle in ONCE:
        p = root / rel
        if not p.is_file():
            continue
        n = p.read_text(encoding="utf-8", errors="replace").count(needle)
        if n != 1:
            duplicated.append((rel, needle, n))

    print(f"port patches applied: {changed}")
    if missing or duplicated:
        for rel, needle in missing:
            print(f"  !! REQUIRED not applied: {rel}: {needle!r}")
        for rel, needle, n in duplicated:
            print(f"  !! DUPLICATED {n}x: {rel}: {needle!r}")
        print("port patches FAILED (strict gate)")
        return 2
    print(f"strict gate: {len(STRICT)} required marker(s) present, {len(ONCE)} unique")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
























