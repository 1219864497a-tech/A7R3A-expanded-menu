/* a7r3_rt.c - resolve A7R3A library offsets from the camera's own ELF files.
 *
 * The old A7R3A port resolved offsets offline with resolve_table.py against a
 * n15 dump.  New upstream features use symbols that were not in that table;
 * this module resolves them on the camera by name (exported function/object,
 * or a relocation/GOT slot found in .rel.plt).  Failures return 0 and are
 * cached, so callers can stay fail-closed.
 */
#include "a7r3_rt.h"
#include "a7r3_sys.h"
#include <stddef.h>
#include <stdint.h>

#define RT_MAP_LEN    (32u * 1024u * 1024u)
#define RT_MAP_PRIVATE 2
#define RT_ELF_MAGIC  0x464c457fu
#define RT_SHT_REL    9u
#define RT_SHT_DYNSYM 11u
#define RT_R_ARM_GLOB_DAT 21u
#define RT_R_ARM_JUMP_SLOT 22u
#define RT_CACHE_N    256u

struct rt_ehdr {
    unsigned char ident[16];
    uint16_t type;
    uint16_t machine;
    uint32_t version;
    uint32_t entry;
    uint32_t phoff;
    uint32_t shoff;
    uint32_t flags;
    uint16_t ehsize;
    uint16_t phentsize;
    uint16_t phnum;
    uint16_t shentsize;
    uint16_t shnum;
    uint16_t shstrndx;
};

struct rt_shdr {
    uint32_t name;
    uint32_t type;
    uint32_t flags;
    uint32_t addr;
    uint32_t offset;
    uint32_t size;
    uint32_t link;
    uint32_t info;
    uint32_t addralign;
    uint32_t entsize;
};

struct rt_sym {
    uint32_t name;
    uint32_t value;
    uint32_t size;
    unsigned char info;
    unsigned char other;
    uint16_t shndx;
};

struct rt_rel {
    uint32_t offset;
    uint32_t info;
};

struct rt_cache_entry {
    const char *lib;
    const char *sym;
    unsigned char kind;   /* 0 func, 1 got, 2 plt */
    unsigned char valid;
    unsigned long value;
};

static struct rt_cache_entry g_cache[RT_CACHE_N];
static unsigned g_cache_n;

static int rt_streq(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b)
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static char rt_hexd(unsigned v)
{
    v &= 15u;
    return (char)(v < 10u ? ('0' + v) : ('a' + (v - 10u)));
}

static unsigned rt_hex32(char *out, unsigned long v)
{
    unsigned i;
    for (i = 0; i < 8u; i++)
        out[i] = rt_hexd((unsigned)(v >> (28u - i * 4u)));
    out[8] = 0;
    return 8u;
}

static void rt_log_miss(const char *lib, const char *sym, unsigned char kind)
{
    char hex[9];
    a7r3_log_str("SDK_RT_MISS=");
    a7r3_log_str(lib);
    a7r3_log_str(":");
    a7r3_log_str(sym);
    a7r3_log_str(kind == 2u ? " PLT " : (kind ? " GOT " : " SYM "));
    rt_hex32(hex, 0u);
    a7r3_log_str(hex);
    a7r3_log_str("\n");
}

/* Read a NUL-terminated string from the file mapping with bounds. */
static int rt_name_eq(const char *strtab, uint32_t strsize,
                      uint32_t off, const char *want)
{
    uint32_t i;
    if (off >= strsize)
        return 0;
    for (i = off; i < strsize; i++) {
        char c = strtab[i];
        if (c != *want)
            return 0;
        if (c == '\0')
            return 1; /* want also ended here */
        want++;
    }
    return 0;
}

static const char *rt_path(void)
{
    /* /usr is nflasha15 on this camera; keep /lib fallback for older mounts. */
    return "/usr/lib/";
}

static int rt_open_lib(const char *lib)
{
    static char path[128];
    char *p = path;
    const char *prefix = rt_path();
    const char *q;
    int fd;

    for (q = prefix; *q; q++)
        *p++ = *q;
    for (q = lib; *q && p < path + sizeof(path) - 1; q++)
        *p++ = *q;
    *p = 0;
    fd = a7r3_open(path, A7R3_O_RDONLY, 0);
    if (fd >= 0)
        return fd;

    p = path;
    prefix = "/lib/";
    for (q = prefix; *q; q++)
        *p++ = *q;
    for (q = lib; *q && p < path + sizeof(path) - 1; q++)
        *p++ = *q;
    *p = 0;
    return a7r3_open(path, A7R3_O_RDONLY, 0);
}

/* Find the live dynsym/dynstr and the relocation sections linked to dynsym. */
struct rt_elf {
    const unsigned char *base;
    unsigned long size;
    uint32_t shoff, shentsize, shnum;
    uint32_t shstr_off, shstr_size;
    uint32_t dynsym_off, dynsym_size, dynsym_index;
    uint32_t dynstr_off, dynstr_size;
};

