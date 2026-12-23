/* A7R3A auto-loader: OFFLINE device-port prototype.
 *
 * This file wires the already-reviewed persistence state machine
 * (persist_policy.h) to the A7R3A libInfraFsys SD path, the ARM EABI raw
 * syscalls and libdl-2.11.2's dlopen.  It is an OFFLINE prototype: none of
 * this was executed on a camera, none of it may be installed on a camera
 * without a separate review/authorisation, and the compile-time FAT fs_type
 * whitelist is deliberately EMPTY by default (fail closed).
 *
 * Evidence used for the constants below (see docs/A7R3A-AUTOLOADER-DESIGN.md
 * and docs/A7R3A-SYMBOL-FINDINGS.md):
 *   - libInfraFsys.so (A7R3A fw1.00, md5 b7f9725a5100fc5146a07f4160256e0f)
 *     exported entry offsets already exercised by a7r3_lut.c / a7r3_config.c
 *     on a real camera (Thumb bit included):
 *       get_drv_from_path 0x16af1, get_dev_mutex_id 0x16a11,
 *       unlock_device 0x24f09, set_context 0x2501d, get_mount_drives 0x17d71,
 *       pf2_fopen 0x2cb85, pf2_fread 0x2cc31, pf2_fclose 0x2c9f9,
 *       pf2_fwrite 0x2cd75, pf2_fsync 0x2cd55.
 *     The base is resolved from /proc/self/maps by ELF basename.  Every
 *     driver field is bounds-checked against a fresh maps snapshot first.
 *   - Driver fields (inherited, never re-verified by this prototype):
 *       +0x0a pf drive letter, +0x250 context pointer, +0x920 fs_type byte,
 *       +0x954 "/dev/..." name, +0x135c state-word pointer; 0x140 = busy bits.
 *   - libdl-2.11.2.so: dlopen = base + 0xBB1, dlerror = base + 0xDED,
 *     RTLD_NOW = 2.
 *   - /tmp_bt was observed to be a tmpfs mount (docs/PERSISTENCE-FEASIBILITY.md)
 *     but it is NOT guaranteed to exist/be mounted at preload time.  This
 *     port never mounts anything and checks /proc/mounts before staging.
 *
 * Compile-time FAT whitelist:
 *   A7R3P_CONFIRMED_FAT_FS_TYPE is the ONE positive value this port accepts.
 *   A read-only probe on the real A7R3A A-drive (2026-12-22) reported
 *   drv+0x920 fs_type = 0x03, so the default is now 0x03 (the constant stays
 *   overridable at compile time).  This value is a device reading, not a guess;
 *   the positive path is still blocked by the default-off ctx gate and by
 *   unverified PRFILE fsfirst/fsnext semantics.  TNTFS 0x10 is always denied.
 *   For the same real drive A, drv+0x0a PF letter = 'E' (NOT 'A'); Fsys paths
 *   must use "E:\A7R3EXT\PERSIST\...".  Only the fixed A->E mapping is allowed;
 *   no other PF letter and no fallback to B/other drives.
 *
 * Not implemented here (see persist/port/README.md): logging, mounting,
 * dlerror text, hard timeouts, any unload/rollback, any Flash/backup path.
 */
#ifndef A7R3P_A7R3A_PORT_H
#define A7R3P_A7R3A_PORT_H

#include <stdint.h>

#ifndef A7R3P_CONFIRMED_FAT_FS_TYPE
#  define A7R3P_CONFIRMED_FAT_FS_TYPE 0x03u /* real A7R3A A-drive read-only probe, 2026-12-22 */
#endif

/* Fsys_Context handling follows the verified A7R3A config.c/lut.c calling
 * pattern: after selecting/validating drive A, call set_ctx(drv+0x250 ctx)
 * once and DO NOT restore it afterwards.  A real device probe confirmed that
 * set_ctx(ctx) makes pf2_fopen/write/fsync/readback work and that leaving the
 * context set caused no process/dmesg problem.  There is no getter and no
 * "previous context" evidence, so the earlier restore-to-NULL idea was removed.
 * Whether the context is thread-local/global and safe for every thread remains
 * a documented residual risk. */

/* NOTE: persist_format.c is a separate translation unit with its own
 * A7R3P_FS_TYPE_CONFIRMED_FAT default (sentinel).  The device port's own
 * positive gate below uses A7R3P_CONFIRMED_FAT_FS_TYPE directly and never
 * relies on persist_format.c's macro; the policy core calls only this port's
 * drive_is_allowed() callback.  Do not pass A7R3P_FS_TYPE_CONFIRMED_FAT to
 * the preload build unless you also pass A7R3P_CONFIRMED_FAT_FS_TYPE. */
