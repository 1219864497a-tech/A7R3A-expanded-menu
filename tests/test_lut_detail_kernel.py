"""P0-1 kernel side: ABI3 LUT Detail, CS takeover and the new arm boundary.

This file is deliberately *not* a camera test.  It has two layers:

  * pure static assertions on kmod/fl4/fl4_abi.h and kmod/fl4/fl4.c, so the
    fail-closed ordering cannot silently regress on a machine without a
    cross compiler;
  * an optional host-side C harness.  It extracts the real Detail/CS block
    (state + functions) from fl4.c, links it against a small fake
    probe_kernel_read/write memory model and runs the actual C code for the
    default-disarmed, arm, apply, drift repair, partial-write, 16-failure-cap
    and disarm paths.  It needs a 32-bit-capable C compiler; the repo's
    zig is discovered via ZIG_EXE, PATH, .toolchain or the local uv cache and
    the tests are skipped when no compiler is available.

Run:
    python -B -m unittest tests.test_lut_detail_kernel -v
"""

from pathlib import Path
import os
import re
import shutil
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
FL4_PATH = ROOT / "kmod" / "fl4" / "fl4.c"
ABI_PATH = ROOT / "kmod" / "fl4" / "fl4_abi.h"

FL4 = FL4_PATH.read_text(encoding="utf-8", errors="replace")
ABI = ABI_PATH.read_text(encoding="utf-8", errors="replace")


def _macro_int(name):
    m = re.search(r"^#define\s+" + re.escape(name) + r"\s+([^\s/]+)", ABI, re.M)
    if not m:
        raise AssertionError("macro %s not found in fl4_abi.h" % name)
    return int(m.group(1).rstrip("uUlL"), 0)


def _macro_text(name):
    m = re.search(r"^#define\s+" + re.escape(name) + r"\s+([^\s/]+)", ABI, re.M)
    if not m:
        raise AssertionError("macro %s not found in fl4_abi.h" % name)
    return m.group(1)


def fn_text(signature):
    """The whole definition of a top-level C function (no forward decls)."""
    i = FL4.index(signature + "\n{")
    j = FL4.index("\n}\n", i)
    return FL4[i:j + 3]


def detail_case_text():
    i = FL4.index("    case A7R3_LUT_FD_DETAIL:")
    j = FL4.index("    case A7R3_LUT_FD_STAT:", i)
    return FL4[i:j]


def publish_text():
    return fn_text("static int publish_locked(uint32_t sel, uint32_t mask)")


def reassert_locked_text():
    return fn_text("static void detail_reassert_locked(uint32_t observed_gen)")


def reassert_text():
    return fn_text("static void detail_reassert(uint32_t observed_gen)")


# --------------------------------------------------------------------------
# Python mirror of the donor's inline helpers.  Kept independent of the C
# text; the static checks below and the optional C harness tie the two back
# together (the C harness executes the real header helpers).
# --------------------------------------------------------------------------
def py_pack(level, mode, vh, bw, limit, crisp, hi):
    return (
        ((level + 7) & 0x0F)
        | ((mode & 0x0F) << 4)
        | (((vh + 2) & 0x0F) << 8)
        | ((bw & 0x0F) << 12)
        | ((limit & 0x0F) << 16)
        | ((crisp & 0x0F) << 20)
        | ((hi & 0x0F) << 24)
    )


def py_valid(bits):
    return (
        not (bits & 0xF0000000)
        and (bits & 0x0F) <= 14
        and ((bits >> 4) & 0x0F) <= 1
        and ((bits >> 8) & 0x0F) <= 4
        and ((bits >> 12) & 0x0F) <= 4
        and ((bits >> 16) & 0x0F) <= 7
        and ((bits >> 20) & 0x0F) <= 7
        and ((bits >> 24) & 0x0F) <= 4
    )


def py_unpack(bits):
    return (
        (bits & 0x0F) - 7,
        (bits >> 4) & 0x0F,
        ((bits >> 8) & 0x0F) - 2,
        (bits >> 12) & 0x0F,
        (bits >> 16) & 0x0F,
        (bits >> 20) & 0x0F,
        (bits >> 24) & 0x0F,
    )


class TestDetailABI(unittest.TestCase):
    def test_abi_version_is_3(self):
        self.assertEqual(_macro_int("A7R3_FL4_ABI_VERSION"), 3)
        self.assertIn("3 = LUT Detail transport", ABI)
        # The ABI query handler still only returns the version word.
        ctl = fn_text("static long control(unsigned int fd, const void *buf, unsigned long count)")
        self.assertIn("case A7R3_LUT_FD_ABI:\n        return (long)A7R3_FL4_ABI_VERSION;", ctl)

    def test_detail_command_constants(self):
        self.assertEqual(_macro_int("A7R3_LUT_FD_DETAIL"), 0x7E61)
        self.assertEqual(_macro_int("A7R3_DETAIL_CMD_SET"), 0)
        self.assertEqual(_macro_int("A7R3_DETAIL_CMD_QUERY"), 1)
        self.assertEqual(_macro_int("A7R3_DETAIL_CMD_RESET"), 2)
        self.assertEqual(_macro_int("A7R3_DETAIL_CMD_ARM"), 3)
        self.assertEqual(_macro_int("A7R3_DETAIL_CMD_DISARM"), 4)
        # Dead constant removed: FD_MASK still only accepts 0..15 and the
        # detail path does not consume an extra mask bit.
        self.assertNotIn("A7R3_LUT_MASK_DETAIL", ABI)
        self.assertIn("if (count > 15u)\n            return -22;\n        mask = (uint32_t)count;", FL4)

    def test_existing_command_ids_are_unchanged(self):
        want = {
            "A7R3_LUT_FD_SEL": 0x7E57,
            "A7R3_LUT_FD_MASK": 0x7E58,
            "A7R3_LUT_FD_STAT": 0x7E59,
            "A7R3_LUT_FD_ADJ": 0x7E5A,
            "A7R3_LUT_FD_TONE": 0x7E5B,
            "A7R3_LUT_FD_LOAD": 0x7E5C,
            "A7R3_LUT_FD_APPLY": 0x7E5D,
            "A7R3_LUT_FD_CATALOG": 0x7E5E,
            "A7R3_LUT_FD_ABI": 0x7E5F,
            "A7R3_LUT_FD_BULB14": 0x7E60,
            "A7R3_LUT_FD_STAPLE": 0x7E63,
        }
        for name, value in want.items():
            self.assertEqual(_macro_int(name), value, name)
        # DETAIL is inside the range the write hook forwards to control().
        self.assertTrue(0x7E57 <= _macro_int("A7R3_LUT_FD_DETAIL") <= 0x7E63)
        hook = fn_text("long fl4_write_hook(unsigned int fd, const void *buf, unsigned long count)")
        self.assertIn("if (fd < A7R3_LUT_FD_SEL || (fd > A7R3_LUT_FD_STAPLE && fd != A7R3_LUT_FD_ABI))", hook)

    def test_legacy_packet_and_adjust_layout_asserts_kept(self):
        for token in (
            '_Static_assert(sizeof(A7r3LookSlotPacket) == 2048, "slot packet size");',
            '_Static_assert(offsetof(A7r3LookSlotPacket, coef) == 26, "slot coef offset");',
            '_Static_assert(offsetof(A7r3LookSlotPacket, gamma96) == 44, "slot gamma offset");',
            '_Static_assert(offsetof(A7r3LookSlotPacket, grid1620) == 428, "slot grid offset");',
            '_Static_assert(sizeof(A7r3LookAdjust) == 6, "adjust layout");',
            '_Static_assert(sizeof(A7r3Detail) == 7, "detail layout");',
            '_Static_assert(offsetof(A7r3LiveSnapshot, detail) == 460, "snapshot detail offset");',
            '_Static_assert(sizeof(A7r3LiveSnapshot) == 468, "snapshot size");',
        ):
            self.assertIn(token, ABI)
        self.assertEqual(_macro_int("A7R3_LUT_STRENGTH_MAX"), 20)

    def test_detail_layout_and_helper_names_are_donor_exact(self):
        self.assertRegex(
            ABI,
            r"typedef struct \{\s*int8_t\s+level;[^\n]*\n\s*uint8_t\s+mode;[^\n]*\n"
            r"\s*int8_t\s+vh;[^\n]*\n\s*uint8_t\s+bw;[^\n]*\n\s*uint8_t\s+limit;[^\n]*\n"
            r"\s*uint8_t\s+crisp;[^\n]*\n\s*uint8_t\s+hi;[^\n]*\n\} A7r3Detail;",
        )
        for sig in (
            "static inline uint32_t a7r3_lut_pack_detail(A7r3Detail d)",
            "static inline int a7r3_lut_detail_valid(uint32_t bits)",
            "static inline A7r3Detail a7r3_lut_unpack_detail(uint32_t bits)",
            "static inline A7r3Detail a7r3_lut_detail_default(void)",
        ):
            self.assertIn(sig, ABI)

    def test_pack_layout_matches_donor_examples(self):
        # v2.4.4 default: -7 / Auto / VH 0 / Type1 / Limit 0 / Crisp 0 / Hi 0.
        self.assertEqual(py_pack(-7, 0, 0, 0, 0, 0, 0), 0x00000200)
        self.assertEqual(py_unpack(0x00000200), (-7, 0, 0, 0, 0, 0, 0))
        # Older v2.4.1 examples remain valid words (pack layout probes).
        self.assertEqual(py_pack(-7, 1, 0, 2, 0, 0, 0), 0x00002210)
        self.assertEqual(py_unpack(0x00002210), (-7, 1, 0, 2, 0, 0, 0))
        # The C text must also contain the donor nibble shifts, low -> high.
        pack = ABI[ABI.index("static inline uint32_t a7r3_lut_pack_detail"):]
        pack = pack[:pack.index("\n}\n")]
        self.assertIn("((uint32_t)(d.level + 7) & 0x0fu)", pack)
        self.assertIn("(((uint32_t)d.mode & 0x0fu) << 4)", pack)
        self.assertIn("(((uint32_t)(d.vh + 2) & 0x0fu) << 8)", pack)
        self.assertIn("(((uint32_t)d.bw & 0x0fu) << 12)", pack)
        self.assertIn("(((uint32_t)d.limit & 0x0fu) << 16)", pack)
        self.assertIn("(((uint32_t)d.crisp & 0x0fu) << 20)", pack)
        self.assertIn("(((uint32_t)d.hi & 0x0fu) << 24)", pack)

    def test_detail_helper_bodies_are_donor_identical(self):
        donor = Path(r"D:\opencode\elser3a\A7R3A-customized\expanded-menu\kmod\fl4\fl4_abi.h")
        if not donor.exists():
            self.skipTest("donor tree not present on this machine")
        dtext = donor.read_text(encoding="utf-8", errors="replace")

        def grab(text, sig):
            i = text.index(sig)
            return text[i:text.index("\n}\n", i) + 3]

        self.assertIn("static inline uint32_t a7r3_lut_pack_detail", ABI)
        for sig in (
            "static inline uint32_t a7r3_lut_pack_detail",
            "static inline int a7r3_lut_detail_valid",
            "static inline A7r3Detail a7r3_lut_unpack_detail",
            "static inline A7r3Detail a7r3_lut_detail_default",
        ):
            # Ignore nothing: if fl4_abi.h is edited the test forces a review.
            self.assertEqual(grab(ABI, sig), grab(dtext, sig), sig)

    def test_kernel_default_matches_v244_donor_default_and_reset(self):
        d = ABI[ABI.index("static inline A7r3Detail a7r3_lut_detail_default"):]
        d = d[:d.index("\n}\n")]
        self.assertIn("A7r3Detail d = { -7, 0, 0, 0, 0, 0, 0 };", d)
        self.assertNotIn("{ 0, 0, 0, 2, 7, 0, 0 }", d)
        # The kernel's static Detail state starts at the same v2.4.4 tuple.
        self.assertIn("static A7r3Detail detail = { -7, 0, 0, 0, 0, 0, 0 };", FL4)
        case = detail_case_text()
        self.assertIn("next_detail = a7r3_lut_detail_default();", case)

    def test_snapshot_detail_is_an_additive_tail(self):
        snap = ABI[ABI.index("typedef struct {\n    uint32_t generation;"):]
        snap = snap[:snap.index("} A7r3LiveSnapshot;")]
        self.assertIn("A7r3Detail detail;", snap)
        # appended after grid; all older fields keep their names/order.
        self.assertLess(snap.index("const uint32_t *grid;"), snap.index("A7r3Detail detail;"))
        pub = publish_text()
        self.assertIn("out->detail = detail;", pub)


