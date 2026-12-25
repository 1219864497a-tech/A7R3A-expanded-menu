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
 * calls init_module or mount.  Returns 1 with dev populated on success; 0 on
 * timeout with diagnostics in *diag (if non-NULL). */
int a7r3p_a7r3a_wait_init(struct a7r3p_a7r3a_dev *dev, uint32_t poll_ms,
                          uint32_t max_rounds,
                          struct a7r3p_a7r3a_init_diag *diag);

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