#include "persist_policy.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- fixed protocol names / files (must match persist_format.c) --------- */
#define A7R3P_A7R3A_DIR_NAME       "A7R3EXT"
#define A7R3P_A7R3A_SUBDIR_NAME    "PERSIST"
#define A7R3P_A7R3A_STATE_NAME     "STATE.BIN"
#define A7R3P_A7R3A_STAGE_PATH     "/tmp_bt/a7r3_persist_addon.so"
#define A7R3P_A7R3A_TMP_MOUNT      "/tmp_bt"
#define A7R3P_A7R3A_MODULE_NAME    "a7r3_fl4"
#define A7R3P_A7R3A_ADDON_ARM      "/tmp_bt/addon_arm"
#define A7R3P_A7R3A_ADDON_OFF      "/tmp_bt/addon_off"
#define A7R3P_A7R3A_ADDON_QUIT     "/tmp_bt/addon_quit"
#define A7R3P_A7R3A_ADDON_LOG      "/tmp_bt/addon.log"
#define A7R3P_A7R3A_ADDON_LOG_MAX_BYTES (256u * 1024u)
/* ARMED smoke observability marker: written ONLY after a7r3p_boot returns and
 * ONLY when the LAST /tmp_bt mount in /proc/mounts is tmpfs.  Fixed RAM path,
 * unlink + O_CREAT|O_EXCL, no SD/Flash/Fsys involvement.  Content is
 * "ARMED_RC=<decimal result>\n". */
#define A7R3P_A7R3A_SMOKE_RESULT_PATH "/tmp_bt/a7r3_persist_smoke_result.txt"

/* Only drive A is ever probed.  Real-device evidence (build/device_lut_path_check.log):
 * get_mount_drives()==0x3, A: is the SD and B: is /dev/nflash*.  Enumerating
 * every set bit and filtering by name would call get_drv/get_mutex on nflash,
 * which is forbidden.  Dual-SD / another slot is unverified; do not add. */
#define A7R3P_A7R3A_SD_DRIVE_LETTER 'A'
#define A7R3P_A7R3A_SD_DRIVE_INDEX  0u
/* Real A7R3A probe: the A drive's drv+0x0a PF letter is 'E', not 'A'.
 * Paths/Fsfirst patterns for drive A must use "E:\...".  Only this exact
 * A->E binding is accepted; other letters (including 'A') are rejected. */
#define A7R3P_A7R3A_SD_PF_LETTER    'E'

/* Flat directory enumeration (PRFILE2 FindFirst/FindNext) for existence. */
#define A7R3P_A7R3A_DIR_FIND_INFO_SIZE 2112u
#define A7R3P_A7R3A_DIR_MAX_ENTRIES    4096u
#define A7R3P_A7R3A_DIR_END_CODE       2   /* 0=match, 2=no more/not found, else error */

/* ---- ARM EABI syscall numbers (Linux 3.0.27, A7R3A) --------------------- */
#define A7R3P_A7R3A_SYS_READ        3
#define A7R3P_A7R3A_SYS_WRITE       4
#define A7R3P_A7R3A_SYS_OPEN        5
#define A7R3P_A7R3A_SYS_CLOSE       6
#define A7R3P_A7R3A_SYS_FSYNC       118
#define A7R3P_A7R3A_SYS_INIT_MODULE 128
#define A7R3P_A7R3A_SYS_MOUNT       21   /* ARM EABI mount(2)            */
#define A7R3P_A7R3A_SYS_LSTAT64     196  /* ARM EABI lstat64(2)          */
#define A7R3P_A7R3A_STAT64_MODE_OFF 16u  /* ARM struct stat64 st_mode    */
#define A7R3P_A7R3A_S_IFMT          0xF000u
#define A7R3P_A7R3A_S_IFDIR         0x4000u
#define A7R3P_A7R3A_SYS_NANOSLEEP   162
#define A7R3P_A7R3A_SYS_UNLINK      10
#define A7R3P_A7R3A_EINTR           4
#define A7R3P_A7R3A_ENOENT          2
#define A7R3P_A7R3A_ENOTDIR         20
#define A7R3P_A7R3A_EEXIST          17

/* O_WRONLY|O_CREAT|O_EXCL = 1|0100|0200 = 0301 octal (193, 0xC1) on ARM Linux.
 * O_EXCL (0200, 128 decimal) makes creation fail if anything (including a
 * symlink) already sits at the fixed tmpfs path.  Callers MUST unlink the
 * fixed path first and must not fall back to a non-exclusive open. */
#define A7R3P_A7R3A_STAGE_FLAGS     0000301
#define A7R3P_A7R3A_STAGE_MODE      0644

/* FL4 ABI probe pseudo-descriptors (kmod/fl4/fl4_abi.h).  A zero-length
 * write() to these numbers is answered by the loaded FL4 write() hook. */
#define A7R3P_A7R3A_FD_ABI          0x7E5Fu
#define A7R3P_A7R3A_FD_STAT         0x7E59u
#define A7R3P_A7R3A_ABI_EXPECTED    3L

/* ---- libInfraFsys.so exported offsets, Thumb bit included ---------------- */
#define A7R3P_FSYS_OFF_GET_DRV      0x00016AF1UL
#define A7R3P_FSYS_OFF_GET_MUTEX    0x00016A11UL
#define A7R3P_FSYS_OFF_UNLOCK       0x00024F09UL
#define A7R3P_FSYS_OFF_GET_MOUNTS   0x00017D71UL
#define A7R3P_FSYS_OFF_SET_CTX      0x0002501DUL
#define A7R3P_FSYS_OFF_FOPEN        0x0002CB85UL
#define A7R3P_FSYS_OFF_FREAD        0x0002CC31UL
#define A7R3P_FSYS_OFF_FCLOSE       0x0002C9F9UL
#define A7R3P_FSYS_OFF_FWRITE       0x0002CD75UL
#define A7R3P_FSYS_OFF_FSYNC        0x0002CD55UL
#define A7R3P_FSYS_OFF_PRFILE_FSFIRST 0x0002033DUL
#define A7R3P_FSYS_OFF_PRFILE_FSNEXT  0x00020531UL
/* Fsys_Mount: A7R3A libInfraFsys.so exported Thumb offset (value includes
 * bit0).  Evidence build/sd-mount-re/FINDINGS.md: real top-level mount API,
 * takes its own per-device + list locks; callers must NOT hold an Fsys lock.
 * The call may legitimately write FAT metadata (PRFILE_Mount). */
