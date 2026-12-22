#!/usr/bin/env python3
"""Host-only, offline 14-bit evidence checker for uncompressed ARW/TIFF files.

Adapted from ``flash_mods/verify_arw_14bit.py`` in the elser3a/a7r3-ram-extension-menu
repository, branch ``origin/feat/flash-mods``, commit ``8bd977c`` (author: code11).
That project is GPL-3.0; this adapted file is distributed under this repository's
GPL-3.0 license (see LICENSE).  Only the host-side verification algorithm was
ported -- no Flash patching tool or R3 firmware address is included here.

The check looks at TIFF metadata and, for uncompressed 16-bit raw IFDs, at the
two least-significant bits of midtone pixels:

* a 14-bit readout kept in a 16-bit container normally has WhiteLevel 16383 and
  a roughly uniform distribution of pixel values modulo 4 (about 25% each);
* 12-bit data shifted left by two bits has WhiteLevel 16380 and all values
  congruent to 0 modulo 4 (one residue gets about 100%).

This is a heuristic, not cryptographic proof of the sensor readout.  The
thresholds were inherited from the ILCE-7RM3 donor and have NOT yet been
calibrated against a real A7R3A BULB ARW.  Missing metadata, unsupported
layouts, compressed raw and unusable samples are explicitly reported as
UNSUPPORTED or INCONCLUSIVE and are never counted as PASS.

The test assumes 12-bit camera data is shifted left into the 16-bit container
(so its values are multiples of 4) and reports WhiteLevel 16380.  It cannot
prove the ADC resolution on its own: for example, unshifted 12-bit values with
a misleading WhiteLevel of 16383 and uniform mod-4 residues can resemble a
dark 14-bit image.  When the declared [BlackLevel+64, WhiteLevel-64] band has
fewer than 1000 pixels, the donor's 1..16382 non-clipped fallback is used and
the report labels that selection.

The tool is offline only: it never opens a camera or USB device and opens ARW
inputs read-only.  Run ``--help`` for usage and exit-code information.
"""

from __future__ import annotations

import argparse
import array
import mmap
import os
import struct
import sys
from dataclasses import dataclass
from pathlib import Path


# TIFF tags used by the verifier.
TAG_NEW_SUBFILE_TYPE = 254
TAG_IMAGE_WIDTH = 256
TAG_IMAGE_LENGTH = 257
TAG_BITS_PER_SAMPLE = 258
TAG_COMPRESSION = 259
TAG_MODEL = 272
TAG_STRIP_OFFSETS = 273
TAG_SAMPLES_PER_PIXEL = 277
TAG_STRIP_BYTE_COUNTS = 279
TAG_PLANAR_CONFIGURATION = 284
TAG_SUB_IFDS = 330
TAG_EXPOSURE_TIME = 33434
TAG_EXIF_IFD = 34665
TAG_ISO_SPEED_RATINGS = 34855
TAG_BLACK_LEVEL = 50714
TAG_WHITE_LEVEL = 50717


# Exit codes.  "Inconclusive" is separate from "unsupported": the format may
# be supported but the sample cannot establish 14-bit readout either way.
EXIT_PASS = 0
EXIT_FAIL = 1
EXIT_USAGE = 2
EXIT_UNSUPPORTED = 3
EXIT_INCONCLUSIVE = 4

STATUS_PASS = "PASS"
STATUS_FAIL = "FAIL"
STATUS_UNSUPPORTED = "UNSUPPORTED"
STATUS_INCONCLUSIVE = "INCONCLUSIVE"

EXIT_BY_STATUS = {
    STATUS_PASS: EXIT_PASS,
    STATUS_FAIL: EXIT_FAIL,
    STATUS_UNSUPPORTED: EXIT_UNSUPPORTED,
    STATUS_INCONCLUSIVE: EXIT_INCONCLUSIVE,
}


# Classification thresholds (inherited from the ILCE-7RM3 donor; provisional
# for A7R3A until a real BULB ARW sample has been measured).
TRUE_14BIT_WHITE_LEVEL = 16383  # (1 << 14) - 1
TWELVE_BIT_SHIFTED_WHITE_LEVEL = 16380  # ((1 << 12) - 1) << 2
MIN_MIDTONE_SAMPLES = 1000
MIDTONE_EDGE_MARGIN = 64
PASS_MIN_RESIDUE_PCT = 18.0
PASS_MAX_RESIDUE_PCT = 32.0
FAIL_DOMINANT_RESIDUE_PCT = 75.0

