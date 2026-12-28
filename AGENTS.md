# AGENTS.md — working memory (compact, updated 2026-12-21)

Read `docs/HANDOFF-2026-12-21.md` first for the full current state/evidence.
Latest reference pull + prioritized port plan: `docs/PORT-DEV-PLAN-2026-12-21.md`
and candidate details/risks: `docs/PORT-V1.82-CANDIDATE.md`.
Persistence feasibility / staged plan (read-only recon; no Flash writes yet):
`docs/PERSISTENCE-FEASIBILITY.md`.
(A7R3A-customized pulled to v2.4.4 on 2026-12-28; P0 LUT Detail / ABI3 / CS Sharpness and P1 dcal upgrade implemented; v2.4.4 default/latch delta ported to main tree — see `docs/PORT-V2.4.4-20261228.md`.)
Project: `D:\opencode\A7R3A-expanded-menu`; pure-RAM A7R3A fw1.00 menu port.
Working tree is dirty from many deliberate edits; never reset unrelated changes.

## Current build (V1.82 + v2.4.4 sync, 2026-12-28 — v2.4.4 delta NOT yet device-tested)

- **UPDATE 2026-12-28 SFX Chinese filename fix (final build after first real test).**
  Device test showed 9 Chinese-named WAVs displayed as `###` and were unusable: PrFILE2
  converts non-ASCII SD long filenames to `#`, making fopen path invalid. (The original
  names were ≤24 bytes, so the old 28-byte buffer was NOT the cause; 96-byte buffer is
  harmless headroom.) Fix: renamed 9 WAVs to pinyin ASCII in repo `SHUTTER_SFX/` **and**
  on camera SD `F:\SHUTTER_SFX/` (WAV bytes unchanged): BingBingBing/ManBo/ManBoWow/
  ManBoShaXiao/LaoDaMambaOut/LaoDaMan/LaoDaWhatCanISay/AMiNuoSi/FeiQiLai.wav.
  Added Chinese UTF-8 alias table in `a7r3_shutter_sfx_name` (sfx_display_name) so new
  build shows original Chinese labels while opening ASCII path. New final
  `build/addon_lut.so` = `build/addon_sfx_alias.so`: **2,326,724 B**, SHA-256
  `691A6450F08B2F1AAC47C64EF6B388ABDDB5F87FEB2AF98DD5EF06E1198B3A93`.
  prebuilt/addon_lut.so, oneclick pin, SHA256SUMS, README/ONE-CLICK-PERSIST updated.
  654 tests OK (`build/sfx_alias_full_tests.log`); only full rebuilt (Core/Release not
  yet for alias build). **Camera was RAM-injected with previous build B1D964C8…**; the
  running instance will show pinyin ASCII names after 「刷新 SD 卡音效」; Chinese
  aliases require re-inject of 691A6450…. SD already holds renamed files.
  - **Device outcome 2026-12-28:** this build (691A6450…) plus FL4 are in SD slot A
    seq=15; after the auto-loader one-click succeeded (backup
    `build/oneclick-backup-20261228-202543`, old loader in /etc/A7R3PRE.PREV) and the
    user cold-booted, **user confirmed 可以了** (automatic load works, no CertificationLogo
    press). One-click default now needs no EXEC trigger. SD PERSIST: STATE was B seq14
    before the cold boot; A seq15 is the validated new slot. `host/win_usb_driver.py`
    Service-Mode bind wait raised 15s→45s; the successful run required booting with
    0x0D99 already on libusb0 (one-click auto-bind worked then). Backup dir is personal
    (in build/, untracked).

- **UPDATE 2026-12-28 custom shutter WAV assets + bigger SFX list (final build).**
  Copied all 34 WAVs from `D:\default\自制的自定义快门声与对焦声` into top-level
  `SHUTTER_SFX/` (preserve names; 3,522,792 B; all PCM 16-bit stereo 44.1/48k, max
  file 249,934 B < WAV_RAW_CAP 262,144). `A7R3_SFX_MAX_SD_FILES` 16 → **63**
  (total 64 incl builtin; SFX string ids 0x7f010080..0xbf, free below LUT 0x100).
  `sfx_sd_entry.name` 28 → **96** bytes (long Chinese names like 牢大what can i say.wav
  24 B were cut mid-UTF-8); added `sfx_sync_opt_count()` called in
  `tab7_popup_open_hook` so the popup lists only actual `a7r3_shutter_sfx_count()`
  entries (min 2) instead of 64 blank rows. Docs: `SHUTTER_SFX/README.md`, FAQ.
  Final addon `build/addon_sfx_assets.so` = `build/addon_lut.so` = prebuilt default:
  **2,325,260 B**, SHA-256
  `B1D964C8A208BCF99F31EF972A9808BD60DA9127FEB68A461E4744F60077E6D5`;
  Core/Release rerun for this final build: `addon_sfx_assets_core.so` and
  `addon_release.so` **687,528 B** (strong undefined 0). 654 Python tests OK
  (`build/sfx_final_tests.log`). oneclick pins updated to this hash/size and
  prebuilt/addon_lut.so replaced. **Only shutter-start playback exists; no separate
  half-press AF sound trigger hook.** NOT device-tested; SD copy of `SHUTTER_SFX/` is
  manual (repo directory -> SD root).

- **UPDATE 2026-12-28 national-menu auto-trigger persistence loader merged (binary + host/pins).**
  Snapshot `D:\opencode\A7R3A-一键固化-分享包-20261227-国行自动版` is a full repo snapshot
  at 7ba3bf0 plus newer host/docs/binary; its `persist/port/*.c` are still the old EXEC
  source (auto changes were only in binary/docs; source workdir `auto-src` not included).
  Integrated:
  - copied `prebuilt/oneclick-a7r3a-20261226/a7r3_auto_preload_cn.so` 225,952 B
    SHA `DD718A0E…D50B14`, MD5 `1a2a70722635c77edf064b3deaf2a7b1` (auto boot waits 5s,
    retries every 1s ≤300s, settles 1.5s, remounts existing <4 MiB /tmp_bt tmpfs to 16M);
    old EXEC loader `a7r3_persist_preload_worker_port_armed_smoke.so` kept as fallback.
  - `host/oneclick_persist_a7r3a.py`: `LOADER` now auto binary + new size/sha/md5;
    default plugin now `prebuilt/.../addon_lut.so` (**2,327,832 B**, SHA
    `556FDB3C…A67AAE`, copied from current `build/addon_lut.so`), FL4 pin now 34,652 B
    SHA `A54701B4…` (copied current `build/a7r3_fl4_r3a.ko`). Old prebuilt
    `addon_lut_zh_label.so` (2,132,592 B) and old FL4 backed up in `build/pre-auto/`;
    old plugin retained in prebuilt as fallback. Also took snapshot's py3.11 f-string fix.
  - `prebuilt/.../SHA256SUMS.txt` updated; docs/AUTO-LOADER-CN-20261227.md +
    docs/ONE-CLICK-PERSIST.md replaced by snapshot auto version then pins edited;
    tests/test_oneclick_persist.py updated (18 tests OK; full 654 OK after change).
  - Default one-click now has no TextSprite「认证标识」rename hook in new plugin;
    auto loader does not need it. Old labeled plugin remains.
  - **Auto-loader/tmpfs-remount C source is NOT in repo** (only the proven binary was
    shared); do NOT rebuild `a7r3_auto_preload_cn.so` from `persist/port` (that would
    produce the old EXEC loader). Not device-tested this round (binary was tested by donor).

