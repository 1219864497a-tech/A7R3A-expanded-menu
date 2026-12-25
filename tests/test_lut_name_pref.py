"""Static checks for the always-on LUT name-language preference store.

The full CONFIG.CFG feature stays opt-in.  The name language must persist
across a cold boot without /tmp_bt/addon_config by using its own tiny
A7R3EXT\\LUTNAME.CFG file through the already-verified SD-only pf2_* path.
"""
from __future__ import annotations

import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8", errors="replace")


CFG_C = read("local/modules/a7r3_config.c")
CFG_H = read("local/modules/a7r3_config.h")
ENTRY = read("local/a7r3a_entry.c")
STUBS = read("local/a7r3a_stubs.c")


def body(src: str, signature: str) -> str:
    start = src.index(signature)
    brace = src.index("{", start)
    depth = 0
    i = brace
    while i < len(src):
        c = src[i]
        if c == "/" and i + 1 < len(src) and src[i + 1] == "/":
            j = src.find("\n", i)
            i = len(src) if j < 0 else j + 1
            continue
        if c == "/" and i + 1 < len(src) and src[i + 1] == "*":
            j = src.find("*/", i + 2)
            i = len(src) if j < 0 else j + 2
            continue
        if c in ('"', "'"):
            quote = c
            i += 1
            while i < len(src):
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
    raise AssertionError(f"unbalanced {signature!r}")


