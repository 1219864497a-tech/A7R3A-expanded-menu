#!/usr/bin/env python3
"""Offline .cube -> ZPLOOK01 converter & 4-stage BIONZ X perceptual OKLab optimizer for Sony A7R3 v3.10.

Foolproof batch usage (recommended):
    1. Put one or more 3D .cube files into <repo>/lut_cubes/
       (optional subfolders std/, slog2/, slog3/, hlg/ or filename keywords).
    2. Run: python tools/cube_to_zplook.py   (or double-click 打包自定义LUT.bat)
       -> outputs build/custom-cubes.zplook and syncs to sd_card/LUT/ if present.

Advanced usage:
    python tools/cube_to_zplook.py --builtin-log-pack -o prebuilt/a7r3-log-rec709.zplook
    python tools/cube_to_zplook.py --cube my_slog3.cube --source slog3 --name "My SLog3" -o out.zplook
"""

from __future__ import annotations

import argparse
import json
import re
import shutil
import struct
import sys
import zlib
from pathlib import Path

try:
    import numpy as np
except ImportError:
    print("[!] 缺少 numpy，无法进行 .cube 色彩拟合。请先运行: pip install numpy", file=sys.stderr)
    raise SystemExit(1)

REPO_DIR = Path(__file__).resolve().parent.parent
DEFAULT_CUBE_DIR = REPO_DIR / "lut_cubes"
DEFAULT_OUT_PATH = REPO_DIR / "build" / "custom-cubes.zplook"
DEFAULT_BUILTIN_OUT = REPO_DIR / "prebuilt" / "a7r3-log-rec709.zplook"
DEFAULT_SD_LUT_DIR = REPO_DIR / "sd_card" / "LUT"
HW_CAL_PATH = Path(__file__).resolve().parent / "a7r3_hw_cal.json"
MAX_PACK_LOOKS = 64

ZPL_MAGIC = b"ZPLOOK01"
ZPL_HEADER = 24
ZPL_ENTRY = 2604

FLAG_MATRIX_MUL = 1 << 1
TARGET_SHIFT = 8
TARGET_IDS = {
    "std": 0,
    "slog2": 1,
    "slog3": 2,
    "hlg": 3,
}

# Verified byte-for-byte in A7R3 v3.10 av-cam.bin @ 0x89816e (VA 0x63e5e16e, uint16[405])
A7R3_GRID_PERM: tuple[int, ...] = (
      0,  75,   1,  76,   2,  77,   3,  78,   4, 135, 195, 136, 196, 137, 197,
    138, 198, 139,   5,  79,   6,  80,   7,  81,   8,  82,   9, 140, 199, 141,
    200, 142, 201, 143, 202, 144,  10,  83,  11,  84,  12,  85,  13,  86,  14,
    145, 203, 146, 204, 147, 205, 148, 206, 149,  15,  87,  16,  88,  17,  89,
     18,  90,  19, 150, 207, 151, 208, 152, 209, 153, 210, 154,  20,  91,  21,
     92,  22,  93,  23,  94,  24, 243, 293, 244, 294, 245, 295, 246, 296, 247,
    333, 373, 334, 374, 335, 375, 336, 376, 337, 248, 297, 249, 298, 250, 299,
    251, 300, 252, 338, 377, 339, 378, 340, 379, 341, 380, 342, 253, 301, 254,
    302, 255, 303, 256, 304, 257, 343, 381, 344, 382, 345, 383, 346, 384, 347,
    258, 305, 259, 306, 260, 307, 261, 308, 262, 348, 385, 349, 386, 350, 387,
    351, 388, 352, 263, 309, 264, 310, 265, 311, 266, 312, 267,  25,  95,  26,
     96,  27,  97,  28,  98,  29, 155, 211, 156, 212, 157, 213, 158, 214, 159,
     30,  99,  31, 100,  32, 101,  33, 102,  34, 160, 215, 161, 216, 162, 217,
    163, 218, 164,  35, 103,  36, 104,  37, 105,  38, 106,  39, 165, 219, 166,
    220, 167, 221, 168, 222, 169,  40, 107,  41, 108,  42, 109,  43, 110,  44,
    170, 223, 171, 224, 172, 225, 173, 226, 174,  45, 111,  46, 112,  47, 113,
     48, 114,  49, 268, 313, 269, 314, 270, 315, 271, 316, 272, 353, 389, 354,
    390, 355, 391, 356, 392, 357, 273, 317, 274, 318, 275, 319, 276, 320, 277,
    358, 393, 359, 394, 360, 395, 361, 396, 362, 278, 321, 279, 322, 280, 323,
    281, 324, 282, 363, 397, 364, 398, 365, 399, 366, 400, 367, 283, 325, 284,
    326, 285, 327, 286, 328, 287, 368, 401, 369, 402, 370, 403, 371, 404, 372,
    288, 329, 289, 330, 290, 331, 291, 332, 292,  50, 115,  51, 116,  52, 117,
     53, 118,  54, 175, 227, 176, 228, 177, 229, 178, 230, 179,  55, 119,  56,
    120,  57, 121,  58, 122,  59, 180, 231, 181, 232, 182, 233, 183, 234, 184,
     60, 123,  61, 124,  62, 125,  63, 126,  64, 185, 235, 186, 236, 187, 237,
    188, 238, 189,  65, 127,  66, 128,  67, 129,  68, 130,  69, 190, 239, 191,
    240, 192, 241, 193, 242, 194,  70, 131,  71, 132,  72, 133,  73, 134,  74,
)

# Verified A7R3 v3.10 stock matrices (Q10, row-major)
M_STD = np.array(
    [[1141, -205, 88], [-52, 1229, -154], [70, -225, 1179]], dtype=np.float64
) / 1024.0
M_ITU709 = np.array(
    [[1282, -203, -55], [-9, 1033, 0], [132, -167, 1059]], dtype=np.float64
) / 1024.0
M_CINE = np.array(
    [[1259, -205, -30], [0, 1024, 0], [46, -47, 1025]], dtype=np.float64
) / 1024.0

# Exact A7R3_STOCK_GAMMA[96] (Creative Style Standard)
A7R3_STOCK_GAMMA = np.array([
    15, 30, 47, 63, 80, 97, 113, 129, 145, 160, 174, 188,
    201, 214, 226, 239, 250, 262, 273, 285, 296, 307, 318, 329,
    340, 351, 361, 372, 383, 393, 403, 413, 431, 448, 464, 479,
    493, 506, 518, 531, 542, 554, 565, 577, 588, 599, 609, 620,
    640, 658, 675, 691, 706, 720, 734, 746, 758, 769, 779, 788,
    797, 806, 814, 821, 850, 877, 898, 914, 929, 942, 953, 961,
    972, 982, 989, 996, 1003, 1009, 1016, 1023, 1023, 1023, 1023, 1023,
    1023, 1023, 1023, 1023, 1023, 1023, 1023, 1023, 1023, 1023, 1023, 1023,
], dtype=np.float64)

# Measured A7R3 v3.10 PP native 10-bit Gamma curves (indices 0,15,31,47,63,71,79,87,95)
PP_KNOT_IDX = np.array([0, 15, 31, 47, 63, 71, 79, 87, 95], dtype=np.float64)
PP_KNOT_VALUES = {
    "slog2": np.array([38, 269, 366, 471, 692, 805, 871, 918, 918], dtype=np.float64),
    "slog3": np.array([84, 336, 412, 489, 646, 724, 770, 803, 803], dtype=np.float64),
    "hlg":   np.array([15,  77, 176, 267, 571, 716, 796, 850, 850], dtype=np.float64),
}

# Measured linear scene-reflection anchors for the 9-segment axis (indices 0..95)
LOG_LINEAR_R = np.interp(
    np.arange(96, dtype=np.float64),
    PP_KNOT_IDX,
    np.array([0.0, 0.09, 0.18, 0.36, 1.44, 2.88, 4.32, 5.76, 8.64], dtype=np.float64),
)

# BT.601 YCbCr <-> RGB conversion matrices
_BT601_RGB_TO_YCC = np.array([
    [0.299, 0.587, 0.114],
    [-0.1687358916478555, -0.3312641083521444, 0.5],
    [0.5, -0.4186875891583452, -0.0813124108416548],
], dtype=np.float64)

_BT601_YCC_TO_RGB = np.array([
    [1.0, 0.0, 1.402],
    [1.0, -0.3441362862010222, -0.7141362862010222],
    [1.0, 1.772, 0.0],
], dtype=np.float64)

# Empirically measured A7R3 v3.10 silicon 3D grid response: dY=1.0, dCb/dCr ~ 1/3 BT.601 unit
_A7R3_SILICON_R_GRID = _BT601_YCC_TO_RGB @ np.diag([1.0, 0.3344, 0.3351])