static int rt_parse(struct rt_elf *E, const unsigned char *base, unsigned long size)
{
    const struct rt_ehdr *eh;
    const struct rt_shdr *sh;
    uint32_t i, n;

    if (size < sizeof(struct rt_ehdr))
        return -1;
    eh = (const struct rt_ehdr *)base;
    if (eh->ident[0] != 0x7f || eh->ident[1] != 'E' || eh->ident[2] != 'L' ||
        eh->ident[3] != 'F' || eh->ident[4] != 1 || eh->ident[5] != 1)
        return -1;
    if (eh->machine != 40u) /* EM_ARM */
        return -1;
    if (eh->shentsize < sizeof(struct rt_shdr) || eh->shnum == 0u || eh->shnum > 4096u)
        return -1;
    if ((unsigned long)eh->shoff + (unsigned long)eh->shnum * eh->shentsize > size)
        return -1;

    E->base = base;
    E->size = size;
    E->shoff = eh->shoff;
    E->shentsize = eh->shentsize;
    E->shnum = eh->shnum;
    E->shstr_off = E->shstr_size = 0;
    E->dynsym_off = E->dynsym_size = E->dynsym_index = 0;
    E->dynstr_off = E->dynstr_size = 0;
    if (eh->shstrndx < eh->shnum) {
        const struct rt_shdr *ssh = (const struct rt_shdr *)(base + eh->shoff +
                                                             eh->shstrndx * eh->shentsize);
        if ((unsigned long)ssh->offset + ssh->size <= size) {
            E->shstr_off = ssh->offset;
            E->shstr_size = ssh->size;
        }
    }
    n = eh->shnum;
    for (i = 0u; i < n; i++) {
        sh = (const struct rt_shdr *)(base + eh->shoff + i * eh->shentsize);
        if (sh->type == RT_SHT_DYNSYM) {
            uint32_t link = sh->link;
            const struct rt_shdr *dsh;
            if ((unsigned long)sh->offset + sh->size > size)
                return -1;
            if (link >= n)
                return -1;
            dsh = (const struct rt_shdr *)(base + eh->shoff + link * eh->shentsize);
            if ((unsigned long)dsh->offset + dsh->size > size)
                return -1;
            E->dynsym_off = sh->offset;
            E->dynsym_size = sh->size;
            E->dynsym_index = i;
            E->dynstr_off = dsh->offset;
            E->dynstr_size = dsh->size;
            return 0;
        }
    }
    return -1;
}

/* Section header lookup by name in .shstrtab. */
static const struct rt_shdr *rt_section(const struct rt_elf *E, const char *name)
{
    const char *str;
    uint32_t i;

    if (E->shstr_off == 0u || E->shstr_size == 0u)
        return NULL;
    str = (const char *)(E->base + E->shstr_off);
    for (i = 0u; i < E->shnum; i++) {
        const struct rt_shdr *sh = (const struct rt_shdr *)(E->base + E->shoff +
                                                            i * E->shentsize);
        if (rt_name_eq(str, E->shstr_size, sh->name, name))
            return sh;
    }
    return NULL;
}

static uint32_t rt_rd32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/* The ARM PLT entries are 3 ARM instructions (12 B), sometimes followed by
 * a 4-byte interworking padding word.  Every entry starts with:
 *   add ip, pc, #.. ; add ip, ip, #.. ; ldr pc, [ip, #..]!
 * and the entries are in .rel.plt (JUMP_SLOT) order.  Walk the .plt section,
 * count the stubs and return the one with the wanted relocation index. */
static unsigned long rt_find_plt(const struct rt_elf *E, const char *want)
{
    const struct rt_shdr *relsec, *pltsec;
    const struct rt_sym *symtab;
    const char *str;
    const unsigned char *plt;
    uint32_t i, j, count, jump_idx = 0u, want_idx = 0u, plt_count = 0u;
    int found = 0;

    relsec = rt_section(E, ".rel.plt");
    pltsec = rt_section(E, ".plt");
    if (!relsec || !pltsec)
        return 0ul;
    if (relsec->link != E->dynsym_index)
        return 0ul;
    if ((unsigned long)relsec->offset + relsec->size > E->size)
        return 0ul;
    if ((unsigned long)pltsec->offset + pltsec->size > E->size)
        return 0ul;

    symtab = (const struct rt_sym *)(E->base + E->dynsym_off);
    str = (const char *)(E->base + E->dynstr_off);
    count = relsec->size / 8u;
    for (j = 0u; j < count; j++) {
        const struct rt_rel *rel = (const struct rt_rel *)(E->base + relsec->offset + j * 8u);
        uint32_t si = rel->info >> 8;
        unsigned typ = rel->info & 0xffu;
        if (typ != RT_R_ARM_JUMP_SLOT)
            continue;
        if (si < E->dynsym_size / 16u &&
            rt_name_eq(str, E->dynstr_size, symtab[si].name, want)) {
            want_idx = jump_idx;
            found = 1;
            break;
        }
        jump_idx++;
    }
    if (!found)
        return 0ul;

    plt = (const unsigned char *)(E->base + pltsec->offset);
    for (i = 0u; i + 12u <= pltsec->size; i += 4u) {
        uint32_t w0 = rt_rd32(plt + i);
        uint32_t w1 = rt_rd32(plt + i + 4u);
        uint32_t w2 = rt_rd32(plt + i + 8u);
        if ((w0 & 0xfffff000u) == 0xe28fc000u &&
            (w1 & 0xfffff000u) == 0xe28cc000u &&
            (w2 & 0xfffff000u) == 0xe5bcf000u) {
            if (plt_count == want_idx)
                return (unsigned long)(pltsec->addr + i);
            plt_count++;
        }
    }
    return 0ul;
}

