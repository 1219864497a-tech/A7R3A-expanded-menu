/* A7R3A "FL4" four-pipeline LUT kernel module.
 *
 * Ported from the A7R3 v3.10 design to ILCE-7RM3A fw 1.00 (build
 * 37161_01.2021032401).  Every patch site below was derived from the A7R3A
 * av-cam.bin (extracted from n3:/av-cam.bin), not by shifting A7R3 addresses:
 *
 *   hook         A7R3A VA      length  how it was found
 *   -----------  ------------  ------  -------------------------------------
 *   coord        0x63D8FBDE    12      A7R3 12-byte tail matched except the
 *                                      first bl displacement; the callee and
 *                                      the tail block are decoded from this
 *                                      image (0x63AD770C / 0x63D8FE04).
 *   grid         0x63D926F2    12      full prologue byte-identical; the whole
 *                                      function body is reproduced in C.
 *   preview gam  0x63DBACD2    14      14 bytes byte-identical; resumes at
 *                                      0x63DBACE4 (after the blx memcpy).
 *   photo gam A  0x63B7ABE2    12      copies [96x10-bit gamma][9-word axis]
 *                                      into ctx+0x1D7C (CAP parameter ctx).
 *   photo gam B  0x63B7CFF6    12      same copy idiom, other caller chain.
 *
 * Only DRAM is touched (the module itself is loaded from /tmp_bt tmpfs and
 * patches the loaded av-cam image).  A cold boot restores everything.
 *
 * Copyright (c) 2026 A7R3A FL4 port.  GPL-3.0-only.
 */

#include <stdint.h>
#include <stddef.h>

#include "fl4_abi.h"
#include "fl4_data.h"
#include "a7r3_staple_data.h"

/* ------------------------------------------------------------------ */
/* A7R3A av-cam.bin (base 0x635C6000) hook addresses                  */
/* ------------------------------------------------------------------ */
#define SITE_COORD   0x63D8FBDEu
#define SITE_GRID    0x63D926F2u
#define SITE_PGAMMA  0x63DBACD2u
#define SITE_PHOTOA  0x63B7ABE2u
#define SITE_PHOTOB  0x63B7CFF6u

/* A7R3A fw1.00 av-cam PP Detail state (analysis: 0x64611836..3c, order
 * Mode, Level, VH, BW, Limit, Crisp, Hi).  These are kernel-module VAs
 * (written via probe_kernel_write), not process memory. */
#define A7CAM_DETAIL_STATE    0x64611836u
#define A7CAM_DETAIL_COPY_A   (0x64326D70u + 0x1BEu)
#define A7CAM_DETAIL_COPY_B   (0x64334BB0u + 0x1BEu)

/* v2.4.2: Creative Style Sharpness (PP=off path) must not add to the LUT
 * Detail override.  state 0x64611D5A = base+0x6E2; its active snapshot
 * copy is 0x6419F150+0x112 (reader packer 0x63B72818).  We deliberately do
 * NOT touch B+0x6E2: live sampling showed that byte is not the CS sharpness
 * value (it changed to 0xf0 independently), so no blind write there. */
#define A7CAM_CS_SHARP_STATE  0x64611D5Au
#define A7CAM_CS_SHARP_SNAP_B 0x6419F262u

#define SITE_COUNT   5u

#define NR_WRITE     4u          /* __NR_write on ARM EABI */

typedef uint32_t GridRow[A7R3_LUT_STRENGTH_MAX][405];

/* One publish_grid bank is A7R3_LUT_STRENGTH_MAX * 1620 B.  ABI v1 shipped
 * 10 strength steps; ABI v2 widened the range to 1..20, so the strength slot
 * count must follow the ABI or strength 11..20 overwrites the other bank. */
_Static_assert(sizeof(GridRow) == A7R3_LUT_STRENGTH_MAX * 405u * 4u,
               "publish_grid strength slot count");

/* ------------------------------------------------------------------ */
/* external kernel symbols                                            */
/* ------------------------------------------------------------------ */
extern unsigned long kallsyms_lookup_name(const char *name);
extern int printk(const char *fmt, ...);
extern int stop_machine(int (*fn)(void *), void *data, const void *cpus);
extern void on_each_cpu(void (*func)(void *), void *info, int wait);

/* stubs (fl4_stubs.S) */
extern void fl4_entry_coord(void);
extern void fl4_entry_pgamma(void);
extern void fl4_entry_photoa(void);
extern void fl4_entry_photob(void);

/* hook bodies */
void fl4_coord_apply(uint32_t c, uint32_t b);
void fl4_grid_adapter(uint8_t *dest, const uint8_t *compact);
void fl4_gamma_preview(uint32_t *dest, const uint32_t *native);
void fl4_gamma_photo_a(uint32_t *dest, const uint32_t *native);
void fl4_gamma_photo_b(uint32_t *dest, const uint32_t *native);

/* ------------------------------------------------------------------ */
/* live state                                                         */
/* ------------------------------------------------------------------ */
static A7r3LookSlotPacket catalog[A7R3_LUT_MAX_DYN_LOOKS];
static uint32_t catalog_count;
static uint32_t catalog_digest;
static uint32_t staging_count;
static uint32_t staged_n;
static uint8_t staged_seen[A7R3_LUT_MAX_DYN_LOOKS];
static A7r3LookAdjust adjust = { 0, 0, 0, 0, 0, 10 };
static A7r3Detail detail = { -7, 0, 0, 0, 0, 0, 0 };
static uint8_t detail_saved_state[7];
static uint8_t detail_saved_a[7];
static uint8_t detail_saved_b[7];
static int detail_saved_valid;
static int detail_override_active;
static int detail_supported;

/* THIS TREE, not in the donor: the whole Detail/CS override path is
 * default-OFF.  BSS zero => disarmed until an explicit FD_DETAIL ARM command
 * passes detail_arm().  No ordinary LUT command (SEL/APPLY/ADJ/CATALOG/...)
 * and no init path sets this. */
static int detail_armed;

/* Creative Style Sharpness neutralization while the LUT Detail override is
 * active (PP=off / Creative Style path).  Saved/restored with the PP-Detail
 * baseline; reasserted from the hot hooks because native 0x4074 / 0x403C
 * writers can apply the user's +3 again after a switch. */
static uint8_t cs_saved[2];
static int cs_saved_valid;
static int cs_supported;
static int cs_active;
static uint32_t cs_zero_writes;
static uint32_t cs_reasserts;
static uint32_t detail_reasserts;
/* Last Detail *side-effect* result (0 ok, -5 failed).  Ordinary LUT commands
 * always commit and return 0 even when this is negative; STAT reports it and
 * the hot path / DISARM own the retry.  FD_DETAIL SET/RESET still return the
 * publish result to the caller.  Always written under detail_owner. */
static volatile int detail_last_error;
static uint32_t detail_reassert_fail;

/* One scaled 5x9x9 grid per published generation (double buffered, indexed by
 * the generation parity) so a hook still copying the previous generation is
 * never overwritten.  Recomputing 20x405 words per publish is negligible and
 * keeps the module small: no per-look x per-strength cache any more. */
static GridRow publish_grid[2] __attribute__((aligned(16)));
static uint32_t hot_staging;
static uint32_t hot_selection;
static uint32_t hot_prepared;
static A7r3LookAdjust hot_adjust;
static A7r3LookSlotPacket staged_catalog[A7R3_LUT_VISIBLE_LOOKS];

static volatile A7r3LiveSnapshot snapshots[2];
static volatile uint32_t generation;
static volatile uint32_t load_busy;

static volatile uint32_t hook_hits[A7R3_HOOK_COUNT];
static volatile uint32_t hook_calls[A7R3_HOOK_COUNT];
static volatile uint32_t applied_count[2];
static volatile uint32_t bypass_count[2];
static volatile uint32_t obs_preview_seg[9];
static volatile uint32_t obs_photo_seg[9];
static volatile uint32_t obs_preview_ok;
static volatile uint32_t obs_photo_ok;
/* 1 = Picture Profile (S-Log/HLG) detected: every pipeline passes through. */
static volatile uint32_t pp_active;

/* Relative-matrix (.zplook) support: remember the stock matrix of the last
 * frame so the multiply does not feed on its own output. */
static int16_t rel_stock[9];
static int16_t rel_post[9];
static volatile uint32_t rel_blk;
static volatile int rel_valid;

static int same9_u16(const uint16_t *a, const int16_t *b)
{
    int i;

    for (i = 0; i < 9; i++)
        if ((int16_t)a[i] != b[i])
            return 0;
    return 1;
}

static int known_segments(const uint32_t *segment)
{
    unsigned r, i;
    unsigned rows = (unsigned)(sizeof(FL4_KNOWN_SEGS) / sizeof(FL4_KNOWN_SEGS[0]));

    if (!segment)
        return 0;
    for (r = 0u; r < rows; r++) {
        int match = 1;
        for (i = 0u; i < 9u; i++) {
            if (segment[i] != FL4_KNOWN_SEGS[r][i]) {
                match = 0;
                break;
            }
        }
        if (match)
            return 1;
    }
    return 0;
}

/* kernel functions resolved through kallsyms */
static unsigned long (*fn_copy_from_user)(void *, const void *, unsigned long);
static long (*fn_probe_kernel_write)(void *, const void *, unsigned long);
static long (*fn_probe_kernel_read)(void *, const void *, unsigned long);
static int (*fn_capable)(int);
static uint32_t *syscall_table;
static uint32_t orig_write;

/* ------------------------------------------------------------------ */
/* small kernel helpers                                               */
/* ------------------------------------------------------------------ */
void *memcpy(void *dst, const void *src, size_t n)
{
    volatile uint8_t *d = (volatile uint8_t *)dst;
    const volatile uint8_t *s = (const volatile uint8_t *)src;
    size_t i;
    for (i = 0; i < n; i++)
        d[i] = s[i];
    return dst;
}

static void *kmem_zero(void *dst, unsigned long n)
{
    volatile uint8_t *d = (volatile uint8_t *)dst;
    unsigned long i;
    for (i = 0; i < n; i++)
        d[i] = 0;
    return dst;
}

static inline void dmb_ish(void)
{
    __asm__ volatile("dmb ish" ::: "memory");
}