# Fallback range used by the donor when the declared midtone band is sparse.
FALLBACK_MIN_VALUE = 1
FALLBACK_MAX_VALUE = 16382


# TIFF field types -> (struct format character, bytes per unit).
TIFF_TYPE_INFO = {
    1: ("B", 1),  # BYTE
    2: ("B", 1),  # ASCII (decoded specially)
    3: ("H", 2),  # SHORT
    4: ("I", 4),  # LONG
    5: ("II", 8),  # RATIONAL (two unsigned longs)
    6: ("b", 1),  # SBYTE
    7: ("B", 1),  # UNDEFINED
    8: ("h", 2),  # SSHORT
    9: ("i", 4),  # SLONG
    10: ("ii", 8),  # SRATIONAL (two signed longs)
    11: ("f", 4),  # FLOAT
    12: ("d", 8),  # DOUBLE
    13: ("I", 4),  # IFD
    16: ("Q", 8),  # LONG8
    17: ("q", 8),  # SLONG8
    18: ("Q", 8),  # IFD8
}


class _TiffFormatError(ValueError):
    """Internal exception for a malformed TIFF structure."""


@dataclass
class ArwReport:
    """Structured analysis result for one ARW/TIFF buffer or file."""

    name: str
    status: str
    verdict: str
    model: str = "unknown"
    exposure_str: str = "unknown"
    iso: int | None = None
    width: int = 0
    height: int = 0
    bits_per_sample: int | None = None
    compression: int | None = None
    black_level: int | None = None
    white_level: int | None = None
    midtone_count: int = 0
    mod4_counts: tuple[int, int, int, int] | None = None
    mod4_pcts: tuple[float, float, float, float] | None = None
    hist_continuity: float | None = None
    selection: str | None = None

    @property
    def ok(self) -> bool:
        """True only for an explicit PASS."""

        return self.status == STATUS_PASS


def _read_tag_value(data, ttype: int, count: int, raw_val_field: bytes):
    """Decode one little-endian TIFF tag value (inline or at an offset)."""

    info = TIFF_TYPE_INFO.get(ttype)
    if info is None or count <= 0:
        return None
    fmt_unit, unit_size = info
    total_size = count * unit_size
    if total_size <= 4:
        buf = raw_val_field[:total_size]
    else:
        offset = struct.unpack_from("<I", raw_val_field, 0)[0]
        if offset + total_size > len(data):
            return None
        buf = data[offset : offset + total_size]

    if ttype == 2:  # ASCII
        return bytes(buf).split(b"\x00", 1)[0].decode("ascii", errors="replace").strip()

    if ttype in (5, 10):  # RATIONAL / SRATIONAL
        sub_fmt = "<ii" if ttype == 10 else "<II"
        vals = [struct.unpack_from(sub_fmt, buf, i * 8) for i in range(count)]
        return vals[0] if count == 1 else vals

    vals = struct.unpack_from(f"<{count}{fmt_unit}", buf, 0)
    return vals[0] if count == 1 else list(vals)


# Only decode the tags that are relevant to each IFD.  In particular, do not
# expand Sony MakerNote (a large UNDEFINED blob) into Python integers.
_RAW_TAGS = frozenset(
    {
        TAG_NEW_SUBFILE_TYPE,
        TAG_IMAGE_WIDTH,
        TAG_IMAGE_LENGTH,
        TAG_BITS_PER_SAMPLE,
        TAG_COMPRESSION,
        TAG_STRIP_OFFSETS,
        TAG_SAMPLES_PER_PIXEL,
        TAG_STRIP_BYTE_COUNTS,
        TAG_PLANAR_CONFIGURATION,
        TAG_BLACK_LEVEL,
        TAG_WHITE_LEVEL,
    }
)
_IFD0_TAGS = _RAW_TAGS | {TAG_MODEL, TAG_SUB_IFDS, TAG_EXIF_IFD}
_EXIF_TAGS = {TAG_EXPOSURE_TIME, TAG_ISO_SPEED_RATINGS}


