"""Offline checks for the V2.10-derived SD read/write closure on A7R3A.

The C harness exercises the real module against a fake filesystem backend.
The source checks pin the A7R3A ELF-derived offsets, SD-only guard, path
policy, build wiring, and preservation of the local shutter-sound stack.
"""
from __future__ import annotations

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
MODULE = ROOT / "local" / "modules" / "a7r3_sd_file.c"
HEADER = ROOT / "local" / "modules" / "a7r3_sd_file.h"
HOST = ROOT / "tests" / "test_sd_file_host.c"
SFX = ROOT / "local" / "modules" / "a7r3_shutter_sfx.c"
SFX_H = ROOT / "local" / "modules" / "a7r3_shutter_sfx.h"
BUILD = ROOT / "build.ps1"
VERIFY = ROOT / "tools" / "verify_sd_file_offsets.py"

EXPECTED_OFFSETS = {
    "FSYS_GET_DRV_FROM_PATH": 0x00016AF1,
    "FSYS_GET_DEV_MUTEX_ID": 0x00016A11,
    "FSYS_UNLOCK_DEVICE": 0x00024F09,
    "FSYS_SET_CONTEXT": 0x0002501D,
    "FSYS_GET_MOUNT_DRIVES": 0x00017D71,
    "FSYS_PF2_FOPEN": 0x0002CB85,
    "FSYS_PF2_FREAD": 0x0002CC31,
    "FSYS_PF2_FWRITE": 0x0002CD75,
    "FSYS_PF2_FSEEK": 0x0002CC49,
    "FSYS_PF2_FSYNC": 0x0002CD55,
    "FSYS_PF2_MKDIR": 0x0002CF71,
    "FSYS_PF2_FCLOSE": 0x0002C9F9,
    "FSYS_TNTFS_FOPEN_GOT": 0x0006B698,
    "FSYS_TNTFS_FREAD_GOT": 0x0006B8B8,
    "FSYS_TNTFS_FWRITE_GOT": 0x0006B9D0,
    "FSYS_TNTFS_FSEEK_GOT": 0x0006B7F4,
    "FSYS_TNTFS_FCLOSE_GOT": 0x0006B7E4,
    "FSYS_TNTFS_FSYNC_GOT": 0x0006BD90,
    "FSYS_TNTFS_MKDIR_GOT": 0x0006BF34,
    "FSYS_PLT0_OFF": 0x0000F920,
    "MC_TNTFS_FOPEN": 0x0001AA89,
    "MC_TNTFS_FREAD": 0x0001AC6D,
    "MC_TNTFS_FWRITE": 0x0001AD51,
    "MC_TNTFS_FSEEK": 0x0001AFE1,
    "MC_TNTFS_FCLOSE": 0x0001ABB1,
    "MC_TNTFS_FSYNC_STREAM": 0x0001AEF5,
    "MC_TNTFS_MKDIR": 0x0001A0A1,
}


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def c_defines(text: str) -> dict[str, int]:
    return {
        m.group(1): int(m.group(2), 16)
        for m in re.finditer(
            r"^#define\s+([A-Z0-9_]+)\s+(0x[0-9A-Fa-f]+)UL\b", text, re.MULTILINE
        )
    }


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


