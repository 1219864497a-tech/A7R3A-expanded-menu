# Minimal SD STATE.BIN reset probe (OFFLINE, NOT RUN ON CAMERA)

**Status: offline code/tests complete; no camera/USB/ARM execution.
Requires the user's explicit go-ahead (the lead has a direct user message, but
the operator must still use the strict confirmation flag below).**

Scope is intentionally minimal: after the user's authorized retry, the SD
`STATE.BIN=TRYING` left by the failed ARMED attempt must be cleared **only**.
This probe deletes **one fixed file**:

`E:\A7R3EXT\PERSIST\STATE.BIN`

It never touches manifests (`SLOT_A.MF`/`SLOT_B.MF`), plugin (`PLUGIN_A.SO`),
`FL4_A.KO`, `R1_WRITE.TXT`, the PERSIST directory, or any other SD path.  It
does not write Flash/nflashaB0/B1/partition table, does not load FL4/addon,
does not call init_module; no SD writes other than this one removal.

## Artifacts (`python -B persist/probe/build_sd_state_reset_probe.py`)

| artifact | size | sha256 |
|---|---:|---|
| `build/persist-loader/a7r3_sd_state_reset_probe.so` | **19,532 B** | `34beedcad37bb654dcadcf9432cb20abcd7ab731e094e3216a4d999a8b16206c` |

- Source `persist/probe/a7r3_sd_state_reset_probe.c` (sha256
  `46671e4120532992693cf39ff7b39e0f2a391bf4afb0fe5e4fd6b608b25eb413`); build report
  `build/persist-loader/a7r3_sd_state_reset_probe_build.json`.
- Host simulator `persist/probe/a7r3_sd_state_reset_hostsim.c` (tests only).
- Builder `persist/probe/build_sd_state_reset_probe.py`.
- Runner `persist/probe/run_sd_state_reset_probe.py` (reuses
  `run_dso_probe.inject_dso_once`: A7R3A offsets, Senser-only, strict tmpfs,
  fixed result readback, RAM-only cleanup).
- Tests `tests/test_persist_sd_state_reset_probe.py` (**18 offline tests**).

## pf2_remove evidence (do not guess)

From `build/fw_r3a/libInfraFsys.so` (A7R3A fw1.00), `.dynsym`:

- `pf2_remove` `st_value = 0x0002d0d9`, size 76, **low Thumb bit = 1**.
  This is already a callable Thumb pointer, exactly like every `pf2_*`/Fsys
  constant used by the proven `a7r3_config.c` (`pf2_mkdir=0x2cf71`,
  `pf2_fopen=0x2cb85`, `pf2_fwrite=0x2cd75`, ... all odd).
- Runtime pointer = `fsys_base + 0x0002d0d9` (Thumb bit preserved; same
  pattern as existing resolved Fsys functions and `r3a_inject` Thumb offsets).
- Disassembly at `st_value & ~1 = 0x2d0d8` (Thumb) shows the prologue:
  `push {r4,r5,r7,lr}; ... mov r1,r0; movs r2,#1; adds r0,sp,#4; blx path-helper; ...`
  and an integer return in `r5` → one user argument in `r0` → signature
  **`int pf2_remove(const char *path)`**.  `pf2_rmdir`/`pf2_mkdir` have the
  same prologue/structure and are called as `int (*)(const char *)` in the
  existing config path.  Offset + Thumb bit + signature are verified offline,
  not guessed.

## Flow

1. Same safety gates as `a7r3_sd_write_probe.c`: `/proc/self/maps` resolve of
   libInfraFsys, `get_mount_drives()` once and bit0 required, `get_drv("A:\\")`
   **once** (A root only), name `/dev/mmc*` required, PF must be **0x45 ('E')**,
   fs_type must be **0x03**, ctx non-NULL, state ptr non-NULL/readable and
   `(state_word & 0x140)==0`, find cache readable+writable.
2. `get_mutex(drv+0x954)` only after the mmc-name check (mid<0: no unlock, no
   SD op; non-mmc: no mutex call, result notes unresolved lock).
3. All locked paths proceed to exactly one `unlock_dev(mid)`; no return before
   it after a non-negative mid.
4. After gates pass, call `set_ctx(*(void**)(drv+0x250))` **once**, config.c
   usage; NOT restored (`SET_CTX_CALLED=1 ... SET_CTX_RESTORED=0`).  No claim
   of restore semantics.
5. `fsfirst` exact `E:\A7R3EXT\PERSIST\STATE.BIN` (find_info zeroed and the
   one driver find-cache byte cleared first, same as the read probe):
   - must return rc 0; `STATE_EXISTS_BEFORE=1`.  If rc 2 → `RESET_RESULT=NOT_FOUND`;
     other rc → `RESET_RESULT=ERROR_BEFORE`; in either case **pf2_remove is
     never called**.
6. Call `pf2_remove("E:\\A7R3EXT\\PERSIST\\STATE.BIN")` exactly once; report
   `PF2_REMOVE_CALLED=1 PF2_REMOVE_PATH=...`, raw hex/signed return
   `PF2_REMOVE_RC=...`.
7. `fsfirst` exact again: report `STATE_EXISTS_AFTER=0/1`.
   - `RESET_RESULT=OK` only if remove return == 0 **and** after fsfirst rc == 2.
   - remove return != 0 → `RESET_RESULT=REMOVE_FAILED` (even if after check is gone).
   - remove return == 0 but file still listed → `RESET_RESULT=STILL_EXISTS`.
   - other after rc → `RESET_RESULT=ERROR_AFTER`.
