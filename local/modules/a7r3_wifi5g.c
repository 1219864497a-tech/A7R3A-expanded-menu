#include "a7r3_wifi5g.h"
#include "a7r3_sys.h"

/* A7R3A (V1.77): every address below comes from the generated rebase table
 * (tools/resolve_table.py -> include/a7r3a_offsets.h) and was resolved/asserted
 * against this body's own ELF files:
 *   - libbackup.so is byte-identical to A7R3, so its four exports keep the
 *     upstream offsets;
 *   - libWlanResource / libInfraNfc GOT slots are the same as A7R3 as well;
 *   - libNetService's two Backup_* GOT slots MOVED (~+0x60) - resolving them by
 *     symbol is the whole reason this file must not carry R3 numbers;
 *   - the four NsP2PStartGroupOwner band sites are byte-asserted (BYTES_OK),
 *     and a7r3_wifi5g re-checks them at install time before patching anything.
 */
#include "a7r3a_offsets.h"

/* Backup IDs virtualized in Pure RAM (zero Flash writes) */
#define BKP_ID_NVRAM_PWR_DIR  0x01071563u /* 00=low, 01=high */
#define BKP_ID_NVRAM_TBL_IDX  0x00a50006u /* 02 -> bcm4339_H_02.txt (XR/76, 5GHz ch 36-64/149-165) */
#define BKP_ID_GO_BAND_CH     0x013e0022u /* { 0x02 (5GHz), 0x95 (ch149 = 5745MHz) } */

#define A7R3_SYS_MPROTECT     125L
#define A7R3_SYS_CACHEFLUSH   0xF0002L

#define WIFI5G_GOT_MAX        5u

typedef int (*w5g_backup_read_fn)(uint32_t id, void *out_buf);
typedef uint32_t (*w5g_backup_read_4b_fn)(uint32_t id);
typedef int (*w5g_backup_write_fn)(uint32_t subsys, uint32_t id, const void *buf);
typedef int (*w5g_backup_nread_fn)(uint32_t id, void *out_buf, unsigned int max_len);

static int g_wifi5g_installed;
static int g_wifi5g_ready;
static volatile int g_wifi5g_enabled;
static volatile int g_wifi5g_mode;
static volatile unsigned char g_active_ch = 149u;
static volatile unsigned g_auto_seq;
static volatile unsigned long g_bk_hits;
static volatile unsigned long g_wr_absorbed;
static unsigned long g_ns_base;

static w5g_backup_read_fn g_real_backup_read;
static w5g_backup_read_4b_fn g_real_backup_read_4b;
static w5g_backup_write_fn g_real_backup_write;
static w5g_backup_nread_fn g_real_backup_nread;

static volatile unsigned long *g_got_slots[WIFI5G_GOT_MAX];
static unsigned long g_got_orig[WIFI5G_GOT_MAX];

static int verify_ns_band_sites(unsigned long ns_base)
{
    static const struct {
        unsigned long off;
        unsigned char op;
    } sites[3] = {
        { NS_GO_SITE_SETBAND, 0x20u },
        { NS_GO_SITE_SUPPCH,  0x20u },
        { NS_GO_SITE_RANDSEL, 0x21u },
    };
    const volatile unsigned char *anchor =
        (const volatile unsigned char *)(ns_base + NS_GO_FN_OFF);
    int i;

    if (!a7r3_pm_readable((const void *)anchor, 4u))
        return 0;
    if (anchor[0] != 0xd3u || anchor[1] != 0x4au ||
        anchor[2] != 0x00u || anchor[3] != 0x23u)
        return 0;

    for (i = 0; i < 3; i++) {
        const volatile unsigned char *p =
            (const volatile unsigned char *)(ns_base + sites[i].off);
        if (!a7r3_pm_readable((const void *)p, 2u))
            return 0;
        if (p[1] != sites[i].op || (p[0] != 0x01u && p[0] != 0x02u))
            return 0;
    }
    return 1;
}

static int patch_ns_band(unsigned char val)
{
    static const unsigned long sites[3] = {
        NS_GO_SITE_SETBAND,
        NS_GO_SITE_SUPPCH,
        NS_GO_SITE_RANDSEL,
    };
    unsigned long page;
    int i;

    if (!g_ns_base)
        return -1;

    page = (g_ns_base + NS_GO_SITE_SETBAND) & ~0xFFFUL;
    if (a7r3_sys3(A7R3_SYS_MPROTECT, (long)page, 0x2000L, 7L) != 0L) {
        a7r3_log_str("SDK_WIFI5G_MPROT=FAIL\n");
        return -1;
    }

    for (i = 0; i < 3; i++) {
        volatile unsigned char *p = (volatile unsigned char *)(g_ns_base + sites[i]);
        p[0] = val;
    }

    a7r3_dsb();
    (void)a7r3_sys3(A7R3_SYS_CACHEFLUSH, (long)page, (long)(page + 0x2000UL), 0L);
    (void)a7r3_sys3(A7R3_SYS_MPROTECT, (long)page, 0x2000L, 5L);
    return 0;
}