static int bytes_equal(const unsigned char *a, const unsigned char *b, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

/* probe_kernel_write() faults safely instead of oopsing when the target page
 * is read-only, so a protected text/rodata page simply fails the gate. */
static int safe_write(void *dst, const void *src, unsigned int n)
{
    if (fn_probe_kernel_write)
        return (int)fn_probe_kernel_write(dst, src, (unsigned long)n);
    {
        volatile unsigned char *d = (volatile unsigned char *)dst;
        const unsigned char *s = (const unsigned char *)src;
        unsigned int i;
        for (i = 0; i < n; i++)
            d[i] = s[i];
    }
    return 0;
}

#ifdef FL4_DRYRUN
static int safe_read(void *dst, const void *src, unsigned int n)
{
    if (fn_probe_kernel_read)
        return (int)fn_probe_kernel_read(dst, src, (unsigned long)n);
    {
        volatile unsigned char *d = (volatile unsigned char *)dst;
        const unsigned char *s = (const unsigned char *)src;
        unsigned int i;
        for (i = 0; i < n; i++)
            d[i] = s[i];
    }
    return 0;
}
#endif

/* ------------------------------------------------------------------ */
/* Detail/CS owner lock                                               */
/*                                                                    */
/* No Linux spinlock headers in this freestanding module: use the same
 * ldrex/strex primitives as try_lock_writer().  detail_owner guards all
 * Detail state variables (detail_armed, saved baselines, override flags,
 * cs_*) and every PP/CS read/write done on behalf of the override.
 *
 * Hooks only TRY-lock and skip the tick when the owner is busy, so a hook
 * that was preempted while holding the lock can never be waited on forever
 * by another hook.  Process-context control (write syscall, already under
 * the load_busy try-lock) waits a bounded number of yields and returns
 * -11 (EAGAIN) without changing any state if the owner does not drain.
 * A hook owner runs a short probe_kernel_read/write critical section that
 * never sleeps; on SMP the owner completes on its CPU, on a preemptible
 * UP kernel control yields and eventually gets the lock, and if the owner
 * is stuck the bounded wait fails closed instead of deadlocking.
 *
 * DISARM clears detail_armed while still holding detail_owner and only
 * after the baseline restore was verified.  A hook that saw armed==1
 * before that either (a) already owns the lock -> DISARM waits until it
 * has finished every PP/CS write, or (b) tries the lock afterwards,
 * fails while DISARM holds it, or acquires it after disarm and re-checks
 * detail_armed under the lock (it is 0) and writes nothing.  Therefore a
 * successful DISARM return cannot be followed by an in-flight write. */
static volatile uint32_t detail_owner;

#define DETAIL_LOCK_SPINS 1000000u

static int detail_trylock(void)
{
    uint32_t old, failed;

    __asm__ volatile(
        "ldrex %0, [%2]\n"        /* old = detail_owner */
        "cmp   %0, #0\n"
        "bne   1f\n"              /* already owned: do not write */
        "strex %1, %3, [%2]\n"    /* try 0 -> 1 */
        "b     2f\n"
        "1: clrex\n"
        "mov   %1, #1\n"          /* failed != 0 */
        "2:\n"
        : "=&r"(old), "=&r"(failed)
        : "r"(&detail_owner), "r"(1u)
        : "cc", "memory");
    if (old || failed)
        return 0;
    dmb_ish();
    return 1;
}

static int detail_lock_acquire(void)
{
    unsigned int spins = 0u;

    while (!detail_trylock()) {
        if (++spins >= DETAIL_LOCK_SPINS)
            return 0;
        __asm__ volatile("yield" ::: "memory");
    }
    return 1;
}

static void detail_unlock(void)
{
    dmb_ish();
    __asm__ volatile("str %1, [%0]" :: "r"(&detail_owner), "r"(0u) : "memory");
    dmb_ish();
}

/* ------------------------------------------------------------------ */
/* ABI v3 LUT Detail (PP Detail) and Creative Style Sharpness          */
/* ------------------------------------------------------------------ */

/* Write the seven PP Detail state bytes (and the two av-cam consumer copy
 * blocks) at the addresses discovered in LT-DETAIL-RE.  All writes go through
 * safe_write() (probe_kernel_write).  State order is Mode,Level,VH,BW,Limit,
 * Crisp,Hi; byte values are the raw signed/unsigned camera-domain values
 * (not UI indices). */
static void detail_pack_state(const A7r3Detail *d, uint8_t out[7])
{
    out[0] = d->mode;
    out[1] = (uint8_t)d->level;
    out[2] = (uint8_t)d->vh;
    out[3] = d->bw;
    out[4] = d->limit;
    out[5] = d->crisp;
    out[6] = d->hi;
}

static int detail_read_at(unsigned long addr, uint8_t out[7])
{
    if (!fn_probe_kernel_read)
        return -1;
    return (int)fn_probe_kernel_read(out, (const void *)(uintptr_t)addr, 7u);
}

static int cs_read2(uint8_t out[2])
{
    if (!fn_probe_kernel_read)
        return -1;
    if (fn_probe_kernel_read(&out[0], (const void *)(uintptr_t)A7CAM_CS_SHARP_STATE, 1u) != 0 ||
        fn_probe_kernel_read(&out[1], (const void *)(uintptr_t)A7CAM_CS_SHARP_SNAP_B, 1u) != 0)
        return -1;
    return 0;
}

/* Gate the CS neutralizer on exact A7R3A fw1.00 bytes: CS setter 0x63BD24C8
 * (writes state+0x6E2) and CS packer 0x63B72818 (reads snapshot+0x112). */
static int cs_probe_support(void)
{
    static const unsigned char set_sig[8] = {
        0x09,0x4a,0x08,0xb5,0x7a,0x44,0x01,0x7a
    };
    static const unsigned char pack_sig[8] = {
        0x0e,0x4b,0x0f,0x4a,0x7b,0x44,0x9b,0x58
    };
    unsigned char t[8], v[2];
    if (!fn_probe_kernel_read || !fn_probe_kernel_write)
        return 0;
    if (fn_probe_kernel_read(t, (const void *)(uintptr_t)0x63bd24c8u, 8u) != 0 ||
        !bytes_equal(t, set_sig, 8u))
        return 0;
    if (fn_probe_kernel_read(t, (const void *)(uintptr_t)0x63b72818u, 8u) != 0 ||
        !bytes_equal(t, pack_sig, 8u))
        return 0;
    return cs_read2(v) == 0;
}

static int cs_save_baseline(void)
{
    if (!cs_supported)
        return 0;
    if (cs_read2(cs_saved) != 0) {
        cs_saved_valid = 0;
        return -1;
    }
    cs_saved_valid = 1;
    return 0;
}

static int cs_zero_apply(void)
{
    uint8_t z[2] = { 0, 0 };
    int a, b, was_active;
    if (!cs_supported || !cs_saved_valid || !fn_probe_kernel_write)
        return -1;
    was_active = cs_active;
    a = safe_write((void *)(uintptr_t)A7CAM_CS_SHARP_STATE, &z[0], 1u);
    b = safe_write((void *)(uintptr_t)A7CAM_CS_SHARP_SNAP_B, &z[1], 1u);
    dmb_ish();
    /* Even a partial write must be restorable: mark active when either byte
     * was changed; the reassert loop retries the missing channel. */
    if (a == 0 || b == 0)
        cs_active = 1;
    if (a == 0 && b == 0) {
        cs_zero_writes++;
        return 0;
    }
    if (!was_active && a != 0 && b != 0) {
        /* Both bytes failed and we did not already own an active override:
         * we changed nothing, so do not keep a baseline that could later be
         * "restored" as if it belonged to an override of ours.  A stale
         * cs_saved_valid is also re-sampled on the next inactive->active
         * transition (see detail_apply_state). */
        cs_active = 0;
        cs_saved_valid = 0;
    }
    return -1;
}

static int cs_restore(void)
{
    int a, b;
    if (!cs_active)
        return 0;
    if (!cs_saved_valid)
        return -1;                 /* owned but baseline unknown: fail closed, keep active */
    a = safe_write((void *)(uintptr_t)A7CAM_CS_SHARP_STATE, &cs_saved[0], 1u);
    b = safe_write((void *)(uintptr_t)A7CAM_CS_SHARP_SNAP_B, &cs_saved[1], 1u);
    dmb_ish();
    if (a == 0 && b == 0) {
        cs_active = 0;
        cs_saved_valid = 0;
        return 0;
    }
    return -1;
}

/* Gate the fixed A7R3A fw1.00 addresses: writer and the two candidates must
 * still have their known leading bytes, and the state/copies must be readable.
 * This keeps a partial-hook / other-firmware av-cam from receiving raw state
 * writes. */
static int detail_probe_support(void)
{
    static const unsigned char w[12] = {
        0x2d,0xe9,0xf0,0x4f,0xb9,0xb0,0xa5,0x4c,0x42,0x7a,0x7c,0x44
    };
    static const unsigned char a[12] = {
        0x70,0xb5,0x0d,0x46,0xdf,0xf8,0x74,0x4d,0x16,0x46,0x7c,0x44
    };
    static const unsigned char b[12] = {
        0x38,0xb5,0x04,0x46,0x0d,0x46,0xff,0xf7,0xf5,0xff,0x01,0x23
    };
    unsigned char t[12];
    unsigned char x[7];

    if (!fn_probe_kernel_read)
        return 0;
    if (fn_probe_kernel_read(t, (const void *)(uintptr_t)0x63bd1d40u, 12u) != 0 ||
        !bytes_equal(t, w, 12u))
        return 0;
    if (fn_probe_kernel_read(t, (const void *)(uintptr_t)0x638793f8u, 12u) != 0 ||
        !bytes_equal(t, a, 12u))
        return 0;
    if (fn_probe_kernel_read(t, (const void *)(uintptr_t)0x638be950u, 12u) != 0 ||
        !bytes_equal(t, b, 12u))
        return 0;
    if (detail_read_at(A7CAM_DETAIL_STATE, x) != 0 ||
        detail_read_at(A7CAM_DETAIL_COPY_A, x) != 0 ||
        detail_read_at(A7CAM_DETAIL_COPY_B, x) != 0)
        return 0;
    return 1;
}

static int detail_apply_state(const A7r3Detail *d)
{
    uint8_t bytes[7];
    int a, b, c, cs_rc;

    if (!detail_armed || !detail_supported || !fn_probe_kernel_write)
        return -5;
    detail_pack_state(d, bytes);
    if (!detail_override_active) {
        if (detail_read_at(A7CAM_DETAIL_STATE, detail_saved_state) != 0 ||
            detail_read_at(A7CAM_DETAIL_COPY_A, detail_saved_a) != 0 ||
            detail_read_at(A7CAM_DETAIL_COPY_B, detail_saved_b) != 0) {
            detail_saved_valid = 0;
            return -5;
        }
        detail_saved_valid = 1;
        /* Re-sample the Creative-Style pre-LUT baseline on every
         * inactive->active transition while we do not currently own the CS
         * bytes.  Reusing a cs_saved_valid left behind by an earlier
         * completely-failed zero attempt could restore a stale value later. */
        if (!cs_active) {
            cs_saved_valid = 0;
            if (cs_supported)
                (void)cs_save_baseline();
        }
    }
    a = safe_write((void *)(uintptr_t)A7CAM_DETAIL_STATE, bytes, 7u);
    b = safe_write((void *)(uintptr_t)A7CAM_DETAIL_COPY_A, bytes, 7u);
    c = safe_write((void *)(uintptr_t)A7CAM_DETAIL_COPY_B, bytes, 7u);
    /* Neutralize the PP=off Creative-Style sharpness so it cannot add to
     * (or hide) the LUT Detail override.  This is independent of the PP
     * Detail write result.  Locally stricter than the donor: when CS is
     * supported but its baseline could not be read, do not report success. */
    if (!cs_supported)
        cs_rc = 0;
    else if (!cs_saved_valid)
        cs_rc = -1;
    else
        cs_rc = cs_zero_apply();
    /* If ANY protected detail channel changed, mark active so sel=0 / error
     * rollback restores the saved baseline instead of forgetting a partial
     * write.  Only all-zero writes plus a clean CS write are a full success. */
    if (a == 0 || b == 0 || c == 0)
        detail_override_active = 1;
    if (a == 0 && b == 0 && c == 0 && cs_rc == 0) {
        /* Local addition over the donor: a fully verified re-apply (a new
         * SET, RESET or selection publish) proves the channels are writable
         * again, so the hot path's 16-consecutive-failure budget restarts. */
        detail_reassert_fail = 0;
        return 0;
    }
    return -5;
}

static int detail_restore_state(void)
{
    int a, b, c;
    int rc = 0;
    int cs_rc;
    int detail_rc = 0;

    if (!detail_override_active && !cs_active) {
        cs_saved_valid = 0;        /* we own nothing; drop any unsaved sample */
        return 0;
    }
    cs_rc = cs_restore();
    if (cs_rc != 0)
        rc = -5;
    if (detail_override_active) {
        if (!detail_saved_valid) {
            /* FAIL CLOSED (this tree): never drop ownership or report a
             * restore that did not happen.  Keep detail_override_active set
             * so DISARM stays armed and can retry; only cold boot or a
             * successful later baseline refresh can clear it. */
            detail_rc = -5;
        } else {
            a = safe_write((void *)(uintptr_t)A7CAM_DETAIL_STATE, detail_saved_state, 7u);
            b = safe_write((void *)(uintptr_t)A7CAM_DETAIL_COPY_A, detail_saved_a, 7u);
            c = safe_write((void *)(uintptr_t)A7CAM_DETAIL_COPY_B, detail_saved_b, 7u);
            if (a == 0 && b == 0 && c == 0) {
                detail_override_active = 0;
                detail_saved_valid = 0;   /* re-baseline next inactive->active transition */
                detail_reassert_fail = 0; /* clean restore also re-arms drift repair */
            } else {
                detail_rc = -5;            /* keep ownership for the retry */
            }
        }
    }
    if (detail_rc != 0)
        rc = detail_rc;
    if (!cs_active)
        cs_saved_valid = 0;
    return rc;
}

/* v2.4.2: cheap drift repair.  Native whole-settings applies (0x4074 ->
 * 0x63DC0E6A -> 0x403C / 0x4066) can overwrite the PP-Detail state and
 * Creative-Style sharpness after our one-shot write.  Read both, and if any
 * required channel differs, re-apply the active override.  Called from the
 * coordinate and gamma hot hooks (see below).  THIS TREE: no-op unless the
 * caller explicitly armed the path; the caller's sel!=0 check is not enough.
 * Runs with detail_owner held (see wrapper below). */
static void detail_reassert_locked(uint32_t observed_gen)
{
    uint8_t want[7], cur[7], cs[2];
    int pp_drift = 0, cs_drift = 0, read_bad = 0;
    int rc;

    if (!detail_armed)
        return;
    if (load_busy || generation != observed_gen)
        return;
    if (detail_reassert_fail >= 16u)
        return;
    if (detail_override_active && cs_supported && !cs_saved_valid)
        (void)cs_save_baseline();
    if (!detail_override_active && !(cs_supported && cs_saved_valid))
        return;
    if (detail_override_active) {
        detail_pack_state(&detail, want);
        if (detail_read_at(A7CAM_DETAIL_STATE, cur) != 0)
            read_bad = 1;
        else if (!bytes_equal(cur, want, 7u))
            pp_drift = 1;
        if (detail_read_at(A7CAM_DETAIL_COPY_B, cur) != 0)
            read_bad = 1;
        else if (!bytes_equal(cur, want, 7u))
            pp_drift = 1;
    }
    if (cs_supported && cs_saved_valid) {
        if (cs_read2(cs) != 0)
            read_bad = 1;
        else if (cs[0] || cs[1])
            cs_drift = 1;
    }
    /* Never turn a read failure into a write storm: skip this tick and let
     * the next hot-hook invocation retry the read. */
    if (read_bad)
        return;
    if (!pp_drift && !cs_drift)
        return;
    if (load_busy || generation != observed_gen)
        return;
    if (detail_override_active) {
        rc = detail_apply_state(&detail);
        detail_last_error = (rc == 0) ? 0 : -5;
        detail_reasserts++;
        if (rc == 0)
            detail_reassert_fail = 0;
        else
            detail_reassert_fail++;
    } else if (cs_drift) {
        rc = cs_zero_apply();
        detail_last_error = (rc == 0) ? 0 : -5;
        if (rc == 0)
            detail_reassert_fail = 0;
        else
            detail_reassert_fail++;
    }
    if (cs_drift)
        cs_reasserts++;
}

/* Hook entry: non-blocking.  A hook never waits for another hook or for
 * control; if the owner is busy it simply skips this tick.  The armed state
 * is checked before the try-lock and the locked body checks it again, so a
 * DISARM that completed between the two is observed. */
static void detail_reassert(uint32_t observed_gen)
{
    if (!detail_armed)
        return;
    if (load_busy)                 /* a control command owns/waits for the lock */
        return;
    if (!detail_trylock())
        return;
    detail_reassert_locked(observed_gen);
    detail_unlock();
}

/* Explicit arming (this tree only).  ARM re-reads the A7R3A fw1.00 signatures
 * and only succeeds when BOTH halves of the takeover are supported: the PP
 * Detail writer/copies and the Creative-Style sharpness state/snapshot pair.
 * It never writes PP Detail or CS memory and never publishes a snapshot, so
 * arming a running LUT does not change anything until the next SET/RESET (or
 * another publish while armed) applies the Detail group. */
static int detail_arm(void)
{
    int rc;

    if (detail_armed)
        return 0;
    if (!detail_lock_acquire())
        return -11;
    detail_supported = detail_probe_support();
    cs_supported = cs_probe_support();
    if (!detail_supported || !cs_supported) {
        printk("a7r3_fl4: detail ARM refused detail_support=%d cs_support=%d\n",
               detail_supported, cs_supported);
        rc = -95;
    } else {
        detail_armed = 1;
        detail_last_error = 0;
        dmb_ish();
        printk("a7r3_fl4: detail ARMED detail_support=%d cs_support=%d (PP/CS untouched by ARM)\n",
               detail_supported, cs_supported);
        rc = 0;
    }
    detail_unlock();
    return rc;
}

/* DISARM restores the pre-LUT PP Detail + CS baseline first.  Only a fully
 * verified restore clears the override; if it fails the module stays armed
 * (and returns -5) so the caller can retry and the hot path keeps owning the
 * override it wrote.  With no active override nothing is written.  The whole
 * check/restore/clear-armed sequence holds detail_owner, so no hook or apply
 * can be in flight when this returns 0.  A lock that cannot be acquired
 * within the bounded wait returns -11 and changes nothing (still armed). */
static int detail_disarm(void)
{
    int rc = 0;

    if (!detail_armed)
        return 0;
    if (!detail_lock_acquire())
        return -11;
    if (!detail_armed) {
        detail_unlock();
        return 0;
    }
    if (detail_override_active || cs_active)
        rc = detail_restore_state();
    if (rc != 0 || detail_override_active || cs_active) {
        printk("a7r3_fl4: detail DISARM deferred: baseline restore not verified ovr=%d cs_active=%d (still armed)\n",
               detail_override_active, cs_active);
        detail_unlock();
        return -5;
    }
    /* Drop baselines that were sampled but never written (or are no longer
     * in use) without touching PP/CS. */
    if (!detail_override_active)
        detail_saved_valid = 0;
    if (!cs_active)
        cs_saved_valid = 0;
    detail_last_error = 0;
    detail_armed = 0;
    dmb_ish();
    printk("a7r3_fl4: detail DISARMED detail_support=%d cs_support=%d\n",
           detail_supported, cs_supported);
    detail_unlock();
    return 0;
}

/* ------------------------------------------------------------------ */
/* snapshot (seqlock)                                                 */
/* ------------------------------------------------------------------ */
void fl4_read_snapshot(A7r3LiveSnapshot *snapshot)
{
    uint32_t observed;
    uint8_t *dest = (uint8_t *)snapshot;
    do {
        const volatile uint8_t *source;
        unsigned int i;
        observed = generation;
        dmb_ish();
        source = (const volatile uint8_t *)&snapshots[observed & 1u];
        for (i = 0; i < sizeof(*snapshot); i++)
            dest[i] = source[i];
        dmb_ish();
    } while (observed != generation);
}

static inline int scale_s7(int v, int s_q10)
{
    int mag = (v < 0) ? -v : v;
    int sc = (mag * s_q10 + 512) >> 10;
    int res = (v < 0) ? -sc : sc;
    if (res < -64)
        return -64;
    if (res > 63)
        return 63;
    return res;
}

static void scale_grid(uint32_t *dest, const uint32_t *src, int s_q10)
{
    int i;
    for (i = 0; i < 405; i++) {
        uint32_t w = src[i];
        int a = (int)((w >> 16) & 0x7Fu);
        int b = (int)((w >> 8) & 0x7Fu);
        int c = (int)(w & 0x7Fu);
        int as, bs, cs;
        if (a >= 64) a -= 128;
        if (b >= 64) b -= 128;
        if (c >= 64) c -= 128;
        as = scale_s7(a, s_q10);
        bs = scale_s7(b, s_q10);
        cs = scale_s7(c, s_q10);
        dest[i] = (((uint32_t)(as & 0x7Fu)) << 16) |
                  (((uint32_t)(bs & 0x7Fu)) << 8) |
                  ((uint32_t)(cs & 0x7Fu));
    }
}

static void build_color(volatile A7r3LiveSnapshot *out, const A7r3LookSlotPacket *look,
                        int blend, int mat_blend, int saturation)
{
    static const int16_t eye[9] = { 1024, 0, 0, 0, 1024, 0, 0, 0, 1024 };
    static const int weights[3] = { 306, 601, 117 };
    int matrix[9];
    int gain;
    unsigned int i, row, col, k;

    for (i = 0; i < 9u; i++) {
        int v = eye[i] + (((look->matrix[i] - eye[i]) * mat_blend + 512) >> 10);
        /* Keep extrapolated entries inside the box the loader validated, so a
         * relative look can never push the pipeline outside its range. */
        if (v < -4096)
            v = -4096;
        else if (v > 4096)
            v = 4096;
        matrix[i] = v;
    }
    gain = 1024 + saturation * 64;
    for (row = 0; row < 3u; row++) {
        for (col = 0; col < 3u; col++) {
            int acc = 0;
            for (k = 0; k < 3u; k++) {
                int mix = ((1024 - gain) * weights[k]) >> 10;
                if (row == k)
                    mix += gain;
                acc += mix * matrix[k * 3u + col];
            }
            out->matrix[row * 3u + col] = (int16_t)((acc + 512) >> 10);
        }
    }

    for (i = 0; i < 8u; i++) {
        int neutral = (i < 4u) ? 0 : 128;
        int value = neutral + (((look->coef[i] - neutral) * blend + 512) >> 10);
        if (i >= 4u)
            value = (value * (1024 + saturation * 48) + 512) >> 10;
        out->coef[i] = (int16_t)(value > 255 ? 255 : value);
    }
}

/* Caller must hold detail_owner (control tail, catalog hot commit/reset).
 * init_module() calls this before any hook is installed while armed==0, so
 * no PP/CS access can happen there either.  Returns 0, -5 (apply/restore
 * failed) or -11-equivalent only from the callers' lock acquisition. */
static int publish_locked(uint32_t sel, uint32_t mask)
{
    uint32_t next = generation + 1u;
    volatile A7r3LiveSnapshot *out = &snapshots[next & 1u];
    const A7r3LookSlotPacket *look = sel ? &catalog[sel - 1u] : 0;
    unsigned int strength = adjust.strength10;
    int blend;
    int blend_soft;
    int mat_blend;
    int low = adjust.contrast - adjust.shadows;
    int high = adjust.contrast + adjust.highlights;
    unsigned int floor = (unsigned int)adjust.fade * 18u;
    uint32_t prev = 0u;
    unsigned int i;
    int detail_rc = 0;

    /* The strength index also reaches publish_grid[][strength - 1]; clamp a bad
     * packet here so no path can ever index outside the strength slots. */
    if (strength < 1u)
        strength = A7R3_LUT_STRENGTH_MAX / 2u;   /* 10 = 100% */
    else if (strength > A7R3_LUT_STRENGTH_MAX)
        strength = A7R3_LUT_STRENGTH_MAX;
    blend = (int)((strength * 52429u + 256u) >> 9);

    /* Above 100% the strength scales how far the look departs from stock.
     *   - relative (.zplook) matrix: the stored matrix is a delta that is
     *     multiplied by the stock matrix, so scaling it past 100% is exactly
     *     "the same grade, stronger" -- keep the full 1.0..2.0 range.
     *   - absolute (ZVLOOK01/.bin) matrix: the stored matrix *is* the target
     *     rendering, so 2M-I is no longer that look and can invert it (a
     *     monochrome look picks up a colour cast).  Hold those at the authored
     *     100% and let the grid delta + tone curve carry the extra strength.
     * The tone curve, the 8 coefficients and the 7-bit grid are deltas too, but
     * extrapolating them 2x lifts blacks and rails the grid, so the upper half
     * runs on a 3/8 knee: 200% -> 1.375x. */
    blend_soft = blend;
    mat_blend = blend;
    if (blend > 1024) {
        blend_soft = 1024 + ((blend - 1024) * 3) / 8;
        if (!look || !(look->flags & A7R3_LUT_SLOT_FLAG_MATRIX_MUL))
            mat_blend = 1024;
    }

    out->generation = next;
    out->sel = sel;
    out->mask = mask;
    out->tone_low = low;
    out->tone_high = high;
    out->fade_floor = floor;
    out->strength10 = strength;
    out->matrix_mul = (look && (look->flags & A7R3_LUT_SLOT_FLAG_MATRIX_MUL)) ? 1u : 0u;
    out->restore_grid = snapshots[generation & 1u].restore_grid;
    if (sel && (mask & 8u))
        out->restore_grid = next ? next : 1u;
    out->grid = FL4_ZERO_GRID_1620;

    if (look) {
        build_color(out, look, blend_soft, mat_blend, adjust.saturation);
        if (look->grid_enabled) {
            uint32_t *grid = publish_grid[next & 1u][strength - 1u];
            scale_grid(grid, look->grid1620, blend_soft);
            out->grid = grid;
        }
    }

    for (i = 0; i < 96u; i++) {
        int base = (int)FL4_STOCK_GAMMA[i];
        int target = look ? (int)look->gamma96[i] : base;
        int x = base + (((target - base) * blend_soft + 512) >> 10);
        uint32_t y = a7r3_lut_tone_ordinate(x, low, high, floor);
        if (y < prev)
            y = prev;
        out->gamma[i] = y;
        prev = y;
    }
    out->detail = detail;
    /* THIS TREE: the publish path only touches PP Detail / CS while the
     * module is explicitly armed.  Disarmed => observation-only publish, so
     * selecting a LUT (or any ordinary command) can never arm or write. */
    if (detail_armed) {
        if (sel == 0u)
            detail_rc = detail_restore_state();
        else if (detail_supported)
            detail_rc = detail_apply_state(&detail);
        /* Side-effect result only: recorded, never used to fail the already
         * committed snapshot/catalog.  FD_DETAIL SET/RESET return it. */
        detail_last_error = detail_rc;
    }
    dmb_ish();
    generation = next;
    return detail_rc;
}

/* ------------------------------------------------------------------ */
/* hook bodies                                                        */
/* ------------------------------------------------------------------ */

/* coord site: r0/r1 are (C, B); B+0x0C is the colour block, B+0/B+8 are
 * auxiliary pointers.  Offsets verified against the publish block that the
 * stub tails into (it uses B+0x0C, +8, +0x62, +0x63). */
void fl4_coord_apply(uint32_t c, uint32_t b)
{
    A7r3LiveSnapshot live;
    uint32_t mask, blk, aux, t;
    static const uint8_t tidx[9] = { 0, 3, 6, 1, 4, 7, 2, 5, 8 };
    int i;

    (void)c;
    if (!b)
        return;
    fl4_read_snapshot(&live);
    {
        /* v2.4.2 drift repair: every 2nd coord call while a LUT is selected.
         * Only even enter the reassert path while explicitly armed; the
         * function itself and the owner lock check armed again. */
        static unsigned reassert_tick;
        if (detail_armed && live.sel && ((++reassert_tick & 1u) == 0u))
            detail_reassert(live.generation);
    }
    hook_calls[A7R3_HOOK_COORD]++;
    hook_hits[A7R3_HOOK_COORD] = live.generation;
    mask = live.mask;
    if (!live.sel || !mask)
        return;
    /* Picture Profile active: leave the native matrix/coef untouched. */
    if (pp_active)
        return;

    blk = *(volatile uint32_t *)(uintptr_t)(b + 0x0cu);
    if (!blk)
        return;

    if (mask & 1u) {
        volatile uint16_t *dst = (volatile uint16_t *)(uintptr_t)(blk + 0x50u);
        int16_t mat9[9];
        for (i = 0; i < 9; i++)
            mat9[i] = live.matrix[i];
        if (live.matrix_mul) {
            /* Relative matrix (.zplook): final = rel x stock. The stock matrix is
             * read back from the pipeline block; when the native code does not
             * rewrite it between frames the cached pre-write copy is used. */
            uint16_t cur[9];
            const int16_t *stock;
            int r, c, k;
            for (i = 0; i < 9; i++)
                cur[i] = dst[i];
            if (rel_valid && rel_blk == blk && same9_u16(cur, rel_post))
                stock = rel_stock;
            else {
                for (i = 0; i < 9; i++)
                    rel_stock[i] = (int16_t)cur[i];
                stock = rel_stock;
            }
            for (r = 0; r < 3; r++) {
                for (c = 0; c < 3; c++) {
                    int32_t sum = 0;
                    for (k = 0; k < 3; k++)
                        sum += (int32_t)live.matrix[r * 3 + k] * (int32_t)stock[k * 3 + c];
                    sum = (sum + 512) >> 10;
                    if (sum > 32767) sum = 32767;
                    else if (sum < -32768) sum = -32768;
                    mat9[r * 3 + c] = (int16_t)sum;
                }
            }
            for (i = 0; i < 9; i++)
                rel_post[i] = mat9[i];
            rel_blk = blk;
            rel_valid = 1;
            hook_hits[A7R3_HOOK_COORD] = live.generation;
        } else {
            rel_valid = 0;
        }
        for (i = 0; i < 9; i++)
            dst[i] = (uint16_t)mat9[i];
        aux = *(volatile uint32_t *)(uintptr_t)b;
        t = aux ? *(volatile uint32_t *)(uintptr_t)aux : 0u;
        if (t) {
            volatile uint16_t *dst2 = (volatile uint16_t *)(uintptr_t)(t + 0xaeu);
            for (i = 0; i < 9; i++)
                dst2[i] = (uint16_t)mat9[tidx[i]];
        }
    }

    if (mask & 2u) {
        volatile uint16_t *dst = (volatile uint16_t *)(uintptr_t)(blk + 0x36u);
        for (i = 0; i < 8; i++)
            dst[i] = (uint16_t)live.coef[i];
        aux = *(volatile uint32_t *)(uintptr_t)(b + 0x08u);
        if (aux) {
            volatile uint16_t *dst2 = (volatile uint16_t *)(uintptr_t)(aux + 0x6au);
            for (i = 0; i < 8; i++)
                dst2[i] = (uint16_t)live.coef[i];
        }
    }
}

/* grid site: the whole original function is
 *   push {r3,r4,r5,lr}; r4=r1; r5=r0; if (!r0) return;
 *   memcpy(r0, r1+0x99, 0x12);  dest[0x18] = src[0xB0];
 *   dest[0x14] = *(u32 *)(src+0xAC);
 */
void fl4_grid_adapter(uint8_t *dest, const uint8_t *compact)
{
    A7r3LiveSnapshot live;
    uint32_t native_ptr, pointer;
    uint8_t enabled;
    unsigned i;

    if (!dest || !compact)
        return;
    for (i = 0u; i < 18u; i++)
        dest[i] = compact[0x99u + i];

    fl4_read_snapshot(&live);
    hook_calls[A7R3_HOOK_GRID]++;
    hook_hits[A7R3_HOOK_GRID] = live.generation;
    native_ptr = (uint32_t)compact[0xac] |
                 ((uint32_t)compact[0xad] << 8) |
                 ((uint32_t)compact[0xae] << 16) |
                 ((uint32_t)compact[0xaf] << 24);
    pointer = native_ptr;
    enabled = compact[0xb0u];
    if (pp_active) {
        /* S-Log/HLG: keep the native 3D grid. */
    } else if (live.sel && (live.mask & 8u)) {
        pointer = (uint32_t)(uintptr_t)live.grid;
        enabled = 1u;
    } else if (live.restore_grid) {
        pointer = native_ptr ? native_ptr : (uint32_t)(uintptr_t)FL4_ZERO_GRID_1620;
        enabled = 1u;
    }
    *(volatile uint32_t *)(dest + 0x14u) = pointer;
    dest[0x18u] = enabled;
}

static void gamma_copy(uint32_t *dest, const uint32_t *native, int is_photo, int hook)
{
    A7r3LiveSnapshot live;
    const uint32_t *seg = native ? (native + 96) : 0;
    const uint32_t *src;
    unsigned i;
    int known = 1;

    if (!dest)
        return;
    if (seg) {
        volatile uint32_t *keep = is_photo ? obs_photo_seg : obs_preview_seg;
        for (i = 0u; i < 9u; i++)
            keep[i] = seg[i];
        if (is_photo)
            obs_photo_ok = 1u;
        else
            obs_preview_ok = 1u;
        /* Picture Profile (S-Log/HLG) uses a non-standard axis: bypass. */
        known = known_segments(seg);
        pp_active = known ? 0u : 1u;
        dmb_ish();
    }

    fl4_read_snapshot(&live);
    if (detail_armed && live.sel) {
        /* v2.4.2: preview gamma every 16 calls, photo gamma (A and B) every
         * call.  detail_reassert() itself is a no-op unless armed. */
        static unsigned gamma_tick;
        if (is_photo || ((++gamma_tick & 15u) == 0u))
            detail_reassert(live.generation);
    }
    hook_calls[hook]++;
    hook_hits[hook] = live.generation;

    if (live.sel && (live.mask & 4u) && known) {
        src = live.gamma;
        applied_count[is_photo ? 1u : 0u]++;
    } else {
        src = native;
        bypass_count[is_photo ? 1u : 0u]++;
    }
    if (src) {
        for (i = 0u; i < 96u; i++)
            dest[i] = src[i];
    }
}

void fl4_gamma_preview(uint32_t *dest, const uint32_t *native)
{
    gamma_copy(dest, native, 0, A7R3_HOOK_PREVIEW_GAMMA);
}

void fl4_gamma_photo_a(uint32_t *dest, const uint32_t *native)
{
    gamma_copy(dest, native, 1, A7R3_HOOK_PHOTO_GAMMA_A);
}

void fl4_gamma_photo_b(uint32_t *dest, const uint32_t *native)
{
    gamma_copy(dest, native, 1, A7R3_HOOK_PHOTO_GAMMA_B);
}

/* ------------------------------------------------------------------ */
/* patch machinery                                                    */
/* ------------------------------------------------------------------ */
static const unsigned char orig_coord[12] = {
    0x47, 0xf5, 0x95, 0xfd, 0x28, 0x46, 0x21, 0x46, 0xbd, 0xe8, 0x70, 0x40
};
static const unsigned char orig_grid[12] = {
    0x38, 0xb5, 0x0c, 0x46, 0x05, 0x46, 0x50, 0xb1, 0x01, 0xf1, 0x99, 0x01
};
static const unsigned char orig_pgamma[14] = {
    0x21, 0x46, 0x4f, 0xf4, 0xc0, 0x72, 0xc7, 0xf8, 0x20, 0x04, 0x07, 0xf5, 0x1e, 0x70
};
static const unsigned char orig_photoa[12] = {
    0x04, 0xf5, 0xea, 0x50, 0x31, 0x46, 0x4f, 0xf4, 0xc0, 0x72, 0x3c, 0x30
};
static const unsigned char orig_photob[12] = {
    0x07, 0xf5, 0xea, 0x50, 0x21, 0x46, 0x4f, 0xf4, 0xc0, 0x72, 0x3c, 0x30
};

typedef struct {
    const char *name;
    uintptr_t address;
    const unsigned char *original;
    unsigned int length;
    uintptr_t entry;        /* module entry point (Thumb bit set) */
    int use_blx;
    unsigned char patch[14];
    int state;              /* 0 = pending, 1 = patched, -1 = gate failed, 2 = dirty */
} PatchSite;

static PatchSite sites[SITE_COUNT];

static void build_movwt_jump(unsigned char *out, uint32_t target, int use_blx)
{
    uint16_t lo = (uint16_t)target;
    uint16_t hi = (uint16_t)(target >> 16);
    unsigned imm4, i, imm3, imm8;
    uint16_t mw1, mw2, mt1, mt2, jmp, nop;

    imm4 = (lo >> 12) & 0xfu; i = (lo >> 11) & 1u; imm3 = (lo >> 8) & 7u; imm8 = lo & 0xffu;
    mw1 = (uint16_t)(0xf240u | (i << 10) | imm4);
    mw2 = (uint16_t)((imm3 << 12) | (12u << 8) | imm8);
    imm4 = (hi >> 12) & 0xfu; i = (hi >> 11) & 1u; imm3 = (hi >> 8) & 7u; imm8 = hi & 0xffu;
    mt1 = (uint16_t)(0xf2c0u | (i << 10) | imm4);
    mt2 = (uint16_t)((imm3 << 12) | (12u << 8) | imm8);
    jmp = use_blx ? 0x47e0u : 0x4760u;
    nop = 0xbf00u;

    out[0]  = (unsigned char)mw1; out[1]  = (unsigned char)(mw1 >> 8);
    out[2]  = (unsigned char)mw2; out[3]  = (unsigned char)(mw2 >> 8);
    out[4]  = (unsigned char)mt1; out[5]  = (unsigned char)(mt1 >> 8);
    out[6]  = (unsigned char)mt2; out[7]  = (unsigned char)(mt2 >> 8);
    out[8]  = (unsigned char)jmp; out[9]  = (unsigned char)(jmp >> 8);
    out[10] = (unsigned char)nop; out[11] = (unsigned char)(nop >> 8);
}

static void flush_line(unsigned long addr)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(addr) : "memory"); /* DCCMVAC */
}

