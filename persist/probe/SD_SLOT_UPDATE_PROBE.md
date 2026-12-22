# Minimal SLOT_A.MF seq1<->seq2 update/rollback + STATE read probe (OFFLINE, NOT RUN)

**Status: offline implementation/tests complete; no camera/USB/ARM execution.
Lead runs the actual test after reviewing pins. The same DSO now supports forward
update, seq2→seq1 rollback, and STATE read (seq2 or seq1 expectation).**

One DSO supports both modes via the fixed RAM tmpfs marker
`/tmp_bt/a7r3_sd_slot_update_mode` (content `update`, `rollback`, `read` or `read1`), uploaded by
the runner just before dlopen and removed in its inner finally (plus preclean).
The marker is RAM-only, never SD.

## Artifact (`python -B persist/probe/build_sd_slot_update_probe.py`)

| artifact | size | sha256 |
|---|---:|---|
| `build/persist-loader/a7r3_sd_slot_update_probe.so` | **30,824 B** | `82af80cba3fab6a4787ac6ad12ae9db0f83b0b872848f1182b28bb1299cfd47b` |

- Source `persist/probe/a7r3_sd_slot_update_probe.c`; sha256
  `f8ce6d8de653c7372a640979b02eb5a2ef14498c5e64cc9df1d03e8bed969b05`.
- Build report `build/persist-loader/a7r3_sd_slot_update_probe_build.json`.
- Host simulator `persist/probe/a7r3_sd_slot_update_hostsim.c` (tests only).
- Builder `persist/probe/build_sd_slot_update_probe.py`.
- Runner `persist/probe/run_sd_slot_update_probe.py`.
- Tests `tests/test_persist_sd_slot_update_probe.py` (**31 offline tests**).

## Embedded manifests and hashes (exact bytes, 160 B each)

| | path | seq | sha256 | manifest digest (last 32B) |
|---|---|---:|---|---|
| old | `build/persist-sd-candidate/A7R3EXT/PERSIST/SLOT_A.MF` | 1 | `4d33669ba3bb417073aa58e54fe033402e4606e07d34b3a18e4f7207652f4222` | `3625e98d5fe63bf28b1699cd38f0590c21f9bb641d220940c2af12020b88ff51` |
| new | `build/persist-update-A2/A7R3EXT/PERSIST/SLOT_A.MF` | 2 | `bf072cf0c2aba72963af40f99d433e075bd7d6ba6440ae80a089ac60bcedb2a8` | `32654ac1cdc6eace8769507257f8344b3c8059832cbc66334ed59be2bb5ad2f1` |

Both manifests are embedded byte-for-byte in the DSO; old/new hashes and both
manifest digests are also embedded/printed. Old digest (seq1) = `3625e98d…88ff51`;
new digest (seq2) = `32654ac1…d2f1`. They were verified identical to the
files above (tests parse the C arrays and compare). The new manifest changes
only `seq` from 1 to 2 (payload hashes unchanged).

## Scope

Only fixed SD path `E:\A7R3EXT\PERSIST\SLOT_A.MF` is written by update mode.
Read mode only reads fixed `E:\A7R3EXT\PERSIST\STATE.BIN`.  Never touches
`DISABLE`, `SLOT_B.MF`, `PLUGIN_A.SO`/B, `FL4_A.KO`/B, `R1_WRITE.TXT`, the
PERSIST dir, or any other path.  No Flash/B0/B1/partition writes, no
init_module/addon/FL4 load, no SD delete.

## Safety gates

Same as SD write/disable/state-reset probes: `/proc/self/maps` resolve of
libInfraFsys; `get_mount_drives()` once bit0; `get_drv("A:\\")` once (A root
only); name `/dev/mmc*`; PF must be `0x45` ('E'); fs_type must be `0x03`;
ctx/state ptr/state word busy=0/find cache readable+writable; `get_mutex`
only after mmc-name gate; all locked paths exactly one unlock; after gates
`set_ctx(ctx)` once (config.c usage, `SET_CTX_RESTORED=0`, no restore claim).
Invalid/missing mode marker stops before any Fsys or SD operation.  No
stdout/fd1.  Result buffered; after the single unlock the DSO requires the
last `/proc/mounts` `/tmp_bt` entry to be `tmpfs` then writes only
`/tmp_bt/a7r3_fsys_probe_result.txt` (unlink+O_EXCL 193,0600).

