#include "a7r3_lcd60_probe.h"
#include "a7r3_sys.h"
#include <stdint.h>

/*
 * A7R3A fw1.00 values (docs/LCD60-ID-FINDINGS.md):
 *   viewUnified2.so: R_ARM_JUMP_SLOT BackupManager::Bkup_Read at 0x008cbb4c
 *   libObj.so:       BackupManager::Bkup_Read export 0x00406350, Thumb 0x406351
 *   Rear-LCD / NoAdapter / DisplayQuality=High EE frame-rate Backup id
 *                    is the same as R3: 0x01071489.
 *
 * Base gate addon_lcd60probe is read-only: it calls the original function and
 * only logs (id, rc, original byte).  An additional explicit gate
 * addon_lcd60force (captured at install) enables only the R3-style out_buf
 * byte override to 1 for rc==0 matching-id reads.  It never calls Backup
 * write APIs, VPH or setCameraDispResolutionEEFrameRateNoAdapter.
 */
#define VU2_BKUP_READ_GOT_OFF  0x008cbb4cUL
#define LIBOBJ_BKUP_READ_REAL  0x00406351UL
#define BK4_REAR_LCD_HIGH_FPS  0x01071489u
#define LCD60_PROBE_LOG_LIMIT  64u

typedef int (*bkup_read_fn)(uint32_t id, void *out_buf);

static int g_installed;
static int g_ready;
static volatile int g_probe_active;
static volatile int g_force_high;
static volatile unsigned long *g_got_slot;
static unsigned long g_orig_bkup_read;
static bkup_read_fn g_real_bkup_read;
static unsigned g_hits;
static unsigned g_logged;

__attribute__((noinline))
static int lcd60_bkup_read_hook(uint32_t id, void *out_buf)
{
    bkup_read_fn real = g_real_bkup_read;
    int rc;

    /* Populated before the GOT is patched and retained by remove() so a
     * thread that was already inside the hook can still forward safely. */
    if (!real)
        return -1;

    rc = real(id, out_buf);

    if (id == BK4_REAR_LCD_HIGH_FPS && g_probe_active) {
        unsigned idx = __sync_fetch_and_add(&g_hits, 1u);
        if (idx < LCD60_PROBE_LOG_LIMIT) {
            __sync_fetch_and_add(&g_logged, 1u);
            a7r3_log_hex("SDK_LCD60P_HIT=", (unsigned long)idx);
            a7r3_log_hex("SDK_LCD60P_ID=", (unsigned long)id);
            a7r3_log_hex("SDK_LCD60P_RC=", (unsigned long)(long)rc);
            if (out_buf)
                a7r3_log_hex("SDK_LCD60P_BYTE=",
                             (unsigned long)*(const volatile uint8_t *)out_buf);
            else
                a7r3_log_str("SDK_LCD60P_PTR_NULL\n");
        }
        if (g_force_high && rc == 0 && out_buf) {
            unsigned long orig = (unsigned long)*(const volatile uint8_t *)out_buf;
            *(volatile uint8_t *)out_buf = 1u;
            a7r3_dsb();
            if (idx < LCD60_PROBE_LOG_LIMIT)
                a7r3_log_hex("SDK_LCD60P_FORCED=", (orig << 8) | 1UL);
        }
    }
    return rc;
}

int a7r3_lcd60_probe_install(void)
{
    unsigned long vu2_base, obj_base, expected, got;
    volatile unsigned long *slot;

    if (g_installed)
        return 0;

    vu2_base = a7r3_mod_base("/viewUnified2.so");
    obj_base = a7r3_mod_base("/libObj.so");
    if (!vu2_base || !obj_base) {
        a7r3_log_hex("SDK_LCD60P_READY=", 0UL);
        return -1;
    }

    slot = (volatile unsigned long *)(uintptr_t)(vu2_base + VU2_BKUP_READ_GOT_OFF);
    expected = obj_base + LIBOBJ_BKUP_READ_REAL;
    if (!a7r3_pm_writable((const void *)slot, 4u)) {
        a7r3_log_str("SDK_LCD60P_GOT_UNWRITABLE\n");
        return -2;
    }
    got = *slot;
    a7r3_log_hex("SDK_LCD60P_GOT=", got);
    if (got != expected) {
        a7r3_log_hex("SDK_LCD60P_GOT_MISMATCH=", got);
        a7r3_log_hex("SDK_LCD60P_GOT_EXPECTED=", expected);
        return -3;
    }

    g_got_slot = slot;
    g_orig_bkup_read = got;
    g_real_bkup_read = (bkup_read_fn)(uintptr_t)got;
    g_hits = 0u;
    g_logged = 0u;
    g_force_high = a7r3_file_exists("/tmp_bt/addon_lcd60force") ? 1 : 0;
    a7r3_log_hex("SDK_LCD60P_FORCE=", (unsigned long)g_force_high);
    g_probe_active = 1;
    a7r3_dsb();

    *slot = (unsigned long)(uintptr_t)&lcd60_bkup_read_hook;
    a7r3_dsb();
    g_installed = 1;
    g_ready = 1;
    a7r3_log_hex("SDK_LCD60P_READY=", 1UL);
    return 0;
}

void a7r3_lcd60_probe_remove(void)
{
    unsigned long hits = g_hits;
    unsigned long logged = g_logged;
    volatile unsigned long *slot = g_got_slot;

    /* Disarm logging first.  A concurrent/straggler hook call still forwards
     * to the real Bkup_Read below. */
    g_probe_active = 0;
    g_force_high = 0;
    a7r3_dsb();

    if (slot) {
        if (!a7r3_pm_writable((const void *)slot, 4u)) {
            a7r3_log_str("SDK_LCD60P_RESTORE_UNWRITABLE\n");
        } else if (*slot == (unsigned long)(uintptr_t)&lcd60_bkup_read_hook) {
            *slot = g_orig_bkup_read;
            a7r3_dsb();
            a7r3_log_hex("SDK_LCD60P_RESTORED=", 1UL);
        } else {
            /* Someone else changed the slot: never clobber a foreign hook. */
            a7r3_log_hex("SDK_LCD60P_RESTORE_SKIP=", (unsigned long)*slot);
        }
        g_got_slot = NULL;
        a7r3_dsb();
    }

    if (g_installed) {
        a7r3_log_hex("SDK_LCD60P_HITS=", hits);
        a7r3_log_hex("SDK_LCD60P_LOGGED=", logged);
        g_installed = 0;
    }
    g_ready = 0;
    a7r3_dsb();

    /*
     * Deliberately do NOT NULL g_real_bkup_read / g_orig_bkup_read here.
     * A native thread may have loaded the GOT entry just before it was
     * restored and enter the hook afterwards (same in-flight concern as the
     * FB ioctl hook).  Keeping the original callee pointer valid lets that
     * straggler forward normally; g_probe_active=0 suppresses its logging.
     * The GOT itself is already restored to the original target.
     */
}

int a7r3_lcd60_probe_is_ready(void)
{
    return g_installed && g_ready;
}