/* DCCMVAC cleans the cache line containing addr.  A patched range can span
 * several 32-byte lines (the 96-byte BULB14 block spans up to four), and
 * cleaning only the first and last line would leave the middle of the block
 * dirty in D-cache when the I-cache is invalidated. */
static void clean_range(unsigned long addr, unsigned int len)
{
    unsigned long a;
    unsigned long end = addr + len;

    if (len == 0u)
        return;
    for (a = addr & ~31ul; a < end; a += 32ul)
        flush_line(a);
    __asm__ volatile("dsb" ::: "memory");
}

/* ICIALLUIS invalidates the instruction caches of every CPU in the inner
 * shareable domain.  Do this while stop_machine still holds the other CPUs:
 * releasing them first leaves a window where one can execute stale code. */
static void invalidate_instructions_is(void)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c1, 0" :: "r"(0) : "memory");
    __asm__ volatile("dsb\n\tisb" ::: "memory");
}

/* Make a newly written data word (notably sys_call_table[__NR_write]) visible
 * to every CPU.  A local D-cache clean is insufficient on an SMP Cortex-A9:
 * other cores may keep the old descriptor/table line in their D-cache. */
static void clean_dcache_line_is(void *arg)
{
    unsigned long addr = (unsigned long)(uintptr_t)arg;
    __asm__ volatile("mcr p15, 0, %0, c7, c14, 1" :: "r"(addr) : "memory");
    __asm__ volatile("dsb" ::: "memory");
}