- **UPDATE 2026-12-28 touchfix candidate31 touch optimizations merged (reconstructed, final build).**
  Share package has ONLY `addon_touchfix_candidate31.so` (archived
  `build/addon_touchfix_candidate31.so`, SHA 78753E8F…F16763) + README + persist scripts;
  no `A7R3A-touchfix-work` source/diff. It also lacks SA2/menu-optimized code, so it was
  not used as a drop-in. Reimplemented the README-listed behavior in current source:
  `is_bottom_right_back` now x>=520 (120x50); new `send_menu_back_and_wait()` sends
  MENU 60ms once and polls state/level/cat/page/row (500ms max, never auto-repeat);
  new `a7r3_input_set_menu_touch_swallow()` + `g_menu_touch_swallow` swallows raw touch
  after tap/gesture rings capture it, set/cleared from `a7r3_menu_touch_tick()` when
  `g_cur_setting_view` valid; top tabs (y<65) exempt from the 350ms same-position
  dedupe; input.c orphan-release recovery + 250ms same-position dedupe
  (`g_tap_orphan_pending`); LUT autoscan gated by `cur_cat_now == 7` in
  `tab7_mlt_update_hook`. Existing 一键固化 title hook untouched. **Not byte-identical
  to candidate31** (its selftest/screen-state debug code not copied). NOT device-tested.
  Final `build/addon_lut.so` = `build/addon_touchmerge.so`: **2,327,832 B**, SHA-256
  `556FDB3C4DEA854D87AF40539B46AC874289DDA9C6586D66615946AEC7A67AAE`;
  Core/Release `addon_touchmerge_core.so` 690,096 B; 654 tests OK
  (`build/touchmerge_full_tests2.log`). Docs: `docs/TOUCHFIX-MERGE-20261228.md`.

- **UPDATE 2026-12-28 menu optimization (final build).** `build/addon_lut.so` =
  `build/addon_sa2_opt.so`: **2,324,472 B**, SHA-256
  `38C2F2A5E1EE2CF13C8844DE1E4C7C96D6851861AFCC75F5A219A8AB85359C68`.
  - 文案: SA2「景深合成」→「直驱对焦包围」(subitems 拍摄档位/移焦步幅/停止直驱包围),
    旧「包围对焦设置」→「经典对焦包围」; both descriptions say 只拍不叠图.
  - 结构: default back to **5 pages**. Page4 row0 now classic `&g_sub_fb_root`
    (replaces `&g_p4_nodes[0]`); SA2 direct-drive DOF node moved to page6 via
    `g_p6_ptrs[0] = &g_p4_nodes[0]`, only shown when `/tmp_bt/addon_sa_dof`
    exists (`g_tab7_node.count` 5 or 6). Page5 unchanged.
  - 互斥: grayout hooks + SA setter block classic running; FB_START blocked while
    `a7r3_shoot_assist_is_busy()`; `SA_STOP_ALL` also stops classic FB.
  - Tests: 654 OK (`build/sa2_opt_full_tests2.log`), Core/Release (686,716 B) compile OK.
  - Previous builds kept: `addon_sa2_focus.so` (6-page, `D7D20279…B663C`),
    `addon_sa2.so` (5-page SA2-only, `CCB2DF13…C9E91C`). **NOT device-tested.**

- **UPDATE 2026-12-28 late — old worktree focus bracket merged as PAGE 6 (current final build).**
  `build/addon_lut.so` = `build/addon_sa2_focus.so`: **2,323,724 B**, SHA-256
  `D7D20279884833AEFCD80277DA249E8E1800B2BABCC9E8158A14DE8E405B663C`.
  Copied `a7r3_focus_bracket.c/.h` from `build/addon-label-work`; added
  `PROC_ID_EXT_FB_*` 0x7f6c..0x7f72 / `STR_SYN_FB_*` 0x1d4..0x1f5 / page-6 node
  in `a7r3_native_tab7.c`; `A7R3A_LIFE_FOCUS_BRACKET=1u<<22`, `LIFE_ALL=0x7fffff`;
  default `want_focus=full_features && !/tmp_bt/addon_nofocus`; old `addon_focus`
  gate no longer needed. Focus bracket uses SFX `a7r3_shutter_sfx_get_shot_seq()`
  (new shot counter before SFX mode gate) so default full config now installs the
  SFX hook when focus is on; SFX mode default is now **BOTH** (user request from
  worktree), `A7R3_FB_ENABLE_TOAST=1`, new `local/modules/a7r3_shutter_sfx.h`.
  Weak stubs for focus bracket added (Core/Release build OK). 654 tests OK
  (`build/sa2_focus_full_tests3.log`). Previous 5-page SA2 build kept at
  `build/addon_sa2.so` (`CCB2DF13…C9E91C`). **NOT device-tested; both automatic
  focus-bracket implementations are installed at once — mutual exclusion not yet
  tested on camera.** Docs: `docs/SA2-PORT-20261228.md` addendum.

- **2026-12-28 second round: SA2 five-page port landed in main tree.** Source =
  `langyazhifu/A7R3A-customized` branch `V1.80-SA2-v1.0` @ `e9ed9df` (clone:
  `build/ref-langyazhifu-sa2`). Build `build/addon_lut.so` = `build/addon_sa2.so`
  **2,228,948 B**, SHA-256 `CCB2DF138420840DBA59455CCC48A55303FDEEDF7F373E0AA5ABC77AE6C9E91C`;
  FL4 unchanged `A54701B4…` (SA2 added no kernel ABI). 654 unittest OK
  (`build/sa2_full_tests3.log`), SA2 core host sim 15 groups/230 checks OK
  (`build/test_shoot_assist_core.exe`), full/Core/Release compile with strong
  undefined 0. Docs: `docs/SA2-PORT-20261228.md`. **NOT device-tested**; camera
  offline, no SD write.
  - New modules: `a7r3_shoot_assist.c/.h`, `a7r3_shoot_assist_core.c/.h`,
    `a7r3_config_parse.c/.h`; `a7r3_ev_dial.c/.h` & `a7r3_config.c/.h` now fork
    versions (old config keys for dcal 9-axis/frame_mask/dual_hud re-added).
  - `a7r3_native_tab7.c` = fork 5-page version + our dcal 9-axis re-applied
    (dcal PROC ids moved to 0x7f64..0x7f6b, MAX 0x7f6b; dcal strings 0x2c4..0x2dc).
    Menu: p3 row6 LUT detail, p4 shoot-assist 6 rows, p5 操控与记忆 5 rows.
  - `local/a7r3a_entry.c`: new `A7R3A_LIFE_SHOOT = 1u<<21`, ALL 0x3fffff,
    teardown first = SHOOT → `a7r3_shoot_assist_remove()`. Shoot assist installs
    after tab7 unless `/tmp_bt/addon_nosa`; it owns ev_dial + config (ticks too).
  - `local/a7r3a_stubs.c`: weak stubs for shoot assist/evdial/config new APIs and
    `sa_tb_custom_seconds` (needed by Core/Release). `build.ps1` includes the new
    sources in full build. Previous v2.4.4 addon backed up as
    `build/pre-sa2_addon_v244.so`.
  - Old opt-in gates `addon_evdial` / `addon_config` are no longer the only switch:
    SA2 installs both by default (opt-out `/tmp_bt/addon_nosa`). `addon_nosa`
    gate skips the whole shoot-assist umbrella.

- `build/addon_lut.so` (= `build/addon_v244.so`): **1,987,028 B**, SHA-256
  `56BE0CBD72363DAD0CE3FD70BC55D771D3B0F9CFABCFF15036D71EC57F4721B5`
  (v2.4.4 LUT-detail defaults -7/Auto/0/Type1/0/0/0, bits 0x200; latch also
  cleared on verified restore / explicit detail success). 654 Python tests OK
  (`build/v244_full_tests.log`). Docs: `docs/PORT-V2.4.4-20261228.md`.
