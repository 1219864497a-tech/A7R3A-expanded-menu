"""Checks for the selectable LUT name language (original / pure Chinese).

The alias table is display-only.  It must cover every bundled upstream look
and every bundled pack, contain no Latin letters, fit the 32-byte label
buffers, and feed both the native menu and the floating sidebar (which has
its own generated 14px CJK glyph table for pure-Chinese look names).
"""

from __future__ import annotations

import re
import struct
import unicodedata
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADER_REL = "local/modules/a7r3_lut_zh_names.h"
LUT_C = (ROOT / "local/modules/a7r3_lut.c").read_text(encoding="utf-8")
LUT_H = (ROOT / "local/modules/a7r3_lut.h").read_text(encoding="utf-8")
TAB7 = (ROOT / "local/modules/a7r3_native_tab7.c").read_text(encoding="utf-8")
CFG = (ROOT / "local/modules/a7r3_config.c").read_text(encoding="utf-8")
VIEW = (ROOT / "local/modules/a7r3_lut_view.c").read_text(encoding="utf-8")
VIEW_ZH_FONT = (ROOT / "local/modules/a7r3_lut_view_zh_names_font.h").read_text(encoding="utf-8")
STUBS = (ROOT / "local/a7r3a_stubs.c").read_text(encoding="utf-8")
HEADER = (ROOT / HEADER_REL).read_text(encoding="utf-8")

ENTRY = 2156
PURE_RE = re.compile(r"^[\u4e00-\u9fff0-9 ]+$")


def parse_aliases(var: str) -> list[tuple[str, str]]:
    m = re.search(
        rf"static const struct lut_zh_alias {re.escape(var)}\[\]\s*=\s*\{{(.*?)\n\}};",
        HEADER,
        re.S,
    )
    if not m:
        raise AssertionError(f"alias table not found: {var}")
    body = re.sub(r"/\*.*?\*/", "", m.group(1), flags=re.S)
    return re.findall(r'"([^"]+)"\s*,\s*"([^"]+)"', body)


def bundled_packs() -> dict[str, list[tuple[str, str]]]:
    packs: dict[str, list[tuple[str, str]]] = {}
    for path in sorted((ROOT / "lut").glob("a7r3_looks_*.bin")):
        data = path.read_bytes()
        magic, version, count, entry_size = struct.unpack_from("<8sIII", data, 0)
        assert magic == b"ZVLOOK01" and version == 1 and entry_size == ENTRY
        assert len(data) == 20 + count * ENTRY + 4
        rows = []
        for i in range(count):
            entry = data[20 + i * ENTRY : 20 + (i + 1) * ENTRY]
            look_id = entry[:32].split(b"\0", 1)[0].decode("utf-8")
            display = entry[32:96].split(b"\0", 1)[0].decode("utf-8")
            rows.append((look_id, display))
        short = path.name[len("a7r3_looks_") : -len(".bin")]
        packs[short] = rows
    return packs


PACKS = bundled_packs()
LOOK_ALIASES = parse_aliases("a7r3_lut_look_zh_aliases")
PACK_ALIASES = parse_aliases("a7r3_lut_pack_zh_aliases")


def display_columns(text: str) -> int:
    return sum(2 if unicodedata.east_asian_width(ch) in ("W", "F") else 1 for ch in text)