## Update mode (`--confirm-a7r3a-slot-update`) and rollback mode (`--rollback-to-seq1 --confirm-a7r3a-slot-rollback`)

1. `fsfirst` exact `E:\A7R3EXT\PERSIST\SLOT_A.MF` must be rc 0 and exists=1;
   rc 2 → `UPDATE_RESULT=NOT_FOUND` and stop; other rc → `ERROR_BEFORE`.
2. `fopen(SLOT_A.MF,"r")` → read up to 161 bytes (`fread`) → `fclose`.
   Report `OLD_READ_BYTES`, `FCLOSE_OLD_RC`, `OLD_MANIFEST_MATCH`.
   **Refuse unless old_got==160 and the 160 bytes exactly equal the expected
   current manifest**: update expects embedded seq1 (`4d33…4222`), rollback
   expects embedded seq2 (`bf07…b2a8`).  Mismatch → `UPDATE_RESULT=OLD_MISMATCH`
   (update) or `ROLLBACK_RESULT=OLD_MISMATCH` (rollback) and **no fopen("w")**
   (protects against overwriting a wrong file).
3. `fopen(SLOT_A.MF,"w")` → 5× `fwrite` 32-byte chunks (total 160) → each ret
   reported; then `fsync` → `fclose` (all called if fopen succeeded).
   Update writes embedded seq2; rollback writes embedded seq1.
4. Reopen `"r"` → read up to 161 bytes → `fclose`; report
   `NEW_READBACK_BYTES`, `FCLOSE_READBACK_RC`, `READBACK_MATCH`.
   **READBACK_MATCH=1 only if exactly 160 bytes and byte-exact equal to the
   target manifest**: update target=seq2 (`bf07…b2a8`), rollback target=seq1
   (`4d33…4222`).
5. `fsfirst` exact again → `SLOT_EXISTS_AFTER=1`.
6. `UPDATE_RESULT=OK` (update) or `ROLLBACK_RESULT=OK` (rollback) only when
   expected old matched, all five fwrite ret==32, fsync==0, fclose_w==0,
   readback match, readback fclose==0 and after fsfirst rc==0.  Otherwise
   specific `*_RESULT=WRITE_FAILED`/`FSYNC_FAILED`/`FCLOSE_FAILED`/
   `READBACK_FAILED` (or earlier OLD_MISMATCH/NOT_FOUND/fail-open reasons).
7. Prints `OLD_SHA256_EXPECTED=old`, `NEW_SHA256_EXPECTED=new`,
   `NEW_DIGEST=newmanifestdigest`.

## Read modes (`--verify-state [--expect-seq1] --confirm-a7r3a-slot-verify-state`)

READ-ONLY on SD: exact fsfirst `STATE.BIN` → `fopen("r")` → read up to 97
bytes → `fclose` → parse 96-byte state envelope (`read` expects seq2 + new
manifest digest `32654ac1…d2f1`; `read1` via `--expect-seq1` expects seq1 +
old manifest digest `3625e98d…88ff51`):
`magic=A7R3ST01`, format=1, size=96, code∈{1 OK,2 TRYING}, slot_id=0 (A),
loader_abi=1, reserved bytes zero, seq!=0; `STATE_DIGEST_OK=1` only if state
bytes 32..63 equal the embedded new manifest digest `32654ac1...d2f1`.
Outputs standalone lines `STATE_HEADER_OK=`, `STATE_SEQ=`, `STATE_SLOT=`,
`STATE_CODE=`, `STATE_DIGEST_OK=`, `STATE_DIGEST_HEX=`, `EXPECTED_NEW_DIGEST=`,
and `STATE_RESULT=OK` only when header valid + digest matches new (length==96).
Missing → `STATE_RESULT=NOT_FOUND`; mismatch → `MISMATCH`.  Never calls
fopen("w")/fwrite/fsync/remove in read mode.  It does not recompute the
state's self-SHA-256 in the DSO; it verifies the envelope fields and the
digest equals the new manifest digest (the cross-check target of this round).