def _parse_ifd(data, offset: int, wanted=None) -> dict[int, object]:
    """Parse one little-endian TIFF IFD at ``offset`` with bounds checks.

    When ``wanted`` is given, only those tags are decoded and stored.  Raises
    ``_TiffFormatError`` for a malformed IFD table; callers turn that into an
    UNSUPPORTED result rather than letting malformed input crash the tool.
    """

    if not isinstance(offset, int) or offset <= 0 or offset + 2 > len(data):
        raise _TiffFormatError(f"IFD offset {offset} is outside the file")
    entry_count = struct.unpack_from("<H", data, offset)[0]
    table_end = offset + 2 + entry_count * 12
    if table_end + 4 > len(data):
        raise _TiffFormatError(f"IFD at {offset} is truncated")

    tags: dict[int, object] = {}
    pos = offset + 2
    for _ in range(entry_count):
        tag, ttype, count = struct.unpack_from("<HHI", data, pos)
        if wanted is None or tag in wanted:
            raw_val_field = data[pos + 8 : pos + 12]
            value = _read_tag_value(data, ttype, count, raw_val_field)
            if value is not None:
                tags[tag] = value
        pos += 12
    return tags


def _rational_to_int(num: int, den: int) -> int:
    """Convert a TIFF rational to an integer, matching the donor's rounding."""

    return int(round(num / den)) if den else 0


def _as_int_list(val: object) -> list[int]:
    """Normalize a scalar, array or rational tag value to a list of ints."""

    if val is None:
        return []
    # A single RATIONAL is returned as a 2-tuple of ints.  Integer arrays are
    # returned as a list, so there is no ambiguity here.
    if isinstance(val, tuple) and len(val) == 2 and all(isinstance(x, int) for x in val):
        return [_rational_to_int(val[0], val[1])]
    if isinstance(val, (list, tuple)):
        out: list[int] = []
        for item in val:
            if isinstance(item, (list, tuple)) and len(item) == 2:
                out.append(_rational_to_int(int(item[0]), int(item[1])))
            elif isinstance(item, (int, float)):
                out.append(int(round(item)))
        return out
    if isinstance(val, (int, float)):
        return [int(round(val))]
    return []


def _as_first_int(val: object) -> int | None:
    """Return the first integer element from a scalar or sequence value."""

    ints = _as_int_list(val)
    return ints[0] if ints else None


def _format_exposure(val: object) -> str:
    """Format an EXIF ExposureTime rational."""

    if not isinstance(val, tuple) or len(val) != 2:
        return "unknown"
    num, den = val
    if den == 0:
        return f"{num}/0"
    sec = num / den
    if sec >= 1.0:
        return f"{sec:.3g}s ({num}/{den})"
    return f"1/{den / num:.3g}s ({num}/{den})" if num else "0s"


def _residue_counts(hist: list[int], lo: int, hi: int) -> tuple[int, int, int, int]:
    """Count selected values by ``value % 4`` using the 16-bit histogram."""

    counts = [0, 0, 0, 0]
    lo = max(0, lo)
    hi = min(65535, hi)
    for v in range(lo, hi + 1):
        c = hist[v]
        if c:
            counts[v & 3] += c
    return counts[0], counts[1], counts[2], counts[3]


def _hist_percentile(hist: list[int], lo: int, hi: int, n: int, fraction: float) -> int:
    """Return the nearest-rank value for ``fraction`` from a histogram."""

    rank = int(fraction * (n - 1))
    cumulative = 0
    for v in range(lo, hi + 1):
        cumulative += hist[v]
        if cumulative > rank:
            return v
    return hi


def _hist_continuity(hist: list[int], lo: int, hi: int, n: int) -> float:
    """Populated fraction of the histogram between the 5th and 95th percentiles."""

    p5 = _hist_percentile(hist, lo, hi, n, 0.05)
    p95 = _hist_percentile(hist, lo, hi, n, 0.95)
    span = max(1, p95 - p5 + 1)
    unique_in_span = sum(1 for v in range(p5, p95 + 1) if hist[v])
    return unique_in_span / span