class LutNamePrefStore(unittest.TestCase):
    def test_tiny_store_has_its_own_file_and_capacity(self) -> None:
        self.assertIn('#define CFG_LUTNAME_SD_REL   "A7R3EXT\\\\LUTNAME.CFG"', CFG_C)
        self.assertIn("#define CFG_LUTNAME_CAP      64u", CFG_C)
        self.assertIn("g_lutname_ready", CFG_C)
        self.assertIn("g_lutname_saved", CFG_C)
        self.assertIn(r"A7R3EXT\LUTNAME.CFG", CFG_H)  # documented in the API header

    def test_generic_sd_helpers_are_parameterized_by_relative_path(self) -> None:
        self.assertIn("static int read_file(const char *rel, char *buf, unsigned cap)", CFG_C)
        self.assertIn("static int write_file(const char *rel, const char *buf, unsigned len)", CFG_C)
        rd = body(CFG_C, "static int read_file(")
        wr = body(CFG_C, "static int write_file(")
        self.assertIn("const char *s = rel;", rd)
        self.assertIn("s = rel;", wr)
        self.assertNotIn("CFG_SD_REL;", rd)
        self.assertNotIn("CFG_SD_REL;", wr)
        self.assertIn("read_file(CFG_SD_REL, g_cur, CFG_CAP)", CFG_C)
        self.assertIn("write_file(CFG_SD_REL, g_cur, (unsigned)n)", CFG_C)

    def test_install_reads_only_tiny_file_into_name_language(self) -> None:
        fn = body(CFG_C, "int a7r3_lutname_install(void)")
        self.assertIn("bind_fsys()", fn)
        self.assertIn("read_file(CFG_LUTNAME_SD_REL, buf, CFG_LUTNAME_CAP)", fn)
        self.assertIn("load_file(buf)", fn)
        self.assertIn("g_lutname_saved = a7r3_lut_get_name_lang();", fn)
        self.assertIn("g_lutname_ready = 1;", fn)
        # The names-only path never collects/writes the full CONFIG.CFG.
        self.assertNotIn("collect(", fn)
        self.assertNotIn("CFG_SD_REL", fn)
        # Existing full-config loader remains the only user of CFG_SD_REL read.
        self.assertIn("read_file(CFG_SD_REL, g_cur, CFG_CAP)", body(CFG_C, "int a7r3_config_install(void)"))

    def test_format_is_a_plain_key_value_file_for_one_key(self) -> None:
        fn = body(CFG_C, "static unsigned lutname_format(")
        self.assertIn('"version=1\\nlut.name_lang="', fn)
        self.assertIn("append_int(buf, &pos, CFG_LUTNAME_CAP, value);", fn)
        self.assertIn('"\\nend=1\\n"', fn)
        # The full config table still owns the same key when config is enabled.
        self.assertIn('{ "lut.name_lang", 0, 1, r_lut, a7r3_lut_get_name_lang, a7r3_lut_set_name_lang }', CFG_C)

    def test_tick_debounces_then_writes_only_the_name_file(self) -> None:
        tick = body(CFG_C, "void a7r3_lutname_tick(void)")
        self.assertIn("if (!g_lutname_ready) return;", tick)
        self.assertIn("cur = a7r3_lut_get_name_lang();", tick)
        self.assertIn("if (cur == g_lutname_saved)", tick)
        self.assertIn("250u", tick)
        self.assertIn("1500u", tick)
        self.assertIn("write_file(CFG_LUTNAME_SD_REL, buf, lutname_format(buf, cur))", tick)
        self.assertIn("g_lutname_saved = cur;", tick)
        self.assertIn('a7r3_log_hex("SDK_LUTNAME_SAVE=", 1UL);', tick)
        self.assertNotIn("CFG_SD_REL", tick.replace("CFG_LUTNAME_SD_REL", ""))
        # config_tick drives the tiny store even though g_ready (full config) stays 0.
        ct = body(CFG_C, "void a7r3_config_tick(void)")
        self.assertTrue(ct.lstrip("{").lstrip().startswith("unsigned now;"))
        self.assertIn("a7r3_lutname_tick();", ct)
        self.assertLess(ct.index("a7r3_lutname_tick();"), ct.index("if (!g_ready) return;"))

    def test_remove_flushes_pending_value_then_clears(self) -> None:
        rm = body(CFG_C, "void a7r3_lutname_remove(void)")
        self.assertIn("if (!g_lutname_ready) return;", rm)
        self.assertIn("cur = a7r3_lut_get_name_lang();", rm)
        self.assertIn("write_file(CFG_LUTNAME_SD_REL, buf, lutname_format(buf, cur))", rm)
        self.assertIn("g_lutname_ready = 0;", rm)
        self.assertIn("a7r3_lutname_remove();", body(CFG_C, "void a7r3_config_remove(void)"))

    def test_entry_uses_names_only_store_when_full_config_gate_is_off(self) -> None:
        self.assertIn("want_config  = full_features && a7r3_file_exists(GATE_CONFIG);", ENTRY)
        block = ENTRY.split("} else if (full_features) {", 1)[1].split("/* Terminal success marker", 1)[0]
        self.assertIn('a7r3_log_str("SDK_CFG_SKIPPED_OPT_IN\\n");', block)
        self.assertIn("rc = a7r3_lutname_install();", block)
        self.assertIn("live |= A7R3A_LIFE_CONFIG;", block)
        self.assertIn('SDK_LUTNAME_INSTALLED=', block)
        # On install failure, the lifecycle bit is not set.
        fail = block.split("if (rc == 0) {", 1)[1]
        self.assertLess(fail.index("live |= A7R3A_LIFE_CONFIG;"), fail.index("} else {"))
        # Tick/teardown still flow through the existing lifecycle bit.
        self.assertIn("if (live & A7R3A_LIFE_CONFIG)", ENTRY)
        self.assertIn("case A7R3A_LIFE_CONFIG:   a7r3_config_remove();", ENTRY)

    def test_declarations_and_weak_stubs_exist(self) -> None:
        for decl in ("int  a7r3_lutname_install(void);", "void a7r3_lutname_tick(void);",
                     "void a7r3_lutname_remove(void);"):
            self.assertIn(decl, CFG_H)
        self.assertIn("WEAK int  a7r3_lutname_install(void) { return -1; }", STUBS)
        self.assertIn("WEAK void a7r3_lutname_tick(void) {}", STUBS)
        self.assertIn("WEAK void a7r3_lutname_remove(void) {}", STUBS)

    def test_still_sd_only_no_flash_or_backup_path_added(self) -> None:
        # After the header comment, no forbidden Flash/Backup symbols exist.
        code = CFG_C.split("*/", 1)[1]
        self.assertNotIn("Backup_", code)
        self.assertNotIn("/dev/nflash", code.split("static int acquire(", 1)[0])
        self.assertNotIn("a7r3_open(", code)  # only the Fsys pf2/FAT path
        # Only the two relative SD paths exist; no absolute/FatFs host path.
        self.assertEqual(CFG_C.count('"A7R3EXT\\\\'), 2)


if __name__ == "__main__":
    unittest.main()