class TestDetailPackingModel(unittest.TestCase):
    def test_python_pack_roundtrip_all_valid_values(self):
        count = 0
        for level in range(-7, 8):
            for mode in range(0, 2):
                for vh in range(-2, 3):
                    for bw in range(0, 5):
                        for limit in range(0, 8):
                            for crisp in range(0, 8):
                                for hi in range(0, 5):
                                    bits = py_pack(level, mode, vh, bw, limit, crisp, hi)
                                    self.assertTrue(py_valid(bits))
                                    self.assertEqual((bits & 0xF0000000), 0)
                                    self.assertEqual(py_unpack(bits), (level, mode, vh, bw, limit, crisp, hi))
                                    count += 1
        self.assertEqual(count, 15 * 2 * 5 * 5 * 8 * 8 * 5)

    def test_out_of_range_nibbles_are_rejected(self):
        good = 0x00002210
        self.assertFalse(py_valid(good | 0x10000000))     # top nibble must be 0
        self.assertFalse(py_valid(good | 0xF0000000))
        self.assertFalse(py_valid((good & ~0xF) | 15))    # level nibble 0..14
        self.assertFalse(py_valid((good & ~0xF0) | (2 << 4)))   # mode 0..1
        self.assertFalse(py_valid((good & ~0xF00) | (5 << 8)))  # vh 0..4
        self.assertFalse(py_valid((good & ~0xF000) | (5 << 12)))  # bw 0..4
        self.assertFalse(py_valid(good | (8 << 16)))      # limit 0..7
        self.assertFalse(py_valid(good | (8 << 20)))      # crisp 0..7
        self.assertFalse(py_valid(good | (5 << 24)))      # hi 0..4
        for field, cap, shift in (("level", 14, 0), ("mode", 1, 4), ("vh", 4, 8),
                                  ("bw", 4, 12), ("limit", 7, 16), ("crisp", 7, 20),
                                  ("hi", 4, 24)):
            bits = (good & ~(0xF << shift)) | (cap << shift)
            self.assertTrue(py_valid(bits), field)
            bits = (good & ~(0xF << shift)) | ((cap + 1) << shift)
            self.assertFalse(py_valid(bits), field)
        self.assertTrue(py_valid(py_pack(7, 1, 2, 4, 7, 7, 4)))