def _accumulate_histogram(data, spans, sample_count: int) -> list[int]:
    """Build a 16-bit value histogram over at most ``sample_count`` samples."""

    hist = [0] * 65536
    remaining = sample_count
    for off, cnt in spans:
        if remaining <= 0:
            break
        take = min(cnt // 2, remaining)
        if take <= 0:
            continue
        view = memoryview(data)[off : off + take * 2].cast("H")
        try:
            if sys.byteorder == "little":
                for v in view:
                    hist[v] += 1
            else:
                values = array.array("H")
                values.frombytes(view)
                values.byteswap()
                for v in values:
                    hist[v] += 1
        finally:
            view.release()
        remaining -= take
    if remaining:
        raise _TiffFormatError("strip data ended before width*height samples")
    return hist


def analyze_arw_bytes(data, name: str = "<memory>") -> ArwReport:
    """Analyze an ARW/TIFF byte buffer (or read-only mmap) and return a report."""

    meta = {
        "model": "unknown",
        "exposure_str": "unknown",
        "iso": None,
        "width": 0,
        "height": 0,
        "bits_per_sample": None,
        "compression": None,
        "black_level": None,
        "white_level": None,
    }

    def make(status: str, text: str, **extra) -> ArwReport:
        fields = dict(meta)
        fields.update(extra)
        return ArwReport(name=name, status=status, verdict=f"{status}: {text}", **fields)

    def unsupported(reason: str) -> ArwReport:
        return make(STATUS_UNSUPPORTED, reason)

    try:
        if len(data) < 8:
            return unsupported("file is too short to be a TIFF/ARW file")
        byte_order = data[:2]
        if byte_order == b"MM":
            return unsupported("big-endian TIFF is not supported; Sony ARW uses little-endian II")
        if byte_order != b"II":
            return unsupported("not a TIFF/ARW file (missing little-endian II header)")
        version, ifd0_offset = struct.unpack_from("<HI", data, 2)
        if version != 42:
            return unsupported(f"unexpected TIFF version {version} (expected 42)")
        ifd0 = _parse_ifd(data, ifd0_offset, _IFD0_TAGS)
    except (_TiffFormatError, struct.error, IndexError, OverflowError) as exc:
        return unsupported(f"malformed TIFF header or IFD0: {exc}")

    meta["model"] = str(ifd0.get(TAG_MODEL) or "unknown")
    exif_offset = _as_first_int(ifd0.get(TAG_EXIF_IFD))
    exif_ifd: dict[int, object] = {}
    if exif_offset:
        try:
            exif_ifd = _parse_ifd(data, exif_offset, _EXIF_TAGS)
        except (_TiffFormatError, struct.error, IndexError, OverflowError):
            exif_ifd = {}
    meta["exposure_str"] = _format_exposure(exif_ifd.get(TAG_EXPOSURE_TIME))
    meta["iso"] = _as_first_int(exif_ifd.get(TAG_ISO_SPEED_RATINGS))

    # Candidate raw IFDs: SubIFDs plus the IFD0 fallback, as in the donor.
    subifds: list[dict[int, object]] = []
    for off in _as_int_list(ifd0.get(TAG_SUB_IFDS)):
        if off <= 0:
            continue
        try:
            subifds.append(_parse_ifd(data, off, _RAW_TAGS))
        except (_TiffFormatError, struct.error, IndexError, OverflowError):
            continue

    def area(ifd: dict[int, object]) -> int:
        return (_as_first_int(ifd.get(TAG_IMAGE_WIDTH)) or 0) * (
            _as_first_int(ifd.get(TAG_IMAGE_LENGTH)) or 0
        )

    def preference(ifd: dict[int, object]) -> tuple[int, int]:
        # Prefer the largest image; on a tie prefer an uncompressed candidate
        # so a file carrying both representations can still be checked.
        return area(ifd), 1 if _as_first_int(ifd.get(TAG_COMPRESSION)) == 1 else 0

    full_res_subs = [
        ifd
        for ifd in subifds
        if (_as_first_int(ifd.get(TAG_NEW_SUBFILE_TYPE)) or 0) == 0
        and (_as_first_int(ifd.get(TAG_IMAGE_WIDTH)) or 0) > 0
        and (_as_first_int(ifd.get(TAG_IMAGE_LENGTH)) or 0) > 0
    ]
    if full_res_subs:
        raw_ifd = max(full_res_subs, key=preference)
    elif subifds:
        raw_ifd = max(subifds, key=preference)
    else:
        raw_ifd = ifd0

    width = _as_first_int(raw_ifd.get(TAG_IMAGE_WIDTH)) or 0
    height = _as_first_int(raw_ifd.get(TAG_IMAGE_LENGTH)) or 0
    bits_per_sample = _as_first_int(raw_ifd.get(TAG_BITS_PER_SAMPLE))
    compression = _as_first_int(raw_ifd.get(TAG_COMPRESSION))
    black_level = _as_first_int(raw_ifd.get(TAG_BLACK_LEVEL))
    white_level = _as_first_int(raw_ifd.get(TAG_WHITE_LEVEL))
    meta.update(
        {
            "width": width,
            "height": height,
            "bits_per_sample": bits_per_sample,
            "compression": compression,
            "black_level": black_level,
            "white_level": white_level,
        }
    )

    if width <= 0 or height <= 0:
        return unsupported("missing or invalid ImageWidth/ImageLength in the raw IFD")

    if compression == 32767:
        return unsupported(
            "lossless-compressed raw (Compression=32767); shoot Uncompressed RAW for the low-bit check"
        )
    if compression is None:
        return unsupported("missing Compression tag; cannot confirm uncompressed raw")
    if compression != 1:
        return unsupported(f"unsupported Compression={compression}; only uncompressed raw (1) is checked")

    if bits_per_sample is None:
        return unsupported("missing BitsPerSample; cannot confirm a 16-bit container")
    if bits_per_sample != 16:
        return unsupported(f"unsupported BitsPerSample={bits_per_sample}; expected 16-bit container")

    samples_per_pixel = _as_first_int(raw_ifd.get(TAG_SAMPLES_PER_PIXEL))
    if samples_per_pixel is not None and samples_per_pixel != 1:
        return unsupported(f"unsupported SamplesPerPixel={samples_per_pixel}; expected 1")
    planar_configuration = _as_first_int(raw_ifd.get(TAG_PLANAR_CONFIGURATION))
    if planar_configuration is not None and planar_configuration != 1:
        return unsupported(
            f"unsupported PlanarConfiguration={planar_configuration}; expected 1 (chunky)"
        )

    if white_level is None:
        return unsupported(
            "missing WhiteLevel (tag 50717); refusing to classify without full-scale metadata"
        )
    if black_level is None:
        return unsupported("missing BlackLevel (tag 50714); cannot select midtones safely")
    if not (0 <= black_level <= 65535 and 0 <= white_level <= 65535):
        return unsupported(f"BlackLevel/WhiteLevel out of 16-bit range: {black_level}/{white_level}")
    if black_level >= white_level:
        return unsupported(f"invalid levels: BlackLevel {black_level} >= WhiteLevel {white_level}")

    strip_offsets = _as_int_list(raw_ifd.get(TAG_STRIP_OFFSETS))
    strip_counts = _as_int_list(raw_ifd.get(TAG_STRIP_BYTE_COUNTS))
    if not strip_offsets or not strip_counts or len(strip_offsets) != len(strip_counts):
        return unsupported("missing or mismatched StripOffsets/StripByteCounts")

    total_samples = 0
    for off, cnt in zip(strip_offsets, strip_counts):
        if off < 0 or cnt < 0 or off + cnt > len(data):
            return unsupported(f"strip out of bounds (offset={off}, byte_count={cnt}, file_size={len(data)})")
        if cnt % 2:
            return unsupported(f"odd StripByteCounts={cnt}; expected 16-bit little-endian samples")
        total_samples += cnt // 2

    expected_samples = width * height
    if total_samples < expected_samples:
        return unsupported(
            f"truncated raw pixel data: {total_samples} samples available, width*height={expected_samples}"
        )

    try:
        hist = _accumulate_histogram(
            data, list(zip(strip_offsets, strip_counts)), expected_samples
        )
    except (_TiffFormatError, ValueError, struct.error) as exc:
        return unsupported(f"could not decode raw pixel data: {exc}")

    lo = max(0, black_level + MIDTONE_EDGE_MARGIN)
    hi = min(65535, white_level - MIDTONE_EDGE_MARGIN)
    counts = _residue_counts(hist, lo, hi)
    n = sum(counts)
    selection = "midtone-band"
    if n < MIN_MIDTONE_SAMPLES:
        # Donor fallback: if the declared midtone band is sparse, look at all
        # non-clipped values instead, but still require a meaningful sample
        # count before allowing any classification.
        fallback = _residue_counts(hist, FALLBACK_MIN_VALUE, FALLBACK_MAX_VALUE)
        fallback_n = sum(fallback)
        if fallback_n > 0:
            counts = fallback
            n = fallback_n
            lo, hi = FALLBACK_MIN_VALUE, FALLBACK_MAX_VALUE
            selection = "nonclipped-fallback"

    if n == 0:
        return make(
            STATUS_INCONCLUSIVE,
            "no usable non-clipped pixels",
            selection=None,
        )

    pcts = tuple((c * 100.0) / n for c in counts)
    continuity = _hist_continuity(hist, lo, hi, n)
    stats = {
        "midtone_count": n,
        "mod4_counts": counts,
        "mod4_pcts": pcts,
        "hist_continuity": continuity,
        "selection": selection,
    }
    if n < MIN_MIDTONE_SAMPLES:
        return make(
            STATUS_INCONCLUSIVE,
            f"only {n} usable pixels (need at least {MIN_MIDTONE_SAMPLES} for a classification)",
            **stats,
        )

    min_pct = min(pcts)
    max_pct = max(pcts)
    if max_pct >= FAIL_DOMINANT_RESIDUE_PCT:
        dominant = max(range(4), key=lambda i: counts[i])
        return make(
            STATUS_FAIL,
            "12-BIT (SHIFTED/QUANTIZED): "
            f"value % 4 == {dominant} holds {max_pct:.2f}% of selected pixels "
            f"(>= {FAIL_DOMINANT_RESIDUE_PCT:.0f}%)",
            **stats,
        )
    if white_level == TWELVE_BIT_SHIFTED_WHITE_LEVEL:
        return make(
            STATUS_FAIL,
            "12-BIT (SHIFTED/QUANTIZED): WhiteLevel 16380 is the 12-bit-shifted full scale "
            "(4*4095), not the 14-bit full scale 16383",
            **stats,
        )
    if white_level != TRUE_14BIT_WHITE_LEVEL:
        return make(
            STATUS_INCONCLUSIVE,
            f"WhiteLevel {white_level} is neither 16383 (14-bit) nor 16380 (12-bit-shifted); "
            "the donor thresholds are not calibrated for this sample",
            **stats,
        )
    if min_pct >= PASS_MIN_RESIDUE_PCT and max_pct <= PASS_MAX_RESIDUE_PCT:
        return make(
            STATUS_PASS,
            "TRUE 14-BIT ADC evidence: WhiteLevel=16383 and all mod-4 residues are within "
            f"{PASS_MIN_RESIDUE_PCT:.0f}%..{PASS_MAX_RESIDUE_PCT:.0f}%",
            **stats,
        )
    return make(
        STATUS_INCONCLUSIVE,
        f"WhiteLevel=16383 but mod-4 residues span {min_pct:.2f}%..{max_pct:.2f}% "
        f"(need each within {PASS_MIN_RESIDUE_PCT:.0f}%..{PASS_MAX_RESIDUE_PCT:.0f}%); "
        "cannot classify this sample",
        **stats,
    )


def analyze_arw(path: str | Path) -> ArwReport:
    """Read an ARW/TIFF file read-only (mmap) and return its report.

    Raises OSError if the file cannot be opened; malformed content is reported
    as UNSUPPORTED instead of raising.
    """

    with open(path, "rb") as fh:
        if os.fstat(fh.fileno()).st_size == 0:
            return analyze_arw_bytes(b"", str(path))
        with mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ) as mapped:
            return analyze_arw_bytes(mapped, str(path))