static void publish_syscall_slot(void)
{
    on_each_cpu(clean_dcache_line_is,
                (void *)(uintptr_t)&syscall_table[NR_WRITE], 1);
    dmb_ish();
}

static void clean_patch_dcache(void)
{
    unsigned int i;
    for (i = 0; i < SITE_COUNT; i++)
        clean_range((unsigned long)sites[i].address, sites[i].length);
    invalidate_instructions_is();
}

typedef struct {
    unsigned char *dst;
    const unsigned char *src;
    unsigned int n;
} CopyJob;

/*
 * sites[i].state:
 *   0  pending / verified original
 *   1  our jump was written and read back
 *  -1  gate failed: bytes did not match the known original, never written
 *   2  dirty: a write was attempted but neither the original nor the patch
 *      could be verified.  Both 1 and 2 are eligible for rollback: state 1 is
 *      the normal patched case, state 2 is a partly written/not-yet-restored
 *      site that a later unpatch pass must retry.
 */
#define SITE_PENDING 0
#define SITE_PATCHED 1
#define SITE_GATED   (-1)
#define SITE_DIRTY   2

/*
 * Rewrite one touched site with its original bytes and verify the readback.
 * The state is cleared only when the original bytes are actually visible
 * again; otherwise the site stays dirty so a later pass retries it and init
 * knows the module code may still be referenced.
 */