class LutChineseDisplayNames(unittest.TestCase):
    def test_pack_alias_table_covers_the_six_bundled_packs(self) -> None:
        self.assertEqual(len(PACKS), 6)
        keys = [k for k, _ in PACK_ALIASES]
        self.assertEqual(len(keys), len(set(keys)))
        self.assertEqual({k.lower() for k in keys}, set(PACKS))
        for en, zh in PACK_ALIASES:
            self.assertNotEqual(en, zh)
            self.assertLessEqual(len(zh.encode("utf-8")), 31, zh)

    def test_look_alias_table_covers_all_60_bundled_looks_exactly_once(self) -> None:
        bundled = [display for rows in PACKS.values() for _, display in rows]
        self.assertEqual(len(bundled), 60)
        self.assertEqual(len(set(bundled)), 60)
        keys = [k for k, _ in LOOK_ALIASES]
        self.assertEqual(len(keys), len(set(keys)))
        self.assertEqual(set(keys), set(bundled))

    def test_pure_chinese_has_no_latin_letters_or_symbols(self) -> None:
        for en, zh in LOOK_ALIASES + PACK_ALIASES:
            with self.subTest(en=en):
                self.assertTrue(PURE_RE.fullmatch(zh), f"not pure Chinese/digits: {zh!r}")
                self.assertTrue(
                    any("\u4e00" <= ch <= "\u9fff" for ch in zh),
                    f"no Chinese in alias for {en}: {zh}",
                )
                self.assertIsNone(re.search(r"[A-Za-z]", zh), zh)
                self.assertEqual(zh, zh.strip(), "leading/trailing whitespace")
                self.assertNotIn("  ", zh, "double space")

    def test_pure_chinese_targets_are_distinct(self) -> None:
        values = [zh for _, zh in LOOK_ALIASES]
        self.assertEqual(len(values), len(set(values)))
        pack_values = [zh for _, zh in PACK_ALIASES]
        self.assertEqual(len(pack_values), len(set(pack_values)))

    def test_alias_targets_fit_ui_buffers_and_menu_width(self) -> None:
        # 31 UTF-8 bytes max (32-byte field incl. NUL).  The widest original
        # display name is 22 columns; do not make the menu rows wider in CJK.
        for label, rows in (("look", LOOK_ALIASES), ("pack", PACK_ALIASES)):
            for en, zh in rows:
                with self.subTest(kind=label, en=en):
                    raw = zh.encode("utf-8")
                    self.assertLessEqual(len(raw), 31, f"{zh!r} is {len(raw)} bytes")
                    self.assertEqual(raw.count(b"\0"), 0)
                    self.assertNotIn("\n", zh)
                    self.assertNotIn("\r", zh)
                    self.assertLessEqual(display_columns(zh), 22, f"{zh!r} too wide")
                    self.assertEqual(zh, unicodedata.normalize("NFC", zh))

    def test_default_is_original_and_mode_is_display_only(self) -> None:
        self.assertIn("static int g_name_lang = A7R3_LUT_NAME_LANG_ORIGINAL;", LUT_C)
        self.assertIn("g_name_lang    = A7R3_LUT_NAME_LANG_ORIGINAL;", LUT_C)
        self.assertIn("#define A7R3_LUT_NAME_LANG_ORIGINAL 0", LUT_H)
        self.assertIn("#define A7R3_LUT_NAME_LANG_PURE_ZH  1", LUT_H)
        self.assertIn("int  a7r3_lut_get_name_lang(void);", LUT_H)
        self.assertIn("void a7r3_lut_set_name_lang(int lang);", LUT_H)

        # Both getters return the raw name unless pure-Chinese is selected,
        # and the lookup helper still falls back to the original string.
        menu_body = LUT_C.split("const char *a7r3_lut_get_menu_name(int idx)", 1)[1].split("\n}\n", 1)[0]
        pack_body = LUT_C.split("const char *a7r3_lut_pack_name(int idx)", 1)[1].split("\n}\n", 1)[0]
        for body in (menu_body, pack_body):
            self.assertIn("if (g_name_lang != A7R3_LUT_NAME_LANG_PURE_ZH)", body)
            self.assertIn("return name;", body)
            self.assertIn("lut_zh_display_name(", body)
        helper = LUT_C.split("static const char *lut_zh_display_name(", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("return aliases[i].zh;", helper)
        self.assertIn("return name;", helper)
        set_body = LUT_C.split("void a7r3_lut_set_name_lang(int lang)", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("A7R3_LUT_NAME_LANG_PURE_ZH", set_body)
        self.assertIn(": A7R3_LUT_NAME_LANG_ORIGINAL;", set_body)
        # Reset-all brings the display mode back to the original.
        reset_body = LUT_C.split("void a7r3_lut_reset(void)", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("g_name_lang    = A7R3_LUT_NAME_LANG_ORIGINAL;", reset_body)

    def test_native_menu_and_sidebar_follow_selected_name_language(self) -> None:
        # The native Tab7 look label comes from the localized getter.
        self.assertIn("return a7r3_lut_get_menu_name(idx);", TAB7)
        self.assertNotIn("return a7r3_lut_get_name(idx);", TAB7)

        # The floating sidebar now also uses the selected name when the pure
        # Chinese glyph table can draw it, and keeps the raw ASCII fallback.
        self.assertIn('#include "a7r3_lut_view_zh_names_font.h"', VIEW)
        self.assertIn("const char *name = a7r3_lut_get_name(g_cur_lut);", VIEW)
        render = VIEW.split("static void render_lut_row(void)", 1)[1].split(
            "static void render_param_row(", 1
        )[0]
        self.assertIn("if (a7r3_lut_get_name_lang() == A7R3_LUT_NAME_LANG_PURE_ZH) {", render)
        self.assertIn("const char *zh_name = a7r3_lut_get_menu_name(g_cur_lut);", render)
        self.assertIn("draw_text_zh_name(rx + 6, ry + 27, zh_name, COL_TEXT) == 0", render)
        self.assertIn("if (!drew_zh) {", render)
        self.assertIn("draw_text_ascii(rx + 6, ry + 27, name, COL_TEXT, 2);", render)
        # Raw getter still returns the original name for non-pure mode and
        # ASCII fallbacks; it was not edited to unconditionally localize.
        raw_body = LUT_C.split("const char *a7r3_lut_get_name(int idx)", 1)[1].split("\n}\n", 1)[0]
        self.assertNotIn("lut_zh_display_name", raw_body)
        self.assertNotIn("g_name_lang", raw_body)

    def test_sidebar_chinese_glyphs_cover_every_pure_name_character(self) -> None:
        expected_chars = set("".join(zh for _, zh in LOOK_ALIASES)) | set("0123456789 ")
        table = VIEW_ZH_FONT.split("static const struct lv_zh_name_glyph g_lv_zh_name_glyphs[] = {", 1)[1]
        table = table.split("};", 1)[0]
        entries = re.findall(r"\{\s*0x([0-9a-fA-F]+)u,\s*&g_lv_zh_glyph_([0-9a-fA-F]+)\s*\}", table)
        self.assertEqual(len(entries), len(expected_chars))
        self.assertEqual({int(cp, 16) for cp, _ in entries}, {ord(ch) for ch in expected_chars})
        self.assertEqual([int(cp, 16) for cp, _ in entries], sorted(int(cp, 16) for cp, _ in entries))
        for cp_hex, ident in entries:
            self.assertEqual(int(cp_hex, 16), int(ident, 16))
        # Each emitted glyph has the declared array and geometry; all glyphs
        # share height 14 and every pure name fits the 156 px row width.
        glyphs: dict[str, tuple[int, int, int]] = {}
        for m in re.finditer(
            r"static const struct lv_glyph g_lv_zh_glyph_([0-9a-f]{4}) = "
            r"\{ (\d+)u, (\d+)u, g_lv_zh_glyph_\1_data \};", VIEW_ZH_FONT
        ):
            ident, w, h = m.group(1), int(m.group(2)), int(m.group(3))
            body = VIEW_ZH_FONT.split(f"static const uint8_t g_lv_zh_glyph_{ident}_data", 1)[1]
            body = body.split("};", 1)[0].split("=", 1)[1].split("{", 1)[1]
            values = [int(v) for v in re.findall(r"\d+", body)]
            self.assertEqual(len(values), w * h, ident)
            self.assertTrue(all(0 <= v <= 15 for v in values), ident)
            self.assertEqual(h, 14, ident)
            glyphs[ident] = (w, h, 0)
        self.assertEqual(len(glyphs), len(expected_chars))
        for en, zh in LOOK_ALIASES:
            with self.subTest(en=en):
                width = sum(glyphs[f"{ord(ch):04x}"][0] for ch in zh)
                self.assertLessEqual(width, 156, f"{zh!r} is {width}px")
        # Keep the generator alongside the generated file.
        self.assertTrue((ROOT / "tools/gen_lut_view_zh_names_font.py").is_file())
        self.assertIn("Noto Sans SC Medium (SIL OFL-1.1)", VIEW_ZH_FONT)

    def test_sidebar_chinese_renderer_is_bounded_to_generated_glyphs(self) -> None:
        self.assertIn("static int draw_text_zh_name(int x, int y, const char *s, uint16_t color)", VIEW)
        draw = VIEW.split("static int draw_text_zh_name(", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("zh_name_find_glyph(cp)", draw)
        self.assertIn("return -1;", draw)
        self.assertIn("draw_glyph(x, y, entry->glyph, color);", draw)
        self.assertIn("x += (int)entry->glyph->w;", draw)
        self.assertIn("static int str_is_ascii_only(const char *s)", VIEW)

    def test_native_menu_row_is_wired_to_get_set_config_and_stubs(self) -> None:
        self.assertIn("#define PROC_ID_EXT_LUT_NAME_LANG    0x7f49", TAB7)
        self.assertIn("#define PROC_ID_EXT_MAX               0x7f50", TAB7)
        self.assertEqual(len(re.findall(r"#define\s+PROC_ID_EXT_LUT_NAME_LANG\s+0x7f49", TAB7)), 1)
        self.assertIn(
            "DECL_TOGGLE_ITEM(g_lutv_name, STR_SYN_LUT_NAME_T,     STR_SYN_LUT_NAME_G,     PROC_ID_EXT_LUT_NAME_LANG)",
            TAB7,
        )
        self.assertIn(
            "DECL_OPT_REC(g_opt_lut_name_orig, STR_SYN_LUT_NAME_ORIG, STR_SYN_LUT_NAME_G, 0u, 0u, 0u)",
            TAB7,
        )
        self.assertIn(
            "DECL_OPT_REC(g_opt_lut_name_zh,   STR_SYN_LUT_NAME_ZH,   STR_SYN_LUT_NAME_G, 0u, 0u, 1u)",
            TAB7,
        )
        self.assertIn("static struct cmn_setting_node g_sub_lut_p1_nodes[5];", TAB7)
        self.assertIn("&g_sub_lut_p1_nodes[4]", TAB7)
        self.assertIn(
            "zero_node(&g_sub_lut_p1_nodes[4], node_vptr, g_lut_nameopt_ptrs,    2, &g_lutv_name_props);",
            TAB7,
        )
        self.assertIn(
            "zero_node(&g_sub_lut_pages[0], node_vptr, g_sub_lut_p1_ptrs, 5, &g_subpage_props);",
            TAB7,
        )
        for label in ("LUT 名称语言", "原版", "纯中文"):
            with self.subTest(label=label):
                self.assertIn(f'return "{label}";', TAB7)
        # Get path returns the mode, set path forwards the chosen option value.
        get_hook = TAB7.split("static int mgr_get_value_hook(", 1)[1].split("static int mgr_set_value_hook(", 1)[0]
        set_hook = TAB7.split("static int mgr_set_value_hook(", 1)[1].split("static int mgr_is_grayout_hook(", 1)[0]
        self.assertIn("*out_val = a7r3_lut_get_name_lang();", get_hook)
        self.assertIn("a7r3_lut_set_name_lang(val);", set_hook)
        self.assertIn(
            '{ "lut.name_lang", 0, 1, r_lut, a7r3_lut_get_name_lang, a7r3_lut_set_name_lang },',
            CFG,
        )
        self.assertIn("WEAK const char *a7r3_lut_get_menu_name(int idx)", STUBS)
        self.assertIn("WEAK int  a7r3_lut_get_name_lang(void) { return 0; }", STUBS)
        self.assertIn("WEAK void a7r3_lut_set_name_lang(int lang) { (void)lang; }", STUBS)

    def test_string_ids_are_in_the_free_window_and_unique(self) -> None:
        ours = {}
        for name in ("STR_SYN_LUT_NAME_T", "STR_SYN_LUT_NAME_G",
                     "STR_SYN_LUT_NAME_ORIG", "STR_SYN_LUT_NAME_ZH"):
            m = re.search(rf"#define\s+{name}\s+(0x[0-9a-fA-F]+)", TAB7)
            self.assertIsNotNone(m, name)
            ours[name] = int(m.group(1), 16)
        self.assertEqual(list(ours.values()), [0x7F0101D0, 0x7F0101D1, 0x7F0101D2, 0x7F0101D3])
        # Check against every pre-existing STR_SYN numeric define in the file.
        values = []
        for m in re.finditer(r"#define\s+(STR_SYN_[A-Z0-9_]+)\s+(0x7f01[0-9a-fA-F]+)u?", TAB7):
            if m.group(1) not in ours:
                values.append((m.group(1), int(m.group(2), 16)))
        for name, val in ours.items():
            self.assertFalse(any(v == val for _, v in values), f"{name} duplicates another ID")
        # Free gap: PBE ends at 0x1c5, dcal starts at 0x200.
        for name, val in ours.items():
            self.assertGreater(val, 0x7F0101C5, name)
            self.assertLess(val, 0x7F010200, name)
        self.assertIn("res_id <= 0x7f0103ffu", TAB7)


if __name__ == "__main__":
    unittest.main()
