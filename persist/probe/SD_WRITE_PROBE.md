# Controlled SD write / cold-boot verify probe (OFFLINE, NOT RUN ON CAMERA)

**Status: only offline code/tests were written.  No camera/USB/ARM was touched.
This tool requires a NEW explicit user approval before it may be run.  It never
writes Flash, nflashaB0/B1, the partition table, or any SD path other than the
two objects below (one new directory `E:\A7R3EXT\PERSIST` if absent, and one new
file `E:\A7R3EXT\PERSIST\R1_WRITE.TXT`).**

## Artifacts (built by `python -B persist/probe/build_sd_probe.py`)

| artifact | size | sha256 |
|---|---:|---|
| `build/persist-loader/a7r3_sd_write_probe.so` | 28,856 B | `b28b8a2d4011542d3351187e0584f83252c3f85dae4ae3b7a13657906b8b79ba` |
| `build/persist-loader/a7r3_sd_verify_probe.so` | 24,236 B | `bd58a39412b4212f740ac387b90d76940d1eb20e9951bc1262414fede2f5a6b7` |

- Source: `persist/probe/a7r3_sd_write_probe.c`; source sha256
  `a2920b32284f6f95b91243750656e8106992789583781be99c80a4e956aaa6a1`.
- Build report: `build/persist-loader/a7r3_sd_probe_build.json`.
- Host simulator: `persist/probe/a7r3_sd_probe_hostsim.c` (tests only; never
  linked into either DSO).
- Builder: `persist/probe/build_sd_probe.py` (offline Zig builds).
- Runner: `persist/probe/run_sd_write_probe.py` (reuses the proven
  `run_dso_probe.inject_dso_once` low-level remote-dlopen machinery, A7R3A
  libdl/svc offsets via `r3a_inject.resolve()`, Senser-only gate, strict
  `/tmp_bt` tmpfs checks, fixed tmpfs result readback and RAM-only cleanup).
- Tests: `tests/test_persist_sd_probe.py` (25 offline tests; host simulators,
  source/artifact audits, runner flag/main fake tests).

```powershell
python -B persist\probe\build_sd_probe.py
python -B -m unittest tests.test_persist_sd_probe -v
```

## Fixed test payload

`R1_WRITE.TXT` content is fixed 128 bytes:

```
A7R3A-SD-WRITE-TEST-V1\n0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcde
fghijklmnopqrstuvwxyz-_.:0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabc
```

(23-byte version magic + 105 ASCII pattern bytes; LF after the magic.)
`CONTENT_LEN=128`, `sha256=851988586af0ca04dc8294491062f58d28122fdcbc635f56a71ecd995fa810d5`.
Write mode writes it as **4 chunks x 32 bytes** with `fwrite(ptr, size=1, count=32, fp)`,
reports each return, then `fsync(fp)` return and `fclose(fp)` return, reopens
with `"r"`, `fread`s up to 256 bytes, compares exact bytes, and closes.

## Write-mode flow (DSO `a7r3_sd_write_probe.so`, constructor once)

1. Resolve `libInfraFsys.so` from `/proc/self/maps` and all needed entry points
   (get_drv/get_mutex/unlock/get_mount_drives/set_ctx/fopen/fread/fclose/fwrite/
   fsync/mkdir/fsfirst/fsnext; offsets identical to the proven `a7r3_config.c`).
2. `get_mount_drives()` once: bit0 required.  `get_drv("A:\\")` **once** (only
   A root literal).  Name at drv+0x954 must start `/dev/mmc`; otherwise no
   `get_mutex` is called (exit 6 path, unresolved-lock note printed).
3. Hard contract assertions (all before any SD-changing call):
   - `drv+0x0a` PF == **0x45 ('E')** (fail closed: `PF_NOT_E`);
   - `drv+0x920` fs_type == **0x03** (fail closed: `FS_TYPE_NOT_0x03`);
   - ctx non-NULL/readable; state ptr readable/non-NULL; `(state_word & 0x140)==0`;
   - find cache readable + writable (only for the 1-byte find-cache clear).
4. `get_mutex(drv+0x954)` only after the `/dev/mmc*` name check.  If id < 0:
   report, no unlock possible, no SD ops.
5. After a non-negative id and all gates pass: **call `set_ctx(*(void**)(drv+0x250))`
   once**, exactly as the already-proven config.c write/read path does.  It is
   **NOT restored** (`SET_CTX_CALLED=1 ... SET_CTX_RESTORED=0`); we make no
   claim about restoring context.  Any failure after this still unlocks once.
6. Only these SD operations:
   - list `E:\A7R3EXT\*` via PRFILE fsfirst/fsnext, look for a directory entry
     named PERSIST (`attr & 0x10`); if absent call
     `mkdir("E:\\A7R3EXT\\PERSIST")` (offset 0x2CF71, same constant as config.c)
     and re-list to confirm PERSIST exists.  If pre-existing, **mkdir is not
     called**.  If still unconfirmed: abort before file creation.
   - prove target file absent: PRFILE fsfirst on the exact path
     `E:\A7R3EXT\PERSIST\R1_WRITE.TXT` (must be rc 2) **and** a full
     listing scan of `E:\A7R3EXT\PERSIST\*` for that name.  If either says it
     exists (or absence cannot be proven): **refuse, WRITE_RESULT=REFUSED_TARGET_EXISTS
     or FAIL_EXISTENCE_UNPROVEN, never call fopen("w")**.
   - `fopen(path,"w")` -> 4 x `fwrite` (32-byte chunks) -> `fsync` -> `fclose`
     -> `fopen(path,"r")` -> fread/compare -> `fclose`; then re-list the PERSIST
     directory to confirm the new file entry.
