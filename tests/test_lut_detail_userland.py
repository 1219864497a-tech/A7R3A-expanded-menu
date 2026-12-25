"""Static / host-side checks for the userland LUT Detail + ABI3 work.

These tests deliberately do not build or inject anything.  They pin the
contract between the FL4 kernel ABI, local/modules/a7r3_lut.c, the LUT
sidebar and the native Tab7 menu, plus the P0-2 cold-boot autoscan retry.
"""

from __future__ import annotations

import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8", errors="replace")


LUT_C = read("local/modules/a7r3_lut.c")
LUT_H = read("local/modules/a7r3_lut.h")
VIEW_C = read("local/modules/a7r3_lut_view.c")
FONT_H = read("local/modules/a7r3_lut_view_font.h")
TAB7 = read("local/modules/a7r3_native_tab7.c")
ENTRY = read("local/a7r3a_entry.c")
LIFE = read("local/a7r3a_lifecycle.h")
ABI_H = read("kmod/fl4/fl4_abi.h")
GESTURE_C = read("local/modules/a7r3_gesture.c")


def define_int(src: str, name: str) -> int:
    m = re.search(rf"#define\s+{re.escape(name)}\s+(0x[0-9a-fA-F]+|\d+)[uU]?\b", src)
    if not m:
        raise AssertionError(f"missing #define {name}")
    return int(m.group(1), 0)


def function_body(src: str, needle: str) -> str:
    """Return the brace-balanced body starting at the first needle after a
    declaration.  Comments and literals are skipped so decorative braces in
    prose cannot confuse the scan."""
    start = src.index(needle)
    brace = src.index("{", start)
    depth = 0
    i = brace
    n = len(src)
    while i < n:
        c = src[i]
        if c == "/" and i + 1 < n and src[i + 1] == "/":
            j = src.find("\n", i)
            i = n if j < 0 else j + 1
            continue
        if c == "/" and i + 1 < n and src[i + 1] == "*":
            j = src.find("*/", i + 2)
            if j < 0:
                raise AssertionError("unterminated comment")
            i = j + 2
            continue
        if c in ('"', "'"):
            quote = c
            i += 1
            while i < n:
                if src[i] == "\\":
                    i += 2
                    continue
                if src[i] == quote:
                    i += 1
                    break
                i += 1
            continue
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return src[brace : i + 1]
        i += 1
    raise AssertionError(f"unbalanced function body for {needle!r}")


DETAIL_GETTERS = (
    "level",
    "mode",
    "vh",
    "bw",
    "limit",
    "crisp",
    "hi",
)


class DetailWireContract(unittest.TestCase):
    def test_userland_and_kernel_abi_are_bumped_to_3(self) -> None:
        self.assertEqual(define_int(LUT_H, "A7R3_LUT_ABI_CURRENT"), 3)
        self.assertEqual(define_int(ABI_H, "A7R3_FL4_ABI_VERSION"), 3)

    def test_detail_opcode_and_commands(self) -> None:
        self.assertEqual(define_int(ABI_H, "A7R3_LUT_FD_DETAIL"), 0x7E61)
        self.assertEqual(define_int(ABI_H, "A7R3_LUT_FD_BULB14"), 0x7E60)
        self.assertEqual(define_int(ABI_H, "A7R3_LUT_FD_STAPLE"), 0x7E63)
        for name, value in (
            ("A7R3_DETAIL_CMD_SET", 0),
            ("A7R3_DETAIL_CMD_QUERY", 1),
            ("A7R3_DETAIL_CMD_RESET", 2),
            ("A7R3_DETAIL_CMD_ARM", 3),
            ("A7R3_DETAIL_CMD_DISARM", 4),
        ):
            with self.subTest(name=name):
                self.assertEqual(define_int(ABI_H, name), value)
        self.assertIn("A7R3_LUT_FD_DETAIL", LUT_C)
        self.assertIn("A7R3_DETAIL_CMD_SET", LUT_C)
        self.assertIn("A7R3_DETAIL_CMD_ARM", LUT_C)
        self.assertIn("A7R3_DETAIL_CMD_DISARM", LUT_C)

    def test_default_seven_tuple_and_packed_bits(self) -> None:
        defaults = {}
        for field in DETAIL_GETTERS:
            m = re.search(
                rf"static int g_detail_{field}_idx\s*=\s*(\d+)\s*;", LUT_C
            )
            self.assertIsNotNone(m, f"missing default for {field}")
            defaults[field] = int(m.group(1))
        self.assertEqual(
            tuple(defaults[f] for f in DETAIL_GETTERS),
            (0, 1, 2, 2, 0, 0, 0),
        )
        # level 0 (-7), manual 1, VH 2 (0), Type3 2, limit 0, crisp 0, hi 0.
        packed = (
            (defaults["level"] & 0xF)
            | ((defaults["mode"] & 0xF) << 4)
            | ((defaults["vh"] & 0xF) << 8)
            | ((defaults["bw"] & 0xF) << 12)
            | ((defaults["limit"] & 0xF) << 16)
            | ((defaults["crisp"] & 0xF) << 20)
            | ((defaults["hi"] & 0xF) << 24)
        )
        self.assertEqual(packed, 0x00002210)
        self.assertIn("a7r3_lut_pack_detail(current_detail())", LUT_C)
        # The kernel RESET helper stays at the donor legacy default; userland
        # resets by sending an explicit SET of its own v2.4.1 tuple.
        self.assertIn("0x00072207", ABI_H)
        self.assertNotIn("A7R3_DETAIL_CMD_RESET", LUT_C)

    def test_header_declares_full_detail_api(self) -> None:
        for field in DETAIL_GETTERS:
            with self.subTest(field=field):
                self.assertRegex(
                    LUT_H, rf"int\s+a7r3_lut_detail_get_{field}\s*\(void\)"
                )
                self.assertRegex(
                    LUT_H, rf"void\s+a7r3_lut_detail_set_{field}\s*\(int\s+\w+\)"
                )
                self.assertIn(f"int a7r3_lut_detail_get_{field}(void)", LUT_C)
                self.assertIn(f"void a7r3_lut_detail_set_{field}(int idx)", LUT_C)
        for sym in (
            "a7r3_lut_detail_reset",
            "a7r3_lut_detail_available",
            "a7r3_lut_detail_sync",
            "a7r3_lut_detail_disarm",
        ):
            with self.subTest(sym=sym):
                self.assertIn(sym, LUT_H)
                self.assertIn(f"{sym}(", LUT_C)

    def test_setter_ranges_and_logs(self) -> None:
        ranges = {
            "level": 14,
            "mode": 1,
            "vh": 4,
            "bw": 4,
            "limit": 7,
            "crisp": 7,
            "hi": 4,
        }
        for field, upper in ranges.items():
            with self.subTest(field=field):
                body = function_body(LUT_C, f"void a7r3_lut_detail_set_{field}(int idx)")
                self.assertIn(f"if (idx > {upper}) idx = {upper};", body)
                self.assertIn("if (idx < 0) idx = 0;", body)
                self.assertIn(f"SDK_LUT_DETAIL_{field.upper()}=", body)
                self.assertIn("push_detail_apply();", body)

    def test_reset_assigns_v241_defaults_and_pushes(self) -> None:
        body = function_body(LUT_C, "void a7r3_lut_detail_reset(void)")
        self.assertEqual(body.count("push_detail_apply();"), 1)
        for field, value in zip(DETAIL_GETTERS, (0, 1, 2, 2, 0, 0, 0)):
            with self.subTest(field=field):
                self.assertRegex(
                    body,
                    rf"g_detail_{field}_idx\s*=\s*{value}\s*;",
                )
        self.assertIn("SDK_LUT_DETAIL_RESET=", body)


