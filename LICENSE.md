MIT License

Copyright (c) 2026 A7R3A port contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

---

Component inventory
-------------------

| Component | License / origin |
|---|---|
| Menu modules `build/addon_*.so`, `prebuilt/*.so` | This project is MIT. It is a port of a7r3-ram-extension-menu (https://github.com/Kevin2651486613/a7r3-ram-extension-menu): `vendor/upstream-src/` holds the (MIT-era) snapshot the port was built from. **V1.50 additionally ports code from upstream v3.1, which is GPL-3.0** (upstream relicensed on 2026-11-30): `local/core/a7r3_fb.c`, `local/core/a7r3_draw.*`, `local/core/a7r3_input.*`, `local/modules/a7r3_lut_view.*`, `local/modules/a7r3_menu_touch.*` (menu-exit state machine), `tools/gen_lut_view_font.py`. Those files, and therefore the binary that contains them (`build/addon_lut.so`, `dist/addon_lut.so`), are distributed under **GPL-3.0**; the full text is the `LICENSE` file next to this one. If you need an MIT-only build, build with `-P5` plus a `local/core` and `local/modules` tree that omits the V1.50 files. |
| `local/modules/a7r3_lut_view_font.h` | Glyph bitmaps rendered from **Source Han Sans SC** (SIL OFL-1.1) by `tools/gen_lut_view_font.py`; redistributable under OFL-1.1 with attribution. |
| FL4 kernel module `prebuilt/a7r3_fl4_r3a.ko` and its source | MIT. Ported from the upstream `src/kmod/a7r3_fl4.*` (same MIT project) to ILCE-7RM3A; the patch sites were re-derived from the A7R3A `av-cam.bin`. See `docs/FL4-R3A.md`. |
| `prebuilt/a7r3_fl4_r3a_probe.ko` | MIT. Read-only site probe built from the same source tree. |
| `lut/*.bin` (6 packs, 60 looks) | **GPL-3.0**. Taken unmodified from [YN-error/a7r3-toolkit](https://github.com/YN-error/a7r3-toolkit) `prebuilt/lut/`, which ported and re-mapped them for the A7R3 from [dino2048/ZV-E10-Custom-LUT](https://github.com/dino2048/ZV-E10-Custom-LUT). Full GPL-3.0 text: `LICENSE`. Provenance and correctness status: `docs/LUT-PACKS.md`. |
| Injection tooling under `host/`, `tools/` | MIT, this project. |
| `.toolchain/` bundled Python dependencies | Their own licenses, kept in each `*.dist-info/licenses/` directory: pyusb (BSD), pycryptodome (BSD-2-Clause AND Unlicense AND MIT), cffi (MIT-0), cryptography (Apache-2.0 OR BSD-3-Clause), keystone-engine, libusb-package (Apache-2.0, bundling LGPL-2.1 libusb binaries). |
| Firmware images / dumps used for offset research | Not distributed with this project. |
| `sysroot/*.so` (camera-firmware glibc copies) | **Not distributed.** They were removed from the tree and the git history; `sysroot/README.md` explains how to extract them from your own dump for rebuilding. |
| `docs/MOBILE-INJECT.md` + phone fork of YN-error/a7r3-toolkit | **GPL-3.0** (upstream license). Only the doc lives here; the fork and its binaries come from that repository's GPL-3.0 tree. |

Suggested reading (no code or assets from these projects are included)
----------------------------------------------------------------------

LUT authoring on the Sony ASTRA platform is documented by the community, e.g.

- https://github.com/nolan2628/ZVE10-Plugin  (GPL-3.0: look training/packing tools)
- https://github.com/nolan2628/ZVE10-Astra-Public

The six packs under `lut/` are **not** from those projects: they come from
YN-error/a7r3-toolkit and dino2048/ZV-E10-Custom-LUT (both GPL-3.0) and are
redistributed unmodified, so they stay GPL-3.0.

This project ships only the LUT loader/consumer side (`docs/LUT-GUIDE.md`
describes the on-card `ZVLOOK01` bundle format). Note that nolan's `.zplook`
container (`ZPLOOK01`, 2604-byte entries) is a different format from this
project's `ZVLOOK01` (2156-byte entries); conversion is required.

If you copy code from those GPL-3.0 projects into this repository, that code
becomes GPL-3.0. If you build your own LUT pack with a third-party tool, that
pack and that tool are covered by their own licenses.

License inheritance and scope
------------------------------

- **Code** (menu `.so`, FL4 kernel module, injection tooling): MIT, as above.
- **LUT packs `lut/*.bin`**: **GPL-3.0**, inherited from YN-error/a7r3-toolkit, which took them
  from dino2048/ZV-E10-Custom-LUT. They are redistributed byte-identical, with the full GPL-3.0
  text in `LICENSE` and the provenance in `docs/LUT-PACKS.md` and `lut/NOTICE.md`.
  No further restrictions are added: GPL-3.0 section 7 forbids extra terms, so a
  "personal use only" restriction cannot be attached to those files. If you need that effect,
  do not redistribute them - let users fetch them from upstream.
- **Project intent**: released for personal, non-commercial, at-your-own-risk use. That is a
  statement of intent and a disclaimer, not a license condition; the actual grants remain
  MIT (code) and GPL-3.0 (LUT data).
- **Camera firmware**: no firmware is distributed; everything is patched in RAM only.

Trademarks and scope
--------------------

Sony, ILCE, BIONZ are trademarks of Sony Group Corporation. This project is an
independent, unofficial work and is not affiliated with or endorsed by Sony.
It performs no persistent modification of the camera: everything is loaded into
RAM (/tmp_bt) and disappears on power loss.
