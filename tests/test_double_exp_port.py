"""Offline contracts for the V2.10 in-camera double exposure port.

Covers the default-off/fail-closed wiring, SD-layer-only storage access, the
A7R3A DmmCh::open ABI fix, input callback ordering, MPR trigger hooks, menu
page/submenu layout, lifecycle teardown, weak stubs, and a host round-trip of
JPEG encode -> SD stream -> decode plus DEXP_IDX.TXT write/read.
"""
from __future__ import annotations

import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
DEXP = ROOT / "local" / "modules" / "a7r3_double_exp.c"
DEXP_H = ROOT / "local" / "modules" / "a7r3_double_exp.h"
TAB = ROOT / "local" / "modules" / "a7r3_native_tab7.c"
ENTRY = ROOT / "local" / "a7r3a_entry.c"
INPUT = ROOT / "local" / "core" / "a7r3_input.c"
INPUT_H = ROOT / "local" / "core" / "a7r3_input.h"
FOCUS = ROOT / "local" / "modules" / "a7r3_focus_bracket.c"
LIFE = ROOT / "local" / "a7r3a_lifecycle.h"
STUBS = ROOT / "local" / "a7r3a_stubs.c"
COMPAT = ROOT / "local" / "modules" / "a7r3_v33_compat.c"
BUILD = ROOT / "build.ps1"
HOST = ROOT / "tests" / "test_dexp_storage_host.c"
SD_MODULE = ROOT / "local" / "modules" / "a7r3_sd_file.c"
CODEC = ROOT / "local" / "modules" / "a7r3_sw_jpeg.c"


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def find_zig():
    env = os.environ.get("ZIG_EXE")
    candidates = [Path(env)] if env else []
    which = shutil.which("zig")
    if which:
        candidates.append(Path(which))
    candidates += [
        ROOT / ".toolchain" / "ziglang" / "zig.exe",
        ROOT / ".toolchain" / "zig.exe",
    ]
    return next((str(p) for p in candidates if p.is_file()), None)


