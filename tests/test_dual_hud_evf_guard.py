"""A1.2 dual HUD EVF-path guard contracts (offline only).

Ports the device-aware routing from V2 commit 67b4084 (upstream v3.4 / Kevin
0a4579b) onto the existing A7R3A v1 dual-HUD path.  No camera access and no
runtime success claim; the host harness exercises the real route function.
"""
from __future__ import annotations

import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
DUAL = ROOT / "vendor" / "upstream-src" / "modules" / "a7r3_dual_hud.c"
V2_COMMIT = "67b40844cd3b4d6340e677806cf15e5631807c1b"


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8", errors="replace")


def block(text: str, start: str, end: str) -> str:
    body = text.split(start, 1)[1]
    return body.split(end, 1)[0]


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


FAKE_SYS_H = r"""
#ifndef A7R3_SYS_H
#define A7R3_SYS_H
#include <stddef.h>
#include <stdint.h>
#define A7R3_O_RDONLY 0
int a7r3_open(const char *path, int flags, int mode);
int a7r3_close(int fd);
long a7r3_read(int fd, void *buf, size_t n);
void a7r3_nanosleep_ms(unsigned ms);
static inline void a7r3_dsb(void) { }
unsigned long a7r3_mod_base(const char *needle);
int a7r3_pm_writable(const void *p, unsigned len);
void a7r3_log_str(const char *s);
void a7r3_log_hex(const char *prefix, unsigned long v);
#endif
"""

FAKE_PB_FOCUS_H = r"""
#ifndef A7R3_PB_FOCUS_H
#define A7R3_PB_FOCUS_H
void a7r3_pb_focus_on_disp_mode(int mode);
#endif
"""

HARNESS = r"""
#include <stdio.h>
#include <stdint.h>
#include "a7r3_sys.h"
#include "a7r3_pb_focus.h"
#include "a7r3_dual_hud.h"

static int fake_calls;
static int fake_route(void *self, unsigned widget_id, unsigned *out_master_id)
{
    (void)self;
    (void)widget_id;
    fake_calls++;
    if (out_master_id)
        *out_master_id = 0x12345678u;
    return 77;
}

static int fails;
static void check(int condition, const char *name)
{
    if (!condition) {
        fails++;
        printf("FAIL %s\n", name);
    }
}

int a7r3_open(const char *path, int flags, int mode)
{ (void)path; (void)flags; (void)mode; return -1; }
int a7r3_close(int fd) { (void)fd; return 0; }
long a7r3_read(int fd, void *buf, size_t n) { (void)fd; (void)buf; (void)n; return -1; }
void a7r3_nanosleep_ms(unsigned ms) { (void)ms; }
unsigned long a7r3_mod_base(const char *needle) { (void)needle; return 0ul; }
int a7r3_pm_writable(const void *p, unsigned len) { (void)p; (void)len; return 0; }
void a7r3_log_str(const char *s) { (void)s; }
void a7r3_log_hex(const char *prefix, unsigned long v) { (void)prefix; (void)v; }
void a7r3_pb_focus_on_disp_mode(int mode) { (void)mode; }

#include "DUAL_SOURCE"

static unsigned run_route(unsigned widget_id)
{
    unsigned out = 0u;
    fake_calls = 0;
    (void)dual_level_route_hook((void *)0, widget_id, &out);
    return out;
}

int main(void)
{
    g_real_level_route = fake_route;
    g_dual_has_payload = 1;
    g_dual_enabled = 1;
    g_dual_ever_parsed = 0;

    /* LCD: our cloned histogram is installed and both redirects are active. */
    g_cur_dev = 0;
    check(run_route(WID_HISTOGRAM) == WID_NEW_MASTER, "lcd_hist_to_new_master");
    check(fake_calls == 0, "lcd_hist_not_forwarded");
    check(run_route(WID_NEW_MASTER) == WID_ROOT_MASTER, "lcd_clone_to_root");
    check(fake_calls == 0, "lcd_clone_not_forwarded");
    check(run_route(0x1234u) == 0x12345678u && fake_calls == 1, "lcd_unknown_forwarded");

    /* EVF: stock histogram must pass through; only our own clone is mapped. */
    g_cur_dev = 1;
    check(run_route(WID_HISTOGRAM) == 0x12345678u && fake_calls == 1, "evf_hist_passthrough");
    check(run_route(WID_NEW_MASTER) == WID_ROOT_MASTER && fake_calls == 0,
          "evf_own_clone_mapped");
    check(run_route(0x1234u) == 0x12345678u && fake_calls == 1, "evf_unknown_forwarded");

    /* Unknown device before the first switch call must not hijack stock routes. */
    g_cur_dev = -1;
    check(run_route(WID_HISTOGRAM) == 0x12345678u && fake_calls == 1,
          "init_hist_passthrough");
    check(run_route(WID_NEW_MASTER) == WID_ROOT_MASTER && fake_calls == 0,
          "init_own_clone_mapped");

    /* After an LCD parse, EVF still passes stock histogram while ever_parsed=1. */
    g_dual_enabled = 0;
    g_dual_ever_parsed = 1;
    g_cur_dev = 1;
    check(run_route(WID_HISTOGRAM) == 0x12345678u && fake_calls == 1,
          "ever_parsed_evf_hist_passthrough");
    check(run_route(WID_NEW_MASTER) == WID_ROOT_MASTER && fake_calls == 0,
          "ever_parsed_evf_clone_mapped");

    /* No payload means a pure passthrough for every route. */
    g_dual_has_payload = 0;
    g_dual_enabled = 1;
    g_cur_dev = 0;
    check(run_route(WID_HISTOGRAM) == 0x12345678u && fake_calls == 1,
          "no_payload_hist_passthrough");
    check(run_route(WID_NEW_MASTER) == 0x12345678u && fake_calls == 1,
          "no_payload_clone_passthrough");

    printf("dual_evf_fails=%d\n", fails);
    return fails ? 1 : 0;
}
"""


