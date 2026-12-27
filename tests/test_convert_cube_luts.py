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
        self.assertIn("de00", manifest["looks"][0])
        self.assertIn("oklab", manifest["looks"][0])
        self.assertIn("skin", manifest["looks"][0])
        self.assertTrue((out / "convert.log").is_file())

    def test_single_file_input_matches_directory_and_has_metrics(self):
        root = self._newdir("single-file")
        cubes = root / "cubes"
        cubes.mkdir()
        _write_identity_cube(cubes / "solo.cube")
        out_dir = root / "out-dir"
        out_file = root / "out-file"
        rc, text = self._run_main([str(cubes), "--out", str(out_dir), "--name", "solo",
                                   "--iters", "1", "--jobs", "1"])
        self.assertEqual(rc, 0, text)
        rc, text = self._run_main([str(cubes / "solo.cube"), "--out", str(out_file),
                                   "--name", "solo", "--iters", "1", "--jobs", "1"])
        self.assertEqual(rc, 0, text)
        self.assertEqual((out_dir / "LUT" / "solo.bin").read_bytes(),
                         (out_file / "LUT" / "solo.bin").read_bytes())
        m_dir = json.loads((out_dir / "solo.manifest.json").read_text(encoding="utf-8"))
        m_file = json.loads((out_file / "solo.manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(m_dir["looks"], m_file["looks"])
        self.assertEqual(m_dir["sha256"], m_file["sha256"])
        self.assertTrue(all(k in m_file["looks"][0] for k in ("de00", "oklab", "skin")))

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

    def _run_main(self, argv):
        out = io.StringIO()
        err = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = C.main(argv)
        return rc, out.getvalue() + err.getvalue()

    def test_parallel_auto_matches_single_process_bytes_and_ids(self):
        root = self._newdir("parity")
        cubes = root / "cubes"
        (cubes / "sub1").mkdir(parents=True)
        (cubes / "sub2").mkdir()
        _write_identity_cube(cubes / "alpha.cube")
        _write_identity_cube(cubes / "sub1" / "same.cube")
        _write_identity_cube(cubes / "sub2" / "SAME.cube")
        _write_identity_cube(cubes / "!!.cube")
        _write_identity_cube(cubes / "UPPER.CUBE")
        _write_identity_cube(cubes / "胶片 01.cube")
        _write_identity_cube(cubes / ".hidden.cube")
        (root / "looks.json").write_text(
            json.dumps({"looks": [
                {"id": "cube-01", "nameEn": "Bang Look"},
                {"id": "same-2", "nameEn": "Second Same"},
            ]}),
            encoding="utf-8",
        )
        seq_out = root / "out-seq"
        par_out = root / "out-par"
        rc, text = self._run_main([str(cubes), "--out", str(seq_out), "--name", "pack",
                                   "--iters", "1", "--jobs", "1"])
        self.assertEqual(rc, 0, text)
        rc, text = self._run_main([str(cubes), "--out", str(par_out), "--name", "pack",
                                   "--iters", "1", "--jobs", "3"])
        self.assertEqual(rc, 0, text)

        seq_bin = (seq_out / "LUT" / "pack.bin").read_bytes()
        par_bin = (par_out / "LUT" / "pack.bin").read_bytes()
        self.assertEqual(seq_bin, par_bin)
        self.assertEqual((seq_out / "pack.zplook").read_bytes(), (par_out / "pack.zplook").read_bytes())
        seq_manifest = json.loads((seq_out / "pack.manifest.json").read_text(encoding="utf-8"))
        par_manifest = json.loads((par_out / "pack.manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(seq_manifest, par_manifest)

        looks = par_manifest["looks"]
        self.assertEqual([(x["id"], x["name"]) for x in looks], [
            ("cube-01", "Bang Look"),
            ("alpha", "alpha"),
            ("same", "same"),
            ("same-2", "Second Same"),
            ("upper", "UPPER"),
            ("01", "胶片 01"),
        ])
        self.assertEqual([x["cube"] for x in looks], [
            "!!.cube", "alpha.cube", "sub1/same.cube", "sub2/SAME.cube", "UPPER.CUBE",
            "胶片 01.cube"])
        self.assertTrue(all("de00" in x and "oklab" in x and "skin" in x for x in looks))
        self.assertTrue(all(e["matrix_relative"] for e in C._validate_zvl(par_bin)))
        for out in (seq_out, par_out):
            self.assertEqual([p.name for p in out.iterdir() if p.name.startswith(".lut-staging-")], [])

        # --abs-matrix must also travel through the parallel per-cube commands.
        abs_seq = root / "abs-seq"
        abs_par = root / "abs-par"
        rc, text = self._run_main([str(cubes), "--out", str(abs_seq), "--name", "pack",
                                   "--iters", "1", "--jobs", "1", "--abs-matrix"])
        self.assertEqual(rc, 0, text)
        rc, text = self._run_main([str(cubes), "--out", str(abs_par), "--name", "pack",
                                   "--iters", "1", "--jobs", "3", "--abs-matrix"])
        self.assertEqual(rc, 0, text)
        abs_bin = (abs_par / "LUT" / "pack.bin").read_bytes()
        self.assertEqual((abs_seq / "LUT" / "pack.bin").read_bytes(), abs_bin)
        self.assertTrue(all(not e["matrix_relative"] for e in C._validate_zvl(abs_bin)))
        abs_manifest = json.loads((abs_par / "pack.manifest.json").read_text(encoding="utf-8"))
        self.assertFalse(abs_manifest["matrix_relative"])

    def test_failed_run_keeps_previous_good_outputs(self):
        root = self._newdir("keep-old")
        cubes = root / "cubes"
        cubes.mkdir()
        _write_identity_cube(cubes / "good.cube")
        out = root / "out"
        rc, text = self._run_main([str(cubes), "--out", str(out), "--name", "keep",
                                   "--iters", "1", "--jobs", "1"])
        self.assertEqual(rc, 0, text)
        good = {p.relative_to(out): p.read_bytes() for p in out.rglob("*")
                if p.is_file() and p.name != "convert.log"}
        (cubes / "broken.cube").write_text("this is not a valid cube\n", encoding="utf-8")
        rc, text = self._run_main([str(cubes), "--out", str(out), "--name", "keep",
                                   "--iters", "1", "--jobs", "2"])
        self.assertEqual(rc, 4, text)
        self.assertIn("broken.cube", text)
        after = {p.relative_to(out): p.read_bytes() for p in out.rglob("*")
                 if p.is_file() and p.name != "convert.log"}
        self.assertEqual(after, good)
        self.assertIn("broken.cube", (out / "convert.log").read_text(encoding="utf-8"))
        self.assertEqual([p.name for p in out.iterdir() if p.name.startswith(".lut-staging-")], [])

    def test_invalid_options_and_names_rejected_before_conversion(self):
        inp = self._newdir("bad-args")
        (inp / "x.cube").write_text("unused", encoding="utf-8")
        rc, text = self._run_main([str(inp), "--iters", "0"])
        self.assertEqual(rc, 2)
        self.assertIn("--iters", text)
        rc, text = self._run_main([str(inp), "--jobs", "-1"])
        self.assertEqual(rc, 2)
        self.assertIn("--jobs", text)
        for bad in ("bad.", "bad ", "CON", "a" * 32, "bad|name"):
            rc, text = self._run_main([str(inp), "--name", bad])
            self.assertEqual(rc, 2, (bad, text))
        with contextlib.redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit) as cm:
                C.main([str(inp), "--jobs", "oops"])
        self.assertEqual(cm.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