def format_report(rep: ArwReport) -> str:
    """Format an analysis report for humans."""

    bits = "missing" if rep.bits_per_sample is None else str(rep.bits_per_sample)
    compression = "missing" if rep.compression is None else str(rep.compression)
    black = "missing" if rep.black_level is None else str(rep.black_level)
    white = "missing" if rep.white_level is None else str(rep.white_level)
    iso = "unknown" if rep.iso is None else str(rep.iso)
    lines = [
        f"=== {rep.name} ===",
        f"  Model          : {rep.model}",
        f"  Exposure / ISO : {rep.exposure_str} / ISO {iso}",
        f"  RAW Dims       : {rep.width}x{rep.height}, BitsPerSample={bits}, Compression={compression}",
        f"  Black / White  : {black} / {white}",
    ]
    if rep.mod4_pcts is not None and rep.mod4_counts is not None:
        lines.append(f"  Midtone pixels : {rep.midtone_count} ({rep.selection or 'unknown selection'})")
        lines.append(
            "  val % 4 dist   : "
            f"0:{rep.mod4_pcts[0]:.2f}% ({rep.mod4_counts[0]}), "
            f"1:{rep.mod4_pcts[1]:.2f}% ({rep.mod4_counts[1]}), "
            f"2:{rep.mod4_pcts[2]:.2f}% ({rep.mod4_counts[2]}), "
            f"3:{rep.mod4_pcts[3]:.2f}% ({rep.mod4_counts[3]})"
        )
        if rep.hist_continuity is not None:
            lines.append(
                f"  Hist continuity: {rep.hist_continuity:.4f} (p5..p95 populated fraction)"
            )
    lines.append(f"  VERDICT        : {rep.verdict}")
    return "\n".join(lines)