- Previous V1.82 addon 1,987,060 B `E793A3DA78A357A4427936BC6DF51AB68B1A690CD7AF8C88A1189F0B01CA4CE2`,
  and old FL4 34,620 B `B8DC9419…`, are backed up in `build/pre-v244/`.
- Core/Release final: `build/addon_core_lutdetail.so` / `build/addon_release.so`:
  586,288 B, SHA-256 `0561C5F2CC391938444D43A8936F17DD057E308D6870132F2839AC00D5FCC229`
- FL4 `build/a7r3_fl4_r3a.ko`: **34,652 B, ABI 3**,
  `A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978`
  (probe 31,040 B `879634964000BB805D034CE009EA388CBA815C9D1830F4C44D9AF06C25F507C8`;
  rebuilt from a copy in `build/fl4-v244/` because sandbox denies writes to `kmod/fl4/build/`).
- Python tests: **303 pass**; full/Core/Release compile; strong undefined 0.
- **First V1.82 device test (2026-12-21 evening)**: cold-booted, loaded ABI3 FL4 + V1.82
  addon (gates grid,dcal,config,evdial). LUT Detail/CS Sharpness, JPEG -7/+7 difference,
  CS +3 baseline save/restore, native page4 + floating 8/7-row UI + MENU keep/cancel,
  autoscan and Fn vertical swipe main path PASSED. Follow-up tests PASSED: dcal upgrade
  (4-page menu, Apple P3 on/off, hue/Rgain/Ggain +30→0, sidebar basic open/adjust/OK/yield)
  and SFX v2.2 in isolated mask 0x77 (preview, electronic TRIG_STATE=0x20102×2+PLAY,
  mechanical mode silent per user; SD WAV not tested). Blue gain and Fn-compare log not
  individually verified.
  Evidence: `docs/DEVICE-SESSION-2026-12-21-V182.md`.
- **After the SFX test the addon was cleanly unloaded** (`SDK_QUIT_LIVE=0`, teardown remainder 0,
  addon control markers cleared). ABI3 FL4 remains in RAM only cleared by cold boot.
  Camera's native Silent Shooting was set ON by the user for the SFX test and addon unload
  does not revert it. No SDK_FAULT. Old ABI2 FL4 was cold-boot-cleared; never `rmmod` ABI3 FL4.
- V1.82 new opt-in gates (default OFF): `/tmp_bt/addon_lutdetail` (LUT Detail;
  also needs FL4 ABI3 + selected LUT), `/tmp_bt/addon_fnswipe` (vertical Fn swipe).
  SFX remains explicit-install-only; its v2.2 hardening is now in the candidate.
- Fn swipe boundary accepted by user: a large downward drag inside Fn can close it via
  R3 vertical rule; `/tmp_bt/addon_fnswipe` is currently removed (default OFF).
- P1 dcal upgrade (V1.82): preserves old 5 axes/VPH backend; adds Hue/RGB gain 4 axes
  (9 total, -30..+30), 1/4-screen calibration sidebar, 4-page dcal menu, new dcal.*
  config keys. Real-device partial pass: 4-page menu, old Apple P3 on/off, hue/R/G gain
  visible and return to zero, sidebar basic operations user-confirmed; blue gain,
  Fn-compare log, side/S1/shortcut not individually verified.
- Previous V1.81 device-tested baseline artifacts are in `build/pre-parallel-20261221/`.

## Verified on real A7R3A (V1.82 first round + previous V1.81 and earlier)

