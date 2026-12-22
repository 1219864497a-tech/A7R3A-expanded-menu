"""Offline tests for tools/verify_arw14.py using synthetic in-memory TIFFs.

No real ARW and no camera/USB access is involved in these tests.
"""

from __future__ import annotations

import array
import contextlib
import shutil
import struct
import subprocess
import sys
import unittest
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools" / "verify_arw14.py"
sys.path.insert(0, str(ROOT / "tools"))

import verify_arw14 as v  # noqa: E402


@contextlib.contextmanager
def _temporary_dir():
    """Create a workspace-local temp dir without Windows mode-0o700 tempfile.

    ``tempfile.mkdtemp`` uses mode 0o700 on Windows; in restricted/sandboxed
    runners that can create a directory the same process then cannot list or
    delete.  A normal ``Path.mkdir`` plus best-effort cleanup is portable here.
    """

    path = ROOT / "tests" / ("verify_arw14_tmp_" + uuid.uuid4().hex)
    path.mkdir()
    try:
        yield path
    finally:
        shutil.rmtree(path, ignore_errors=True)


# TIFF tag numbers used by the independent synthetic-file builder below.
_TAGS = {
    "new_subfile_type": 254,
    "width": 256,
    "height": 257,
    "bits": 258,
    "compression": 259,
    "model": 272,
    "strip_offsets": 273,
    "samples_per_pixel": 277,
    "strip_byte_counts": 279,
    "planar": 284,
    "subifds": 330,
    "exposure": 33434,
    "exif_ifd": 34665,
    "iso": 34855,
    "black": 50714,
    "white": 50717,
}


def _append(buf: bytearray, blob: bytes, align: int = 2) -> int:
    if align > 1 and len(buf) % align:
        buf.extend(b"\x00" * (align - len(buf) % align))
    offset = len(buf)
    buf.extend(blob)
    return offset


def _encode_ifd(buf: bytearray, entries: list[tuple[int, int, int, object]]) -> int:
    """Append one IFD (and any external values it needs), returning its offset."""

    records = []
    for tag, ttype, count, value in entries:
        if isinstance(value, (bytes, bytearray)):
            blob = bytes(value)
            if len(blob) <= 4:
                word = blob.ljust(4, b"\x00")
            else:
                offset = _append(buf, blob)
                word = struct.pack("<I", offset)
        else:
            word = struct.pack("<I", int(value) & 0xFFFFFFFF)
        records.append(struct.pack("<HHI", tag, ttype, count) + word)
    ifd = struct.pack("<H", len(records)) + b"".join(records) + struct.pack("<I", 0)
    return _append(buf, ifd)


def _pack_u16_little(values) -> bytes:
    arr = array.array("H", values)
    if sys.byteorder != "little":
        arr.byteswap()
    return arr.tobytes()


