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
 *   - existing worker waits A7R3P_PRELOAD_WAIT_MS (the build sets 1000 ms),
 *     re-checks /proc/self/comm == "im.elf", then calls a7r3p_device_attempt();
 *   - device_attempt FIRST waits for the EXEC hook only (/proc/self/maps +
 *     /proc/uptime + nanosleeps, two RAM vtable writes; NO Fsys/SD call);
 *   - after the EXEC hit it calls a7r3p_a7r3a_try_init_once() EXACTLY ONCE
 *     (one a7r3p_a7r3a_init attempt; no polling/retry, no light modes, no
 *     early get_drv, no Fsys_Mount).  If that init fails the attempt stops
 *     immediately with in-RAM a7r3p_g_smoke_last_rc =
 *     A7R3P_RES_ONESHOT_INIT_FAIL (18) and a7r3p_g_init_diag filled;
 *     ensure/boot are NOT run.  (No marker is written unless /tmp_bt is
 *     already a verified tmpfs - unchanged smoke-writer rule.)
 *   - only after the one-shot init succeeded: ensure_tmp_bt, make_port and
 *     the existing policy boot run as before;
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

/* MINIMAL ONE-SHOT DEVICE PATH: after the EXEC hit there is exactly ONE
 * a7r3p_a7r3a_try_init_once() attempt.  There is deliberately NO polling /
 * timeout macro, NO wait_init reference, NO active_mount_once call and no
 * direct init call in this glue.  The legacy wait_init/active-mount code is
 * host-test-only in a7r3a_port.c (compiled out of the ARM DSO) and is not
 * reachable from here. */

/* Post-EXEC no-Fsys grace delay: after the EXEC hook fired (its UI callback
 * has returned), sleep this long BEFORE the single try_init_once().  Pure
 * nanosleep via a7r3p_a7r3a_post_exec_delay(): NO maps/Fsys/SD/lock calls
 * during the delay.  Compile-time overrideable; default 1500 ms. */
#ifndef A7R3P_PRELOAD_POST_EXEC_GRACE_MS
#define A7R3P_PRELOAD_POST_EXEC_GRACE_MS 1500u
#endif

/* BSS: policy scratch buffers (~3.25 MiB in persist_policy.c) plus this
 * device object (~35 KiB on ARM).  Pages are untouched in non-im.elf
 * processes because the constructor only reads /proc/self/comm there. */
static struct a7r3p_a7r3a_dev a7r3p_g_port_dev;
static struct a7r3p_boot a7r3p_g_boot;
static int a7r3p_g_init_ready; /* set ONLY after the one-shot init succeeded */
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
/* Post-EXEC grace diagnostics (BSS, readable via /proc/PID/mem; also copied
 * into init_diag/smoke_detail after try_init_once returned): configured ms
 * and helper result (0 = full sleep, -1 = nanosleep failed). */
static uint32_t a7r3p_g_post_exec_delay_ms __attribute__((used));
static int32_t a7r3p_g_post_exec_delay_rc __attribute__((used));
/* ARMED single-shot: the EXEC hook only sets a flag, the one worker thread
 * calls a7r3p_device_attempt() once.  Even if it were called again, this
 * atomic exchange makes any later call return immediately: the one-shot init
 * and boot are never re-run and existing STATE/policy state is never reset.
 * (Unarmed builds still return -38 before touching this guard.) */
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
    d.first_init_fail_detail = a7r3p_g_init_diag.first_init_fail_detail;
    d.first_light_mode = a7r3p_g_init_diag.first_light_mode;
    d.light_mode1_rounds = a7r3p_g_init_diag.light_mode1_rounds;
    d.light_mode2_rounds = a7r3p_g_init_diag.light_mode2_rounds;
    d.select_fail_step = a7r3p_g_init_diag.select_fail_step;
    d.acquire_fail_step = a7r3p_g_init_diag.acquire_fail_step;
    d.acquire_get_drv_rc = a7r3p_g_init_diag.acquire_get_drv_rc;
    d.acquire_drv_ptr = a7r3p_g_init_diag.acquire_drv_ptr;
    d.acquire_mutex_id = a7r3p_g_init_diag.acquire_mutex_id;
    d.acquire_fs_type = a7r3p_g_init_diag.acquire_fs_type;
    d.acquire_pf = a7r3p_g_init_diag.acquire_pf;
    d.acquire_name_len = a7r3p_g_init_diag.acquire_name_len;
    d.acquire_state_word = a7r3p_g_init_diag.acquire_state_word;
    d.acquire_ctx_ptr = a7r3p_g_init_diag.acquire_ctx_ptr;
    d.acquire_lock_poisoned = a7r3p_g_init_diag.acquire_lock_poisoned;
    d.post_exec_delay_ms = a7r3p_g_init_diag.post_exec_delay_ms;
    d.post_exec_delay_rc = a7r3p_g_init_diag.post_exec_delay_rc;
    d.acquire_letter = a7r3p_g_init_diag.acquire_letter;
    d.selected_letter = a7r3p_g_init_diag.selected_letter;
    d.selected_pf = a7r3p_g_init_diag.selected_pf;
    d.scan_bit_count = a7r3p_g_init_diag.scan_bit_count;
    d.scan_mask = a7r3p_g_init_diag.scan_mask;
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
     * through to the one-shot init -> ensure_tmp_bt -> boot sequence.  The
     * wait itself reads only /proc/self/maps and /proc/uptime, sleeps, and
     * (on a verified stock vtable) writes two vtable words in RAM; it makes
     * no Fsys/SD/FL4/dlopen call.  Refusal/timeout returns the unique rc 17
     * without touching any of them and without writing a marker. */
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
    /* NO-FSYS GRACE: the EXEC hit has just happened inside a UI callback.
     * Sleep once here (pure nanosleep; zero maps/Fsys/SD/lock calls) so that
     * callback / any lock it held can finish before our single init attempt.
     * Still exactly ONE try_init_once() below and no polling before it.
     * The delay is best-effort: a failed nanosleep is recorded but the one
     * init attempt still runs once. */
    a7r3p_g_post_exec_delay_ms = A7R3P_PRELOAD_POST_EXEC_GRACE_MS;
    a7r3p_g_post_exec_delay_rc = (int32_t)a7r3p_a7r3a_post_exec_delay(
        A7R3P_PRELOAD_POST_EXEC_GRACE_MS);
    if (!a7r3p_g_init_ready) {
        /* MINIMAL ONE-SHOT: exactly one a7r3p_a7r3a_init() attempt here.
         * Failure stops immediately (rc 18, in-RAM diagnostics via finish):
         * no retry, no light mode, no early get_drv, no Fsys_Mount, no
         * ensure_tmp_bt and no policy boot follow.  Success continues with
         * the unchanged ensure_tmp_bt -> make_port -> boot sequence. */
        int init_ok = a7r3p_a7r3a_try_init_once(&a7r3p_g_port_dev,
                                                &a7r3p_g_init_diag);
        /* try_init_once cleared init_diag at entry; record the grace info
         * from before it now (both success and failure paths use finish). */
        a7r3p_g_init_diag.post_exec_delay_ms = a7r3p_g_post_exec_delay_ms;
        a7r3p_g_init_diag.post_exec_delay_rc = a7r3p_g_post_exec_delay_rc;
        if (!init_ok)
            return a7r3p_armed_smoke_finish(A7R3P_RES_ONESHOT_INIT_FAIL);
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
