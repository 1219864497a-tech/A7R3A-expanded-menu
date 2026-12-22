# Minimal SD DISABLE set/clear probe (OFFLINE, NOT RUN ON CAMERA)

**Status: offline code/tests complete; no camera/USB/ARM execution.
Awaiting explicit approval/operation by the lead.**

One DSO supports both modes (no two DSOs).  The mode is passed at runtime by a
fixed RAM tmpfs marker `/tmp_bt/a7r3_sd_disable_mode` containing exactly
`set` or `clear`; the runner uploads it with `D.upload_tmpbt(..., executable=False)`
just before the dlopen and always removes it in its inner `finally` after the
inject (plus preclean before upload).  The marker is RAM-only, never SD.

## Artifact (`python -B persist/probe/build_sd_disable_probe.py`)

| artifact | size | sha256 |
|---|---:|---|
| `build/persist-loader/a7r3_sd_disable_probe.so` | **24,288 B** | `ccadb2422de75ace5e3dfe3a31cbe03f35226a0dbf387b1b72bca664ca843909` |

- Source `persist/probe/a7r3_sd_disable_probe.c`; sha256
  `66f57a5bb1f787e3242870961f0b34c0b000bac4aedea536b680fcb2e7288d76`.
- Build report `build/persist-loader/a7r3_sd_disable_probe_build.json`.
- Host simulator `persist/probe/a7r3_sd_disable_hostsim.c` (tests only).
- Builder `persist/probe/build_sd_disable_probe.py`.
- Runner `persist/probe/run_sd_disable_probe.py`.
- Tests `tests/test_persist_sd_disable_probe.py` (**23 offline tests**).

## Scope

Only this fixed SD file is operated on:

`E:\A7R3EXT\PERSIST\DISABLE`  (A7R3P_NAME_DISABLE)

It never touches `STATE.BIN`, `SLOT_A.MF`/`SLOT_B.MF`, `PLUGIN_A.SO`,
`FL4_A.KO`, `R1_WRITE.TXT`, the PERSIST directory, or any other path.  No
Flash/nflashaB0/B1/partition write, no init_module/FL4/addon load.

## Safety gates (same as SD write/state-reset probes)

- `/proc/self/maps` resolve of libInfraFsys; `get_mount_drives()` once, bit0.
- `get_drv("A:\\")` **once** (only root literal); name at drv+0x954 must start
  `/dev/mmc`; otherwise no `get_mutex` (unresolved-lock note).
- PF `drv+0x0a` must == 0x45 ('E') (`PF_NOT_E` fail closed);
  fs_type `drv+0x920` must == 0x03 (`FS_TYPE_NOT_0x03` fail closed).
- ctx readable/non-NULL; state ptr readable/non-NULL; state word readable and
  `(word & 0x140)==0`; find cache readable+writable (for the 1-byte find-cache
  clear before fsfirst).
- `get_mutex(drv+0x954)` only after the mmc-name gate.  Every locked path
  reaches exactly one `unlock_dev(mid)`; no return after a non-negative id
  before it.  mid<0: no unlock possible, no SD op.
- After gates pass: `set_ctx(*(void**)(drv+0x250))` **once** (config.c usage),
  not restored (`SET_CTX_CALLED=1 ... SET_CTX_RESTORED=0`).  No restore claim.

Mode marker is read before any Fsys/SD operation; missing/unreadable/wrong
content gives `MODE=invalid`/`MODE_FILE_OK=0`/`PROBE_RESULT=STOP_MODE_FILE_INVALID`
with no lock/Fsys/SD call.

## Modes

### set (`--confirm-a7r3a-disable-set`)

1. `fsfirst` exact `E:\A7R3EXT\PERSIST\DISABLE`:
   - rc 0 → `SET_RESULT=ALREADY_EXISTS`, **never fopen("w")** (no overwrite);
   - rc 2 → proceed; other rc → `SET_RESULT=ERROR_BEFORE` and stop.
