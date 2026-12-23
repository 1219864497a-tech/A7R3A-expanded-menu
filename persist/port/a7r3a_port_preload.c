/* Glue between persist/preload/a7r3_persist_preload.c (existing worker) and
 * the integrated A7R3A device port + policy core (OFFLINE CANDIDATE).
 *
 * Build the preload DSO with:
 *   -DA7R3P_PRELOAD_ENABLE_WORKER=1
 *   -DA7R3P_PRELOAD_EXTERNAL_DEVICE_PORT=1
 * plus this file, a7r3a_port.c, persist_policy.c, persist_format.c, sha256.c.
 *
 * Final-candidate arming gate (default OFF):
 *   The worker constructor/wait/comm check in the existing preload file is
 *   compiled in (A7R3P_PRELOAD_ENABLE_WORKER=1), but this glue refuses to do
 *   anything at all until A7R3P_PRELOAD_ARMED is explicitly defined to 1.
 *   With the default 0, a7r3p_device_attempt() returns -38 (ENOSYS) before
 *   a7r3p_a7r3a_init(): no maps read, no Fsys, no SD write, no init_module,
 *   no dlopen, no /tmp_bt action.  This keeps the default DSO inert even if
 *   someone mistakenly loads it.  Do NOT arm/install/run this DSO without a
 *   separate explicit review and user authorization.
 *
 * When ARMED with the verified A7R3A constants (fs_type 0x03, A->PF 'E'):
 *   - existing worker waits A7R3P_PRELOAD_WAIT_MS (default 20000 ms),
 *     re-checks /proc/self/comm == "im.elf", then calls a7r3p_device_attempt();
 *   - a7r3p_boot() uses A7R3P_GRACE_MS (30000 ms) before health/OK;
 *   - policy core does: drive gate -> DISABLE -> STATE -> A/B manifests ->
 *     SHA/ELF validation -> TRYING write+readback -> FL4 init_module ->
 *     dlopen -> 30 s grace -> addon log health -> OK;
 *   - no PERSIST manifests/STATE -> NOOP_NO_VALID_SLOT (no SD write);
 *     invalid or TRYING STATE -> REFUSE (no write, no load).
 * The candidate is OFFLINE ONLY: the FL4 init_module path, real STATE layout
 * on SD, full SD write layout and all activation/installation steps are not
 * yet approved for camera use.
 */
#include "a7r3a_port.h"

#ifndef A7R3P_PRELOAD_ARMED
#define A7R3P_PRELOAD_ARMED 0
#endif

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(A7R3P_PRELOAD_ARMED == 0 || A7R3P_PRELOAD_ARMED == 1,
               "A7R3P_PRELOAD_ARMED must be 0 or 1");
#endif

/* True-cold readiness: at the fixed 20 s worker wake, libInfraFsys.so / libdl
 * may not be mapped into im.elf yet.  Re-check maps every 200 ms for up to
 * 360 s, only invoking a7r3p_a7r3a_init() once both are present.  No SD write,
 * no mount, no init_module and no Fsys lock is taken while just waiting. */
#ifndef A7R3P_PRELOAD_INIT_POLL_MS
#define A7R3P_PRELOAD_INIT_POLL_MS 200u
#endif
#ifndef A7R3P_PRELOAD_INIT_TIMEOUT_MS
#define A7R3P_PRELOAD_INIT_TIMEOUT_MS 360000u
#endif
#define A7R3P_PRELOAD_INIT_MAX_ROUNDS \
    ((A7R3P_PRELOAD_INIT_TIMEOUT_MS + A7R3P_PRELOAD_INIT_POLL_MS - 1u) / \
     A7R3P_PRELOAD_INIT_POLL_MS)

/* BSS: policy scratch buffers (~3.25 MiB in persist_policy.c) plus this
 * device object (~35 KiB on ARM).  Pages are untouched in non-im.elf
 * processes because the constructor only reads /proc/self/comm there. */