def load_hw_cal() -> dict:
    """Load optional empirically calibrated A7R3 hardware forward parameters."""
    cfg = {
        "space": "limited601",
        "grid_scale": 256.0,
        "uv_swap": False,
        "R_grid": _A7R3_SILICON_R_GRID.copy(),
        "cc1_gain_swap": False,
        "cc1_mix_swap": False,
        "cc1_mix_signs": [1.0, 1.0],
        "cc1_gain_scale": 1.0,
        "cc1_mix_scale": 1.0,
        "pnat_curves": {},
        "pp_stock_coef": {
            "slog2": [-60.0, -24.0, -60.0, -24.0, 64.0, 64.0, 64.0, 64.0],
            "slog3": [-60.0, -24.0, -60.0, -24.0, 64.0, 64.0, 64.0, 64.0],
            "hlg":   [-98.0, -10.0, -14.0, -13.0, 73.0, 62.0, 90.0, 74.0],
        },
        "calibrated": False,
    }
    if HW_CAL_PATH.is_file():
        try:
            raw = json.loads(HW_CAL_PATH.read_text(encoding="utf-8"))
            if raw.get("space") in ("limited601", "full601"):
                cfg["space"] = raw["space"]
            if "grid_scale" in raw:
                cfg["grid_scale"] = float(raw["grid_scale"])
            if "uv_swap" in raw:
                cfg["uv_swap"] = bool(raw["uv_swap"])
            if "R_grid" in raw:
                r = np.asarray(raw["R_grid"], dtype=np.float64)
                if r.shape == (3, 3) and np.all(np.isfinite(r)):
                    cfg["R_grid"] = r
            if "cc1_gain_swap" in raw:
                cfg["cc1_gain_swap"] = bool(raw["cc1_gain_swap"])
            if "cc1_mix_swap" in raw:
                cfg["cc1_mix_swap"] = bool(raw["cc1_mix_swap"])
            if isinstance(raw.get("cc1_mix_signs"), (list, tuple)) and len(raw["cc1_mix_signs"]) == 2:
                cfg["cc1_mix_signs"] = [float(raw["cc1_mix_signs"][0]), float(raw["cc1_mix_signs"][1])]
            if "cc1_gain_scale" in raw:
                cfg["cc1_gain_scale"] = float(raw["cc1_gain_scale"])
            if "cc1_mix_scale" in raw:
                cfg["cc1_mix_scale"] = float(raw["cc1_mix_scale"])
            if isinstance(raw.get("pnat_curves"), dict):
                for k, v in raw["pnat_curves"].items():
                    arr = np.asarray(v, dtype=np.float64)
                    if arr.shape == (96,) and np.all(np.isfinite(arr)):
                        cfg["pnat_curves"][k] = arr
            if isinstance(raw.get("pp_stock_coef"), dict):
                for k, v in raw["pp_stock_coef"].items():
                    arr = np.asarray(v, dtype=np.float64)
                    if arr.shape == (8,) and np.all(np.isfinite(arr)):
                        cfg["pp_stock_coef"][k] = [float(x) for x in arr]
            cfg["calibrated"] = True
        except Exception as exc:
            print(f"[!] 忽略无效的硬件标定文件 {HW_CAL_PATH.name}: {exc}", file=sys.stderr)
    return cfg


HW_CAL = load_hw_cal()


def _slog3_oetf(r: np.ndarray) -> np.ndarray:
    r = np.asarray(r, dtype=np.float64)
    return np.where(
        r >= 0.01125,
        420.0 + np.log10(np.maximum((r + 0.01) / 0.19, 1e-12)) * 261.5,
        r * (171.2102946929 - 95.0) / 0.01125 + 95.0,
    )


def _slog2_oetf(r: np.ndarray) -> np.ndarray:
    r = np.asarray(r, dtype=np.float64)
    return 0.432699 * np.log10(np.maximum(155.0 * (r * 1.61 / 0.9) / 219.0 + 0.037584, 1e-12)) + 0.646596


def _hlg_oetf(r: np.ndarray) -> np.ndarray:
    # Fit continuous BT.2100 HLG OETF across A7R3 hardware reflection knots
    e = np.maximum(r * 0.055, 0.0)
    return np.where(
        e <= 1.0 / 12.0,
        np.sqrt(3.0 * e),
        0.17883277 * np.log(np.maximum(12.0 * e - 0.28466892, 1e-12)) + 0.55991073,
    )


def pnat_curve_96(source: str) -> np.ndarray:
    """Return 96-point native camera hardware Gamma ordinates [0..1023] for `source`."""
    if source in HW_CAL["pnat_curves"]:
        return HW_CAL["pnat_curves"][source].copy()
    if source == "std":
        return A7R3_STOCK_GAMMA.copy()
    # Evaluate true Sony OETF inside each knot interval and anchor monotonically to measured pnat knots
    r_knots = np.array([0.0, 0.09, 0.18, 0.36, 1.44, 2.88, 4.32, 5.76], dtype=np.float64)
    r96 = np.interp(np.arange(96, dtype=np.float64), PP_KNOT_IDX, np.append(r_knots, 5.76))
    meas = PP_KNOT_VALUES[source][:-1]
    if source == "slog3":
        oetf_96, oetf_k = _slog3_oetf(r96), _slog3_oetf(r_knots)
    elif source == "slog2":
        oetf_96, oetf_k = _slog2_oetf(r96), _slog2_oetf(r_knots)
    elif source == "hlg":
        oetf_96, oetf_k = _hlg_oetf(r96), _hlg_oetf(r_knots)
    else:
        return np.interp(np.arange(96, dtype=np.float64), PP_KNOT_IDX, PP_KNOT_VALUES[source])
    return np.maximum.accumulate(np.round(np.interp(oetf_96, oetf_k, meas))).astype(np.float64)


def linear_x_axis_96(source: str) -> np.ndarray:
    """Normalized pre-gamma linear X-axis [0..1] matching 96-pt hardware curve."""
    if source == "std":
        y = A7R3_STOCK_GAMMA / 1023.0
        lin = np.where(y <= 0.04045, y / 12.92, ((y + 0.055) / 1.055) ** 2.4)
        # Anchor idx 0 -> 0.0 and keep strictly non-decreasing up to 1.0 at clip idx 79
        lin[0] = 0.0
        lin = np.maximum.accumulate(np.clip(lin, 0.0, 1.0))
        return lin
    return LOG_LINEAR_R / LOG_LINEAR_R[-1]


# --------------------------------------------------------------------- Color Metrics
def _srgb_to_linear(rgb: np.ndarray) -> np.ndarray:
    c = np.clip(rgb, 0.0, 1.0)
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def srgb_to_oklab(rgb: np.ndarray) -> np.ndarray:
    """Convert display-referred sRGB [0,1] (..., 3) to perceptual OKLab."""
    lin = _srgb_to_linear(rgb)
    l = 0.4122214708 * lin[..., 0] + 0.5363325363 * lin[..., 1] + 0.0514459929 * lin[..., 2]
    m = 0.2119034982 * lin[..., 0] + 0.6806995451 * lin[..., 1] + 0.1073969566 * lin[..., 2]
    s = 0.0883024619 * lin[..., 0] + 0.2817188376 * lin[..., 1] + 0.6299787005 * lin[..., 2]
    l_ = np.cbrt(np.maximum(l, 0.0))
    m_ = np.cbrt(np.maximum(m, 0.0))
    s_ = np.cbrt(np.maximum(s, 0.0))
    L = 0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_
    a = 1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_
    b = 0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_
    return np.stack([L, a, b], axis=-1)


def srgb_to_lab(rgb: np.ndarray) -> np.ndarray:
    """Convert display sRGB [0,1] to D65 CIELAB."""
    lin = _srgb_to_linear(rgb)
    x = 0.4124564 * lin[..., 0] + 0.3575761 * lin[..., 1] + 0.1804375 * lin[..., 2]
    y = 0.2126729 * lin[..., 0] + 0.7151522 * lin[..., 1] + 0.0721750 * lin[..., 2]
    z = 0.0193339 * lin[..., 0] + 0.1191920 * lin[..., 1] + 0.9503041 * lin[..., 2]
    xn, yn, zn = 0.95047, 1.00000, 1.08883
    t0 = (6.0 / 29.0) ** 3
    f = lambda v: np.where(v > t0, np.cbrt(np.maximum(v, 0.0)), v / (3.0 * (6.0 / 29.0) ** 2) + 4.0 / 29.0)
    fx, fy, fz = f(x / xn), f(y / yn), f(z / zn)
    L = 116.0 * fy - 16.0
    a = 500.0 * (fx - fy)
    b = 200.0 * (fy - fz)
    return np.stack([L, a, b], axis=-1)