class TestDetailSafetySource(unittest.TestCase):
    """Fail-closed contract of the locally added arm boundary (not in donor)."""

    def test_default_armed_state_is_bss_zero(self):
        self.assertRegex(FL4, r"\nstatic int detail_armed;\n")
        self.assertNotRegex(FL4, r"static int detail_armed\s*=\s*[1-9]")
        self.assertIn("FL4 starts DISARMED", ABI)

    def test_only_detail_arm_releases_the_armed_flag(self):
        self.assertEqual(FL4.count("detail_armed = 1;"), 1)
        arm = fn_text("static int detail_arm(void)")
        self.assertIn("detail_armed = 1;", arm)
        # ... and only after both signature probes have succeeded.
        gate = arm.index("if (!detail_supported || !cs_supported)")
        set_one = arm.index("detail_armed = 1;")
        self.assertLess(gate, set_one)
        self.assertIn("detail_supported = detail_probe_support();", arm[:set_one])
        self.assertIn("cs_supported = cs_probe_support();", arm[:set_one])
        self.assertLess(arm.index("detail_supported = detail_probe_support();"), gate)
        self.assertLess(arm.index("cs_supported = cs_probe_support();"), gate)
        self.assertIn("rc = -95;", arm[gate:set_one])
        # ARM also takes the owner lock before probing / setting armed.
        self.assertLess(arm.index("detail_lock_acquire()"), gate)
        # No other function/command may set it.
        for sig in ("static long control(unsigned int fd, const void *buf, unsigned long count)",
                    "static int publish_locked(uint32_t sel, uint32_t mask)",
                    "static void detail_reassert(uint32_t observed_gen)",
                    "static void detail_reassert_locked(uint32_t observed_gen)",
                    "static int detail_disarm(void)"):
            self.assertNotIn("detail_armed = 1;", fn_text(sig), sig)
        init = FL4[FL4.index("int init_module(void)"):]
        self.assertNotIn("detail_armed = 1;", init)

    def test_init_never_auto_arms(self):
        init = FL4[FL4.index("int init_module(void)"):]
        self.assertIn("detail_probe_support()", init)
        self.assertIn("cs_probe_support()", init)
        self.assertIn("detail_armed = 0;", init)
        self.assertNotIn("detail_arm()", init)
        self.assertNotIn("detail_armed = 1", init)

    def test_arm_never_writes_pp_cs_or_publishes(self):
        arm = fn_text("static int detail_arm(void)")
        for forbidden in ("safe_write(", "detail_apply_state", "detail_restore_state",
                          "publish(", "generation = "):
            self.assertNotIn(forbidden, arm)
        # Probes are read-only: detail_probe_support/cs_probe_support only read.
        for sig in ("static int detail_probe_support(void)", "static int cs_probe_support(void)"):
            body = fn_text(sig)
            self.assertNotIn("safe_write", body)
            self.assertNotIn("fn_probe_kernel_write(", body)
        self.assertIn("ARM itself\n * never writes PP/CS", ABI)

    def test_disarm_restores_before_clearing_armed(self):
        disarm = fn_text("static int detail_disarm(void)")
        lock = disarm.index("if (!detail_lock_acquire())")
        self.assertIn("return -11;", disarm[lock:lock + 80])
        restore_call = disarm.index("rc = detail_restore_state();")
        clear = disarm.index("detail_armed = 0;")
        fail_gate = disarm.index("if (rc != 0 || detail_override_active || cs_active) {")
        self.assertLess(lock, restore_call)
        self.assertLess(restore_call, clear)
        self.assertLess(restore_call, fail_gate)
        self.assertLess(fail_gate, clear)
        self.assertIn("return -5;", disarm[fail_gate:clear])
        # The failure path drops the lock and returns before armed is cleared.
        fail_ret = disarm.index("return -5;", fail_gate)
        self.assertIn("detail_unlock();", disarm[fail_gate:fail_ret])
        self.assertLess(fail_ret, clear)
        # armed is cleared only while still holding the lock, then unlock.
        self.assertLess(clear, disarm.index("detail_unlock();", clear))
        self.assertLess(clear, disarm.index("return 0;", clear))
        # With nothing overridden, DISARM does not write.
        self.assertIn("if (!detail_armed)\n        return 0;", disarm)

    def test_control_refuses_set_query_reset_before_arming(self):
        case = detail_case_text()
        armed_gate = case.index("if (!detail_armed)\n            return -13;")
        for sig in ("if (count == A7R3_DETAIL_CMD_QUERY)",
                    "if (count == A7R3_DETAIL_CMD_SET)",
                    "if (count == A7R3_DETAIL_CMD_RESET)",
                    "a7r3_lut_pack_detail(detail)",
                    "a7r3_lut_detail_valid(packed)",
                    "next_detail = "):
            self.assertGreater(case.index(sig), armed_gate, sig)
        # ARM/DISARM are handled before the disarmed refusal.
        self.assertLess(case.index("if (count == A7R3_DETAIL_CMD_ARM)"), armed_gate)
        self.assertLess(case.index("if (count == A7R3_DETAIL_CMD_DISARM)"), armed_gate)
        # The refusal comes before the first break/publish path of the case.
        self.assertLess(armed_gate, case.index("break;"))
        # Unknown ops while armed fall through to -22 (never a bare accept).
        tail = case[case.index("if (count == A7R3_DETAIL_CMD_RESET)"):]
        self.assertIn("return -22;", tail)

    def test_set_word_is_range_checked_before_unpack(self):
        case = detail_case_text()
        v = case.index("if (!a7r3_lut_detail_valid(packed))")
        u = case.index("next_detail = a7r3_lut_unpack_detail(packed);")
        self.assertLess(v, u)
        self.assertIn("return -22;", case[v:u])

    def test_detail_commands_keep_admin_and_staging_gates(self):
        ctl = fn_text("static long control(unsigned int fd, const void *buf, unsigned long count)")
        gate = ctl.index("if (!fn_capable || !fn_capable(21))")
        self.assertLess(gate, ctl.index("case A7R3_LUT_FD_DETAIL:"))
        self.assertLess(gate, ctl.index("if (fd == A7R3_LUT_FD_LOAD"))
        staging = ctl.index("if (hot_staging && fd != A7R3_LUT_FD_STAT)")
        self.assertLess(staging, ctl.index("case A7R3_LUT_FD_DETAIL:"))
        self.assertLess(staging, ctl.index("switch (fd)"))
        # The ARM/DISARM branch must not return before the gates: it sits in
        # the switch, not in an early fd==... block at the top of control().
        self.assertNotIn("A7R3_LUT_FD_DETAIL", ctl[:ctl.index("switch (fd)")])

    def test_abi_query_is_version_only_and_does_not_publish(self):
        ctl = fn_text("static long control(unsigned int fd, const void *buf, unsigned long count)")
        i = ctl.index("case A7R3_LUT_FD_ABI:")
        j = ctl.index("case A7R3_LUT_FD_APPLY:", i)
        self.assertIn("return (long)A7R3_FL4_ABI_VERSION;", ctl[i:j])
        self.assertNotIn("detail", ctl[i:j])
        self.assertNotIn("publish", ctl[i:j])

    def test_set_only_stores_detail_after_all_checks_and_publishes(self):
        ctl = fn_text("static long control(unsigned int fd, const void *buf, unsigned long count)")
        tail = ctl[ctl.index("if (!a7r3_lut_adjust_valid(next))"):]
        lock = tail.index("if (!detail_lock_acquire())")
        self.assertIn("return -11;", tail[lock:lock + 80])
        assign = tail.index("detail = next_detail;")
        pub = tail.index("prc = publish_locked(sel, mask);")
        unlock = tail.index("detail_unlock();")
        self.assertLess(tail.index("if (generation == UINT32_MAX)"), lock)
        self.assertLess(lock, assign)
        self.assertLess(assign, pub)
        self.assertLess(pub, unlock)
        self.assertIn("if (detail_explicit)\n        return (long)prc;\n    return 0;", tail[unlock:])
        case = detail_case_text()
        self.assertEqual(case.count("detail_explicit = 1;"), 2)
        # QUERY returns directly and never reaches the publish tail.
        case = detail_case_text()
        qi = case.index("if (count == A7R3_DETAIL_CMD_QUERY)")
        self.assertIn("return (long)a7r3_lut_pack_detail(detail);", case[qi:qi + 130])

    def test_publish_only_touches_detail_when_armed(self):
        pub = publish_text()
        i = pub.index("if (detail_armed) {")
        j = pub.index("dmb_ish();", i)
        gated = pub[i:j]
        self.assertIn("if (sel == 0u)\n            detail_rc = detail_restore_state();", gated)
        self.assertIn("detail_rc = detail_apply_state(&detail);", gated)
        before = pub[:i]
        self.assertNotIn("detail_apply_state", before)
        self.assertNotIn("detail_restore_state", before)
        self.assertIn("else if (detail_supported)", gated)
        # A disarmed publish can still export the value in the snapshot, but
        # no code after the gate may call a write helper.
        after = pub[j:]
        self.assertNotIn("detail_apply_state", after)
        self.assertNotIn("detail_restore_state", after)
        self.assertIn("out->detail = detail;", pub[:i])
        self.assertIn("int detail_rc = 0;", pub[:i])
        self.assertIn("generation = next;\n    return detail_rc;", pub)

    def test_hot_path_hooks_match_donor_periods(self):
        coord = fn_text("void fl4_coord_apply(uint32_t c, uint32_t b)")
        self.assertIn("if (detail_armed && live.sel && ((++reassert_tick & 1u) == 0u))", coord)
        self.assertIn("detail_reassert(live.generation);", coord)
        gamma = fn_text("static void gamma_copy(uint32_t *dest, const uint32_t *native, int is_photo, int hook)")
        self.assertIn("if (is_photo || ((++gamma_tick & 15u) == 0u))", gamma)
        self.assertIn("detail_reassert(live.generation);", gamma)
        self.assertIn("if (detail_armed && live.sel) {", gamma)
        # preview uses is_photo=0, photo A and B use is_photo=1 -> every call
        self.assertIn("fl4_gamma_preview(uint32_t *dest, const uint32_t *native)\n{\n    gamma_copy(dest, native, 0,", FL4)
        self.assertIn("fl4_gamma_photo_a(uint32_t *dest, const uint32_t *native)\n{\n    gamma_copy(dest, native, 1,", FL4)
        self.assertIn("fl4_gamma_photo_b(uint32_t *dest, const uint32_t *native)\n{\n    gamma_copy(dest, native, 1,", FL4)
        # no direct detail write in any hook body (only detail_reassert)
        for sig in ("void fl4_coord_apply(uint32_t c, uint32_t b)",
                    "static void gamma_copy(uint32_t *dest, const uint32_t *native, int is_photo, int hook)",
                    "void fl4_gamma_preview(uint32_t *dest, const uint32_t *native)",
                    "void fl4_gamma_photo_a(uint32_t *dest, const uint32_t *native)",
                    "void fl4_gamma_photo_b(uint32_t *dest, const uint32_t *native)"):
            body = fn_text(sig)
            self.assertNotIn("detail_apply_state", body)
            self.assertNotIn("detail_restore_state", body)

    def test_reassert_is_a_noop_unless_armed(self):
        # Hook wrapper: fast armed check, non-blocking try-lock, locked body,
        # unlock.  No waiting loop on the hook side.
        wrapper = reassert_text()
        self.assertIn("if (!detail_armed)\n        return;", wrapper)
        self.assertIn("if (!detail_trylock())\n        return;", wrapper)
        self.assertIn("detail_reassert_locked(observed_gen);", wrapper)
        self.assertIn("detail_unlock();", wrapper)
        self.assertLess(wrapper.index("if (!detail_armed)"), wrapper.index("detail_trylock"))
        self.assertLess(wrapper.index("detail_trylock"), wrapper.index("detail_reassert_locked"))
        self.assertLess(wrapper.index("detail_reassert_locked"), wrapper.index("detail_unlock"))
        self.assertNotIn("while", wrapper)
        self.assertNotIn("detail_lock_acquire", wrapper)

        body = reassert_locked_text()
        first_check = body.index("if (!detail_armed)\n        return;")
        first_write = body.index("detail_apply_state(&detail)")
        self.assertLess(first_check, first_write)
        # it must be the first statement after the declarations
        decl_end = body.index("int rc;\n") + len("int rc;\n")
        self.assertEqual(body[decl_end:body.index("if (load_busy", decl_end)].strip(),
                         "if (!detail_armed)\n        return;")
        self.assertLess(first_check, body.index("detail_read_at("))
        self.assertLess(first_check, body.index("cs_read2("))

    def test_reassert_guards_generation_load_busy_and_read_failures(self):
        body = reassert_locked_text()
        self.assertGreaterEqual(body.count("if (load_busy || generation != observed_gen)"), 2)
        self.assertLess(body.index("if (load_busy || generation != observed_gen)"), body.index("if (detail_override_active)"))
        self.assertGreater(body.rindex("if (load_busy || generation != observed_gen)"), body.index("if (!pp_drift && !cs_drift)"))
        self.assertIn("if (read_bad)\n        return;", body)
        self.assertLess(body.index("if (read_bad)"), body.index("detail_apply_state(&detail)"))
        # read failure is not a drift: only the read_bad flag is set
        for addr in ("A7CAM_DETAIL_STATE", "A7CAM_DETAIL_COPY_B"):
            self.assertIn("detail_read_at(" + addr + ", cur) != 0", body)
        self.assertIn("if (cs_read2(cs) != 0)", body)
        self.assertIn("else if (cs[0] || cs[1])", body)

    def test_reassert_failure_cap_is_16_and_resets_on_success(self):
        body = reassert_locked_text()
        self.assertIn("if (detail_reassert_fail >= 16u)", body)
        self.assertLess(body.index("if (detail_reassert_fail >= 16u)"), body.index("detail_read_at("))
        self.assertGreaterEqual(body.count("detail_reassert_fail = 0;"), 2)
        self.assertGreaterEqual(body.count("detail_reassert_fail++;"), 2)
        self.assertIn("if (rc == 0)\n            detail_reassert_fail = 0;\n        else\n            detail_reassert_fail++;", body)
        self.assertIn("cs_reasserts++;", body)
        self.assertIn("detail_reasserts++;", body)

    def test_reassert_does_not_read_or_repair_copy_a(self):
        body = reassert_locked_text()
        self.assertNotIn("A7CAM_DETAIL_COPY_A", body)
        self.assertIn("A7CAM_DETAIL_COPY_B", body)
        restore = fn_text("static int detail_restore_state(void)")
        # COPY_A is still restored from its own pre-LUT baseline, never from
        # state/copyB (no "claim" that it is valid).
        self.assertIn("A7CAM_DETAIL_COPY_A, detail_saved_a", restore)
        self.assertNotIn("detail_saved_a[", body)

    def test_v244_latch_rearms_on_clean_restore_and_explicit_detail_success(self):
        # v2.4.3: a verified restore or explicit Detail SET/RESET clears the
        # 16-failure latch, so a transient failure does not disable drift
        # repair until the next cold boot.
        rs = fn_text("static int detail_restore_state(void)")
        ok_start = rs.index("if (a == 0 && b == 0 && c == 0) {")
        ok_end = rs.index("} else {", ok_start)
        ok_block = rs[ok_start:ok_end]
        self.assertIn("detail_override_active = 0;", ok_block)
        self.assertIn("detail_reassert_fail = 0;", ok_block)
        self.assertLess(ok_block.index("detail_override_active = 0;"),
                        ok_block.index("detail_reassert_fail = 0;"))
        self.assertEqual(rs.count("detail_reassert_fail = 0;"), 1)
        ctl = fn_text("static long control(unsigned int fd, const void *buf, unsigned long count)")
        tail = ctl[ctl.index("prc = publish_locked(sel, mask);"):]
        rearm = tail.index("if (detail_explicit && prc == 0)")
        self.assertIn("detail_reassert_fail = 0;", tail[rearm:rearm + 120])
        self.assertLess(tail.index("detail_unlock();"), rearm)
        self.assertLess(rearm, tail.index("if (detail_explicit)\n        return (long)prc;"))

    def test_apply_requires_armed_support_and_fault_safe_writer(self):
        body = fn_text("static int detail_apply_state(const A7r3Detail *d)")
        self.assertIn("if (!detail_armed || !detail_supported || !fn_probe_kernel_write)", body)
        first_write = body.index("safe_write(")
        self.assertLess(body.index("detail_armed"), first_write)
        self.assertLess(body.index("fn_probe_kernel_write"), first_write)

    def test_apply_reads_all_three_baselines_before_any_write(self):
        body = fn_text("static int detail_apply_state(const A7r3Detail *d)")
        read_a = body.index("detail_read_at(A7CAM_DETAIL_STATE, detail_saved_state)")
        read_b = body.index("detail_read_at(A7CAM_DETAIL_COPY_A, detail_saved_a)")
        read_c = body.index("detail_read_at(A7CAM_DETAIL_COPY_B, detail_saved_b)")
        ret = body.index("detail_saved_valid = 0;\n            return -5;")
        first_write = body.index("safe_write(")
        self.assertLess(max(read_a, read_b, read_c), ret)
        self.assertLess(ret, first_write)
        self.assertLess(body.index("detail_saved_valid = 1;"), first_write)
        # CS baseline is re-sampled on the inactive->active transition while
        # CS is not currently owned (never reuse a stale cs_saved_valid).
        self.assertIn("if (!cs_active) {\n            cs_saved_valid = 0;\n            if (cs_supported)\n                (void)cs_save_baseline();\n        }", body[:first_write])
        # never re-baseline while an override is active
        self.assertIn("if (!detail_override_active) {", body)

    def test_apply_marks_override_active_on_any_successful_channel_and_reports_partial_failure(self):
        body = fn_text("static int detail_apply_state(const A7r3Detail *d)")
        self.assertIn("if (a == 0 || b == 0 || c == 0)\n        detail_override_active = 1;", body)
        self.assertIn("if (a == 0 && b == 0 && c == 0 && cs_rc == 0) {", body)
        # CS half must not be silently skipped when CS is supported but its
        # baseline read failed (local hardening over donor).
        self.assertIn("else if (!cs_saved_valid)\n        cs_rc = -1;", body)
        self.assertIn("cs_rc = cs_zero_apply();", body)
        # partial write is not reported as success
        ok = body.index("if (a == 0 && b == 0 && c == 0 && cs_rc == 0)")
        self.assertIn("        return 0;", body[ok:ok + 400])
        # local additive rule: a fully verified explicit re-apply resets the
        # hot path's 16-consecutive-failure budget (so the feature recovers
        # after a transient failure when the user selects/SETs again).
        self.assertIn("detail_reassert_fail = 0;", body[ok:ok + 400])
        ret = body.index("return 0;", ok)
        self.assertLess(body.index("detail_reassert_fail = 0;", ok), ret)
        self.assertGreater(body.index("return -5;", ok), ret)

    def test_cs_zero_requires_baseline_and_tracks_partial_success(self):
        z = fn_text("static int cs_zero_apply(void)")
        self.assertIn("if (!cs_supported || !cs_saved_valid || !fn_probe_kernel_write)", z)
        self.assertIn("safe_write((void *)(uintptr_t)A7CAM_CS_SHARP_STATE, &z[0], 1u)", z)
        self.assertIn("safe_write((void *)(uintptr_t)A7CAM_CS_SHARP_SNAP_B, &z[1], 1u)", z)
        self.assertIn("if (a == 0 || b == 0)\n        cs_active = 1;", z)
        self.assertIn("if (a == 0 && b == 0)", z)
        self.assertIn("int a, b, was_active;", z)
        self.assertIn("was_active = cs_active;", z)
        self.assertLess(z.index("cs_active = 1;"), z.index("return 0;"))
        # cs_zero_writes only counts the fully successful write.
        self.assertGreater(z.index("if (a == 0 && b == 0)"), z.index("cs_active = 1;"))
        # Both writes failed when we owned nothing: drop the unused baseline.
        cleanup = z[z.index("if (!was_active && a != 0 && b != 0) {"):]
        self.assertIn("cs_active = 0;", cleanup)
        self.assertIn("cs_saved_valid = 0;", cleanup)

    def test_cs_restore_and_detail_restore_only_clear_on_full_success(self):
        csr = fn_text("static int cs_restore(void)")
        self.assertIn("if (!cs_active)\n        return 0;", csr)
        self.assertIn("if (!cs_saved_valid)\n        return -1;", csr)
        self.assertIn("if (a == 0 && b == 0) {\n        cs_active = 0;\n        cs_saved_valid = 0;\n        return 0;", csr)
        self.assertLess(csr.index("if (a == 0 && b == 0)"), csr.index("cs_active = 0;"))
        self.assertGreater(csr.rindex("return -1;"), csr.index("cs_active = 0;"))

        rs = fn_text("static int detail_restore_state(void)")
        self.assertIn("if (!detail_override_active && !cs_active) {\n        cs_saved_valid = 0;", rs)
        self.assertIn("return 0;", rs[rs.index("if (!detail_override_active && !cs_active) {"):])
        self.assertIn("cs_rc = cs_restore();", rs)
        self.assertLess(rs.index("cs_rc = cs_restore();"), rs.index("A7CAM_DETAIL_STATE, detail_saved_state"))
        # P1: missing saved baseline is fail-closed.  It must NOT clear
        # ownership or report success; detail_rc is -5 and active stays set.
        fail_start = rs.index("if (!detail_saved_valid) {")
        fail_end = rs.index("} else {", fail_start)
        fail_block = rs[fail_start:fail_end]
        self.assertIn("detail_rc = -5;", fail_block)
        self.assertNotIn("detail_override_active = 0", fail_block)
        self.assertNotIn("detail_saved_valid = 0", fail_block)
        # Only a fully verified three-channel write clears ownership.
        ok_start = rs.index("if (a == 0 && b == 0 && c == 0) {")
        ok_end = rs.index("} else {", ok_start)
        ok_block = rs[ok_start:ok_end]
        self.assertIn("detail_override_active = 0;", ok_block)
        self.assertIn("detail_saved_valid = 0;", ok_block)
        partial = rs[ok_end:]
        self.assertIn("detail_rc = -5;", partial[:150])
        self.assertIn("return rc;", rs)
        self.assertNotIn("return;\n", rs)       # never a void-style early success return
        self.assertIn("if (!cs_active)\n        cs_saved_valid = 0;", rs)
        # It restores from the saved baseline only (not from `detail`).
        self.assertNotIn("&detail", rs)
        self.assertIn("A7CAM_DETAIL_COPY_A, detail_saved_a", rs)

    def test_exact_a7r3a_fixed_addresses(self):
        for name, value in (
            ("A7CAM_DETAIL_STATE", "0x64611836u"),
            ("A7CAM_DETAIL_COPY_A", "(0x64326D70u + 0x1BEu)"),
            ("A7CAM_DETAIL_COPY_B", "(0x64334BB0u + 0x1BEu)"),
            ("A7CAM_CS_SHARP_STATE", "0x64611D5Au"),
            ("A7CAM_CS_SHARP_SNAP_B", "0x6419F262u"),
        ):
            self.assertRegex(FL4, r"#define\s+" + name + r"\s+" + re.escape(value) + r"\n")
        # signature probes: detail writer + 2 consumer packers, CS setter + packer
        dp = fn_text("static int detail_probe_support(void)")
        for addr in ("0x63bd1d40u", "0x638793f8u", "0x638be950u"):
            self.assertIn(addr, dp)
        cp = fn_text("static int cs_probe_support(void)")
        for addr in ("0x63bd24c8u", "0x63b72818u"):
            self.assertIn(addr, cp)
        # the live image must still be probed at ARM time, not only at init
        arm = fn_text("static int detail_arm(void)")
        self.assertIn("detail_probe_support()", arm)
        self.assertIn("cs_probe_support()", arm)

    def test_cs_signature_bytes_are_donor_exact(self):
        dp = fn_text("static int cs_probe_support(void)")
        for token in ("0x09,0x4a,0x08,0xb5,0x7a,0x44,0x01,0x7a",
                      "0x0e,0x4b,0x0f,0x4a,0x7b,0x44,0x9b,0x58"):
            self.assertIn(token, dp)
        dbody = fn_text("static int detail_probe_support(void)")
        for token in ("0x2d,0xe9,0xf0,0x4f,0xb9,0xb0,0xa5,0x4c,0x42,0x7a,0x7c,0x44",
                      "0x70,0xb5,0x0d,0x46,0xdf,0xf8,0x74,0x4d,0x16,0x46,0x7c,0x44",
                      "0x38,0xb5,0x04,0x46,0x0d,0x46,0xff,0xf7,0xf5,0xff,0x01,0x23"):
            self.assertIn(token, dbody)

    def test_never_touches_the_known_wrong_cs_copy(self):
        # The donor explicitly recorded that snapshot B + 0x6E2 is not the CS
        # value.  No code here may form that address or write it.
        self.assertNotRegex(FL4, r"safe_write\([^;]*0x6419F150")
        self.assertNotRegex(FL4, r"^\s*#define\s+\w+\s+0x6419F150", re.M)
        self.assertNotIn("A7CAM_CS_SHARP_STATE - 0x6E2", FL4)
        self.assertNotRegex(FL4, r"safe_write\([^;]*0x6E2")
        self.assertNotRegex(FL4, r"safe_write\([^;]*A7CAM_DETAIL_COPY_B\s*[-+]")
        # The only CS writes are the two exact channels.
        self.assertEqual(FL4.count("safe_write((void *)(uintptr_t)A7CAM_CS_SHARP_STATE"), 2)
        self.assertEqual(FL4.count("safe_write((void *)(uintptr_t)A7CAM_CS_SHARP_SNAP_B"), 2)

    def test_detail_probe_support_reads_but_never_writes(self):
        dp = fn_text("static int detail_probe_support(void)")
        self.assertNotIn("safe_write", dp)
        self.assertIn("detail_read_at(A7CAM_DETAIL_STATE, x)", dp)
        self.assertIn("detail_read_at(A7CAM_DETAIL_COPY_A, x)", dp)
        self.assertIn("detail_read_at(A7CAM_DETAIL_COPY_B, x)", dp)
        self.assertIn("return 1;", dp)

    def test_init_probes_at_boot_and_reports_armed_zero(self):
        init = FL4[FL4.index("int init_module(void)"):]
        self.assertIn('detail_supported = detail_probe_support();', init)
        self.assertIn('cs_supported = cs_probe_support();', init)
        self.assertIn('printk("a7r3_fl4: detail support=%d cs_support=%d armed=%d\\n"', init)
        self.assertLess(init.index("detail_probe_support()"), init.index("(void)publish_locked(0u, 15u);"))
        # init probes before the dry-run probe exits and before any av-cam patch
        self.assertLess(init.index("detail_probe_support()"), init.index("stop_machine(do_patch_all"))
        self.assertLess(init.index("detail_probe_support()"), init.index("if (!fn_probe_kernel_write)"))

    def test_stat_reports_armed_support_and_keeps_donor_diagnostics(self):
        stat = fn_text("static long control(unsigned int fd, const void *buf, unsigned long count)")
        stat = stat[stat.index("case A7R3_LUT_FD_STAT:"):]
        self.assertIn("detail armed=%d detail support=%d cs_support=%d ovr=%d cs_active=%d", stat)
        self.assertIn("a7r3_lut_pack_detail(detail)", stat)
        # donor diagnostics preserved verbatim
        for token in ("detail bits=%08x level=%d mode=%u vh=%d bw=%u limit=%u crisp=%u hi=%u ovr=%d sup=%d",
                      "detail raw state=%02x%02x%02x%02x%02x%02x%02x",
                      "cs raw state=%02x b=%02x saved_state=%02x saved_b=%02x zero_writes=%u reasserts=%u active=%d saved=%d detail_reasserts=%u reassert_fail=%u",
                      "cs unsupported support=%d active=%d"):
            self.assertIn(token, stat)
        # the legacy sampled line consumed by host/fl4_stat.py stays byte-identical
        self.assertIn('printk("a7r3_fl4: gen=%u sel=%u mask=%x str=%u cat=%u en=%d%d%d%d%d app=%u,%u byp=%u,%u pp=%u bulb=%d staple=%d hits=%u,%u\\n"', stat)
        # STAT performs no publish and returns before the common tail
        self.assertIn("return 0;\n    default:\n        return -22;", stat)

    def test_existing_features_remain_in_the_dispatcher(self):
        ctl = fn_text("static long control(unsigned int fd, const void *buf, unsigned long count)")
        for token in ("A7R3_LUT_FD_BULB14", "A7R3_LUT_FD_STAPLE", "A7R3_LUT_FD_LOAD",
                      "A7R3_LUT_FD_CATALOG", "A7R3_LUT_FD_APPLY", "A7R3_LUT_FD_SEL",
                      "A7R3_LUT_FD_ADJ", "A7R3_LUT_FD_TONE", "A7R3_LUT_FD_MASK",
                      "A7R3_LUT_FD_STAT", "A7R3_LUT_FD_ABI"):
            self.assertIn(token, ctl)
        # local hardening markers still present (not replaced by the donor file)
        for token in ("static volatile int bulb14_dirty;", "static volatile int staple_dirty;",
                      "static void publish_syscall_slot(void)", "A7R3A_FL4_PROBE_READ_ONLY_HARDENED",
                      "only %u/%u sites matched", "stay_loaded_if_touched"):
            self.assertIn(token, FL4)
        # hot catalog commit still publishes the new selection
        hot = fn_text("static long hot_catalog_control(unsigned long command, uint32_t arg)")
        self.assertIn("(void)publish_locked(hot_selection, snapshots[generation & 1u].mask);", hot)

    def test_new_block_never_names_flash_or_backup(self):
        block = detail_block_text()
        low = block.lower()
        for token in ("flash", "backup", "nflasha", "nflasha10"):
            self.assertNotIn(token, low)

    # ----------------------------------------------------------------
    # Review fixes: strict owner lock, fail-closed restore, error
    # propagation, CS baseline re-sampling.
    # ----------------------------------------------------------------
    def test_owner_lock_is_ldrex_strex_with_barriers_and_bounded_control_wait(self):
        self.assertIn("static volatile uint32_t detail_owner;", FL4)
        self.assertIn("#define DETAIL_LOCK_SPINS 1000000u", FL4)
        tryl = fn_text("static int detail_trylock(void)")
        self.assertIn("ldrex %0, [%2]\\n", tryl)
        self.assertIn("strex %1, %3, [%2]\\n", tryl)
        self.assertIn("clrex", tryl)
        self.assertIn("if (old || failed)\n        return 0;", tryl)
        self.assertIn("dmb_ish();", tryl)
        self.assertIn("return 1;", tryl)
        # acquire barrier comes after the successful store-exclusive
        self.assertLess(tryl.index("strex %1, %3, [%2]"), tryl.index("dmb_ish();"))

        acquire = fn_text("static int detail_lock_acquire(void)")
        self.assertIn("while (!detail_trylock()) {", acquire)
        self.assertIn("if (++spins >= DETAIL_LOCK_SPINS)\n            return 0;", acquire)
        self.assertIn('__asm__ volatile("yield" ::: "memory");', acquire)
        # bounded wait: it must not be an unbounded spin loop
        self.assertIn("return 0;", acquire)
        self.assertIn("return 1;", acquire)

        unlock = fn_text("static void detail_unlock(void)")
        first_dmb = unlock.index("dmb_ish();")
        store = unlock.index('"str %1, [%0]"')
        second_dmb = unlock.index("dmb_ish();", store)
        self.assertLess(first_dmb, store)        # release barrier before clearing
        self.assertLess(store, second_dmb)

    def test_every_detail_write_path_is_inside_the_owner_lock(self):
        # Hook entry is a non-blocking try-lock; the body unlock always runs.
        wrapper = reassert_text()
        self.assertIn("if (!detail_armed)\n        return;", wrapper)
        self.assertIn("if (!detail_trylock())\n        return;", wrapper)
        self.assertIn("detail_reassert_locked(observed_gen);\n    detail_unlock();", wrapper)
        self.assertNotIn("detail_lock_acquire", wrapper)   # hooks never wait

        # detail_apply_state(&detail) is reached only from publish_locked
        # (called with detail_owner held) and from the locked reassert body.
        pub = publish_text()
        rel = reassert_locked_text()
        call = "detail_apply_state(&detail)"
        self.assertEqual(pub.count(call), 1)
        self.assertEqual(rel.count(call), 1)
        self.assertEqual(FL4.count(call), pub.count(call) + rel.count(call))

        # detail_restore_state() is reached only from publish_locked or DISARM
        # (DISARM acquires detail_owner itself before calling it).
        disarm = fn_text("static int detail_disarm(void)")
        call = "detail_restore_state()"
        self.assertEqual(pub.count(call), 1)
        self.assertEqual(disarm.count(call), 1)
        self.assertEqual(FL4.count(call), pub.count(call) + disarm.count(call))
        self.assertLess(disarm.index("if (!detail_lock_acquire())"), disarm.index("rc = detail_restore_state();"))
        self.assertLess(disarm.index("rc = detail_restore_state();"),
                        disarm.index("detail_unlock();", disarm.index("rc = detail_restore_state();")))

        # CS zero/restore are only called from those already-locked callees.
        apply = fn_text("static int detail_apply_state(const A7r3Detail *d)")
        self.assertEqual(FL4.count("cs_zero_apply()"), apply.count("cs_zero_apply()") + rel.count("cs_zero_apply()"))
        self.assertEqual(apply.count("cs_zero_apply()"), 1)
        self.assertEqual(rel.count("cs_zero_apply()"), 1)
        rs = fn_text("static int detail_restore_state(void)")
        self.assertEqual(FL4.count("cs_restore()"), 1)
        self.assertIn("cs_restore()", rs)

        # Lock ownership is held across the state commit and the publish.
        ctl = fn_text("static long control(unsigned int fd, const void *buf, unsigned long count)")
        tail = ctl[ctl.index("if (!a7r3_lut_adjust_valid(next))"):]
        lock = tail.index("if (!detail_lock_acquire())")
        self.assertIn("return -11;", tail[lock:lock + 80])
        self.assertLess(lock, tail.index("adjust = next;"))
        self.assertLess(tail.index("adjust = next;"), tail.index("detail = next_detail;"))
        self.assertLess(tail.index("detail = next_detail;"), tail.index("prc = publish_locked(sel, mask);"))
        self.assertLess(tail.index("prc = publish_locked(sel, mask);"), tail.index("detail_unlock();"))
        self.assertIn("if (detail_explicit)\n        return (long)prc;\n    return 0;", tail[tail.index("detail_unlock();"):])

        # Hot catalog commit/reset publish under the same lock.
        hot = fn_text("static long hot_catalog_control(unsigned long command, uint32_t arg)")
        seg = hot[hot.index("if (command != A7R3_LUT_CATALOG_HOT_COMMIT)"):]
        self.assertIn("if (!detail_lock_acquire())\n            return -11;", seg)
        self.assertLess(seg.index("if (!detail_lock_acquire())"), seg.index("(void)publish_locked(hot_selection"))
        self.assertLess(seg.index("(void)publish_locked(hot_selection"), seg.index("detail_unlock();"))
        self.assertLess(seg.index("detail_unlock();"), seg.index("return 0;"))

        cat = fn_text("static long catalog_control(unsigned long command, uint32_t digest)")
        seg = cat[cat.index("if (command == A7R3_LUT_CATALOG_RESET) {"):]
        self.assertIn("if (!detail_lock_acquire())\n            return -11;", seg)
        self.assertLess(seg.index("if (!detail_lock_acquire())"), seg.index("clear_staging();"))
        self.assertLess(seg.index("clear_staging();"), seg.index("(void)publish_locked(0u,"))
        self.assertLess(seg.index("(void)publish_locked(0u,"), seg.index("detail_unlock();"))
        self.assertLess(seg.index("detail_unlock();"), seg.index("return 0;"))

        # init publishes only before any hook exists and with armed==0.
        init = FL4[FL4.index("int init_module(void)"):]
        self.assertIn("detail_armed = 0;", init)
        self.assertLess(init.index("detail_armed = 0;"), init.index("(void)publish_locked(0u, 15u);"))
        self.assertLess(init.index("(void)publish_locked(0u, 15u);"), init.index("stop_machine(do_patch_all"))
        self.assertIn("No hooks are installed yet and detail_armed is 0", init)

        # Hook call sites check armed before even calling the wrapper.
        coord = fn_text("void fl4_coord_apply(uint32_t c, uint32_t b)")
        self.assertIn("if (detail_armed && live.sel && ((++reassert_tick & 1u) == 0u))", coord)
        gamma = fn_text("static void gamma_copy(uint32_t *dest, const uint32_t *native, int is_photo, int hook)")
        self.assertIn("if (detail_armed && live.sel) {", gamma)

    def test_detail_side_effect_errors_only_fail_detail_commands_and_are_recorded(self):
        ctl = fn_text("static long control(unsigned int fd, const void *buf, unsigned long count)")
        tail = ctl[ctl.index("if (!a7r3_lut_adjust_valid(next))"):]
        lock = tail.index("if (!detail_lock_acquire())")
        self.assertIn("return -11;", tail[lock:lock + 80])
        self.assertLess(lock, tail.index("adjust = next;"))
        self.assertIn("prc = publish_locked(sel, mask);", tail)
        # One exit: only explicit Detail commands return the side-effect rc;
        # every other (already committed) command returns 0.
        self.assertIn("if (detail_explicit)\n        return (long)prc;\n    return 0;", tail)
        self.assertNotIn("detail_unlock();\n    return (long)prc;", tail)

        # SET and RESET break into the common tail and are the only commands
        # that mark detail_explicit.  QUERY/ARM/DISARM return directly.
        case = detail_case_text()
        self.assertEqual(case.count("detail_explicit = 1;"), 2)
        set_i = case.index("if (count == A7R3_DETAIL_CMD_SET)")
        reset_i = case.index("if (count == A7R3_DETAIL_CMD_RESET)")
        self.assertIn("next_detail = a7r3_lut_unpack_detail(packed);", case[set_i:reset_i])
        self.assertIn("detail_explicit = 1;", case[set_i:reset_i])
        self.assertIn("next_detail = a7r3_lut_detail_default();", case[reset_i:])
        self.assertIn("detail_explicit = 1;", case[reset_i:])

        pub = publish_text()
        self.assertIn("int detail_rc = 0;", pub)
        self.assertIn("detail_rc = detail_restore_state();", pub)
        self.assertIn("detail_rc = detail_apply_state(&detail);", pub)
        self.assertIn("detail_last_error = detail_rc;", pub)
        self.assertIn("generation = next;\n    return detail_rc;", pub)
        self.assertEqual(pub.count("publish_locked"), 1)   # only its own definition name
        self.assertNotIn("detail_lock_acquire", pub)  # caller holds it

        # The independent last-error is reset with the arm session / on a
        # verified disarm and printed by STAT.
        arm = fn_text("static int detail_arm(void)")
        self.assertIn("detail_last_error = 0;", arm)
        disarm = fn_text("static int detail_disarm(void)")
        self.assertIn("detail_last_error = 0;", disarm)
        stat = ctl[ctl.index("case A7R3_LUT_FD_STAT:"):]
        self.assertIn("last_err=%d", stat)
        self.assertIn("detail_last_error", stat)

        # detail_apply_state reports -5 (EIO), no longer a bare -1, on every
        # failure path.
        apply = fn_text("static int detail_apply_state(const A7r3Detail *d)")
        self.assertNotIn("return -1;", apply)
        self.assertIn("        return 0;\n    }\n    return -5;\n}", apply)
        self.assertIn("if (!detail_armed || !detail_supported || !fn_probe_kernel_write)\n        return -5;", apply)
        self.assertIn("detail_saved_valid = 0;\n            return -5;", apply)

        # DISARM keeps its -5 / -11 semantics and stays armed on failure.
        self.assertIn("if (!detail_lock_acquire())\n        return -11;", disarm)
        self.assertIn("if (rc != 0 || detail_override_active || cs_active) {", disarm)
        self.assertIn("detail_unlock();\n        return -5;", disarm)
        self.assertIn("detail_armed = 0;", disarm)
        self.assertLess(disarm.index("return -5;"), disarm.index("detail_armed = 0;"))

        # HOT_COMMIT and CATALOG_RESET commit their state and return 0; a
        # Detail side-effect failure cannot roll them back or fail them.
        hot = fn_text("static long hot_catalog_control(unsigned long command, uint32_t arg)")
        self.assertIn("(void)publish_locked(hot_selection, snapshots[generation & 1u].mask);", hot)
        self.assertNotIn("return prc;", hot)
        seg = hot[hot.index("if (command != A7R3_LUT_CATALOG_HOT_COMMIT)"):]
        self.assertLess(seg.index("if (!detail_lock_acquire())"), seg.index("(void)publish_locked(hot_selection"))
        self.assertLess(seg.index("(void)publish_locked(hot_selection"), seg.index("detail_unlock();"))
        self.assertLess(seg.index("detail_unlock();"), seg.index("return 0;"))
        self.assertIn("clear_staging();", seg[seg.index("(void)publish_locked(hot_selection"):])

        cat = fn_text("static long catalog_control(unsigned long command, uint32_t digest)")
        seg = cat[cat.index("if (command == A7R3_LUT_CATALOG_RESET) {"):]
        self.assertIn("(void)publish_locked(0u, snapshots[generation & 1u].mask);", seg)
        self.assertNotIn("return rc;", seg)
        self.assertLess(seg.index("if (!detail_lock_acquire())"), seg.index("clear_staging();"))
        self.assertLess(seg.index("clear_staging();"), seg.index("(void)publish_locked(0u,"))
        self.assertLess(seg.index("(void)publish_locked(0u,"), seg.index("detail_unlock();"))
        self.assertLess(seg.index("detail_unlock();"), seg.index("return 0;"))

    def test_restore_is_fail_closed_when_owned_baseline_is_missing(self):
        rs = fn_text("static int detail_restore_state(void)")
        self.assertNotIn("static void detail_restore_state", FL4)
        # old fail-open: clear ownership and return success without restoring
        self.assertNotIn("if (!detail_saved_valid) {\n        detail_override_active = 0;", rs)
        fail_start = rs.index("if (!detail_saved_valid) {")
        fail_end = rs.index("} else {", fail_start)
        fail_block = rs[fail_start:fail_end]
        self.assertIn("detail_rc = -5;", fail_block)
        self.assertNotIn("detail_override_active = 0", fail_block)
        self.assertNotIn("detail_saved_valid = 0", fail_block)
        self.assertIn("if (detail_rc != 0)\n        rc = detail_rc;", rs)
        self.assertIn("return rc;", rs)
        # cs_restore returns an error rather than silently dropping ownership
        csr = fn_text("static int cs_restore(void)")
        self.assertIn("if (!cs_saved_valid)\n        return -1;", csr)
        self.assertIn("if (!cs_active)\n        return 0;", csr)
        self.assertNotIn("if (!cs_active || !cs_saved_valid)\n        return;", csr)

    def test_cs_baseline_is_resampled_when_not_owned_and_failed_state_cleared(self):
        apply = fn_text("static int detail_apply_state(const A7r3Detail *d)")
        self.assertIn("if (!cs_active) {\n            cs_saved_valid = 0;\n            if (cs_supported)\n                (void)cs_save_baseline();\n        }", apply)
        self.assertNotIn("if (!cs_saved_valid)\n            (void)cs_save_baseline();", apply)
        # resample happens before the first PP/CS write
        self.assertLess(apply.index("if (!cs_active) {"), apply.index("safe_write("))
        z = fn_text("static int cs_zero_apply(void)")
        self.assertIn("if (!was_active && a != 0 && b != 0) {", z)
        self.assertIn("cs_active = 0;\n        cs_saved_valid = 0;", z)
        rs = fn_text("static int detail_restore_state(void)")
        self.assertIn("if (!detail_override_active && !cs_active) {\n        cs_saved_valid = 0;", rs)
        self.assertIn("if (!cs_active)\n        cs_saved_valid = 0;", rs)


