/* Read-only kernel scanner (v2).
 *
 * v1 walked a fixed 64 MB window and took minutes, which also wedged the USB
 * file channel. v2 resolves the kernel text bounds through kallsyms, scans only
 * [_stext,_etext) plus the small window that holds the ORIL structure, and
 * prints progress. Still read-only.
 */

typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned long ulong;

extern ulong kallsyms_lookup_name(const char *name);
extern int printk(const char *fmt, ...);

#define CHUNK 4096u

static u8 buf[CHUNK + 32];

static const u8 seq_coord[12] = {
    0x4a, 0xf5, 0x51, 0xfd, 0x28, 0x46, 0x21, 0x46, 0xbd, 0xe8, 0x70, 0x40
};
static const u8 seq_grid[12] = {
    0x38, 0xb5, 0x0c, 0x46, 0x05, 0x46, 0x50, 0xb1, 0x01, 0xf1, 0x99, 0x01
};
static const u8 seq_pgamma[14] = {
    0x21, 0x46, 0x4f, 0xf4, 0xc0, 0x72, 0xc7, 0xf8, 0x20, 0x04, 0x07, 0xf5, 0x1e, 0x70
};

struct pat {
    const char *name;
    const u8 *bytes;
    u32 len;
    u32 found;
};

static struct pat pats[3] = {
    { "coord",  seq_coord,  12, 0 },
    { "grid",   seq_grid,   12, 0 },
    { "pgamma", seq_pgamma, 14, 0 },
};

static int same(const u8 *a, const u8 *b, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static u32 scan_range(long (*pkr)(void *, const void *, ulong), u32 start, u32 end,
                      const char *tag)
{
    u32 addr, i, k;
    u32 hits = 0, pages = 0;

    printk("lut_scan: [%s] %08x-%08x\n", tag, start, end);
    for (addr = start; addr + CHUNK <= end; addr += CHUNK) {
        if ((*pkr)(buf, (const void *)(ulong)addr, CHUNK) != 0)
            continue;
        pages++;
        for (i = 0; i + 16u < CHUNK; i++) {
            for (k = 0; k < 3u; k++) {
                if (pats[k].found >= 3u)
                    continue;
                if (same(buf + i, pats[k].bytes, pats[k].len)) {
                    printk("lut_scan: %s FOUND @%08x\n", pats[k].name, addr + i);
                    pats[k].found++;
                    hits++;
                }
            }
        }
    }
    printk("lut_scan: [%s] %u pages, %u hit(s)\n", tag, pages, hits);
    return hits;
}

int init_module(void)
{
    long (*pkr)(void *, const void *, ulong);
    ulong st, et;
    u32 hits = 0;

    pkr = (long (*)(void *, const void *, ulong))(ulong)kallsyms_lookup_name("probe_kernel_read");
    st = kallsyms_lookup_name("_stext");
    if (!st)
        st = kallsyms_lookup_name("stext");
    et = kallsyms_lookup_name("_etext");
    if (!et)
        et = kallsyms_lookup_name("etext");

    printk("lut_scan: pkr=%08x stext=%08x etext=%08x\n",
           (u32)(ulong)pkr, (u32)st, (u32)et);
    if (!pkr)
        return 0;

    if (st && et && et > st && (et - st) < 0x01000000ul)
        hits += scan_range(pkr, (u32)st, (u32)et, "text");

    /* the ORIL-carrying block lives here on this body */
    hits += scan_range(pkr, 0x63000000u, 0x64000000u, "avcam");

    printk("lut_scan: done, %u hit(s)\n", hits);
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
    ".asciz \"lut_scan\"\n"
    ".org 0xbc\n"
    ".word init_module\n"
    ".org 0x134\n"
    ".word cleanup_module\n"
    ".org 0x13c\n"
    ".size __this_module, 0x13c\n"
    ".section .note.GNU-stack,\"\",%progbits\n"
);