#define A7R3P_FSYS_OFF_MOUNT         0x00017121UL
/* One explicit A-only request (production-style): high byte 'A' forces the
 * preferred drive letter, 0x100 is the production GREC/recovery option.
 * NEVER omit the high byte (Fsys_Mount would auto-pick another free letter)
 * and never pass another device path. */
#define A7R3P_FSYS_MOUNT_DEV_PATH    "/dev/mmcb"
#define A7R3P_FSYS_MOUNT_FLAGS       0x41000100u /* ('A'<<24) | 0x00000100 */

/* ---- libdl-2.11.2.so offsets (Thumb bit included) ------------------------ */
#define A7R3P_LIBDL_OFF_DLOPEN      0x00000BB1UL
#define A7R3P_LIBDL_OFF_DERROR      0x00000DEDUL
#define A7R3P_RTLD_NOW              2

/* ---- driver object offsets (inherited from a7r3_lut.c / a7r3_config.c) --- */
#define A7R3P_DRV_OFF_PF            0x00AUL
#define A7R3P_DRV_OFF_CTX           0x250UL
#define A7R3P_DRV_OFF_FS_TYPE       0x920UL
#define A7R3P_DRV_OFF_NAME          0x954UL
#define A7R3P_DRV_OFF_STATE_PTR     0x135CUL
#define A7R3P_DRV_MIN_READABLE      0x980UL
#define A7R3P_DRV_STATE_BUSY_MASK   0x140u

/* ---- /proc parsing limits ------------------------------------------------- */
#define A7R3P_A7R3A_MAPS_MAX_RANGES 2048u
#define A7R3P_A7R3A_MAPS_MAX_BYTES  (1024u * 1024u)
#define A7R3P_A7R3A_MOUNTS_MAX_BYTES (64u * 1024u)
#define A7R3P_A7R3A_MODULES_MAX_BYTES (64u * 1024u)
#define A7R3P_A7R3A_LINE_MAX        512u

/* ---- Fsys ABI types (same signatures as local/modules/a7r3_config.c) ---- */
typedef int (*a7r3p_fsys_get_drv_fn)(const char *root, void **out_drv);
typedef int (*a7r3p_fsys_get_mutex_fn)(const char *device_name);
typedef int (*a7r3p_fsys_unlock_fn)(int mutex_id);
typedef unsigned (*a7r3p_fsys_mounts_fn)(void);
typedef void (*a7r3p_fsys_set_ctx_fn)(void *ctx);
typedef void *(*a7r3p_pf2_fopen_fn)(const char *path, const char *mode);
typedef uint32_t (*a7r3p_pf2_fread_fn)(void *buf, uint32_t size,
                                       uint32_t count, void *fp);
typedef uint32_t (*a7r3p_pf2_fwrite_fn)(const void *buf, uint32_t size,
                                        uint32_t count, void *fp);
typedef int (*a7r3p_pf2_fclose_fn)(void *fp);
typedef int (*a7r3p_pf2_fsync_fn)(void *fp);
typedef int (*a7r3p_prfile_fsfirst_fn)(void *drv, const char *pattern,
                                       unsigned attr, void *find_info);
typedef int (*a7r3p_prfile_fsnext_fn)(void *drv, void *find_info);
typedef void *(*a7r3p_dlopen_fn)(const char *path, int flags);
/* Fsys_Mount ABI (build/sd-mount-re/FINDINGS.md): path string, flags with the
 * preferred drive letter in the high byte, optional out letter, optional
 * boot_info (NULL is supported).  Returns an int Fsys status (0 success). */
typedef int (*a7r3p_fsys_mount_fn)(const char *path, uint32_t flags,
                                   uint8_t *out_letter, void *boot_info);

struct a7r3p_a7r3a_fsys_ops {
    a7r3p_fsys_get_drv_fn       get_drv;
    a7r3p_fsys_get_mutex_fn     get_mutex;
    a7r3p_fsys_unlock_fn        unlock_dev;
    a7r3p_fsys_mounts_fn        get_mount_drives;
    a7r3p_fsys_set_ctx_fn       set_ctx;
    a7r3p_pf2_fopen_fn          fopen;
    a7r3p_pf2_fread_fn          fread;
    a7r3p_pf2_fclose_fn         fclose;
    a7r3p_pf2_fwrite_fn         fwrite;
    a7r3p_pf2_fsync_fn          fsync;
    a7r3p_prfile_fsfirst_fn     prfile_fsfirst;
    a7r3p_prfile_fsnext_fn      prfile_fsnext;
    /* Appended (existing offsets unchanged).  Active one-shot mount experiment:
     * resolved from libInfraFsys.so base + A7R3P_FSYS_OFF_MOUNT and called at
     * most once from wait_init's detail-10 light wait, A only. */
    a7r3p_fsys_mount_fn         fsys_mount;
};