class DetailGateAndArming(unittest.TestCase):
    def test_gate_is_default_off_path(self) -> None:
        self.assertIn('#define LUT_DETAIL_GATE "/tmp_bt/addon_lutdetail"', LUT_C)
        self.assertIn("a7r3_file_exists(LUT_DETAIL_GATE)", LUT_C)
        # g_detail_armed has no non-zero initializer: FL4 + userland start off.
        self.assertIn("static int g_detail_armed;", LUT_C)
        # The userland gate is checked before arming and before any SET.
        arm = function_body(LUT_C, "static int lut_detail_arm(unsigned now)")
        self.assertIn("if (!g_lut_installed || !g_kmod_ready || g_kmod_abi < 3)", arm)
        self.assertLess(
            arm.index("g_kmod_abi < 3"),
            arm.index("kmod_write(A7R3_LUT_FD_DETAIL"),
        )
        self.assertIn("if (!lut_detail_time_due(now, g_detail_arm_next_ms))", arm)
        self.assertLess(
            arm.index("lut_detail_time_due(now, g_detail_arm_next_ms)"),
            arm.index("kmod_write(A7R3_LUT_FD_DETAIL"),
        )
        step = function_body(LUT_C, "static void lut_detail_step(unsigned now)")
        self.assertIn("gate = lut_detail_gate_observe();", step)
        self.assertIn("if (gate) {", step)
        self.assertIn("if (!g_detail_armed && !lut_detail_arm(now))", step)
        self.assertIn("(void)lut_detail_disarm_service(now);", step)
        gate_observe = function_body(LUT_C, "static int lut_detail_gate_observe(void)")
        self.assertIn("lut_detail_gate_on()", gate_observe)
        self.assertIn("g_detail_gate_seen != gate", gate_observe)
        apply = function_body(LUT_C, "static void push_detail_apply(void)")
        self.assertIn("lut_detail_mark_dirty();", apply)
        self.assertIn("lut_detail_step(a7r3_now_ms());", apply)
        self.assertLess(
            apply.index("lut_detail_mark_dirty();"),
            apply.index("lut_detail_step(a7r3_now_ms());"),
        )
        tryset = function_body(LUT_C, "static int lut_detail_try_set(unsigned now)")
        self.assertIn("A7R3_DETAIL_CMD_SET", tryset)
        self.assertIn("if (rc == 0L) {", tryset)
        self.assertGreater(
            tryset.index("g_detail_applied = 1;"), tryset.index("if (rc == 0L)")
        )
        self.assertIn("g_detail_applied = 0;", tryset)

    def test_arm_then_set_and_disarm_contract(self) -> None:
        arm = function_body(LUT_C, "static int lut_detail_arm(unsigned now)")
        self.assertIn(
            "kmod_write(A7R3_LUT_FD_DETAIL, 0UL, (unsigned long)A7R3_DETAIL_CMD_ARM)",
            arm,
        )
        self.assertIn("g_detail_armed = 1;", arm)
        self.assertIn("SDK_LUT_DETAIL_ARM=", arm)
        disarm = function_body(LUT_C, "int a7r3_lut_detail_disarm(void)")
        self.assertIn("A7R3_DETAIL_CMD_DISARM", disarm)
        self.assertIn(
            "for (tries = 0; tries < LUT_DETAIL_DISARM_TEARDOWN_TRIES; tries++)",
            disarm,
        )
        self.assertIn("if (rc == 0L) {", disarm)
        self.assertIn("g_detail_armed = 0;", disarm)
        self.assertIn("g_detail_off_clean = 1;", disarm)
        self.assertIn("SDK_LUT_DETAIL_DISARM_FAIL=", disarm)
        self.assertIn("return -1;", disarm)
        self.assertNotIn("for (;;)", disarm)
        sync = function_body(LUT_C, "void a7r3_lut_detail_sync(void)")
        self.assertIn("lut_detail_step(now);", sync)
        self.assertIn("lut_detail_disarm_service(now)", sync)
        self.assertIn("lut_detail_finish_remove();", sync)
        self.assertIn("g_lut_remove_pending", sync)
        self.assertNotIn("was_armed", sync)
        avail = function_body(LUT_C, "int a7r3_lut_detail_available(void)")
        self.assertIn("g_kmod_abi >= 3", avail)
        self.assertIn("lut_detail_gate_on()", avail)
        self.assertIn("g_lut_installed", avail)
        self.assertIn("g_detail_armed", avail)
        self.assertIn("g_detail_applied", avail)
        self.assertIn("g_detail_pending", avail)
        self.assertIn("g_lut_remove_pending", avail)

    def test_install_and_ready_arm_only_after_gate(self) -> None:
        install = function_body(LUT_C, "int a7r3_lut_install(void)")
        self.assertIn("g_lut_installed = 1;", install)
        self.assertIn("a7r3_lut_detail_reset();", install)
        self.assertGreater(
            install.index("a7r3_lut_detail_reset();"),
            install.index("g_lut_installed = 1;"),
        )
        ready = function_body(LUT_C, "int a7r3_lut_is_ready(void)")
        self.assertIn("a7r3_lut_detail_sync();", ready)
        self.assertLess(
            ready.index("try_load_bundle_internal(0)"),
            ready.index("a7r3_lut_detail_sync();"),
        )

    def test_teardown_disarms_after_view_and_before_lut_remove(self) -> None:
        order = LIFE.split("static const unsigned A7R3A_TEARDOWN_ORDER[] = {", 1)[1]
        p_view = re.search(r"\bA7R3A_LIFE_LUT_VIEW\b", order)
        p_lut = re.search(r"\bA7R3A_LIFE_LUT\b", order)
        self.assertIsNotNone(p_view)
        self.assertIsNotNone(p_lut)
        self.assertLess(p_view.start(), p_lut.start())
        remove = function_body(LUT_C, "int a7r3_lut_try_remove(void)")
        self.assertIn("if (a7r3_lut_detail_disarm() != 0)", remove)
        self.assertIn("g_lut_remove_pending = 1;", remove)
        self.assertIn("return -1;", remove)
        self.assertIn("lut_detail_finish_remove();", remove)
        self.assertLess(
            remove.index("if (a7r3_lut_detail_disarm() != 0)"),
            remove.index("lut_detail_finish_remove();"),
        )
        fail = remove.split("if (a7r3_lut_detail_disarm() != 0) {", 1)[1].split("}", 1)[0]
        self.assertNotIn("lut_detail_finish_remove", fail)
        wrapper = function_body(LUT_C, "void a7r3_lut_remove(void)")
        self.assertIn("a7r3_lut_try_remove();", wrapper)
        retire = ENTRY.split("static void retire_modules(", 1)[1].split(
            "static void abort_init(", 1
        )[0]
        lut_case = retire.split("case A7R3A_LIFE_LUT:", 1)[1].split("break;", 1)[0]
        self.assertIn("a7r3_lut_try_remove() != 0", lut_case)
        self.assertIn("deferred = 1;", lut_case)
        self.assertNotIn("a7r3_lut_remove();", lut_case)
        self.assertIn("if (deferred) {", retire)
        self.assertIn("SDK_TEARDOWN_KEEP=", retire)
        self.assertIn("continue;", retire)

    def test_entry_wiring_and_weak_core_stubs(self) -> None:
        self.assertIn('#define GATE_LUTDETAIL "/tmp_bt/addon_lutdetail"', ENTRY)
        self.assertIn('SDK_WANT_LUTDETAIL=', ENTRY)
        install_block = ENTRY.split("if (want_lut) {", 1)[1].split(
            "if (full_features) {\n        rc = a7r3_bulb14_install();", 1
        )[0]
        self.assertIn("a7r3_lut_detail_sync();", install_block)
        self.assertIn("if (live & A7R3A_LIFE_LUT)\n                a7r3_lut_detail_sync();", ENTRY)
        self.assertIn("#ifndef A7R3A_FULL_BUILD", ENTRY)
        weak = ENTRY.split("#ifndef A7R3A_FULL_BUILD", 1)[1].split(
            "#endif /* !A7R3A_FULL_BUILD */", 1
        )[0]
        for field in DETAIL_GETTERS:
            with self.subTest(field=field):
                self.assertIn(f"a7r3_lut_detail_get_{field}", weak)
                self.assertIn(f"a7r3_lut_detail_set_{field}", weak)
        self.assertIn("a7r3_lut_detail_available", weak)
        self.assertIn("a7r3_lut_detail_sync", weak)
        self.assertIn("a7r3_lut_detail_disarm", weak)
        self.assertIn("a7r3_lut_try_remove", weak)