# --------------------------------------------------------------------------
# Host-side execution of the real C block (fake kernel read/write memory).
# --------------------------------------------------------------------------
def _find_zig():
    cands = []
    env_zig = os.environ.get("ZIG_EXE")
    if env_zig:
        cands.append(Path(env_zig))
    which = shutil.which("zig")
    if which:
        cands.append(Path(which))
    cands += [
        ROOT / ".toolchain" / "ziglang" / "zig.exe",
        ROOT / ".toolchain" / "zig.exe",
    ]
    local = os.environ.get("LOCALAPPDATA")
    if local:
        base = Path(local) / "uv" / "cache" / "archive-v0"
        if base.is_dir():
            try:
                cands += sorted(base.glob("*/Lib/site-packages/ziglang/zig.exe"))
            except OSError:
                pass
    for c in cands:
        try:
            if c.is_file():
                return str(c)
        except OSError:
            pass
    return None


_STATE_START = "static A7r3Detail detail = { -7, 0, 0, 0, 0, 0, 0 };"
_STATE_END = "static uint32_t detail_reassert_fail;"
_BLOCK_MARK = "/* ABI v3 LUT Detail (PP Detail) and Creative Style Sharpness"


def state_block_text():
    s = FL4.index(_STATE_START)
    e = FL4.index(_STATE_END, s) + len(_STATE_END)
    return FL4[s:e]