static struct a7r3p_a7r3a_dev a7r3p_g_port_dev;
static struct a7r3p_boot a7r3p_g_boot;
static int a7r3p_g_init_ready; /* set ONLY after wait_init succeeded */
static struct a7r3p_a7r3a_init_diag a7r3p_g_init_diag __attribute__((used));
/* EXEC-trigger wait diagnostics (BSS, zero-initialised; appended marker
 * block EXEC_STATE=/EXEC_ROUNDS=/EXEC_PATCH_CS=/EXEC_HIT_CS=/EXEC_HIT=/
 * EXEC_HIT_COUNT=/EXEC_WAIT_MS=).  Kept in RAM even when the hook never fires
 * (then no tmpfs marker can be written), readable via /proc/<pid>/mem. */
static struct a7r3p_a7r3a_exec_diag a7r3p_g_exec_diag __attribute__((used));
/* Last ARMED finish rc, kept in RAM (BSS) for read-only /proc/PID/mem checks
 * when no safe tmpfs exists to write the smoke marker (e.g. ensure failed). */
static volatile int a7r3p_g_smoke_last_rc __attribute__((used));
static uint32_t a7r3p_g_entry_cs;
static volatile uint32_t a7r3p_g_smoke_total_ms __attribute__((used));
/* ARMED single-shot: the EXEC hook only sets a flag, the one worker thread
 * calls a7r3p_device_attempt() once.  Even if it were called again, this
 * atomic exchange makes any later call return immediately: wait_init/boot are
 * never re-run and existing STATE/policy state is never reset. (Unarmed
 * builds still return -38 before touching this guard.) */
static volatile uint32_t a7r3p_g_attempt_once __attribute__((used));

/* ARMED smoke only: after a7r3p_boot() (or an init failure) has returned,
 * a7r3p_a7r3a_write_smoke_result() first re-checks the strict last-/tmp_bt
 * tmpfs rule and only then writes the fixed RAM marker
 * /tmp_bt/a7r3_persist_smoke_result.txt ("ARMED_RC=<rc>\n").  It makes no
 * Fsys/SD/Flash call; a7r3p_boot() has already released all drive locks. */
static int a7r3p_armed_smoke_finish(int rc)
{
    struct a7r3p_a7r3a_smoke_detail d = {0};
    uint32_t now_cs = a7r3p_a7r3a_uptime_cs();
    uint32_t total_ms = 0u;

    a7r3p_g_smoke_last_rc = rc;
    if (a7r3p_g_entry_cs != 0u && now_cs >= a7r3p_g_entry_cs)
        total_ms = (now_cs - a7r3p_g_entry_cs) * 10u;
    a7r3p_g_smoke_total_ms = total_ms;
    d.fl4_step = a7r3p_g_port_dev.fl4_step;
    d.fl4_rc = a7r3p_g_port_dev.fl4_rc;
    d.fl4_aux = a7r3p_g_port_dev.fl4_aux;
    d.ensure_step = a7r3p_g_port_dev.ensure_step;
    d.ensure_rc = a7r3p_g_port_dev.ensure_rc;
    d.init_attempts = a7r3p_g_init_diag.attempts;
    d.init_rounds = a7r3p_g_init_diag.poll_rounds;
    d.init_light_checks = a7r3p_g_init_diag.light_checks;
    d.init_start_cs = a7r3p_g_init_diag.at_boot_cs;
    d.init_ready_cs = a7r3p_g_init_diag.init_ready_cs;
    d.init_ms = a7r3p_g_init_diag.init_elapsed_ms;
    d.total_ms = total_ms;
    d.early_get_drv_attempts = a7r3p_g_init_diag.early_get_drv_attempts;
    d.early_get_drv_ok = a7r3p_g_init_diag.early_get_drv_ok;
    d.early_get_drv_ok_cs = a7r3p_g_init_diag.early_get_drv_ok_cs;
    d.exec_state = a7r3p_g_exec_diag.state;
    d.exec_rounds = a7r3p_g_exec_diag.rounds;
    d.exec_patch_cs = a7r3p_g_exec_diag.patch_cs;
    d.exec_hit_cs = a7r3p_g_exec_diag.hit_cs;
    d.exec_hit = a7r3p_g_exec_diag.hit;
    d.exec_hit_count = a7r3p_g_exec_diag.hit_count;
    d.exec_wait_ms = a7r3p_g_exec_diag.wait_ms;
    d.mount_attempted = a7r3p_g_init_diag.mount_attempted;
    d.mount_before = a7r3p_g_init_diag.mount_before;
    d.mount_rc = a7r3p_g_init_diag.mount_rc;
    d.mount_letter = a7r3p_g_init_diag.mount_letter;
    d.mount_after = a7r3p_g_init_diag.mount_after;
    d.mount_after_cs = a7r3p_g_init_diag.mount_after_cs;
    (void)a7r3p_a7r3a_write_smoke_result_info(rc, &d);
    return rc;
}