8. After unlock: standalone `UNLOCK_OK=1` only if unlock returned 0; else
   `UNLOCK_OK=0`; `PROBE_RESULT=COMPLETE` only on unlock success, otherwise
   `PROBE_RESULT=UNLOCK_FAILED` (operation `RESET_RESULT` is kept).
9. Output buffered, no stdout/fd1 (host sim: `FD1_WRITE_CALLS=0`,
   `STDOUT_BYTES=0`).  After unlock, DSO re-reads `/proc/mounts` and requires
   the LAST `/tmp_bt` mountpoint to be `tmpfs`; then `unlink` + `open(193,
   0600)` + write + close only the fixed
   `/tmp_bt/a7r3_fsys_probe_result.txt`.  Not tmpfs → nothing written.

## Approval command (NOT RUN; only after explicit go-ahead)

```powershell
python -B persist\probe\run_sd_state_reset_probe.py --confirm-a7r3a-state-reset
```

Offline check only (no USB import):

```powershell
python -B persist\probe\run_sd_state_reset_probe.py --check-only
```

Runner verifies pinned DSO size/sha + build report + source sha + ELF shape;
without `--confirm-a7r3a-state-reset` it refuses rc2 before importing USB.  It
uses the existing `run_dso_probe` low-level remote-dlopen path (A7R3A offsets
dlopen=0xBB1, dlerror=0xDED, svc=0x24F78), accepts only an already-present
SonySenserDevice with live Service Terminal, requires strict `/tmp_bt` tmpfs,
pre-cleans only the fixed tmpfs result, reads it back, prints/saves local
transcript+result, and finally removes only its uploaded RAM tmpfs helpers + fixed
result.  **The runner does not touch SD; only the DSO's one pf2_remove call can
delete STATE.BIN.**

Success gate: result must contain the exact standalone lines `RESET_RESULT=OK`,
`UNLOCK_OK=1`, `PROBE_RESULT=COMPLETE`, and must not contain
`PROBE_OUTPUT_OVERFLOW=1`; otherwise rc=1.  Any unlock failure therefore
returns non-zero even if `RESET_RESULT=OK`.

## Offline fake evidence (18 tests)

Host simulator (real probe core + fake syscalls/Fsys) verifies:

- reset_ok: `FSFIRST_CALLS=2`, `REMOVE_CALLS=1`, `REMOVE_BAD_PATH=0`,
  `STATE_EXISTS_AFTER=0`, `RESET_RESULT=OK`, `UNLOCK_OK=1`,
  `PROBE_RESULT=COMPLETE`, `UNLOCK_CALLS=1`, `SET_CTX_CALLS=1`,
  `CTX_OK=1`, `OPS_BEFORE_CTX=0`, `WRITES_BEFORE_UNLOCK=0`,
  `FIRST_WRITE_UNLOCK_CALLS=1`, `FD1_WRITE_CALLS=0`;
- missing STATE.BIN: only one fsfirst, `REMOVE_CALLS=0`,
  `RESET_RESULT=NOT_FOUND` (no remove call);
- pf2_remove returns -1: `REMOVE_CALLS=1`, `STATE_EXISTS_AFTER=1`,
  `RESET_RESULT=REMOVE_FAILED` (no OK);
- pf2_remove returns 0 but file still listed: `RESET_RESULT=STILL_EXISTS`;
- unlock failure: `RESET_RESULT=OK` preserved, standalone `UNLOCK_OK=0`, no
  `PROBE_RESULT=COMPLETE`, `PROBE_RESULT=UNLOCK_FAILED`;
- PF wrong / fs_type wrong: gate reason printed before set_ctx/fsfirst/remove;
- non-mmc name: no mutex/unlock/set_ctx/fsfirst/remove;
- non-tmpfs /tmp_bt: result write suppressed (remove may already have happened),
  fd1=0;
- source audit: only A root + one STATE.BIN path literal, only one
  `ops.pf2_remove(PR_STATE_FILE)`, no mkdir/fopen/fwrite/fsync/fread/fsclose/
  fsnext usage, no R1_WRITE/manifests/plugin/FL4 strings, no stdout;
- dynsym independently re-parsed: `pf2_remove=0x2d0d9` (76 bytes, odd/Thumb),
  same odd convention as `pf2_mkdir=0x2cf71`, `pf2_rmdir=0x2d1a5`;
- DSO artifact: one `svc #0`, valid constructor ET_DYN shape, expected
  strings, no forbidden path strings;
- runner CLI refuses without confirmation and `--check-only` imports no USB;
  fake-main success/unlock-fail/remove-fail/overflow cases (no camera).

## Residual notes / approval caveats

- `pf2_remove` has not been executed on real hardware yet; the call is
  fail-closed: it is made only after exact fsfirst says STATE.BIN exists.
  If remove returns anything other than 0 or the file remains, the result is
  non-OK and the runner exits nonzero.  If the first fsfirst rc is not 0/2,
  no remove is attempted.
- After a successful run, verify independently that only STATE.BIN is gone and
  the other PERSIST files (SLOT_A.MF/PLUGIN_A.SO/FL4_A.KO/R1_WRITE.TXT) remain.
  The probe does not enumerate/delete any of those.
- `set_ctx` is called once and not restored (same as the write probe); no
  restore claim.  No dlclose: DSO remains in RAM until next cold boot.
  Pre-existing lock/no-lock uncertainty is unchanged (non-mmc/get_mutex<0
  paths note it; get_mutex<0 does not unlock since no id exists).
- Raw syscall output channel still requires /tmp_bt tmpfs; if tmpfs I/O blocks
  the im.elf thread could stall (same residual class as prior probes).
- Do not retry blindly on failure/nonzero: read the printed transcript/result;
  any further operation needs separate user approval.