static unsigned char pick_auto_channel(void)
{
    static const unsigned char non_dfs_chs[8] = {
        36u, 40u, 44u, 48u, 149u, 153u, 157u, 161u
    };
    unsigned idx = (a7r3_now_ms() ^ g_auto_seq++) & 7u;
    return non_dfs_chs[idx];
}

static unsigned char mode_to_channel(int mode)
{
    switch (mode) {
    case A7R3_WIFI5G_MODE_CH36:  return 36u;
    case A7R3_WIFI5G_MODE_CH44:  return 44u;
    case A7R3_WIFI5G_MODE_CH149: return 149u;
    case A7R3_WIFI5G_MODE_CH161: return 161u;
    case A7R3_WIFI5G_MODE_AUTO:  return pick_auto_channel();
    default:                     return 149u;
    }
}

__attribute__((noinline))
static int wifi5g_backup_read_hook(uint32_t id, void *out_buf)
{
    if (g_wifi5g_enabled && out_buf) {
        unsigned char *dst = (unsigned char *)out_buf;
        if (id == BKP_ID_NVRAM_PWR_DIR) {
            if (g_wifi5g_mode == A7R3_WIFI5G_MODE_AUTO)
                g_active_ch = pick_auto_channel();
            dst[0] = 0x01u;
            g_bk_hits++;
            return 1;
        }
        if (id == BKP_ID_NVRAM_TBL_IDX) {
            dst[0] = 0x02u;
            g_bk_hits++;
            return 1;
        }
        if (id == BKP_ID_GO_BAND_CH) {
            unsigned char ch = g_active_ch ? g_active_ch : 149u;
            dst[0] = 0x02u;
            dst[1] = ch;
            g_bk_hits++;
            return 2;
        }
    }
    return g_real_backup_read ? g_real_backup_read(id, out_buf) : -1;
}

__attribute__((noinline))
static uint32_t wifi5g_backup_read_4b_hook(uint32_t id)
{
    if (g_wifi5g_enabled) {
        if (id == BKP_ID_NVRAM_PWR_DIR) {
            if (g_wifi5g_mode == A7R3_WIFI5G_MODE_AUTO)
                g_active_ch = pick_auto_channel();
            g_bk_hits++;
            return 1u;
        }
        if (id == BKP_ID_NVRAM_TBL_IDX) {
            g_bk_hits++;
            return 2u;
        }
        if (id == BKP_ID_GO_BAND_CH) {
            unsigned char ch = g_active_ch ? g_active_ch : 149u;
            g_bk_hits++;
            return 0x00000002u | ((uint32_t)ch << 8);
        }
    }
    return g_real_backup_read_4b ? g_real_backup_read_4b(id) : 0u;
}

__attribute__((noinline))
static int wifi5g_backup_nread_hook(uint32_t id, void *out_buf, unsigned int max_len)
{
    if (g_wifi5g_enabled && out_buf && id == BKP_ID_GO_BAND_CH && max_len >= 2u) {
        unsigned char *dst = (unsigned char *)out_buf;
        unsigned char ch = g_active_ch ? g_active_ch : 149u;
        dst[0] = 0x02u;
        dst[1] = ch;
        g_bk_hits++;
        return 2;
    }
    return g_real_backup_nread ? g_real_backup_nread(id, out_buf, max_len) : -1;
}

__attribute__((noinline))
static int wifi5g_backup_write_hook(uint32_t subsys, uint32_t id, const void *buf)
{
    if (g_wifi5g_enabled && id == BKP_ID_GO_BAND_CH) {
        g_wr_absorbed++;
        return 2;
    }
    return g_real_backup_write ? g_real_backup_write(subsys, id, buf) : -1;
}

static int install_got_slot(unsigned idx, unsigned long addr, unsigned long hook_fn)
{
    volatile unsigned long *slot = (volatile unsigned long *)addr;
    if (!a7r3_pm_writable((const void *)slot, 4u))
        return -1;
    g_got_orig[idx] = *slot;
    g_got_slots[idx] = slot;
    a7r3_dsb();
    *slot = hook_fn;
    a7r3_dsb();
    return 0;
}

static void restore_got_slots(void)
{
    unsigned i;
    for (i = 0u; i < WIFI5G_GOT_MAX; i++) {
        if (g_got_slots[i]) {
            *g_got_slots[i] = g_got_orig[i];
            g_got_slots[i] = NULL;
        }
    }
    a7r3_dsb();
}

