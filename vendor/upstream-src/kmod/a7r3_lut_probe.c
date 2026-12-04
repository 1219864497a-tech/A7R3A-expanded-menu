/* Stage 1: Read-only kernel & av-cam.bin verification probe for A7R3 v3.10. */
#include <stdint.h>

extern unsigned long kallsyms_lookup_name(const char *name);
extern int printk(const char *fmt, ...);

static int probe_read_bytes(long (*pkr)(void *, const void *, unsigned long),
                            uint32_t addr, uint8_t *out, unsigned long len)
{
    if (pkr)
        return (int)pkr(out, (const void *)(uintptr_t)addr, len);
    return -1;
}

static int check_site(long (*pkr)(void *, const void *, unsigned long),
                      const char *name, uint32_t addr,
                      const uint8_t *expect, unsigned long len)
{
    uint8_t buf[16];
    int rc;
    unsigned long i;

    if (len > sizeof(buf))
        return -1;
    rc = probe_read_bytes(pkr, addr, buf, len);
    if (rc != 0) {
        printk("a7r3_lut_probe: %s @%08x unreadable rc=%d\n", name, addr, rc);
        return 0;
    }
    for (i = 0; i < len; i++) {
        if (buf[i] != expect[i]) {
            printk("a7r3_lut_probe: %s @%08x MISMATCH byte[%lu]=%02x expect=%02x\n",
                   name, addr, i, buf[i], expect[i]);
            return 0;
        }
    }
    printk("a7r3_lut_probe: %s @%08x MATCH (%luB)\n", name, addr, len);
    return 1;
}

int init_module(void)
{
    long (*pkr)(void *, const void *, unsigned long);
    unsigned long k_sct, k_vm, k_vf, k_cap, k_cfu, k_sm, k_cpu;
    uint8_t oril[8];
    int matches = 0;

    static const uint8_t oril_expect[4]  = { 'O', 'R', 'I', 'L' };
    static const uint8_t coord_orig[12]  = {
        0x4a, 0xf5, 0x51, 0xfd, 0x28, 0x46, 0x21, 0x46, 0xbd, 0xe8, 0x70, 0x40
    };
    static const uint8_t grid_orig[12]   = {
        0x38, 0xb5, 0x0c, 0x46, 0x05, 0x46, 0x50, 0xb1, 0x01, 0xf1, 0x99, 0x01
    };
    static const uint8_t pgamma_orig[14] = {
        0x21, 0x46, 0x4f, 0xf4, 0xc0, 0x72, 0xc7, 0xf8, 0x20, 0x04, 0x07, 0xf5, 0x1e, 0x70
    };
    static const uint8_t gsite_orig[4]   = { 0x1d, 0xf6, 0xf8, 0xb9 };
    static const uint8_t gcave_orig[12]  = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

    k_sct = kallsyms_lookup_name("sys_call_table");
    k_vm  = kallsyms_lookup_name("vmalloc");
    k_vf  = kallsyms_lookup_name("vfree");
    k_cap = kallsyms_lookup_name("capable");
    k_cfu = kallsyms_lookup_name("__copy_from_user");
    k_sm  = kallsyms_lookup_name("stop_machine");
    k_cpu = kallsyms_lookup_name("on_each_cpu");
    pkr   = (long (*)(void *, const void *, unsigned long))kallsyms_lookup_name("probe_kernel_read");

    printk("a7r3_lut_probe: syms sct=%08lx vm=%08lx vf=%08lx cap=%08lx cfu=%08lx sm=%08lx cpu=%08lx pkr=%08lx\n",
           k_sct, k_vm, k_vf, k_cap, k_cfu, k_sm, k_cpu, (unsigned long)(uintptr_t)pkr);

    if (pkr && pkr(oril, (const void *)(uintptr_t)0x635c6000u, 8u) == 0) {
        printk("a7r3_lut_probe: av-cam @635c6000 head=%02x%02x%02x%02x %02x%02x%02x%02x\n",
               oril[0], oril[1], oril[2], oril[3], oril[4], oril[5], oril[6], oril[7]);
        (void)oril_expect;
    } else {
        printk("a7r3_lut_probe: av-cam @635c6000 unreadable via probe_kernel_read\n");
    }

    matches += check_site(pkr, "ORIL",       0x635c6004u, oril_expect, sizeof(oril_expect));
    matches += check_site(pkr, "COORD_VA",   0x63d7dd12u, coord_orig,  sizeof(coord_orig));
    matches += check_site(pkr, "GRID_VA",    0x63d80826u, grid_orig,   sizeof(grid_orig));
    matches += check_site(pkr, "PGAMMA_VA",  0x63da8dccu, pgamma_orig, sizeof(pgamma_orig));
    matches += check_site(pkr, "GAMMA_SITE", 0x63db22d8u, gsite_orig,  sizeof(gsite_orig));
    matches += check_site(pkr, "GAMMA_CAVE", 0x63db7984u, gcave_orig,  sizeof(gcave_orig));
    printk("a7r3_lut_probe: verified %d/6 sites\n", matches);
    return 0;
}

void cleanup_module(void)
{
    printk("a7r3_lut_probe: unloaded\n");
}