2. `fopen(path,"w")`; NULL → `SET_RESULT=FAIL_FOPEN_W`, no fwrite.
3. `fwrite("1", 1, 1, fp)` (one nonempty byte; raw/signed return reported as
   `FWRITE_BYTES`), then `fsync(fp)` return `FSYNC_RC`, then `fclose(fp)` return
   `FCLOSE_W_RC`, in that order; all are called if fopen succeeded.
4. `fsfirst` exact again → `DISABLE_EXISTS_AFTER=0/1`.
5. `SET_RESULT=OK` only if before rc 2, `fwrite` ret==1, `fsync` rc==0,
   `fclose` rc==0 and after fsfirst rc==0.  Otherwise specific non-OK result
   (`WRITE_FAILED`/`FSYNC_FAILED`/`FCLOSE_FAILED`/`CONFIRM_FAILED`).
6. File is intentionally left on SD for the loader/next cold-boot test.

### clear (`--confirm-a7r3a-disable-clear`)

1. `fsfirst` exact before: must be rc 0; rc 2 → `CLEAR_RESULT=NOT_FOUND`
   (no remove); other rc → `ERROR_BEFORE`.
2. Call `ops.pf2_remove(PR_DISABLE_FILE)` **once** (dynsym-verified
   `pf2_remove=0x2d0d9`, Thumb bit included; signature
   `int pf2_remove(const char *path)`); report
   `PF2_REMOVE_CALLED=1 PF2_REMOVE_PATH=E:\A7R3EXT\PERSIST\DISABLE` + raw
   hex/signed return.
3. `fsfirst` exact after; `CLEAR_RESULT=OK` only remove ret==0 AND after rc 2
   (gone).  remove ret!=0 → `REMOVE_FAILED`; still present → `STILL_EXISTS`;
   other after rc → `ERROR_AFTER`.
4. No fopen/fwrite/fsync/fclose in clear mode.

## Result/unlock contract

- No stdout/fd1 writes in the DSO.  Output is buffered; after the single unlock
  the DSO requires the LAST `/proc/self/mounts` entry for `/tmp_bt` to be
  `tmpfs`, then unlink + `open(193=O_WRONLY|O_CREAT|O_EXCL,0600)` + write +
  close only the fixed `/tmp_bt/a7r3_fsys_probe_result.txt`.
- After unlock: standalone `UNLOCK_OK=1` only if unlock returned 0; else
  `UNLOCK_OK=0`; `PROBE_RESULT=COMPLETE` only on unlock success, otherwise
  `PROBE_RESULT=UNLOCK_FAILED` (operation result e.g. `SET_RESULT=OK` kept).
- Raw syscalls: read/write/open/close/unlink only (no exit); opens only
  `/proc/self/maps`, `/proc/mounts`, fixed mode marker (read-only) and fixed
  result path.

## Approval commands (NOT RUN; explicit flags required)

```powershell
# set DISABLE (one byte "1"; refuses if already exists)
python -B persist\probe\run_sd_disable_probe.py --confirm-a7r3a-disable-set

# clear DISABLE (remove only this fixed file; refuses if absent)
python -B persist\probe\run_sd_disable_probe.py --confirm-a7r3a-disable-clear

# offline artifact/pin check only (no USB import)
python -B persist\probe\run_sd_disable_probe.py --check-only
```

Runner requires exactly one mode flag (neither/both → rc2 before importing
USB), verifies pinned DSO size/sha + build report + source sha + ELF shape,
uses `run_dso_probe.inject_dso_once` (A7R3A offsets dlopen=0xBB1/dlerror=0xDED/
svc=0x24F78; Senser-only gate; strict tmpfs; fixed result readback; RAM-only
cleanup).  It precleans/uploads/removes the RAM mode marker and saves local
transcript/result `a7r3_sd_disable_{run,result}_<mode>_*.{log,txt}`.  The
runner never touches SD; only the DSO's fixed-path write/remove can.

Success gate (rc0 only if): result contains exact standalone lines
`MODE=set`+`SET_RESULT=OK` (or `MODE=clear`+`CLEAR_RESULT=OK`),
`UNLOCK_OK=1`, `PROBE_RESULT=COMPLETE`, and no `PROBE_OUTPUT_OVERFLOW=1`.
Unlock failure, ALREADY_EXISTS, NOT_FOUND, write/remove failure or overflow
produce rc!=0.