## Unlock/result success contract

After unlock: standalone `UNLOCK_OK=1` only on unlock rc==0 (else `0`);
`PROBE_RESULT=COMPLETE` only if unlock succeeded, otherwise
`PROBE_RESULT=UNLOCK_FAILED` while the operation (`UPDATE_RESULT`/
`STATE_RESULT`) is kept.  Runner success requires:
- update: `MODE=update`, `UPDATE_RESULT=OK`, `UNLOCK_OK=1`,
  `PROBE_RESULT=COMPLETE`, no `PROBE_OUTPUT_OVERFLOW=1`;
- rollback: `MODE=rollback`, `ROLLBACK_RESULT=OK`, `UNLOCK_OK=1`,
  `PROBE_RESULT=COMPLETE`, no overflow;
- read: `MODE=read`, `STATE_RESULT=OK`, `STATE_SEQ=2`, `STATE_SLOT=A`,
  `STATE_DIGEST_OK=1`, `UNLOCK_OK=1`, `PROBE_RESULT=COMPLETE`, no overflow;
- read1: `MODE=read1`, `STATE_RESULT=OK`, `STATE_SEQ=1`, `STATE_SLOT=A`,
  `STATE_DIGEST_OK=1`, `UNLOCK_OK=1`, `PROBE_RESULT=COMPLETE`, no overflow.
Otherwise rc=1.

## Commands (NOT RUN by this agent; explicit flags)

```powershell
# offline artifact gate only (no USB import)
python -B persist\probe\run_sd_slot_update_probe.py --check-only

# update SLOT_A.MF: old seq1 hash verified -> write new seq2 -> 160B readback
python -B persist\probe\run_sd_slot_update_probe.py --confirm-a7r3a-slot-update

# rollback SLOT_A.MF seq2 -> seq1 (old seq2 hash verified -> seq1 readback)
python -B persist\probe\run_sd_slot_update_probe.py --rollback-to-seq1 --confirm-a7r3a-slot-rollback

# after cold boot: read-only STATE.BIN parse (seq=2 slot=A digest_ok)
python -B persist\probe\run_sd_slot_update_probe.py --verify-state --confirm-a7r3a-slot-verify-state

# after rollback + cold boot: verify STATE seq=1 / old digest
python -B persist\probe\run_sd_slot_update_probe.py --verify-state --expect-seq1 --confirm-a7r3a-slot-verify-state
```

Runner requires exactly one mode (update / `--rollback-to-seq1` +
rollback confirm / `--verify-state` + verify confirm, optional `--expect-seq1`;
bad combinations/no flags → rc2 before importing USB), verifies pinned DSO size/sha + build report + source sha +
ELF shape, uses `run_dso_probe.inject_dso_once` (A7R3A offsets
dlopen=0xBB1/dlerror=0xDED/svc=0x24F78; Senser-only; strict tmpfs; fixed
result readback; RAM-only cleanup).  It precleans/uploads/removes the RAM mode
marker and saves local transcript/result
`a7r3_sd_slot_update_{run,result}_<mode>_*.{log,txt}`.  Runner never touches
SD; only the DSO's fixed update/rollback write can.  SD readback/STATE data is not
deleted; nothing else on SD is changed.

## Offline evidence (31 tests)

Host simulator (real core + fake syscalls/Fsys/mode marker/old-slot state):

- update_ok: exact old read 160B match → one fopen w → 5×fwrite ret 32 →
  fsync 0 → fclose 0 → readback 160B match → after fsfirst 1 →
  `UPDATE_RESULT=OK`; slot bytes exactly new; OPEN_R=2, OPEN_W=1, FWRITE=5,
  FSYNC=1, FCLOSE=3, no fd1 write, unlock before result writes, set_ctx before
  SD ops;