def detail_block_text():
    i = FL4.index(_BLOCK_MARK)
    j = FL4.index("/* snapshot (seqlock)", i)
    k = FL4.rfind("/* ------------------------------------------------------------------ */", i, j)
    return FL4[i:k]


def _c_prelude():
    return r"""
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "fl4_abi.h"

#define A7CAM_DETAIL_STATE    0x64611836u
#define A7CAM_DETAIL_COPY_A   (0x64326D70u + 0x1BEu)
#define A7CAM_DETAIL_COPY_B   (0x64334BB0u + 0x1BEu)
#define A7CAM_CS_SHARP_STATE  0x64611D5Au
#define A7CAM_CS_SHARP_SNAP_B 0x6419F262u

static volatile uint32_t generation = 1u;
static volatile uint32_t load_busy = 0u;
static long (*fn_probe_kernel_write)(void *, const void *, unsigned long);
static long (*fn_probe_kernel_read)(void *, const void *, unsigned long);

static int printk(const char *fmt, ...) { (void)fmt; return 0; }
static inline void dmb_ish(void) {}
static int bytes_equal(const unsigned char *a, const unsigned char *b, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}
static int safe_write(void *dst, const void *src, unsigned int n)
{
    return (int)fn_probe_kernel_write(dst, src, (unsigned long)n);
}

/* Host stand-ins for the ARM ldrex/strex owner lock (the production lock is
 * before the extracted block in fl4.c).  Single-threaded harness: detail_owner
 * models ownership and host_lock_busy simulates an in-flight hook/apply owner
 * that control's bounded wait cannot acquire.  host_lock_depth catches
 * unbalanced acquire/release in every scenario. */
static volatile uint32_t detail_owner;
static int host_lock_busy;
static int host_lock_depth;

static int detail_trylock(void)
{
    if (host_lock_busy || detail_owner)
        return 0;
    detail_owner = 1u;
    host_lock_depth++;
    return 1;
}
static int detail_lock_acquire(void) { return detail_trylock(); }
static void detail_unlock(void)
{
    if (detail_owner)
        detail_owner = 0u;
    host_lock_depth--;
}
"""


