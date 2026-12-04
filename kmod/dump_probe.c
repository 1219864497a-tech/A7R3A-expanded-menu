/* Read-only dumper: verify the two found sites and look at the neighbourhood of
 * the remaining A7R3 addresses (shifted by the measured delta). */

typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned long ulong;

extern ulong kallsyms_lookup_name(const char *name);
extern int printk(const char *fmt, ...);

static void dump(long (*pkr)(void *, const void *, ulong), u32 addr, const char *tag)
{
    u32 w[8];
    int i, rc;

    rc = (int)(*pkr)(w, (const void *)(ulong)addr, 32);
    if (rc != 0) {
        printk("lut_dump: %s @%08x unreadable rc=%d\n", tag, addr, rc);
        return;
    }
    printk("lut_dump: %s @%08x\n", tag, addr);
    for (i = 0; i < 8; i += 4) {
        printk("lut_dump:   %08x %08x %08x %08x\n", w[i], w[i + 1], w[i + 2], w[i + 3]);
    }
}

int init_module(void)
{
    long (*pkr)(void *, const void *, ulong);

    pkr = (long (*)(void *, const void *, ulong))(ulong)kallsyms_lookup_name("probe_kernel_read");
    printk("lut_dump: pkr=%08x\n", (u32)(ulong)pkr);
    if (!pkr)
        return 0;

    dump(pkr, 0x63d926f2u, "grid(found)");
    dump(pkr, 0x63dbacd2u, "pgamma(found)");
    dump(pkr, 0x63d8fbdeu, "coord(est)");
    dump(pkr, 0x63dc41a4u, "gamma_site(est)");
    dump(pkr, 0x63dc988au, "gamma_cave(est)");
    return 0;
}

void cleanup_module(void)
{
}

__asm__(
    ".section .modinfo,\"a\",%progbits\n"
    ".asciz \"license=GPL\"\n"
    ".asciz \"depends=\"\n"
    ".asciz \"vermagic=3.0.27_nl-rt106+ SMP preempt mod_unload ARMv7 \"\n"
    ".section .gnu.linkonce.this_module,\"aw\",%progbits\n"
    ".balign 16\n"
    ".global __this_module\n"
    ".type __this_module, %object\n"
    "__this_module:\n"
    ".space 0x0c\n"
    ".asciz \"lut_dump\"\n"
    ".org 0xbc\n"
    ".word init_module\n"
    ".org 0x134\n"
    ".word cleanup_module\n"
    ".org 0x13c\n"
    ".size __this_module, 0x13c\n"
    ".section .note.GNU-stack,\"\",%progbits\n"
);