def _make_arw(
    pixels=(),
    *,
    white=16383,
    black=512,
    compression=1,
    bits=16,
    width=None,
    height=None,
    model="ILCE-7RM3A",
    subfile_type=0,
    samples_per_pixel=1,
    planar=1,
    strips=None,
    ifd0_only=False,
    exposure=None,
    iso=100,
) -> bytes:
    """Build a synthetic little-endian TIFF, independently of the tool's builder.

    Any tag keyword set to None is omitted.  ``strips`` supplies multiple
    strips; otherwise ``pixels`` is one strip.  With ``ifd0_only`` the raw
    image tags live in IFD0 and no SubIFD is written.
    """

    buf = bytearray(8)
    strip_values = list(strips) if strips is not None else [list(pixels)]
    raw_strips = [_pack_u16_little(values) for values in strip_values]
    offsets = [_append(buf, raw) for raw in raw_strips]
    byte_counts = [len(raw) for raw in raw_strips]

    if width is None:
        width = len(strip_values[0])
    if height is None:
        height = len(strip_values) if strips is not None else 1

    raw_entries: list[tuple[int, int, int, object]] = []
    if subfile_type is not None:
        raw_entries.append((_TAGS["new_subfile_type"], 4, 1, subfile_type))
    raw_entries.append((_TAGS["width"], 4, 1, width))
    raw_entries.append((_TAGS["height"], 4, 1, height))
    if bits is not None:
        raw_entries.append((_TAGS["bits"], 3, 1, bits))
    if compression is not None:
        raw_entries.append((_TAGS["compression"], 3, 1, compression))
    if len(offsets) == 1:
        raw_entries.append((_TAGS["strip_offsets"], 4, 1, offsets[0]))
        raw_entries.append((_TAGS["strip_byte_counts"], 4, 1, byte_counts[0]))
    else:
        raw_entries.append(
            (_TAGS["strip_offsets"], 4, len(offsets), struct.pack(f"<{len(offsets)}I", *offsets))
        )
        raw_entries.append(
            (
                _TAGS["strip_byte_counts"],
                4,
                len(byte_counts),
                struct.pack(f"<{len(byte_counts)}I", *byte_counts),
            )
        )
    if samples_per_pixel is not None:
        raw_entries.append((_TAGS["samples_per_pixel"], 3, 1, samples_per_pixel))
    if planar is not None:
        raw_entries.append((_TAGS["planar"], 3, 1, planar))
    if black is not None:
        raw_entries.append((_TAGS["black"], 4, 1, black))
    if white is not None:
        raw_entries.append((_TAGS["white"], 4, 1, white))
    raw_entries.sort(key=lambda entry: entry[0])

    ifd0_entries: list[tuple[int, int, int, object]] = []
    if model is not None:
        model_bytes = model.encode("ascii") + b"\x00"
        ifd0_entries.append((_TAGS["model"], 2, len(model_bytes), model_bytes))
    if ifd0_only:
        ifd0_entries.extend(raw_entries)
    else:
        sub_off = _encode_ifd(buf, raw_entries)
        ifd0_entries.append((_TAGS["subifds"], 4, 1, sub_off))

    if exposure is not None or iso is not None:
        exif_entries: list[tuple[int, int, int, object]] = []
        if iso is not None:
            exif_entries.append((_TAGS["iso"], 3, 1, iso))
        if exposure is not None:
            exif_entries.append((_TAGS["exposure"], 5, 1, struct.pack("<II", *exposure)))
        exif_off = _encode_ifd(buf, exif_entries)
        ifd0_entries.append((_TAGS["exif_ifd"], 4, 1, exif_off))

    ifd0_entries.sort(key=lambda entry: entry[0])
    ifd0_off = _encode_ifd(buf, ifd0_entries)
    struct.pack_into("<2sHI", buf, 0, b"II", 42, ifd0_off)
    return bytes(buf)