static unsigned long rt_find_sym(const struct rt_elf *E, const char *want)
{
    const struct rt_sym *sym;
    const char *str;
    uint32_t count = E->dynsym_size / 16u;
    uint32_t i;

    str = (const char *)(E->base + E->dynstr_off);
    for (i = 0u; i < count; i++) {
        sym = (const struct rt_sym *)(E->base + E->dynsym_off + i * 16u);
        if (sym->value == 0u)
            continue;
        if (rt_name_eq(str, E->dynstr_size, sym->name, want))
            return (unsigned long)sym->value;
    }
    return 0ul;
}

static unsigned long rt_find_got(const struct rt_elf *E, const char *want)
{
    const struct rt_sym *symtab;
    const struct rt_sym *sym;
    const char *str;
    const struct rt_ehdr *eh;
    const struct rt_shdr *sh;
    uint32_t i, j, n, symcount;

    eh = (const struct rt_ehdr *)E->base;
    n = eh->shnum;
    str = (const char *)(E->base + E->dynstr_off);
    symtab = (const struct rt_sym *)(E->base + E->dynsym_off);
    symcount = E->dynsym_size / 16u;

    for (i = 0u; i < n; i++) {
        uint32_t count;
        sh = (const struct rt_shdr *)(E->base + eh->shoff + i * eh->shentsize);
        if (sh->type != RT_SHT_REL || sh->link != E->dynsym_index)
            continue;
        if ((unsigned long)sh->offset + sh->size > E->size)
            continue;
        count = sh->size / 8u;
        for (j = 0u; j < count; j++) {
            const struct rt_rel *rel = (const struct rt_rel *)(E->base + sh->offset + j * 8u);
            uint32_t si = rel->info >> 8;
            unsigned typ = rel->info & 0xffu;
            if (si >= symcount)
                continue;
            if (typ != RT_R_ARM_JUMP_SLOT && typ != RT_R_ARM_GLOB_DAT)
                continue;
            sym = symtab + si;
            if (rt_name_eq(str, E->dynstr_size, sym->name, want))
                return (unsigned long)rel->offset;
        }
    }
    return 0ul;
}

static unsigned long rt_resolve(const char *lib, const char *sym, unsigned char kind)
{
    int fd;
    void *map;
    unsigned long v = 0ul;
    struct rt_elf E;

    fd = rt_open_lib(lib);
    if (fd < 0)
        return 0ul;
    map = a7r3_mmap2(NULL, RT_MAP_LEN, A7R3_PROT_READ, RT_MAP_PRIVATE, fd, 0ul);
    if ((uintptr_t)map >= (uintptr_t)-4096) {
        a7r3_close(fd);
        return 0ul;
    }
    if (rt_parse(&E, (const unsigned char *)map, RT_MAP_LEN) == 0) {
        if (kind == 1u /* got */)
            v = rt_find_got(&E, sym);
        else if (kind == 2u /* plt */)
            v = rt_find_plt(&E, sym);
        else
            v = rt_find_sym(&E, sym);
    }
    a7r3_munmap(map, RT_MAP_LEN);
    a7r3_close(fd);
    return v;
}

static unsigned long rt_lookup(const char *lib, const char *sym, unsigned char kind)
{
    unsigned i;
    struct rt_cache_entry *e;
    unsigned long v;

    for (i = 0u; i < g_cache_n; i++) {
        e = &g_cache[i];
        if (e->kind == kind && e->lib == lib && e->sym == sym)
            return e->value;
    }

    v = rt_resolve(lib, sym, kind);
    if (v == 0ul)
        rt_log_miss(lib, sym, kind);

    if (g_cache_n < RT_CACHE_N) {
        e = &g_cache[g_cache_n++];
        e->lib = lib;
        e->sym = sym;
        e->kind = kind;
        e->valid = 1u;
        e->value = v;
    }
    return v;
}

unsigned long a7r3_rt_func(const char *lib, const char *sym)
{
    return rt_lookup(lib, sym, 0u);
}

unsigned long a7r3_rt_got(const char *lib, const char *sym)
{
    return rt_lookup(lib, sym, 1u);
}

unsigned long a7r3_rt_plt(const char *lib, const char *sym)
{
    return rt_lookup(lib, sym, 2u);
}
