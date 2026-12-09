/* 14-bit BULB RAW (pure RAM, fail-closed).
 *
 * The heavy lifting lives in the FL4 kernel module: it owns the 96-byte av-cam
 * block and refuses to touch it unless the running image is byte-identical to
 * one of the two known states (stock / patched).  This file is only the
 * user-space state cache + the write() ABI calls.
 */
#include "a7r3_bulb14.h"
#include "a7r3_sys.h"
#include "../kmod/a7r3_fl4_abi.h"

static int g_bulb14_installed;
static int g_bulb14_ready;
static int g_bulb14_enabled;
static int g_bulb14_boot_state;

static long bulb14_cmd(unsigned cmd)
{
    return a7r3_sys3(A7R3_SYS_WRITE, (long)A7R3_LUT_FD_BULB14, 0L, (long)cmd);
}

int a7r3_bulb14_install(void)
{
    long rc;

    if (g_bulb14_installed)
        return 0;

    rc = bulb14_cmd(A7R3_BULB14_CMD_QUERY);
    if (rc >= 0L) {
        g_bulb14_ready = 1;
        g_bulb14_enabled = rc ? 1 : 0;
        g_bulb14_boot_state = g_bulb14_enabled;
        a7r3_log_hex("SDK_BULB14_READY=", 0x10000UL | (unsigned long)g_bulb14_enabled);
    } else {
        g_bulb14_ready = 0;
        g_bulb14_enabled = 0;
        g_bulb14_boot_state = 0;
        a7r3_log_hex("SDK_BULB14_READY=", 0UL);
    }
    g_bulb14_installed = 1;
    return 0;
}

void a7r3_bulb14_remove(void)
{
    if (!g_bulb14_installed)
        return;
    if (g_bulb14_ready && g_bulb14_enabled != g_bulb14_boot_state)
        bulb14_cmd(g_bulb14_boot_state ? A7R3_BULB14_CMD_ON : A7R3_BULB14_CMD_OFF);
    g_bulb14_installed = 0;
    a7r3_log_hex("SDK_BULB14_RESTORED=", 1UL);
}

int a7r3_bulb14_is_ready(void)
{
    if (!g_bulb14_installed)
        return 0;
    if (!g_bulb14_ready) {
        long rc = bulb14_cmd(A7R3_BULB14_CMD_QUERY);
        if (rc >= 0L) {
            g_bulb14_ready = 1;
            g_bulb14_enabled = rc ? 1 : 0;
            g_bulb14_boot_state = g_bulb14_enabled;
        }
    }
    return g_bulb14_ready;
}

int a7r3_bulb14_get_enabled(void)
{
    return g_bulb14_enabled;
}

void a7r3_bulb14_set_enabled(int on)
{
    int want = on ? 1 : 0;
    long rc;

    if (!a7r3_bulb14_is_ready())
        return;
    rc = bulb14_cmd(want ? A7R3_BULB14_CMD_ON : A7R3_BULB14_CMD_OFF);
    if (rc >= 0L) {
        g_bulb14_enabled = want;
        a7r3_log_hex("SDK_BULB14_SET=", (unsigned long)want);
    } else {
        a7r3_log_hex("SDK_BULB14_ERR=", (unsigned long)(-rc));
    }
}

void a7r3_bulb14_reset(void)
{
    if (a7r3_bulb14_is_ready())
        a7r3_bulb14_set_enabled(0);
}