class DetailReviewHardening(unittest.TestCase):
    def test_gate_off_unconditional_disarm_clears_cross_instance_stale(self) -> None:
        service = function_body(LUT_C, "static int lut_detail_disarm_service(unsigned now)")
        skip = "if (!g_detail_armed && g_detail_off_clean)\n        return 1;"
        self.assertIn(skip, service)
        self.assertIn("A7R3_DETAIL_CMD_DISARM", service)
        self.assertLess(service.index(skip), service.index("A7R3_DETAIL_CMD_DISARM"))
        # Only "known clean" skips the write; a BSS-clean armed mirror with
        # off_clean==0 must still send the idempotent DISARM.
        self.assertNotIn("if (!g_detail_armed)\n        return 0;", service)
        self.assertNotIn("if (!g_detail_armed)\n        return 1;", service)
        step = function_body(LUT_C, "static void lut_detail_step(unsigned now)")
        elsepart = step.split("} else {", 1)[1]
        self.assertIn("lut_detail_disarm_service(now)", elsepart)
        self.assertNotIn("g_detail_armed", elsepart)
        install = function_body(LUT_C, "int a7r3_lut_install(void)")
        self.assertIn("g_detail_off_clean = 0;", install)
        self.assertIn("g_detail_gate_seen = -1;", install)
        self.assertLess(
            install.index("g_detail_off_clean = 0;"),
            install.index("g_lut_installed = 1;"),
        )
        # Ownership is cleared only inside the rc==0 branch.  The failure log
        # comes after that branch, so state assignments before it cannot run
        # on failure.
        self.assertEqual(service.count("g_detail_armed = 0;"), 1)
        self.assertEqual(service.count("g_detail_off_clean = 1;"), 1)
        self.assertLess(
            service.index("g_detail_armed = 0;"),
            service.index("SDK_LUT_DETAIL_DISARM_RC="),
        )
        self.assertLess(
            service.index("g_detail_off_clean = 1;"),
            service.index("SDK_LUT_DETAIL_DISARM_RC="),
        )
        self.assertIn("return -1;", service)

    def test_disarm_failure_is_reported_and_removal_is_deferred(self) -> None:
        disarm = function_body(LUT_C, "int a7r3_lut_detail_disarm(void)")
        self.assertIn("SDK_LUT_DETAIL_DISARM_FAIL=", disarm)
        self.assertIn("return -1;", disarm)
        self.assertIn("LUT_DETAIL_DISARM_TEARDOWN_TRIES", disarm)
        remove = function_body(LUT_C, "int a7r3_lut_try_remove(void)")
        fail = remove.split("if (a7r3_lut_detail_disarm() != 0) {", 1)[1].split("}", 1)[0]
        self.assertIn("g_lut_remove_pending = 1;", fail)
        self.assertIn("SDK_LUT_REMOVE_DEFERRED=", fail)
        self.assertIn("return -1;", fail)
        self.assertNotIn("lut_detail_finish_remove", fail)
        self.assertNotIn("g_lut_installed = 0", fail)
        self.assertIn("lut_detail_finish_remove();", remove)
        sync = function_body(LUT_C, "void a7r3_lut_detail_sync(void)")
        pending = sync.split("if (g_lut_remove_pending) {", 1)[1]
        self.assertIn("lut_detail_disarm_service(now) == 1", pending)
        self.assertIn("lut_detail_finish_remove();", pending)
        # Entry: deferred lifecycle bit is kept and quit retries are bounded.
        self.assertIn("a7r3_lut_try_remove() != 0", ENTRY)
        self.assertIn("SDK_TEARDOWN_LUT_DEFERRED=", ENTRY)
        self.assertIn("SDK_TEARDOWN_KEEP=", ENTRY)
        self.assertIn("quit_lut_tries < 25u", ENTRY)
        self.assertIn("SDK_QUIT_RETRY=", ENTRY)
        self.assertIn("SDK_QUIT_UNRESTORED=", ENTRY)

    def test_pending_set_and_applied_tracking_retry(self) -> None:
        mark = function_body(LUT_C, "static void lut_detail_mark_dirty(void)")
        self.assertIn("g_detail_pending = 1;", mark)
        self.assertIn("g_detail_applied = 0;", mark)
        self.assertIn("g_detail_set_next_ms = 0u;", mark)
        tryset = function_body(LUT_C, "static int lut_detail_try_set(unsigned now)")
        success = tryset.split("if (rc == 0L) {", 1)[1].split("}", 1)[0]
        failure = tryset.split("if (rc == 0L) {", 1)[1].split("}", 1)[1]
        self.assertIn("g_detail_pending = 0;", success)
        self.assertIn("g_detail_applied = 1;", success)
        self.assertIn("g_detail_applied = 0;", failure)
        self.assertIn("SDK_LUT_DETAIL_RC=", failure)
        self.assertIn("lut_detail_schedule(&g_detail_set_next_ms", failure)
        self.assertIn("LUT_DETAIL_SET_RETRY_FIRST_MS", failure)
        self.assertIn("LUT_DETAIL_SET_RETRY_MAX_MS", failure)
        self.assertIn("if (!lut_detail_time_due(now, g_detail_set_next_ms))", tryset)
        step = function_body(LUT_C, "static void lut_detail_step(unsigned now)")
        self.assertIn("if (g_detail_pending)\n            (void)lut_detail_try_set(now);", step)
        avail = function_body(LUT_C, "int a7r3_lut_detail_available(void)")
        self.assertIn("g_detail_applied && !g_detail_pending", avail)

    def test_arm_permanent_failure_is_backed_off_and_gate_edge_resets(self) -> None:
        arm = function_body(LUT_C, "static int lut_detail_arm(unsigned now)")
        self.assertIn("if (!lut_detail_time_due(now, g_detail_arm_next_ms))", arm)
        after_fail = arm.split("SDK_LUT_DETAIL_ARM_RC=", 1)[1]
        self.assertIn("lut_detail_schedule(&g_detail_arm_next_ms", after_fail)
        self.assertIn("g_detail_arm_backoff_ms", after_fail)
        self.assertIn("LUT_DETAIL_ARM_RETRY_FIRST_MS", after_fail)
        self.assertIn("LUT_DETAIL_ARM_RETRY_MAX_MS", after_fail)
        self.assertNotIn("lut_detail_arm(", after_fail)
        self.assertNotIn("for (", arm)
        self.assertNotIn("while (", arm)
        observe = function_body(LUT_C, "static int lut_detail_gate_observe(void)")
        gate_on = observe.split("if (gate) {", 1)[1].split("}", 1)[0]
        self.assertIn("g_detail_arm_next_ms = 0u;", gate_on)
        self.assertIn("g_detail_arm_backoff_ms = 0;", gate_on)
        self.assertIn("g_detail_set_next_ms = 0u;", gate_on)
        self.assertIn("g_detail_set_backoff_ms = 0;", gate_on)
        # A permanent ARM failure leaves armed=0/applied=0, so UI stays gray.
        avail = function_body(LUT_C, "int a7r3_lut_detail_available(void)")
        self.assertIn("g_detail_armed", avail)
        self.assertIn("g_detail_applied", avail)

    def test_schedule_is_capped_exponential_and_time_wrapped(self) -> None:
        sched = function_body(LUT_C, "static void lut_detail_schedule(unsigned *next_ms,")
        self.assertIn("if (*backoff_ms < (int)first_ms)", sched)
        self.assertIn("b <<= 1;", sched)
        self.assertIn("if (b > max_ms)", sched)
        self.assertIn("*next_ms = now + b;", sched)
        due = function_body(LUT_C, "static int lut_detail_time_due(unsigned now, unsigned next_ms)")
        self.assertIn("next_ms == 0u || (int)(now - next_ms) >= 0", due)

    def test_entry_sfx_poll_is_100ms(self) -> None:
        self.assertIn("if ((unsigned)(now - last_sfx_ms) >= 100u) {", ENTRY)
        self.assertNotIn("last_sfx_ms) >= 500u", ENTRY)

    def test_view_tick_drops_detail_page_and_focus_when_gate_lost(self) -> None:
        tick = function_body(VIEW_C, "void a7r3_lut_view_tick(void)")
        idx = tick.index("if (!detail_ui_enabled()) {")
        block = tick[idx:].split("if (g_req_confirm_close)", 1)[0]
        self.assertIn("if (g_page == LV_PAGE_DETAIL) {", block)
        self.assertIn("g_page = LV_PAGE_MAIN;", block)
        self.assertIn("g_detail_focus = LV_DETAIL_ROW_LEVEL;", block)
        self.assertIn("g_focus = LV_ROW_LUT;", block)
        self.assertIn("g_dirty = 1;", block)
        self.assertLess(tick.index("if (!g_open)"), tick.index("if (!detail_ui_enabled()) {"))
        self.assertLess(
            tick.index("if (!detail_ui_enabled()) {"), tick.index("if (g_open && g_dirty)")
        )