/* One readable mapping of /proc/self/maps, [lo, hi); writable = 'w' bit. */
struct a7r3p_a7r3a_map_range {
    uintptr_t lo;
    uintptr_t hi;
    uint32_t writable;
};

struct a7r3p_a7r3a_maps {
    uint32_t range_count;
    uintptr_t fsys_base;   /* lowest mapping whose ELF basename is libInfraFsys.so */
    uintptr_t libdl_base;  /* lowest mapping whose ELF basename is libdl-2.11.2.so */
    struct a7r3p_a7r3a_map_range ranges[A7R3P_A7R3A_MAPS_MAX_RANGES];
    /* Appended (existing offsets unchanged): lowest mapping whose ELF basename
     * is viewUnified2.so, 0 when that library is not mapped yet.  Used by the
     * EXEC-trigger wait before any Fsys/SD access. */
    uintptr_t vu2_base;
};

/* All state of one port instance.  Zero-initialise it.  The Fsys function
 * table is filled by a7r3p_a7r3a_init() on the device, or by a host test
 * harness before calling a7r3p_a7r3a_select_drive(). */
struct a7r3p_a7r3a_dev {
    struct a7r3p_a7r3a_fsys_ops fsys;   /* resolved Fsys entry points        */
    int selected;                       /* 1 = one /dev/mmc* FAT drive found */
    int lock_poisoned;                  /* 1 = get_mutex<0 etc: no more Fsys */
    int drive_index;                    /* 0..25 = 'A'..'Z'                  */
    char drive_letter;
    char pf_letter;                     /* must be A7R3P_A7R3A_SD_PF_LETTER 'E' */
    char dev_name[64];                  /* verified /dev/mmc... name         */
    uint32_t dev_name_len;
    uint32_t fs_type;                   /* verified drv+0x920 byte           */
    int fl4_verified;                   /* this boot: init_module+probes ok  */
    int log_fresh;                      /* set only after this load unlinked the old addon.log */
    void *plugin_handle;                /* non-NULL only after dlopen ok     */
    struct a7r3p_a7r3a_maps maps;       /* latest /proc/self/maps snapshot   */
    a7r3p_dlopen_fn dlopen_fn;          /* base+0xBB1, resolved lazily       */
    char *(*dlerror_fn)(void);          /* base+0xDED, diagnostic only       */
    /* FL4 load diagnostics (appended; existing field offsets unchanged).
     * fl4_step = last stage reached (A7R3P_FL4_STEP_* below);
     * fl4_rc   = last init_module/ABI/STAT syscall return (negative errno <-1>);
     * fl4_aux  = 1 if /proc/modules listing matched after init_module. */
    uint32_t fl4_step;
    int32_t fl4_rc;
    uint32_t fl4_aux;
    /* /tmp_bt tmpfs ensure diagnostics (appended; existing offsets unchanged).
     * ensure_step = last stage reached (A7R3P_ENSURE_STEP_*);
     * ensure_rc   = lstat/mount syscall return, or mode/mount-state value. */
    uint32_t ensure_step;
    int32_t ensure_rc;
};

/* ARMED smoke unique result: ensure /tmp_bt tmpfs failed before policy boot.
 * Deliberately distinct from the official 0..15 a7r3p_result codes; no STATE
 * has been written and no init_module/dlopen happened when this is returned. */
#define A7R3P_RES_FAIL_ENSURE_TMPFS 16
/* ARMED EXEC-trigger wait refused, timed out before PATCHED, or the hook was
 * otherwise never hit: returned before wait_init/ensure/boot, so NO Fsys/SD/
 * FL4/dlopen call happened and no tmpfs marker was written.  In-RAM
 * diagnostics: a7r3p_g_exec_diag (state/rounds/last_rc) and
 * a7r3p_g_smoke_last_rc == this code. */
#define A7R3P_RES_NO_EXEC_TRIGGER 17

/* Experimental: in the detail-10 light wait, occasionally try get_drv("A:\\")
 * directly (only drive A, full mmc/fs/PF validation, no get_mount_drives mask
 * gate).  Default OFF; the experimental ARMED DSO builds with it set to 1. */
#ifndef A7R3P_EARLY_GET_DRV_PROBE
#define A7R3P_EARLY_GET_DRV_PROBE 0
#endif

/* Readiness wait diagnostics (glue BSS; survives repeat init calls because
 * a7r3p_a7r3a_init() zeroes dev on each attempt). */
