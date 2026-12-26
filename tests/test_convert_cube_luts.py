from __future__ import annotations

import contextlib
import io
import json
import os
import shutil
import struct
import sys
import time
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import convert_cube_luts as C  # noqa: E402


def _write_identity_cube(path: Path, size: int = 3) -> None:
    lines = ["TITLE \"identity\"", f"LUT_3D_SIZE {size}", "DOMAIN_MIN 0 0 0", "DOMAIN_MAX 1 1 1"]
    for b in range(size):
        for g in range(size):
            for r in range(size):
                lines.append(f"{r / (size - 1):.8f} {g / (size - 1):.8f} {b / (size - 1):.8f}")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


class ConvertCubeLutsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = ROOT / "build" / "agent-lut-convert" / "test-tmp"
        cls.tmp.mkdir(parents=True, exist_ok=True)

    def _newdir(self, label):
        d = self.tmp / f"{label}-{os.getpid()}-{time.time_ns()}"
        d.mkdir(parents=True)
        self.addCleanup(shutil.rmtree, d, ignore_errors=True)
        return d

    def test_one_cube_end_to_end_and_metadata_name(self):
        root = self._newdir("one")
        cubes = root / "cubes"
        cubes.mkdir()
        _write_identity_cube(cubes / "identity-test.cube")
        (root / "looks.json").write_text(
            json.dumps({"looks": [{"id": "identity-test", "nameEn": "Identity Test"}]}),
            encoding="utf-8",
        )
        out = root / "out"
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = C.main([str(cubes), "--out", str(out), "--name", "unit-test", "--iters", "1"])
        self.assertEqual(rc, 0, buf.getvalue())
        b = (out / "LUT" / "unit-test.bin").read_bytes()
        entries = C._validate_zvl(b)
        self.assertEqual(len(entries), 1)
        self.assertEqual(entries[0]["id"], "identity-test")
        self.assertEqual(entries[0]["name"], "Identity Test")
        self.assertTrue(entries[0]["matrix_relative"])
        self.assertEqual(b[:8], b"ZVLOOK01")
        self.assertEqual(len(b), 20 + 2156 + 4)
        zpath = out / "unit-test-sdcard.zip"
        with zipfile.ZipFile(zpath) as z:
            self.assertEqual(sorted(z.namelist()), ["LUT/unit-test.bin", "README-SD.txt"])
            self.assertEqual(z.read("LUT/unit-test.bin"), b)
        manifest = json.loads((out / "unit-test.manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["name"], "unit-test")
        self.assertEqual(manifest["count"], 1)
        self.assertEqual(manifest["looks"][0]["name"], "Identity Test")
        self.assertTrue((out / "convert.log").is_file())

    def test_over_64_cubes_refused_before_conversion(self):
        inp = self._newdir("many")
        for i in range(65):
            (inp / f"x{i:02d}.cube").write_text("LUT_3D_SIZE 2\n", encoding="utf-8")
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            rc = C.main([str(inp)])
        self.assertEqual(rc, 3)
        self.assertIn("64", err.getvalue())

    def test_transcode_recomputes_crcs_and_10bit_gamma(self):
        e = bytearray(C.ZPL_ENTRY)
        e[:4] = b"id\0\0"
        e[32:37] = b"name\0"
        struct.pack_into("<II", e, 112, 15, 2)  # all channels, relative matrix
        struct.pack_into("<9h", e, 120, 1024, 0, 0, 0, 1024, 0, 0, 0, 1024)
        struct.pack_into("<8h", e, 156, 0, 0, 0, 0, 128, 128, 128, 128)
        for j in range(96):
            struct.pack_into("<I", e, 2196 + j * 4, j * 657 << 6)
        struct.pack_into("<I", e, C.ZPL_ENTRY - 4, C.crc32(e[:C.ZPL_ENTRY - 4]))
        zpl = C.ZPL_MAGIC + struct.pack("<III", 1, 1, C.ZPL_ENTRY) + struct.pack("<I", 0) + bytes(e)
        zpl += struct.pack("<I", C.crc32(zpl))
        # The serializer's reserved header field is at offset 20..24.
        zblob = C._make_zvl(zpl)
        info = C._validate_zvl(zblob)
        self.assertEqual(info[0]["name"], "name")
        z = zblob[C.ZVL_HEADER:C.ZVL_HEADER + C.ZVL_ENTRY]
        self.assertEqual(z[110], 2)
        self.assertEqual(struct.unpack_from("<I", z, 148)[0], 0)
        self.assertEqual(struct.unpack_from("<I", z, 148 + 95 * 4)[0], 1023)


if __name__ == "__main__":
    unittest.main()
