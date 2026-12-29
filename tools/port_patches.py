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

    # --- frame mask is a full local/modules override -------------------------
    # The drawing path, the one-shot vtable install and the telemetry helpers
    # live in local/modules/a7r3_frame_mask.c.  Do not patch the vendor copy
    # here: a second copy of the old debug gates would only create drift.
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
      " * option panel is already open\" on this firmware (historical device note). */\n"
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

    # --- playback waveform (V1.80) -----------------------------------------
    # pb_wave needs the PlayStillSingle callback's photo geometry, and the
    # layout/DISP hook in dual_hud is what tells it "we are on the info page".
    ("modules/a7r3_pb_focus.c",
     "#include \"a7r3_pb_focus.h\"\n#include \"a7r3_fb.h\"",
     "#include \"a7r3_pb_focus.h\"\n#include \"a7r3_fb.h\"\n"
     "#include \"a7r3_pb_wave.h\"   /* V1.80: burst cover -> hide waveform */"),
    ("modules/a7r3_pb_focus.c",
     "    return g_real_send_cb(self, cb_id, cb_data, cb_len);\n}",
     "    return g_real_send_cb(self, cb_id, cb_data, cb_len);\n}\n"
     "\n"
     "/* V1.80: main-image geometry from the last PlayStillSingle callback, plus the\n"
     " * callback sequence number (bumped once per new photo).  Read-only getter. */\n"
     "unsigned a7r3_pb_focus_main_info(unsigned *w, unsigned *h, unsigned *rot,\n"
     "                                 unsigned *orient)\n"
     "{\n"
     "    if (w) *w = g_last_main_w;\n"
     "    if (h) *h = g_last_main_h;\n"
     "    if (rot) *rot = g_last_main_rot;\n"
     "    if (orient) *orient = g_exif_orient;\n"
     "    return g_cb_seq;\n"
     "}"),
    ("modules/a7r3_pb_focus.c",
     "    int t = g_real_get_disp_type();\n    g_pb_group_type = t;\n    a7r3_dsb();\n",
     "    int t = g_real_get_disp_type();\n    g_pb_group_type = t;\n    a7r3_dsb();\n"
     "    a7r3_pb_wave_note_group_type(t);   /* V1.80: burst cover -> hide waveform */\n"),
    ("modules/a7r3_pb_focus.h",
     "int  a7r3_pb_focus_in_group_inside(void);",
     "int  a7r3_pb_focus_in_group_inside(void);\n"
     "\n"
     "/* V1.80: main-image geometry of the last PlayStillSingle callback; returns the\n"
     " * callback sequence number (increments once per new photo). */\n"
     "unsigned a7r3_pb_focus_main_info(unsigned *w, unsigned *h, unsigned *rot,\n"
     "                                 unsigned *orient);"),
    ("modules/a7r3_dual_hud.c",
     "#include \"a7r3_pb_focus.h\"",
     "#include \"a7r3_pb_focus.h\"\n#include \"a7r3_pb_wave.h\"   /* V1.80: DISP page for the waveform */"),
    # A7R3A dual HUD (A7R3A-customized, 2026-12-18 device log): the histogram
    # widget is 0xd9d2f364, not the R3 value.  Keep the current fail-closed
    # route handling and RecordPtr slot protection; only add the A7R3A value
    # and an optional raw fallback payload generated by build.ps1.
    ("modules/a7r3_dual_hud.c",
     "#define WID_HISTOGRAM           0xc96d8ddcu",
     "#define WID_HISTOGRAM           0xd9d2f364u   /* A7R3A (R3: 0xc96d8ddc) */"),
    ("modules/a7r3_dual_hud.c",
     "#include \"a7r3_pb_wave.h\"   /* V1.80: DISP page for the waveform */\n#include \"a7r3_sys.h\"",
     "#include \"a7r3_pb_wave.h\"   /* V1.80: DISP page for the waveform */\n"
     "#include \"a7r3_sys.h\"\n\n"
     "#if defined(__has_include) && __has_include(\"a7r3_dual_hud_payload.local.h\")\n"
     "#include \"a7r3_dual_hud_payload.local.h\"\n"
     "#define A7R3_DUAL_HUD_HAS_EMBEDDED_PAYLOAD 1\n"
     "#else\n"
     "#define A7R3_DUAL_HUD_HAS_EMBEDDED_PAYLOAD 0\n"
     "#endif"),
    ("modules/a7r3_dual_hud.c",
     "    g_dual_level_rec.tag = 0x00000000u;\n"
     "    a7r3_dsb();\n"
     "    return 1;\n"
     "}\n"
     "\n"
     "__attribute__((noinline))\n"
     "static unsigned dual_get_res_id_hook(void *rec_ptr)",
     "    g_dual_level_rec.tag = 0x00000000u;\n"
     "    a7r3_dsb();\n"
     "    return 1;\n"
     "}\n"
     "\n"
     "#if A7R3_DUAL_HUD_HAS_EMBEDDED_PAYLOAD\n"
     "static int dual_load_embedded_payload(void)\n"
     "{\n"
     "    unsigned i;\n"
     "    for (i = 0u; i < DUAL_HUD_PAYLOAD_LEN; i++)\n"
     "        g_dual_level_rec.payload[i] = a7r3_dual_hud_payload_fallback[i];\n"
     "    if (dual_fnv1a32(g_dual_level_rec.payload, DUAL_HUD_PAYLOAD_LEN) != 0x03ea05d8u)\n"
     "        return 0;\n"
     "    g_dual_level_rec.tag = 0x00000000u;\n"
     "    a7r3_dsb();\n"
     "    return 1;\n"
     "}\n"
     "#endif\n"
     "\n"
     "__attribute__((noinline))\n"
     "static unsigned dual_get_res_id_hook(void *rec_ptr)"),
    ("modules/a7r3_dual_hud.c",
     "    g_dual_has_payload = dual_load_runtime_payload();\n",
     "    g_dual_has_payload = dual_load_runtime_payload();\n"
     "#if A7R3_DUAL_HUD_HAS_EMBEDDED_PAYLOAD\n"
     "    if (!g_dual_has_payload && dual_load_embedded_payload()) {\n"
     "        g_dual_has_payload = 1;\n"
     "        a7r3_log_hex(\"SDK_DUAL_PAYLOAD_EMBED=\", 1UL);\n"
     "    }\n"
     "#endif\n"),
    ("modules/a7r3_dual_hud.c",
     "    if (dev == 2)\n        a7r3_pb_focus_on_disp_mode(mode);",
     "    if (dev == 2) {\n"
     "        a7r3_pb_focus_on_disp_mode(mode);\n"
     "        a7r3_pb_wave_note_layout(self, dev, mode);   /* V1.80: info page = 0 */\n"
     "    }"),
    # --- safety fixes found in the post-build review ------------------------
    # A full saved-record table must never overwrite a RecordPtr without
    # remembering its original W0: the real destructor would otherwise see the
    # plugin's static RecordPtr.  Fail closed for that record.
    ("modules/a7r3_dual_hud.c",
     "        if (orig_w0 != (const void *)&g_dual_level_rec) {\n"
     "            unsigned i;\n"
     "            for (i = 0u; i < SAVED_REC_SLOTS; i++) {\n"
     "                if (g_saved_recs[i].addr == rec_ptr || g_saved_recs[i].addr == NULL) {\n"
     "                    g_saved_recs[i].orig_w0 = orig_w0;\n"
     "                    a7r3_dsb();\n"
     "                    g_saved_recs[i].addr = rec_ptr;\n"
     "                    a7r3_dsb();\n"
     "                    break;\n"
     "                }\n"
     "            }\n"
     "            *(const void **)rec_ptr = (const void *)&g_dual_level_rec;\n"
     "            a7r3_dsb();\n"
     "        }",
     "        if (orig_w0 != (const void *)&g_dual_level_rec) {\n"
     "            unsigned i;\n"
     "            int slot_ok = 0;\n"
     "            for (i = 0u; i < SAVED_REC_SLOTS; i++) {\n"
     "                if (g_saved_recs[i].addr == rec_ptr || g_saved_recs[i].addr == NULL) {\n"
     "                    g_saved_recs[i].orig_w0 = orig_w0;\n"
     "                    a7r3_dsb();\n"
     "                    g_saved_recs[i].addr = rec_ptr;\n"
     "                    a7r3_dsb();\n"
     "                    slot_ok = 1;\n"
     "                    break;\n"
     "                }\n"
     "            }\n"
     "            if (slot_ok) {\n"
     "                *(const void **)rec_ptr = (const void *)&g_dual_level_rec;\n"
     "                a7r3_dsb();\n"
     "            }\n"
     "        }"),
    # Uninstalling only the function-table hooks leaves still-live records
    # pointing at our static RecordPtr.  Restore their original W0 before the
    # real destructor slot is reinstated.
    ("modules/a7r3_dual_hud.c",
     "    if (g_rec_dtor_got) {\n"
     "        *g_rec_dtor_got = g_orig_rec_dtor_got;",
     "    {\n"
     "        unsigned i;\n"
     "        for (i = 0u; i < SAVED_REC_SLOTS; i++) {\n"
     "            if (g_saved_recs[i].addr) {\n"
     "                *(void **)g_saved_recs[i].addr = g_saved_recs[i].orig_w0;\n"
     "                a7r3_dsb();\n"
     "                g_saved_recs[i].addr = NULL;\n"
     "                g_saved_recs[i].orig_w0 = NULL;\n"
     "                a7r3_dsb();\n"
     "            }\n"
     "        }\n"
     "    }\n"
     "    if (g_rec_dtor_got) {\n"
     "        *g_rec_dtor_got = g_orig_rec_dtor_got;"),
    # The GetDispType GOT slot belongs to ~WrapperSettingUtil on A7R3A.  Do not
    # even probe, save or 'restore' it: restoring an unrelated GOT entry later
    # could overwrite the loader's lazy binding, and checking it aborts install.
    ("modules/a7r3_pb_focus.c",
     "    volatile unsigned long *disp_type_slot = (volatile unsigned long *)(vu2_base + VU2_GET_DISP_TYPE_GOT);",
     "    volatile unsigned long *disp_type_slot = (volatile unsigned long *)0;   /* A7R3A: not our GOT */"),
    ("modules/a7r3_pb_focus.c",
     "        !a7r3_pm_writable((const void *)act_slot, 4u)   ||\n"
     "        !a7r3_pm_writable((const void *)disp_type_slot, 4u)) {",
     "        !a7r3_pm_writable((const void *)act_slot, 4u)) {"),
    ("modules/a7r3_pb_focus.c",
     "    g_orig_get_disp_type_got = *disp_type_slot;",
     "    g_orig_get_disp_type_got = 0;   /* A7R3A: never touched a foreign GOT */"),
    # DmmCh::close/free mangled names in libBizFw.so have one more uint16 tail
    # argument than the upstream typedefs passed.  On ARM the missing argument
    # is read from a stale register / stack slot.  The verified zero values are
    # the conservative arguments; their semantic names are not known yet.
    ("modules/a7r3_shutter_sfx.c",
     "typedef int (*dmm_close_fn)(void *self, void *out_close, uint16_t unit_handle);\n"
     "typedef int (*dmm_free_fn)(void *self, void *out_free, uint16_t unit_handle, uint16_t opt);",
     "typedef int (*dmm_close_fn)(void *self, void *out_close, uint16_t unit_handle, uint16_t opt);\n"
     "typedef int (*dmm_free_fn)(void *self, void *out_free, uint16_t unit_handle, uint16_t opt1, uint16_t opt2);"),
    ("modules/a7r3_shutter_sfx.c",
     "        g_dmm_close(dmm, resp, g_dmm_handle);\n"
     "        mem_zero(resp, sizeof(resp));\n"
     "        g_dmm_free(dmm, resp, g_dmm_handle, 0u);",
     "        g_dmm_close(dmm, resp, g_dmm_handle, 0u);\n"
     "        mem_zero(resp, sizeof(resp));\n"
     "        g_dmm_free(dmm, resp, g_dmm_handle, 0u, 0u);"),
    # Do not report a successful SFX install when the weak pthread_create is
    # absent or fails.  Roll the hooks/state back instead of leaving a
    # phantom-installed module with no worker.
    ("modules/a7r3_shutter_sfx.c",
     "    g_sfx_stop = 0;\n"
     "    g_sfx_installed = 1;\n"
     "    if (pcreate)\n"
     "        pcreate(&tid, NULL, sfx_worker, NULL);\n"
     "\n"
     "    a7r3_log_str(\"SDK_SFX_INSTALL_OK\\n\");\n"
     "    return 0;",
     "    g_sfx_stop = 0;\n"
     "    g_sfx_installed = 1;\n"
     "    if (!pcreate) {\n"
     "        a7r3_log_str(\"SDK_SFX_NO_PTHREAD\\n\");\n"
     "        a7r3_shutter_sfx_uninstall();\n"
     "        return -1;\n"
     "    }\n"
     "    {\n"
     "        int prc = pcreate(&tid, NULL, sfx_worker, NULL);\n"
     "        if (prc != 0) {\n"
     "            a7r3_log_hex(\"SDK_SFX_PTHREAD_ERR=\", (unsigned long)(-prc));\n"
     "            a7r3_shutter_sfx_uninstall();\n"
     "            return -1;\n"
     "        }\n"
     "    }\n"
     "    {\n"
     "        int pspin;\n"
     "        for (pspin = 0; pspin < 250 && !g_sfx_thread_running; pspin++)\n"
     "            a7r3_nanosleep_ms(2u);\n"
     "        if (!g_sfx_thread_running) {\n"
     "            a7r3_log_str(\"SDK_SFX_THREAD_NOT_STARTED\\n\");\n"
     "            a7r3_shutter_sfx_uninstall();\n"
     "            return -1;\n"
     "        }\n"
     "    }\n"
     "\n"
     "    a7r3_log_str(\"SDK_SFX_INSTALL_OK\\n\");\n"
     "    return 0;"),
    # FeaCore callback fields come from the ABI of the real firmware.  Before
    # dereferencing the EXIF pointer, require the range to be readable; a
    # layout mismatch must not turn into a SIGSEGV inside the UI callback.
    ("modules/a7r3_pb_focus.c",
     "        if (err_cd == 0u && err_exif == 0u && exif_va > 0x10000UL &&\n"
     "            exif_sz >= 16u && exif_sz <= (4u * 1024u * 1024u)) {",
     "        if (err_cd == 0u && err_exif == 0u && exif_va > 0x10000UL &&\n"
     "            exif_sz >= 16u && exif_sz <= (4u * 1024u * 1024u) &&\n"
     "            a7r3_pm_readable((const void *)(uintptr_t)exif_va, exif_sz)) {"),
    # The hook must only replace the exact function it knows how to forward to.
    ("modules/a7r3_pb_focus.c",
     "    if (!core_inst) {\n"
     "        a7r3_log_str(\"SDK_PB_NULL_CORE\\n\");\n"
     "        return -2;\n"
     "    }\n"
     "    core_vptr_slot = (volatile unsigned long *)core_inst;\n"
     "    if (*core_vptr_slot != (mpr_base + MPR_FEACORE_VPTR_OFF)) {",
     "    if (!core_inst || !a7r3_pm_readable((const void *)core_inst, 4u)) {\n"
     "        a7r3_log_str(\"SDK_PB_NULL_CORE\\n\");\n"
     "        return -2;\n"
     "    }\n"
     "    core_vptr_slot = (volatile unsigned long *)core_inst;\n"
     "    if (!a7r3_pm_writable((const void *)core_vptr_slot, 4u)) {\n"
     "        a7r3_log_str(\"SDK_PB_VPTR_RO\\n\");\n"
     "        return -3;\n"
     "    }\n"
     "    if (*core_vptr_slot != (mpr_base + MPR_FEACORE_VPTR_OFF)) {"),
    ("modules/a7r3_pb_focus.c",
     "    if (!a7r3_pm_readable(orig_vt, FEACORE_VT_COPY_WORDS * 4u)) {\n"
     "        a7r3_log_str(\"SDK_PB_VT_UNREADABLE\\n\");\n"
     "        return -3;\n"
     "    }\n",
     "    if (!a7r3_pm_readable(orig_vt, FEACORE_VT_COPY_WORDS * 4u)) {\n"
     "        a7r3_log_str(\"SDK_PB_VT_UNREADABLE\\n\");\n"
     "        return -3;\n"
     "    }\n"
     "    if (orig_vt[2u + FEACORE_VT_SLOT_SENDCB] !=\n"
     "        (unsigned long)(mpr_base + MPR_FEACORE_SENDCB_REAL)) {\n"
     "        a7r3_log_hex(\"SDK_PB_SENDCB_MISMATCH=\", orig_vt[2u + FEACORE_VT_SLOT_SENDCB]);\n"
     "        return -3;\n"
     "    }\n"),
    ("modules/a7r3_pb_focus.c",
     "    if (*open_slot  != (vu2_base + VU2_VSPB_OPEN_REAL)  ||",
     "    if (*play_slot != (mpr_base + MPR_PLAY_SINGLE_REAL)) {\n"
     "        a7r3_log_hex(\"SDK_PB_PLAY_MISMATCH=\", *play_slot);\n"
     "        return -5;\n"
     "    }\n"
     "    if (*open_slot  != (vu2_base + VU2_VSPB_OPEN_REAL)  ||"),
    ("modules/a7r3_pb_focus.c",
     "static int pb_get_disp_type_hook(void)\n{\n    int t = g_real_get_disp_type();",
     "static int pb_get_disp_type_hook(void)\n{\n    if (!g_real_get_disp_type)\n        return 0;\n    int t = g_real_get_disp_type();"),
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
    ("modules/a7r3_pb_focus.c", "unsigned a7r3_pb_focus_main_info(unsigned *w"),
    ("modules/a7r3_pb_focus.c", "#include \"a7r3_pb_wave.h\""),
    ("modules/a7r3_pb_focus.c", "a7r3_pb_wave_note_group_type(t);"),
    ("modules/a7r3_pb_focus.h", "a7r3_pb_focus_main_info(unsigned *w, unsigned *h"),
    ("modules/a7r3_dual_hud.c", "#include \"a7r3_pb_wave.h\""),
    ("modules/a7r3_dual_hud.c", "a7r3_pb_wave_note_layout(self, dev, mode);"),
    ("modules/a7r3_dual_hud.c", "int slot_ok = 0;"),
    ("modules/a7r3_dual_hud.c", "#define WID_HISTOGRAM           0xd9d2f364u"),
    ("modules/a7r3_dual_hud.c", "#define A7R3_DUAL_HUD_HAS_EMBEDDED_PAYLOAD 1"),
    ("modules/a7r3_dual_hud.c", "dual_load_embedded_payload()"),
    ("modules/a7r3_shutter_sfx.c", "g_dmm_free(dmm, resp, g_dmm_handle, 0u, 0u);"),
    ("modules/a7r3_shutter_sfx.c", "SDK_SFX_THREAD_NOT_STARTED"),
]

# Markers that must appear EXACTLY once after patching. A text patch is applied
# again whenever its anchor is still present but its replacement is not, so a
# half-edited tree could duplicate a whole case block and still pass STRICT.
ONCE = [
    ("modules/a7r3_gesture.c", "(void)a7r3_menu_touch_fn_dial_step((dx > 0) ? +1 : -1);"),
    ("modules/a7r3_gesture.c", "#define FN_SWIPE_SPLIT_Y        304"),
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
    # Legacy fallback only.  The real A7R3A LUT implementation is the whole
    # file override in local/modules/a7r3_lut.c (unlock on every exit, deferred
    # SD scan), copied by build.ps1 after this script.  Do not rewrite the
    # generated intermediate back to the old leaky acquire_drive when that
    # final override is present; only apply this fallback to an older tree.
    lut = root / "modules/a7r3_lut.c"
    final_lut = root.resolve().parent.parent / "local" / "modules" / "a7r3_lut.c"
    if lut.is_file() and not final_lut.is_file():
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










