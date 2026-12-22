/* Host-portable A7R3A persistence state machine (offline prototype).
 *
 * No libc, no malloc and no direct I/O: everything platform specific is in
 * struct a7r3p_port.  Fixed-size scratch buffers below are the only large
 * globals.  See docs/A7R3A-AUTOLOADER-DESIGN.md for the rationale.
 */
#include "persist_policy.h"
#include "sha256.h"

static uint8_t a7r3p_plugin_buf[A7R3P_PLUGIN_MAX];
static uint8_t a7r3p_fl4_buf[A7R3P_FL4_MAX];

static int a7r3p_eqn(const uint8_t *a, const uint8_t *b, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

static void a7r3p_ev(const struct a7r3p_port *port, const char *text)
{
    if (port->event)
        port->event(port->ctx, text);
}

static const char *a7r3p_manifest_event(unsigned slot)
{
    return (slot == A7R3P_SLOT_A) ? "MANIFEST_A_INVALID" : "MANIFEST_B_INVALID";
}

/* Re-check the cheap, user-controlled gate immediately before each risky
 * action (and before writing OK): DISABLE must be absent (existence check,
 * independent of its content length) and the selected slot's manifest must
 * still be byte-identical.  The payload bytes that are loaded are the RAM
 * copy verified from this same manifest; SD edits after this point cannot
 * change those RAM bytes. */
static int a7r3p_gate_clear(const struct a7r3p_port *port, unsigned slot,
                            const struct a7r3p_manifest *m)
{
    uint8_t raw[A7R3P_MANIFEST_SIZE];
    uint32_t n = 0;
    int exists;
    const char *name = a7r3p_manifest_name(slot);

    if (!name)
        return 0;
    if (!port->sd_available(port->ctx))
        return 0;
    exists = port->path_exists(port->ctx, A7R3P_NAME_DISABLE);
    if (exists != 0)                 /* present or unreadable: not clear */
        return 0;
    if (port->read_file(port->ctx, name, raw, (uint32_t)sizeof(raw), &n) !=
        A7R3P_FILE_OK)
        return 0;
    if (n != A7R3P_MANIFEST_SIZE)
        return 0;
    return a7r3p_eqn(raw, m->raw, A7R3P_MANIFEST_SIZE);
}

/* Read both payloads for one slot into the static scratch buffers and check
 * exact length, SHA-256 and ELF type against the already validated manifest.
 * On success the buffers hold exactly the bytes that may be loaded. */
static int a7r3p_verify_payload(const struct a7r3p_port *port,
                                const struct a7r3p_manifest *m)
{
    uint32_t n = 0;
    uint8_t digest[32];
    const char *pname = a7r3p_plugin_name(m->slot_id);
    const char *fname = a7r3p_fl4_name(m->slot_id);

    if (!pname || !fname)
        return 0;

    if (port->read_file(port->ctx, pname, a7r3p_plugin_buf,
                        (uint32_t)sizeof(a7r3p_plugin_buf), &n) != A7R3P_FILE_OK)
        return 0;
    if (n != m->plugin_size)
        return 0;
    a7r3p_sha256(a7r3p_plugin_buf, n, digest);
    if (!a7r3p_eqn(digest, m->plugin_sha256, 32u))
        return 0;
    if (!a7r3p_check_plugin_elf(a7r3p_plugin_buf, n))
        return 0;

    n = 0;
    if (port->read_file(port->ctx, fname, a7r3p_fl4_buf,
                        (uint32_t)sizeof(a7r3p_fl4_buf), &n) != A7R3P_FILE_OK)
        return 0;
    if (n != m->fl4_size)
        return 0;
    a7r3p_sha256(a7r3p_fl4_buf, n, digest);
    if (!a7r3p_eqn(digest, m->fl4_sha256, 32u))
        return 0;
    if (!a7r3p_check_fl4_elf(a7r3p_fl4_buf, n))
        return 0;
    return 1;
}

static int a7r3p_state_readback_ok(const struct a7r3p_port *port,
                                   const uint8_t *want, uint32_t want_len)
{
    uint8_t back[A7R3P_STATE_SIZE];
    uint32_t n = 0;

    if (want_len != A7R3P_STATE_SIZE)
        return 0;
    if (port->read_file(port->ctx, A7R3P_NAME_STATE, back,
                        (uint32_t)sizeof(back), &n) != A7R3P_FILE_OK)
        return 0;
    if (n != want_len)
        return 0;
    return a7r3p_eqn(back, want, want_len);
}

static int a7r3p_write_state(const struct a7r3p_port *port,
                             const uint8_t *state_bytes)
{
    if (port->write_file(port->ctx, A7R3P_NAME_STATE, state_bytes,
                         A7R3P_STATE_SIZE) != 0)
        return 0;
    return a7r3p_state_readback_ok(port, state_bytes, A7R3P_STATE_SIZE);
}

const char *a7r3p_result_name(int result)
{
    switch (result) {
    case A7R3P_RES_OK: return "OK";
    case A7R3P_RES_NOOP_DISABLED: return "NOOP_DISABLED";
    case A7R3P_RES_NOOP_ALREADY_ATTEMPTED: return "NOOP_ALREADY_ATTEMPTED";
    case A7R3P_RES_NOOP_DRIVE_DENIED: return "NOOP_DRIVE_DENIED";
    case A7R3P_RES_NOOP_NO_SD: return "NOOP_NO_SD";
    case A7R3P_RES_NOOP_NO_VALID_SLOT: return "NOOP_NO_VALID_SLOT";
    case A7R3P_RES_REFUSE_STATE_TRYING: return "REFUSE_STATE_TRYING";
    case A7R3P_RES_REFUSE_STATE_INVALID: return "REFUSE_STATE_INVALID";
    case A7R3P_RES_REFUSE_STATE_WRITE: return "REFUSE_STATE_WRITE";
    case A7R3P_RES_REFUSE_GATE_CHANGED: return "REFUSE_GATE_CHANGED";
    case A7R3P_RES_FAIL_FL4: return "FAIL_FL4";
    case A7R3P_RES_FAIL_DLOPEN: return "FAIL_DLOPEN";
    case A7R3P_RES_FAIL_GRACE: return "FAIL_GRACE";
    case A7R3P_RES_FAIL_HEALTH: return "FAIL_HEALTH";
    case A7R3P_RES_FAIL_OK_WRITE: return "FAIL_OK_WRITE";
    case A7R3P_RES_INVALID_PORT: return "INVALID_PORT";
    default: return "UNKNOWN_RESULT";
    }
}

int a7r3p_boot(struct a7r3p_boot *boot, const struct a7r3p_port *port)
{
    uint8_t state_raw[A7R3P_STATE_SIZE];
    uint8_t state_bytes[A7R3P_STATE_SIZE];
    uint8_t mbuf[A7R3P_SLOT_COUNT][A7R3P_MANIFEST_SIZE];
    struct a7r3p_manifest man[A7R3P_SLOT_COUNT];
    struct a7r3p_state st;
    int man_ok[A7R3P_SLOT_COUNT] = { 0, 0 };
    int have_state = 0;
    int order[A7R3P_SLOT_COUNT];
    int order_n = 0;
    int chosen = -1;
    int good = -1;
    uint32_t n = 0;
    int r;
    unsigned s, i;

    if (!boot || !port || !port->drive_is_allowed || !port->sd_available ||
        !port->path_exists || !port->read_file || !port->write_file ||
        !port->load_fl4 || !port->dlopen_plugin || !port->grace_wait ||
        !port->health_check)
        return A7R3P_RES_INVALID_PORT;

    /* Atomic entry claim.  Only one caller (including two concurrent threads
     * sharing this boot object) gets past this point; every later call,
     * including one that would otherwise be a no-op, returns ALREADY.  The
     * claim is never reset.  A new process has a fresh object and must rely
     * on the SD STATE.BIN record plus the single-im.elf/one-worker design. */
    if (__atomic_exchange_n(&boot->attempt_started, 1u, __ATOMIC_ACQ_REL) != 0u) {
        a7r3p_ev(port, "ALREADY_ATTEMPTED");
        return A7R3P_RES_NOOP_ALREADY_ATTEMPTED;
    }

    /* Drive gate BEFORE any file read/write, marker check or state access.
     * The device port implements this with its whitelist (a7r3p_drive_allowed)
     * and must not have touched any flash/other drive to answer it. */
    if (port->drive_is_allowed(port->ctx) != 1) {
        a7r3p_ev(port, "DRIVE_DENIED");
        return A7R3P_RES_NOOP_DRIVE_DENIED;
    }

    if (!port->sd_available(port->ctx)) {
        a7r3p_ev(port, "NO_SD");
        return A7R3P_RES_NOOP_NO_SD;
    }

    /* CHECK_DISABLE comes before STATE is even opened and uses path_exists,
     * not a bounded read: a marker of ANY length disables the loader.  With a
     * marker on the card it must not load and must not write anything. */
    r = port->path_exists(port->ctx, A7R3P_NAME_DISABLE);
    if (r > 0) {
        a7r3p_ev(port, "DISABLED");
        return A7R3P_RES_NOOP_DISABLED;
    }
    if (r < 0) {
        a7r3p_ev(port, "DISABLE_CHECK_ERR");
        return A7R3P_RES_NOOP_NO_SD;
    }

    /* READ_STATE.  Missing == clean install.  Anything present but not a
     * valid 96-byte self-digested record fails closed; TRYING means the
     * previous attempt never reached its grace-period OK write. */
    r = port->read_file(port->ctx, A7R3P_NAME_STATE, state_raw,
                        (uint32_t)sizeof(state_raw), &n);
    if (r == A7R3P_FILE_MISSING) {
        a7r3p_ev(port, "STATE_CLEAN");
    } else if (r != A7R3P_FILE_OK) {
        a7r3p_ev(port, "STATE_IO_ERR");
        return A7R3P_RES_NOOP_NO_SD;
    } else if (n != A7R3P_STATE_SIZE ||
               !a7r3p_state_parse(&st, state_raw, n)) {
        a7r3p_ev(port, "STATE_INVALID");
        return A7R3P_RES_REFUSE_STATE_INVALID;
    } else if (st.state == A7R3P_STATE_TRYING) {
        /* No retry, no fallback and no rewrite of STATE.BIN.  Only the
         * optional volatile event/log sink is told about the refusal. */
        a7r3p_ev(port, "STATE_TRYING_REFUSE");
        return A7R3P_RES_REFUSE_STATE_TRYING;
    } else if (st.state != A7R3P_STATE_OK) {
        a7r3p_ev(port, "STATE_INVALID");
        return A7R3P_RES_REFUSE_STATE_INVALID;
    } else {
        have_state = 1;
        a7r3p_ev(port, "STATE_OK");
    }

    /* VALIDATE both slot manifests.  Only a fixed 160-byte manifest is read
     * here; payloads are read for candidates below. */
    for (s = 0; s < A7R3P_SLOT_COUNT; s++) {
        uint32_t mn = 0;
        const char *mname = a7r3p_manifest_name(s);
        r = port->read_file(port->ctx, mname, mbuf[s],
                            (uint32_t)sizeof(mbuf[s]), &mn);
        if (r == A7R3P_FILE_OK && mn == A7R3P_MANIFEST_SIZE &&
            a7r3p_manifest_parse(&man[s], mbuf[s], mn) &&
            man[s].slot_id == (uint8_t)s) {
            man_ok[s] = 1;
        } else {
            a7r3p_ev(port, a7r3p_manifest_event(s));
        }
    }
    if (!man_ok[0] && !man_ok[1]) {
        a7r3p_ev(port, "NO_VALID_MANIFEST");
        return A7R3P_RES_NOOP_NO_VALID_SLOT;
    }

    /* A "good" slot is the one whose manifest self-digest, slot id and
     * sequence match a preceding state=OK record.  When it still exists:
     *   - a manifest-valid other slot with a HIGHER sequence is tried first;
     *   - otherwise the good slot is tried first and the other slot only if
     *     the good slot's payload no longer verifies.
     * On validation failure the good slot's files/state are left untouched. */
    if (have_state) {
        s = st.slot_id;
        if (s < A7R3P_SLOT_COUNT && man_ok[s] &&
            man[s].slot_seq == st.slot_seq &&
            a7r3p_eqn(man[s].digest, st.manifest_digest, 32u))
            good = (int)s;
    }
    if (good >= 0) {
        int other = 1 - good;
        order[0] = (man_ok[other] &&
                    man[other].slot_seq > man[good].slot_seq) ? other : good;
        order[1] = (order[0] == good) ? other : good;
        order_n = 2;
    } else if (man_ok[0] && man_ok[1]) {
        /* No usable OK record: highest sequence wins, A breaks ties. */
        order[0] = (man[1].slot_seq > man[0].slot_seq) ? 1 : 0;
        order[1] = 1 - order[0];
        order_n = 2;
    } else if (man_ok[0]) {
        order[0] = 0;
        order_n = 1;
    } else {
        order[0] = 1;
        order_n = 1;
    }

    for (i = 0; i < (unsigned)order_n; i++) {
        s = (unsigned)order[i];
        if (!man_ok[s])
            continue;
        if (a7r3p_verify_payload(port, &man[s])) {
            chosen = (int)s;
            break;
        }
        a7r3p_ev(port, "CANDIDATE_BAD_PAYLOAD");
    }
    if (chosen < 0) {
        a7r3p_ev(port, "NO_VALID_SLOT");
        return A7R3P_RES_NOOP_NO_VALID_SLOT;
    }

    /* TRYING must be on SD (written, fsynced by the port and read back as an
     * exact 96-byte match) BEFORE the first risky action. */
    if (!a7r3p_state_encode(A7R3P_STATE_TRYING, (uint8_t)chosen,
                            man[chosen].slot_seq, man[chosen].digest,
                            state_bytes)) {
        a7r3p_ev(port, "TRYING_ENCODE_FAIL");
        return A7R3P_RES_REFUSE_STATE_WRITE;
    }
    if (!a7r3p_write_state(port, state_bytes)) {
        a7r3p_ev(port, "TRYING_WRITE_OR_READBACK_FAIL");
        return A7R3P_RES_REFUSE_STATE_WRITE;
    }
    a7r3p_ev(port, "STATE_TRYING_VERIFIED");

    /* LOAD_FL4: the port gets the verified image; no dlopen yet. */
    if (!a7r3p_gate_clear(port, (unsigned)chosen, &man[chosen])) {
        a7r3p_ev(port, "GATE_CHANGED_BEFORE_FL4");
        return A7R3P_RES_REFUSE_GATE_CHANGED;
    }
    r = port->load_fl4(port->ctx, a7r3p_fl4_buf, man[chosen].fl4_size,
                       man[chosen].fl4_sha256);
    if (r != 0) {
        /* Do not dlopen after a failed FL4.  FL4 is never rmmod'ed here. */
        a7r3p_ev(port, "FL4_FAIL");
        return A7R3P_RES_FAIL_FL4;
    }

    /* DLOPEN: re-check the cheap gate, then load the verified plugin. */
    if (!a7r3p_gate_clear(port, (unsigned)chosen, &man[chosen])) {
        a7r3p_ev(port, "GATE_CHANGED_BEFORE_PLUGIN");
        return A7R3P_RES_REFUSE_GATE_CHANGED;
    }
    r = port->dlopen_plugin(port->ctx, a7r3p_plugin_buf,
                            man[chosen].plugin_size,
                            man[chosen].plugin_sha256);
    if (r != 0) {
        a7r3p_ev(port, "DLOPEN_FAIL");
        return A7R3P_RES_FAIL_DLOPEN;
    }

    /* GRACE: grace_wait returns 0 ONLY after at least the requested time has
     * elapsed (the port loops over EINTR for the remaining time).  Nonzero or
     * a crash leaves TRYING; the next boot refuses. */
    {
        uint32_t grace_ms = (boot->grace_ms != 0u) ? boot->grace_ms : A7R3P_GRACE_MS;

        a7r3p_ev(port, "GRACE_BEGIN");
        r = port->grace_wait(port->ctx, grace_ms);
        if (r != 0) {
            a7r3p_ev(port, "GRACE_FAIL");
            return A7R3P_RES_FAIL_GRACE;
        }
        a7r3p_ev(port, "GRACE_END");
    }

    /* Explicit post-grace health check.  A nonzero result (or a missing
     * callback, rejected as INVALID_PORT above) means no OK is written.  This
     * is only what the port's check implements at this instant; OK must not
     * be read as "fully healthy" or "will not fail asynchronously later". */
    a7r3p_ev(port, "HEALTH_CHECK");
    r = port->health_check(port->ctx);
    if (r != 0) {
        a7r3p_ev(port, "HEALTH_FAIL");
        return A7R3P_RES_FAIL_HEALTH;
    }
    a7r3p_ev(port, "HEALTH_OK");

    if (!a7r3p_gate_clear(port, (unsigned)chosen, &man[chosen])) {
        /* User inserted DISABLE or changed the manifest during grace: do
         * not mark this version good.  TRYING remains on SD. */
        a7r3p_ev(port, "GATE_CHANGED_BEFORE_OK");
        return A7R3P_RES_REFUSE_GATE_CHANGED;
    }

    if (!a7r3p_state_encode(A7R3P_STATE_OK, (uint8_t)chosen,
                            man[chosen].slot_seq, man[chosen].digest,
                            state_bytes)) {
        a7r3p_ev(port, "OK_ENCODE_FAIL");
        return A7R3P_RES_FAIL_OK_WRITE;
    }
    if (!a7r3p_write_state(port, state_bytes)) {
        a7r3p_ev(port, "OK_WRITE_OR_READBACK_FAIL");
        return A7R3P_RES_FAIL_OK_WRITE;
    }
    a7r3p_ev(port, "STATE_OK_VERIFIED");
    return A7R3P_RES_OK;
}
