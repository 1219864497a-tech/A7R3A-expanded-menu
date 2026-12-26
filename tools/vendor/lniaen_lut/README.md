# Vendored LUT converter (GPL-3.0)

Source:
<https://github.com/lniaen/a7r3-ram-extension-menu>

- `cube_to_zplook.py`: upstream `tools/cube_to_zplook.py`, fetched 2026-12-23.
  SHA-256 `efa53365867f947e5cc1f960c7205de0ce489879181cba09b39af5d6ac807658`.
- `a7r3_hw_cal.json`: upstream `tools/a7r3_hw_cal.json` (A7R3 v3.10 hardware
  calibration), fetched with the same tree.
  SHA-256 `029f257519b2430ec30ac501d2b61bc52ac2bf1ec9b6de146204c77ccc10253d`.
- `LICENSE`: GNU GPL v3 text (the upstream repository is GPL-3.0).

This directory is governed by GPL-3.0. The one-click wrapper
`tools/convert_cube_luts.py` invokes this program as a separate process and
adds file naming, SD-ready ZVLOOK01 transcoding and validation; see the
project's LUT conversion documentation and root LICENSE.md for details.

The upstream converter uses public A7R3 hardware calibration and is designed
for A7R3; A7R3A uses the same observed 96-point stock gamma table, but its
end-to-end color calibration is not measured. Treat converted looks as an
approximation and verify on the camera.