struct a7r3p_a7r3a_init_diag {
    uint32_t attempts;         /* actual a7r3p_a7r3a_init() calls             */
    uint32_t poll_rounds;      /* readiness loop rounds                        */
    uint32_t last_fail_stage;  /* A7R3P_INIT_FAIL_* of last failed round       */
    uint32_t last_maps_flags;  /* bit0=libInfraFsys mapped, bit1=libdl mapped */
    uint32_t at_boot_cs;       /* /proc/uptime centiseconds when wait started  */
    uint32_t init_ready_cs;    /* uptime cs when init finally succeeded (or 0) */
    uint32_t init_elapsed_ms;  /* time spent in wait_init (success or timeout) */
    uint32_t last_init_fail_detail; /* last failed init code; kept after success */
    uint32_t light_checks;     /* light get_mount_drives() wait polls           */
    uint32_t early_get_drv_attempts; /* direct A-only get_drv probes           */
    uint32_t early_get_drv_ok;       /* 1 if such a probe became ready         */
    uint32_t early_get_drv_ok_cs;    /* /proc/uptime cs of that success        */
    /* Appended active SD mount experiment diagnostics (offsets above unchanged).
     * mount_attempted = 1 iff the single Fsys_Mount call was actually made
     * (never more than once per wait_init); mount_before/mount_after are the
     * get_mount_drives() masks immediately before/after the call;
     * mount_rc = Fsys_Mount return value; mount_letter = the uint8_t out
     * letter as an ASCII code (0 if it was not written); mount_after_cs =
     * /proc/uptime centiseconds when the after mask was read. */
    uint32_t mount_attempted;
    uint32_t mount_before;
    int32_t  mount_rc;
    uint32_t mount_letter;
    uint32_t mount_after;
    uint32_t mount_after_cs;
};
#define A7R3P_INIT_DETAIL_GET_MOUNTS_EMPTY 10u /* get_mount_drives had no A bit */

/* Read /proc/uptime's first number as centiseconds (0 on parse failure).
 * Diagnostic only; no side effects. */
uint32_t a7r3p_a7r3a_uptime_cs(void);
#define A7R3P_INIT_FAIL_MAPS         1u /* /proc/self/maps read/parse failed  */
#define A7R3P_INIT_FAIL_NO_FSYS      2u /* libInfraFsys.so not mapped yet     */
#define A7R3P_INIT_FAIL_NO_DL        3u /* libdl-2.11.2.so not mapped yet     */
#define A7R3P_INIT_FAIL_INIT         4u /* both mapped, init still failed     */

/* /tmp_bt ensure step codes. */
#define A7R3P_ENSURE_STEP_ENTER         1u /* entered ensure_tmp_bt            */
#define A7R3P_ENSURE_STEP_ALREADY_TMPFS 2u /* last /tmp_bt already tmpfs (OK)  */
#define A7R3P_ENSURE_STEP_STAT          3u /* lstat64 /tmp_bt check            */
#define A7R3P_ENSURE_STEP_MOUNT         4u /* raw mount(21) attempted          */
#define A7R3P_ENSURE_STEP_VERIFY        5u /* post-mount /proc/mounts recheck  */
#define A7R3P_ENSURE_STEP_OK            6u /* tmpfs confirmed (mounted/now)    */

/* FL4 debug step codes (stored in dev->fl4_step; also emitted in the ARMED
 * smoke result file when nonzero: FL4_STEP=... FL4_RC=... FL4_AUX=...). */
#define A7R3P_FL4_STEP_ENTER         1u /* entered load_fl4                  */
#define A7R3P_FL4_STEP_ARGS          2u /* args/length/re-load checks passed */
#define A7R3P_FL4_STEP_SHA           3u /* SHA-256 matched                   */
#define A7R3P_FL4_STEP_INIT_MODULE   4u /* init_module(128) attempted/failed */
#define A7R3P_FL4_STEP_MODULE_LISTED 5u /* /proc/modules check failed        */
#define A7R3P_FL4_STEP_ABI_PROBE     6u /* write(0x7E5F,0,0) failed/rc!=3    */
#define A7R3P_FL4_STEP_STAT_PROBE    7u /* write(0x7E59,0,0) failed/rc!=0    */
#define A7R3P_FL4_STEP_VERIFIED      8u /* all checks passed                 */

/* 1 only if A7R3P_CONFIRMED_FAT_FS_TYPE is an 8-bit, non-TNTFS value. */
int a7r3p_a7r3a_fat_confirmed(void);

/* Strict flat protocol file name (the 8 names listed in the design). */
int a7r3p_a7r3a_name_allowed(const char *name);

/* Pure device gate: strict /dev/mmc* name + positive confirmed FAT value.
 * Always 0 with the default (unconfirmed) constant; TNTFS 0x10 always 0. */
int a7r3p_a7r3a_drive_allowed(const char *name, uint32_t name_len,
                              uint32_t fs_type);

/* Read /proc/self/maps into a fresh snapshot.  Returns 1 on success, 0 on
 * any I/O/parse/limit error (fail closed; the snapshot is then cleared). */
int a7r3p_a7r3a_maps_load(struct a7r3p_a7r3a_maps *maps);

/* 1 if [p, p+len) is wholly inside one readable mapping, p >= 0x8000, no
 * pointer overflow and len > 0. */
int a7r3p_a7r3a_maps_readable(const struct a7r3p_a7r3a_maps *maps,
                              const void *p, uint32_t len);

/* Same bounds but require the mapping's 'w' bit (used for drv+0x254 cache
 * invalidation before FindFirst). */
int a7r3p_a7r3a_maps_writable(const struct a7r3p_a7r3a_maps *maps,
                              const void *p, uint32_t len);

/* Resolve libInfraFsys.so + libdl-2.11.2.so from maps and select one drive.
 * With the unconfirmed FAT sentinel this returns 0 WITHOUT any syscall or
 * Fsys call.  On the device this is the only supported entry point. */
int a7r3p_a7r3a_init(struct a7r3p_a7r3a_dev *dev);

