# LCD60 Backup-ID findings — A7R3A fw1.00 (2026-12-21)

Scope: **offline static analysis only**. No camera, USB, deployment, or runtime
source was touched. No `Backup_write` call or proposal is involved here; the
feature only needs a read-hook that changes the caller's `out_buf` byte.

Binaries analysed:

| File | Size (B) | MD5 |
|---|---:|---|
| `build/fw_r3a/viewUnified2.so` | 10,752,440 | `1fa57a6d951dc022fb91839e1fa24449` |
| `build/fw_r3a/libObj.so` | 19,484,036 | `f9b0e2f6ad4e8a88e626b49b8bce4a16` |

Addresses below are ELF link-time virtual addresses (= file offsets for this
image's text). Thumb bit is shown where relevant. Tools: `arm-none-eabi-nm`,
`arm-none-eabi-objdump`, `arm-none-eabi-readelf` from the toolchain in the task.

## Bottom line

**PROVEN (high confidence, static): A7R3A fw1.00 uses the same Backup setting
ID as R3 in the matching read path: `0x01071489`.** The 32-bit little-endian
bytes `89 14 07 01` occur at exactly five places in `viewUnified2.so` (none in
the other A7R3A libraries); one is inside the exported function that R3's
comment identifies as the Rear-LCD / NoAdapter / DisplayQuality=High EE
frame-rate getter, and the other four are the same kind of helper lookup table.

This clears the **ID-identity blocker**. It does not by itself prove the whole
feature is safe on A7R3A; see "Not proven / remaining checks" at the end.

## Primary evidence — the equivalent function on A7R3A

`nm -D --defined-only build/fw_r3a/viewUnified2.so`:

```
00295e04 T _ZN29CmnViewModelWrpCameraEeStatus43setCameraDispResolutionEEFrameRateNoAdapterEi
00295f08 T _ZN29CmnViewModelWrpCameraEeStatus45setCameraDispResolutionEEFrameRateWithAdapterEi
```

The `NoAdapter` export is at `0x00295e04` (Thumb `0x00295e05`), matching
`docs/A7R3A-SYMBOL-FINDINGS.md`; R3's old value was `0x00295ce5` (also
`+0x120`). The shown function prologue is `push {r4,r5,r7,lr}` at `0x295e04`.

### Read of `0x01071489` (exact instructions)

| Address | Instruction | Meaning |
|---|---|---|
| `0x295e0c` | `mov r4, r0` | `r4` = the function's `int` argument (display index) |
| `0x295e10` | `ldr r0,[pc,#188]` → `[0x295ed0]` = `0x01070c8a` | first, selector Backup read |
| `0x295e0e`/`0x295e12` | `adds r1,r7,#7` / `strb r3,[r7,#7]` (r3=0xff) | selector out byte, initialised to 0xff |
| `0x295e1a` | `blx 0x155038` | `BackupManager::Bkup_Read` PLT |
| `0x295e1e` | `ldrb r3,[r7,#7]` | selector result |
| `0x295e20`, `0x295e22` | `cbz r3,0x295e54`; `cmp r3,#1; bne 0x295ec8` | only selector result 0 or 1 continues |
| `0x295e54`–`0x295e5c` | `cmp r4,#1; beq 0x295e5e; cmp r4,#2; bne 0x295e76` | `arg==1` leg (R3 uses 1 for Rear LCD) |
| **`0x295e5e`** | **`ldr r0,[pc,#140]` → `[0x295eec]` = `0x01071489`** | **the PID/ID loaded into `r0`** |
| **`0x295e60`** | **`adds r1,r7,#6`** | **`out_buf` = one stack byte** |
| **`0x295e62`** | **`blx 0x155038`** | **calls `Bkup_Read(id=0x01071489, out=&stack_byte)`** |
| `0x295e8c` | `ldrb r1,[r7,#6]` | reads back the byte that was written by `Bkup_Read` |
| `0x295e90` | `bl 0x15ca34` | builds a ParamBase carrying that value |
| `0x295ea8`/`0x295eac` | `mov.w r1,#0x172`; `blx ParamList::add` | value becomes parameter **370** (`0x172`) |
| `0x295eb0`–`0x295eb8` | `requestModelExecute(...)` | executes model command `"model/CAMERA"` (string at `0x62cb8e`) |