def _c_sim():
    return r"""
/* ---------------- fake kernel memory (probe_kernel_read/write) ------------ */
#define NPAGES 16
struct page {
    unsigned long addr;
    unsigned int len;
    unsigned char init[16];
    unsigned char data[16];
    int fail_read;
    int fail_write;          /* 0 ok, -1 always fail, >0 fail next N then ok */
    unsigned long writes;    /* successful safe_write() calls */
    unsigned long failed_writes;
};
static struct page pages[NPAGES];
static int npages;

static struct page *add_page(unsigned long addr, const unsigned char *init, unsigned int len)
{
    struct page *p = &pages[npages++];
    memset(p, 0, sizeof(*p));
    p->addr = addr;
    p->len = len;
    memcpy(p->init, init, len);
    memcpy(p->data, init, len);
    return p;
}
static struct page *page_at(unsigned long addr)
{
    int i;
    for (i = 0; i < npages; i++)
        if (pages[i].addr == addr)
            return &pages[i];
    return 0;
}
static struct page *find_page(const void *ptr, unsigned long n)
{
    unsigned long a = (unsigned long)ptr;
    int i;
    for (i = 0; i < npages; i++)
        if (a >= pages[i].addr && a + n <= pages[i].addr + pages[i].len)
            return &pages[i];
    return 0;
}
static long fake_read(void *dst, const void *src, unsigned long n)
{
    struct page *p = find_page(src, n);
    if (!p || p->fail_read)
        return -14;
    memcpy(dst, p->data + ((unsigned long)src - p->addr), (size_t)n);
    return 0;
}
static long fake_write(void *dst, const void *src, unsigned long n)
{
    struct page *p = find_page(dst, n);
    if (!p)
        return -14;
    if (p->fail_write) {
        if (p->fail_write > 0)
            p->fail_write--;
        p->failed_writes++;
        return -14;
    }
    memcpy(p->data + ((unsigned long)dst - p->addr), src, (size_t)n);
    p->writes++;
    return 0;
}
static unsigned long total_writes(void)
{
    unsigned long s = 0;
    int i;
    for (i = 0; i < npages; i++)
        s += pages[i].writes;
    return s;
}

static const unsigned char sig_detail_w[12] = {
    0x2d,0xe9,0xf0,0x4f,0xb9,0xb0,0xa5,0x4c,0x42,0x7a,0x7c,0x44
};
static const unsigned char sig_detail_a[12] = {
    0x70,0xb5,0x0d,0x46,0xdf,0xf8,0x74,0x4d,0x16,0x46,0x7c,0x44
};
static const unsigned char sig_detail_b[12] = {
    0x38,0xb5,0x04,0x46,0x0d,0x46,0xff,0xf7,0xf5,0xff,0x01,0x23
};
static const unsigned char sig_cs_set[8] = {
    0x09,0x4a,0x08,0xb5,0x7a,0x44,0x01,0x7a
};
static const unsigned char sig_cs_pack[8] = {
    0x0e,0x4b,0x0f,0x4a,0x7b,0x44,0x9b,0x58
};

/* pre-LUT baselines deliberately differ from both the stock default and the
 * override value so a restore that writes the wrong channel is visible. */
static const unsigned char base_state[7] = {0x33,0x00,0x00,0x02,0x07,0x00,0x00};
static const unsigned char base_a[7] = {0xa1,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7};
static const unsigned char base_b[7] = {0xb1,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7};
static const unsigned char base_cs[2] = {0x03,0x03};

static void reset_world(void)
{
    npages = 0;
    memset(&detail, 0, sizeof detail);
    detail = a7r3_lut_detail_default();
    memset(detail_saved_state, 0, sizeof detail_saved_state);
    memset(detail_saved_a, 0, sizeof detail_saved_a);
    memset(detail_saved_b, 0, sizeof detail_saved_b);
    detail_saved_valid = 0;
    detail_override_active = 0;
    detail_supported = 0;
    detail_armed = 0;
    memset(cs_saved, 0, sizeof cs_saved);
    cs_saved_valid = 0;
    cs_supported = 0;
    cs_active = 0;
    cs_zero_writes = 0;
    cs_reasserts = 0;
    detail_reasserts = 0;
    detail_last_error = 0;
    detail_reassert_fail = 0;
    host_lock_busy = 0;
    detail_owner = 0u;
    host_lock_depth = 0;
    generation = 1u;
    load_busy = 0u;
    fn_probe_kernel_write = fake_write;
    fn_probe_kernel_read = fake_read;
    add_page(0x63bd1d40u, sig_detail_w, 12u);
    add_page(0x638793f8u, sig_detail_a, 12u);
    add_page(0x638be950u, sig_detail_b, 12u);
    add_page(0x63bd24c8u, sig_cs_set, 8u);
    add_page(0x63b72818u, sig_cs_pack, 8u);
    add_page(A7CAM_DETAIL_STATE, base_state, 7u);
    add_page(A7CAM_DETAIL_COPY_A, base_a, 7u);
    add_page(A7CAM_DETAIL_COPY_B, base_b, 7u);
    add_page(A7CAM_CS_SHARP_STATE, &base_cs[0], 1u);
    add_page(A7CAM_CS_SHARP_SNAP_B, &base_cs[1], 1u);
}

static int bytes_are(unsigned long addr, const unsigned char *want, unsigned int n)
{
    struct page *p = page_at(addr);
    return p && p->len >= n && memcmp(p->data, want, n) == 0;
}

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __func__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

static int scenario_helpers(void)
{
    A7r3Detail d;
    int li, mode, vh, bw, limit, crisp, hi;
    reset_world();
    d = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(a7r3_lut_pack_detail(d) == 0x00002210u);
    CHECK(a7r3_lut_pack_detail(a7r3_lut_detail_default()) == 0x00000200u);
    d = a7r3_lut_detail_default();
    CHECK(d.level == -7 && d.mode == 0 && d.vh == 0 && d.bw == 0 &&
          d.limit == 0 && d.crisp == 0 && d.hi == 0);
    CHECK(a7r3_lut_detail_valid(0x00002210u));
    CHECK(a7r3_lut_detail_valid(0x00000200u));
    CHECK(!a7r3_lut_detail_valid(0x10002210u));        /* bits 28..31 */
    CHECK(!a7r3_lut_detail_valid(0xF0002210u));
    CHECK(!a7r3_lut_detail_valid(0x0000220fu));        /* level nibble 15 */
    CHECK(!a7r3_lut_detail_valid((14u) | (2u << 4) | (2u << 8) | (2u << 12)));   /* mode 2 */
    CHECK(!a7r3_lut_detail_valid((14u) | (1u << 4) | (5u << 8) | (2u << 12)));   /* vh 5 */
    CHECK(!a7r3_lut_detail_valid((14u) | (1u << 4) | (2u << 8) | (5u << 12)));   /* bw 5 */
    CHECK(!a7r3_lut_detail_valid((14u) | (1u << 4) | (2u << 8) | (2u << 12) | (8u << 16)));
    CHECK(!a7r3_lut_detail_valid((14u) | (1u << 4) | (2u << 8) | (2u << 12) | (8u << 20)));
    CHECK(!a7r3_lut_detail_valid((14u) | (1u << 4) | (2u << 8) | (2u << 12) | (5u << 24)));
    for (li = -7; li <= 7; li++) {
        for (mode = 0; mode <= 1; mode++) {
            for (vh = -2; vh <= 2; vh++) {
                for (bw = 0; bw <= 4; bw++) {
                    for (limit = 0; limit <= 7; limit++) {
                        for (crisp = 0; crisp <= 7; crisp++) {
                            for (hi = 0; hi <= 4; hi++) {
                                A7r3Detail in = {(int8_t)li,(uint8_t)mode,(int8_t)vh,
                                                 (uint8_t)bw,(uint8_t)limit,(uint8_t)crisp,
                                                 (uint8_t)hi};
                                uint32_t bits = a7r3_lut_pack_detail(in);
                                A7r3Detail out;
                                CHECK(!(bits & 0xf0000000u));
                                CHECK(a7r3_lut_detail_valid(bits));
                                out = a7r3_lut_unpack_detail(bits);
                                CHECK(out.level == in.level && out.mode == in.mode &&
                                      out.vh == in.vh && out.bw == in.bw &&
                                      out.limit == in.limit && out.crisp == in.crisp &&
                                      out.hi == in.hi);
                            }
                        }
                    }
                }
            }
        }
    }
    return 0;
}

static int scenario_default_disarmed(void)
{
    reset_world();
    CHECK(detail_armed == 0);
    /* defence in depth: even a direct apply is refused while disarmed */
    detail_supported = 1;
    cs_supported = 1;
    CHECK(detail_apply_state(&detail) == -5);
    CHECK(total_writes() == 0);
    CHECK(detail_override_active == 0 && cs_active == 0);
    /* forged / stale override flags cannot open the reassert write path */
    detail_override_active = 1;
    detail_saved_valid = 1;
    cs_saved_valid = 1;
    cs_active = 1;
    detail_reassert(generation);
    CHECK(total_writes() == 0);
    CHECK(detail_reasserts == 0 && cs_reasserts == 0 && detail_reassert_fail == 0);
    detail_override_active = 0;
    detail_saved_valid = 0;
    cs_saved_valid = 0;
    cs_active = 0;
    /* DISARM is idempotent and, with no override, writes nothing */
    CHECK(detail_disarm() == 0);
    CHECK(detail_armed == 0);
    CHECK(total_writes() == 0);
    return 0;
}

static int scenario_arm_signature_gate(void)
{
    reset_world();
    page_at(0x63bd1d40u)->data[0] ^= 0xffu;      /* detail writer signature bad */
    CHECK(detail_arm() == -95);
    CHECK(detail_armed == 0);
    CHECK(total_writes() == 0);

    reset_world();
    page_at(0x63b72818u)->data[3] ^= 0xffu;      /* CS packer signature bad */
    CHECK(detail_arm() == -95);
    CHECK(detail_armed == 0);
    CHECK(total_writes() == 0);

    reset_world();
    page_at(A7CAM_DETAIL_STATE)->fail_read = 1;  /* state not readable */
    CHECK(detail_arm() == -95);
    CHECK(detail_armed == 0);
    CHECK(total_writes() == 0);

    reset_world();
    page_at(A7CAM_CS_SHARP_SNAP_B)->fail_read = 1;
    CHECK(detail_arm() == -95);
    CHECK(detail_armed == 0);
    CHECK(total_writes() == 0);

    reset_world();
    CHECK(detail_arm() == 0);
    CHECK(detail_armed == 1);
    CHECK(detail_supported == 1 && cs_supported == 1);
    CHECK(total_writes() == 0);                  /* ARM itself never writes */
    CHECK(detail_arm() == 0);
    CHECK(total_writes() == 0);
    CHECK(detail_disarm() == 0);
    CHECK(detail_armed == 0);
    CHECK(total_writes() == 0);                  /* no override => no restore writes */
    return 0;
}

static int scenario_apply_restore(void)
{
    static const unsigned char want[7] = {0x01,0xf9,0x00,0x02,0x00,0x00,0x00};
    static const unsigned char state2[7] = {0x11,0x22,0x33,0x04,0x05,0x00,0x00};
    static const unsigned char a2[7] = {0x21,0x22,0x23,0x24,0x25,0x26,0x27};
    static const unsigned char b2[7] = {0x31,0x32,0x33,0x34,0x35,0x36,0x37};
    reset_world();
    CHECK(detail_arm() == 0);
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(detail_apply_state(&detail) == 0);
    CHECK(detail_override_active == 1 && cs_active == 1);
    CHECK(detail_saved_valid == 1 && cs_saved_valid == 1);
    CHECK(bytes_are(A7CAM_DETAIL_STATE, want, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_A, want, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, want, 7u));
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == 0);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == 0);
    CHECK(memcmp(detail_saved_state, base_state, 7u) == 0);
    CHECK(memcmp(detail_saved_a, base_a, 7u) == 0);
    CHECK(memcmp(detail_saved_b, base_b, 7u) == 0);
    CHECK(cs_saved[0] == base_cs[0] && cs_saved[1] == base_cs[1]);
    CHECK(cs_zero_writes == 1u);
    /* a re-apply while active must not re-baseline from the overridden bytes */
    CHECK(detail_apply_state(&detail) == 0);
    CHECK(cs_zero_writes == 2u);
    CHECK(memcmp(detail_saved_state, base_state, 7u) == 0);
    CHECK(memcmp(detail_saved_a, base_a, 7u) == 0);
    CHECK(memcmp(detail_saved_b, base_b, 7u) == 0);

    detail_restore_state();
    CHECK(detail_override_active == 0 && cs_active == 0);
    CHECK(detail_saved_valid == 0 && cs_saved_valid == 0);
    CHECK(bytes_are(A7CAM_DETAIL_STATE, base_state, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_A, base_a, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, base_b, 7u));
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == base_cs[0]);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == base_cs[1]);

    /* the next inactive->active transition re-samples the changed baseline */
    memcpy(page_at(A7CAM_DETAIL_STATE)->data, state2, 7u);
    memcpy(page_at(A7CAM_DETAIL_COPY_A)->data, a2, 7u);
    memcpy(page_at(A7CAM_DETAIL_COPY_B)->data, b2, 7u);
    page_at(A7CAM_CS_SHARP_STATE)->data[0] = 0x05;
    page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] = 0x05;
    detail = (A7r3Detail){7,1,2,4,7,7,4};
    CHECK(detail_apply_state(&detail) == 0);
    CHECK(memcmp(detail_saved_state, state2, 7u) == 0);
    CHECK(memcmp(detail_saved_a, a2, 7u) == 0);
    CHECK(memcmp(detail_saved_b, b2, 7u) == 0);
    CHECK(cs_saved[0] == 0x05 && cs_saved[1] == 0x05);
    detail_restore_state();
    CHECK(bytes_are(A7CAM_DETAIL_STATE, state2, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_A, a2, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, b2, 7u));
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == 0x05);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == 0x05);
    return 0;
}

static int scenario_reassert(void)
{
    static const unsigned char want[7] = {0x01,0xf9,0x00,0x02,0x00,0x00,0x00};
    static const unsigned char drift[7] = {0x00,0x00,0x00,0x02,0x07,0x00,0x00};
    static const unsigned char junk[7] = {0xde,0xad,0xbe,0xef,0x00,0x11,0x22};
    unsigned long w;
    reset_world();
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(detail_arm() == 0);
    CHECK(detail_apply_state(&detail) == 0);
    w = total_writes();
    detail_reassert(generation);
    CHECK(total_writes() == w);
    CHECK(detail_reasserts == 0u && cs_reasserts == 0u && detail_reassert_fail == 0u);

    /* native whole-settings apply puts back stock state/copyB and CS +3 */
    memcpy(page_at(A7CAM_DETAIL_STATE)->data, drift, 7u);
    memcpy(page_at(A7CAM_DETAIL_COPY_B)->data, drift, 7u);
    page_at(A7CAM_CS_SHARP_STATE)->data[0] = 0x03;
    page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] = 0x03;

    detail_reassert(generation + 1u);
    CHECK(total_writes() == w);
    CHECK(detail_reasserts == 0u && cs_reasserts == 0u);
    load_busy = 1u;
    detail_reassert(generation);
    CHECK(total_writes() == w);
    load_busy = 0u;

    page_at(A7CAM_DETAIL_COPY_B)->fail_read = 1;
    detail_reassert(generation);
    CHECK(total_writes() == w);
    CHECK(detail_reasserts == 0u && detail_reassert_fail == 0u);
    page_at(A7CAM_DETAIL_COPY_B)->fail_read = 0;

    page_at(A7CAM_CS_SHARP_SNAP_B)->fail_read = 1;
    detail_reassert(generation);
    CHECK(total_writes() == w);
    page_at(A7CAM_CS_SHARP_SNAP_B)->fail_read = 0;

    detail_reassert(generation);
    CHECK(total_writes() > w);
    CHECK(bytes_are(A7CAM_DETAIL_STATE, want, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, want, 7u));
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == 0);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == 0);
    CHECK(detail_override_active == 1 && cs_active == 1);
    CHECK(detail_reasserts == 1u && cs_reasserts == 1u && detail_reassert_fail == 0u);

    /* COPY_A is the co-tenant area: its drift is ignored and never "repaired" */
    w = total_writes();
    memcpy(page_at(A7CAM_DETAIL_COPY_A)->data, junk, 7u);
    detail_reassert(generation);
    CHECK(total_writes() == w);
    CHECK(detail_reasserts == 1u);
    CHECK(bytes_are(A7CAM_DETAIL_COPY_A, junk, 7u));
    return 0;
}

static int scenario_partial_rollback(void)
{
    static const unsigned char want[7] = {0x01,0xf9,0x00,0x02,0x00,0x00,0x00};
    struct page *p;
    reset_world();
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(detail_arm() == 0);

    /* baseline read failure: refuse before any write */
    page_at(A7CAM_DETAIL_STATE)->fail_read = 1;
    CHECK(detail_apply_state(&detail) == -5);
    CHECK(total_writes() == 0);
    CHECK(detail_override_active == 0 && cs_active == 0 && detail_saved_valid == 0);
    page_at(A7CAM_DETAIL_STATE)->fail_read = 0;

    /* partial PP Detail write: COPY_A fails, state + copyB succeed */
    p = page_at(A7CAM_DETAIL_COPY_A);
    p->fail_write = -1;
    CHECK(detail_apply_state(&detail) == -5);
    CHECK(detail_override_active == 1);              /* tracked for rollback */
    CHECK(bytes_are(A7CAM_DETAIL_STATE, want, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, want, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_A, base_a, 7u));
    CHECK(cs_active == 1 && page_at(A7CAM_CS_SHARP_STATE)->data[0] == 0);
    CHECK(detail_saved_valid == 1);

    detail_restore_state();          /* COPY_A still failing: must stay active */
    CHECK(detail_override_active == 1);
    CHECK(bytes_are(A7CAM_DETAIL_COPY_A, base_a, 7u));
    p->fail_write = 0;
    detail_restore_state();
    CHECK(detail_override_active == 0 && cs_active == 0);
    CHECK(detail_saved_valid == 0 && cs_saved_valid == 0);
    CHECK(bytes_are(A7CAM_DETAIL_STATE, base_state, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_A, base_a, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, base_b, 7u));
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == base_cs[0]);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == base_cs[1]);

    /* CS snapshot fails while PP Detail fully succeeds: apply must report -1 */
    reset_world();
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(detail_arm() == 0);
    page_at(A7CAM_CS_SHARP_SNAP_B)->fail_write = -1;
    CHECK(detail_apply_state(&detail) == -5);
    CHECK(detail_override_active == 1 && cs_active == 1);
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, want, 7u));
    page_at(A7CAM_CS_SHARP_SNAP_B)->fail_write = 0;
    detail_restore_state();
    CHECK(detail_override_active == 0 && cs_active == 0);
    CHECK(bytes_are(A7CAM_DETAIL_STATE, base_state, 7u));
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == base_cs[0]);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == base_cs[1]);

    /* CS baseline unreadable: PP Detail writes but apply must not claim success */
    reset_world();
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(detail_arm() == 0);
    page_at(A7CAM_CS_SHARP_STATE)->fail_read = 1;
    CHECK(detail_apply_state(&detail) == -5);
    CHECK(cs_saved_valid == 0 && cs_active == 0);
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == base_cs[0]);   /* not zeroed */
    CHECK(detail_override_active == 1);                              /* still restorable */
    page_at(A7CAM_CS_SHARP_STATE)->fail_read = 0;
    detail_restore_state();
    CHECK(detail_override_active == 0 && cs_active == 0);
    CHECK(bytes_are(A7CAM_DETAIL_STATE, base_state, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_A, base_a, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, base_b, 7u));
    return 0;
}

static int scenario_failure_cap(void)
{
    static const unsigned char want[7] = {0x01,0xf9,0x00,0x02,0x00,0x00,0x00};
    static const unsigned char drift[7] = {0x00,0x00,0x00,0x02,0x07,0x00,0x00};
    struct page *pb;
    unsigned long base_fail;
    int i;
    reset_world();
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(detail_arm() == 0);
    CHECK(detail_apply_state(&detail) == 0);
    pb = page_at(A7CAM_DETAIL_COPY_B);
    pb->fail_write = -1;
    base_fail = pb->failed_writes;
    for (i = 0; i < 25; i++) {
        memcpy(page_at(A7CAM_DETAIL_STATE)->data, drift, 7u);
        detail_reassert(generation);
    }
    CHECK(detail_reassert_fail == 16u);
    CHECK(detail_last_error == -5);                 /* recorded side-effect error */
    CHECK(pb->failed_writes - base_fail == 16u);   /* exactly 16 failed attempts */
    CHECK(detail_reasserts == 16u);
    {
        unsigned long w = total_writes();
        memcpy(page_at(A7CAM_DETAIL_STATE)->data, drift, 7u);
        detail_reassert(generation);
        CHECK(total_writes() == w);                 /* capped: no more writes */
        CHECK(pb->failed_writes - base_fail == 16u);
        CHECK(detail_reassert_fail == 16u);
    }
    pb->fail_write = 0;
    /* With the budget exhausted, the hot path stays quiet even after the
     * failure clears; only an explicit re-apply (SET/RESET/publish) restarts it. */
    detail_reassert(generation);
    CHECK(detail_reassert_fail == 16u);
    CHECK(detail_apply_state(&detail) == 0);        /* explicit SET/SEL path */
    CHECK(detail_reassert_fail == 0u);
    CHECK(bytes_are(A7CAM_DETAIL_STATE, want, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, want, 7u));
    memcpy(page_at(A7CAM_DETAIL_STATE)->data, drift, 7u);
    memcpy(page_at(A7CAM_DETAIL_COPY_B)->data, drift, 7u);
    detail_reassert(generation);
    CHECK(detail_reassert_fail == 0u);
    CHECK(detail_last_error == 0);                  /* successful reassert clears it */
    CHECK(bytes_are(A7CAM_DETAIL_STATE, want, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, want, 7u));
    CHECK(detail_reasserts == 17u);
    {
        unsigned long w = total_writes();
        detail_reassert(generation);
        CHECK(total_writes() == w);                 /* no drift: no writes */
    }
    return 0;
}

static int scenario_disarm(void)
{
    static const unsigned char want[7] = {0x01,0xf9,0x00,0x02,0x00,0x00,0x00};
    unsigned long w;
    reset_world();
    CHECK(detail_arm() == 0);
    CHECK(detail_disarm() == 0);
    CHECK(detail_armed == 0 && total_writes() == 0);

    reset_world();
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(detail_arm() == 0);
    CHECK(detail_apply_state(&detail) == 0);
    CHECK(detail_override_active == 1 && cs_active == 1);
    page_at(A7CAM_DETAIL_COPY_B)->fail_write = -1;
    CHECK(detail_disarm() == -5);                   /* restore failed: stay armed */
    CHECK(detail_armed == 1);
    CHECK(detail_override_active == 1);
    page_at(A7CAM_DETAIL_COPY_B)->fail_write = 0;
    CHECK(detail_disarm() == 0);
    CHECK(detail_armed == 0 && detail_override_active == 0 && cs_active == 0);
    CHECK(detail_saved_valid == 0 && cs_saved_valid == 0);
    CHECK(bytes_are(A7CAM_DETAIL_STATE, base_state, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_A, base_a, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, base_b, 7u));
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == base_cs[0]);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == base_cs[1]);
    w = total_writes();
    CHECK(detail_apply_state(&detail) == -5);       /* disarmed again */
    CHECK(total_writes() == w);
    memcpy(page_at(A7CAM_DETAIL_STATE)->data, want, 7u);
    detail_reassert(generation);                    /* hot path is a no-op */
    CHECK(total_writes() == w);

    /* CS restore failure also keeps the module armed until it can restore */
    reset_world();
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(detail_arm() == 0);
    CHECK(detail_apply_state(&detail) == 0);
    page_at(A7CAM_CS_SHARP_SNAP_B)->fail_write = -1;
    CHECK(detail_disarm() == -5);
    CHECK(detail_armed == 1);
    CHECK(cs_active == 1);
    page_at(A7CAM_CS_SHARP_SNAP_B)->fail_write = 0;
    CHECK(detail_disarm() == 0);
    CHECK(detail_armed == 0 && cs_active == 0 && detail_override_active == 0);
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == base_cs[0]);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == base_cs[1]);
    return 0;
}

static int scenario_owner_interleave(void)
{
    static const unsigned char want[7] = {0x01,0xf9,0x00,0x02,0x00,0x00,0x00};
    static const unsigned char drift[7] = {0x00,0x00,0x00,0x02,0x07,0x00,0x00};
    unsigned long w;

    /* ARM while another owner is busy: bounded failure, still disarmed. */
    reset_world();
    host_lock_busy = 1;
    CHECK(detail_arm() == -11);
    CHECK(detail_armed == 0);
    CHECK(total_writes() == 0);
    CHECK(host_lock_depth == 0 && detail_owner == 0u);
    host_lock_busy = 0;
    CHECK(detail_arm() == 0);
    CHECK(host_lock_depth == 0);

    /* An override is active and a hook/apply owner is in flight: DISARM must
     * return -11, stay armed and leave the overridden bytes untouched (no
     * partial restore, no baseline loss, no "success" while a writer exists). */
    reset_world();
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(detail_arm() == 0);
    CHECK(detail_apply_state(&detail) == 0);
    CHECK(detail_override_active == 1 && cs_active == 1);
    w = total_writes();
    host_lock_busy = 1;
    CHECK(detail_disarm() == -11);
    CHECK(detail_armed == 1);
    CHECK(detail_override_active == 1 && cs_active == 1);
    CHECK(detail_saved_valid == 1 && cs_saved_valid == 1);
    CHECK(total_writes() == w);
    CHECK(bytes_are(A7CAM_DETAIL_STATE, want, 7u));
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == 0);
    /* A hook that cannot take the lock skips the tick entirely. */
    detail_reassert(generation);
    CHECK(total_writes() == w);
    CHECK(host_lock_depth == 0 && detail_owner == 0u);
    host_lock_busy = 0;

    /* Owner drained: DISARM restores, clears armed and releases the lock. */
    CHECK(detail_disarm() == 0);
    CHECK(detail_armed == 0);
    CHECK(detail_override_active == 0 && cs_active == 0);
    CHECK(detail_saved_valid == 0 && cs_saved_valid == 0);
    CHECK(bytes_are(A7CAM_DETAIL_STATE, base_state, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_A, base_a, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, base_b, 7u));
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == base_cs[0]);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == base_cs[1]);
    CHECK(host_lock_depth == 0 && detail_owner == 0u);

    /* A late hook that observed armed==1 before DISARM: the wrapper re-checks
     * armed, and even a call straight into the locked body sees armed==0 and
     * cannot write PP/CS after the successful DISARM. */
    w = total_writes();
    memcpy(page_at(A7CAM_DETAIL_STATE)->data, drift, 7u);
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    detail_override_active = 1;          /* forged stale ownership */
    detail_saved_valid = 1;
    memcpy(detail_saved_state, base_state, 7u);
    cs_saved_valid = 1;
    cs_active = 1;
    memcpy(cs_saved, base_cs, 2u);
    detail_reassert(generation);
    CHECK(total_writes() == w);
    CHECK(detail_armed == 0);
    detail_reassert_locked(generation);
    CHECK(total_writes() == w);
    CHECK(detail_armed == 0);
    CHECK(host_lock_depth == 0 && detail_owner == 0u);
    /* DISARM is still the idempotent fast path while disarmed: no writes. */
    CHECK(detail_disarm() == 0);
    CHECK(total_writes() == w);
    return 0;
}

static int scenario_restore_fail_closed(void)
{
    static const unsigned char want[7] = {0x01,0xf9,0x00,0x02,0x00,0x00,0x00};
    unsigned long w;

    reset_world();
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(detail_arm() == 0);
    CHECK(detail_apply_state(&detail) == 0);
    CHECK(detail_override_active == 1 && detail_saved_valid == 1 && cs_active == 1);

    /* "We own a PP Detail override but its saved baseline is gone."  The
     * restore must fail closed: never clear ownership, never report success,
     * never write stale baseline bytes; only the still-valid CS half restores. */
    detail_saved_valid = 0;
    memset(detail_saved_state, 0xee, sizeof detail_saved_state);
    memset(detail_saved_a, 0xee, sizeof detail_saved_a);
    memset(detail_saved_b, 0xee, sizeof detail_saved_b);
    w = total_writes();
    CHECK(detail_restore_state() == -5);
    CHECK(detail_override_active == 1);      /* ownership kept for retry */
    CHECK(detail_saved_valid == 0);
    CHECK(cs_active == 0);                   /* CS half was genuinely restorable */
    CHECK(total_writes() == w + 2u);         /* only the 2 CS baseline writes */
    CHECK(bytes_are(A7CAM_DETAIL_STATE, want, 7u));   /* garbage was not written */
    CHECK(bytes_are(A7CAM_DETAIL_COPY_A, want, 7u));
    CHECK(bytes_are(A7CAM_DETAIL_COPY_B, want, 7u));
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == base_cs[0]);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == base_cs[1]);

    /* DISARM must keep armed + ownership and report the failure. */
    CHECK(detail_disarm() == -5);
    CHECK(detail_armed == 1);
    CHECK(detail_override_active == 1);
    CHECK(total_writes() == w + 2u);
    CHECK(host_lock_depth == 0 && detail_owner == 0u);
    /* A publish-style restore still returns -5 (no false zero return). */
    CHECK(detail_restore_state() == -5);
    CHECK(detail_override_active == 1);
    CHECK(detail_armed == 1);
    return 0;
}

static int scenario_cs_resample(void)
{
    static const unsigned char want[7] = {0x01,0xf9,0x00,0x02,0x00,0x00,0x00};

    /* Both CS zero writes fail: we own nothing on the CS side and the baseline
     * sample must be dropped, never restored later as if it belonged to us. */
    reset_world();
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(detail_arm() == 0);
    page_at(A7CAM_CS_SHARP_STATE)->fail_write = -1;
    page_at(A7CAM_CS_SHARP_SNAP_B)->fail_write = -1;
    CHECK(detail_apply_state(&detail) == -5);
    CHECK(detail_override_active == 1);      /* PP Detail bytes were written */
    CHECK(cs_active == 0);                   /* CS was not changed */
    CHECK(cs_saved_valid == 0);              /* stale sample dropped */
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == base_cs[0]);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == base_cs[1]);

    /* CS changes to 0x05 while we own no CS bytes ... */
    page_at(A7CAM_CS_SHARP_STATE)->data[0] = 0x05;
    page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] = 0x05;
    page_at(A7CAM_CS_SHARP_STATE)->fail_write = 0;
    page_at(A7CAM_CS_SHARP_SNAP_B)->fail_write = 0;
    CHECK(detail_restore_state() == 0);      /* cs_restore is a no-op (!cs_active) */
    CHECK(detail_override_active == 0 && cs_active == 0);
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == 0x05);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == 0x05);

    /* ... so the next inactive->active transition samples 0x05, not stale 0x03. */
    CHECK(detail_apply_state(&detail) == 0);
    CHECK(cs_active == 1 && cs_saved_valid == 1);
    CHECK(cs_saved[0] == 0x05 && cs_saved[1] == 0x05);
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == 0);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == 0);
    CHECK(detail_restore_state() == 0);
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == 0x05);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == 0x05);
    CHECK(cs_saved_valid == 0 && cs_active == 0);

    /* A stale cs_saved_valid with cs_active==0 must be ignored and re-sampled
     * from the current CS bytes (0x07) on the next inactive->active step. */
    reset_world();
    detail = (A7r3Detail){-7,1,0,2,0,0,0};
    CHECK(detail_arm() == 0);
    cs_saved_valid = 1;
    cs_saved[0] = 0x03;
    cs_saved[1] = 0x03;
    page_at(A7CAM_CS_SHARP_STATE)->data[0] = 0x07;
    page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] = 0x07;
    CHECK(detail_apply_state(&detail) == 0);
    CHECK(cs_active == 1);
    CHECK(cs_saved[0] == 0x07 && cs_saved[1] == 0x07);
    CHECK(detail_restore_state() == 0);
    CHECK(page_at(A7CAM_CS_SHARP_STATE)->data[0] == 0x07);
    CHECK(page_at(A7CAM_CS_SHARP_SNAP_B)->data[0] == 0x07);
    return 0;
}

struct scenario { const char *name; int (*run)(void); };
static const struct scenario scenarios[] = {
    {"helpers", scenario_helpers},
    {"default_disarmed", scenario_default_disarmed},
    {"arm_signature_gate", scenario_arm_signature_gate},
    {"apply_restore", scenario_apply_restore},
    {"reassert", scenario_reassert},
    {"partial_rollback", scenario_partial_rollback},
    {"failure_cap", scenario_failure_cap},
    {"disarm", scenario_disarm},
    {"owner_interleave", scenario_owner_interleave},
    {"restore_fail_closed", scenario_restore_fail_closed},
    {"cs_resample", scenario_cs_resample},
};

int main(int argc, char **argv)
{
    unsigned i;
    int failed = 0;
    int ran = 0;
    for (i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
        if (argc > 1 && strcmp(argv[1], scenarios[i].name) != 0)
            continue;
        ran = 1;
        if (scenarios[i].run() != 0) {
            fprintf(stderr, "scenario %s FAILED\n", scenarios[i].name);
            failed = 1;
            if (argc > 1)
                return 1;
        } else if (argc > 1) {
            printf("PASS %s\n", scenarios[i].name);
            return 0;
        }
    }
    if (argc > 1 && !ran) {
        fprintf(stderr, "unknown scenario %s\n", argv[1]);
        return 2;
    }
    if (!failed)
        printf("ALL PASS (%u scenarios)\n", (unsigned)(sizeof(scenarios) / sizeof(scenarios[0])));
    return failed;
}
"""