class AnalyzeArwTests(unittest.TestCase):
    def test_uniform_14bit_midtones_pass_and_metadata(self):
        pixels = list(range(1000, 5000))
        buf = _make_arw(pixels, exposure=(1, 100), iso=100)
        rep = v.analyze_arw_bytes(buf, "synthetic_pass.ARW")

        self.assertEqual(rep.status, v.STATUS_PASS)
        self.assertTrue(rep.ok)
        self.assertTrue(rep.verdict.startswith("PASS:"))
        self.assertIn("TRUE 14-BIT ADC", rep.verdict)
        self.assertEqual(rep.model, "ILCE-7RM3A")
        self.assertEqual(rep.iso, 100)
        self.assertIn("1/100", rep.exposure_str)
        self.assertEqual((rep.width, rep.height), (4000, 1))
        self.assertEqual(rep.bits_per_sample, 16)
        self.assertEqual(rep.compression, 1)
        self.assertEqual((rep.black_level, rep.white_level), (512, 16383))
        self.assertEqual(rep.midtone_count, 4000)
        self.assertEqual(rep.mod4_counts, (1000, 1000, 1000, 1000))
        self.assertEqual(rep.mod4_pcts, (25.0, 25.0, 25.0, 25.0))
        self.assertIsNotNone(rep.hist_continuity)
        self.assertAlmostEqual(rep.hist_continuity, 1.0, places=6)
        self.assertEqual(rep.selection, "midtone-band")

        text = v.format_report(rep)
        self.assertIn("VERDICT", text)
        self.assertIn("25.00%", text)
        self.assertIn("WhiteLevel=16383", text)

    def test_shifted_12bit_sample_fails(self):
        pixels = [(value << 2) for value in range(250, 1250) for _ in range(4)]
        rep = v.analyze_arw_bytes(_make_arw(pixels, white=16380), "synthetic_12bit.ARW")

        self.assertEqual(rep.status, v.STATUS_FAIL)
        self.assertFalse(rep.ok)
        self.assertTrue(rep.verdict.startswith("FAIL:"))
        self.assertIn("12-BIT", rep.verdict)
        self.assertEqual(rep.white_level, 16380)
        self.assertEqual(rep.mod4_counts, (4000, 0, 0, 0))
        self.assertEqual(rep.mod4_pcts, (100.0, 0.0, 0.0, 0.0))
        self.assertEqual(rep.midtone_count, 4000)

    def test_metadata_only_14bit_claim_still_fails(self):
        pixels = [(value << 2) for value in range(1000, 5000)]
        rep = v.analyze_arw_bytes(_make_arw(pixels, white=16383), "metadata_only.ARW")

        self.assertEqual(rep.status, v.STATUS_FAIL)
        self.assertEqual(rep.white_level, 16383)
        self.assertIsNotNone(rep.mod4_counts)
        self.assertEqual(max(rep.mod4_pcts), 100.0)
        self.assertNotEqual(rep.status, v.STATUS_PASS)

    def test_whitelevel_16380_fails_even_with_uniform_residues(self):
        # A uniform mod-4 distribution alone is not enough: the 12-bit-shifted
        # full scale is a second, independent failure signal.
        pixels = list(range(1000, 5000))
        rep = v.analyze_arw_bytes(_make_arw(pixels, white=16380), "uniform_16380.ARW")

        self.assertEqual(rep.status, v.STATUS_FAIL)
        self.assertEqual(rep.mod4_counts, (1000, 1000, 1000, 1000))
        self.assertIn("16380", rep.verdict)
        self.assertIn("WhiteLevel", rep.verdict)

    def test_compressed_raw_is_unsupported_without_pixel_stats(self):
        buf = _make_arw(range(1000, 5000), compression=32767)
        rep = v.analyze_arw_bytes(buf, "compressed.ARW")

        self.assertEqual(rep.status, v.STATUS_UNSUPPORTED)
        self.assertFalse(rep.ok)
        self.assertTrue(rep.verdict.startswith("UNSUPPORTED:"))
        self.assertIn("Compression=32767", rep.verdict)
        self.assertEqual(rep.compression, 32767)
        self.assertEqual(rep.white_level, 16383)
        self.assertIsNone(rep.mod4_counts)
        self.assertIsNone(rep.mod4_pcts)
        self.assertIsNone(rep.hist_continuity)
        self.assertEqual(rep.midtone_count, 0)

    def test_unsupported_or_missing_raw_metadata(self):
        pixels = range(1000, 5000)
        cases = [
            ("compression=6", {"compression": 6}),
            ("missing compression", {"compression": None}),
            ("bits=14", {"bits": 14}),
            ("missing bits", {"bits": None}),
            ("missing white", {"white": None}),
            ("missing black", {"black": None}),
            ("samples per pixel=3", {"samples_per_pixel": 3}),
            ("planar=2", {"planar": 2}),
        ]
        for label, overrides in cases:
            with self.subTest(label=label):
                rep = v.analyze_arw_bytes(_make_arw(pixels, **overrides), label + ".ARW")
                self.assertEqual(rep.status, v.STATUS_UNSUPPORTED)
                self.assertFalse(rep.ok)
                self.assertIsNone(rep.mod4_counts)
                self.assertEqual(rep.midtone_count, 0)

    def test_missing_white_level_never_silently_defaults(self):
        rep = v.analyze_arw_bytes(
            _make_arw(range(1000, 5000), white=None), "missing_white.ARW"
        )
        self.assertEqual(rep.status, v.STATUS_UNSUPPORTED)
        self.assertIsNone(rep.white_level)
        self.assertIn("WhiteLevel", rep.verdict)
        self.assertNotIn("PASS", rep.verdict)

    def test_bad_or_short_tiff_inputs_are_unsupported(self):
        cases = {
            "empty": b"",
            "short": b"II*\x00",
            "not tiff": b"not an arw file at all",
            "big endian": b"MM\x00*\x00\x00\x00\x08" + b"\x00" * 32,
            "bad version": b"II\x2b\x00\x08\x00\x00\x00" + b"\x00" * 32,
            "bad ifd offset": b"II*\x00\xff\xff\xff\x7f" + b"\x00" * 16,
        }
        for label, buf in cases.items():
            with self.subTest(label=label):
                rep = v.analyze_arw_bytes(buf, label)
                self.assertEqual(rep.status, v.STATUS_UNSUPPORTED)
                self.assertEqual(rep.midtone_count, 0)
                self.assertIsNone(rep.mod4_counts)

    def test_uncompressed_but_truncated_strip_is_unsupported(self):
        # width*height claims 5000 samples, but the strip only has 4000.
        buf = _make_arw(range(1000, 5000), width=5000, height=1)
        rep = v.analyze_arw_bytes(buf, "short_strip.ARW")
        self.assertEqual(rep.status, v.STATUS_UNSUPPORTED)
        self.assertIn("truncated raw pixel data", rep.verdict)
        self.assertIsNone(rep.mod4_counts)

    def test_file_truncation_is_unsupported_not_a_crash(self):
        buf = _make_arw(range(1000, 5000))
        rep = v.analyze_arw_bytes(buf[:-12], "cut.ARW")
        self.assertEqual(rep.status, v.STATUS_UNSUPPORTED)
        self.assertIsNone(rep.mod4_counts)

    def test_unexpected_white_level_is_inconclusive_not_pass(self):
        pixels = list(range(1000, 5000))
        rep = v.analyze_arw_bytes(_make_arw(pixels, white=4095), "white_4095.ARW")
        self.assertEqual(rep.status, v.STATUS_INCONCLUSIVE)
        self.assertFalse(rep.ok)
        self.assertTrue(rep.verdict.startswith("INCONCLUSIVE:"))
        self.assertEqual(rep.white_level, 4095)
        self.assertIsNotNone(rep.mod4_counts)

    def test_nonuniform_residues_are_inconclusive_not_pass(self):
        # 60% residue 0 and about 13.3% for each other residue: neither the
        # uniform-14-bit band nor the dominant-residue failure threshold.
        pixels = [1000] * 2400 + [1001] * 533 + [1002] * 533 + [1003] * 534
        rep = v.analyze_arw_bytes(_make_arw(pixels), "mixed_residues.ARW")
        self.assertEqual(rep.status, v.STATUS_INCONCLUSIVE)
        self.assertEqual(rep.midtone_count, 4000)
        self.assertGreater(max(rep.mod4_pcts), v.PASS_MAX_RESIDUE_PCT)
        self.assertLess(max(rep.mod4_pcts), v.FAIL_DOMINANT_RESIDUE_PCT)

    def test_threshold_boundaries_are_inclusive_for_pass(self):
        # Counts: 18%, 32%, 18%, 32% -> exactly the inclusive PASS band edges.
        pixels = (
            [1000] * 1800 + [1001] * 3200 + [1002] * 1800 + [1003] * 3200
        )
        rep = v.analyze_arw_bytes(_make_arw(pixels), "at_pass_edges.ARW")
        self.assertEqual(rep.status, v.STATUS_PASS)
        self.assertEqual(min(rep.mod4_pcts), 18.0)
        self.assertEqual(max(rep.mod4_pcts), 32.0)

        # One count outside each edge on the low side -> INCONCLUSIVE.
        pixels_bad = (
            [1000] * 1799 + [1001] * 3201 + [1002] * 1800 + [1003] * 3200
        )
        rep_bad = v.analyze_arw_bytes(_make_arw(pixels_bad), "outside_pass_edges.ARW")
        self.assertEqual(rep_bad.status, v.STATUS_INCONCLUSIVE)
        self.assertLess(min(rep_bad.mod4_pcts), v.PASS_MIN_RESIDUE_PCT)

    def test_dominant_residue_at_75_percent_fails(self):
        pixels = [1000] * 3000 + [1001] * 333 + [1002] * 333 + [1003] * 334
        rep = v.analyze_arw_bytes(_make_arw(pixels), "at_fail_edge.ARW")
        self.assertEqual(rep.status, v.STATUS_FAIL)
        self.assertEqual(max(rep.mod4_pcts), 75.0)

    def test_insufficient_samples_are_inconclusive(self):
        rep = v.analyze_arw_bytes(_make_arw([1000, 1001, 1002, 1003]), "tiny.ARW")
        self.assertEqual(rep.status, v.STATUS_INCONCLUSIVE)
        self.assertIn("usable pixels", rep.verdict)
        self.assertEqual(rep.midtone_count, 4)
        self.assertEqual(rep.mod4_counts, (1, 1, 1, 1))

    def test_sparse_midtone_band_uses_labeled_fallback(self):
        # All pixels lie below BlackLevel+64 or above WhiteLevel-64, so the
        # declared band is empty.  The donor's non-clipped fallback is used,
        # needs >=1000 samples, and is labeled in the report.
        low = [100, 101, 102, 103]
        high = [16336, 16337, 16338, 16339]
        pixels = low * 300 + high * 300
        rep = v.analyze_arw_bytes(_make_arw(pixels), "fallback.ARW")
        self.assertEqual(rep.status, v.STATUS_PASS)
        self.assertEqual(rep.selection, "nonclipped-fallback")
        self.assertEqual(rep.midtone_count, 2400)
        self.assertEqual(rep.mod4_counts, (600, 600, 600, 600))

    def test_sparse_midtones_without_enough_fallback_pixels_inconclusive(self):
        rep = v.analyze_arw_bytes(
            _make_arw([100, 101, 102, 103]), "fallback_tiny.ARW"
        )
        self.assertEqual(rep.status, v.STATUS_INCONCLUSIVE)
        self.assertEqual(rep.selection, "nonclipped-fallback")
        self.assertEqual(rep.midtone_count, 4)

    def test_fully_clipped_image_is_inconclusive_without_stats(self):
        pixels = [0] * 2000 + [65535] * 2000
        rep = v.analyze_arw_bytes(_make_arw(pixels), "clipped.ARW")
        self.assertEqual(rep.status, v.STATUS_INCONCLUSIVE)
        self.assertIsNone(rep.selection)
        self.assertIsNone(rep.mod4_counts)
        self.assertEqual(rep.midtone_count, 0)
        self.assertIn("no usable", rep.verdict)

    def test_multiple_strips_are_concatenated_in_order(self):
        strips = [list(range(start, start + 1000)) for start in (1000, 2000, 3000, 4000)]
        rep = v.analyze_arw_bytes(_make_arw(strips=strips), "four_strips.ARW")
        self.assertEqual(rep.status, v.STATUS_PASS)
        self.assertEqual((rep.width, rep.height), (1000, 4))
        self.assertEqual(rep.midtone_count, 4000)
        self.assertEqual(rep.mod4_counts, (1000, 1000, 1000, 1000))

    def test_raw_tags_in_ifd0_without_subifd_are_supported(self):
        rep = v.analyze_arw_bytes(
            _make_arw(range(1000, 5000), ifd0_only=True), "ifd0_raw.ARW"
        )
        self.assertEqual(rep.status, v.STATUS_PASS)
        self.assertEqual(rep.mod4_counts, (1000, 1000, 1000, 1000))

    def test_too_few_fallback_samples_do_not_pass(self):
        # A too-small sample in the declared band with only a handful of
        # fallback pixels must not pass on a lucky residue distribution.
        rep = v.analyze_arw_bytes(
            _make_arw([100, 101, 102, 103] * 2), "too_few.ARW"
        )
        self.assertEqual(rep.status, v.STATUS_INCONCLUSIVE)
        self.assertFalse(rep.ok)