- **LUT**: FL4 MUST load before addon. Then `SDK_LUT_READY=0x10000`,
  six `SDK_LUT_PACK`, `PACKNUM=6`, `PACKSEL=3`, user confirmed LUT works.
  Packs in SD `LUT\`; copied by user from repo `lut/`.
- **V1.82 LUT Detail/CS**: `armed=0` default; gate ON → `ARM/SET`, state
  `01f90002000000` (-7/Manual), +7 → `01070002000000`; user confirmed two JPEGs one
  softer/one clearer; CS baseline `saved_state=03` → raw `00` while active → restored `03`
  on LUT off; removing gate → DISARM, stock state `00000002070000`. `SDK_FAULT=0`
  (apart from one non-SDK breakpoint debug dmesg line at injection, also in donor).
- **EV hold exposure dial**: real A7R3A addresses 0x2c0315/0x2c03d1/0x2c04a9.
  Fn hold + rear dial in P + ISO AUTO visibly works; logs step
  `3→2→1→0→-1→-2→-3→-4`. Conflict with LUT-view shortcut fixed (EV wins).
- **SD config**: gate `addon_config`; CFG file `A7R3EXT\CONFIG.CFG`; save
  `SDK_CFG_SAVE=1`, cold boot load `SDK_CFG_LOAD=0x18/0x1a` proven. PRFILE only;
  no Flash/Backup writes. Debug prints removed from EV in final clean build.
- **Screen calibration**: gate `addon_dcal`; logs show ON/APPLY, LCD/EVF mode
  change, OFF/EQ_STOCK. Visual subjective not quantified.
- **Frame mask drawing now FIXED and visually seen (1:1 semi-transparent)**.
  Authoritative source is `local/modules/a7r3_frame_mask.c` (full local override,
  not `build/src` direct). Important fixes:
  - deleted dangerous `gd0` direct count write (skipped initSprite → OOB).
  - deleted `g_pas_grid_set_size` (0x5447DD) call — it was an area setter, not
    setSize; removal stopped griddraw-only freeze.
  - deleted fm_applied cap / same-ratio early return; re-apply
    set_num→drawLine→setColor every grid update.
  - `fm_draw_lines` args uint32_t preserve float bit patterns.
  - keep native `if (!orig_disp) g_set_disp_state(pas_grid,1)` — WITHOUT this
    mask is invisible (verified). Earlier report advice to omit it was wrong.
  - staged device test: griddraw→+griddraw2→+gd1→+gd2→+gd3 all no freeze/fault;
    after final state write, user saw mask. Last logs:
    `DRAW=0x202801e0` (ratio2 1:1, style0 semi, 640x480),
    `DISP=0x400` (orig_disp=0, line count=4), `FAULT=0`.
  - **To use mask in this test build need gates `grid,griddraw,griddraw2,gd1,gd2,gd3`.**
    These are NOT yet folded into the normal `addon_grid` path; next code task
    before release. Current camera was left loaded with exactly them active.
  - Geometry hardcoded 0,0,640,480. **4:3 currently draws nothing** because
    640x480 is already 4:3. User tried and agreed to leave; fix later using real
    3:2 active area (likely 640x426 at y=27) then retest 1:1/2.35. Only 1:1 semi
    was explicitly seen; logs show other combinations but not individually
    confirmed.
  - Full details: `docs/MASK-LAYOUT-FINDINGS.md` §12, `docs/MASK-ANALYSIS.md`.
- **LCD60**: runtime ID `0x01071489` confirmed via read-only probe (GOT 0x8cbb4c→
  obj+0x406351): High DisplayQuality returns BYTE=2, RC=0 (16 hits); Standard
  0 hits. Experimental `addon_lcd60force` changes 2→1 (FORCED=0x201, 6 hits, no
  fault; no VPH/set_fn), but user saw no smoothness difference. **60fps effect
  not proven**; keep `lcd60probe`/`lcd60force` OFF by default; do not call done.
  See `docs/LCD60-ID-FINDINGS.md`, `docs/LCD60-PROBE-IMPLEMENTATION.md`,
  `local/modules/a7r3_lcd60_probe.c`.
- Still not ported / unresolved: fold mask gates + 4:3 geometry; objective LCD60
  proof; focus bracket, long exposure, native 4:3, live wave, video, WiFi
  aggregation, full playback scope (need more A7R3A RE).
  pb_focus / shutter_sfx / pb_wave remain default-OFF and risky.

## Hard safety rules

1. Never write camera Flash/Backup/startup chain. All runtime writes only /tmp_bt
   or (explicit config) SD CONFIG.CFG. No Backup_write as a persistence route.
2. Default no-gate must skip pb_focus, shutter_sfx, pb_wave. frame_mask now has
   a proven core but is still opt-in/test-gated until gates folded.
3. Never enable `addon_gd0` (dangerous old branch; deleted from local override).
   Never re-add `g_pas_grid_set_size` to mask draw path. Never use `griddraw`
   without the tested fix in `local/modules/a7r3_frame_mask.c`.
4. Never `rmmod a7r3_fl4.ko`; only cold boot clears it.
5. FL4 must load before `.so`, else LUT_READY stays 0 and won't retry.
6. Don't call `r3a_inject.py --status` with huge `/tmp_bt/addon.log`: it cats
   the whole file with 15s timeout and can hang/reset camera. Use
   `build\readonly_cmd.py` + `busybox grep ... | tail`/`tail -c` (bounded).
7. Ordinary camera power switch off/on is soft and may keep RAM; battery out
   ~10s is cold boot clearing RAM. USB reboot via `/bin/busybox reboot -f`
   also clears. SD files persist.
8. Do not overwrite foreign hooks on removal; restore GOT only if still ours.
9. Don't claim success from logs alone: `SDK_MASK_DRAW` alone was false positive
   earlier; need visible confirmation. Same for LCD60 (no visual diff = unproven).

## Editing/build

- `build.ps1` runs merge_port + port_patches then copies `local\modules` and
  `local\core` overrides into `build/src`. Authoritative changes go in `local/*`
  or `tools/port_patches.py`, never only build/src.
- Zig path in local uv cache; set ZIG_EXE, ZIG_GLOBAL_CACHE_DIR=build\zig-full-global,
  ZIG_LOCAL_CACHE_DIR=build\zig-full-local. Full build `build.ps1 -Out build\addon_lut.so`.
- Tests: `python -B -m unittest discover -s tests -p 'test_*.py' -q`.
- PS files must be UTF-8 BOM/CRLF; build.ps1 already preserved.
- The old verbose working memory is in `docs/DEVICE-SESSION-2026-12-21.md` and
  earlier docs (some older sections are historical/superseded by this file).

## Device / driver notes

- Camera last driven in Service Mode 0336 over libusb-win32; host USB enumeration
  after the test round was not rechecked. Verify status before reuse.
  **Zadig must select libusb-win32 (not WinUSB).** `win_usb_driver.py restore`
  removes binding; then rerun Zadig (or auto-bind after cert is trusted).
- First V1.82 session loaded via `host/r3a_inject.py --kmod build/a7r3_fl4_r3a.ko --force`
  then `--so build/addon_lut.so --force` with `A7R3A_GATES=grid,dcal,config,evdial`.
  No LCD60/gd0. The host addon deploy script timed out in its final tail of addon.log,
  but bounded read later confirmed SDK_INSTALL_COMPLETE; do not blind-redeploy.
- Device test outputs are in `build/device_v182_*.log` and the session report above.
- Persistence R0 recon (2026-12-21 late): `/etc` is nflasha10 vfat rw; current camera has
  NO `/etc/ld.so.preload` or `/etc/A7R3PRE.SO`; no A7R3A nflasha backup/write tool in repo.
  R3 persistent-entry cannot be copied (R3-only offsets, no update hash/rollback). Any
  persistence means writing nflasha10; don't attempt without R1 full backup and explicit
  user authorization. See PERSISTENCE-FEASIBILITY.md.
- Persistence R1 **offline tooling done, no camera run yet**: `tools/nf10_backup_a7r3a.py`,
  `tools/nf10_dump.c`, 50 new tests (353 total OK), helper 5648 B readonly ELF pinned
  SHA-256 `89777f5c…475420`; independent review after P1 fixes: approved for user to
  authorize read-only `--smoke-a7r3a --confirm-a7r3a` (blocks 0/3071), then `--backup`.
  `/tmp_bt` confirmed tmpfs mounted at 22:56; tool is Senser-only/refuses MSC. No helper
  uploaded to camera and no nflasha10 backup yet. Restore-write channel + A7R3A loader
  are still unimplemented.
- **Persistence R1 read-only smoke PASSED** (user approved via confirmation card):
  `build/device_persist_smoke.log`, rc0; blocks 0/3071 CRC/SHA verified, device md5
  before==after `1be0def6207bbc0273ed9311d5ef9dae`, helper removed rc0, camera still alive,
  no reboot (uptime continuous), no `/etc/ld.so.preload` written. Full 12MiB backup was
  **NOT run**: user said “暂停，明天再跑” (2026-12-21 23:05). Goal paused; resume then
  ask approval for `--backup NEW_DIR --confirm-a7r3a` (expect 10–60 min, keep connected).
- **2026-12-22: user restored (“继续吧，记得不要碰 nflashb0 和分区表避免变砖”), full
  read-only backup also PASSED**: `build/persist-backup/R1-20261222-1743/`.
  Image 12,582,912 B, md5 `1be0def6207bbc0273ed9311d5ef9dae` (before==after),
  SHA-256 `e56aceaca72029ded167380e818e89c9d53ff31e78bc604b09c1cd43b2622ab7`;
  primary+secondary both `--verify` rc0; logs `build/device_persist_fullbackup*.log`.
  Only `/dev/nflasha10` read; **never open/read/write nflashaB0/B1/partition table**.
  No persistent write yet. Backups still only on local disk → need offline copy.
- **User chose target mode = fully automatic boot loading** (2026-12-22, confirmation card).
  No flash write yet; next offline work is A7R3A-specific auto preload loader prototype
  with SD disable path/crash-loop guard and SD self-loading FL4. Manual USB marker not final.
- **Auto-loader offline prototype + independent review done (2026-12-22)**:
  `docs/A7R3A-AUTOLOADER-DESIGN.md`, `persist/**`, `tests/test_persist_loader.py`
  (60 new; full suite **413 OK**). Pure C state machine / manifests / SHA / A-B / TRYING
  crash breaker / host sim; only compile-only preload skeleton (worker stubs ENOSYS).
  Two independent reviews ended: useful offline basis but **NOT safe for camera yet**.
  Missing: real Fsys SD read/write+fsync, real init_module FL4 self-load, pthread timing,
  ld.so.preload support, actual health check/rollback. No ARM artifact run; no flash write.
- **Hardware-port offline prototype + 2 reviews (2026-12-22 evening)**: `persist/port/**`,
  36 new port tests; full **449 OK**. First review found P0s: old enumeration touched B (which
  `device_lut_path_check.log` proves is nflash: `LUT_DRIVES=0x3`, B `SKIP_NFLASH=0x42`),
  fopen NULL ambiguity, false OK (no addon_arm), staging symlink. Fixed port now queries
  bit0 only → **A 盘 only, never B..Z**; PRFILE fsfirst/fsnext existence; creates addon_arm
  and health requires SDK_INSTALL_COMPLETE/ABI3/no SDK_FAULT; unlink+O_EXCL staging.
  Re-review: **may do a separately user-approved read-only A-drive probe** to confirm
  fs_type, PF letter, fsfirst codes, unlock convention; **still not allowed to upload/run
  this DSO, write SD, init_module or dlopen**. FAT/CTX compile gates default closed.
  Current DSO 98,764 B sha 7b4cf63a…aa8b8. No ARM artifact executed, no flash writes.
- **Read-only A-drive contract probe ready (not run, 2026-12-22 ~19:35)**: `persist/probe/**`;
  tests probe 41 + dso 21; full **513 OK**. Artifacts: `a7r3_fsys_probe.elf` 21,840 B
  sha `0d1a1146…6b837a` (expected MAPS_FSYS=ABSENT from BusyBox new process),
  `a7r3_fsys_probe.so` 20,528 B sha `97eb2a91…6135be` (must run inside im.elf).
  Independent review after P0/P1 fixes: standalone ELF and DSO runner may be separately
  user-approved for ONE run. DSO runner `run_dso_probe.py --confirm-a7r3a-dso-probe`
  uses low-level remote_dlopen, writes only RAM/tmpfs, no FL4/addon, no SD write.
  im.elf fd1 was read-only found `/dev/console`, so DSO writes its output to fixed
  `/tmp_bt/a7r3_fsys_probe_result.txt` after unlock (strict tmpfs check inside DSO and
  runner; runner reads then finally cleans); standalone keeps stdout.
  Risks: DSO no dlclose remains until cold boot; no-id failure can leave lock unresolved
  and writes result while holding it; failure → stop, cold boot; captured flag means file
  exists, not full PROBE_RESULT. Port P1 log freshness fixed (DSO99,076 B sha9105…33cfc;
  port tests38). **Not approved/not run yet; no camera-side action this round.**
- **Probe attempt FAILED (2026-12-22 19:34) — DO NOT RETRY same boot:** user approved DSO
  single run. First invocation stopped locally at PID gate (R3 expected158 vs A7R3A pid155;
  no upload). After runner `force=True` (keeps single pid+comm), real DSO injection gave
  **DL_RC_25**; finally cleaned tmpfs; no result file/no addon_ram_3 mapping; same pid155,
  uptime continuous, old addon_ram/_2 maps still there, no new dmesg fault. Root cause
  diagnosed: runner used deploy_ram R3 default libdl dlopen0xBC9/dlerror0xE05 instead of
  A7R3A 0xBB1/0xDED → stub jumped +0x18 into dlopen. No SD/Flash write; helper suppressed
  signal and registers restored, but same-boot loader state may be perturbed → **cold boot
  required before anything else; no retry until user re-approves after cold boot.**
  Runner fixed offline: explicit resolve/validate A7R3A offsets, address transcript,
  regression tests; dso tests23 probe41 full **515 OK**. DSO bytes unchanged sha97eb…35be.
  Logs `build/device_persist_probe_run2.log`, `a7r3_dso_probe_run_20261222T113405Z.log`,
  `device_persist_probe_postmortem*.log`. Goal remains active.
- **Probe retry SUCCEEDED after authorized USB cold boot (2026-12-22 19:42):** uptime reset,
  no FL4/old maps; mounted `/tmp_bt` tmpfs (dir existed), ran fixed runner once rc0.
  Real A-drive contract: Fsys base 0x04725000, mount mask0x3, get_drv A rc0 drv
  0x047d3d18, name `/dev/mmcb` prefix mmc, **fs_type=0x03**, **PF char='E'**,
  ctx=0x0479a688 nonnull, state ptr0x047a1878 state0x10000 busy0, cache0x45 writable,
  get_mutex rc3, unlock rc0. `fsfirst` with literal `A:\...` returned 0x80000086
  (COUNT0) — wrong prefix (real paths must use E:\), so exists/missing semantics still
  unverified. Result file 1907 chars captured via stdout independent tmpfs channel; DSO
  handle 0x002788f0, no dlclose so DSO remains until next cold boot. Cleanup done;
  no SD/Flash writes. Logs `build/device_persist_probe_run3.log`,
  `a7r3_dso_probe_run_20261222T114204Z.log`. Port updated offline: FAT gate default0x03,
  A→PF 'E' only, paths E:\; tests port39/full516; DSO108,928 B sha e042…4bed; ctx gate
  still0, fsfirst E-prefix probe still required before positive autoload.
- **E-prefix PRFILE probe PASSED (user approved cold-boot + one run, 2026-12-22 19:49)**:
  new DSO20612 sha001329ea…252870 / ELF21920 d1a109d8…2b6291; tests probe43+dso23/full518.
  fsfirst rc0=found (A7R3EXT lists CONFIG.CFG), fsnext rc0=next then rc2=end/not-found;
  PERSIST dir absent rc2. get_mutex3/unlock0; only A get_drv; no setctx, no SD write.
  Result/file cleaned; DSO mapped until next cold boot. Closed PRFILE return-code unknown;
  still unverified: pf2_fopen("w")/fwrite/fsync/mkdir/durability, ctx restore semantics.
  No persistent write yet; next step is offline prepare + ask approval for SD-only write test
  to A7R3EXT\PERSIST (not Flash). Logs build/device_persist_eprobe_run.log.
- **SD-only write test PASSED (user approved cold-boot + one run, 2026-12-22 20:03)**:
  write DSO28,856 sha b28b8a2d…8b79ba, rc0. On A PF E/fs0x03: created SD
  `A7R3EXT\PERSIST` via mkdir rc0; proved `R1_WRITE.TXT` absent then fopen w,
  4×fwrite32 ret32, fsync0, close0, reopen fread128 byte-match, directory lists file,
  unlock0, WRITE_RESULT=OK/UNLOCK_OK=1/COMPLETE. 128B sha85198858…10d5. Only SD write,
  no Flash/B0/partition, no FL4/addon/init_module. set_ctx(ctx) called and NOT restored;
  DSO stays mapped to cold boot. File deliberately left. Next: user approval for cold boot
  + read-only verify that file persists (verify DSO24,236 sha bd58a394…f5a6b7), then still
  must implement/prove actual STATE writes + loader activation.
- **SD persistence verify PASSED (user approved cold boot + one read-only verify, 20:05)**:
  uptime reset; verify DSO rc0; R1_WRITE.TXT present after cold boot, exact fsfirst0,
  fread128 match, VERIFY_RESULT=OK, UNLOCK_OK=1, COMPLETE. So ordinary cold reboot keeps
  the created PERSIST test file. Not a hard power-loss guarantee. Verify DSO still mapped
  until next cold boot. No Flash/etc write; FL4/addon not loaded. Still pending:
  producing actual 96B STATE.BIN with truncate/rewrite, cleanup test file, ctx restore,
  real init_module from im.elf, actual loader install/rollback and nflash write approval.
- **ARMED early-stop smoke PASSED (2026-12-22 ~20:28)** after one approved run with old
  ARMED DSO sha bcd42b…9c9f15: DSO mapped; worker_started=1, g_inited=1,
  boot.attempt_started=1, selected=1/fs03/PF E; memory verified. Marker appeared after
  ~120s: `ARMED_RC=5` = NOOP_NO_VALID_SLOT (SD had only R1_WRITE.TXT, no STATE/SLOT).
  Runner polled only 5s → falsely reported rc1; no retry. No FL4/dlopen/STATE writes
  occurred. `/proc/mounts` only1450B so cap not cause. Current ARMED DSO remains mapped
  until next cold boot. Need fix runner wait (>=180s) before any full-layout ARMED test.
  Later candidate build fixed link sysroot libs+DT_DEBUG: new pins armed
  420c39d6…b8959 / unarmed 763f2198…d4ba0; not run yet. No /etc/nflasha writes.
- **First full-chain ARMED RAM run FAILED at FL4 load (2026-12-22 20:54):** user copied
  SLOT_A.MF/PLUGIN_A.SO/FL4_A.KO into SD PERSIST (read-only E probe confirmed 4 entries),
  approved one cold-boot + run. ARMED DSO pin420c… ran, marker `ARMED_RC=10` = FAIL_FL4.
  Camera alive/no FL4 in /proc/modules/no addon.log/staging; `/tmp_bt` cleaned, no dlopen.
  CapEff/CapPrm/Bnd ffffffff for im.elf and shell, modules_disabled0; dmesg only known
  remote-dlopen BKPT debug exception at 0x10d22034, no module error logs. Policy had
  already written+read SD 96B STATE.BIN=TRYING before load_fl4 → **SD now sticky TRYING**;
  no retry without clearing state. Root cause unknown; need persist init_module rc/trace.
  **Do not retry same boot; camera needs cold boot. SD has valid 3-file slot + STATE TRYING.**
  No Flash//etc writes/loader install. Log build/device_persist_fullarmed_run.log.
- **FULL-CHAIN ARMED RAM TEST PASSED (2026-12-22 21:12)!** User said “你直接帮我进行所有操作”
  after we found root cause: init_module(128) uargs was NULL → strndup_user EFAULT. Fixed to
  static empty string; kept FL4 trace. We cold booted, ran `run_sd_state_reset_probe` rc0
  (pf2_remove STATE.BIN only; confirms removed), cold booted again, ran fixed ARMED DSO
  pin **07a5cfc3…ee97a4** (123,124B) once. Marker: **ARMED_RC=0, FL4_STEP=8, FL4_RC=0,
  FL4_AUX=1**. After: /proc/modules a7r3_fl4 loaded; addon staged/7 maps; addon.log
  INSTALL_MASK=0x7f, FULL_DEFAULT=1, LUT_ABI=3, LUT_READY=0x10000, INSTALL_COMPLETE,
  no SDK_FAULT; detail armed=0. Addon currently loaded in RAM; SD STATE now OK.
  No grid/dcal/config/evdial gates created by loader (only addon_arm), so optional gates OFF.
  **IMPORTANT**: test had host manually mount `/tmp_bt` tmpfs; cold boot normally leaves the
  dir unmounted. Direct `/etc/ld.so.preload` install without loader self-mount would pass
  FL4 then fail at dlopen staging (`FAIL_DLOPEN`) and stick TRYING. Before any flash install,
  add/ review a loader `ensure /tmp_bt tmpfs` step (mount only pre-existing directory), rebuild,
  retest. So full-chain-to-OK is proven only after host mounts tmpfs; not yet unattended boot.
  Still NO `/etc/ld.so.preload`, NO nflasha10 loader install (only SD STATE writes).
  Next and final risk step: write ARMED DSO to nflasha10 `/etc/A7R3PRE.SO` + tiny
  `/etc/ld.so.preload`, requiring explicit user approval for nflash write; existing backup
  and rollback. Logs build/device_persist_fullarmed_retry2_run.log.
- **`/etc/ld.so.preload` route FAILED to reach im.elf; rolled back (2026-12-22 21:19–21:25).**
  User approved staged nflash write. `host/install_preload_a7r3a.py` wrote verified
  unarmed DSO `/etc/A7R3PRE.SO` (sha d544…, 125460B) + `/etc/ld.so.preload` on nflasha10.
  Cold boot: camera healthy, no FL4, no /tmp_bt mount; **im.elf maps had 0 A7R3PRE** while
  new shell `/proc/self/maps` had 7 A7R3PRE mappings. So preload applies to later dynamic
  processes but im.elf already started before /etc available — R3 preload-into-im.elf route
  does not work on A7R3A. We immediately rm'd both files + sync; verified absent. No
  persistent preload remains. Some already-running shell process may retain unarmed mapping
  until exit/reboot. nflasha10 otherwise modified only by creating/removing those files;
  full backup exists. Need another trigger vector (early loader before im.elf / later
  injected by resident process); none proven. Do NOT claim persistent automation works.
  Docs PERSISTENCE §19. Logs build/device_persist_preload_{install,coldboot,boot_check,visibility,rollback}.log.
- **(2026-12-22 round18) trigger dead-end confirmed:** im.elf is ordinary
  -r-xr-xr-x, uid0, auxv AT_SECURE(23)=0 (same as shell), so ignored preload is not a
  secure-exec effect; its mountinfo /etc matches shell. After rollback, scanning all
  /proc/*/maps found only the current service ash still holding the old unarmed mapping;
  no long-lived post-/etc automatic process retained it. Therefore `/etc/ld.so.preload`
  has no auto-im.elf path nor a known resident carrier. Docs top status updated.