def print_report(rep: ArwReport, file=None) -> None:
    """Print a human-readable ARW analysis report."""

    print(format_report(rep), file=file or sys.stdout)


def _build_synthetic_tiff(
    white_level: int,
    pixel_values: list[int],
    *,
    black_level: int = 512,
    compression: int = 1,
    bits_per_sample: int = 16,
    include_white_level: bool = True,
    include_black_level: bool = True,
    model: str = "ILCE-7RM3A",
    subfile_type: int = 0,
) -> bytes:
    """Build a minimal synthetic little-endian ARW-like TIFF entirely in memory.

    Layout used only for self-tests: TIFF header -> IFD0 (Model, SubIFDs,
    ExifIFD) -> ExifIFD (ISO only) -> Model string -> raw SubIFD -> pixels.
    """

    pixels = array.array("H", pixel_values)
    if sys.byteorder != "little":
        pixels.byteswap()
    raw_pixels = pixels.tobytes()
    width = len(pixel_values)

    def align2(value: int) -> int:
        return (value + 1) & ~1

    model_bytes = model.encode("ascii") + b"\x00"
    ifd0_off = 8
    ifd0_size = 2 + 3 * 12 + 4
    exif_off = align2(ifd0_off + ifd0_size)
    exif_size = 2 + 1 * 12 + 4
    model_off = align2(exif_off + exif_size)

    raw_entries = [
        (TAG_NEW_SUBFILE_TYPE, 4, 1, subfile_type),
        (TAG_IMAGE_WIDTH, 4, 1, width),
        (TAG_IMAGE_LENGTH, 4, 1, 1),
        (TAG_BITS_PER_SAMPLE, 3, 1, bits_per_sample),
        (TAG_COMPRESSION, 3, 1, compression),
    ]
    if include_white_level:
        raw_entries.append((TAG_WHITE_LEVEL, 4, 1, white_level))
    if include_black_level:
        raw_entries.append((TAG_BLACK_LEVEL, 4, 1, black_level))
    raw_entries.extend(
        [
            (TAG_SAMPLES_PER_PIXEL, 3, 1, 1),
            (TAG_PLANAR_CONFIGURATION, 3, 1, 1),
        ]
    )

    # StripOffsets/StripByteCounts depend on the pixel offset, which depends on
    # the raw IFD size, so patch those two entries after computing the layout.
    sub_off = align2(model_off + len(model_bytes))
    sub_size = 2 + (len(raw_entries) + 2) * 12 + 4
    pixel_off = align2(sub_off + sub_size)

    raw_entries_with_strips = [
        (TAG_STRIP_OFFSETS, 4, 1, pixel_off),
        (TAG_STRIP_BYTE_COUNTS, 4, 1, len(raw_pixels)),
    ]
    # Keep TIFF entries in ascending tag order (not required, but realistic).
    all_raw_entries = sorted(raw_entries + raw_entries_with_strips, key=lambda e: e[0])

    buf = bytearray(pixel_off + len(raw_pixels))
    struct.pack_into("<2sHI", buf, 0, b"II", 42, ifd0_off)

    # IFD0: Model (ASCII, external), SubIFDs, ExifIFD.
    struct.pack_into("<H", buf, ifd0_off, 3)
    ifd0_entries = [
        (TAG_MODEL, 2, len(model_bytes), model_off),
        (TAG_SUB_IFDS, 4, 1, sub_off),
        (TAG_EXIF_IFD, 4, 1, exif_off),
    ]
    for i, (tag, ttype, count, value) in enumerate(ifd0_entries):
        struct.pack_into("<HHII", buf, ifd0_off + 2 + i * 12, tag, ttype, count, value)
    struct.pack_into("<I", buf, ifd0_off + 2 + 3 * 12, 0)

    # ExifIFD: ISO only.
    struct.pack_into("<H", buf, exif_off, 1)
    struct.pack_into("<HHII", buf, exif_off + 2, TAG_ISO_SPEED_RATINGS, 3, 1, 100)
    struct.pack_into("<I", buf, exif_off + 2 + 12, 0)

    buf[model_off : model_off + len(model_bytes)] = model_bytes

    # Raw SubIFD.
    struct.pack_into("<H", buf, sub_off, len(all_raw_entries))
    for i, (tag, ttype, count, value) in enumerate(all_raw_entries):
        struct.pack_into("<HHII", buf, sub_off + 2 + i * 12, tag, ttype, count, value)
    struct.pack_into("<I", buf, sub_off + 2 + len(all_raw_entries) * 12, 0)

    buf[pixel_off : pixel_off + len(raw_pixels)] = raw_pixels
    return bytes(buf)