def defines(text: str) -> dict[str, int]:
    out: dict[str, int] = {}
    for m in re.finditer(
        r"^\s*#define\s+([A-Z0-9_]+)\s+(?:\(\s*)?(0x[0-9A-Fa-f]+)u?L?",
        text,
        re.MULTILINE,
    ):
        out[m.group(1)] = int(m.group(2), 16)
    return out


class DualHudEvfGuardContract(unittest.TestCase):
    def test_source_pins_v2_evf_guard_commit(self) -> None:
        self.assertEqual(V2_COMMIT, "67b40844cd3b4d6340e677806cf15e5631807c1b")

    def test_tracks_current_device_only_at_switch_call_sites(self) -> None:
        src = DUAL.read_text(encoding="utf-8")
        self.assertIn("static volatile int g_cur_dev = -1;", src)
        layout = block(src, "static int dual_get_layout_mode_hook(void *self, int dev)",
                       "int a7r3_dual_hud_install(void)")
        track = layout[layout.index("if (pc == (g_vu2_base + VU2_SWITCH_RAW_RET)"):
                         layout.index("if (g_dual_has_payload", layout.index(
                             "if (pc == (g_vu2_base + VU2_SWITCH_RAW_RET)"))]
        self.assertIn("pc == (g_vu2_base + VU2_SWITCH_PICK_RET)", track)
        self.assertIn("g_cur_dev = dev;", track)
        self.assertIn("if (dev == 0)\n            g_real_mode = mode;", track)
        self.assertEqual(layout.count("g_real_mode = mode;"), 1)
        gate = layout[layout.index("if (g_dual_has_payload", layout.index("g_cur_dev = dev;")):
                      layout.index("g_gate1_hits++;")]
        self.assertIn("dev == 0", gate)
        self.assertIn("pc == (g_vu2_base + VU2_GATE1_CALL_RET)", gate)

    def test_payload_swap_and_gate_are_lcd_only(self) -> None:
        src = DUAL.read_text(encoding="utf-8")
        resid = block(src, "static unsigned dual_get_res_id_hook(void *rec_ptr)",
                      "static void *dual_rec_dtor_hook(void *rec_ptr)")
        cond = resid[resid.index("if (g_dual_has_payload"):resid.index("void *orig_w0")]
        self.assertIn("g_cur_dev == 0", cond)
        self.assertIn("res_id == RES_ID_LEVEL_OUTER", cond)

        layout = block(src, "static int dual_get_layout_mode_hook(void *self, int dev)",
                       "int a7r3_dual_hud_install(void)")
        gate = layout[layout.index("if (g_dual_has_payload", layout.index("g_cur_dev = dev;")):
                      layout.index("g_gate1_hits++;")]
        self.assertIn("dev == 0", gate)

    def test_stock_histogram_hijack_is_guarded_but_clone_route_is_not(self) -> None:
        src = DUAL.read_text(encoding="utf-8")
        route = block(src, "static int dual_level_route_hook(void *self, unsigned widget_id, unsigned *out_master_id)",
                      "static int dual_get_layout_mode_hook(void *self, int dev)")
        clone = route.index("if (widget_id == WID_NEW_MASTER)")
        stock = route.index("if (g_cur_dev == 0 && widget_id == WID_HISTOGRAM)")
        self.assertLess(clone, stock)
        self.assertEqual(route.count("widget_id == WID_HISTOGRAM"), 1)
        self.assertIn("*out_master_id = WID_ROOT_MASTER;", route[clone:stock])

    def test_a7r3a_switch_call_sites_are_carried_and_pinned(self) -> None:
        p5 = defines(read("tools/recovered_p5/offsets.h"))
        self.assertEqual(p5["VU2_SWITCH_RAW_RET"], 0x001B1F76)
        self.assertEqual(p5["VU2_SWITCH_PICK_RET"], 0x001B1F94)
        carry = json.loads(read("tools/carry_map.json"))
        self.assertEqual(carry["VU2_SWITCH_RAW_RET"]["value"], 0x001B1F76)
        self.assertEqual(carry["VU2_SWITCH_PICK_RET"]["value"], 0x001B1F94)
        source = DUAL.read_text(encoding="utf-8")
        self.assertIn("#define VU2_SWITCH_PICK_RET     0x001b1f24UL", source)
        self.assertIn("#define VU2_SWITCH_RAW_RET      0x001b1f06UL", source)
        generated = ROOT / "build" / "src" / "modules" / "a7r3_dual_hud.c"
        if generated.is_file():
            out = generated.read_text(encoding="utf-8", errors="replace")
            g = defines(out)
            self.assertEqual(g["VU2_SWITCH_RAW_RET"], 0x001B1F76)
            self.assertEqual(g["VU2_SWITCH_PICK_RET"], 0x001B1F94)
            self.assertEqual(g["VU2_GATE1_CALL_RET"], 0x001AE7FC)
            self.assertEqual(g["WID_HISTOGRAM"], 0xD9D2F364)
            self.assertIn("g_cur_dev == 0", out)
            self.assertIn("a7r3_dual_hud_payload_fallback", out)


