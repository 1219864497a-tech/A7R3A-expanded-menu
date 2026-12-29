#include "a7r3_rear_lcd60.h"
#include "a7r3_sys.h"

/* Verified A7R3 v3.10 offsets (viewUnified2.so + libObj.so + av-cam.bin) */
#define VU2_BKUP_READ_GOT_OFF (a7r3_rt_got("viewUnified2.so", "_ZN13BackupManager9Bkup_ReadEiPv"))  /* A7R3A RT (got): was 0x008CB9FC */
#define LIBOBJ_BKUP_READ_REAL (a7r3_rt_func("libObj.so", "_ZN13BackupManager9Bkup_ReadEiPv"))  /* A7R3A RT (sym): was 0x004062D1 */
#define VU2_SET_EE_FPS_NOADP  (a7r3_rt_func("viewUnified2.so", "_ZN29CmnViewModelWrpCameraEeStatus43setCameraDispResolutionEEFrameRateNoAdapterEi"))  /* A7R3A RT (sym): was 0x00295CE5 */
#define BK4_REAR_LCD_HIGH_FPS 0x01071489u  /* NoAdapter + DisplayQuality=High + Rear LCD EE FrameRate */

/* Active display device in RTOS RAM (0/1/2 = Rear LCD/standby, 3/4 = OLED EVF) */
#define VPH_DEV_PAGE_PA       0x04399000UL
#define VPH_DEV_OFF           0xA8Cu
#define RLCD_MAP_BYTES        4096u

typedef int (*vu2_bkup_read_fn)(uint32_t id, void *out_buf);
typedef void (*vu2_set_ee_fps_fn)(int dev);

static int g_rlcd_installed;
static int g_rlcd_ready;
static volatile int g_rlcd_enabled;
static volatile unsigned long g_read_hits;
static volatile unsigned long g_override_cnt;
static volatile uint32_t g_last_orig;

static unsigned long g_vu2_base;
static volatile unsigned long *g_got_slot;
static unsigned long g_orig_bkup_read;
static vu2_bkup_read_fn g_real_bkup_read;
static vu2_set_ee_fps_fn g_set_ee_fps;

static int read_active_disp_dev(uint32_t *out_dev)
{
    int fd;
    void *map;

    fd = a7r3_open("/dev/mem", A7R3_O_RDONLY, 0);
    if (fd < 0)
        return -1;
    map = a7r3_mmap2(NULL, RLCD_MAP_BYTES, A7R3_PROT_READ, A7R3_MAP_SHARED, fd,
                     VPH_DEV_PAGE_PA >> 12);
    a7r3_close(fd);
    if ((uintptr_t)map >= (uintptr_t)-4096)
        return -1;

    *out_dev = *(const volatile uint32_t *)((const uint8_t *)map + VPH_DEV_OFF);
    a7r3_munmap(map, RLCD_MAP_BYTES);
    return 0;
}

__attribute__((noinline))
static int rlcd60_bkup_read_hook(uint32_t id, void *out_buf)
{
    int rc = g_real_bkup_read(id, out_buf);
    if (rc == 0 && id == BK4_REAR_LCD_HIGH_FPS && out_buf != NULL) {
        g_read_hits++;
        if (g_rlcd_enabled) {
            volatile uint8_t *dst = (volatile uint8_t *)out_buf;
            g_last_orig = (uint32_t)(*dst);
            *dst = 1u; /* 60fps NTSC / 50fps PAL */
            g_override_cnt++;
        }
    }
    return rc;
}

static void apply_live_if_rear_lcd(void)
{
    uint32_t dev = 0xFFFFFFFFu;
    if (!g_vu2_base)
        return;
    if (read_active_disp_dev(&dev) == 0 && dev <= 2u) {
        if (g_set_ee_fps)
            g_set_ee_fps(1);
    }
    a7r3_log_hex("SDK_RLCD60_SET=",
                 ((unsigned long)(g_rlcd_enabled ? 1u : 0u) << 28) |
                 ((unsigned long)(dev & 0xfu) << 24) |
                 ((unsigned long)(g_last_orig & 0xffu) << 16) |
                 ((unsigned long)(g_override_cnt & 0xffu) << 8) |
                 (unsigned long)(g_read_hits & 0xffu));
}