def run_self_test() -> int:
    """Run synthetic, in-memory checks; never reads a real ARW file."""

    true_14bit_pixels = list(range(1000, 5000))
    shifted_12bit_pixels = [(value << 2) for value in range(250, 1250) for _ in range(4)]
    metadata_only_pixels = [(value << 2) for value in range(1000, 5000)]

    cases = [
        (
            "synthetic_14bit.arw",
            _build_synthetic_tiff(16383, true_14bit_pixels),
            STATUS_PASS,
        ),
        (
            "synthetic_12bit_shifted.arw",
            _build_synthetic_tiff(16380, shifted_12bit_pixels),
            STATUS_FAIL,
        ),
        (
            "synthetic_metadata_only_14bit.arw",
            _build_synthetic_tiff(16383, metadata_only_pixels),
            STATUS_FAIL,
        ),
        (
            "synthetic_compressed.arw",
            _build_synthetic_tiff(16383, true_14bit_pixels, compression=32767),
            STATUS_UNSUPPORTED,
        ),
        (
            "synthetic_missing_whitelevel.arw",
            _build_synthetic_tiff(16383, true_14bit_pixels, include_white_level=False),
            STATUS_UNSUPPORTED,
        ),
    ]

    ok = True
    for name, buf, expected in cases:
        rep = analyze_arw_bytes(buf, name)
        print_report(rep)
        if rep.status != expected:
            print(
                f"SELF-TEST MISMATCH: {name}: expected {expected}, got {rep.status}",
                file=sys.stderr,
            )
            ok = False
    if not ok:
        print("Self-test FAILED.", file=sys.stderr)
        return EXIT_FAIL
    print(f"Self-test PASSED ({len(cases)} synthetic, in-memory cases).")
    return EXIT_PASS