- **No unlink/rmdir/rename/delete of any SD object**; `WRITE_RESULT=OK`
     records the SD operation result and is set only if all gates, mkdir confirmation, non-existence proof, every fwrite
     return, fsync==0, fclose_w==0, readback match, fclose_r==0 and post-listing
     confirmation passed.  Otherwise `WRITE_RESULT=FAIL`/`REFUSED_...` with all
     intermediate return values in the result.
7. `unlock_dev(id)` is called exactly once on all locked paths.  After it returns,
   the probe emits the standalone line `UNLOCK_OK=1` only when the unlock return
   is 0 (otherwise `UNLOCK_OK=0`), and emits `PROBE_RESULT=COMPLETE` only when
   unlock succeeded; on unlock failure it keeps the operation result
   (`WRITE_RESULT=OK/FAIL` or `VERIFY_RESULT=...`) but emits
   `PROBE_RESULT=UNLOCK_FAILED` instead of COMPLETE.  The runner counts a run as
   successful only when the result contains the exact standalone lines
   `WRITE_RESULT=OK` (or `VERIFY_RESULT=OK`), `UNLOCK_OK=1`,
   `PROBE_RESULT=COMPLETE`, and no `PROBE_OUTPUT_OVERFLOW=1`; unlock failure or
   overflow therefore yields rc != 0 even if the operation result says OK.
8. Report output is buffered in a 12,288 B buffer.  **No stdout/fd 1 writes**
   (host sim: `FD1_WRITE_CALLS=0`, `STDOUT_BYTES=0`).  After the single
   `unlock_dev(id)` call (all locked paths, no return before it), the DSO
   itself re-reads `/proc/mounts`, requires the LAST `/tmp_bt` mountpoint to be
   `tmpfs`, then `unlink` + `open(193=O_WRONLY|O_CREAT|O_EXCL,0600)` + write +
   close **only the fixed result file** `/tmp_bt/a7r3_fsys_probe_result.txt`.
   Not tmpfs -> nothing written.  Only raw syscalls: read/write/open/close/unlink
   (+ no exit in the constructor); no other filesystem path.

## Verify-existing mode (`a7r3_sd_verify_probe.so`, `-DPR_SD_MODE_VERIFY=1`)

Same maps/Fsys resolution, get_mount_drives bit0, one A-only get_drv, mmc-name
gate, PF='E'/fs_type=0x03/state/cache hard gates, one get_mutex, one set_ctx
(same config.c usage; **not restored**), then **read-only on SD**:
PRFILE listing/exact fsfirst of the test file, if found `fopen(path,"r")`,
`fread` up to 256 bytes, exact compare with the fixed 128 bytes, `fclose`,
then the fixed tmpfs result after unlock.  It **never calls mkdir,
fopen("w"), fwrite or fsync**, never deletes.  This is intended for the
cold-boot durability check (`VERIFY_RESULT=OK`, or `NOT_FOUND`/`FAIL_MISMATCH`).
The compile-time verify DSO does not contain write-mode strings
(`FWRITE idx=`, `MKDIR_CALLED`, `WRITE_RESULT`) and the write DSO does not
contain `VERIFY_RESULT`.

## Approval commands (NOT RUN; each needs a NEW explicit user approval)

Offline artifact check only (no USB module import, no camera):

```powershell
python -B persist\probe\run_sd_write_probe.py --check-only
```

Write mode, **only after explicit user approval of this controlled SD write**:

```powershell
python -B persist\probe\run_sd_write_probe.py --confirm-a7r3a-sd-write-probe
```

Read-only post-cold-boot verification (separate approval/go-ahead):

```powershell
python -B persist\probe\run_sd_write_probe.py --verify-existing --confirm-a7r3a-sd-verify-probe
```

The runner:
- verifies pinned DSO size/sha + build report + source sha + ELF shape;
- requires the exact confirmation flag for the selected mode (rc2 otherwise);
- imports the existing `run_dso_probe` helpers (A7R3A offsets resolved/asserted
  to dlopen=0xBB1, dlerror=0xDED, svc=0x24F78; no R3 0xBC9/0xE05);
- accepts only an already-present SonySenserDevice with live Service Terminal
  (no MSC switch, no driver rebind, no authenticate/enable);
- strict full `/proc/mounts` parse: last entry whose mountpoint is exactly
  `/tmp_bt` must have fstype `tmpfs`; refuses otherwise;
- uploads the selected DSO to an unused `/tmp_bt/addon_ram[.N].so` and runs the
  existing low-level remote-dlopen helper path once (no FL4/KMOD/addon
  markers/cmd_deploy; no SD image code in the runner);