static int site_restore(unsigned int i)
{
    if (safe_write((void *)sites[i].address, sites[i].original,
                   sites[i].length) != 0 ||
        !bytes_equal((const unsigned char *)sites[i].address,
                     sites[i].original, sites[i].length)) {
        sites[i].state = SITE_DIRTY;
        return -5;
    }
    sites[i].state = SITE_PENDING;
    return 0;
}

static int sites_touched(void)
{
    unsigned int i;

    for (i = 0; i < SITE_COUNT; i++)
        if (sites[i].state == SITE_PATCHED || sites[i].state == SITE_DIRTY)
            return 1;
    return 0;
}

static int do_patch_all(void *arg)
{
    unsigned int i, n;
    (void)arg;

    /* 1. Gate every site: a mismatching site is skipped, never written. */
    n = 0;
    for (i = 0; i < SITE_COUNT; i++) {
        if (!sites[i].entry) {
            /* Never build a jump to address zero for an unset entry. */
            sites[i].state = SITE_GATED;
            continue;
        }
        if (bytes_equal((const unsigned char *)sites[i].address,
                        sites[i].original, sites[i].length)) {
            sites[i].state = SITE_PENDING;
            n++;
        } else {
            sites[i].state = SITE_GATED;
        }
    }

    /* 2. Do not even briefly install a subset: a pipeline with only some of
     * its five hook sites replaced has inconsistent semantics. */
    if (n != SITE_COUNT) {
        printk("a7r3_fl4: only %u/%u sites matched before write; refusing to touch any site\n",
               n, SITE_COUNT);
        return -22;
    }
    /* 3. Build the jumptable patches from the module's own load addresses. */
    for (i = 0; i < SITE_COUNT; i++) {
        if (sites[i].state != SITE_PENDING)
            continue;
        build_movwt_jump(sites[i].patch, (uint32_t)sites[i].entry, sites[i].use_blx);
        if (sites[i].length > 12u) {
            sites[i].patch[12] = 0x00;   /* 16-bit Thumb NOP after the jump */
            sites[i].patch[13] = 0xbf;
        }
    }

    /* 4. Write and read-back-verify each site. */
    for (i = 0; i < SITE_COUNT; i++) {
        if (sites[i].state != SITE_PENDING)
            continue;
        if (safe_write((void *)sites[i].address, sites[i].patch, sites[i].length) != 0 ||
            !bytes_equal((const unsigned char *)sites[i].address,
                         sites[i].patch, sites[i].length)) {
            unsigned int j;
            int failed = 0;

            /*
             * A failed probe_kernel_write() may still have copied a prefix of
             * the patch.  The current site never reached SITE_PATCHED, so the
             * old rollback loop skipped exactly the site that needed restoring.
             * Include it whenever its bytes no longer equal the original.
             */
            for (j = 0; j < SITE_COUNT; j++) {
                if (sites[j].state == SITE_PATCHED ||
                    (j == i &&
                     !bytes_equal((const unsigned char *)sites[j].address,
                                  sites[j].original, sites[j].length))) {
                    if (site_restore(j) != 0)
                        failed = 1;
                }
            }
            clean_patch_dcache();
            return failed ? -6 : -5;
        }
        sites[i].state = SITE_PATCHED;
    }
    clean_patch_dcache();
    return (int)n;
}

static void invalidate_instructions(void *arg)
{
    (void)arg;
    invalidate_instructions_is();
}

/* If a later init step fails the kernel frees this module's memory, so every
 * patched av-cam site must be restored before init_module() returns an error. */
static int do_unpatch_all(void *arg)
{
    unsigned int i;
    int failed = 0;
    (void)arg;
    for (i = 0; i < SITE_COUNT; i++) {
        if (sites[i].state != SITE_PATCHED && sites[i].state != SITE_DIRTY)
            continue;
        /* Keep going after a failure: every other touched site must still be
         * attempted, and the dirty state is kept for a retry. */
        if (site_restore(i) != 0)
            failed = -5;
    }
    clean_patch_dcache();
    return failed;
}

/* Returns 0 only when no touched site is left patched or dirty. */
static int unpatch_all(void)
{
    int rc = stop_machine(do_unpatch_all, 0, 0);

    on_each_cpu(invalidate_instructions, 0, 1);
    if (rc != 0)
        return rc;
    return sites_touched() ? -5 : 0;
}

/*
 * A module whose init returns an error is freed by the kernel, so returning
 * an error while a jump into this module is still live would be fatal.  If a
 * restore cannot be verified, keep this module loaded (returning 0) and say
 * so loudly: the hooks stay valid and are pass-through in the default state.
 */
static int stay_loaded_if_touched(const char *why)
{
    int rc = unpatch_all();

    if (rc == 0 && !sites_touched())
        return 0;
    printk("a7r3_fl4: %s: av-cam restore could not be verified (%d); "
           "keeping module loaded so live jumps stay valid, cold boot required\n",
           why, rc);
    return 1;
}

/* ------------------------------------------------------------------ */
/* write() hook                                                       */
/* ------------------------------------------------------------------ */
static int try_lock_writer(void)
{
    uint32_t old, failed;
    do {
        __asm__ volatile(
            "ldrex %0, [%2]\n"
            "cmp   %0, #0\n"
            "bne   1f\n"
            "strex %1, %3, [%2]\n"
            "b     2f\n"
            "1: clrex\n"
            "2:\n"
            : "=&r"(old), "=&r"(failed)
            : "r"(&load_busy), "r"(1u)
            : "cc", "memory");
        if (old)
            return 0;
    } while (failed);
    dmb_ish();
    return 1;
}

static long stage_look(const void *buf, unsigned long count)
{
    static A7r3LookSlotPacket packet;
    uint32_t slot;
    unsigned int i;

    if (!staging_count || hot_prepared || !buf || count != sizeof(packet))
        return -22;
    if ((uintptr_t)buf > (uintptr_t)-sizeof(packet) ||
        fn_copy_from_user(&packet, buf, sizeof(packet)))
        return -14;

    slot = packet.slot_idx;
    if (slot >= staging_count || packet.grid_enabled > 1u ||
        (packet.flags & ~(uint16_t)A7R3_LUT_SLOT_FLAG_MATRIX_MUL))
        return -22;
    for (i = 0; i < 9u; i++)
        if (packet.matrix[i] < -4096 || packet.matrix[i] > 4096)
            return -22;
    for (i = 0; i < 8u; i++)
        if (packet.coef[i] < (i < 4u ? -256 : 0) || packet.coef[i] > 255)
            return -22;
    for (i = 0; i < 96u; i++)
        if (packet.gamma96[i] > 1023u || (i && packet.gamma96[i] < packet.gamma96[i - 1u]))
            return -22;
    for (i = 0; i < 405u; i++)
        packet.grid1620[i] &= 0x007F7F7Fu;

    if (hot_staging)
        memcpy(&staged_catalog[slot], &packet, sizeof(packet));
    else
        memcpy(&catalog[slot], &packet, sizeof(packet));
    if (!staged_seen[slot]) {
        staged_seen[slot] = 1u;
        staged_n++;
    }
    return 0;
}

static void clear_staging(void)
{
    kmem_zero((void *)staged_seen, sizeof(staged_seen));
    staged_n = 0;
    staging_count = 0;
    hot_staging = 0;
    hot_prepared = 0;
}