class DetailResetSemantics(unittest.TestCase):
    def test_select_resets_only_on_actual_change(self) -> None:
        body = function_body(LUT_C, "void a7r3_lut_select(int idx)")
        self.assertIn("changed = (g != g_selected_idx);", body)
        self.assertLess(
            body.index("changed = (g != g_selected_idx);"),
            body.index("g_selected_idx = g;"),
        )
        self.assertIn("if (changed)\n        a7r3_lut_detail_reset();", body)
        self.assertLess(
            body.index("a7r3_lut_detail_reset();"),
            body.index("push_live_apply();"),
        )
        self.assertIn("int changed;", body)

    def test_set_pack_resets_only_when_current_look_becomes_invisible(self) -> None:
        body = function_body(LUT_C, "void a7r3_lut_set_pack(int idx)")
        branch = body.split(
            "if (g_selected_idx != 0 && lut_global_to_visible(g_selected_idx) == 0) {",
            1,
        )[1].split("}", 1)[0]
        self.assertIn("g_selected_idx = 0;", branch)
        self.assertIn("a7r3_lut_detail_reset();", branch)
        self.assertIn("push_live_apply();", branch)
        self.assertEqual(body.count("a7r3_lut_detail_reset();"), 1)

    def test_rescan_success_resets_before_push_but_failure_preserves(self) -> None:
        body = function_body(LUT_C, "static int try_load_bundle_internal(int prefer_sd)")
        self.assertEqual(body.count("a7r3_lut_detail_reset();"), 1)
        self.assertIn("g_num_looks = new_cnt;", body)
        self.assertLess(
            body.index("g_num_looks = new_cnt;"),
            body.index("a7r3_lut_detail_reset();"),
        )
        self.assertLess(
            body.index("a7r3_lut_detail_reset();"),
            body.index("push_live_apply();"),
        )
        failed = body.split("if (!found) {", 1)[1].split("return 0;", 1)[0]
        self.assertNotIn("a7r3_lut_detail_reset()", failed)
        self.assertIn("g_selected_idx = 0;", body)

    def test_lut_reset_also_resets_detail(self) -> None:
        body = function_body(LUT_C, "void a7r3_lut_reset(void)")
        self.assertIn("a7r3_lut_detail_reset();", body)
        self.assertLess(
            body.index("a7r3_lut_detail_reset();"),
            body.index("push_live_apply();"),
        )