The hook from R3 tests `id == 0x01071489` and writes a single byte
(`*dst = 1`) into `out_buf`. A7R3A's call has the same shape: one byte at
`r7+6`, read back at `0x295e8c` and placed into parameter `0x172`.

### Full selector table in this function

All values are raw 32-bit little-endian words at the listed literal address.
The first read is `Bkup_Read(0x01070c8a, &flag)`. R3's comment names the
`flag==0`, `arg==1` entry `NoAdapter + DisplayQuality=High + Rear LCD EE
FrameRate`; that is exactly the row carrying `0x01071489`.

| selector result | `arg` | primary ID / literal | read via | secondary ID / literal |
|---:|---:|---|---|---|
| **0** | **1** | **`0x01071489` @ `0x295eec`** | **ldr `0x295e5e`, blx `0x295e62`** | `0x0107147d` @ `0x295ef0` (ldr `0x295e66`) |
| 0 | 2 | `0x01071487` @ `0x295ef4` | ldr `0x295e6a`, blx `0x295e6e` | `0x0107147b` @ `0x295ef8` |
| 0 | other | `0x01071485` @ `0x295efc` | ldr `0x295e76`, blx `0x295e7a` | `0x01071479` @ `0x295f00` |
| 1 | 1 | `0x0107148a` @ `0x295ed4` | ldr `0x295e30`, blx `0x295e34` | `0x0107147e` @ `0x295ed8` |
| 1 | 2 | `0x01071488` @ `0x295edc` | ldr `0x295e3c`, blx `0x295e40` | `0x0107147c` @ `0x295ee0` |
| 1 | other | `0x01071486` @ `0x295ee4` | ldr `0x295e48`, blx `0x295e4c` | `0x0107147a` @ `0x295ee8` |

The secondary read is done with `r1 = r7+5` at `0x295e80`/`0x295e82`; the
table's second word is the companion value for the same `(flag, arg)` row.
The R3 hook only changes the primary ID, as before.

### Its caller slot and callee agree with the already-known values

- `readelf -r -W viewUnified2.so`: at **`0x008cbb4c`**,
  `R_ARM_JUMP_SLOT _ZN13BackupManager9Bkup_ReadEiPv` (import).
- `libObj.so` `nm -D`: `00406350 T _ZN13BackupManager9Bkup_ReadEiPv`
  (Thumb entry `0x00406351`). At `0x406350` the prologue is
  `stmdb sp!,{r4,r5,r6,r7,r8,lr}`; `0x406358 mov r6,r1` saves `out_buf`, and
  `0x40635c str r0,[r7,#4]` saves the ID. This confirms the ABI is
  `int Bkup_Read(uint32_t id, void *out_buf)`.
- Before installing, the read-only guard should still be
  `*(u32 *)(vu2_base + 0x8cbb4c) == libObj_base + 0x406351` (fail closed on
  mismatch), as recorded in `docs/A7R3A-SYMBOL-FINDINGS.md`.
- Every occurrence of `0x01071489` passes it to the `Bkup_Read` PLT
  (`blx 0x155038`); none goes to `Bkup_Read_Setting_Attr`.

## Other four occurrences of the same literal

The constant occurs at `0x27c9a4`, `0x389bc4`, `0x389e84`, `0x45af34` besides
the primary site. The raw byte search was over all files in `build/fw_r3a`;
only `viewUnified2.so` had hits. These are unexported helper bodies (the
nearest dynamic export shown by `objdump` is not a proven symbol name):

| Helper entry | literal | load | `Bkup_Read` call | dispatch leg |
|---|---:|---:|---:|---|
| `0x27c728` | `0x27c9a4` | `0x27c7cc` | `0x27c7d2` | selector result 0, returned index 1 |
| `0x389aa0` | `0x389bc4` | `0x389af4` | `0x389af8` | selector result 0, incoming `r2` (index) 1 |
| `0x389d60` | `0x389e84` | `0x389db4` | `0x389db8` | selector result 0, incoming `r2` (index) 1 |
| `0x45ada4` | `0x45af34` | `0x45ae34` | `0x45ae3a` | incoming `r1` 0 and index 1 (no direct selector `Bkup_Read` in its prologue) |