- **MAJOR CORRECTION from R3 reference (2026-12-22 evening):** R3 repo main only has manual
  EXEC plugin; actual persistent-entry docs/loader are on remote branch
  `origin/feat/persistent-entry-flash` (copies in build/r3-persistent-entry/). R3 docs:
  /etc/ld.so.preload constructor (comm=im.elf only) starts poller patching viewUnified2
  CertificationLogo vtable so EXEC calls loader_trigger→reads SD PLUGIN.SO→dlopen; **not
  boot-autoload plugin; pressing EXEC is the trigger**. They require a **true cold boot**
  and warn if nflasha5 WBI header is valid, warm boot skips ld.so.preload. A7R3A read-only
  check: cmdline warm.mode=2; /proc/ssboot/state=snapshot/mode=optimize;
  /proc/udm/upm_bootmode=NORM; nflasha5 first64B starts ASCII WBI1 (md5 0cdc2134…97fe5).
  **So our earlier `/bin/busybox reboot -f` was likely a warm snapshot restore; im.elf old
  memory did not load new preload while new shells did. Previous “im.elf starts before
  /etc” conclusion is unproven/likely wrong.** Need safely invalidate WBI snapshot (R3 used
  official /proc image_drop which isn't present; /proc/ssboot/region/remove exists but
  semantics unknown), then true cold boot/retest preload. Do NOT raw-write nflasha5; only
  nflasha10 backup exists, nflasha5 not backed. No persistent preload currently installed
  (rolled back). This is the promising next path; goal resumed, not blocked.