/* Test/harness seam: like a7r3p_a7r3a_init() after Fsys pointers are known,
 * but using dev->fsys as already filled and not resolving libdl.  On the
 * device a7r3p_a7r3a_init() calls this internally.  Returns 1 if a drive was
 * selected and is allowed. */
int a7r3p_a7r3a_select_drive(struct a7r3p_a7r3a_dev *dev);

/* Fill *port with the 10 callbacks and ctx=dev.  Returns 1 if dev and port
 * are non-NULL (all callbacks are always present; unavailable actions fail
 * at call time). */
int a7r3p_a7r3a_make_port(struct a7r3p_a7r3a_dev *dev,
                          struct a7r3p_port *port);

/* ARMED smoke result marker (RAM only).  Requires the strict last-/tmp_bt
 * tmpfs check, then unlink + O_WRONLY|O_CREAT|O_EXCL the fixed path
 * A7R3P_A7R3A_SMOKE_RESULT_PATH, write "ARMED_RC=<rc>\n", fsync and close.
 * Makes NO Fsys/SD/Flash call.  Returns 0 on success, -1 otherwise.  The
 * default unarmed preload candidate never calls this; only the explicitly
 * armed smoke build calls it after a7r3p_boot() has returned (all drive
 * locks released / no lock held). */
int a7r3p_a7r3a_write_smoke_result(int rc);

/* Extended ARMED-smoke marker: same file/protocol as above, but when
 * fl4_step != 0 appends "FL4_STEP=<u>\nFL4_RC=<signed>\nFL4_AUX=<u>\n" after
 * the first "ARMED_RC=<rc>\n" line.  Used only by the ARMED smoke glue after
 * a7r3p_boot() returns; still RAM/tmpfs-only and no Fsys/SD call. */
int a7r3p_a7r3a_write_smoke_result_detail(int rc, uint32_t fl4_step,
                                          int32_t fl4_rc, uint32_t fl4_aux,
                                          uint32_t ensure_step,
                                          int32_t ensure_rc);

/* Extended detail struct used by the ARMED glue: adds true-cold readiness
 * timing (from /proc/uptime centiseconds) to the marker file. */
struct a7r3p_a7r3a_smoke_detail {
    uint32_t fl4_step;
    int32_t fl4_rc;
    uint32_t fl4_aux;
    uint32_t ensure_step;
    int32_t ensure_rc;
    uint32_t init_attempts;
    uint32_t init_rounds;
    uint32_t init_light_checks;
    uint32_t init_start_cs;
    uint32_t init_ready_cs;
    uint32_t init_ms;
    uint32_t total_ms;
    uint32_t early_get_drv_attempts;
    uint32_t early_get_drv_ok;
    uint32_t early_get_drv_ok_cs;
    /* EXEC-trigger diagnostics (appended; existing field offsets unchanged).
     * Emitted as EXEC_STATE=/EXEC_ROUNDS=/EXEC_PATCH_CS=/EXEC_HIT_CS=/
     * EXEC_HIT=/EXEC_HIT_COUNT=/EXEC_WAIT_MS= when any of them is non-zero. */
    uint32_t exec_state;
    uint32_t exec_rounds;
    uint32_t exec_patch_cs;
    uint32_t exec_hit_cs;
    uint32_t exec_hit;
    uint32_t exec_hit_count;
    uint32_t exec_wait_ms;
    /* Active mount experiment diagnostics (appended; earlier offsets unchanged).
     * Emitted as MOUNT_ATTEMPTED=/MOUNT_BEFORE=/MOUNT_RC=/MOUNT_LETTER=/
     * MOUNT_AFTER=/MOUNT_AFTER_CS= when any of them is non-zero. */
    uint32_t mount_attempted;
    uint32_t mount_before;
    int32_t  mount_rc;
    uint32_t mount_letter;
    uint32_t mount_after;
    uint32_t mount_after_cs;
};
int a7r3p_a7r3a_write_smoke_result_info(int rc,
                                        const struct a7r3p_a7r3a_smoke_detail *d);

/* Ensure the LAST exact /tmp_bt mount is tmpfs.  If none is mounted and
 * /tmp_bt is an existing real directory (lstat64, never mkdir), attempt the
 * single raw ARM EABI mount(21, "tmpfs", "/tmp_bt", "tmpfs", 0, "size=16M")
 * and re-read /proc/mounts to confirm.  Already non-tmpfs, missing/non-dir,
 * or any failed syscall returns 0 (fail closed).  Returns 1 on success.
 * Only the fixed /tmp_bt path is ever touched; no other path is mounted.
 * Records ensure_step/ensure_rc in dev when dev is non-NULL. */
int a7r3p_a7r3a_ensure_tmp_bt(struct a7r3p_a7r3a_dev *dev);