The first three also begin by reading `0x01070c8a` (literal `0x01070c8a` at
`0x27c984`, `0x389ba8`, `0x389e68`) and then select from the same family
`0x01071479…0x0107148a`. This repetition in five independent read paths makes
an accidental 32-bit match implausible.

## Return-value check (secondary)

R3's hook only writes when `Bkup_Read` returns 0. A7R3A callers of the same
PLT treat 0 as normal success, e.g.:

- `0x1ada12` `blx 0x155038`; `0x1ada16 cbnz r0,<exit>` then consumes the out byte.
- `0x1ae210` `blx 0x155038`; `0x1ae214 cmp r0,#0; bne <exit>`; then reads `ldrb r3,[r7,#7]` at `0x1ae218`.
- `0x1abe04` `blx 0x155038`; `0x1abe08 cmp r0,#1; beq <fallback>`; other code uses the out byte. (rc==1 is an explicitly handled non-normal path there.)

`Bkup_Read` itself saves `r1` as the out pointer, calls the imported
`Backup_read` PLT at `0x40635e`, maps its status at `0x406362`→`0x405d00`,
then reads/copies the requested data. This supports keeping the R3
`rc == 0 && id == 0x01071489 && out_buf != NULL` condition unchanged on
A7R3A. This is static inference from callers, not a recorded runtime return
for this ID.

## Not proven / remaining checks before calling the feature "safe"

1. **VPH device page/offset for "rear LCD active"** was not re-derived here;
   the upstream values (`0x04399000 + 0xA8C`, `dev <= 2`) remain R3 values in
   this report's scope.
2. **Live-apply semantics of `setCameraDispResolutionEEFrameRateNoAdapter(1)`**
   on A7R3A are not proven by this ID analysis. The branch table and function
   name match R3, but the three direct A7R3A callers found
   (`0x1b25f8`, `0x5d72bc`, `0x614a86`) are tail calls whose `r0` is inherited
   from their own callers; no immediate constant at those sites proves the
   A7R3A index numbering. Treat `arg==1 == Rear LCD` as R3-supported and
   A7R3A-consistent, not independently proven.
3. **Hook safety** (GOT patching order, instruction/data barriers, reentrancy,
   whether `Bkup_Read` is called before the module is ready) was not audited
   here. The existing upstream pattern checks the GOT slot first; retain that.
4. **No end-to-end 60fps effect** has been observed on A7R3A by this work; it
   is offline only.
5. R3 firmware libraries were not present locally. The R3-side meaning of
   `0x01071489` is from the upstream source comment in
   `D:\opencode\elser3a\a7r3-ram-extension-menu\src\modules\a7r3_rear_lcd60.c`,
   not a fresh R3 disassembly. R3 source also contains no other occurrence of
   the number.

## What would confirm it further (optional, never automatic)

- **Offline:** disassemble R3 v3.10 `viewUnified2.so` at `0x295ce4` and show
  that its matching `ldr` literal is also `0x01071489` with the same
  `(selector==0, arg==1)` branch layout. That would make the cross-version
  proof direct instead of relying on the upstream source comment.
- **Opt-in read-only on-device observation** (not run, not proposed as part of
  this task): a logging-only hook of `Bkup_Read` that records `(id, rc, original
  out byte)` without modifying anything, with rear LCD live view active and
  Display quality = High. Entering that view should show a call with
  `id == 0x01071489` and `rc == 0`. It should be explicitly gated/opt-in,
  must not write Backup, and must never run automatically. A subsequent
  explicit test of the caller's byte override would be the first step toward
  verifying the 60fps effect.

## Search of local source trees

A text search under `D:\opencode` (including `elser3a` and
`elser3a\A7R3A-customized`) for `0x01071489`, `01071489`, and decimal
`17241225` found only two text references: the R3 module source
(`a7r3_rear_lcd60.c`, the `BK4_REAR_LCD_HIGH_FPS` definition) and
`docs/A7R3A-SYMBOL-FINDINGS.md` (which records it as R3-only so far). No other
A7R3A source, doc, test, or `A7R3A-customized` file mentions it. This report's
binary evidence is therefore the new A7R3A-specific proof.