class LutViewDetailUi(unittest.TestCase):
    def test_main_panel_has_8th_detail_row_and_7_row_subpage(self) -> None:
        self.assertIn("#define LV_ROW_DETAIL       7", VIEW_C)
        self.assertRegex(VIEW_C, r"#define LV_ROW_COUNT\s+8\b")
        self.assertRegex(VIEW_C, r"#define LV_DETAIL_ROW_COUNT\s+7\b")
        for row in ("LEVEL", "MODE", "VH", "BW", "LIMIT", "CRISP", "HI"):
            self.assertIn(f"#define LV_DETAIL_ROW_{row}", VIEW_C)
        self.assertIn("render_detail_entry_row();", VIEW_C)
        self.assertIn("render_detail_param_row(i", VIEW_C)
        self.assertIn("LV_GLYPH_DET_HINT", VIEW_C)

    def test_detail_ui_requires_abi3_and_gate(self) -> None:
        body = function_body(VIEW_C, "static int detail_ui_enabled(void)")
        self.assertIn("g_cur_lut > 0", body)
        self.assertIn("a7r3_lut_get_abi() >= 3", body)
        self.assertIn("a7r3_lut_detail_available()", body)

    def test_main_row_level_and_all_detail_setters_are_wired(self) -> None:
        for field in DETAIL_GETTERS:
            with self.subTest(field=field):
                self.assertIn(f"a7r3_lut_detail_get_{field}()", VIEW_C)
                self.assertIn(f"a7r3_lut_detail_set_{field}(", VIEW_C)
        main_adjust = function_body(VIEW_C, "static void adjust_focused(int delta)")
        detail_case = main_adjust.split("case LV_ROW_DETAIL:", 1)[1].split(
            "default:", 1
        )[0]
        self.assertIn("a7r3_lut_detail_set_level(nv);", detail_case)
        self.assertIn("a7r3_lut_detail_get_level()", detail_case)
        dpage = function_body(VIEW_C, "static void adjust_detail_focused(int delta)")
        self.assertEqual(dpage.count("a7r3_lut_detail_set_"), 7)

    def test_snapshot_restores_all_seven_detail_fields(self) -> None:
        save = function_body(VIEW_C, "static void save_lut_snapshot(void)")
        restore = function_body(VIEW_C, "static void restore_lut_snapshot(void)")
        for field in DETAIL_GETTERS:
            with self.subTest(field=field):
                self.assertIn(f"g_snap_detail_{field}", save)
                self.assertRegex(
                    save, rf"g_snap_detail_{field}\s*=\s*g_cur_detail_{field};"
                )
                self.assertIn(
                    f"a7r3_lut_detail_set_{field}(g_snap_detail_{field});", restore
                )

    def test_enter_menu_back_and_close_semantics(self) -> None:
        main_handler = function_body(VIEW_C, "static void handle_nav_key(unsigned code)")
        self.assertIn("if (g_page == LV_PAGE_DETAIL) {", main_handler)
        self.assertIn("case A7R3_KEY_ENTER:\n            close_panel(1);", main_handler)
        self.assertIn("case A7R3_KEY_MENU:\n            detail_back_to_main();", main_handler)
        self.assertIn("case A7R3_KEY_MENU:\n        close_panel(0);", main_handler)
        self.assertIn(
            "if (g_focus == LV_ROW_DETAIL && detail_ui_enabled())\n            open_detail_page();",
            main_handler,
        )
        self.assertIn("detail_back_to_main();", main_handler)
        back = function_body(VIEW_C, "static void detail_back_to_main(void)")
        self.assertIn("g_page = LV_PAGE_MAIN;", back)
        self.assertIn("g_focus = LV_ROW_DETAIL;", back)
        self.assertIn("g_dirty = 1;", back)

    def test_font_has_all_new_detail_glyphs(self) -> None:
        for glyph in (
            "LV_GLYPH_LUT_DETAIL",
            "LV_GLYPH_DET_LEVEL",
            "LV_GLYPH_DET_MODE",
            "LV_GLYPH_DET_VH",
            "LV_GLYPH_DET_BW",
            "LV_GLYPH_DET_LIMIT",
            "LV_GLYPH_DET_CRISP",
            "LV_GLYPH_DET_HI",
            "LV_GLYPH_DET_HINT",
        ):
            with self.subTest(glyph=glyph):
                self.assertIn(glyph, FONT_H)
        # Font data must live in the fallback header only, not in a stub view.
        self.assertNotIn("g_lv_glyph_det_level_data", VIEW_C)


