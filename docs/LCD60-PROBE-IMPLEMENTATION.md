# LCD60 phase-1 read-only probe — implementation (2026-12-21)

> **2026-12-29：已移除。** 该探针未经过实机验证，已从 `local/modules/`、
> `build.ps1`、入口、生命周期和 weak stub 中删除。本文仅保留为历史实现记录；
> 当前构建不再包含 `/tmp_bt/addon_lcd60probe`。

Offline implementation only. No camera, USB, deployment, or live gate was
used. The probe has not been executed on a camera.

## What was added

New module (derived from upstream R3 `a7r3_rear_lcd60.c/h`, but with a
diagnostic-only API):

- `local/modules/a7r3_lcd60_probe.h`
- `local/modules/a7r3_lcd60_probe.c`

It uses the A7R3A values from `docs/LCD60-ID-FINDINGS.md`:

```c
#define VU2_BKUP_READ_GOT_OFF  0x008cbb4cUL
#define LIBOBJ_BKUP_READ_REAL  0x00406351UL
#define BK4_REAR_LCD_HIGH_FPS  0x01071489u
#define LCD60_PROBE_LOG_LIMIT  16u
```

`a7r3_lcd60_probe_install()`:

1. Resolves `viewUnified2.so` and `libObj.so` with `a7r3_mod_base()`.
2. Requires the GOT slot at `vu2_base + 0x8cbb4c` to be writable and to equal
   exactly `obj_base + 0x406351`; otherwise it logs and returns an error.
3. Saves the original target, then replaces the slot with
   `lcd60_bkup_read_hook` using the existing `a7r3_dsb()` GOT-hook pattern.

The hook always calls the saved original `Bkup_Read` with the unchanged `id`
and `out_buf`, then returns its `rc`. Only if `id == 0x01071489` and the probe
is active does it log the first 16 calls. There is **no write through
`out_buf`**, no enable flag, no VPH mapping/address, and no call to
`setCameraDispResolutionEEFrameRateNoAdapter` or any live-apply setter.

Per-hit log lines are:

```
SDK_LCD60P_HIT=<0-based index>
SDK_LCD60P_ID=0x01071489
SDK_LCD60P_RC=<Bkup_Read return value>
SDK_LCD60P_BYTE=<original byte at out_buf>
```

`SDK_LCD60P_PTR_NULL` is logged instead of `BYTE` for a null output pointer.
The atomically incremented hit count continues past the log limit; only the
first 16 calls emit the four lines (80 lines maximum per install). On removal
the summary is `SDK_LCD60P_HITS=` and `SDK_LCD60P_LOGGED=`.

`a7r3_lcd60_probe_remove()`:

- Sets `g_probe_active = 0` and issues `a7r3_dsb()` so logging is disarmed.
- Restores the GOT slot **only if it is writable and still equals**
  `&lcd60_bkup_read_hook`; a foreign hook is never overwritten
  (`SDK_LCD60P_RESTORE_SKIP`).
- Clears `g_got_slot`, `g_installed`, and `g_ready`.
- Deliberately keeps `g_real_bkup_read` / `g_orig_bkup_read` populated. A
  thread that loaded the old GOT value just before restore can still be
  inside the hook; it forwards to the real `Bkup_Read` instead of jumping
  through NULL. Logging is already suppressed by `g_probe_active == 0`.

## Entry / build / lifecycle integration

- `local/a7r3a_entry.c`: adds `GATE_LCD60PROBE` =
  `/tmp_bt/addon_lcd60probe`; `want_lcd60probe = full_features &&
  a7r3_file_exists(GATE_LCD60PROBE)`; logs `SDK_WANT_LCD60P=`,
  `SDK_LCD60P_INSTALLED=1`, or `SDK_LCD60P_SKIPPED_OPT_IN`.
- The gate is **not** automatic. `full_features` is non-zero only in the full
  build, and no default/partial `iN` path turns the probe on.
- An install/GOT failure removes only this probe (`SDK_LCD60P_DISABLED`) and
  leaves the rest of the addon running.
- `local/a7r3a_lifecycle.h`: new `A7R3A_LIFE_LCD60PROBE = 1u << 20`, first in
  `A7R3A_TEARDOWN_ORDER`; `A7R3A_LIFE_ALL` is now `0x1fffffu`.
- `local/a7r3a_stubs.c`: weak no-op/`-1`/`0` stubs for the three new symbols
  so Core/Release still link without the real module.
- `build.ps1`: adds only `modules\a7r3_lcd60_probe.c` to the full-build
  (`not Core`, `not Release`) source list. BOM and CRLF were preserved.
- `tests/test_lifecycle.c` and `tests/test_port_integration.py`: updated
  lifecycle coverage and added three static guards for the A7R3A values,
  read-only hook/restore behavior, opt-in gate, stubs and build inclusion.

No change was made to `host/deploy_ram.py`: its existing generic
`A7R3A_GATES` name mapping already turns `lcd60probe` into
`/tmp_bt/addon_lcd60probe`. No deployment was run.

## Build and checks (performed offline)

- Full command: `build.ps1 -Out build\addon_lut.so` with `ZIG_EXE` pointing
  at the local zig 0.17.1 and both zig caches inside `build\`.
- Full addon rebuilt: **1,858,620 B** (previous 1,852,184 B; +6,436 B).
  SHA-256 `F67A4D6B9FC6BF4445898B8CB39F2B86AAEC6CEDA012D4B478A19A6B6AF15EBE`,
  MD5 `7EC2A0731036452270E27478C15B4DFE`.
- `tools/undef_check.py`: 0 strong undefined, 3 weak imports.
  `host.deploy_ram.validate_arm32_shared_elf(build/addon_lut.so)`: OK.
- The full addon contains `a7r3_lcd60_probe_install`, `_remove`, `_is_ready`,
  `lcd60_bkup_read_hook`, and the `SDK_LCD60P_*` log markers. Disassembly of
  this hook shows the only access to `out_buf` is the read
  `ldrb r1,[r6]` at `0x80cfc` in this build; there is no store.
- `python -m unittest discover -s tests -p "test_*.py"`: **118 tests, OK**
  (115 before; 3 new). `tests/test_lifecycle.c` built with zig cc and printed
  `lifecycle: ok`. PowerShell parser errors: 0 for `build.ps1` and `test.ps1`;
  `build.ps1` still has UTF-8 BOM and CRLF.
- Extra compile checks: Core and Release both exit 0 with 0 strong undefined.
  Neither contains the real probe's `SDK_LCD60P_READY=` string; only the weak
  stub implementations are present (LOCAL/HIDDEN in the linked image). (The
  existing `-Release` path ignores `-Out` and
  rewrote the derived `build/addon_release.so`; no source change came from
  that check.)

## Intended future use / success criterion (not run)

With a full build and an explicitly user-approved device session, the gate
would be `/tmp_bt/addon_lcd60probe`. The expected diagnostic line is a
logged `Bkup_Read` with `ID=0x01071489`, `RC=0`, and `BYTE=0` while the rear
LCD is active with Display quality = High. Seeing that would confirm the
static ID result at runtime. Absence of hits would not by itself disprove the
ID until the relevant display/setting path has actually been exercised.
This phase does not claim any 60fps effect.