class SdFileSourceContract(unittest.TestCase):
    maxDiff = None

    @classmethod
    def setUpClass(cls) -> None:
        cls.src = read(MODULE)
        cls.hdr = read(HEADER)

    def test_offsets_are_pinned_and_cite_a7r3a_elf_evidence(self) -> None:
        defs = c_defines(self.src)
        for name, value in EXPECTED_OFFSETS.items():
            with self.subTest(name=name):
                self.assertIn(name, defs)
                self.assertEqual(defs[name], value)
        for digest in (
            "0CC7CD1F4CCE3CBCC4359B3BE9781BFB361F8CF828EC53CB703BEE4A943E77C9",
            "B026875863016AE595844CC89F27BCCC709EFDABDDC60B413251CD9B402C79F1",
        ):
            self.assertIn(digest, self.src)
        for symbol in (
            "fsys_GetDriveInfoFromPath",
            "pf2_fwrite",
            "pf2_fsync",
            "pf2_mkdir",
            "mcmn_drv_tntfs_fwrite",
            "mcmn_drv_tntfs_fsync_stream",
            "mcmn_drv_tntfs_mkdir",
        ):
            self.assertIn(symbol, self.src)

    def test_module_has_no_libc_or_float_dependency(self) -> None:
        for forbidden in (
            "#include <stdio.h>",
            "#include <stdlib.h>",
            "#include <string.h>",
            "malloc(",
            "double ",
            "float ",
        ):
            self.assertNotIn(forbidden, self.src)

    def test_sd_only_guard_and_path_policy_are_explicit(self) -> None:
        # Production open_drive checks the ELF drive device name before any
        # fopen; the core repeats the check independently of the backend.
        self.assertIn('a7r3_bytes_eq(dev, "/dev/mmc", 8u)', self.src)
        self.assertIn('sd_mem_eq(d->dev_name, "/dev/mmc", 8u)', self.src)
        self.assertIn("(*st) & 0x140u", self.src)
        self.assertIn("sd_valid_component", self.src)
        self.assertIn("sd_validate_rel", self.src)
        self.assertIn("sd_dir_matches_rel", self.src)
        self.assertIn("sd_extract_full_path", self.src)
        # Whole-file write must keep the three V2.10 card-selection passes.
        write_fn = self.src.split("int a7r3_sd_file_write(", 1)[1]
        write_fn = write_fn.split("/* ------------------------------------------------------------------ streams */", 1)[0]
        self.assertIn("Pass 1: update an existing file", write_fn)
        self.assertIn("Pass 1b: A7R3EXT writes prefer", write_fn)
        self.assertIn("Pass 2: create on the first writable SD card", write_fn)
        for anchor in ("A7R3EXT\\\\PLUGIN.SO", "A7R3EXT\\\\FL4.KO", "A7R3EXT\\\\DUALHUD.BIN"):
            self.assertIn(anchor, self.src)
        # Stream close must fsync a writable stream before closing.
        close_fn = self.src.split("void a7r3_sd_stream_close(", 1)[1]
        self.assertIn("s->writable && s->ops->fsync", close_fn)

    def test_public_header_exposes_whole_file_and_stream_api(self) -> None:
        for api in (
            "a7r3_sd_file_init",
            "a7r3_sd_file_shutdown",
            "a7r3_sd_file_read",
            "a7r3_sd_file_write",
            "a7r3_sd_stream_open_read",
            "a7r3_sd_stream_open_write",
            "a7r3_sd_stream_read",
            "a7r3_sd_stream_write",
            "a7r3_sd_stream_seek",
            "a7r3_sd_stream_close",
        ):
            self.assertIn(api, self.hdr)

    def test_full_build_links_sd_module(self) -> None:
        build = read(BUILD)
        self.assertIn('(Join-Path $src "modules\\a7r3_sd_file.c")', build)
        # Keep the PowerShell build script's BOM and CRLF invariant.
        raw = BUILD.read_bytes()
        self.assertTrue(raw.startswith(b"\xef\xbb\xbf"))
        self.assertEqual(raw.count(b"\r\n"), raw.count(b"\n"))

    def test_local_shutter_sfx_stack_is_preserved(self) -> None:
        sfx = read(SFX)
        sfx_h = read(SFX_H)
        self.assertIn("#define A7R3_SFX_BUILTIN_CNT  1", sfx_h)
        self.assertIn("#define A7R3_SFX_MAX_SD_FILES 63", sfx_h)
        self.assertIn("struct sfx_alias_entry", sfx)
        aliases = sfx.split("static const struct sfx_alias_entry g_sfx_alias_table[] = {", 1)[1]
        aliases = aliases.split("};", 1)[0]
        self.assertEqual(aliases.count("{ \""), 9)
        for label in ("冰冰冰.wav", "曼波.wav", "曼波wow.wav", "飞起来.wav"):
            self.assertIn(label, aliases)
        self.assertIn("static const struct sfx_alias_entry g_sfx_alias_table[]", sfx)
        self.assertIn("a7r3_shutter_sfx_name", sfx)

    def test_elf_verifier_passes_when_firmware_rootfs_is_available(self) -> None:
        lib_dir = os.environ.get("A7R3A_LIB_DIR")
        if not lib_dir:
            self.skipTest("set A7R3A_LIB_DIR to the extracted A7R3A rootfs lib dir")
        result = subprocess.run(
            [sys.executable, str(VERIFY), "--lib-dir", lib_dir],
            capture_output=True,
            text=True,
            timeout=120,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("sd-file offset check: PASS", result.stdout)


class SdFileHost(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        zig = find_zig()
        if not zig:
            raise unittest.SkipTest("no Zig compiler found (set ZIG_EXE)")
        base = Path(os.environ.get("A7R3_HOST_TMP") or tempfile.gettempdir())
        d = base / "agent-sd-file"
        d.mkdir(parents=True, exist_ok=True)
        cache = d / "zig-cache"
        cache.mkdir(exist_ok=True)
        env = dict(os.environ)
        env.setdefault("ZIG_GLOBAL_CACHE_DIR", str(cache / "global"))
        env.setdefault("ZIG_LOCAL_CACHE_DIR", str(cache / "local"))
        for key in ("TMP", "TEMP"):
            env.setdefault(key, str(cache))
        exe = d / "test_sd_file.exe" if os.name == "nt" else d / "test_sd_file"
        cmd = [
            zig,
            "cc",
            "-target",
            "x86-windows-gnu" if os.name == "nt" else "x86_64-linux-gnu",
            "-std=c11",
            "-O1",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-DA7R3_SD_HOST_TEST",
            "-I",
            str(ROOT / "local" / "modules"),
            str(HOST),
            str(MODULE),
            "-o",
            str(exe),
        ]
        built = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=600)
        if built.returncode != 0:
            raise AssertionError(
                "SD file harness compile failed:\n"
                + built.stdout[-4000:]
                + built.stderr[-4000:]
            )
        cls.result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)

    def test_host_roundtrip_and_fail_closed_cases(self) -> None:
        self.assertEqual(
            self.result.returncode, 0, self.result.stdout + self.result.stderr
        )
        self.assertIn("fails=0", self.result.stdout)
        self.assertRegex(self.result.stdout, r"sd_file_host checks=\d+ fails=0")


if __name__ == "__main__":
    unittest.main()