int a7r3_wifi5g_install(void)
{
    unsigned long bkp_base, wlr_base, ns_base, nfc_base;

    if (g_wifi5g_installed)
        return 0;

    bkp_base = a7r3_mod_base("/libbackup.so");
    wlr_base = a7r3_mod_base("/libWlanResource.so");
    ns_base  = a7r3_mod_base("/libNetService.so");
    nfc_base = a7r3_mod_base("/libInfraNfc.so");

    if (!bkp_base || !wlr_base || !ns_base || !verify_ns_band_sites(ns_base)) {
        a7r3_log_hex("SDK_WIFI5G_READY=", 0UL);
        g_wifi5g_ready = 0;
        g_wifi5g_installed = 1;
        return 0;
    }

    g_ns_base = ns_base;
    g_real_backup_read    = (w5g_backup_read_fn)(uintptr_t)(bkp_base + LIBBKP_READ_REAL);
    g_real_backup_read_4b = (w5g_backup_read_4b_fn)(uintptr_t)(bkp_base + LIBBKP_READ_4B_REAL);
    g_real_backup_write   = (w5g_backup_write_fn)(uintptr_t)(bkp_base + LIBBKP_WRITE_REAL);
    g_real_backup_nread   = (w5g_backup_nread_fn)(uintptr_t)(bkp_base + LIBBKP_NREAD_REAL);

    if (install_got_slot(0u, wlr_base + WLR_BACKUP_READ_GOT,
                         (unsigned long)(uintptr_t)&wifi5g_backup_read_hook) != 0 ||
        install_got_slot(1u, wlr_base + WLR_BACKUP_READ4B_GOT,
                         (unsigned long)(uintptr_t)&wifi5g_backup_read_4b_hook) != 0 ||
        install_got_slot(2u, ns_base + NS_BACKUP_READ_GOT,
                         (unsigned long)(uintptr_t)&wifi5g_backup_read_hook) != 0 ||
        install_got_slot(3u, ns_base + NS_BACKUP_WRITE_GOT,
                         (unsigned long)(uintptr_t)&wifi5g_backup_write_hook) != 0) {
        restore_got_slots();
        g_ns_base = 0UL;
        a7r3_log_hex("SDK_WIFI5G_READY=", 0UL);
        g_wifi5g_ready = 0;
        g_wifi5g_installed = 1;
        return 0;
    }

    if (nfc_base) {
        (void)install_got_slot(4u, nfc_base + NFC_BACKUP_NREAD_GOT,
                               (unsigned long)(uintptr_t)&wifi5g_backup_nread_hook);
    }

    g_wifi5g_enabled = 0;
    g_wifi5g_mode = A7R3_WIFI5G_MODE_OFF;
    g_active_ch = 149u;
    g_wifi5g_ready = 1;
    g_wifi5g_installed = 1;
    a7r3_log_hex("SDK_WIFI5G_READY=", 0x10000UL);
    return 0;
}

void a7r3_wifi5g_remove(void)
{
    if (!g_wifi5g_installed)
        return;

    if (g_wifi5g_ready && g_wifi5g_enabled)
        a7r3_wifi5g_set_mode(A7R3_WIFI5G_MODE_OFF);

    restore_got_slots();
    a7r3_nanosleep_ms(15u);

    g_ns_base = 0UL;
    g_wifi5g_enabled = 0;
    g_wifi5g_mode = A7R3_WIFI5G_MODE_OFF;
    g_active_ch = 149u;
    g_wifi5g_ready = 0;
    g_wifi5g_installed = 0;
    a7r3_log_hex("SDK_WIFI5G_RESTORED=", 1UL);
}

int a7r3_wifi5g_is_ready(void)
{
    return g_wifi5g_installed ? g_wifi5g_ready : 0;
}

int a7r3_wifi5g_get_mode(void)
{
    return g_wifi5g_mode;
}

unsigned a7r3_wifi5g_get_channel(void)
{
    return g_wifi5g_enabled ? (unsigned)g_active_ch : 0u;
}

void a7r3_wifi5g_set_mode(int mode)
{
    if (!a7r3_wifi5g_is_ready())
        return;

    if (mode < 0 || mode >= A7R3_WIFI5G_MODE_COUNT)
        mode = A7R3_WIFI5G_MODE_OFF;

    if (mode == A7R3_WIFI5G_MODE_OFF) {
        g_wifi5g_enabled = 0;
        g_wifi5g_mode = A7R3_WIFI5G_MODE_OFF;
        a7r3_dsb();
        (void)patch_ns_band(0x01u);
        a7r3_log_hex("SDK_WIFI5G_MODE=", 0UL);
        a7r3_log_hex("SDK_WIFI5G_HITS=", g_bk_hits);
        if (g_wr_absorbed)
            a7r3_log_hex("SDK_WIFI5G_WR_ABS=", g_wr_absorbed);
    } else {
        if (!g_wifi5g_enabled && patch_ns_band(0x02u) != 0)
            return;
        g_active_ch = mode_to_channel(mode);
        g_wifi5g_mode = mode;
        g_wifi5g_enabled = 1;
        a7r3_dsb();
        a7r3_log_hex("SDK_WIFI5G_MODE=",
                     ((unsigned long)(unsigned)mode << 8) | (unsigned long)g_active_ch);
    }
}

int a7r3_wifi5g_get_enabled(void)
{
    return g_wifi5g_enabled ? 1 : 0;
}

void a7r3_wifi5g_set_enabled(int on)
{
    a7r3_wifi5g_set_mode(on ? A7R3_WIFI5G_MODE_CH149 : A7R3_WIFI5G_MODE_OFF);
}

void a7r3_wifi5g_reset(void)
{
    if (a7r3_wifi5g_is_ready())
        a7r3_wifi5g_set_mode(A7R3_WIFI5G_MODE_OFF);
}
