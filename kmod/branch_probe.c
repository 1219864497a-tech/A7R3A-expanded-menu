/* Read-only search for the gamma patch site.
 *
 * Upstream's site is a `b.w` whose target is back inside kernel text
 * ("1d f6 f8 b9 = b.w 0x6096cc"). So instead of matching bytes (they move when
 * code is relocated) this looks for Thumb-2 wide branches anywhere in the
 * avcam window whose decoded target lies inside [_stext,_etext), and reports
 * the ones closest to the pgamma site we already located.
 */

typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned long ulong;

extern ulong kallsyms_lookup_name(const char *name);
extern int printk(const char *fmt, ...);

#define CHUNK 4096u
static u8 buf[CHUNK + 32];

static u32 pg = 0x63dbacd2u;   /* pgamma site found by the previous run */

static int branch_target(u32 pc, u32 hw1, u32 hw2, u32 *out)
{
    u32 s, j1, j2, i1, i2, imm;
    u32 imm10, imm11;

    /* b.w / bl: 11110 S imm10  10|11 J1 1 J2 imm11 */
    if ((hw1 & 0xF800u) != 0xF000u)
        return 0;
    if ((hw2 & 0x8000u) == 0u)
        return 0;

    s = (hw1 >> 10) & 1u;
    imm10 = hw1 & 0x3FFu;
    j1 = (hw2 >> 13) & 1u;
    j2 = (hw2 >> 11) & 1u;
    imm11 = hw2 & 0x7FFu;

    i1 = (j1 ^ 1u) ^ s ? 0u : 1u;
    i2 = (j2 ^ 1u) ^ s ? 0u : 1u;
    /* I1 = NOT(J1 EOR S), I2 = NOT(J2 EOR S) */
    i1 = ((j1 ^ s) ^ 1u) & 1u;
    i2 = ((j2 ^ s) ^ 1u) & 1u;

    imm = (s << 24) | (i1 << 23) | (i2 << 22) | (imm10 << 12) | (imm11 << 1);
    if (s)
        imm |= 0xFF000000u;
    *out = pc + 4u + imm;
    return 1;
}

int init_module(void)
{
    long (*pkr)(void *, const void *, ulong);
    ulong st, et;
    u32 addr, i, tgt;
    u32 shown = 0;

    pkr = (long (*)(void *, const void *, ulong))(ulong)kallsyms_lookup_name("probe_kernel_read");
    st = kallsyms_lookup_name("_stext");
    et = kallsyms_lookup_name("_etext");
    printk("lut_br: pkr=%08x text=%08x-%08x pg=%08x\n",
           (u32)(ulong)pkr, (u32)st, (u32)et, pg);
    if (!pkr || !st || !et)
        return 0;

    for (addr = 0x63000000u; addr < 0x64000000u; addr += CHUNK) {
        if ((*pkr)(buf, (const void *)(ulong)addr, CHUNK) != 0)
            continue;
        for (i = 0; i + 4u < CHUNK; i += 2u) {
            u32 hw1 = buf[i] | (buf[i + 1] << 8);
            u32 hw2 = buf[i + 2] | (buf[i + 3] << 8);
            if (!branch_target(addr + i, hw1, hw2, &tgt))
                continue;
            if (tgt < st || tgt >= et)
                continue;
            /* only the neighbourhood of pgamma matters for the gamma site */
            if (addr + i < pg - 0x2000u || addr + i > pg + 0x20000u)
                continue;
            printk("lut_br: @%08x -> %08x (hw %04x %04x)\n", addr + i, tgt, hw1, hw2);
            if (++shown >= 24u)
                goto done;
        }
    }
done:
    printk("lut_br: %u candidate(s)\n", shown);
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
    ".asciz \"lut_br\"\n"
    ".org 0xbc\n"
    ".word init_module\n"
    ".org 0x134\n"
    ".word cleanup_module\n"
    ".org 0x13c\n"
    ".size __this_module, 0x13c\n"
    ".section .note.GNU-stack,\"\",%progbits\n"
);