/* Readiness retry for true-cold im.elf: early libraries may not be mapped yet
 * when the worker wakes.  Each round re-reads /proc/self/maps; only when BOTH
 * libInfraFsys.so and libdl-2.11.2.so are present does it call
 * a7r3p_a7r3a_init().  If init fails (e.g. transient Fsys state) it retries
 * after poll_ms (up to max_rounds total).  init itself only reads /proc and
 * does lock/unlock-paired Fsys look-ups; it never writes SD/STATE and never
 * calls init_module or dlopen.
 *
 * ACTIVE MOUNT EXPERIMENT (evidence build/sd-mount-re/FINDINGS.md): after a
 * full init has failed with detail 10 (get_mount_drives has no A bit) and
 * this function is in its detail-10 light wait, it may make ONE bounded
 * Fsys_Mount call --
 *   dev->fsys.fsys_mount(A7R3P_FSYS_MOUNT_DEV_PATH, A7R3P_FSYS_MOUNT_FLAGS,
 *                        &out_letter, NULL)
 * -- only while the mask still lacks A.  It is never called from the UI/EXEC
 * hook, never with an outer Fsys lock held, never for another drive/path and
 * never retried/format/unmounted in the same wait_init.  A normal Fsys_Mount
 * reaches the real FAT driver (PrFILE_Mount) and may legitimately write FAT
 * metadata.  If the call fails or the mask still lacks A afterwards, the
 * existing fail-closed light-wait/timeout behaviour is unchanged.
 * Returns 1 with dev populated on success; 0 on timeout with diagnostics in
 * *diag (if non-NULL). */
int a7r3p_a7r3a_wait_init(struct a7r3p_a7r3a_dev *dev, uint32_t poll_ms,
                          uint32_t max_rounds,
                          struct a7r3p_a7r3a_init_diag *diag);

/* ---- EXEC-triggered ARMED preload (A7R3A viewUnified2 CertificationLogo) --
 *
 * R3 reference: preload mode waits for viewUnified2.so and patches the
 * CertificationLogo vtable in RAM only after BOTH slots equal their relocated
 * stock values.  The A7R3A offsets below were located statically and the
 * relocated stock runtime words were verified read-only on an A7R3A
 * (see build/exec-hook-re/FINDINGS.md); these are NOT the R3 constants
 * (R3: 0x88D898/0x88D8B8/0x4371B9/0x4371AD and must never be used here).
 *
 * The worker calls a7r3p_a7r3a_wait_exec_trigger() BEFORE any Fsys init / SD
 * access.  It reads only /proc/self/maps and /proc/uptime, sleeps, and writes
 * the two hook pointers into the relocated vtable only after exact stock
 * verification.  Refusal/timeout returns 0 without touching Fsys/SD/FL4/
 * dlopen and without installing anything. */
#define A7R3P_VU2_SLOT_DIS_VA    0x0088D9E0UL /* CertificationLogo vtable +0x48 */
#define A7R3P_VU2_SLOT_EXEC_VA   0x0088DA00UL /* CertificationLogo vtable +0x68 */
#define A7R3P_VU2_STOCK_DIS      0x004372EDUL /* R_ARM_RELATIVE addend, Thumb entry 0x4372EC */
#define A7R3P_VU2_STOCK_EXEC     0x004372E1UL /* R_ARM_RELATIVE addend, Thumb entry 0x4372E0 */
#ifndef A7R3P_EXEC_POLL_MS
#  define A7R3P_EXEC_POLL_MS      200u     /* R3-style poll interval          */
#endif
#ifndef A7R3P_EXEC_TIMEOUT_MS
#  define A7R3P_EXEC_TIMEOUT_MS   600000u  /* arming-phase timeout (R3 value) */
#endif
/* Compile-time hard round cap for the arming phase (no runtime division, so
 * no __aeabi_uidiv import is introduced). */
#define A7R3P_EXEC_MAX_ROUNDS \
    ((A7R3P_EXEC_TIMEOUT_MS + A7R3P_EXEC_POLL_MS - 1u) / A7R3P_EXEC_POLL_MS)

/* Result of inspecting the two slots (pure; no memory access, no Fsys):
 *   PATCH      both words exactly equal base+stock -> safe to install hooks
 *   WAIT       both are each stock-raw or stock-relocated: relocation still
 *              in progress (R3 logic: raw or half-relocated -> keep waiting)
 *   UNWRITABLE the slots are not inside wr-mapped memory (refuse, never wait)
 *   REFUSE     at least one word is neither its raw addend nor its relocated
 *              stock pointer: different firmware/build, do not patch
 *   WRITE_FAIL hooks did not read back exactly after the two stores
 *   SLEEP_FAIL wait poll nanosleep failed (non-EINTR): fail closed, no Fsys
 */
#define A7R3P_VU2_PATCH            0
#define A7R3P_VU2_WAIT             1
#define A7R3P_VU2_UNWRITABLE      (-1)
#define A7R3P_VU2_REFUSE          (-2)
#define A7R3P_VU2_WRITE_FAIL      (-3)
#define A7R3P_VU2_SLEEP_FAIL      (-4)
int a7r3p_a7r3a_vu2_classify(uint32_t load_base, uint32_t dis_word,
                             uint32_t exec_word, int writable);

/* Same classification on caller-supplied slot pointers ("injected buffers"
 * for host tests).  Only when the result is PATCH does it store exec_hook in
 * the EXEC slot and dis_hook in the DIS slot (R3 order), then read both back.
 * The hook words are stored exactly as given (Thumb bit included on ARM).
 * Caller guarantees the pointers are readable (wait_exec_trigger requires
 * maps_readable for both slot ranges before ANY dereference); when
 * writable==0 this function returns UNWRITABLE without touching the words. */
int a7r3p_a7r3a_vu2_patch_words(uint32_t load_base, volatile uint32_t *dis,
                                volatile uint32_t *ex, int writable,
                                uint32_t dis_hook, uint32_t exec_hook);