- **BREAKTHROUGH — WBI drop → true cold boot → unarmed preload loads into im.elf (2026-12-22 late):**
  user approved `image_drop + true cold boot`. `/sys/power/image_mode=2` and
  `/sys/power/image_drop` exist. `echo 1 > /sys/power/image_drop` printed `dropped wbi`, nflasha5
  first4B WBI1→00000000, hdr64 md5 3b5d3c7d…e2e58. After `/bin/busybox reboot -f`: uptime reset,
  im.elf PID155→148, /proc/ssboot/state=idle, header zeros, dmesg no liro resume; fresh cold boot
  confirmed. Then re-mounted /tmp_bt only for upload and reinstalled unarmed preload via
  host/install_preload_a7r3a.py (same earlier approved pin d544…125460B, /etc files currently
  present). Rebooted again: state idle, im.elf PID148 maps has **7 A7R3PRE.SO mappings**!
  So `/etc/ld.so.preload` route is now PROVEN on A7R3A with true cold boot; prior failure was
  solely WBI warm snapshot. Current preload is UNARMED, so no SD/FL4/dlopen action. SD still valid
  slot+STATE OK. Next: request user approval to replace `/etc/A7R3PRE.SO` with latest ARMED DSO
  pin fdc64029…6164e (128,084B incl ensure_tmp_bt self-mount; not yet device-run; previous successful
  ARM was pin07a5 without ensure with host-mounted tmpfs), then true cold boot and observe automatic
  full chain. **nflasha5 snapshot was invalidated by approved official image_drop; no full nflasha5
  backup (only first64B original evidence); do NOT raw write nflasha5.** Docs §20-21 and logs
  device_persist_{image_drop,truecold_reboot,truecold_verify,preload2_mount,preload2_install,preload2_reboot}.log.