class NativeDetailMenu(unittest.TestCase):
    DETAIL_PROC = (
        "PROC_ID_EXT_LUTDETAIL_SUBMENU",
        "PROC_ID_EXT_LUTDETAIL_LEVEL",
        "PROC_ID_EXT_LUTDETAIL_MODE",
        "PROC_ID_EXT_LUTDETAIL_VH",
        "PROC_ID_EXT_LUTDETAIL_BW",
        "PROC_ID_EXT_LUTDETAIL_LIMIT",
        "PROC_ID_EXT_LUTDETAIL_CRISP",
        "PROC_ID_EXT_LUTDETAIL_HI",
        "PROC_ID_EXT_LUTDETAIL_ADJ_SUBMENU",
    )

    def test_new_proc_ids_are_unique_and_extend_max(self) -> None:
        values = {}
        for name in self.DETAIL_PROC:
            values[name] = define_int(TAB7, name)
        self.assertEqual(values["PROC_ID_EXT_LUTDETAIL_SUBMENU"], 0x7F38)
        self.assertEqual(values["PROC_ID_EXT_LUTDETAIL_HI"], 0x7F3F)
        self.assertEqual(values["PROC_ID_EXT_LUTDETAIL_ADJ_SUBMENU"], 0x7F40)
        # P1-1 (V1.83) appended dcal ids 0x7f41..0x7f48 and moved MAX up; the
        # LUT Detail block itself is unchanged at 0x7f38..0x7f40.
        # 0x7f49 (LUT name language) and 0x7f4a..0x7f50 (focus bracket) were
        # appended later; 0x7f38..0x7f40 LUT Detail block is unchanged.
        self.assertEqual(define_int(TAB7, "PROC_ID_EXT_MAX"), 0x7F50)
        existing = {}
        for m in re.finditer(
            r"#define\s+(PROC_ID_EXT_[A-Z0-9_]+)\s+(0x[0-9a-fA-F]+)", TAB7
        ):
            name, value = m.group(1), int(m.group(2), 0)
            if name in self.DETAIL_PROC or name == "PROC_ID_EXT_MAX":
                continue
            existing[name] = value
        for name, value in values.items():
            with self.subTest(name=name):
                self.assertNotIn(value, existing.values())
        self.assertNotIn(0x7F38, existing.values())
        self.assertNotIn(0x7F40, existing.values())

    def test_synthetic_string_range_avoids_existing_blocks(self) -> None:
        detail_ids = {}
        for m in re.finditer(
            r"#define\s+(STR_SYN_LUTDET_[A-Z0-9_]+)\s+(0x7f01[0-9a-fA-F]+)", TAB7
        ):
            detail_ids[m.group(1)] = int(m.group(2), 0)
        self.assertEqual(detail_ids["STR_SYN_LUTDET_T"], 0x7F010280)
        self.assertEqual(detail_ids["STR_SYN_LUTDET_HI_BASE"], 0x7F0102BF)
        # Highest label: HI base + 4, one below the old end of the synthetic
        # range used before the EV block.
        self.assertEqual(max(detail_ids.values()) + 4, 0x7F0102C3)
        self.assertGreater(min(detail_ids.values()), 0x7F01027C)  # DCAL labels end
        self.assertLess(max(detail_ids.values()) + 4, 0x7F010300)  # EV block start
        for existing in (
            "STR_SYN_LUT_ITEM_BASE",
            "STR_SYN_LUT_PACK_BASE",
            "STR_SYN_DCAL_LVL_BASE",
            "STR_SYN_EV_HOLD_BASE",
        ):
            with self.subTest(existing=existing):
                base = define_int(TAB7, existing)
                span = {
                    "STR_SYN_LUT_ITEM_BASE": 65,
                    "STR_SYN_LUT_PACK_BASE": 9,
                    "STR_SYN_DCAL_LVL_BASE": 61,
                    "STR_SYN_EV_HOLD_BASE": 9,
                }[existing]
                for name, value in detail_ids.items():
                    self.assertFalse(base <= value < base + span, (name, existing))
        # The text hook already accepts up to 0x7f0103ff.
        self.assertIn("res_id <= 0x7f0103ffu", TAB7)

    def test_independent_two_page_submenu_not_nested_in_lut_params(self) -> None:
        lut_page = TAB7.split("static struct cmn_setting_node g_sub_lut_p1_nodes[5];", 1)[1]
        lut_page = lut_page.split("static struct cmn_setting_node g_sub_lut_pages[2];", 1)[0]
        self.assertNotIn("g_sub_lut_detail", lut_page)
        # Page 3 stays exactly as before (no LUT Detail row).  The dedicated
        # LUT Detail submenu is the first child of Tab7 page 4; the opt-in
        # focus-bracket submenu is appended as the second row.
        self.assertIn("static struct cmn_setting_node g_p3_nodes[6];", TAB7)
        self.assertNotIn(
            "zero_node(&g_p3_nodes[6],", TAB7
        )
        self.assertIn(
            "static void *g_p4_ptrs[2] = { &g_sub_lut_detail_root, &g_sub_fb_root };", TAB7
        )
        self.assertIn(
            "zero_node(&g_page_nodes[3], node_vptr, g_p4_ptrs, 2, &g_page4_props);",
            TAB7,
        )
        self.assertIn(
            "zero_node(&g_page_nodes[2], node_vptr, g_p3_ptrs, 6, &g_page3_props);",
            TAB7,
        )
        self.assertIn(
            "zero_node(&g_tab7_node, node_vptr, g_tab7_page_ptrs, 4, &g_tab7_props);",
            TAB7,
        )
        self.assertIn("static void *g_tab7_page_ptrs[4] = {", TAB7)
        self.assertIn("static struct cmn_setting_node g_page_nodes[4];", TAB7)
        self.assertIn("{ 0x0b, 1, 4u },", TAB7)
        # The page-4 row is the style-3 categorized submenu node (2 pages),
        # built before it is linked into page 4.
        self.assertIn(
            "zero_node(&g_sub_lut_detail_root, node_vptr, g_sub_lut_detail_page_ptrs, 2,"
            " &g_sub_lut_detail_root_props);",
            TAB7,
        )
        self.assertLess(
            TAB7.index(
                "zero_node(&g_sub_lut_detail_root, node_vptr, g_sub_lut_detail_page_ptrs, 2,"
            ),
            TAB7.index("zero_node(&g_page_nodes[3], node_vptr, g_p4_ptrs, 2,"),
        )
        self.assertIn(
            "zero_node(&g_sub_lut_detail_page, node_vptr, g_sub_lut_detail_row_ptrs, 4,"
            " &g_subpage_props);",
            TAB7,
        )
        self.assertIn(
            "zero_node(&g_sub_lut_detail_adj_page, node_vptr,"
            " g_sub_lut_detail_field_ptrs, 3, &g_subpage_props);",
            TAB7,
        )
        for row in (
            "g_lutdet_level_row",
            "g_lutdet_mode_row",
            "g_lutdet_vh_row",
            "g_lutdet_bw_row",
            "g_lutdet_limit_row",
            "g_lutdet_crisp_row",
            "g_lutdet_hi_row",
        ):
            self.assertIn(row, TAB7)
        self.assertIn("DECL_SUBMENU_ITEM(g_sub_lut_detail_root,", TAB7)
        self.assertIn('return "LUT细节";', TAB7)
        for label in (
            "细节等级",
            "模式",
            "V/H 平衡",
            "B/W 平衡",
            "限制",
            "Crispening",
            "高亮细节",
        ):
            with self.subTest(label=label):
                self.assertIn(label, TAB7)

    def test_all_seven_fields_get_set_and_grayout(self) -> None:
        for field in DETAIL_GETTERS:
            with self.subTest(field=field):
                self.assertIn(f"case PROC_ID_EXT_LUTDETAIL_{field.upper()}:", TAB7)
                self.assertIn(f"a7r3_lut_detail_get_{field}()", TAB7)
                self.assertIn(f"a7r3_lut_detail_set_{field}(val)", TAB7)
        self.assertIn("static int is_lut_detail_proc(int proc_id)", TAB7)
        self.assertEqual(TAB7.count("!lut_detail_is_available()"), 2)
        helper = function_body(TAB7, "static int lut_detail_is_available(void)")
        self.assertIn("a7r3_lut_get_selected() > 0", helper)
        self.assertIn("a7r3_lut_get_abi() >= 3", helper)
        self.assertIn("a7r3_lut_detail_available()", helper)
        # The LUT-params categorized submenu remains untouched/independent.
        self.assertIn("DECL_SUBMENU_ITEM(g_sub_lut_root,", TAB7)
        self.assertIn("g_sub_lut_nodes[6]", TAB7)

    def test_detail_option_table_sizes(self) -> None:
        expected = {
            "STR_SYN_LUTDET_LEVEL_BASE": "15u",
            "STR_SYN_LUTDET_MODE_BASE": "2u",
            "STR_SYN_LUTDET_VH_BASE": "5u",
            "STR_SYN_LUTDET_BW_BASE": "5u",
            "STR_SYN_LUTDET_LIMIT_BASE": "8u",
            "STR_SYN_LUTDET_CRISP_BASE": "8u",
            "STR_SYN_LUTDET_HI_BASE": "5u",
        }
        for base, count in expected.items():
            with self.subTest(base=base):
                m = re.search(
                    rf"&g_lutdet_opt_recs\[LUTDET_OPT_[A-Z]+\],.*?"
                    rf"({re.escape(count)},\s*{base})",
                    TAB7,
                    re.S,
                )
                self.assertIsNotNone(m, base)
        self.assertIn("LUTDET_OPT_COUNT = 48", TAB7)

    def test_page4_is_reachable_by_native_pages_and_existing_swipe_helper(self) -> None:
        # Native category paging reads g_tab7_node.count (now 4) and the page
        # property (0x0b) on each page.  No page-index cache is keyed to 3.
        self.assertIn("static struct cmn_setting_node g_page_nodes[4];", TAB7)
        self.assertIn("static void *g_tab7_page_ptrs[4] = {", TAB7)
        self.assertIn(
            "zero_node(&g_tab7_node, node_vptr, g_tab7_page_ptrs, 4, &g_tab7_props);",
            TAB7,
        )
        self.assertIn("{ 0x0b, 1, 4u },", TAB7)
        # Touch left/right arrows in menu_touch only synthesize KEY_LEFT/RIGHT;
        # the native 4-page node tree handles the actual page wrap.  Horizontal
        # menu swipes are owned by gesture.c (fire_swipe -> KEY_LEFT/RIGHT),
        # so no menu_touch change is needed for page 4.
        swipe = function_body(GESTURE_C, "static void fire_swipe(int dx)")
        self.assertIn("a7r3_menu_touch_menu_open()", swipe)
        self.assertIn("(dx > 0) ? A7R3_KEY_LEFT : A7R3_KEY_RIGHT", swipe)
        self.assertIn("a7r3_input_send_key_click(key, 20u);", swipe)


