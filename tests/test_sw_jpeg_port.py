"""Host-only round-trip checks for the imported V2.10 integer JPEG codec."""
from __future__ import annotations

import os
from pathlib import Path
import shutil
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
CODEC = ROOT / "local" / "modules" / "a7r3_sw_jpeg.c"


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


HARNESS = r"""
#include <stdio.h>
#include <stdint.h>
#include "a7r3_sw_jpeg.h"

#define W 64u
#define H 32u
#define CW ((W + 1u) / 2u)
static uint8_t Y[W * H], CB[CW * H], CR[CW * H];
static uint8_t DY[W * H], DCB[CW * H], DCR[CW * H];
static uint8_t out[262144];
static uint32_t out_len;
static const uint8_t *in_ptr;
static uint32_t in_len, in_pos;
static uint32_t got_rows, got_bytes;

static int writer(void *ctx, const uint8_t *p, uint32_t n)
{
    (void)ctx;
    if (n > sizeof(out) - out_len) return -1;
    for (uint32_t i = 0; i < n; i++) out[out_len + i] = p[i];
    out_len += n;
    return (int)n;
}
static int reader(void *ctx, uint8_t *p, uint32_t max_n)
{
    (void)ctx;
    uint32_t n = in_len - in_pos;
    if (n > max_n) n = max_n;
    for (uint32_t i = 0; i < n; i++) p[i] = in_ptr[in_pos + i];
    in_pos += n;
    return (int)n;
}
static int row_cb(void *ctx, uint32_t y_top, uint32_t rows, uint32_t width,
                  const uint8_t *yp, const uint8_t *cbp, const uint8_t *crp)
{
    (void)ctx;
    if (width != W || y_top + rows > H) return 1;
    got_rows += rows;
    for (uint32_t r = 0; r < rows; r++) {
        for (uint32_t x = 0; x < W; x++) DY[(y_top + r) * W + x] = yp[r * W + x];
        for (uint32_t x = 0; x < CW; x++) {
            DCB[(y_top + r) * CW + x] = cbp[r * CW + x];
            DCR[(y_top + r) * CW + x] = crp[r * CW + x];
        }
        got_bytes += W;
    }
    return 0;
}
static int be16(uint32_t p) { return ((int)out[p] << 8) | out[p + 1]; }

int main(void)
{
    struct swj_dec_info info = {0};
    for (uint32_t y = 0; y < H; y++) {
        for (uint32_t x = 0; x < W; x++) {
            Y[y * W + x] = (uint8_t)(32u + x * 2u + y);
            if ((x & 1u) == 0u) {
                CB[y * CW + x / 2u] = (uint8_t)(120u + y);
                CR[y * CW + x / 2u] = (uint8_t)(140u - y / 2u);
            }
        }
    }
    int rc = swj_encode_422_stream(W, H, Y, W, CB, CR, CW, 92, 0, 0,
                                    writer, 0);
    if (rc != SWJ_OK) { printf("encode_rc=%d\n", rc); return 1; }
    if (out_len < 4u || out[0] != 0xff || out[1] != 0xd8 ||
        out[out_len - 2u] != 0xff || out[out_len - 1u] != 0xd9) {
        printf("bad_soi_eoi len=%u\n", out_len); return 2;
    }
    int saw_sof0 = 0, saw_422 = 0;
    for (uint32_t i = 0; i + 9u < out_len; i++) {
        if (out[i] == 0xff && out[i + 1u] == 0xc0) {
            saw_sof0 = 1;
            if (be16(i + 5u) == (int)H && be16(i + 7u) == (int)W &&
                (out[i + 11u] >> 4) == 2 && (out[i + 11u] & 15) == 1) saw_422 = 1;
        }
    }
    if (!saw_sof0 || !saw_422) { printf("bad_sof\n"); return 3; }
    in_ptr = out; in_len = out_len; in_pos = 0u;
    rc = swj_decode_stream(reader, 0, row_cb, 0, 0, 0, &info);
    if (rc != SWJ_OK) { printf("decode_rc=%d\n", rc); return 4; }
    if (info.width != W || info.height != H || info.num_comp != 3 ||
        got_rows != H || got_bytes != W * H) { printf("bad_info\n"); return 5; }
    unsigned long long err = 0;
    for (uint32_t i = 0; i < W * H; i++) {
        int d = (int)DY[i] - (int)Y[i]; if (d < 0) d = -d; err += (unsigned)d;
    }
    for (uint32_t i = 0; i < CW * H; i++) {
        int d = (int)DCB[i] - (int)CB[i]; if (d < 0) d = -d; err += (unsigned)d;
        d = (int)DCR[i] - (int)CR[i]; if (d < 0) d = -d; err += (unsigned)d;
    }
    if ((err / (W * H + 2u * CW * H)) > 8u) { printf("mean_err=%llu\n", err); return 6; }
    printf("swj_ok len=%u mean_err_q=%llu\n", out_len, err / (W * H + 2u * CW * H));
    return 0;
}
"""


class SwJpegSource(unittest.TestCase):
    def test_codec_is_self_contained_integer_code(self) -> None:
        src = CODEC.read_text(encoding="utf-8")
        self.assertNotIn("#include <stdio.h>", src)
        self.assertNotIn("#include <stdlib.h>", src)
        self.assertNotIn("malloc(", src)
        self.assertNotIn("double ", src)

    def test_encode_decode_roundtrip_on_host(self) -> None:
        zig = find_zig()
        if not zig:
            raise unittest.SkipTest("no Zig compiler found")
        override = os.environ.get("A7R3_HOST_TMP")
        d = (Path(override) / "agent-swjpeg" if override else
             ROOT / "build" / "agent-swjpeg" / "test-tmp")
        d.mkdir(parents=True, exist_ok=True)
        (d / "harness.c").write_text(HARNESS, encoding="utf-8")
        env = dict(os.environ)
        for key in ("ZIG_GLOBAL_CACHE_DIR", "ZIG_LOCAL_CACHE_DIR"):
            env.setdefault(key, str(d / key.lower()))
        exe = d / "harness.exe"
        cmd = [zig, "cc", "-target", "x86-windows-gnu" if os.name == "nt" else "x86_64-linux-gnu",
               "-std=c11", "-O1", "-I", str(ROOT / "local" / "modules"),
               str(d / "harness.c"), str(CODEC), "-o", str(exe)]
        built = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=600)
        if built.returncode != 0:
            self.fail("codec harness compile failed:\n" + built.stdout[-4000:] + built.stderr[-4000:])
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("swj_ok", run.stdout)


if __name__ == "__main__":
    unittest.main()
