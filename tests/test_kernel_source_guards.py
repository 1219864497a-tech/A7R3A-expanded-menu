"""Guard the fail-closed contracts that cannot be executed without a camera."""

from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
FL4 = (ROOT / "kmod" / "fl4" / "fl4.c").read_text(encoding="utf-8", errors="replace")
STAPLE = (ROOT / "kmod" / "fl4" / "a7r3_staple_data.h").read_text(encoding="utf-8", errors="replace")
ENTRY = (ROOT / "local" / "a7r3a_entry.c").read_text(encoding="utf-8", errors="replace")


class KernelSourceGuards(unittest.TestCase):
    def test_fl4_requires_all_five_sites(self):
        self.assertIn("if (ok != SITE_COUNT)", FL4)
        self.assertIn("only %u/%u sites matched", FL4)
        # A partial install must go through the verified rollback helper, which
        # can keep the module loaded when a restore cannot be verified.
        self.assertIn('stay_loaded_if_touched("partial match")', FL4)

    def test_partial_patch_write_is_rolled_back_and_verified(self):
        patch = FL4.split("static int do_patch_all(", 1)[1].split(
            "static void invalidate_instructions", 1)[0]
        # The site whose write failed never reaches state 1; it must still be
        # included in the rollback when its bytes no longer equal the original.
        self.assertIn("sites[j].state == SITE_PATCHED ||", patch)
        self.assertIn("site_restore(j)", patch)
        self.assertIn("return failed ? -6 : -5;", patch)
        restore = FL4.split("static int site_restore(", 1)[1].split(
            "static int sites_touched", 1)[0]
        self.assertIn("sites[i].state = SITE_DIRTY;", restore)
        self.assertIn("sites[i].state = SITE_PENDING;", restore)
        # A failed restore must not let init return an error (the kernel would
        # free code that av-cam still jumps into).
        self.assertIn("keeping module loaded so live jumps stay valid", FL4)
        unpatch = FL4.split("static int do_unpatch_all(", 1)[1].split(
            "static int unpatch_all", 1)[0]
        self.assertIn("sites[i].state != SITE_PATCHED && sites[i].state != SITE_DIRTY",
                      unpatch)
        self.assertNotIn("return -5;", unpatch)   # keeps restoring remaining sites
        self.assertIn("return sites_touched() ? -5 : 0;", FL4)

    def test_bulb14_cleans_every_line_of_the_96_byte_block(self):
        self.assertIn("clean_range(BULB14_VA, BULB14_LEN)", FL4)
        self.assertIn("invalidate_instructions_is();", FL4)
        self.assertNotIn("flush_line(BULB14_VA + BULB14_LEN - 1u)", FL4)
        body = FL4.split("static int do_bulb14_switch", 1)[1].split(
            "static int bulb14_apply", 1)[0]
        self.assertNotIn("on_each_cpu", body)
        apply = FL4.split("static int bulb14_apply", 1)[1]
        self.assertLess(apply.index("on_each_cpu(invalidate_instructions, 0, 1)"),
                        apply.index("if (rc == 0)"))

    def test_staple_invalidates_other_cpus_after_failed_switch_too(self):
        body = FL4.split("static int do_staple_switch", 1)[1].split(
            "static int staple_prepare", 1)[0]
        self.assertNotIn("on_each_cpu", body)
        apply = FL4.split("static int staple_apply", 1)[1].split(
            "static long staple_control", 1)[0]
        self.assertLess(apply.index("on_each_cpu(invalidate_instructions, 0, 1)"),
                        apply.index("if (rc == 0)"))

    def test_failed_rollback_keeps_dirty_state_for_recovery(self):
        self.assertIn("static volatile int bulb14_dirty;", FL4)
        self.assertIn("static volatile int staple_dirty;", FL4)
        self.assertIn("bulb14_block_known()", FL4)
        self.assertIn("a7r3_staple_all_known", FL4)
        self.assertIn("static inline int a7r3_staple_all_known", STAPLE)

    def test_hot_catalog_commit_is_not_shadowed_by_sel_range(self):
        body = FL4.split("static long hot_catalog_control", 1)[1].split(
            "static long catalog_control", 1)[0]
        self.assertIn("if (hot_prepared) {", body)
        self.assertLess(body.index("if (hot_prepared) {"),
                        body.index("command <= A7R3_LUT_CATALOG_HOT_SEL + staging_count"))
        # SEL+32 == COMMIT and SEL+33 == ABORT for 32+ looks: the two commands
        # must only be interpreted as SEL while nothing is prepared.
        self.assertIn("if (staging_count >= 33u && looks_like_adjust) {", body)
        self.assertIn("if (staged_n != staging_count)", body)
        self.assertIn("a7r3_lut_adjust_valid(a7r3_lut_unpack_adjust(arg))", body)
        # strength10 is 5 bits at 24..28, so value 16..20 legitimately sets
        # bit 28.  Only the top three bits (29..31) are reserved.
        self.assertNotIn("arg >> 28", body)
        self.assertEqual(body.count("arg >> 29"), 2)
        # BEGIN+count overlaps SEL+0 (0x240) for every count <= 64.  An active
        # staging session must never re-enter the BEGIN parser; SEL+0 for
        # count=1..63 previously returned -16.
        self.assertIn("if (!hot_staging) {", body)
        self.assertLess(body.index("if (!hot_staging) {"),
                        body.index("if (command >= A7R3_LUT_CATALOG_HOT_SEL"))
        self.assertNotIn("command > A7R3_LUT_CATALOG_HOT_BEGIN &&", body)
        self.assertNotIn("staging_count == A7R3_LUT_VISIBLE_LOOKS", body)

    def test_entry_fb_open_failure_cleans_live_marker_and_partial_fb(self):
        worker = ENTRY.split("static void *port_worker", 1)[1].split(
            "for (;;)", 1)[0]
        self.assertIn('abort_init(&live, "fb_open")', worker)
        opened = worker.index("a7r3_fb_open()")
        self.assertLess(worker.index("live |= A7R3A_LIFE_FB_OPEN;", opened),
                        worker.index('abort_init(&live, "fb_open")', opened))

    def test_fl4_real_patch_requires_safe_writer(self):
        self.assertIn("if (!fn_probe_kernel_write)", FL4)
        self.assertIn("#ifndef FL4_DRYRUN", FL4)

    def test_all_fl4_controls_require_cap_sys_admin(self):
        control = FL4.split("static long control(", 1)[1].split("long fl4_write_hook(", 1)[0]
        gate = control.index("if (!fn_capable || !fn_capable(21))")
        first_command = control.index("if (fd == A7R3_LUT_FD_LOAD")
        self.assertLess(gate, first_command)

    def test_bulb_switch_rolls_back_on_write_or_readback_failure(self):
        body = FL4.split("static int do_bulb14_switch", 1)[1].split("static int bulb14_apply", 1)[0]
        self.assertIn("bulb14_write_words(job->on) != 0", body)
        self.assertIn("bulb14_write_words(prev)", body)
        self.assertIn("bulb14_state = prev;", body)
        self.assertIn("prev ? bulb14_patch : bulb14_orig", body)

    def test_site_cache_maintenance_is_broadcast_before_stop_machine_releases(self):
        clean = FL4.split("static void clean_patch_dcache", 1)[1].split("typedef struct", 1)[0]
        self.assertIn("clean_range((unsigned long)sites[i].address", clean)
        self.assertIn("invalidate_instructions_is();", clean)
        self.assertIn("mcr p15, 0, %0, c7, c1, 0", FL4)

    def test_all_five_sites_are_gated_before_any_write(self):
        body = FL4.split("static int do_patch_all", 1)[1].split(
            "static void invalidate_instructions", 1)[0]
        gate = body.index("if (n != SITE_COUNT)")
        first_write = body.index("safe_write((void *)sites[i].address, sites[i].patch")
        self.assertLess(gate, first_write)
        self.assertIn("refusing to touch any site", body)

    def test_syscall_table_write_flushes_line_on_every_cpu(self):
        self.assertIn("static void publish_syscall_slot(void)", FL4)
        self.assertIn("clean_dcache_line_is", FL4)
        init = FL4.split("int init_module", 1)[1]
        self.assertIn("publish_syscall_slot();", init)
        self.assertIn("mcr p15, 0, %0, c7, c14, 1", FL4)

    def test_risky_hooks_keep_opt_in_while_scopes_fail_closed_by_default_mode(self):
        self.assertIn('a7r3_log_str("SDK_PB_SKIPPED_DEFAULT\\n");', ENTRY)
        self.assertIn('a7r3_log_str("SDK_SFX_SKIPPED_DEFAULT\\n");', ENTRY)
        # V2.10 scopes install read-only mappings so their key/touch route is
        # live, but both default to OFF and a failed install only disables the
        # scope itself (never aborts the other modules).
        self.assertNotIn('a7r3_file_exists("/tmp_bt/addon_pbwave")', ENTRY)
        self.assertIn('a7r3_log_hex("SDK_PBWAVE_DISABLED="', ENTRY)
        self.assertIn('a7r3_log_hex("SDK_LVWAVE_DISABLED="', ENTRY)
        self.assertIn("live &= ~A7R3A_LIFE_PB_WAVE;", ENTRY)
        self.assertIn("live &= ~A7R3A_LIFE_LV_WAVE;", ENTRY)
        self.assertIn(
            "a7r3_lv_wave_set_mode(0);",
            (ROOT / "local/modules/a7r3_native_tab7.c").read_text(encoding="utf-8"),
        )

    def test_fb_mappings_are_not_unmapped_after_the_ioctl_hook_ran(self):
        fb = (ROOT / "local" / "core" / "a7r3_fb.c").read_text(
            encoding="utf-8", errors="replace")
        close = fb.split("void a7r3_fb_close(void)", 1)[1].split(
            "void a7r3_fb_pack_frame", 1)[0]
        self.assertIn("g_ioctl_installed_once", close)
        self.assertIn("SDK_FB_CLOSE_KEEPMAP=1", close)

    def test_dual_hud_restores_live_records_before_unhooking_dtor(self):
        patches = (ROOT / "tools" / "port_patches.py").read_text(
            encoding="utf-8", errors="replace")
        self.assertIn("original W0", patches)
        self.assertIn("g_saved_recs[i].addr = NULL;", patches)
        self.assertIn("int slot_ok = 0;", patches)

    def test_pb_focus_never_claims_the_foreign_disp_type_got(self):
        patches = (ROOT / "tools" / "port_patches.py").read_text(
            encoding="utf-8", errors="replace")
        self.assertIn("volatile unsigned long *disp_type_slot = (volatile unsigned long *)0;", patches)
        self.assertIn("g_orig_get_disp_type_got = 0;", patches)

    def test_pb_focus_validates_heappointers_and_target_slots(self):
        patches = (ROOT / "tools" / "port_patches.py").read_text(
            encoding="utf-8", errors="replace")
        self.assertIn("a7r3_pm_readable((const void *)(uintptr_t)exif_va, exif_sz)", patches)
        self.assertIn("SDK_PB_SENDCB_MISMATCH=", patches)
        self.assertIn("SDK_PB_PLAY_MISMATCH=", patches)
        self.assertIn("SDK_PB_VPTR_RO", patches)

    def test_shutter_sfx_matches_dmm_close_free_mangled_argument_count(self):
        patches = (ROOT / "tools" / "port_patches.py").read_text(
            encoding="utf-8", errors="replace")
        self.assertIn("uint16_t unit_handle, uint16_t opt);", patches)
        self.assertIn("uint16_t opt1, uint16_t opt2);", patches)
        self.assertIn("g_dmm_close(dmm, resp, g_dmm_handle, 0u);", patches)
        self.assertIn("g_dmm_free(dmm, resp, g_dmm_handle, 0u, 0u);", patches)
        self.assertIn("SDK_SFX_THREAD_NOT_STARTED", patches)

    def test_staple_has_no_raw_store_fallback(self):
        self.assertNotIn("volatile unsigned char *dst =", STAPLE)
        self.assertIn("if (a7r3_staple_pw == 0)", STAPLE)

    def test_teardown_does_not_depend_on_old_addon_new_gate(self):
        self.assertNotIn("GATE_NEW", ENTRY)
        self.assertNotIn("new_features", ENTRY)
        self.assertIn("retire_modules(&live);", ENTRY)


if __name__ == "__main__":
    unittest.main()