class LutAutoscanRetry(unittest.TestCase):
    def test_autoscan_state_is_installed(self) -> None:
        self.assertIn("static int g_tab7_lut_autoscan_done;", TAB7)
        self.assertIn("static int g_tab7_lut_autoscan_tries;", TAB7)

    def test_autoscan_runs_before_real_mlt_update(self) -> None:
        body = function_body(TAB7, "static int tab7_mlt_update_hook(void *self)")
        self.assertLess(
            body.index("g_tab7_lut_autoscan_tries++"),
            body.index("a7r3_lut_rescan_sd_sync()"),
        )
        self.assertLess(
            body.index("a7r3_lut_rescan_sd_sync()"), body.index("g_real_mlt_update(self)")
        )
        self.assertLess(body.index("SDK_LUT_AUTOSCAN_TRY="), body.index("g_real_mlt_update(self)"))
        self.assertIn(
            "if (!g_tab7_lut_autoscan_done && a7r3_lut_is_ready() && "
            "a7r3_lut_count() <= 1 &&\n        g_tab7_lut_autoscan_tries < 8) {",
            body,
        )
        self.assertIn(
            "a7r3_log_hex(\"SDK_LUT_AUTOSCAN_TRY=\", "
            "(unsigned long)(unsigned)g_tab7_lut_autoscan_tries);",
            body,
        )
        self.assertLess(
            body.index("g_tab7_lut_autoscan_tries++"),
            body.index("SDK_LUT_AUTOSCAN_TRY="),
        )
        self.assertLess(
            body.index("SDK_LUT_AUTOSCAN_TRY="),
            body.index("a7r3_lut_rescan_sd_sync()"),
        )
        self.assertLess(
            body.index("a7r3_lut_rescan_sd_sync()"),
            body.index("format_lut_scan_strings(cnt);"),
        )

    def test_only_success_latches_done_and_syncs_counts(self) -> None:
        body = function_body(TAB7, "static int tab7_mlt_update_hook(void *self)")
        block = body.split("if (!g_tab7_lut_autoscan_done", 1)[1].split(
            "T7_MARK(0x37);", 1
        )[0]
        self.assertEqual(block.count("g_tab7_lut_autoscan_done = 1;"), 2)
        success = block.split("if (cnt > 1 || a7r3_lut_count() > 1) {", 1)[1]
        success, giveup = success.split("} else if (g_tab7_lut_autoscan_tries >= 8) {", 1)
        self.assertIn("g_tab7_lut_autoscan_done = 1;", success)
        self.assertIn("SDK_LUT_AUTOSCAN_OK=", success)
        self.assertIn("NODE_LUT_SEL->count = a7r3_lut_count();", success)
        self.assertIn("NODE_LUT_PACK->count = a7r3_lut_pack_count();", success)
        self.assertIn("g_tab7_lut_autoscan_done = 1;", giveup)
        self.assertIn("SDK_LUT_AUTOSCAN_GIVEUP=", giveup)
        self.assertIn(">= 8", block.split("else if", 1)[1])
        # No done latch in the empty-result branch: the only assignments are
        # the success branch and the >=8 give-up branch.
        empty_branch = block.split(
            "if (cnt > 1 || a7r3_lut_count() > 1) {", 1
        )[0]
        self.assertNotIn("g_tab7_lut_autoscan_done = 1", empty_branch)

    def test_explicit_scan_paths_and_eol_untouched(self) -> None:
        popup = function_body(TAB7, "static int tab7_popup_open_hook(")
        self.assertIn("node == NODE_LUT_PACK", popup)
        self.assertIn("node == NODE_LUT_SEL", popup)
        self.assertGreaterEqual(popup.count("a7r3_lut_rescan_sd_sync()"), 2)


if __name__ == "__main__":
    unittest.main()