def _harness_source():
    return _c_prelude() + "\n" + state_block_text() + "\n" + detail_block_text() + _c_sim()


class TestDetailCHarness(unittest.TestCase):
    """Compile and run the real C block extracted from fl4.c on the host.

    The target is 32-bit x86 Windows so the ABI header's pointer-size-dependent
    _Static_asserts (snapshot detail at 460, size 468) are enforced exactly as
    on the 32-bit camera kernel.
    """

    exe = None
    workdir = None

    @classmethod
    def setUpClass(cls):
        if os.name != "nt":
            raise unittest.SkipTest("32-bit x86-windows harness only runs on Windows hosts")
        zig = _find_zig()
        if not zig:
            raise unittest.SkipTest("no zig compiler found (set ZIG_EXE to run the C harness)")
        # The DSH sandbox does not allow writing to the user's %TEMP% (nor
        # into a freshly mkdtemp'ed subdirectory), so the throw-away harness
        # lives at a fixed path under the isolated agent build directory and
        # is simply overwritten on the next run.
        cls.workdir = ROOT / "build" / "agent-lut-kernel" / "test-tmp" / "harness"
        cls.workdir.mkdir(parents=True, exist_ok=True)
        d = cls.workdir
        (d / "harness.c").write_text(_harness_source(), encoding="utf-8")
        env = dict(os.environ)
        (d / "zig-global").mkdir(exist_ok=True)
        (d / "zig-local").mkdir(exist_ok=True)
        env["ZIG_GLOBAL_CACHE_DIR"] = str(d / "zig-global")
        env["ZIG_LOCAL_CACHE_DIR"] = str(d / "zig-local")
        exe = d / "harness.exe"
        cmd = [zig, "cc", "-target", "x86-windows-gnu", "-std=c11", "-O0",
               "-Wno-unused-function", "-I", str(ROOT / "kmod" / "fl4"),
               str(d / "harness.c"), "-o", str(exe)]
        p = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=300)
        if p.returncode != 0:
            raise AssertionError("host harness compile failed:\n" + p.stdout + p.stderr)
        cls.exe = str(exe)

    @classmethod
    def tearDownClass(cls):
        # keep the small harness sources under build/agent-lut-kernel for
        # inspection; they are not shared build inputs.
        cls.workdir = None

    def _run_scenario(self, name):
        p = subprocess.run([self.exe, name], capture_output=True, text=True, timeout=120)
        self.assertEqual(p.returncode, 0, "scenario %s failed:\n%s%s" % (name, p.stdout, p.stderr))
        self.assertIn("PASS " + name, p.stdout)

    def test_helpers_pack_valid_unpack_exhaustive(self):
        self._run_scenario("helpers")

    def test_default_disarmed_rejects_apply_and_reassert(self):
        self._run_scenario("default_disarmed")

    def test_arm_signature_gate_and_no_write(self):
        self._run_scenario("arm_signature_gate")

    def test_apply_baseline_resample_and_restore(self):
        self._run_scenario("apply_restore")

    def test_reassert_drift_gates_and_copy_a_ignored(self):
        self._run_scenario("reassert")

    def test_partial_write_rollback_and_cs_failure(self):
        self._run_scenario("partial_rollback")

    def test_failure_cap_16_then_recovery(self):
        self._run_scenario("failure_cap")

    def test_disarm_restores_then_clears_and_stays_armed_on_failure(self):
        self._run_scenario("disarm")

    def test_owner_lock_interleave_disarm_and_late_hook(self):
        self._run_scenario("owner_interleave")

    def test_restore_with_missing_baseline_fails_closed(self):
        self._run_scenario("restore_fail_closed")

    def test_cs_baseline_resampled_not_stale(self):
        self._run_scenario("cs_resample")


if __name__ == "__main__":
    unittest.main()