class DoubleExpContract(unittest.TestCase):
    maxDiff = None

    @classmethod
    def setUpClass(cls) -> None:
        cls.src = read(DEXP)
        cls.tab = read(TAB)
        cls.entry = read(ENTRY)
        cls.input = read(INPUT)
        cls.life = read(LIFE)

    def test_provenance_and_adaptations_are_documented(self) -> None:
        self.assertIn("V2.10 tag 48ea637", self.src)
        self.assertIn("8edba59", self.src)
        self.assertIn("a7r3_sd_file.c", self.src)
        self.assertIn("DmmCh::open gets the fourth (flags) argument", self.src)
        self.assertIn("default state stays OFF", self.src)
        self.assertIn("V2.10 tag 48ea637", read(DEXP_H))

    def test_all_sd_io_goes_through_the_shared_sd_layer(self) -> None:
        for forbidden in (
            "sd_open_for_io",
            "g_pf2_fopen",
            "g_pf2_fread",
            "g_pf2_fwrite",
            "g_pf2_fseek",
            "g_pf2_fclose",
            "g_tntfs_fopen",
            "g_tntfs_fread",
            "g_tntfs_fwrite",
            "g_tntfs_fseek",
            "g_tntfs_fclose",
            "a7r3_shutter_sfx_read_sd_file",
            "a7r3_shutter_sfx_write_sd_file",
        ):
            with self.subTest(forbidden=forbidden):
                self.assertNotIn(forbidden, self.src)
        self.assertIn('#include "a7r3_sd_file.h"', self.src)
        self.assertIn("a7r3_sd_stream_open_read", self.src)
        self.assertIn("a7r3_sd_stream_open_write", self.src)
        self.assertIn("a7r3_sd_stream_read(", self.src)
        self.assertIn("a7r3_sd_stream_write(", self.src)
        self.assertIn("a7r3_sd_file_read(DEXP_IDX_REL", self.src)
        self.assertIn("a7r3_sd_file_write(DEXP_IDX_DIR, DEXP_IDX_REL", self.src)
        self.assertEqual(self.src.count('a7r3_bytes_eq(dev_name, "/dev/mmc", 8u)'), 2)
        self.assertEqual(self.src.count("for (di = 1;"), 2)
        self.assertEqual(
            self.src.count("else if (g_tntfs_opendir && g_tntfs_readdir && g_tntfs_closedir)"),
            2,
        )
        self.assertIn('DEXP_IDX_DIR     "A7R3EXT"', self.src)
        self.assertIn('DEXP_IDX_REL     "A7R3EXT\\\\DEXP_IDX.TXT"', self.src)
        self.assertIn("d_fmt_dxp_name", self.src)
        self.assertIn("!d_starts_dxp", self.src)
        # Streaming close must fsync a write stream via the SD layer.
        self.assertIn("if (s->writable && s->ops->fsync)", read(SD_MODULE))

    def test_default_off_and_fail_closed_install(self) -> None:
        self.assertIn("static volatile int g_enabled;", self.src)
        self.assertIn("static int g_installed;", self.src)
        install = self.src.split("int a7r3_dexp_install(void)", 1)[1]
        install = install.split("int a7r3_dexp_is_ready(void)", 1)[0]
        for marker in (
            "SDK_DEXP_NO_MOD",
            "SDK_DEXP_DEPS_MISSING",
            "SDK_DEXP_SD_UNAVAIL",
            "a7r3_sd_file_init() != 0",
        ):
            with self.subTest(marker=marker):
                self.assertIn(marker, install)
        self.assertLess(install.index("SDK_DEXP_DEPS_MISSING"),
                        install.index("g_installed = 1"))
        self.assertLess(install.index("SDK_DEXP_SD_UNAVAIL"),
                        install.index("g_installed = 1"))
        self.assertLess(install.index("g_installed = 1"),
                        install.index("a7r3_input_set_dexp_key_cb(dexp_key_cb)"))
        self.assertIn("if (!g_installed || !a7r3_sd_file_ready() || !g_dmm_alloc)",
                      self.src)
        self.assertIn("if (!a7r3_dexp_can_enable(&reason))", self.src)
        self.assertIn("g_enabled = 0;", self.src)
        self.assertIn("int a7r3_dexp_is_ready(void)", self.src)
        # No config persistence key: default off on every RAM load.
        cfg = read(ROOT / "local" / "modules" / "a7r3_config.c")
        self.assertNotIn("dexp", cfg)

    def test_dmm_open_abi_includes_flags_argument(self) -> None:
        typedef = self.src.split("typedef int      (*dmm_open_fn)", 1)[1]
        typedef = typedef.split(";", 1)[0]
        self.assertIn("uint32_t flags", typedef)
        calls = re.findall(r"g_dmm_open\(([^;]*)\);", self.src)
        self.assertEqual(len(calls), 2)
        for call in calls:
            self.assertEqual(call.count(","), 4, call)
            self.assertTrue(call.rstrip().endswith("0u, 0u"), call)
        self.assertIn("DmmCh::open(dmm_comp_open_unit*, uint16, uint16, uint32)",
                      self.src)
        # The dead, unverified MPR slot media-id pointer is not carried over.
        self.assertNotIn("MPR_SLOT_MEDIA_ID", self.src)
        self.assertNotIn("g_mpr_slot_media_id", self.src)
        self.assertNotIn("g_pf2_fopen", self.src)

    def test_focus_bracket_publishes_prereg_and_writestill_to_dexp(self) -> None:
        focus = read(FOCUS)
        self.assertIn('#include "a7r3_double_exp.h"', focus)
        self.assertIn("a7r3_dexp_note_prereg(mpr_if, mmgr_id,", focus)
        self.assertIn("a7r3_dexp_on_write_still(mpr_if);", focus)
        self.assertIn("if (g_ws_seq != g_ws_seen_seq)", self.src)
        self.assertIn("g_prev_cap_busy && !busy", self.src)

    def test_input_callbacks_order_display_switch_and_cleanup(self) -> None:
        hdr = read(INPUT_H)
        self.assertIn("a7r3_input_set_dexp_key_cb", hdr)
        self.assertIn("a7r3_input_set_dexp_touch_cb", hdr)
        self.assertIn("a7r3_input_is_display_switch", hdr)
        hold = self.input.index("if (!is_pass && g_ev_hold_cb)")
        dexp_key = self.input.index("if (!is_pass && g_dexp_key_cb)")
        nav = self.input.index("if (!is_nav_key(w[0]))")
        self.assertLess(hold, dexp_key)
        self.assertLess(dexp_key, nav)
        dexp_touch = self.input.index("if (g_dexp_touch_cb && tp_ok)")
        swallow = self.input.index("if (g_swallow_touch)", dexp_touch)
        local_touch = self.input.index("if (g_touch_intercept_cb && tp_ok)", swallow)
        self.assertLess(dexp_touch, swallow)
        self.assertLess(swallow, local_touch)
        self.assertIn("int a7r3_input_is_display_switch(unsigned code)", self.input)
        self.assertIn("return a7r3_input_is_display_switch(code);", self.input)
        self.assertIn("void a7r3_input_set_dexp_key_cb(a7r3_key_intercept_cb cb)",
                      self.input)
        self.assertIn("void a7r3_input_set_dexp_touch_cb(a7r3_touch_intercept_cb cb)",
                      self.input)
        remove = self.input.split("void a7r3_input_remove(void)", 1)[1]
        remove = remove.split("void a7r3_input_set_ev_dial_shield", 1)[0]
        self.assertIn("g_dexp_key_cb = NULL;", remove)
        self.assertIn("g_dexp_touch_cb = NULL;", remove)
        self.assertIn("a7r3_input_set_dexp_key_cb(dexp_key_cb);", self.src)
        self.assertIn("a7r3_input_set_dexp_touch_cb(dexp_touch_cb);", self.src)
        self.assertIn("a7r3_input_set_dexp_key_cb(NULL);", self.src)
        self.assertIn("a7r3_input_set_dexp_touch_cb(NULL);", self.src)

    def test_menu_is_a_five_page_extension_with_default_off_submenu(self) -> None:
        tab = self.tab
        self.assertIn('#include "a7r3_double_exp.h"', tab)
        self.assertIn("#define PROC_ID_EXT_DEXP_SUBMENU     0x7f74", tab)
        self.assertIn("#define PROC_ID_EXT_DEXP_HIDEKEY     0x7f7b", tab)
        # A2 appends the V2.10 radial-menu shortcut row at 0x7f7c; A3 appends
        # the V2 focus-bracket sidebar rows at 0x7f7d..0x7f7f.
        self.assertIn("#define PROC_ID_EXT_RADIAL_SHORTCUT  0x7f7c", tab)
        self.assertIn("#define PROC_ID_EXT_MAX               0x7f7f", tab)
        self.assertIn("DECL_SUBMENU_ITEM(g_sub_dexp_root, STR_SYN_DEXP_SUB_T, STR_SYN_DEXP_SUB_G,", tab)
        self.assertIn("DECL_TOGGLE_ITEM(g_dexp_en,", tab)
        self.assertIn("DECL_TOGGLE_ITEM(g_dexp_blend,", tab)
        self.assertIn("DECL_TOGGLE_ITEM(g_dexp_ghost,", tab)
        self.assertIn("DECL_TOGGLE_ITEM(g_dexp_qual,", tab)
        self.assertIn("DECL_TOGGLE_ITEM(g_dexp_hk,", tab)
        self.assertIn("DECL_EXEC_ITEM  (g_dexp_clr,", tab)
        self.assertIn("DECL_EXEC_ITEM  (g_dexp_br,", tab)
        self.assertIn("static struct cmn_setting_node g_sub_dexp_nodes[7];", tab)
        self.assertIn("static struct cmn_setting_node g_p4_nodes[3];", tab)
        self.assertIn("static void *g_p4_ptrs[6] = {", tab)
        self.assertIn("&g_p4_nodes[1], &g_p4_nodes[2], &g_sub_dexp_root", tab)
        self.assertIn("zero_node(&g_page_nodes[3], node_vptr, g_p4_ptrs, 6, &g_page4_props);", tab)
        self.assertIn("zero_node(&g_sub_dexp_root, node_vptr, g_sub_dexp_page_ptrs, 1, &g_sub_dexp_root_props);", tab)
        self.assertIn("zero_node(&g_tab7_node, node_vptr, g_tab7_page_ptrs, 5, &g_tab7_props);", tab)
        self.assertIn("case STR_SYN_DEXP_SUB_T: return \"机内双重曝光\";", tab)
        self.assertIn("默认关闭", tab)
        self.assertIn("*out_val = a7r3_dexp_get_enabled() ? 1 : 0;", tab)
        self.assertIn("a7r3_dexp_set_enabled(val == 1 ? 1 : 0);", tab)
        self.assertIn("*out_val = a7r3_dexp_get_blend_mode();", tab)
        self.assertIn("a7r3_dexp_set_blend_mode(val);", tab)
        self.assertIn("*out_val = a7r3_dexp_get_ghost_idx();", tab)
        self.assertIn("a7r3_dexp_set_ghost_idx(val);", tab)
        self.assertIn("*out_val = a7r3_dexp_get_quality_idx();", tab)
        self.assertIn("a7r3_dexp_set_quality_idx(val);", tab)
        self.assertIn("*out_val = a7r3_dexp_get_hide_key();", tab)
        self.assertIn("a7r3_dexp_set_hide_key(val);", tab)
        self.assertIn("a7r3_dexp_cancel_shot1();", tab)
        self.assertIn("a7r3_dexp_request_open_browser();", tab)
        self.assertEqual(tab.count("if (is_dexp_proc(proc_id))"), 2)
        self.assertEqual(tab.count("return !a7r3_dexp_is_ready();"), 2)
        reset = tab.split("static void do_reset_all(void)", 1)[1].split("mgr_exec_hook", 1)[0]
        self.assertIn("a7r3_dexp_set_enabled(0);", reset)
        labels = tab.split("static const char *const g_dexp_en_labels", 1)[1]
        labels = labels.split("/* LUT Detail option labels", 1)[0]
        for text in ("关闭", "开启", "平均 (Average)", "25%", "标准 (85)", "C4(删除)"):
            self.assertIn(text, labels)
        # New synthetic string block is inside the accepted hook range and
        # does not collide with any existing STR_SYN id.
        ids = {
            m.group(1): int(m.group(2), 16)
            for m in re.finditer(
                r"#define\s+(STR_SYN_[A-Z0-9_]+)\s+(0x[0-9a-fA-F]+)u?", tab
            )
        }
        dexp_ids = {k: v for k, v in ids.items() if k.startswith("STR_SYN_DEXP_")}
        self.assertTrue(dexp_ids)
        for name, value in dexp_ids.items():
            with self.subTest(name=name):
                self.assertGreaterEqual(value, 0x7F010500)
                self.assertLessEqual(value, 0x7F01053F)
        for name, value in ids.items():
            if not name.startswith("STR_SYN_DEXP_"):
                self.assertFalse(0x7F010500 <= value <= 0x7F01053F, name)

    def test_entry_lifecycle_stubs_and_build_wiring(self) -> None:
        entry = self.entry
        self.assertIn('#include "a7r3_double_exp.h"', entry)
        self.assertRegex(self.life, r"A7R3A_LIFE_DEXP\s*=\s*1u << 25")
        # A2 adds RADIAL at bit 26; A3 adds FB_VIEW at bit 27.
        self.assertIn("#define A7R3A_LIFE_ALL 0xfffffffu", self.life)
        order = self.life.split("static const unsigned A7R3A_TEARDOWN_ORDER[] = {", 1)[1]
        self.assertIn("A7R3A_LIFE_DEXP", order)
        self.assertLess(order.index("A7R3A_LIFE_TAB7"), order.index("A7R3A_LIFE_DEXP"))
        self.assertLess(order.index("A7R3A_LIFE_DEXP"), order.index("A7R3A_LIFE_INPUT"))
        self.assertLess(order.index("A7R3A_LIFE_DEXP"), order.index("A7R3A_LIFE_FB_HOOK"))
        self.assertIn("case A7R3A_LIFE_DEXP:     a7r3_dexp_remove();", entry)
        block = entry.split("/* V2.10 in-camera double exposure: optional, default off.", 1)[1]
        block = block.split("if (want_grid)", 1)[0]
        self.assertIn("if (full_features) {", block)
        self.assertIn("rc = a7r3_dexp_install();", block)
        self.assertIn("!a7r3_dexp_is_ready()", block)
        self.assertIn("a7r3_dexp_remove();", block)
        self.assertNotIn("abort_init", block)
        self.assertIn("live |= A7R3A_LIFE_DEXP;", block)
        self.assertIn("if (live & A7R3A_LIFE_DEXP)", entry)
        self.assertIn("a7r3_dexp_tick();", entry)
        stubs = read(STUBS)
        for fn in ("install", "remove", "is_ready", "can_enable", "get_enabled",
                   "set_enabled", "get_blend_mode", "set_blend_mode",
                   "get_ghost_idx", "set_ghost_idx", "get_quality_idx",
                   "set_quality_idx", "get_hide_key", "set_hide_key",
                   "cancel_shot1", "request_open_browser", "browser_is_open",
                   "on_write_still", "note_prereg", "tick"):
            with self.subTest(fn=fn):
                self.assertRegex(stubs, rf"WEAK\s+[a-z ]+\s+a7r3_dexp_{fn}\s*\(")
        compat = read(COMPAT)
        self.assertNotIn("a7r3_dexp_browser_is_open", compat)
        build = read(BUILD)
        for name in ("a7r3_sw_jpeg.c", "a7r3_double_exp.c", "a7r3_sd_file.c"):
            self.assertIn(f'(Join-Path $src "modules\\{name}")', build)
        raw = BUILD.read_bytes()
        self.assertTrue(raw.startswith(b"\xef\xbb\xbf"))
        self.assertEqual(raw.count(b"\r\n"), raw.count(b"\n"))