static long hot_catalog_control(unsigned long command, uint32_t arg)
{
    unsigned int i;

    /* BEGIN+count overlaps SEL+0 (0x240) whenever count <= 64.  Only parse a
     * BEGIN command while no upload is active; once staging is active,
     * 0x240.. are selection commands for every catalog size. */
    if (!hot_staging) {
        if (command <= A7R3_LUT_CATALOG_HOT_BEGIN ||
            command > A7R3_LUT_CATALOG_HOT_BEGIN + A7R3_LUT_VISIBLE_LOOKS)
            return -22;
        if (!catalog_count || catalog_digest != arg)
            return -22;
        if (generation == UINT32_MAX)
            return -75;
        staging_count = (uint32_t)(command - A7R3_LUT_CATALOG_HOT_BEGIN);
        hot_staging = 1u;
        return 0;
    }

    if (hot_prepared) {
        /*
         * Preparation is complete: only COMMIT or ABORT are meaningful.  This
         * must be checked before the SEL range below, because SEL+32 is the
         * COMMIT opcode and SEL+33 is the ABORT opcode.  For the old order a
         * hot reload with 32..64 looks could never commit: the commit command
         * fell inside the SEL range and was rejected as a second SEL.
         */
        if (command == A7R3_LUT_CATALOG_HOT_ABORT) {
            clear_staging();
            return 0;
        }
        if (command != A7R3_LUT_CATALOG_HOT_COMMIT)
            return -22;
        /* Serialize the commit/publish with the Detail hooks.  If the
         * owner cannot be acquired, leave the fully prepared staging intact
         * so the caller can retry the COMMIT (nothing was changed). */
        if (!detail_lock_acquire())
            return -11;
        for (i = 0; i < staging_count; i++)
            memcpy(&catalog[i], &staged_catalog[i], sizeof(catalog[i]));
        catalog_count = staging_count;
        catalog_digest = arg;
        adjust = hot_adjust;
        {
            /* The catalog/selection/generation commit is final here.  A PP/CS
             * side-effect failure is recorded in detail_last_error and owned
             * by the hot path/DISARM; it must not fail or undo the COMMIT. */
            (void)publish_locked(hot_selection, snapshots[generation & 1u].mask);
            clear_staging();
            detail_unlock();
            return 0;
        }
    }

    /*
     * Not prepared yet.  ABORT has the same numeric value as SEL+33.  Our
     * uploader only aborts a hot upload after a failed LOAD (so not all
     * entries are staged); when every entry is staged 0x261 is slot 33 and
     * 0x260 is slot 32.  This keeps the existing userspace ABI working for a
     * full 64-look catalog without changing fl4_abi.h.
     */
    if (command == A7R3_LUT_CATALOG_HOT_ABORT) {
        int looks_like_adjust = !(arg >> 29) &&
                                a7r3_lut_adjust_valid(a7r3_lut_unpack_adjust(arg));
        if (staging_count >= 33u && looks_like_adjust) {
            /* 0x261 is also SEL+33.  Before all entries are staged, a valid
             * adjust argument can only be a premature SEL, never the ABORT
             * sent by our uploader (which uses arg=0 on a failed LOAD). */
            if (staged_n != staging_count)
                return -22;
        } else {
            clear_staging();
            return 0;
        }
    }
    if (command >= A7R3_LUT_CATALOG_HOT_SEL &&
        command <= A7R3_LUT_CATALOG_HOT_SEL + staging_count) {
        if (staged_n != staging_count ||
            (arg >> 29) || !a7r3_lut_adjust_valid(a7r3_lut_unpack_adjust(arg)))
            return -22;
        hot_selection = (uint32_t)(command - A7R3_LUT_CATALOG_HOT_SEL);
        hot_adjust = a7r3_lut_unpack_adjust(arg);
        hot_prepared = 1u;
        return 0;
    }
    return -22;
}

static long catalog_control(unsigned long command, uint32_t digest)
{
    if (command > A7R3_LUT_CATALOG_HOT_BEGIN)
        return hot_catalog_control(command, digest);
    if (command == A7R3_LUT_CATALOG_MATCH)
        return (catalog_count && catalog_digest == digest) ? 0 : -22;
    /* Forced cold reload: drop whatever is loaded (and any staging in flight)
     * so the caller can upload a fresh catalog without knowing the old digest.
     * Selection is cleared so no hook can index past the now-empty catalog. */
    if (command == A7R3_LUT_CATALOG_RESET) {
        if (!detail_lock_acquire())
            return -11;
        clear_staging();
        staging_count = 0;
        staged_n = 0;
        kmem_zero((void *)staged_seen, sizeof(staged_seen));
        catalog_count = 0;
        catalog_digest = 0;
        /* Same transaction boundary as a normal publish: the catalog reset is
         * committed, so a failed Detail restore (recorded in detail_last_error)
         * does not make RESET report failure.  Lock timeout above is -11. */
        if (generation != UINT32_MAX)
            (void)publish_locked(0u, snapshots[generation & 1u].mask);
        detail_unlock();
        return 0;
    }
    if (catalog_count)
        return -16;
    if (command == A7R3_LUT_CATALOG_ABORT) {
        staging_count = 0;
        staged_n = 0;
        kmem_zero((void *)staged_seen, sizeof(staged_seen));
        return 0;
    }
    if (command == A7R3_LUT_CATALOG_COMMIT) {
        if (!staging_count || staged_n != staging_count)
            return -22;
        catalog_count = staging_count;
        catalog_digest = digest;
        staging_count = 0;
        staged_n = 0;
        kmem_zero((void *)staged_seen, sizeof(staged_seen));
        return 0;
    }
    if (!command || command > A7R3_LUT_MAX_DYN_LOOKS)
        return -22;
    if (staging_count)
        return -16;
    staging_count = (uint32_t)command;
    staged_n = 0;
    kmem_zero((void *)staged_seen, sizeof(staged_seen));
    return 0;
}

/* ------------------------------------------------------------------ */
/* 14-bit BULB RAW (C1: runtime-gated 96-byte code patch)             */
/* ------------------------------------------------------------------ */
/* Verified against the A7R3A fw1.00 av-cam image: the 96 bytes at this
 * address are byte-identical to the A7R3 v3.10 block upstream patches. */
#define BULB14_VA      0x6391A56Eu
#define BULB14_LEN     96u

static const unsigned char bulb14_orig[BULB14_LEN] = {
    0x2a, 0xd0, 0x90, 0xf8, 0x78, 0x30, 0x13, 0xf0,
    0x40, 0x0f, 0x29, 0xd0, 0x24, 0xe0, 0x04, 0xf5,
    0xc6, 0x43, 0xd3, 0xf8, 0x90, 0x30, 0x1b, 0xbb,
    0xd4, 0xf8, 0xf4, 0x34, 0x4e, 0x2b, 0x0a, 0xd0,
    0x04, 0xdc, 0x0b, 0x2b, 0x05, 0xd0, 0x35, 0x2b,
    0x1a, 0xd1, 0x06, 0xe0, 0x4f, 0x2b, 0x17, 0xd1,
    0x05, 0xe0, 0x37, 0x23, 0x04, 0xe0, 0x50, 0x23,
    0x02, 0xe0, 0x38, 0x23, 0x00, 0xe0, 0x51, 0x23,
    0xc4, 0xf8, 0xf4, 0x34, 0xd4, 0xf8, 0xf4, 0x04,
    0xc7, 0xf7, 0xcb, 0xfe, 0x01, 0x23, 0xc4, 0xf8,
    0xac, 0x39, 0xc4, 0xf8, 0x6c, 0x07, 0x70, 0xbd,
    0x94, 0xf8, 0xf6, 0x37, 0x00, 0x2b, 0xd6, 0xd0,
};

static const unsigned char bulb14_patch[BULB14_LEN] = {
    0x05, 0xd0, 0x90, 0xf8, 0x78, 0x30, 0x13, 0xf0,
    0x40, 0x0f, 0x29, 0xd0, 0x00, 0xbf, 0x04, 0xf5,
    0xc6, 0x43, 0xd3, 0xf8, 0x90, 0x30, 0xfb, 0xb9,
    0xd4, 0xf8, 0xf4, 0x34, 0x4e, 0x2b, 0x0a, 0xd0,
    0x04, 0xdc, 0x0b, 0x2b, 0x05, 0xd0, 0x35, 0x2b,
    0x1a, 0xd1, 0x06, 0xe0, 0x4f, 0x2b, 0x17, 0xd1,
    0x05, 0xe0, 0x37, 0x23, 0x04, 0xe0, 0x50, 0x23,
    0x02, 0xe0, 0x38, 0x23, 0x00, 0xe0, 0x51, 0x23,
    0xc4, 0xf8, 0xf4, 0x34, 0xd4, 0xf8, 0xf4, 0x04,
    0xc7, 0xf7, 0xcb, 0xfe, 0x01, 0x23, 0xc4, 0xf8,
    0xac, 0x39, 0xc4, 0xf8, 0x6c, 0x07, 0x70, 0xbd,
    0xd4, 0xf8, 0xb8, 0x31, 0x00, 0x2b, 0xdb, 0xd0,
};

/* The six halfwords that differ between the two blocks. */
static const struct {
    unsigned short off;
    unsigned short on;
    unsigned short off_val;
} bulb14_words[6] = {
    {  0u, 0xd005u, 0xd02au },
    { 12u, 0xbf00u, 0xe024u },
    { 22u, 0xb9fbu, 0xbb1bu },
    { 88u, 0xf8d4u, 0xf894u },
    { 90u, 0x31b8u, 0x37f6u },
    { 94u, 0xd0dbu, 0xd0d6u },
};

static volatile int bulb14_state;    /* -1 unknown, 0 off, 1 on */
static volatile int bulb14_seen;     /* bit0: ORIG seen, bit1: PATCH seen */
/* Set when our own write/rollback could not be verified; cleared once the
 * complete block is back in one of the two known states.  Only such a block
 * (and only when every byte is one of the two known values) may be
 * re-normalised after a failed partial write. */
static volatile int bulb14_dirty;

/* True when every byte still equals the original or the patched value, i.e.
 * the block is a mix of known halfwords rather than a foreign firmware. */
static int bulb14_block_known(void)
{
    const unsigned char *live = (const unsigned char *)BULB14_VA;
    unsigned int i;

    for (i = 0; i < BULB14_LEN; i++)
        if (live[i] != bulb14_orig[i] && live[i] != bulb14_patch[i])
            return 0;
    return 1;
}

static void bulb14_note_state(void)
{
    const unsigned char *live = (const unsigned char *)BULB14_VA;
    int seen = 0;

    if (bytes_equal(live, bulb14_orig, BULB14_LEN))
        seen |= 1;
    if (bytes_equal(live, bulb14_patch, BULB14_LEN))
        seen |= 2;
    bulb14_seen = seen;
    if (seen == 1) {
        bulb14_state = 0;
        bulb14_dirty = 0;
    } else if (seen == 2) {
        bulb14_state = 1;
        bulb14_dirty = 0;
    } else {
        bulb14_state = -1;
    }
}

static int bulb14_write_words(int on)
{
    unsigned int i;
    int failed = 0;
    for (i = 0; i < 6u; i++) {
        unsigned short v = on ? bulb14_words[i].on : bulb14_words[i].off_val;
        if (safe_write((void *)(BULB14_VA + bulb14_words[i].off), &v, 2u) != 0)
            failed = -5;
    }
    /* Clean every cache line covered by the 96-byte block, not just the
     * first and last: the four lines in between must reach PoC before the
     * I-cache invalidation too. */
    clean_range(BULB14_VA, BULB14_LEN);
    invalidate_instructions_is();
    return failed;
}

struct bulb14_job { int on; };

static int do_bulb14_switch(void *arg)
{
    struct bulb14_job *job = (struct bulb14_job *)arg;
    const unsigned char *want = job->on ? bulb14_patch : bulb14_orig;
    int prev;

    if (bytes_equal((const unsigned char *)BULB14_VA, want, BULB14_LEN)) {
        bulb14_dirty = 0;
        return 0;
    }
    /* Only ever move between the two known states.  A block left mixed by a
     * failed rollback is accepted only while it is still made solely of
     * known bytes (see bulb14_dirty / bulb14_block_known). */
    if (bytes_equal((const unsigned char *)BULB14_VA, bulb14_orig, BULB14_LEN))
        prev = 0;
    else if (bytes_equal((const unsigned char *)BULB14_VA, bulb14_patch, BULB14_LEN))
        prev = 1;
    else if (bulb14_dirty && bulb14_block_known())
        prev = 0;      /* a known partial mix is normalised back to stock on failure */
    else
        return -22;
    if (bulb14_write_words(job->on) != 0 ||
        !bytes_equal((const unsigned char *)BULB14_VA, want, BULB14_LEN)) {
        /* A partial set of halfword writes must never be left behind: try to
         * put the previous complete block back before reporting failure. */
        bulb14_dirty = 1;
        (void)bulb14_write_words(prev);
        if (bytes_equal((const unsigned char *)BULB14_VA,
                        prev ? bulb14_patch : bulb14_orig, BULB14_LEN)) {
            bulb14_dirty = 0;      /* rollback complete: known state again */
            bulb14_state = prev;
        } else {
            bulb14_state = -1;
        }
        return -5;
    }
    bulb14_dirty = 0;
    return 0;
}

