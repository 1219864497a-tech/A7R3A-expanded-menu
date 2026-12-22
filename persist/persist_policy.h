/* A7R3A persistence prototype: host-portable state machine.
 *
 * The core never opens a path, never touches a block device and never calls
 * dlopen/init_module itself.  All I/O, the drive gate, the wait and the two
 * risky actions go through struct a7r3p_port, so the same decisions can be
 * compiled into a host harness (this repo) or, later, behind an independently
 * reviewed A7R3A device port (TODO, not part of this prototype).
 */
#ifndef A7R3P_POLICY_H
#define A7R3P_POLICY_H

#include <stdint.h>
#include "persist_format.h"

#ifdef __cplusplus
extern "C" {
#endif

/* read_file return codes: 0 = read, -2 = file absent, anything else = error. */
#define A7R3P_FILE_OK        0
#define A7R3P_FILE_ERROR    (-1)
#define A7R3P_FILE_MISSING  (-2)

/* Default grace period between the synchronous load calls returning success
 * and writing state=OK.  A crash before the OK write leaves state=TRYING.
 * "OK" is LIMITED: synchronous load calls returned success, grace_wait()
 * completed without error after at least the requested time, and the port's
 * explicit health_check() returned 0 at that moment.  It is NOT a complete
 * health, long-term stability or absence-of-async-failure guarantee. */
#define A7R3P_GRACE_MS       30000u

struct a7r3p_port {
    void *ctx;

    /* Must be called BEFORE any read/write.  Return 1 only if the already
     * selected drive is a whitelisted SD/MMC device with an explicitly
     * confirmed filesystem type (see a7r3p_drive_allowed()).  0 or negative
     * means deny; the core then does no file I/O and loads nothing. */
    int (*drive_is_allowed)(void *ctx);

    /* 1 = SD path is available for this attempt.  Must be cheap and must not
     * mount/write anything. */
    int (*sd_available)(void *ctx);

    /* Existence check for a flat file name (no content read, no size limit):
     * 1 = exists, 0 = absent, negative = error.  Used for DISABLE so that a
     * marker longer than any fixed buffer is still honoured. */
    int (*path_exists)(void *ctx, const char *name);

    /* Read file `name` below A7R3EXT\PERSIST\ (flat name, no separators).
     * Read at most cap bytes; *out_len = bytes read.  Return A7R3P_FILE_*.
     * A file larger than cap must not be silently truncated. */
    int (*read_file)(void *ctx, const char *name, uint8_t *buf, uint32_t cap,
                     uint32_t *out_len);

    /* Write exactly len bytes to `name`, flush/fsync it, return 0 on success.
     * The core does the read-back verification itself.  This must never be
     * pointed at flash-backed /tmp or /etc. */
    int (*write_file)(void *ctx, const char *name, const uint8_t *buf,
                      uint32_t len);

    /* Load the verified FL4 image (manifest loader ABI 1 / FL4 ABI 3).  Return
     * 0 on success.  On failure the loader must not dlopen the addon. */
    int (*load_fl4)(void *ctx, const uint8_t *image, uint32_t len,
                    const uint8_t sha256[32]);

    /* Stage + dlopen the verified plugin (RTLD_NOW).  Return 0 only means the
     * synchronous call returned a non-NULL handle, not that the plugin is
     * healthy. */
    int (*dlopen_plugin)(void *ctx, const uint8_t *image, uint32_t len,
                         const uint8_t sha256[32]);

    /* Wait at least ms milliseconds.  Return 0 ONLY after at least ms has
     * elapsed since the call; an implementation must loop over EINTR for the
     * remaining time (never return success early).  Nonzero = failed/aborted,
     * in which case the core does not write OK.  Must be non-NULL. */
    int (*grace_wait)(void *ctx, uint32_t ms);

    /* Explicit post-grace check performed after grace_wait() returned 0 and
     * before state=OK is written.  Return 0 only if the check passed, nonzero
     * on failure/unknown.  It proves only what this callback implements at
     * that instant; a NULL callback is rejected as INVALID_PORT. */
    int (*health_check)(void *ctx);

    /* Optional in-memory/tmpfs-only log sink.  Never required for safety. */
    void (*event)(void *ctx, const char *text);
};

/* One instance per im.elf process lifetime ("boot epoch").  attempt_started
 * must start at 0.  The core claims it with an atomic exchange at entry, so
 * even two concurrent calls with the same object admit only one; every later
 * call, including calls that would have been a no-op, returns
 * A7R3P_RES_NOOP_ALREADY_ATTEMPTED.  It is never reset.
 *
 * After a new process starts this in-memory latch is gone: the next boot relies
 * on the SD STATE.BIN TRYING/OK record plus the single-im.elf/one-worker
 * assumption, not on this field. */
struct a7r3p_boot {
    uint32_t attempt_started;   /* atomic, accessed with __atomic builtins */
    uint32_t grace_ms;          /* 0 = A7R3P_GRACE_MS; nonzero overrides (tests) */
};

enum a7r3p_result {
    A7R3P_RES_OK = 0,
    A7R3P_RES_NOOP_DISABLED,
    A7R3P_RES_NOOP_ALREADY_ATTEMPTED,
    A7R3P_RES_NOOP_DRIVE_DENIED,
    A7R3P_RES_NOOP_NO_SD,
    A7R3P_RES_NOOP_NO_VALID_SLOT,
    A7R3P_RES_REFUSE_STATE_TRYING,
    A7R3P_RES_REFUSE_STATE_INVALID,
    A7R3P_RES_REFUSE_STATE_WRITE,
    A7R3P_RES_REFUSE_GATE_CHANGED,
    A7R3P_RES_FAIL_FL4,
    A7R3P_RES_FAIL_DLOPEN,
    A7R3P_RES_FAIL_GRACE,
    A7R3P_RES_FAIL_HEALTH,
    A7R3P_RES_FAIL_OK_WRITE,
    A7R3P_RES_INVALID_PORT
};

/* Runs one attempt (or a no-op/refusal).  Call AFTER the caller/worker's own
 * wait/readiness logic.  The core state machine is:
 *
 *   (atomic entry claim) -> drive_is_allowed -> CHECK_DISABLE -> READ_STATE
 *     -> VALIDATE -> TRYING (SD write + readback)
 *     -> gate re-check -> load_fl4 -> gate re-check -> dlopen
 *     -> GRACE (grace_wait must return 0 after >= ms)
 *     -> health_check (must return 0) -> gate re-check
 *     -> OK (SD write + readback)
 *
 * OK therefore means only: the synchronous load callbacks returned success,
 * the full grace elapsed without error, and the explicit health check passed
 * at that instant.  It does not cover later/asynchronous faults or hangs.
 * A second call on the same boot object (even concurrent) returns
 * A7R3P_RES_NOOP_ALREADY_ATTEMPTED. */
int a7r3p_boot(struct a7r3p_boot *boot, const struct a7r3p_port *port);

const char *a7r3p_result_name(int result);

#ifdef __cplusplus
}
#endif

#endif /* A7R3P_POLICY_H */