- **🎉 TRUE-COLD AUTOMATIC FULL CHAIN SUCCEEDED (2026-12-22 21:52)**: after unarmed verified,
  user approved ARMED replace. First ARMED fdc640 true-cold run yielded g_smoke_last_rc=3:
  worker ran but fixed20s init failed (libs not yet mapped); at uptime331s libraries were
  mapped. Offline wait_init() added: poll /proc/self/maps every200ms until libInfraFsys +
  libdl mapped, retry init up to~360s; timeout rc3 with no ensure/SD/init_module; diagnostics
  g_init_diag. New pins: ARMED **0f9c6476…ea43ee** (130,776B), unarmed 8805650f…ba1008;
  port47/full569 OK. User approved second atomic /etc/A7R3PRE.SO replacement (host
  replace_preload_armed_a7r3a.py updated old_md5=0ef962…), true cold boot with WBI zero.
  At uptime~90s: /proc/modules has a7r3_fl4; /proc/mounts has `tmpfs /tmp_bt` **mounted by
  loader itself (host never mounted)**; im.elf PID149. Marker: **ARMED_RC=0, FL4_STEP=8,
  FL4_RC=0, FL4_AUX=1, TMPFS_STEP=6, TMPFS_RC=6? no RC=0**; addon.log SDK_INSTALL_MASK=0x7f,
  FULL_DEFAULT=1, LUT_ABI=3, LUT_READY=0x10000, INSTALL_COMPLETE, no SDK_FAULT; /proc/149/maps
  7 staged addon maps. Thus **persistent /etc preload auto-loads FL4+addon from SD after true
  cold boot, no host dlopen, no host tmpfs mount**. Current /etc has ARMED pin0f9c and
  ld.so.preload; nflasha5 WBI header zero (approved image_drop); nflasha10 /etc backed up.
  Still untested: repeatability across subsequent normal boots / whether WBI snapshot is
  regenerated, SD DISABLE bypass, A/B update/rollback in real auto flow, failure self-stop.
  Logs build/device_persist_armedv3_{mount,replace,reboot,progress1,successcheck}.log; docs §22.
- **Repeat-boot observation (round20):** after first auto success uptime190 WBI still idle/zero.
  A host `/bin/busybox reboot -f` led after ~100s to USB **054C:0994** (Sony USB Charger/HID),
  Service Terminal unavailable; user saw **black screen** and manually power-cycled. Do NOT
  claim `reboot -f` repeat works; cause unresolved (possible forced-reboot with FL4/addon loaded
  or loader second-start issue). No writes done in black state. After user manual restart:
  uptime35 FL4 loaded + /tmp_bt auto mounted, PID149; ~70s marker ARMED_RC=0/FL4_STEP=8/
  TMPFS_STEP=6 and addon log COMPLETE/LUT_READY. **Second auto full chain via user power cycle
  succeeded**; use user power cycle for future cold-boot tests, avoid host reboot -f after
  success until diagnosed. Next: SD DISABLE bypass marker test, then A/B update/rollback.
  Current addon/FL4 active in RAM; /etc ARMED installed; WBI header remained zero/idle.
- **Round21 SD DISABLE bypass PASSED + repeat clarified:** `/bin/busybox reboot -f` followed by
  reconnecting within ~18–22s kept camera awake and auto-load succeeded again (FL4+tmpfs at
  uptime39, marker rc0 at~74s); previous black screen after100s idle was most likely camera
  auto power-off, not loader. New `run_sd_disable_probe.py` DSO sha ccadb242…843909, 24,288B
  (592 tests OK): set only E:\A7R3EXT\PERSIST\DISABLE (1 byte) → SET_RESULT=OK. Reboot with
  early reconnect → marker **ARMED_RC=1 (NOOP_DISABLED), TMPFS_STEP=6, TMPFS_RC=0**, no
  a7r3_fl4, addon map0, no addon.log. clear probe (pf2_remove) → CLEAR_RESULT=OK. Reboot
  after clear → FL4+tmpfs at uptime39, then **ARMED_RC=0/FL4_STEP=8/TMPFS_STEP=6**,
  addon COMPLETE/LUT_READY, map7. So disable bypass works and clears to restore loading.
  Current: SD no DISABLE, STATE OK, addon/FL4 running in RAM; /etc ARMED pinned 0f9c; WBI
  idle/header zero. Logs build/device_persist_disable_* and disabled_cleared_*; docs §22.2.
  Still untested on device: A/B update/rollback (offline tests exist), optional EXEC gating.
- **Round22 UPDATE path PASSED on device (manifest seq2 only, same payload):**
  new `run_sd_slot_update_probe.py` DSO sha6af40090…53b6, 30,168B; 616 tests OK. Generated
  `build/persist-update-A2/A7R3EXT/PERSIST/SLOT_A.MF` 160B sha bf072cf0…b2a8 digest
  32654ac1…d2f1. Update probe first byte-checked old seq1 manifest then wrote new seq2
  (5×32B+fsync+readback byte-exact), UPDATE_RESULT=OK; only SLOT_A.MF changed. Reboot with
  early reconnect: FL4+tmpfs at uptime39, marker at uptime97 ARMED_RC=0/FL4_STEP=8/
  TMPFS_STEP=6, addon COMPLETE/LUT_READY/map7; read-only STATE probe gave STATE_SEQ=2,
  STATE_SLOT=A, STATE_CODE=OK, STATE_DIGEST_OK=1 (32654ac1…). So new manifest accepted and
  STATE rewritten to seq2. **This is manifest sequence update with identical plugin/FL4
  bytes, not a changed payload binary.** Logs build/device_persist_slot_update_run.log,
  device_persist_update_{reboot,check1,check2,verify_state}.log; docs §22.3. Current SD
  SLOT_A.MF = seq2, STATE OK seq2. Need reverse seq2→seq1 probe for real rollback test
  (agent preparing; not yet done). Current addon/FL4 loaded via ARMED after update success.
- **Round22 ROLLBACK PASSED:** update probe later rebuilt (same file
  `a7r3_sd_slot_update_probe.so`, 30,824B, sha **82af80cb…cfd47b**, 623 tests OK) adding
  rollback/read1 modes. `--rollback-to-seq1 --confirm-a7r3a-slot-rollback`: old seq2 manifest
  byte-checked, 5×32B wrote seq1/fsync/readback OK → ROLLBACK_RESULT=OK. Reboot with early
  reconnect: a7r3_fl4+tmpfs at uptime39; uptime107 marker ARMED_RC=0/FL4_STEP=8/TMPFS_STEP=6;
  read-only state `--verify-state --expect-seq1` rc0: STATE_SEQ=1, STATE_SLOT=A,
  STATE_CODE=OK, STATE_DIGEST_OK=1, digest3625e98d…. Current SD back to seq1 manifest and
  original payload, STATE OK seq1; /etc ARMED pin0f9c installed; addon/FL4 running.
  **All main objective capabilities now verified on device: true-cold auto-load,
  DISABLE bypass, manifest update (seq1→2), rollback (seq2→1).** Limits: update didn't change
  plugin/FL4 payload bytes; long-term stability/power-loss durability untested; optional EXEC
  trigger not implemented; independent formal review of last incremental wait_init etc not
  separately done (tests only) — be honest if marking goal complete. Logs
  build/device_persist_slot_rollback_run.log, device_persist_rollback_{reboot,check1,verify_state}.log;
  docs §22.4.