class DoubleExpHost(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        zig = find_zig()
        if not zig:
            raise unittest.SkipTest("no Zig compiler found (set ZIG_EXE)")
        base = Path(os.environ.get("A7R3_HOST_TMP") or tempfile.gettempdir())
        d = base / "agent-dexp-storage"
        d.mkdir(parents=True, exist_ok=True)
        cache = d / "zig-cache"
        cache.mkdir(exist_ok=True)
        env = dict(os.environ)
        env.setdefault("ZIG_GLOBAL_CACHE_DIR", str(cache / "global"))
        env.setdefault("ZIG_LOCAL_CACHE_DIR", str(cache / "local"))
        for key in ("TMP", "TEMP"):
            env.setdefault(key, str(cache))
        exe = d / "test_dexp_storage.exe" if os.name == "nt" else d / "test_dexp_storage"
        cmd = [
            zig, "cc",
            "-target", "x86-windows-gnu" if os.name == "nt" else "x86_64-linux-gnu",
            "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
            "-DA7R3_SD_HOST_TEST",
            "-I", str(ROOT / "local" / "modules"),
            str(HOST), str(SD_MODULE), str(CODEC),
            "-o", str(exe),
        ]
        built = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=600)
        if built.returncode != 0:
            raise AssertionError(
                "DEXP storage harness compile failed:\n"
                + built.stdout[-4000:] + built.stderr[-4000:]
            )
        cls.result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)

    def test_jpeg_sd_stream_and_index_roundtrip(self) -> None:
        self.assertEqual(self.result.returncode, 0,
                         self.result.stdout + self.result.stderr)
        self.assertIn("fails=0", self.result.stdout)
        self.assertRegex(
            self.result.stdout,
            r"dexp_storage_host checks_done fails=0 jpg_len=\d+ mean_err=\d+",
        )


if __name__ == "__main__":
    unittest.main()