/* EXEC wait state, observable in the marker as EXEC_STATE= and in the glue
 * BSS (a7r3p_g_exec_diag) when no marker can be written. */
#define A7R3P_EXEC_STATE_IDLE       0u /* never started (BSS zero)             */
#define A7R3P_EXEC_STATE_WAIT_MAP   1u /* no map yet, or base mapped but slots */
                                       /* not readable in maps: retry, no read */
#define A7R3P_EXEC_STATE_WAIT_RELOC 2u /* mapped; slots raw/half-relocated     */
#define A7R3P_EXEC_STATE_PATCHED    3u /* hooks installed; waiting for EXEC    */
#define A7R3P_EXEC_STATE_HIT        4u /* EXEC hook fired; boot proceeds       */
#define A7R3P_EXEC_STATE_REFUSED    5u /* unexpected value / unwritable / fail */
#define A7R3P_EXEC_STATE_TIMEOUT    6u /* arming-phase timeout before PATCHED  */
#define A7R3P_EXEC_STATE_SLEEP_FAIL 7u /* poll nanosleep failed: fail closed   */

struct a7r3p_a7r3a_exec_diag {
    uint32_t state;       /* A7R3P_EXEC_STATE_*                                   */
    uint32_t rounds;      /* wait poll iterations performed (200 ms each)         */
    uint32_t patch_cs;    /* /proc/uptime centiseconds when hooks were installed  */
    uint32_t hit_cs;      /* /proc/uptime centiseconds when hit flag was observed */
    uint32_t hit;         /* 1 after the worker observed the EXEC trigger flag    */
    uint32_t hit_count;   /* EXEC hook invocations observed at hit time (>=1)     */
    uint32_t wait_ms;     /* poll start -> hit, milliseconds (0 if not hit)       */
    int32_t  last_rc;     /* last A7R3P_VU2_* classification result               */
};

/* EXEC hook pair installed into the RAM vtable by wait_exec_trigger().
 * DIS always returns 0 (never disabled, like R3 pre_dis_hook).  EXEC bumps the
 * hit counter, stores the atomic trigger flag and returns 1 (like the stock
 * Thumb EXEC path).  Idempotent; they only touch BSS and never block/call
 * out.  Declared here so host tests can invoke them and offline symbol audits
 * can verify the Thumb low bits. */
int a7r3p_a7r3a_pre_dis_hook(void *self);
int a7r3p_a7r3a_pre_exec_hook(void *self);

/* Wait for viewUnified2.so, verify both CertificationLogo slots and install
 * the in-RAM hooks; then wait until the EXEC hook sets its atomic flag.
 * poll_ms = wait poll interval, timeout_ms = arming-phase timeout (0 = use
 * A7R3P_EXEC_TIMEOUT_MS; the glue passes A7R3P_EXEC_POLL_MS /
 * A7R3P_EXEC_TIMEOUT_MS explicitly and A7R3P_EXEC_MAX_ROUNDS is the
 * compile-time hard round cap).  Only
 * /proc/self/maps, /proc/uptime and nanosleep are used; NO Fsys, SD, FL4 or
 * dlopen call happens here.  A slot word is read only when BOTH slot ranges
 * are maps_readable in the same snapshot; mapped-but-unreadable stays a
 * bounded WAIT_MAP (no dereference), readable-but-unwritable is passed as
 * writable=0 -> UNWRITABLE -> REFUSED.  The hit flag is accepted only after
 * patched==1 (hooks installed by this call).  A failed nanosleep returns 0
 * with state SLEEP_FAIL / last_rc A7R3P_VU2_SLEEP_FAIL.  Returns 1 only once
 * the EXEC hook has fired (diag->state == A7R3P_EXEC_STATE_HIT); 0 on
 * REFUSED/TIMEOUT/SLEEP_FAIL (then no Fsys action may follow).  After
 * PATCHED it waits for the user's EXEC press without timeout (the live hook
 * only sets the flag; the worker still has to run wait_init/ensure/boot once,
 * after the hit). */
int a7r3p_a7r3a_wait_exec_trigger(struct a7r3p_a7r3a_dev *dev,
                                  uint32_t poll_ms, uint32_t timeout_ms,
                                  struct a7r3p_a7r3a_exec_diag *diag);

/* ---- callbacks, also directly callable by the host tests ---------------- */
int a7r3p_a7r3a_drive_is_allowed(void *ctx);
int a7r3p_a7r3a_sd_available(void *ctx);
int a7r3p_a7r3a_path_exists(void *ctx, const char *name);
int a7r3p_a7r3a_read_file(void *ctx, const char *name, uint8_t *buf,
                          uint32_t cap, uint32_t *out_len);
int a7r3p_a7r3a_write_file(void *ctx, const char *name, const uint8_t *buf,
                           uint32_t len);
int a7r3p_a7r3a_load_fl4(void *ctx, const uint8_t *image, uint32_t len,
                         const uint8_t sha256[32]);
int a7r3p_a7r3a_dlopen_plugin(void *ctx, const uint8_t *image, uint32_t len,
                              const uint8_t sha256[32]);
int a7r3p_a7r3a_grace_wait(void *ctx, uint32_t ms);
int a7r3p_a7r3a_health_check(void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* A7R3P_A7R3A_PORT_H */