static int bulb14_apply(int on)
{
    struct bulb14_job job;
    int rc;

    if ((BULB14_VA & 1u) != 0u)
        return -22;
    job.on = on ? 1 : 0;
    rc = stop_machine(do_bulb14_switch, &job, 0);
    /* Also runs after a failed switch so a rolled-back block is not left in
     * another CPU's instruction cache.  Never call on_each_cpu from inside
     * the stop_machine callback itself. */
    on_each_cpu(invalidate_instructions, 0, 1);
    if (rc == 0) {
        bulb14_state = job.on;
        printk("a7r3_fl4: bulb14 %s\n", job.on ? "on" : "off");
    }
    return rc;
}

/* ------------------------------------------------------------------ */
/* BT -> STAPLE tracking AF (pure RAM)                                 */
/*                                                                     */
/* 站点表/地址换算与安全逻辑来自 C:\dsh workspace\staple：              */
/*   P0 离线校验 PASS，P1 只读探针真机逐字节一致，                      */
/*   P2/P3 实机启用：human=70 animal=1216，人⇄动物切换不崩，rmmod 可还原。 */
/* 宿主是固件自己的静态对象（guard/face/animal），不是我们分配的内存。  */
/* ------------------------------------------------------------------ */
long (*a7r3_staple_pw)(void *, const void *, unsigned long);

static unsigned char staple_feat_patch[A7R3_STAPLE_FEAT_LEN];
static volatile uint32_t staple_human_hits;
static volatile uint32_t staple_animal_hits;
static volatile int staple_state;      /* -1 unknown, 0 off, 1 on */
/* Set when our own write/rollback could not be verified; cleared once all
 * sites and the feature hook are back in one known state. */
static volatile int staple_dirty;

void fl4_staple_feat_c(uint32_t fc_top, uint32_t msg)
{
    a7r3_staple_bind_feature_c(fc_top, msg, &staple_human_hits, &staple_animal_hits);
}

/* 16 字节补丁跳到这里；恢复点 = 钩子口 + 0x10 | 1（Thumb）。 */
__attribute__((naked, noinline)) void fl4_staple_feat_entry(void)
{
    __asm__ volatile(
        "push {r0-r3, r12, lr}\n"
        "mov  r0, r5\n"
        "mov  r1, r4\n"
        "bl   fl4_staple_feat_c\n"
        "pop  {r0-r3, r12, lr}\n"
        "mov  r0, sp\n"
        "ldr  r12, =0x63b12b35\n"
        "bx   r12\n"
        ".ltorg\n"
    );
}

struct staple_job { int on; };

static int do_staple_switch(void *arg)
{
    struct staple_job *job = (struct staple_job *)arg;
    int cur = a7r3_staple_probe_all(staple_feat_patch);
    int want = job->on ? 1 : 0;
    int prev;

    if (cur < 0) {
        /* A previous write/rollback failed.  A mixed state made only of the
         * known per-site patterns may be normalised by writing a complete
         * state again; anything else is a foreign image and is refused. */
        if (!staple_dirty || !a7r3_staple_all_known(staple_feat_patch))
            return -22;
        prev = 0;                 /* safe rollback target: stock state */
    } else {
        if (cur == want) {
            staple_dirty = 0;
            return 0;
        }
        prev = cur;
    }

    if (a7r3_staple_write_all_raw(staple_feat_patch, want) != 0) {
        staple_dirty = 1;
        a7r3_staple_write_all_raw(staple_feat_patch, prev);
        a7r3_staple_flush_caches();
        if (a7r3_staple_probe_all(staple_feat_patch) == prev)
            staple_dirty = 0;
        return -5;
    }
    a7r3_staple_flush_caches();
    if (a7r3_staple_probe_all(staple_feat_patch) != want) {
        staple_dirty = 1;
        a7r3_staple_write_all_raw(staple_feat_patch, prev);
        a7r3_staple_flush_caches();
        if (a7r3_staple_probe_all(staple_feat_patch) == prev)
            staple_dirty = 0;
        return -5;
    }
    staple_dirty = 0;
    return 0;
}

/* 每次操作前刷新：钩子地址依赖模块加载地址，必须在运行时生成。
 * 与上游一致，这里**不**检查宿主对象是否已构造 —— guard 只在钩子里用于惰性构造。 */
static int staple_prepare(void)
{
    a7r3_staple_pw =
        (long (*)(void *, const void *, unsigned long))(uintptr_t)fn_probe_kernel_write;
    a7r3_staple_build_feat_patch(staple_feat_patch,
                                 (uint32_t)(uintptr_t)&fl4_staple_feat_entry);
    return 0;
}

static int staple_apply(int on)
{
    struct staple_job job;
    int rc;

    staple_prepare();
    job.on = on ? 1 : 0;
    rc = stop_machine(do_staple_switch, &job, 0);
    /* Also invalidate after a failed/rolled-back switch: the rollback inside
     * stop_machine only ran cache maintenance on the executing CPU.  Never
     * call on_each_cpu from inside the stop_machine callback itself. */
    on_each_cpu(invalidate_instructions, 0, 1);
    if (rc == 0) {
        staple_state = job.on;
        printk("a7r3_fl4: staple %s (human=%u animal=%u)\n",
               job.on ? "on" : "off", staple_human_hits, staple_animal_hits);
    }
    return rc;
}

static long staple_control(unsigned long cmd)
{
    int st;

    if (cmd == A7R3_STAPLE_CMD_HITS)
        return (long)(staple_human_hits + staple_animal_hits);
    staple_prepare();
    st = a7r3_staple_probe_all(staple_feat_patch);
    if (st < 0) {
        /* Only ON/OFF may repair a known mix left by our own failed write. */
        if (!staple_dirty || !a7r3_staple_all_known(staple_feat_patch) ||
            (cmd != A7R3_STAPLE_CMD_ON && cmd != A7R3_STAPLE_CMD_OFF))
            return -22;                   /* 运行镜像与站点表不符：拒绝 */
    } else {
        staple_state = st;
        staple_dirty = 0;
    }
    if (cmd == A7R3_STAPLE_CMD_QUERY)
        return (long)st;
    if (cmd == A7R3_STAPLE_CMD_ON)
        return (long)staple_apply(1);
    if (cmd == A7R3_STAPLE_CMD_OFF)
        return (long)staple_apply(0);
    return -22;
}

static long control(unsigned int fd, const void *buf, unsigned long count)
{
    uint32_t sel = snapshots[generation & 1u].sel;
    uint32_t mask = snapshots[generation & 1u].mask;
    uint32_t packed = (uint32_t)(uintptr_t)buf;
    A7r3LookAdjust next = adjust;
    A7r3Detail next_detail = detail;
    int prc;
    int detail_explicit = 0;      /* only FD_DETAIL SET / RESET report the side effect */

    /* Every state-changing command goes through the same privileged gate.
     * The write() hook can be reached by any local task that guesses these
     * numeric descriptors; CAP_SYS_ADMIN is this camera's root/plugin boundary. */
    if (!fn_capable || !fn_capable(21))
        return -1;

    if (fd == A7R3_LUT_FD_LOAD || fd == A7R3_LUT_FD_CATALOG) {
        return (fd == A7R3_LUT_FD_LOAD) ? stage_look(buf, count)
                                        : catalog_control(count, packed);
    }
    if (fd == A7R3_LUT_FD_BULB14) {
        long rc;
        bulb14_note_state();
        if (count == A7R3_BULB14_CMD_QUERY)
            return (bulb14_state >= 0) ? (long)bulb14_state : -22;
        if (bulb14_state < 0 &&
            !(bulb14_dirty && bulb14_block_known()))
            return -22;                       /* running image differs: refuse */
        if (count == A7R3_BULB14_CMD_ON)
            rc = bulb14_apply(1);
        else if (count == A7R3_BULB14_CMD_OFF)
            rc = bulb14_apply(0);
        else
            return -22;
        return rc;
    }
    if (fd == A7R3_LUT_FD_STAPLE)
        return staple_control(count);
    if (hot_staging && fd != A7R3_LUT_FD_STAT)
        return -16;

    switch (fd) {
    case A7R3_LUT_FD_ABI:
        return (long)A7R3_FL4_ABI_VERSION;
    case A7R3_LUT_FD_APPLY:
        if ((packed >> 29) || count > catalog_count)
            return -22;
        next = a7r3_lut_unpack_adjust(packed);
        sel = (uint32_t)count;
        break;
    case A7R3_LUT_FD_SEL:
        if (count > catalog_count)
            return -22;
        sel = (uint32_t)count;
        break;
    case A7R3_LUT_FD_ADJ:
        if ((count >> 16) ||
            (count & 255u) < 7u || (count & 255u) > 25u ||
            ((count >> 8) & 255u) < 7u || ((count >> 8) & 255u) > 25u)
            return -22;
        next.contrast = (int8_t)((int)(count & 255u) - 16);
        next.saturation = (int8_t)((int)((count >> 8) & 255u) - 16);
        break;
    case A7R3_LUT_FD_TONE:
        if ((count & 255u) < 7u || (count & 255u) > 25u ||
            ((count >> 8) & 255u) < 7u || ((count >> 8) & 255u) > 25u)
            return -22;
        next.highlights = (int8_t)((int)(count & 255u) - 16);
        next.shadows = (int8_t)((int)((count >> 8) & 255u) - 16);
        next.fade = (uint8_t)((count >> 16) & 255u);
        next.strength10 = (uint8_t)((count >> 24) & 255u);
        break;
    case A7R3_LUT_FD_MASK:
        if (count > 15u)
            return -22;
        mask = (uint32_t)count;
        break;
    case A7R3_LUT_FD_DETAIL:
        /* Arming control is always parsed (but only after the CAP_SYS_ADMIN
         * gate above and the hot-staging gate).  ARM/DISARM do not publish. */
        if (count == A7R3_DETAIL_CMD_ARM)
            return (long)detail_arm();
        if (count == A7R3_DETAIL_CMD_DISARM)
            return (long)detail_disarm();
        /* THIS TREE: default disarmed.  Reject SET/QUERY/RESET (and unknown
         * ops) before any packed-word validation, read, write or publish. */
        if (!detail_armed)
            return -13;
        if (count == A7R3_DETAIL_CMD_QUERY)
            return (long)a7r3_lut_pack_detail(detail);
        if (count == A7R3_DETAIL_CMD_SET) {
            if (!a7r3_lut_detail_valid(packed))
                return -22;
            next_detail = a7r3_lut_unpack_detail(packed);
            detail_explicit = 1;
            break;
        }
        if (count == A7R3_DETAIL_CMD_RESET) {
            next_detail = a7r3_lut_detail_default();
            detail_explicit = 1;
            break;
        }
        return -22;
    case A7R3_LUT_FD_STAT:
        bulb14_note_state();
        printk("a7r3_fl4: gen=%u sel=%u mask=%x str=%u cat=%u en=%d%d%d%d%d app=%u,%u byp=%u,%u pp=%u bulb=%d staple=%d hits=%u,%u\n",
               generation, sel, mask, (unsigned int)adjust.strength10, catalog_count,
               sites[0].state == 1, sites[1].state == 1, sites[2].state == 1,
               sites[3].state == 1, sites[4].state == 1,
               applied_count[0], applied_count[1],
               bypass_count[0], bypass_count[1], pp_active, bulb14_state,
               staple_state, staple_human_hits, staple_animal_hits);
        printk("a7r3_fl4: calls=%u,%u,%u,%u,%u (coord,photoA,preview,grid,photoB) gen=%u,%u,%u,%u,%u\n",
               hook_calls[A7R3_HOOK_COORD], hook_calls[A7R3_HOOK_PHOTO_GAMMA_A],
               hook_calls[A7R3_HOOK_PREVIEW_GAMMA], hook_calls[A7R3_HOOK_GRID],
               hook_calls[A7R3_HOOK_PHOTO_GAMMA_B],
               hook_hits[A7R3_HOOK_COORD], hook_hits[A7R3_HOOK_PHOTO_GAMMA_A],
               hook_hits[A7R3_HOOK_PREVIEW_GAMMA], hook_hits[A7R3_HOOK_GRID],
               hook_hits[A7R3_HOOK_PHOTO_GAMMA_B]);
        if (obs_preview_ok)
            printk("a7r3_fl4: pseg=%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
                   obs_preview_seg[0], obs_preview_seg[1], obs_preview_seg[2],
                   obs_preview_seg[3], obs_preview_seg[4], obs_preview_seg[5],
                   obs_preview_seg[6], obs_preview_seg[7], obs_preview_seg[8]);
        if (obs_photo_ok)
            printk("a7r3_fl4: cseg=%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
                   obs_photo_seg[0], obs_photo_seg[1], obs_photo_seg[2],
                   obs_photo_seg[3], obs_photo_seg[4], obs_photo_seg[5],
                   obs_photo_seg[6], obs_photo_seg[7], obs_photo_seg[8]);
        printk("a7r3_fl4: detail armed=%d detail support=%d cs_support=%d ovr=%d cs_active=%d saved=%d/%d last_err=%d\n",
               detail_armed, detail_supported, cs_supported, detail_override_active,
               cs_active, detail_saved_valid, cs_saved_valid, detail_last_error);
        printk("a7r3_fl4: detail bits=%08x level=%d mode=%u vh=%d bw=%u limit=%u crisp=%u hi=%u ovr=%d sup=%d\n",
               a7r3_lut_pack_detail(detail), (int)detail.level, (unsigned)detail.mode,
               (int)detail.vh, (unsigned)detail.bw, (unsigned)detail.limit,
               (unsigned)detail.crisp, (unsigned)detail.hi, detail_override_active,
               detail_supported);
        {
            uint8_t st[7], ca[7], cb[7];
            /* Read-only diagnostics; COPY_A is shown but never used for
             * drift/restore decisions (it is a co-tenant writer area). */
            if (detail_supported &&
                detail_read_at(A7CAM_DETAIL_STATE, st) == 0 &&
                detail_read_at(A7CAM_DETAIL_COPY_A, ca) == 0 &&
                detail_read_at(A7CAM_DETAIL_COPY_B, cb) == 0)
                printk("a7r3_fl4: detail raw state=%02x%02x%02x%02x%02x%02x%02x a=%02x%02x%02x%02x%02x%02x%02x b=%02x%02x%02x%02x%02x%02x%02x\n",
                       st[0],st[1],st[2],st[3],st[4],st[5],st[6],
                       ca[0],ca[1],ca[2],ca[3],ca[4],ca[5],ca[6],
                       cb[0],cb[1],cb[2],cb[3],cb[4],cb[5],cb[6]);
        }
        {
            uint8_t cs[2];
            if (cs_supported && cs_read2(cs) == 0)
                printk("a7r3_fl4: cs raw state=%02x b=%02x saved_state=%02x saved_b=%02x zero_writes=%u reasserts=%u active=%d saved=%d detail_reasserts=%u reassert_fail=%u\n",
                       cs[0],cs[1],cs_saved[0],cs_saved[1],cs_zero_writes,cs_reasserts,
                       cs_active,cs_saved_valid,detail_reasserts,detail_reassert_fail);
            else
                printk("a7r3_fl4: cs unsupported support=%d active=%d\n", cs_supported, cs_active);
        }
        return 0;
    default:
        return -22;
    }

    if (!a7r3_lut_adjust_valid(next))
        return -22;
    if (generation == UINT32_MAX)
        return -75;
    /* Serialize the state commit + publish (including PP Detail apply /
     * restore and CS zeroing) with detail_reassert().  The lock is taken
     * before any global state changes; a bounded timeout returns -11 and
     * leaves everything untouched.
     *
     * Transaction boundary (this tree): once the snapshot/catalog/generation
     * is committed the LUT command HAS succeeded.  A failed PP/CS side effect
     * is recorded in detail_last_error (STAT) and left to the hot path /
     * DISARM; it must not make the committed ordinary command look failed
     * (SEL/APPLY/ADJ/TONE/MASK and friends return 0).  Only FD_DETAIL SET and
     * RESET, which exist solely to change the Detail side effect, return the
     * publish result (-5 on failure); the lock timeout above is -11 for all. */
    if (!detail_lock_acquire())
        return -11;
    adjust = next;
    detail = next_detail;
    prc = publish_locked(sel, mask);
    detail_unlock();
    if (detail_explicit && prc == 0)
        detail_reassert_fail = 0;   /* explicit successful SET/RESET re-arms repair */
    if (detail_explicit)
        return (long)prc;
    return 0;
}