int a7r3_rear_lcd60_install(void)
{
    unsigned long vu2_base, obj_base;
    unsigned long bkup_read_off, set_ee_fps_off;
    volatile unsigned long *got_slot;

    if (g_rlcd_installed)
        return 0;

    vu2_base = a7r3_mod_base("/viewUnified2.so");
    obj_base = a7r3_mod_base("/libObj.so");
    if (!vu2_base || !obj_base || !VU2_SET_EE_FPS_NOADP) {
        a7r3_log_hex("SDK_RLCD60_READY=", 0UL);
        g_rlcd_ready = 0;
        g_rlcd_installed = 1;
        return 0;
    }

    bkup_read_off = LIBOBJ_BKUP_READ_REAL;
    set_ee_fps_off = VU2_SET_EE_FPS_NOADP;
    if (!bkup_read_off || !set_ee_fps_off) {
        g_rlcd_ready = 0;
        g_rlcd_installed = 1;
        a7r3_log_hex("SDK_RLCD60_RESOLVE_ERR=",
                     (bkup_read_off ? 0UL : 1UL) | (set_ee_fps_off ? 0UL : 2UL));
        return 0;
    }
    got_slot = (volatile unsigned long *)(vu2_base + VU2_BKUP_READ_GOT_OFF);
    if (!a7r3_pm_writable((const void *)got_slot, 4u) ||
        *got_slot != (obj_base + bkup_read_off)) {
        a7r3_log_hex("SDK_RLCD60_GOT_MISMATCH=", (unsigned long)(*got_slot));
        g_rlcd_ready = 0;
        g_rlcd_installed = 1;
        return 0;
    }

    g_vu2_base = vu2_base;
    g_orig_bkup_read = *got_slot;
    g_real_bkup_read = (vu2_bkup_read_fn)(uintptr_t)g_orig_bkup_read;
    g_set_ee_fps = (vu2_set_ee_fps_fn)(uintptr_t)(vu2_base + set_ee_fps_off);
    g_rlcd_enabled = 0;
    g_read_hits = 0UL;
    g_override_cnt = 0UL;
    g_last_orig = 0u;

    a7r3_dsb();
    *got_slot = (unsigned long)(uintptr_t)&rlcd60_bkup_read_hook;
    a7r3_dsb();
    g_got_slot = got_slot;

    g_rlcd_ready = 1;
    g_rlcd_installed = 1;
    a7r3_log_hex("SDK_RLCD60_READY=", 1UL);
    return 0;
}

void a7r3_rear_lcd60_remove(void)
{
    if (!g_rlcd_installed)
        return;

    g_rlcd_enabled = 0;
    if (g_got_slot && g_orig_bkup_read &&
        *g_got_slot == (unsigned long)(uintptr_t)&rlcd60_bkup_read_hook) {
        *g_got_slot = g_orig_bkup_read;
        a7r3_dsb();
    }
    g_got_slot = NULL;

    g_vu2_base = 0UL;
    g_orig_bkup_read = 0UL;
    g_real_bkup_read = NULL;
    g_set_ee_fps = NULL;
    g_rlcd_ready = 0;
    g_rlcd_installed = 0;
    a7r3_log_hex("SDK_RLCD60_RESTORED=", 1UL);
}

int a7r3_rear_lcd60_is_ready(void)
{
    return g_rlcd_installed && g_rlcd_ready;
}

int a7r3_rear_lcd60_get_enabled(void)
{
    return g_rlcd_enabled ? 1 : 0;
}

void a7r3_rear_lcd60_set_enabled(int on, int apply_live)
{
    int want = on ? 1 : 0;
    if (!a7r3_rear_lcd60_is_ready())
        return;
    g_rlcd_enabled = want;
    a7r3_dsb();
    if (apply_live)
        apply_live_if_rear_lcd();
}

void a7r3_rear_lcd60_reset(void)
{
    if (!a7r3_rear_lcd60_is_ready())
        return;
    if (g_rlcd_enabled)
        a7r3_rear_lcd60_set_enabled(0, 1);
}