def ciede2000(rgb1: np.ndarray, rgb2: np.ndarray) -> np.ndarray:
    """Exact CIEDE2000 color difference between sRGB [0,1] arrays."""
    lab1 = srgb_to_lab(rgb1)
    lab2 = srgb_to_lab(rgb2)
    L1, a1, b1 = lab1[..., 0], lab1[..., 1], lab1[..., 2]
    L2, a2, b2 = lab2[..., 0], lab2[..., 1], lab2[..., 2]

    C1 = np.hypot(a1, b1)
    C2 = np.hypot(a2, b2)
    Cb = 0.5 * (C1 + C2)
    Cb7 = Cb ** 7
    G = 0.5 * (1.0 - np.sqrt(Cb7 / (Cb7 + 25.0 ** 7)))

    ap1 = (1.0 + G) * a1
    ap2 = (1.0 + G) * a2
    Cp1 = np.hypot(ap1, b1)
    Cp2 = np.hypot(ap2, b2)

    hp1 = np.degrees(np.arctan2(b1, ap1)) % 360.0
    hp2 = np.degrees(np.arctan2(b2, ap2)) % 360.0
    hp1 = np.where((Cp1 == 0.0), 0.0, hp1)
    hp2 = np.where((Cp2 == 0.0), 0.0, hp2)

    dLp = L2 - L1
    dCp = Cp2 - Cp1
    dh = hp2 - hp1
    dhp = np.where((Cp1 * Cp2) == 0.0, 0.0,
          np.where(np.abs(dh) <= 180.0, dh,
          np.where(dh > 180.0, dh - 360.0, dh + 360.0)))
    dHp = 2.0 * np.sqrt(Cp1 * Cp2) * np.sin(np.radians(0.5 * dhp))

    Lbp = 0.5 * (L1 + L2)
    Cbp = 0.5 * (Cp1 + Cp2)
    hsum = hp1 + hp2
    hbp = np.where((Cp1 * Cp2) == 0.0, hsum,
          np.where(np.abs(dh) <= 180.0, 0.5 * hsum,
          np.where(hsum < 360.0, 0.5 * (hsum + 360.0), 0.5 * (hsum - 360.0))))

    T = (1.0
         - 0.17 * np.cos(np.radians(hbp - 30.0))
         + 0.24 * np.cos(np.radians(2.0 * hbp))
         + 0.32 * np.cos(np.radians(3.0 * hbp + 6.0))
         - 0.20 * np.cos(np.radians(4.0 * hbp - 63.0)))

    dtheta = 30.0 * np.exp(-(((hbp - 275.0) / 25.0) ** 2))
    Cbp7 = Cbp ** 7
    Rc = 2.0 * np.sqrt(Cbp7 / (Cbp7 + 25.0 ** 7))
    L50 = (Lbp - 50.0) ** 2
    Sl = 1.0 + (0.015 * L50) / np.sqrt(20.0 + L50)
    Sc = 1.0 + 0.045 * Cbp
    Sh = 1.0 + 0.015 * Cbp * T
    Rt = -np.sin(np.radians(2.0 * dtheta)) * Rc

    tL = dLp / Sl
    tC = dCp / Sc
    tH = dHp / Sh
    return np.sqrt(np.maximum(tL * tL + tC * tC + tH * tH + Rt * tC * tH, 0.0))


# --------------------------------------------------------------------- .cube I/O
def parse_cube(path: Path) -> np.ndarray:
    size = None
    has_1d = False
    vals: list[list[float]] = []
    for raw in path.read_text(encoding="utf-8-sig", errors="ignore").splitlines():
        if "#" in raw:
            raw = raw.split("#", 1)[0]
        line = raw.strip()
        if not line:
            continue
        if line.startswith("LUT_3D_SIZE"):
            size = int(line.split()[1])
            continue
        if line.startswith("LUT_1D_SIZE"):
            has_1d = True
            continue
        if line[0].isalpha():
            continue
        parts = line.split()
        if len(parts) >= 3:
            vals.append([float(parts[0]), float(parts[1]), float(parts[2])])
    if size is None:
        if has_1d:
            raise ValueError(f"Unsupported 1D .cube LUT (requires 3D LUT_3D_SIZE): {path}")
        raise ValueError(f"Missing LUT_3D_SIZE in .cube file: {path}")
    if size < 2 or len(vals) != size ** 3:
        raise ValueError(f"Invalid .cube file {path}: size={size}, entries={len(vals)}")
    arr = np.asarray(vals, dtype=np.float64).reshape((size, size, size, 3))
    return np.transpose(arr, (2, 1, 0, 3))


def eval_cube_trilinear(cube: np.ndarray, rgb: np.ndarray) -> np.ndarray:
    n = cube.shape[0]
    p = np.clip(rgb, 0.0, 1.0) * (n - 1)
    i0 = np.floor(p).astype(np.int32)
    i0 = np.minimum(i0, n - 2)
    f = p - i0
    r0, g0, b0 = i0[..., 0], i0[..., 1], i0[..., 2]
    fr, fg, fb = f[..., 0:1], f[..., 1:2], f[..., 2:3]

    c000 = cube[r0, g0, b0]
    c100 = cube[r0 + 1, g0, b0]
    c010 = cube[r0, g0 + 1, b0]
    c110 = cube[r0 + 1, g0 + 1, b0]
    c001 = cube[r0, g0, b0 + 1]
    c101 = cube[r0 + 1, g0, b0 + 1]
    c011 = cube[r0, g0 + 1, b0 + 1]
    c111 = cube[r0 + 1, g0 + 1, b0 + 1]

    c00 = c000 * (1.0 - fr) + c100 * fr
    c10 = c010 * (1.0 - fr) + c110 * fr
    c01 = c001 * (1.0 - fr) + c101 * fr
    c11 = c011 * (1.0 - fr) + c111 * fr
    c0 = c00 * (1.0 - fg) + c10 * fg
    c1 = c01 * (1.0 - fg) + c11 * fg
    return np.clip(c0 * (1.0 - fb) + c1 * fb, 0.0, 1.0)


def build_tone_curve_96(r_in: np.ndarray, style: str) -> np.ndarray:
    """Analytic Log/HLG -> Rec.709 96-point tone curve with smooth highlight roll-off."""
    if style == "rec709":
        knee = 0.72
        max_r = 4.6
        y = np.zeros_like(r_in)
        for i, r in enumerate(r_in):
            if r <= 0.018:
                v = 4.5 * r
            elif r <= knee:
                v = 1.099 * (r ** 0.45) - 0.099
            else:
                v_k = 1.099 * (knee ** 0.45) - 0.099
                t = min(1.0, (r - knee) / (max_r - knee))
                v = v_k + (1.0 - v_k) * (1.0 - (1.0 - t) ** 2.2)
            y[i] = v
    elif style == "cine709":
        y = np.zeros_like(r_in)
        for i, r in enumerate(r_in):
            t = r / (r + 0.255)
            y[i] = 0.02 + 0.98 * (t ** 0.92)
    elif style == "warm_film":
        y = np.zeros_like(r_in)
        for i, r in enumerate(r_in):
            t = r / (r + 0.245)
            y[i] = 0.032 + 0.955 * (t ** 1.03)
    else:
        raise ValueError(f"Unknown tone style: {style}")
    y10 = np.round(np.clip(y, 0.0, 1.0) * 1023.0)
    return np.maximum.accumulate(y10).astype(np.int32)


# --------------------------------------------------------------------- 4-Stage BIONZ X Forward Model
def apply_coef8(rgb: np.ndarray, coef: np.ndarray) -> np.ndarray:
    """Stage 3 (CC1): 8-param YCbCr chroma cross-mix & quadrant gain (A7R3 silicon (+Cr,-Cb,-Cr,+Cb) order)."""
    if np.all(coef[:4] == 0) and np.all(coef[4:] == 128):
        return rgb
    ycc = rgb @ _BT601_RGB_TO_YCC.T
    y, cb, cr = ycc[..., 0], ycc[..., 1], ycc[..., 2]

    m_sc = HW_CAL["cc1_mix_scale"] / 256.0
    s0, s1 = HW_CAL["cc1_mix_signs"]
    if HW_CAL["cc1_mix_swap"]:
        cb_m = cb + cr * np.where(cr < 0.0, coef[1], coef[3]) * (s1 * m_sc)
        cr_m = cr + cb * np.where(cb >= 0.0, coef[0], coef[2]) * (s0 * m_sc)
    else:
        # Verified A7R3 silicon order: coef[0]/coef[2] mix +Cr/-Cr -> Cb; coef[1]/coef[3] mix -Cb/+Cb -> Cr
        cb_m = cb + cr * np.where(cr >= 0.0, coef[0], coef[2]) * (s0 * m_sc)
        cr_m = cr + cb * np.where(cb < 0.0, coef[1], coef[3]) * (s1 * m_sc)

    g_sc = HW_CAL["cc1_gain_scale"]
    if HW_CAL["cc1_gain_swap"]:
        g_cb = 1.0 + (np.where(cb_m >= 0.0, coef[4], coef[6]) / 128.0 - 1.0) * g_sc
        g_cr = 1.0 + (np.where(cr_m < 0.0, coef[5], coef[7]) / 128.0 - 1.0) * g_sc
    else:
        # Verified A7R3 silicon order: coef[4]/coef[6] scale +Cr/-Cr; coef[5]/coef[7] scale -Cb/+Cb
        g_cr = 1.0 + (np.where(cr_m >= 0.0, coef[4], coef[6]) / 128.0 - 1.0) * g_sc
        g_cb = 1.0 + (np.where(cb_m < 0.0, coef[5], coef[7]) / 128.0 - 1.0) * g_sc
    cb_o = cb_m * g_cb
    cr_o = cr_m * g_cr

    out_ycc = np.stack([y, cb_o, cr_o], axis=-1)
    return np.clip(out_ycc @ _BT601_YCC_TO_RGB.T, 0.0, 1.0)