- update_missing: no open_r/open_w, `NOT_FOUND`;
- update_old_mismatch / old 159B: only old-read open_r=1, **no open_w/fwrite**,
  `OLD_MANIFEST_MATCH=0`, `OLD_MISMATCH`, bytes not overwritten;
- fopen r fail → `FAIL_FOPEN_R_OLD`; fopen w fail → `FAIL_FOPEN_W` (no write);
- short fwrite → `WRITE_FAILED`; fsync fail → `FSYNC_FAILED`; fclose fail →
  `FCLOSE_FAILED`; post-write corrupt readback → `READBACK_FAILED`;
- unlock fail: `UPDATE_RESULT=OK` preserved, `UNLOCK_OK=0`,
  `PROBE_RESULT=UNLOCK_FAILED`, no COMPLETE;
- PF wrong/fs wrong → gate reason before set_ctx/fsfirst/open/unlock still 1;
  non-tmpfs result -> no result write, fd1=0;
- read_ok: only fopen r/fread/fclose; `STATE_RESULT=OK`, `STATE_SEQ=2`,
  `STATE_SLOT=A`, `STATE_CODE=OK`, `STATE_DIGEST_OK=1`, digest hex/new digest,
  no open_w/fwrite/fsync;
- read_trying (STATE_CODE=TRYING, still STATE_RESULT=OK), read digest mismatch
  (`STATE_DIGEST_OK=0`, MISMATCH), read missing (`NOT_FOUND`, no fopen),
  read unlock fail (STATE_RESULT preserved, UNLOCK_FAILED);
- invalid mode marker stops before any Fsys;
- source audit: only A root + E SLOT_A.MF + E STATE.BIN drive literals; only
  fixed write/read call sites; no pf2_remove/mkdir/fread on other paths; no
  DISABLE/SLOT_B/PLUGIN/FL4/R1_WRITE strings; manifests byte-exact and hashes
  correct; no stdout; fixed tmpfs result path 193/0600;
- DSO artifact: expected pinned size/sha, one svc #0, valid ET_DYN ctor,
  embedded old/new manifests/hashes/new digest, no forbidden path strings;
- runner CLI: check-only rc0 no USB; no flags/bad flag combinations rc2;
  fake-main update/read success + marker upload/cleanup; failures
  (OLD_MISMATCH/unlock-failed/overflow/STATE mismatch/seq1) rc!=0.

## Residual risks / notes

- Update intentionally overwrites SLOT_A.MF after proving the old 160B bytes
  equal the embedded old manifest; there is a TOCTOU gap between verification
  and fopen("w") (PRFILE has no atomic compare-and-swap).  No other file is
  opened for write.
- `set_ctx` once and not restored; no dlclose (DSO stays mapped until cold
  boot); no hardware write yet; write/fsync behavior was proven by the
  R1_WRITE and STATE-reset runs but this exact manifest update has not been
  run.
- **Rollback is now implemented in the same DSO** via mode marker `rollback`
  and runner `--rollback-to-seq1 --confirm-a7r3a-slot-rollback`: it verifies
  the current 160B bytes exactly equal embedded seq2 before overwriting with
  embedded seq1 and requires 160B readback equal to seq1; the same TOCTOU
  caveat as update applies.  `--verify-state --expect-seq1` expects STATE seq1
  + old digest `3625e98d…88ff51`.  No rollback has been run on hardware yet.
- Read mode parses envelope + compares digest bytes to new manifest digest; it
  does not compute the STATE self-SHA-256 or prove loader behavior on device.
  STATE could be OK or TRYING; the code prints both, and runner read success
  requires seq=2 slot=A digest match (code is informational).
- Result channel still requires strict `/tmp_bt` tmpfs after unlock; if tmpfs
  I/O blocks im.elf it is the same residual class as previous probes.  Do not
  blindly retry on failure; read the transcript/result; further operations
  need separate approval.