- pre-cleans only the fixed tmpfs result before dlopen, then reads it back,
  prints it, saves it locally, and finally removes only its uploaded tmpfs
  helpers + fixed result (after another strict tmpfs check).  **The SD test file
  is never removed by the runner or DSO.**
- prints/records local transcript `a7r3_sd_probe_run_<mode>_*.log` and result
  `a7r3_sd_probe_result_<mode>_*.txt`; exit 0 only if the result file contains
`WRITE_RESULT=OK` (write mode) or `VERIFY_RESULT=OK` (verify mode), plus
  `UNLOCK_OK=1`, `PROBE_RESULT=COMPLETE` and no `PROBE_OUTPUT_OVERFLOW=1`;
  otherwise nonzero (failure details remain in the result text).

## Offline evidence (25 new tests; full suite see lead report)

Host simulator compiles the real probe core with fake syscalls/Fsys:

- write happy path: `MKDIR_CALLS=1`, `SET_CTX_CALLS=1 CTX_OK=1`,
  `OPEN_W_CALLS=1`, 4x `fwrite` ret=32, `FSYNC_CALLS=1`, `FCLOSE_CALLS=2`,
  readback 128 bytes match, content sha `851988…10d5`, post-dir found,
  `WRITE_RESULT=OK`, `FD1_WRITE_CALLS=0`, `WRITES_BEFORE_UNLOCK=0`,
  `FIRST_WRITE_UNLOCK_CALLS=1`, set_ctx happened before any SD op;
- PERSIST already exists -> `MKDIR_CALLS=0`, write still OK;
- target file already exists -> `REFUSED_TARGET_EXISTS`, no fopen w/fwrite,
  original bytes unchanged (`ORIGINAL-DO-NOT-OVERWRITE`);
- mkdir fail -> abort before fopen w; short fwrite -> reported ret=31, WRITE_RESULT=FAIL;
- PF!='E' / fs_type!=0x03 -> SD_GATES_OK=0 with reason before set_ctx/SD ops;
- non-mmc name -> no get_mutex/unlock/set_ctx/SD ops;
- unlock failure (`write_unlock_fail` / `verify_unlock_fail`): operation result
  is preserved (e.g. `WRITE_RESULT=OK`), standalone `UNLOCK_OK=0`, no
  `PROBE_RESULT=COMPLETE`, `PROBE_RESULT=UNLOCK_FAILED`, result still written
  after the failed unlock; runner's fake-main unlock-failure / overflow /
  missing-complete cases all return rc != 0;
- non-tmpfs /tmp_bt -> no result file written (SD ops still occurred in that
  simulator scenario; result_len=0, fd1=0);
- verify ok -> no mkdir/open_w/fwrite/fsync; read 128 bytes, match,
  `VERIFY_RESULT=OK`; verify missing -> NOT_FOUND; mismatch -> FAIL_MISMATCH;
  verify wrong PF -> gate fail before set_ctx/open_r.
- source audit: only A root + E paths; only `/proc/self/maps`, `/proc/mounts`,
  fixed result path and `/tmp_bt` abs strings; no stdout/fd1 write; single
  result-file unlink; fopen/mkdir/fwrite/fsync calls restricted to the one test
  path; verify DSO lacks write-mode strings; both DSOs have one `svc #0`,
  no `nflash`, no `DT_NEEDED`, valid `.init_array`.

## Residual risks / notes for approval

- No real-device execution of either DSO yet.  The write API return conventions
  (mkdir/fopen/fwrite/fsync return values) are assumed from the proven config.c
  source, not yet exercised on this card.  `R1_WRITE.TXT` is a strict 8.3 name
  (base `R1_WRITE` = 8 chars, extension `TXT` = 3), matching what PRFILE fsfirst
  and fopen("w") observe; the earlier long-name normalization concern is gone.
  Any other unexpected normalization/return value is reported verbatim.
- `mkdir(PERSIST)` is called only when parent listing proves it absent; this
  probe requires mkdir return == 0 AND post-mkdir listing confirmation before
  opening the file.  If mkdir succeeds but returns a non-zero success value,
  the run will fail closed (no file) and report it; a second approved run
  would see the dir already present and skip mkdir.
- `set_ctx(ctx)` is called once (config.c usage) and never restored; context
  may remain changed in im.elf after the run.  No restore claim.
- After a failure at any step, partial directory/file side effects may remain
  (file is never deleted by design).  Do not delete it to retry; verify first
  with `--verify-existing`.  No dlclose: DSO stays mapped in im.elf until cold
  boot.  A non-mmc name / get_mutex<0 early failure can leave the get_drv lock
  unresolved and still writes its result (as in the read probe); locked paths
  always unlock before any result write.
- Result file channel itself requires /tmp_bt tmpfs and uses tmpfs I/O after
  unlock; if tmpfs is full/blocked, that write could block the im.elf thread
  (same residual class as the read probe).  No fsync/readback of the result
  file; content correctness is checked only on the SD file via PRFILE read.
- The SD file is deliberately left for cold-boot verification; no SD cleanup
  command exists in this tool.