/* Strong definition satisfying the weak extern in a7r3_persist_preload.c.
 * Returns an a7r3p_result code (the worker currently ignores it).
 * Default A7R3P_PRELOAD_ARMED=0: -38 (ENOSYS), no device action and no marker. */
int a7r3p_device_attempt(void)
{
    struct a7r3p_port port;
    int rc;

    if (A7R3P_PRELOAD_ARMED != 1)
        return -38; /* candidate compiled but intentionally not armed */
    if (__atomic_exchange_n(&a7r3p_g_attempt_once, 1u, __ATOMIC_ACQ_REL) != 0u)
        return A7R3P_RES_NOOP_ALREADY_ATTEMPTED;
    a7r3p_g_entry_cs = a7r3p_a7r3a_uptime_cs();
    /* EXEC-trigger gate (R3-style): BEFORE any Fsys init / SD access, wait
     * for viewUnified2.so, verify both CertificationLogo slots are exactly
     * the relocated stock pointers and install the in-RAM DIS/EXEC hooks.
     * Only after the EXEC hook sets its atomic flag does this function fall
     * through to the existing wait_init -> ensure_tmp_bt -> boot sequence.
     * The wait itself reads only /proc/self/maps and /proc/uptime, sleeps,
     * and (on a verified stock vtable) writes two vtable words in RAM; it
     * makes no Fsys/SD/FL4/dlopen call.  Refusal/timeout returns the unique
     * rc 17 without touching any of them and without writing a marker. */
    if (!a7r3p_a7r3a_wait_exec_trigger(&a7r3p_g_port_dev,
                                       A7R3P_EXEC_POLL_MS,
                                       A7R3P_EXEC_TIMEOUT_MS,
                                       &a7r3p_g_exec_diag)) {
        uint32_t now_cs = a7r3p_a7r3a_uptime_cs();
        if (a7r3p_g_entry_cs != 0u && now_cs >= a7r3p_g_entry_cs)
            a7r3p_g_smoke_total_ms = (now_cs - a7r3p_g_entry_cs) * 10u;
        a7r3p_g_smoke_last_rc = A7R3P_RES_NO_EXEC_TRIGGER;
        return A7R3P_RES_NO_EXEC_TRIGGER;
    }
    if (!a7r3p_g_init_ready) {
        if (!a7r3p_a7r3a_wait_init(&a7r3p_g_port_dev,
                                   A7R3P_PRELOAD_INIT_POLL_MS,
                                   A7R3P_PRELOAD_INIT_MAX_ROUNDS,
                                   &a7r3p_g_init_diag))
            return a7r3p_armed_smoke_finish(A7R3P_RES_NOOP_DRIVE_DENIED);
        a7r3p_g_init_ready = 1;
    }
    /* Only after the A-drive gates/init succeeded, and BEFORE any policy
     * STATE.TRYING write or FL4 init_module: make sure /tmp_bt is a tmpfs.
     * The ensure primitive may mount tmpfs ONLY on an already-existing
     * directory at /tmp_bt; failure returns a unique rc and skips boot
     * entirely (so no STATE write, no init_module, no dlopen). */
    if (!a7r3p_a7r3a_ensure_tmp_bt(&a7r3p_g_port_dev))
        return a7r3p_armed_smoke_finish(A7R3P_RES_FAIL_ENSURE_TMPFS);
    if (!a7r3p_a7r3a_make_port(&a7r3p_g_port_dev, &port))
        return a7r3p_armed_smoke_finish(A7R3P_RES_INVALID_PORT);
    rc = a7r3p_boot(&a7r3p_g_boot, &port);
    /* Marker is written even for NOOP_NO_VALID_SLOT (rc=5): after boot has
     * returned there is no held drive lock; only raw tmpfs syscalls follow. */
    return a7r3p_armed_smoke_finish(rc);
}