def _build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="verify_arw14.py",
        description=(
            "Offline host-only check for 14-bit low-bit evidence in uncompressed Sony ARW/TIFF "
            "files. Never connects to a camera or USB device."
        ),
        epilog=(
            "exit codes: 0=PASS, 1=FAIL, 2=usage/input error, 3=UNSUPPORTED, 4=INCONCLUSIVE.\n"
            "With several inputs the aggregate is 2 if any input could not be read, else 1 if "
            "any FAIL, else 3 if any UNSUPPORTED, else 4 if any INCONCLUSIVE, else 0.\n"
            "thresholds are provisional donor values: WhiteLevel 16383, each mod-4 residue "
            "18..32% for PASS, >=75% dominant residue or WhiteLevel 16380 -> FAIL; "
            "at least 1000 usable pixels are required.\n"
            "examples:\n"
            "  python tools/verify_arw14.py photo.ARW\n"
            "  python tools/verify_arw14.py --self-test\n"
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("files", nargs="*", type=Path, help="ARW/TIFF file(s) to inspect")
    parser.add_argument(
        "--self-test",
        action="store_true",
        help="run built-in synthetic in-memory 14-bit / 12-bit checks and exit",
    )
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = _build_arg_parser()
    args = parser.parse_args(argv)

    if args.self_test:
        return run_self_test()
    if not args.files:
        parser.error("at least one ARW file is required (or use --self-test)")

    statuses: list[str] = []
    input_error = False
    for path in args.files:
        try:
            report = analyze_arw(path)
        except OSError as exc:
            input_error = True
            print(f"ERROR: cannot read {path}: {exc}", file=sys.stderr)
            continue
        print_report(report)
        statuses.append(report.status)

    if input_error:
        return EXIT_USAGE
    if STATUS_FAIL in statuses:
        return EXIT_FAIL
    if STATUS_UNSUPPORTED in statuses:
        return EXIT_UNSUPPORTED
    if STATUS_INCONCLUSIVE in statuses:
        return EXIT_INCONCLUSIVE
    if statuses and all(status == STATUS_PASS for status in statuses):
        return EXIT_PASS
    return EXIT_USAGE


if __name__ == "__main__":
    raise SystemExit(main())