class VerifyArw14CliTests(unittest.TestCase):
    def _run(self, *args):
        return subprocess.run(
            [sys.executable, "-B", str(TOOL), *[str(arg) for arg in args]],
            cwd=str(ROOT),
            capture_output=True,
            text=True,
            timeout=120,
        )

    def test_help_and_self_test(self):
        help_result = self._run("--help")
        self.assertEqual(help_result.returncode, 0)
        self.assertIn("usage:", help_result.stdout.lower())
        self.assertIn("ARW", help_result.stdout)
        self.assertIn("exit codes", help_result.stdout)

        self_test = self._run("--self-test")
        self.assertEqual(self_test.returncode, 0, self_test.stderr)
        self.assertIn("Self-test PASSED", self_test.stdout)
        self.assertIn("synthetic_14bit.arw", self_test.stdout)
        self.assertIn("synthetic_12bit_shifted.arw", self_test.stdout)

    def test_no_files_is_usage_error(self):
        result = self._run()
        self.assertEqual(result.returncode, v.EXIT_USAGE)

    def test_missing_input_file_is_usage_error(self):
        with _temporary_dir() as tmp:
            missing = Path(tmp) / "does-not-exist.ARW"
            result = self._run(missing)
        self.assertEqual(result.returncode, v.EXIT_USAGE)
        self.assertIn("ERROR", result.stderr)

    def test_per_verdict_exit_codes(self):
        files = {
            "pass": _make_arw(range(1000, 5000)),
            "fail": _make_arw([(value << 2) for value in range(1000, 5000)]),
            "unsupported": _make_arw(range(1000, 5000), compression=32767),
            "inconclusive": _make_arw(range(1000, 5000), white=4095),
        }
        expected_codes = {
            "pass": v.EXIT_PASS,
            "fail": v.EXIT_FAIL,
            "unsupported": v.EXIT_UNSUPPORTED,
            "inconclusive": v.EXIT_INCONCLUSIVE,
        }
        expected_status = {
            "pass": "VERDICT        : PASS:",
            "fail": "VERDICT        : FAIL:",
            "unsupported": "VERDICT        : UNSUPPORTED:",
            "inconclusive": "VERDICT        : INCONCLUSIVE:",
        }
        with _temporary_dir() as tmp:
            for label, data in files.items():
                path = Path(tmp) / (label + ".ARW")
                path.write_bytes(data)
                with self.subTest(label=label):
                    result = self._run(path)
                    self.assertEqual(
                        result.returncode,
                        expected_codes[label],
                        result.stdout + result.stderr,
                    )
                    self.assertIn(expected_status[label], result.stdout)

    def test_multiple_files_aggregate_precedence_and_spaces_in_path(self):
        with _temporary_dir() as tmp:
            tmp_path = Path(tmp)
            pass_path = tmp_path / "a pass with spaces.ARW"
            fail_path = tmp_path / "b fail.ARW"
            unsupported_path = tmp_path / "c compressed.ARW"
            missing_path = tmp_path / "d missing.ARW"
            pass_path.write_bytes(_make_arw(range(1000, 5000)))
            fail_path.write_bytes(
                _make_arw([(value << 2) for value in range(1000, 5000)])
            )
            unsupported_path.write_bytes(
                _make_arw(range(1000, 5000), compression=32767)
            )

            pass_only = self._run(pass_path)
            self.assertEqual(pass_only.returncode, v.EXIT_PASS, pass_only.stderr)

            pass_and_unsupported = self._run(pass_path, unsupported_path)
            self.assertEqual(pass_and_unsupported.returncode, v.EXIT_UNSUPPORTED)
            self.assertIn("PASS:", pass_and_unsupported.stdout)
            self.assertIn("UNSUPPORTED:", pass_and_unsupported.stdout)

            with_fail = self._run(pass_path, unsupported_path, fail_path)
            self.assertEqual(with_fail.returncode, v.EXIT_FAIL)

            with_missing = self._run(pass_path, missing_path, fail_path)
            self.assertEqual(with_missing.returncode, v.EXIT_USAGE)
            self.assertIn("ERROR", with_missing.stderr)


if __name__ == "__main__":
    unittest.main()