long fl4_write_hook(unsigned int fd, const void *buf, unsigned long count)
{
    long result;

    if (fd < A7R3_LUT_FD_SEL || (fd > A7R3_LUT_FD_STAPLE && fd != A7R3_LUT_FD_ABI))
        return ((long (*)(unsigned int, const void *, unsigned long))(uintptr_t)orig_write)(fd, buf, count);
    if (!try_lock_writer())
        return -16;
    result = control(fd, buf, count);
    dmb_ish();
    load_busy = 0u;
    return result;
}

/* ------------------------------------------------------------------ */
/* init                                                               */
/* ------------------------------------------------------------------ */
static void setup_sites(void)
{
    sites[0].name = "coord";
    sites[0].address = SITE_COORD;
    sites[0].original = orig_coord;
    sites[0].length = 12;
    sites[0].entry = (uintptr_t)&fl4_entry_coord;
    sites[0].use_blx = 1;

    sites[1].name = "grid";
    sites[1].address = SITE_GRID;
    sites[1].original = orig_grid;
    sites[1].length = 12;
    sites[1].entry = (uintptr_t)&fl4_grid_adapter;
    sites[1].use_blx = 0;

    sites[2].name = "pgamma";
    sites[2].address = SITE_PGAMMA;
    sites[2].original = orig_pgamma;
    sites[2].length = 14;
    sites[2].entry = (uintptr_t)&fl4_entry_pgamma;
    sites[2].use_blx = 0;

    sites[3].name = "photoa";
    sites[3].address = SITE_PHOTOA;
    sites[3].original = orig_photoa;
    sites[3].length = 12;
    sites[3].entry = (uintptr_t)&fl4_entry_photoa;
    sites[3].use_blx = 0;

    sites[4].name = "photob";
    sites[4].address = SITE_PHOTOB;
    sites[4].original = orig_photob;
    sites[4].length = 12;
    sites[4].entry = (uintptr_t)&fl4_entry_photob;
    sites[4].use_blx = 0;
}

int init_module(void)
{
    int ret;
    unsigned int i, ok = 0;

    fn_copy_from_user = (void *)kallsyms_lookup_name("arm_copy_from_user");
    if (!fn_copy_from_user)
        fn_copy_from_user = (void *)kallsyms_lookup_name("__copy_from_user");
    fn_probe_kernel_write = (void *)kallsyms_lookup_name("probe_kernel_write");
    fn_probe_kernel_read = (void *)kallsyms_lookup_name("probe_kernel_read");
    /* Read-only signature probes.  They only read av-cam text/state; nothing
     * is written until a later explicit FD_DETAIL ARM plus SET/RESET. */
    detail_supported = detail_probe_support();
    cs_supported = cs_probe_support();
    detail_armed = 0;                 /* THIS TREE: never auto-arm at init */
    printk("a7r3_fl4: detail support=%d cs_support=%d armed=%d\n",
           detail_supported, cs_supported, detail_armed);
    fn_capable    = (void *)kallsyms_lookup_name("capable");
    syscall_table = (uint32_t *)kallsyms_lookup_name("sys_call_table");
    if (!fn_capable || !fn_copy_from_user || !syscall_table || !syscall_table[NR_WRITE])
        return -38;
#ifndef FL4_DRYRUN
    /* A raw-store fallback after probe_kernel_write failed can oops a readonly
     * text page.  The real patch path requires the fault-safe writer. */
    if (!fn_probe_kernel_write)
        return -38;
#endif

    kmem_zero((void *)catalog, sizeof(catalog));
    kmem_zero((void *)&snapshots[0], sizeof(snapshots));
    snapshots[0].grid = FL4_ZERO_GRID_1620;
    snapshots[1].grid = FL4_ZERO_GRID_1620;
    /* No hooks are installed yet and detail_armed is 0, so this publishes
     * the initial observation snapshot without touching PP/CS or needing
     * the detail_owner lock. */
    (void)publish_locked(0u, 15u);

    setup_sites();

#ifdef FL4_DRYRUN
    /* Read-only probe build: report what the *running* av-cam looks like and
     * unload again without writing a single byte. */
    {
        unsigned int matched = 0;
        printk("a7r3_fl4: A7R3A_FL4_PROBE_READ_ONLY_HARDENED\n");
        for (i = 0; i < SITE_COUNT; i++) {
            unsigned char cur[14];
            int good;
            if (safe_read(cur, (const void *)sites[i].address, sites[i].length) != 0 ||
                !bytes_equal(cur, sites[i].original, sites[i].length))
                good = 0;
            else
                good = 1;
            printk("a7r3_fl4: probe %s @%08x %s\n", sites[i].name,
                   (unsigned int)sites[i].address, good ? "MATCH" : "MISMATCH");
            if (good)
                matched++;
        }
        printk("a7r3_fl4: probe done %u/%u matched, nothing written (dry run)\n",
               matched, SITE_COUNT);
        return -22;   /* unload cleanly, no state left behind */
    }
#endif

    ret = stop_machine(do_patch_all, 0, 0);
    on_each_cpu(invalidate_instructions, 0, 1);
    if (ret < 0) {
        /* do_patch_all() already tried to roll back.  If that failed (or the
         * failing site may still hold a prefix of the patch), retry through
         * the same verified restore path before deciding what to do. */
        if (sites_touched()) {
            if (stay_loaded_if_touched("patch failure"))
                return 0;
            printk("a7r3_fl4: patch write/verify failed: %d (rolled back after retry)\n", ret);
            return ret;
        }
        printk("a7r3_fl4: patch write/verify failed: %d (rolled back)\n", ret);
        return ret;
    }
    for (i = 0; i < SITE_COUNT; i++) {
        if (sites[i].state == SITE_PATCHED) {
            ok++;
            printk("a7r3_fl4: site %s @%08x patched -> %08x\n",
                   sites[i].name, (unsigned int)sites[i].address,
                   (unsigned int)sites[i].entry);
        } else {
            printk("a7r3_fl4: site %s @%08x gate FAILED (not patched)\n",
                   sites[i].name, (unsigned int)sites[i].address);
        }
    }
    if (ok != SITE_COUNT) {
        /* All five pipeline sites are one patch unit.  Never continue with a
         * subset of LUT hooks: that produces silently inconsistent output. */
        printk("a7r3_fl4: only %u/%u sites matched (need all); rolling back and refusing to install\n",
               ok, SITE_COUNT);
        if (ok && stay_loaded_if_touched("partial match"))
            return 0;
        return -22;
    }

    orig_write = syscall_table[NR_WRITE];
    {
        uint32_t hook = (uint32_t)(uintptr_t)&fl4_write_hook;
        dmb_ish();
        if (safe_write(&syscall_table[NR_WRITE], &hook, 4) != 0 ||
            syscall_table[NR_WRITE] != hook) {
            printk("a7r3_fl4: sys_call_table[%u] is not writable (was %08x); "
                   "restoring the av-cam sites\n", (unsigned)NR_WRITE, orig_write);
            /* A partial 4-byte store must not leave a caller-supplied
             * pointer in sys_call_table.  Put the original handler back and
             * verify it before unwinding the av-cam sites. */
            if (syscall_table[NR_WRITE] != orig_write &&
                (safe_write(&syscall_table[NR_WRITE], &orig_write, 4) != 0 ||
                 syscall_table[NR_WRITE] != orig_write)) {
                printk("a7r3_fl4: sys_call_table[%u] could not be restored to %08x; "
                       "keeping module loaded\n", (unsigned)NR_WRITE, orig_write);
                publish_syscall_slot();
                return 0;
            }
            publish_syscall_slot();
            if (stay_loaded_if_touched("write hook failure"))
                return 0;
            return -5;
        }
        publish_syscall_slot();
    }
    printk("a7r3_fl4: installed %u/%u hooks, write hook via %s (orig_write=%08x)\n",
           ok, SITE_COUNT,
           fn_probe_kernel_write ? "probe_kernel_write" : "direct store", orig_write);
    return 0;
}