## Offline evidence (23 tests)

Host simulator (real DSO core + fake syscalls/Fsys, mode marker fake):

- set_ok: fsfirst before rc2 → fopen w → fwrite 1 byte returns 1 (byte 0x31) →
  fsync 0 → fclose 0 → fsfirst after rc0 → `SET_RESULT=OK`; FSFIRST_CALLS=2,
  OPEN_W=1, FWRITE=1, FSYNC=1, FCLOSE=1, REMOVE=0, no overwrite attempt,
  DISABLE_EXISTS_AFTER=1, FD1_WRITE_CALLS=0, WRITES_BEFORE_UNLOCK=0,
  FIRST_WRITE_UNLOCK_CALLS=1, set_ctx before SD ops;
- set already exists: no fopen/fwrite/overwrite; `SET_RESULT=ALREADY_EXISTS`;
  original presence preserved;
- fopen failure: `SET_RESULT=FAIL_FOPEN_W`; short fwrite → `WRITE_FAILED`;
  fsync/fclose failure → `FSYNC_FAILED`/`FCLOSE_FAILED`;
- clear_ok: fsfirst before rc0 → one pf2_remove rc0 → after fsfirst rc2 →
  `CLEAR_RESULT=OK`; no fopen/fwrite/fsync; REMOVE_BAD_PATH=0;
- clear missing: fsfirst once rc2, REMOVE_CALLS=0, `CLEAR_RESULT=NOT_FOUND`;
- clear remove failure → `REMOVE_FAILED`; remove returns 0 but file still
  listed → `STILL_EXISTS`;
- PF wrong / fs_type wrong (set and clear): `SD_GATES_OK=0` reason before
  set_ctx/fsfirst/fopen/remove, still one unlock;
- set/clear unlock failure: operation OK preserved, `UNLOCK_OK=0`, no
  `PROBE_RESULT=COMPLETE`, `PROBE_RESULT=UNLOCK_FAILED`, result still written
  after unlock;
- set tmpfs bad: SD set happened but result not written, fd1=0;
- invalid mode marker: no set_ctx/fsfirst/fopen/remove/unlock and
  `STOP_MODE_FILE_INVALID`;
- source audit: only `A:\` root + `E:\A7R3EXT\PERSIST\DISABLE` drive literals;
  only one `ops.fopen(PR_DISABLE_FILE,"w")`, one fwrite/fsync/fclose call,
  one `ops.pf2_remove(PR_DISABLE_FILE)`; no mkdir/fread/fsnext/rmdir/rename;
  no STATE/SLOT/PLUGIN/FL4/R1_WRITE strings; no stdout; fixed result tmpfs
  path and 193/0600; Fsys offsets 0x2CB85/0x2CD75/0x2CD55/0x2C9F9/0x2D0D9;
- DSO artifact: one svc #0, valid constructor ET_DYN, expected strings, no
  protected-path strings; runner CLI no-flag/both-flag rc2 and check-only rc0
  (no USB import); fake-main set/clear success and unlock-fail/mode-mismatch/
  overflow/ALREADY_EXISTS/REMOVE_FAILED rc!=0 plus marker upload/cleanup checks.

## Residual risks

- `fopen("w")` is never called if fsfirst exact reports the file exists; a
  same-boot race after the check cannot be eliminated by PRFILE (same TOCTOU
  class as the SD write probe).  This probe only performs the fixed operation;
  it does not prove the loader honours DISABLE, nor does it test power-loss.
- `set_ctx` is called once and NOT restored; no restore claim.
- No dlclose: DSO stays mapped in im.elf until next cold boot.  On failure,
  partial state may exist (e.g. DISABLE created without fsync); clear/verify
  separately with a new confirmed run.
- Non-mmс/get_mutex<0 early failures may leave the get_drv lock unresolved and
  still write result (existing probe behavior); locked paths always unlock
  before any result write.  tmpfs result I/O can block im.elf if tmpfs is
  full/blocked (existing residual).
- This run must be performed only by the lead under the user's current
  authorization for the DISABLE bypass test; no hardcoded automatic run.