class DualHudRouteHost(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        zig = find_zig()
        if not zig:
            raise unittest.SkipTest("no Zig compiler found (set ZIG_EXE to run C harness)")
        override = os.environ.get("A7R3_HOST_TMP")
        d = (
            Path(override) / "agent-dual-evf"
            if override
            else ROOT / "build" / "agent-dual-evf" / "test-tmp"
        )
        d.mkdir(parents=True, exist_ok=True)
        fake = d / "fake"
        fake.mkdir(exist_ok=True)
        (fake / "a7r3_sys.h").write_text(FAKE_SYS_H, encoding="utf-8")
        (fake / "a7r3_pb_focus.h").write_text(FAKE_PB_FOCUS_H, encoding="utf-8")
        harness = HARNESS.replace("DUAL_SOURCE", DUAL.as_posix())
        (d / "harness.c").write_text(harness, encoding="utf-8")
        env = dict(os.environ)
        (d / "zig-global").mkdir(exist_ok=True)
        (d / "zig-local").mkdir(exist_ok=True)
        env.setdefault("ZIG_GLOBAL_CACHE_DIR", str(d / "zig-global"))
        env.setdefault("ZIG_LOCAL_CACHE_DIR", str(d / "zig-local"))
        exe = d / "harness.exe"
        exe_macro = "-Wl,--gc-sections"
        cmd = [
            zig, "cc", "-target", "x86-windows-gnu" if os.name == "nt" else "x86_64-linux-gnu",
            "-std=c11", "-O0", "-w", "-ffunction-sections", "-fdata-sections",
            "-I", str(fake),
            "-I", str(ROOT / "vendor" / "upstream-src" / "modules"),
            str(d / "harness.c"), exe_macro, "-o", str(exe),
        ]
        compiled = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=600)
        if compiled.returncode != 0:
            raise AssertionError(
                "dual HUD EVF harness compile failed:\n" + compiled.stdout + compiled.stderr
            )
        cls.result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)

    def test_actual_route_hook_never_hijacks_stock_evf(self) -> None:
        self.assertEqual(
            self.result.returncode, 0, self.result.stdout + self.result.stderr
        )
        self.assertIn("dual_evf_fails=0", self.result.stdout)


if __name__ == "__main__":
    unittest.main()
