# License

SPDX-License-Identifier: GPL-3.0-only

Copyright (c) 2026 A7R3A port contributors

This repository is distributed under the **GNU General Public License, version 3
only (GPL-3.0-only)**. The full license text is in the [`LICENSE`](LICENSE) file
next to this notice.

This program is distributed in the hope that it will be useful, but **WITHOUT
ANY WARRANTY**; without even the implied warranty of MERCHANTABILITY or
FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
details. You should have received a copy of the GNU General Public License
along with this program; if not, see <https://www.gnu.org/licenses/>.

## Component inventory

All port-owned code, documentation and binaries in this repository are
GPL-3.0-only unless a file or the third-party component below states another
license. Third-party components are compatible with, but keep, their own
licenses and notices.

| Component | License / origin |
|---|---|
| Menu modules `build/addon_*.so`, `prebuilt/*.so` | Port-owned code and the combined binaries are **GPL-3.0-only**. The port is based on [a7r3-ram-extension-menu](https://github.com/Kevin2651486613/a7r3-ram-extension-menu): `vendor/upstream-src/` holds a snapshot whose own notices remain; files ported from upstream v3.1 and GPL-3.0 sources (`local/core/a7r3_fb.c`, `a7r3_draw.*`, `a7r3_input.*`, `a7r3_lut_view.*`, `a7r3_menu_touch.*`, `tools/gen_lut_view_font.py`, etc.) are GPL-3.0. |
| V1.81 display-calibration / dual-HUD / LUT fixes | Adapted from [A7R3A-customized](https://github.com/solomontsao/A7R3A-customized) `expanded-menu/` (GPL-3.0): `local/modules/a7r3_display_cal.{c,h}`, `a7r3_display_cal_data.h`, the LUT fixes in `local/modules/a7r3_lut.c`, and the A7R3A dual-HUD WID/fallback patch. The embedded 2380-byte payload is derived from the user's A7R3A `viewStlrec.uxc`; review its redistribution separately. |
| `sysroot/libcompiler_rt_pic.a` | **Not committed.** LLVM compiler-rt built for soft-float PIC, Apache-2.0 WITH LLVM-exception. Required only for full display-cal builds; see `sysroot/README.md`. |
| `local/modules/a7r3_lut_view_font.h` | Glyph bitmaps rendered from **Source Han Sans SC** (SIL OFL-1.1) by `tools/gen_lut_view_font.py`; redistributable under OFL-1.1 with attribution. |
| FL4 kernel module `prebuilt/a7r3_fl4_r3a.ko` and `kmod/fl4` source | **GPL-3.0-only** for the combined work. The original FL4 port is MIT-derived; `kmod/fl4/a7r3_staple_data.h` carries the upstream GPL-3.0 STAPLE patch and is compiled into the same module. See `docs/FL4-R3A.md`. |
| `prebuilt/a7r3_fl4_r3a_probe.ko` | **GPL-3.0-only** (built from the same GPL-3.0-containing FL4 source tree). |
| `lut/*.bin` (6 packs, 60 looks) | **GPL-3.0**. Taken unmodified from [YN-error/a7r3-toolkit](https://github.com/YN-error/a7r3-toolkit) `prebuilt/lut/`, which ported and re-mapped them for the A7R3 from [dino2048/ZV-E10-Custom-LUT](https://github.com/dino2048/ZV-E10-Custom-LUT). Full GPL-3.0 text: `LICENSE`. Provenance: `docs/LUT-PACKS.md` and `lut/NOTICE.md`. |
| Injection tooling under `host/`, `tools/` | Port-owned tooling is **GPL-3.0-only**. Vendored third-party pieces keep their own notices: `host/vendor/pmca/` is a minimal MIT-licensed subset of ma1co/Sony-PMCA-RE (see `host/vendor/pmca/LICENSE-MIT.txt`); bundled Windows USB driver packages keep their LGPL/GPL notices; `tools/vendor/lniaen_lut/` is GPL-3.0 (see its `LICENSE`). |
| `.toolchain/` bundled Python dependencies | Their own licenses, kept in each `*.dist-info/licenses/` directory: pyusb (BSD), pycryptodome (BSD-2-Clause AND Unlicense AND MIT), cffi (MIT-0), cryptography (Apache-2.0 OR BSD-3-Clause), keystone-engine, libusb-package (Apache-2.0, bundling LGPL-2.1 libusb binaries). |
| Firmware images / dumps used for offset research | **Not distributed with this project.** |
| `sysroot/*.so` (camera-firmware glibc copies) | **Not distributed.** They are not in the tree or git history; `sysroot/README.md` explains how to extract them from your own dump for rebuilding. |
| `docs/MOBILE-INJECT.md` + phone fork of YN-error/a7r3-toolkit | **GPL-3.0** (upstream license). Only the document lives here; the fork and its binaries come from that repository's GPL-3.0 tree. |

## License inheritance and scope

- **Port-owned source code, documentation and binaries**: GPL-3.0-only, as above.
  Third-party components remaining under MIT/BSD/Apache/LGPL/OFL keep their own
  notices; the combined distribution is GPL-3.0-only.
- **LUT packs `lut/*.bin`**: GPL-3.0, inherited from YN-error/a7r3-toolkit and
  dino2048/ZV-E10-Custom-LUT. They are redistributed byte-identical with the full
  GPL-3.0 text in `LICENSE`; no extra restrictions are added.
- **Project intent**: released under GPL-3.0-only as an independent, unofficial,
  at-your-own-risk project. This statement does not add license conditions.
- **Camera firmware**: no firmware source or firmware images are distributed;
  everything is patched in RAM only.

## Trademarks and scope

Sony, ILCE, and BIONZ are trademarks of Sony Group Corporation. This project is
an independent, unofficial work and is not affiliated with or endorsed by Sony.
It performs no persistent modification of the camera in the default
RAM-injection mode: everything is loaded into RAM (`/tmp_bt`) and disappears on
power loss. The optional one-click persistence flow modifies the camera's
`/etc` storage only after explicit confirmation and full backup; see
`docs/ONE-CLICK-PERSIST.md`.