def ycbcr_grid_coords(rgb: np.ndarray, space: str | None = None, uv_swap: bool | None = None) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Map display RGB [0,1] into 5(L) x 9(U) x 9(V) 3D grid coordinates in [0,4] x [0,8] x [0,8]."""
    sp = HW_CAL["space"] if space is None else space
    swap = HW_CAL["uv_swap"] if uv_swap is None else uv_swap
    ycc = rgb @ _BT601_RGB_TO_YCC.T
    y, cb, cr = ycc[..., 0], ycc[..., 1], ycc[..., 2]
    if sp == "limited601":
        y = (y - 16.0 / 255.0) * (255.0 / 219.0)
        cb = cb * (255.0 / 224.0)
        cr = cr * (255.0 / 224.0)
    u, v = (cr, cb) if swap else (cb, cr)
    return np.clip(y * 4.0, 0.0, 4.0), np.clip(u * 8.0 + 4.0, 0.0, 8.0), np.clip(v * 8.0 + 4.0, 0.0, 8.0)


def grid_stencil(rgb: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """Compute (N, 8) logical node indices [0..404] and (N, 8) trilinear weights."""
    yi, ui, vi = ycbcr_grid_coords(rgb)
    iy = np.minimum(np.floor(yi).astype(np.int32), 3)
    iu = np.minimum(np.floor(ui).astype(np.int32), 7)
    iv = np.minimum(np.floor(vi).astype(np.int32), 7)
    fy, fu, fv = yi - iy, ui - iu, vi - iv
    ids = []
    ws = []
    for dy in (0, 1):
        wy = fy if dy else (1.0 - fy)
        for du in (0, 1):
            wu = fu if du else (1.0 - fu)
            for dv in (0, 1):
                wv = fv if dv else (1.0 - fv)
                ids.append((iy + dy) * 81 + (iu + du) * 9 + (iv + dv))
                ws.append(wy * wu * wv)
    return np.stack(ids, axis=1), np.stack(ws, axis=1)


def apply_grid_from_stencil(xc: np.ndarray, ids: np.ndarray, ws: np.ndarray, grid_s7: np.ndarray) -> np.ndarray:
    flat_g = grid_s7.reshape(405, 3)
    delta_ycc = np.sum(flat_g[ids] * ws[:, :, None], axis=1) / HW_CAL["grid_scale"]
    return np.clip(xc + delta_ycc @ HW_CAL["R_grid"].T, 0.0, 1.0)


def forward_hw(
    x_lin: np.ndarray,
    x_axis: np.ndarray,
    mat: np.ndarray,
    gamma96: np.ndarray,
    coef: np.ndarray,
    grid_s7: np.ndarray,
) -> np.ndarray:
    xm = np.clip(x_lin @ mat.T, 0.0, 1.0)
    g_norm = gamma96 / 1023.0
    xg = np.stack([np.interp(xm[..., c], x_axis, g_norm) for c in range(3)], axis=-1)
    xc = apply_coef8(xg, coef)
    if not np.any(grid_s7):
        return xc
    ids, ws = grid_stencil(xc)
    return apply_grid_from_stencil(xc, ids, ws, grid_s7)


# --------------------------------------------------------------------- Solver Helpers
def _isotonic_pava(y: np.ndarray, w: np.ndarray) -> np.ndarray:
    b2: list[list[float]] = []
    for val, wt in zip(y, w):
        wt = max(float(wt), 1e-9)
        b2.append([float(val) * wt, wt, 1])
        while len(b2) > 1 and (b2[-2][0] / b2[-2][1]) > (b2[-1][0] / b2[-1][1]):
            r = b2.pop()
            l = b2.pop()
            b2.append([l[0] + r[0], l[1] + r[1], l[2] + r[2]])
    out = np.empty_like(y)
    pos = 0
    for s, wt, cnt in b2:
        out[pos : pos + int(cnt)] = s / wt
        pos += int(cnt)
    return out


def _grid_laplacian_matrix() -> np.ndarray:
    L = np.zeros((405, 405), dtype=np.float64)
    for y in range(5):
        for u in range(9):
            for v in range(9):
                i = y * 81 + u * 9 + v
                for cond, step in ((y < 4, 81), (u < 8, 9), (v < 8, 1)):
                    if cond:
                        j = i + step
                        L[i, i] += 1.0
                        L[j, j] += 1.0
                        L[i, j] -= 1.0
                        L[j, i] -= 1.0
    return L


_LAPLACIAN_405 = _grid_laplacian_matrix()


def _build_grid_normal_eqs(
    xc: np.ndarray,
    tgt_rgb: np.ndarray,
    weights: np.ndarray,
    inv_r_grid_t: np.ndarray,
) -> tuple[np.ndarray, np.ndarray]:
    """Compute exact (405, 405) weighted Hessian H and (405, 3) rhs via single BLAS DGEMM."""
    ids, ws = grid_stencil(xc)
    n = len(xc)
    W_mat = np.zeros((n, 405), dtype=np.float64)
    rows = np.arange(n)
    for k in range(8):
        np.add.at(W_mat, (rows, ids[:, k]), ws[:, k])
    Ww = W_mat * weights[:, None]
    H = Ww.T @ W_mat
    d_ycc = ((tgt_rgb - xc) @ inv_r_grid_t) * HW_CAL["grid_scale"]
    rhs = Ww.T @ d_ycc
    return H, rhs


def _solve_bounded_grid_from_eqs(
    H: np.ndarray,
    rhs: np.ndarray,
    lam: float,
    cd_epochs: int = 50,
) -> np.ndarray:
    mean_diag = max(float(np.mean(np.diag(H))), 1.0)
    A = H + (lam * mean_diag * 0.04) * _LAPLACIAN_405 + np.eye(405) * (1e-3 * mean_diag)
    x_unc = np.linalg.solve(A, rhs)
    if float(np.min(x_unc)) >= -64.0 and float(np.max(x_unc)) <= 63.0:
        return x_unc.reshape(5, 9, 9, 3)

    x = np.clip(x_unc, -64.0, 63.0)
    residual = rhs - A @ x
    diag_A = np.diag(A)
    for _ in range(cd_epochs):
        max_upd = 0.0
        for i in range(405):
            nx = np.clip(x[i] + residual[i] / diag_A[i], -64.0, 63.0)
            dx = nx - x[i]
            dabs = float(np.max(np.abs(dx)))
            if dabs > 1e-6:
                if dabs > max_upd:
                    max_upd = dabs
                x[i] = nx
                residual -= A[:, i : i + 1] * dx[None, :]
        if max_upd < 1e-3:
            break
    return x.reshape(5, 9, 9, 3)


def _refine_grid_oklab(
    xc: np.ndarray,
    tgt_lab: np.ndarray,
    weights: np.ndarray,
    grid_q7: np.ndarray,
    sweeps: int = 2,
) -> np.ndarray:
    """Greedy +-1 integer coordinate refinement directly minimizing weighted OKLab squared error."""
    ids, ws = grid_stencil(xc)
    q = grid_q7.reshape(405, 3).astype(np.int32).copy()
    pred = apply_grid_from_stencil(xc, ids, ws, q.astype(np.float64))

    # Build node -> (sample indices, weights) inverted table
    parts_i: list[list[np.ndarray]] = [[] for _ in range(405)]
    parts_w: list[list[np.ndarray]] = [[] for _ in range(405)]
    for k in range(8):
        nk = ids[:, k]
        wk = ws[:, k]
        order = np.argsort(nk, kind="stable")
        n_s = nk[order]
        w_s = wk[order]
        split = np.flatnonzero(np.diff(n_s)) + 1
        starts = np.r_[0, split]
        stops = np.r_[split, len(n_s)]
        for s, e in zip(starts, stops):
            node = int(n_s[s])
            parts_i[node].append(order[s:e])
            parts_w[node].append(w_s[s:e])

    node_tbl: list[tuple[int, np.ndarray, np.ndarray, np.ndarray]] = []
    scale = HW_CAL["grid_scale"]
    R_grid = HW_CAL["R_grid"]
    for node in range(405):
        if not parts_i[node]:
            continue
        idx = np.concatenate(parts_i[node])
        ww = np.concatenate(parts_w[node]) / scale
        # Combine duplicate sample indices for the same node if any
        uniq, inv = np.unique(idx, return_inverse=True)
        w_sum = np.bincount(inv, weights=ww)
        node_tbl.append((node, uniq, w_sum, weights[uniq]))

    for _ in range(sweeps):
        changed = 0
        for node, uniq, w_sum, sw in node_tbl:
            base_rgb = pred[uniq]
            t_lab = tgt_lab[uniq]
            cur_err = float(np.sum(sw * np.sum((srgb_to_oklab(base_rgb) - t_lab) ** 2, axis=-1)))
            for comp in range(3):
                col = R_grid[:, comp]
                for delta in (1, -1):
                    nv = int(q[node, comp]) + delta
                    if nv < -64 or nv > 63:
                        continue
                    cand_rgb = np.clip(base_rgb + (w_sum * delta)[:, None] * col[None, :], 0.0, 1.0)
                    err = float(np.sum(sw * np.sum((srgb_to_oklab(cand_rgb) - t_lab) ** 2, axis=-1)))
                    if err < cur_err - 1e-12:
                        q[node, comp] = nv
                        base_rgb = cand_rgb
                        cur_err = err
                        changed += 1
            pred[uniq] = base_rgb
        if not changed:
            break
    return q.reshape(5, 9, 9, 3)


def _optimize_matrix_coef_lm(
    x_lin_sub: np.ndarray,
    x_axis: np.ndarray,
    tgt_lab_sub: np.ndarray,
    sqrt_w_sub: np.ndarray,
    mat_init: np.ndarray,
    coef_init: np.ndarray,
    gamma96: np.ndarray,
    grid_s7: np.ndarray,
    base_mat_ref: np.ndarray,
    lock_gray: bool,
    max_lm_steps: int = 12,
) -> tuple[np.ndarray, np.ndarray]:
    """Damped Levenberg-Marquardt on Stage 1 Matrix (6 or 9 DOF) + Stage 3 coef[8] (8 DOF) in OKLab."""
    off_idx = [(0, 1), (0, 2), (1, 0), (1, 2), (2, 0), (2, 1)]
    ids_base = None  # grid coordinates depend on xc so forward_hw updates cleanly
    _ = ids_base

    def pack(m: np.ndarray, c: np.ndarray) -> np.ndarray:
        if lock_gray:
            m_p = np.array([m[r, k] for r, k in off_idx], dtype=np.float64)
        else:
            m_p = m.ravel().copy()
        return np.concatenate([m_p, c.astype(np.float64)])

    def unpack(theta: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
        if lock_gray:
            m = np.empty((3, 3), dtype=np.float64)
            row_sums = base_mat_ref.sum(axis=1)
            for k, (r, c) in enumerate(off_idx):
                m[r, c] = np.clip(theta[k], -2.5, 2.5)
            for r in range(3):
                off_sum = sum(m[r, c] for c in range(3) if c != r)
                m[r, r] = np.clip(row_sums[r] - off_sum, -3.5, 3.5)
            c_raw = theta[6:]
        else:
            m = np.clip(theta[:9].reshape(3, 3), -3.5, 3.5)
            c_raw = theta[9:]
        c = np.empty(8, dtype=np.float64)
        c[:4] = np.clip(c_raw[:4], -256.0, 255.0)
        c[4:] = np.clip(c_raw[4:], 16.0, 255.0)
        return m, c

    neutral_coef = np.array([0.0, 0.0, 0.0, 0.0, 128.0, 128.0, 128.0, 128.0])
    # Tiny prior keeps extreme extrapolated params well-conditioned without biasing wide-gamut transforms
    prior_m_w = 0.005
    prior_c0_w = 0.0005
    prior_c1_w = 0.001

    def residual(theta: np.ndarray) -> np.ndarray:
        m, c = unpack(theta)
        pred = forward_hw(x_lin_sub, x_axis, m, gamma96, c, grid_s7)
        diff_lab = (srgb_to_oklab(pred) - tgt_lab_sub) * sqrt_w_sub[:, None]
        reg_m = prior_m_w * (m - base_mat_ref).ravel()
        reg_c = np.concatenate([
            prior_c0_w * (c[:4] - neutral_coef[:4]),
            prior_c1_w * (c[4:] - neutral_coef[4:]),
        ])
        return np.concatenate([diff_lab.ravel(), reg_m, reg_c])

    theta = pack(mat_init, coef_init)
    r = residual(theta)
    cost = float(np.dot(r, r))
    mu = 1e-2
    n_p = len(theta)
    eps = np.empty(n_p, dtype=np.float64)
    if lock_gray:
        eps[:6] = 1e-3
        eps[6:] = 0.5
    else:
        eps[:9] = 1e-3
        eps[9:] = 0.5

    for _ in range(max_lm_steps):
        J = np.empty((len(r), n_p), dtype=np.float64)
        for j in range(n_p):
            tp = theta.copy()
            tp[j] += eps[j]
            J[:, j] = (residual(tp) - r) / eps[j]
        JtJ = J.T @ J
        diag = np.maximum(np.diag(JtJ), 1e-4)
        g = J.T @ r
        accepted = False
        for _try in range(4):
            A = JtJ + mu * np.diag(diag)
            try:
                step = -np.linalg.solve(A, g)
            except np.linalg.LinAlgError:
                mu *= 10.0
                continue
            cand_m, cand_c = unpack(theta + step)
            cand_theta = pack(cand_m, cand_c)
            r_cand = residual(cand_theta)
            cost_cand = float(np.dot(r_cand, r_cand))
            if cost_cand < cost:
                rel_imp = (cost - cost_cand) / max(cost, 1e-9)
                theta, r, cost = cand_theta, r_cand, cost_cand
                mu = max(mu * 0.35, 1e-5)
                accepted = True
                if rel_imp < 1e-4:
                    return unpack(theta)
                break
            mu *= 5.0
        if not accepted:
            break
    return unpack(theta)


# --------------------------------------------------------------------- Joint 4-Stage OKLab Fit
def fit_cube_oklab_joint(
    source: str,
    target_rgb_fn,
    base_mat: np.ndarray,
    rel_mat: bool,
    gamma_override: np.ndarray | None = None,
    linear_domain: bool = False,
    iters: int = 3,
    apply_src_scoef: bool = True,
) -> tuple[np.ndarray, np.ndarray, np.ndarray, np.ndarray, dict[str, float]]:
    """4-stage alternating perceptual OKLab optimizer (Matrix + Gamma96 + coef[8] + 5x9x9 Grid)."""
    pnat = pnat_curve_96(source)
    pnat_norm = pnat / 1023.0
    x_axis_norm = linear_x_axis_96(source)
    raw_scoef = HW_CAL["pp_stock_coef"].get(source) if (apply_src_scoef and linear_domain) else None
    src_scoef = np.asarray(raw_scoef, dtype=np.float64) if raw_scoef is not None else None

    def _to_target(pts_lin: np.ndarray) -> np.ndarray:
        if rel_mat and source == "std":
            # pts_lin are linear pre-gamma RGB corresponding to x_axis_norm -> u_std = pnat(pts_lin)
            x_enc = np.stack([np.interp(pts_lin[..., c], x_axis_norm, pnat_norm) for c in range(3)], axis=-1)
            return target_rgb_fn(x_enc)
        if linear_domain:
            x_enc = np.stack([np.interp(pts_lin[..., c], x_axis_norm, pnat_norm) for c in range(3)], axis=-1)
            if src_scoef is not None:
                x_enc = apply_coef8(x_enc, src_scoef)
            return target_rgb_fn(x_enc)
        return target_rgb_fn(pts_lin)

    # Sample generator in pre-gamma domain [0, 1]^3
    if source != "std" and linear_domain:
        # Concentrate log/HLG scene samples logarithmically inside active sensor latitude
        g1d = np.geomspace(0.004, 0.85, 13)
        g1d[0] = 0.0
    elif rel_mat and source == "std":
        # Sample display u_std evenly [0..1] then map to pre-gamma linear RGB so dark & bright tones both match
        u1d = np.linspace(0.015, 0.985, 13)
        g1d = np.interp(u1d, pnat_norm, x_axis_norm)
    else:
        g1d = np.linspace(0.02, 0.98, 13)

    rr, gg, bb = np.meshgrid(g1d, g1d, g1d, indexing="ij")
    pts_lat = np.stack([rr.ravel(), gg.ravel(), bb.ravel()], axis=-1)

    if source != "std" and linear_domain:
        gray_v = np.geomspace(0.005, 0.82, 48)
        gray_v[0] = 0.0
    elif rel_mat and source == "std":
        gray_v = np.interp(np.linspace(0.01, 0.99, 48), pnat_norm, x_axis_norm)
    else:
        gray_v = np.linspace(0.03, 0.98, 48)
    gray_axis = np.repeat(gray_v[:, None], 3, axis=1)

    skin_disp = np.array([
        [0.42, 0.30, 0.23], [0.52, 0.38, 0.30], [0.62, 0.46, 0.37], [0.72, 0.56, 0.46],
        [0.80, 0.65, 0.55], [0.34, 0.24, 0.18], [0.58, 0.41, 0.31], [0.68, 0.52, 0.43],
    ], dtype=np.float64)
    if source == "std" and rel_mat:
        skin_pts = np.interp(skin_disp, pnat_norm, x_axis_norm)
    elif linear_domain:
        skin_pts = np.clip(skin_disp ** 2.2 * 0.45, 0.0, 0.95)
    else:
        skin_pts = skin_disp
    skin_pts = np.repeat(skin_pts, 4, axis=0)

    train_pts = np.vstack([pts_lat, gray_axis, skin_pts])
    tgt_rgb = _to_target(train_pts)
    tgt_lab = srgb_to_oklab(tgt_rgb)

    weights = np.ones(len(train_pts), dtype=np.float64)
    n_lat = len(pts_lat)
    n_gr = len(gray_axis)
    weights[n_lat : n_lat + n_gr] = 4.0
    weights[n_lat + n_gr :] = 3.0
    # Shadow perceptual boost (OKLab L in [0.15, 0.45])
    dark_mask = (tgt_lab[:, 0] >= 0.15) & (tgt_lab[:, 0] <= 0.45)
    weights = np.where(dark_mask, weights * 1.6, weights)
    sqrt_w = np.sqrt(weights)

    # Validation split (512 samples) for grid regularization lambda selection
    rng_val = np.random.default_rng(2027)
    if rel_mat and source == "std":
        val_lat = np.interp(rng_val.uniform(0.02, 0.98, (512, 3)), pnat_norm, x_axis_norm)
    elif linear_domain and source != "std":
        val_lat = np.clip(rng_val.uniform(0.0, 1.0, (512, 3)) ** 2.2 * 0.85, 0.0, 0.85)
    else:
        val_lat = rng_val.uniform(0.02, 0.98, (512, 3))
    val_tgt = _to_target(val_lat)
    val_lab = srgb_to_oklab(val_tgt)

    # Independent Holdout Test split (2048 random + 32 gray + 16 skin)
    rng_test = np.random.default_rng(2026)
    if rel_mat and source == "std":
        t_lat = np.interp(rng_test.uniform(0.02, 0.98, (2048, 3)), pnat_norm, x_axis_norm)
        t_gray = np.repeat(np.interp(np.linspace(0.02, 0.98, 32), pnat_norm, x_axis_norm)[:, None], 3, axis=1)
        t_skin = np.repeat(np.interp(skin_disp, pnat_norm, x_axis_norm), 2, axis=0)
    elif linear_domain and source != "std":
        t_lat = np.clip(rng_test.uniform(0.0, 1.0, (2048, 3)) ** 2.2 * 0.85, 0.0, 0.85)
        t_gray = np.repeat(np.geomspace(0.01, 0.80, 32)[:, None], 3, axis=1)
        t_skin = np.repeat(np.clip(skin_disp ** 2.2 * 0.45, 0.0, 0.95), 2, axis=0)
    else:
        t_lat = rng_test.uniform(0.02, 0.98, (2048, 3))
        t_gray = np.repeat(np.linspace(0.02, 0.98, 32)[:, None], 3, axis=1)
        t_skin = np.repeat(skin_disp, 2, axis=0)
    test_pts = np.vstack([t_lat, t_gray, t_skin])
    test_tgt = _to_target(test_pts)
    test_is_gray = np.zeros(len(test_pts), dtype=bool)
    test_is_gray[len(t_lat) : len(t_lat) + len(t_gray)] = True
    test_is_skin = np.zeros(len(test_pts), dtype=bool)
    test_is_skin[len(t_lat) + len(t_gray) :] = True

    # Initialize Gamma96
    if gamma_override is not None:
        gamma96 = gamma_override.astype(np.float64).copy()
    else:
        if rel_mat and source == "std":
            # Evaluate .cube directly on A7R3_STOCK_GAMMA neutral gray -> exact initial 1D tone!
            g_in = np.repeat(pnat_norm[:, None], 3, axis=1)
            g_out = target_rgb_fn(g_in)
        else:
            g_in = np.repeat(pnat_norm[:, None], 3, axis=1)
            g_out = target_rgb_fn(g_in)
        luma = 0.299 * g_out[:, 0] + 0.587 * g_out[:, 1] + 0.114 * g_out[:, 2]
        gamma96 = np.maximum.accumulate(np.clip(luma * 1023.0, 0.0, 1023.0))

    # Determine if neutral grays should preserve row-sum=1.0
    g_check = target_rgb_fn(np.repeat(np.linspace(0.1, 0.9, 17)[:, None], 3, axis=1))
    max_gray_chroma = float(np.max(np.hypot(srgb_to_oklab(g_check)[:, 1], srgb_to_oklab(g_check)[:, 2])))
    lock_gray = (gamma_override is not None) or (max_gray_chroma < 0.015)

    # LM optimization subset (fast: 480 representative points)
    step_sub = max(1, n_lat // 400)
    sub_idx = np.concatenate([
        np.arange(0, n_lat, step_sub),
        np.arange(n_lat, n_lat + n_gr, 2),
        np.arange(n_lat + n_gr, len(train_pts)),
    ])
    x_lin_sub = train_pts[sub_idx]
    tgt_lab_sub = tgt_lab[sub_idx]
    sqrt_w_sub = sqrt_w[sub_idx]

    mat = base_mat.copy()
    coef = np.array([0.0, 0.0, 0.0, 0.0, 128.0, 128.0, 128.0, 128.0], dtype=np.float64)
    grid_s7 = np.zeros((5, 9, 9, 3), dtype=np.float64)

    inv_r_grid_t = np.linalg.inv(HW_CAL["R_grid"]).T
    d2_96 = np.diff(np.eye(96), n=2, axis=0)
    D2tD2 = d2_96.T @ d2_96
    n_outer = max(1, int(iters))

    for outer in range(n_outer):
        # Stage A: Refine 96-pt monotonic Gamma (unless overridden for built-in Log curves)
        if gamma_override is None and outer > 0:
            xm_all = np.clip(train_pts @ mat.T, 0.0, 1.0)
            g_norm = gamma96 / 1023.0
            xg_all = np.stack([np.interp(xm_all[..., c], x_axis_norm, g_norm) for c in range(3)], axis=-1)
            # Current stage3+4 residual in RGB -> neutral luma shift
            xc_cur = apply_coef8(xg_all, coef)
            if np.any(grid_s7):
                ids_c, ws_c = grid_stencil(xc_cur)
                pred_c = apply_grid_from_stencil(xc_cur, ids_c, ws_c, grid_s7)
            else:
                pred_c = xc_cur
            # Map desired correction d_xg back toward targets where grid doesn't saturate
            res_rgb = tgt_rgb - pred_c
            # Update each 1D channel spline via smoothed weighted design matrix
            des = np.zeros((len(train_pts) * 3, 96), dtype=np.float64)
            xm_flat = xm_all.reshape(-1)
            pos = np.interp(xm_flat, x_axis_norm, np.arange(96, dtype=np.float64))
            lo = np.minimum(np.floor(pos).astype(np.int32), 94)
            fr = pos - lo
            rows_idx = np.arange(len(xm_flat))
            des[rows_idx, lo] = 1.0 - fr
            des[rows_idx, lo + 1] = fr
            target_delta = (res_rgb * 0.6).reshape(-1)
            w3 = np.repeat(weights, 3)
            Hg = des.T @ (des * w3[:, None]) + 2.5 * D2tD2 + 1e-4 * np.eye(96)
            rhsg = des.T @ (target_delta * w3)
            dg10 = np.linalg.solve(Hg, rhsg) * 1023.0
            cand_g = np.clip(gamma96 + dg10, 0.0, 1023.0)
            gamma96 = _isotonic_pava(cand_g, np.ones(96))
            gamma96 = np.clip(gamma96, 0.0, 1023.0)

        # Stage B: Joint Levenberg-Marquardt on Matrix (3x3) + coef[8] in OKLab
        mat, coef = _optimize_matrix_coef_lm(
            x_lin_sub=x_lin_sub,
            x_axis=x_axis_norm,
            tgt_lab_sub=tgt_lab_sub,
            sqrt_w_sub=sqrt_w_sub,
            mat_init=mat,
            coef_init=coef,
            gamma96=gamma96,
            grid_s7=grid_s7,
            base_mat_ref=base_mat,
            lock_gray=lock_gray,
            max_lm_steps=12 if outer == 0 else 8,
        )

        # Stage C: Solve 5x9x9 YCbCr 3D Grid via weighted normal eqs + bounded coordinate descent,
        # picking best Laplacian smoothness lambda on independent validation split.
        xm_tr = np.clip(train_pts @ mat.T, 0.0, 1.0)
        xg_tr = np.stack([np.interp(xm_tr[..., c], x_axis_norm, gamma96 / 1023.0) for c in range(3)], axis=-1)
        xc_tr = apply_coef8(xg_tr, coef)

        xm_val = np.clip(val_lat @ mat.T, 0.0, 1.0)
        xg_val = np.stack([np.interp(xm_val[..., c], x_axis_norm, gamma96 / 1023.0) for c in range(3)], axis=-1)
        xc_val = apply_coef8(xg_val, coef)
        val_ids, val_ws = grid_stencil(xc_val)

        # Candidate smoothness levels (build H, rhs once for all candidate lambdas)
        H_grid, rhs_grid = _build_grid_normal_eqs(xc_tr, tgt_rgb, weights, inv_r_grid_t)
        best_val_score = float("inf")
        best_grid = grid_s7
        for lam in (0.04, 0.20, 0.80, 3.00):
            cand_g = _solve_bounded_grid_from_eqs(H_grid, rhs_grid, lam, cd_epochs=40)
            pred_v = apply_grid_from_stencil(xc_val, val_ids, val_ws, cand_g)
            val_err = float(np.mean(np.sum((srgb_to_oklab(pred_v) - val_lab) ** 2, axis=-1)))
            if val_err < best_val_score:
                best_val_score = val_err
                best_grid = cand_g
        # Compare vs exact zero grid as well (avoids noise amplification on pure matrix+gamma looks)
        val_zero_err = float(np.mean(np.sum((srgb_to_oklab(xc_val) - val_lab) ** 2, axis=-1)))
        if val_zero_err <= best_val_score + 1e-6:
            grid_s7 = np.zeros((5, 9, 9, 3), dtype=np.float64)
        else:
            grid_s7 = best_grid

    # Quantize Stage 1..4 parameters to exact A7R3 hardware integer types
    mat_q10 = np.round(mat * 1024.0).astype(np.int32)
    if lock_gray:
        for r in range(3):
            target_sum = int(np.round(base_mat[r].sum() * 1024.0))
            s = int(np.sum(mat_q10[r]))
            if s != target_sum:
                mat_q10[r, r] += (target_sum - s)
    mat_q10 = np.clip(mat_q10, -4096, 4096)

    coef_q = np.empty(8, dtype=np.int32)
    coef_q[:4] = np.clip(np.round(coef[:4]).astype(np.int32), -256, 255)
    coef_q[4:] = np.clip(np.round(coef[4:]).astype(np.int32), 0, 255)

    gamma_q10 = np.maximum.accumulate(np.clip(np.round(gamma96).astype(np.int32), 0, 1023))
    grid_q7 = np.clip(np.round(grid_s7).astype(np.int32), -64, 63)

    # Stage D: Quantized Greedy +-1 OKLab Refinement using quantized M/gamma/coef
    if np.any(grid_q7 != 0):
        xm_q = np.clip(train_pts @ (mat_q10 / 1024.0).T, 0.0, 1.0)
        xg_q = np.stack([np.interp(xm_q[..., c], x_axis_norm, gamma_q10 / 1023.0) for c in range(3)], axis=-1)
        xc_q = apply_coef8(xg_q, coef_q.astype(np.float64))
        grid_q7 = _refine_grid_oklab(xc_q, tgt_lab, weights, grid_q7, sweeps=2)

    # Holdout Evaluation (completely independent of train & val!)
    pred_test = forward_hw(
        test_pts,
        x_axis_norm,
        mat_q10 / 1024.0,
        gamma_q10.astype(np.float64),
        coef_q.astype(np.float64),
        grid_q7.astype(np.float64),
    )
    ok_de = np.linalg.norm(srgb_to_oklab(pred_test) - srgb_to_oklab(test_tgt), axis=-1) * 100.0
    de00 = ciede2000(pred_test, test_tgt)
    sat_nodes = int(np.count_nonzero((grid_q7 == -64) | (grid_q7 == 63)))

    metrics = {
        "mean_de": float(np.mean(ok_de)),
        "p95_de": float(np.percentile(ok_de, 95)),
        "skin_de": float(np.mean(ok_de[test_is_skin])),
        "gray_de": float(np.mean(ok_de[test_is_gray])),
        "de00_mean": float(np.mean(de00)),
        "de00_p95": float(np.percentile(de00, 95)),
        "de00_skin": float(np.mean(de00[test_is_skin])),
        "de00_gray": float(np.mean(de00[test_is_gray])),
        "sat_nodes": sat_nodes,
    }
    return mat_q10.ravel(), coef_q, gamma_q10, grid_q7, metrics


# --------------------------------------------------------------------- Hardware Packing & Bundle I/O
def pack_grid_1620(grid_q7: np.ndarray) -> list[int]:
    """Pack logical 5x9x9 (405x3) s7 corrections into A7R3 physical hardware order via PERM."""
    flat = np.asarray(grid_q7, dtype=np.int32).reshape(405, 3)
    words = [0] * 405
    for logical, physical in enumerate(A7R3_GRID_PERM):
        a, b, c = int(flat[logical, 0]), int(flat[logical, 1]), int(flat[logical, 2])
        if a < -64 or a > 63 or b < -64 or b > 63 or c < -64 or c > 63:
            raise ValueError(f"Grid s7 out of [-64, 63] at node {logical}: {(a, b, c)}")
        words[physical] = ((a & 0x7F) << 16) | ((b & 0x7F) << 8) | (c & 0x7F)
    return words


def unpack_grid_1620(words: list[int] | np.ndarray) -> np.ndarray:
    """Inverse of pack_grid_1620(): physical uint32[405] -> logical (5, 9, 9, 3) int32."""
    if len(words) != 405:
        raise ValueError(f"Expected 405 words, got {len(words)}")
    out = np.zeros((405, 3), dtype=np.int32)
    for logical, physical in enumerate(A7R3_GRID_PERM):
        w = int(words[physical])
        for k, sh in enumerate((16, 8, 0)):
            v = (w >> sh) & 0x7F
            out[logical, k] = v - 128 if v >= 64 else v
    return out.reshape(5, 9, 9, 3)


def encode_fixed_utf8(s: str, cap: int) -> bytes:
    raw = s.encode("utf-8")
    if len(raw) >= cap:
        raw = raw[: cap - 1]
        while True:
            try:
                raw.decode("utf-8")
                break
            except UnicodeDecodeError:
                raw = raw[:-1]
    if not raw:
        raw = b"LUT"
    return raw + b"\x00" * (cap - len(raw))


def serialize_zplook(entries: list[dict]) -> bytes:
    assert 1 <= len(entries) <= 64
    chunks = [struct.pack("<8sIIII", ZPL_MAGIC, 1, len(entries), ZPL_ENTRY, 0)]
    for ent in entries:
        id_b = encode_fixed_utf8(ent["id"], 32)
        name_b = encode_fixed_utf8(ent["name"], 64)
        mask = int(ent["mask"]) & 15
        flags = int(ent["flags"])
        mat = [int(x) for x in ent["matrix"]]
        coef = [int(x) for x in ent["coef"]]
        grid = [int(x) & 0x007F7F7F for x in ent["grid1620"]]
        gamma16 = [(int(y) << 6) for y in ent["gamma96"]]
        assert len(mat) == 9 and len(coef) == 8 and len(grid) == 405 and len(gamma16) == 96

        body = bytearray()
        body += id_b
        body += name_b
        body += b"\x00" * 16
        body += struct.pack("<II", mask, flags)
        body += struct.pack("<9h", *mat)
        body += b"\x00" * 18  # 120 + 18 + 18 = 156 (matches a7r3_lut.c coef offset 156!)
        body += struct.pack("<8h", *coef)
        body += b"\x00" * 20  # 156 + 16 + 20 = 192 (matches grid offset 192!)
        body += struct.pack("<405I", *grid)  # 192 + 1620 = 1812
        body += b"\x00" * 384  # 1812 + 384 = 2196 (matches gamma96 offset 2196!)
        body += struct.pack("<96I", *gamma16)  # 2196 + 384 = 2580
        body += b"\x00" * 20  # 2580 + 20 = 2600
        assert len(body) == ZPL_ENTRY - 4
        crc = zlib.crc32(body) & 0xFFFFFFFF
        chunks.append(bytes(body) + struct.pack("<I", crc))

    payload = b"".join(chunks)
    total_crc = zlib.crc32(payload) & 0xFFFFFFFF
    return payload + struct.pack("<I", total_crc)


def make_builtin_log_looks() -> list[dict]:
    """Synthesize 7 ready-to-shoot S-Log3 / S-Log2 / HLG -> Rec.709 / Film in-camera looks."""
    specs = [
        ("slog3-709",  "SL3-Rec709 标准",  "slog3", "rec709",   M_ITU709, (1.00, 1.00, 1.00), 0.0),
        ("slog3-cine", "SL3-Cine709 电影", "slog3", "cine709",  M_CINE * 0.5 + M_STD * 0.5, (1.02, 1.00, 0.97), 0.0),
        ("slog3-film", "SL3-WarmFilm 胶片","slog3", "warm_film",
         np.array([[1160, -160, 24], [-25, 1105, -56], [40, -175, 1159]], dtype=np.float64) / 1024.0,
         (1.04, 1.01, 0.94), 0.02),
        ("slog2-709",  "SL2-Rec709 标准",  "slog2", "rec709",   M_ITU709, (1.00, 1.00, 1.00), 0.0),
        ("slog2-cine", "SL2-Cine709 电影", "slog2", "cine709",  M_STD,    (1.02, 1.00, 0.97), 0.0),
        ("hlg-709",    "HLG-Rec709 标准",  "hlg",   "rec709",   M_STD,    (1.00, 1.00, 1.00), 0.0),
        ("hlg-film",   "HLG-Film709 柔和", "hlg",   "cine709",  M_CINE * 0.4 + M_STD * 0.6, (1.03, 1.00, 0.96), 0.015),
    ]

    entries: list[dict] = []
    for lid, name, src, tone_style, base_mat, rgb_bias, teal_shadow in specs:
        gam96 = build_tone_curve_96(LOG_LINEAR_R, tone_style)
        pnat = pnat_curve_96(src) / 1023.0
        x_lin_axis = linear_x_axis_96(src)

        def target_from_pnat(x_pnat: np.ndarray, xn=x_lin_axis, pn=pnat, bm=base_mat, g96=gam96, rb=rgb_bias, ts=teal_shadow) -> np.ndarray:
            x_lin = np.stack([np.interp(x_pnat[..., c], pn, xn) for c in range(3)], axis=-1)
            xm = np.clip(x_lin @ bm.T, 0.0, 1.0)
            g_norm = g96 / 1023.0
            out = np.stack([np.interp(xm[..., c], xn, g_norm) for c in range(3)], axis=-1)
            luma = 0.299 * out[..., 0] + 0.587 * out[..., 1] + 0.114 * out[..., 2]
            hi_w = np.clip((luma - 0.45) / 0.55, 0.0, 1.0)[..., None]
            sh_w = np.clip((0.40 - luma) / 0.40, 0.0, 1.0)[..., None]
            bias_vec = np.array(rb, dtype=np.float64)[None, :] - 1.0
            out = out + hi_w * bias_vec * 0.25 + sh_w * np.array([-ts, 0.0, ts])[None, :]
            return np.clip(out, 0.0, 1.0)

        mat_q10, coef, gam_q10, grid_q7, metrics = fit_cube_oklab_joint(
            source=src,
            target_rgb_fn=target_from_pnat,
            base_mat=base_mat,
            rel_mat=False,
            gamma_override=gam96,
            linear_domain=True,
            iters=3,
            apply_src_scoef=False,
        )
        has_grid = int(np.any(grid_q7 != 0))
        mask = 0x7 | (0x8 if has_grid else 0x0)
        flags = TARGET_IDS[src] << TARGET_SHIFT
        entries.append({
            "id": lid,
            "name": name,
            "mask": mask,
            "flags": flags,
            "matrix": mat_q10,
            "coef": coef,
            "gamma96": gam_q10,
            "grid1620": pack_grid_1620(grid_q7),
            "metrics": metrics,
        })
    return entries


def detect_source_from_path(cube_path: Path, root_dir: Path | None) -> str:
    """Detect source color space from subfolder path (std/slog2/slog3/hlg) or filename."""
    candidates: list[str] = []
    if root_dir is not None:
        try:
            for part in cube_path.relative_to(root_dir).parent.parts:
                low = part.strip().lower()
                if low in TARGET_IDS:
                    return low
                candidates.append(low)
        except ValueError:
            pass
    candidates.append(cube_path.stem.lower())

    for text in candidates:
        if re.search(r"s[-_]?log[-_]?3", text) or re.search(r"(?:^|[^a-z0-9])sl3(?:$|[^a-z0-9])", text) or "sl3sg3" in text:
            return "slog3"
        if re.search(r"s[-_]?log[-_]?2", text) or re.search(r"(?:^|[^a-z0-9])sl2(?:$|[^a-z0-9])", text) or "sl2sg3" in text:
            return "slog2"
        if re.search(r"(?:^|[^a-z0-9])hlg(?:$|[^a-z0-9])", text) or "hlg" in text:
            return "hlg"
    return "std"


def make_look_id_and_name(cube_path: Path, used_ids: set[str], index: int) -> tuple[str, str]:
    clean_name = "".join(ch for ch in cube_path.stem.strip() if ord(ch) >= 0x20)
    if not clean_name:
        clean_name = f"LUT-{index:02d}"

    slug = re.sub(r"[^a-z0-9]+", "-", cube_path.stem.lower()).strip("-")
    if not slug:
        slug = f"cube-{index:02d}"
    base_id = slug[:27].rstrip("-") or f"cube-{index:02d}"
    cand = base_id
    suffix = 2
    while cand in used_ids:
        cand = f"{base_id[:26]}-{suffix}"
        suffix += 1
    used_ids.add(cand)
    return cand, clean_name


def collect_cubes_in_dir(root: Path) -> list[Path]:
    cubes = [
        p for p in root.rglob("*")
        if p.is_file() and p.suffix.lower() == ".cube" and not p.name.startswith(".")
    ]
    cubes.sort(key=lambda p: p.relative_to(root).as_posix().lower())
    return cubes


def convert_single_cube(
    cube_path: Path,
    source: str,
    look_id: str,
    look_name: str,
    rel_matrix: bool,
    iters: int,
) -> dict:
    cube = parse_cube(cube_path)
    use_rel_mat = bool(rel_matrix)
    base_mat = np.eye(3) if use_rel_mat else (M_STD if source == "std" else M_ITU709)
    target_fn = lambda pts, c=cube: eval_cube_trilinear(c, pts)
    mat_q10, coef, gam_q10, grid_q7, metrics = fit_cube_oklab_joint(
        source=source,
        target_rgb_fn=target_fn,
        base_mat=base_mat,
        rel_mat=use_rel_mat,
        gamma_override=None,
        linear_domain=(source != "std"),
        iters=iters,
    )
    has_grid = int(np.any(grid_q7 != 0))
    flags = (FLAG_MATRIX_MUL if use_rel_mat else 0) | (TARGET_IDS[source] << TARGET_SHIFT)
    return {
        "id": look_id,
        "name": look_name,
        "source": source,
        "mask": 0x7 | (0x8 if has_grid else 0x0),
        "flags": flags,
        "matrix": mat_q10,
        "coef": coef,
        "gamma96": gam_q10,
        "grid1620": pack_grid_1620(grid_q7),
        "metrics": metrics,
    }


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Batch-convert .cube LUTs in lut_cubes/ (or a single .cube) into A7R3 ZPLOOK01 pack."
    )
    ap.add_argument(
        "input_path",
        nargs="?",
        type=Path,
        default=None,
        help="Optional .cube file or folder (defaults to lut_cubes/ when omitted)",
    )
    ap.add_argument("--builtin-log-pack", action="store_true", help="Generate prebuilt S-Log3/S-Log2/HLG -> Rec.709 pack")
    ap.add_argument("--dir", dest="cube_dir", type=Path, default=None, help="Directory of .cube files to pack")
    ap.add_argument("--cube", type=Path, default=None, help="Single input .cube 3D LUT file")
    ap.add_argument(
        "--source",
        choices=("auto", *TARGET_IDS.keys()),
        default="auto",
        help="Source PP/CS space (default: auto from subfolder/filename)",
    )
    ap.add_argument("--id", default=None, help="Look ID override in single-cube mode (<=31 UTF-8 bytes)")
    ap.add_argument("--name", default=None, help="Display name override in single-cube mode (<=63 UTF-8 bytes)")
    ap.add_argument("--rel-matrix", action="store_true", default=True, help="Store MATRIX_MUL relative matrix for std (default)")
    ap.add_argument("--abs-matrix", action="store_true", help="Store absolute matrix instead of MATRIX_MUL for std")
    ap.add_argument("--iters", type=int, default=3, help="4-stage alternating OKLab rounds (default: 3)")
    ap.add_argument(
        "-o",
        "--out",
        type=Path,
        default=None,
        help=f"Output .zplook path (default: {DEFAULT_OUT_PATH})",
    )
    ap.add_argument("--no-sync-sd", action="store_true", help="Do not auto-copy default output to sd_card/LUT/")
    args = ap.parse_args()

    use_rel_mat = False if args.abs_matrix else bool(args.rel_matrix)
    out_was_default = args.out is None
    cal_tag = "hw-cal" if HW_CAL["calibrated"] else "bt601+PERM"
    if args.builtin_log_pack:
        out_path = args.out if args.out is not None else DEFAULT_BUILTIN_OUT
        entries = make_builtin_log_looks()
    else:
        out_path = args.out if args.out is not None else DEFAULT_OUT_PATH
        single_cube: Path | None = args.cube
        batch_dir: Path | None = args.cube_dir
        using_default_dir = False

        if single_cube is None and batch_dir is None:
            if args.input_path is not None:
                if args.input_path.is_dir():
                    batch_dir = args.input_path
                elif args.input_path.is_file():
                    single_cube = args.input_path
                else:
                    print(f"[!] 找不到路径: {args.input_path}", file=sys.stderr)
                    return 1
            else:
                batch_dir = DEFAULT_CUBE_DIR
                using_default_dir = True
                batch_dir.mkdir(parents=True, exist_ok=True)

        if single_cube is not None:
            if not single_cube.is_file():
                print(f"[!] 找不到 .cube 文件: {single_cube}", file=sys.stderr)
                return 1
            used_ids: set[str] = set()
            auto_id, auto_name = make_look_id_and_name(single_cube, used_ids, 1)
            src = detect_source_from_path(single_cube, None) if args.source == "auto" else args.source
            entries = [
                convert_single_cube(
                    cube_path=single_cube,
                    source=src,
                    look_id=args.id or auto_id,
                    look_name=args.name or auto_name,
                    rel_matrix=use_rel_mat,
                    iters=args.iters,
                )
            ]
        else:
            assert batch_dir is not None
            if not batch_dir.is_dir():
                print(f"[!] 目录不存在: {batch_dir}", file=sys.stderr)
                return 1
            cubes = collect_cubes_in_dir(batch_dir)
            if not cubes:
                print(f"[!] 在 {batch_dir} 中未找到任何 .cube 文件。")
                if using_default_dir:
                    print(
                        "    请先把 .cube LUT 文件放入 lut_cubes/ 目录（可选按 std/、slog2/、slog3/、hlg/ 建子目录），\n"
                        "    然后重新双击 打包自定义LUT.bat 或运行: python tools/cube_to_zplook.py"
                    )
                return 1
            if len(cubes) > MAX_PACK_LOOKS:
                print(f"[!] 找到 {len(cubes)} 个 .cube 文件，ZPLOOK01 单包最多 {MAX_PACK_LOOKS} 个，将仅打包前 {MAX_PACK_LOOKS} 个。")
                cubes = cubes[:MAX_PACK_LOOKS]

            print(f"[*] 扫描到 {len(cubes)} 个 .cube 文件，开始 4 级 OKLab 联合拟合 ({cal_tag})...")
            entries = []
            used_ids = set()
            for idx, cp in enumerate(cubes, start=1):
                src = detect_source_from_path(cp, batch_dir) if args.source == "auto" else args.source
                lid, lname = make_look_id_and_name(cp, used_ids, idx)
                ent = convert_single_cube(
                    cube_path=cp,
                    source=src,
                    look_id=lid,
                    look_name=lname,
                    rel_matrix=use_rel_mat,
                    iters=args.iters,
                )
                m = ent["metrics"]
                rel_p = cp.relative_to(batch_dir)
                print(
                    f"  [{idx:2d}/{len(cubes):2d}] {str(rel_p):32s} [{src:5s}] -> "
                    f"dE00={m['de00_mean']:.2f} OKLab={m['mean_de']:.2f} skin={m['de00_skin']:.2f}"
                )
                entries.append(ent)

    blob = serialize_zplook(entries)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(blob)
    print(f"[+] Wrote {out_path} ({len(blob)} B, {len(entries)} looks, {cal_tag}):")
    for e in entries:
        m = e["metrics"]
        print(
            f"  - {e['id']:16s} | {e['name']:24s} | flags=0x{e['flags']:03x} "
            f"| dE00={m['de00_mean']:.2f} (p95={m['de00_p95']:.2f}, skin={m['de00_skin']:.2f}, gray={m['de00_gray']:.2f}) "
            f"| OKLab={m['mean_de']:.2f} sat={m['sat_nodes']}"
        )

    if not args.builtin_log_pack and out_was_default and not args.no_sync_sd and DEFAULT_SD_LUT_DIR.is_dir():
        sd_dst = DEFAULT_SD_LUT_DIR / out_path.name
        shutil.copy2(out_path, sd_dst)
        print(f"[+] Synced to SD card pack: {sd_dst}")
        print("    接下来: 把 sd_card/LUT/custom-cubes.zplook (或整份 sd_card/) 拷到 SD 卡 /LUT/，"
              "在相机 Tab 7 第 2 页点「刷新SD卡LUT包」即可。")
    elif not args.builtin_log_pack:
        print(f"    接下来: 把 {out_path} 复制到相机 SD 卡根目录 /LUT/，在菜单第 2 页点「刷新SD卡LUT包」。")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
