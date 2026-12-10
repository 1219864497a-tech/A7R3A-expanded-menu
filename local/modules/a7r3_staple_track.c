/* BT -> STAPLE 追踪 AF（纯 RAM）。
 *
 * 补丁本体在 FL4 内核模块：它持有 9 个代码站点 + API 表项 + 16 字节功能钩子，
 * 逐站点校验运行镜像、stop_machine 内原子切换、写后回读、失败回滚。
 * 本文件只是用户态状态 + write() ABI 调用，和 a7r3_bulb14.c 同构。
 *
 * 状态策略：每次查询都以内核返回为准。查询失败（站点混合/镜像不符）时
 * 把 ready 置 0 让菜单项变灰，而不是继续显示上一次的值 —— 否则会出现
 * "开关卡在开位、怎么点都没反应"（V1.71 实机踩过）。
 */
#include "a7r3_staple_track.h"
#include "a7r3_sys.h"
#include "../kmod/a7r3_fl4_abi.h"

static int g_staple_installed;
static int g_staple_ready;
static int g_staple_enabled;
static int g_staple_boot_state;

static long staple_cmd(unsigned cmd)
{
    return a7r3_sys3(A7R3_SYS_WRITE, (long)A7R3_LUT_FD_STAPLE, 0L, (long)cmd);
}

/* 向内核要一次真实状态；返回 1 表示可用。 */
static int staple_refresh(void)
{
    long rc = staple_cmd(A7R3_STAPLE_CMD_QUERY);

    if (rc >= 0L) {
        g_staple_ready = 1;
        g_staple_enabled = rc ? 1 : 0;
    } else {
        g_staple_ready = 0;
    }
    return g_staple_ready;
}

int a7r3_staple_track_install(void)
{
    if (g_staple_installed)
        return 0;

    if (staple_refresh()) {
        g_staple_boot_state = g_staple_enabled;
        a7r3_log_hex("SDK_STAPLE_READY=", 0x10000UL | (unsigned long)g_staple_enabled);
    } else {
        g_staple_enabled = 0;
        g_staple_boot_state = 0;
        a7r3_log_hex("SDK_STAPLE_READY=", 0UL);
    }
    g_staple_installed = 1;
    return 0;
}

void a7r3_staple_track_remove(void)
{
    if (!g_staple_installed)
        return;
    if (g_staple_ready && g_staple_enabled != g_staple_boot_state)
        staple_cmd(g_staple_boot_state ? A7R3_STAPLE_CMD_ON : A7R3_STAPLE_CMD_OFF);
    g_staple_installed = 0;
    a7r3_log_hex("SDK_STAPLE_RESTORED=", 1UL);
}

int a7r3_staple_track_is_ready(void)
{
    if (!g_staple_installed)
        return 0;
    return staple_refresh();
}

int a7r3_staple_track_get_enabled(void)
{
    if (!g_staple_installed)
        return 0;
    staple_refresh();
    return g_staple_enabled;
}

void a7r3_staple_track_set_enabled(int on)
{
    int want = on ? 1 : 0;
    long rc;

    if (!g_staple_installed)
        return;
    if (!staple_refresh())
        return;
    rc = staple_cmd(want ? A7R3_STAPLE_CMD_ON : A7R3_STAPLE_CMD_OFF);
    if (rc >= 0L) {
        g_staple_enabled = want;
        a7r3_log_hex("SDK_STAPLE_SET=", (unsigned long)want);
        if (!want)
            a7r3_log_hex("SDK_STAPLE_HITS=", a7r3_staple_track_get_hits());
    } else {
        a7r3_log_hex("SDK_STAPLE_ERR=", (unsigned long)(-rc));
        staple_refresh();       /* 以内核真实状态覆盖本地缓存 */
    }
}

unsigned long a7r3_staple_track_get_hits(void)
{
    long rc;

    if (!g_staple_installed)
        return 0UL;
    rc = staple_cmd(A7R3_STAPLE_CMD_HITS);
    return (rc >= 0L) ? (unsigned long)rc : 0UL;
}

void a7r3_staple_track_reset(void)
{
    if (g_staple_installed)
        a7r3_staple_track_set_enabled(0);
}