- **Battery-pull boot: automatic load DID complete, but takes time (~2–3min)** (user reported
  no extension menu initially). Read-only at uptime117: state idle, WBI header zeros,
  /etc ARMED md5 3113…, FL4 loaded, /tmp_bt auto mounted, addon.log INSTALL_COMPLETE/
  LUT_READY0x10000, map7, but marker missing. After ~35s more (uptime180) marker =
  ARMED_RC=0/FL4_STEP=8/FL4_RC=0/FL4_AUX=1/TMPFS_STEP=6/TMPFS_RC=0. So physical battery pull
  is true cold boot and loader succeeds; user likely looked before job completed or while
  host forced Service Mode. Advise wait ~3min then MENU; avoid repeated battery pulls.
  Logs build/device_persist_battery_diag{1,2,3}.log; docs §22.5.
- **Speed optimization deployed & measured (user asked shorten wait):** old wait_init diag
  attempts=rounds=299 flags3; new ARMED pin **4c1f0711…e23ba7d**, 144,912B (unarmed
  88287ced…3423), 623 tests. Changes: constructor pre-wait 20000→1000ms via compile macro;
  wait_init still200ms/360s; grace30 unchanged; added uptime/timing diagnostics and
  init fail detail. Replaced `/etc/A7R3PRE.SO` via host/replace_preload_armed_a7r3a.py
  (oldmd5 updated3113…; newmd5 a9dc25a7a3c4b899d73488e04a982e73), then reboot with polling.
  **Wall from reboot to marker≈52s; actual marker lines: uptime49.74, ARMED_RC=0,
  FL4_STEP=8, TMPFS_STEP=6, INIT_START_CS=201 (2.01s), INIT_READY_CS=1763 (17.63s),
  INIT_MS=15620, INIT_ATTEMPTS=51, INIT_ROUNDS=51, TOTAL_MS=46980 (~47s).** Old version at
  uptime117 not complete on battery boot. Current /etc is new ARMED; addon/FL4 auto loaded,
  SD seq1 STATE OK. Logs build/device_persist_speed_{replace,reboot}.log and progress_last;
  docs §22.6. Further reduction only grace30 (not changed; needs risk assessment).
- **Round-speed2: adaptive grace 30s→3s stable + light wait; actual ~21–23s, still >10s**
  (user asked <10s). New ARMED pin **f5a29b05…4c136e** (148,416B), unarmed c0ed5d4e…cc01;
  624 tests OK; replaced `/etc/A7R3PRE.SO` (oldmd5 a9dc…→newmd5 30c30d0f…).
  Changes: wait_init on detail10 (get_mount_drives no A) after first full init failure enters
  light_mode polling only get_mount_drives at100ms until A bit; keeps last failure detail on
  success. Real-boot grace polls strict health at200ms and accepts after **3s continuous
  healthy**, max30s; final health_check unchanged. Safety tradeoff documented.
  First boot after replace gave **ARMED_RC=6**: STATE was already TRYING (read-only probe
  confirmed STATE_CODE=TRYING seq1 digest OK). Used existing state-reset probe delete
  STATE.BIN only (reset OK), then clean reboot succeeded. Origin of that TRYING not fully
  proven (possible interruption of previous experiment/grace); sticky refusal worked, no
  auto-retry. After clean boot: wall23s to marker, uptime20.57s; **ARMED_RC=0, FL4_STEP=8,
  TMPFS_STEP=6, INIT_START_CS=201, INIT_READY_CS=1289 (12.89s), INIT_MS=10880,
  INIT_ATTEMPTS=3, INIT_ROUNDS=54, INIT_LIGHT_CHECKS=53, TOTAL_MS=16980**; read-only state
  verify STATE_SEQ=1/STATE_CODE=OK. At success `last_init_fail_detail=10` (before success
  get_mount_drives lacked A bit), so main remaining wait is OS/Fsys SD readiness ~12.9s
  absolute; 10s target would need risky bypass of early readiness; not achieved/recommended.
  Current /etc f5a2 pin; SD clean seq1 STATE OK; addon/FL4 loaded; WBI zero. Logs
  build/device_persist_speed2* ; docs §22.7. After this user intervention no explicit
  re-approval for further speed changes/risky boot order; goal previously marked complete.
- **User: no menu after >1min; actual no-USB readiness delayed to 130s. Experimental early
  get_drv installed with approval:** latest f5a2 boot (user) marker eventually rc0, but
  INIT_READY_CS=13034/INIT_MS=128340/TOTAL_MS=134610 (light_checks477), so `get_mount_drives`
  A bit can appear at~130s unattended; previous 20s was biased by early frequent USB Service
  Mode connection. User approved experimental boot with pin **9b4eb1de…e1206** 154,092B md5
  d43c… (previous f5a2 backup build/persist-loader/pin-f5a29b05-backup-20261222/).
  Experimental change: after detail10 full-init failure, light poll every1/5/9/13… attempts
  direct `get_drv("A:\\")` only A with full mmc/FAT/PF/ctx/state/mutex/unlock validation;
  success becomes early_get_drv_ok (no mask wait); other policy unchanged; backoff 250/500/1000ms.
  Measured experimental boot: wall35s, uptime32.42s, **ARMED_RC=0, INIT_ATTEMPTS=2,
  ROUNDS=74,LIGHT_CHECKS=73, EARLY_GET_DRV_ATTEMPTS=4, EARLY_GET_DRV_OK=1,
  EARLY_GET_DRV_CS=2510 (25.10s), INIT_READY_CS=2510, INIT_MS=23130, TOTAL_MS=29450**;
  state probe STATE_SEQ1=OK. So early get_drv bypassed 130s mask wait but still ~29.5s,
  not 10s. Current /etc experimental pin9b4e; addon/FL4 good. Logs device_persist_earlydrv_*;
  docs §22.8.
- **Experimental pin battery-pull retest: still slow (~165s) (2026-12-22 23:05).** User
  pulled battery, no menu at 1–2min. Read-only at uptime167: WBI idle, PID149, marker final
  ARMED_RC=0, FL4_STEP=8, TMPFS_STEP=6; INIT_START_CS=200, INIT_ROUNDS=562,
  LIGHT_CHECKS=561, EARLY_GET_DRV_ATTEMPTS=4, EARLY_GET_DRV_OK=1, EARLY_GET_DRV_CS=16054
  (160.54s), INIT_MS=158540, TOTAL_MS=164860 (164.86s). At uptime184 addon COMPLETE,
  LUT_READY0x10000, map7. So early get_drv did NOT help this boot (worse than130s mask wait);
  readiness varies ~13–160s. No reliable sub-10s path yet; don't claim speed reliable.
  Current experimental pin still installed; addon/FL4 now active, STATE likely OK.
  Logs build/device_persist_earlydrv_usercheck{1,2,3}.log; docs §22.9.
- Test helper scripts in build/ are uncommitted. No git commit made.
- All earlier agent reports are in docs; no background subagents remain.
- User-facing operations manual written (Chinese): `docs/A7R3A-PERSIST-OPERATIONS.md`
  covers daily boot/wait, SD DISABLE/enable, SD slot update/backup/rollback, sticky STATE
  recovery, removing /etc preload, and USB manual injection fallback (with DISABLE first to
  avoid double load). Explicitly labels untested payload B-slot switching and timing limits.
