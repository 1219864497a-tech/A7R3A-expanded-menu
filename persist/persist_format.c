/* On-disk format parsing/validation for the offline persistence prototype. */
#include "persist_format.h"
#include "sha256.h"

static const uint8_t a7r3p_manifest_magic[8] = {
    'A', '7', 'R', '3', 'E', 'X', 'T', 0
};
static const uint8_t a7r3p_state_magic[8] = {
    'A', '7', 'R', '3', 'S', 'T', '0', '1'
};

/* The FL4 built for the running A7R3A kernel (kmod/fl4/fl4_meta.S).  An ELF
 * with another vermagic would be rejected by init_module anyway; checking it
 * here makes the failure visible before we write state=TRYING. */
static const char a7r3p_vermagic[] =
    "vermagic=3.0.27_nl-rt106+ SMP preempt mod_unload ARMv7 ";

static uint32_t a7r3p_le16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t a7r3p_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void a7r3p_put_le16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void a7r3p_put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static int a7r3p_eq(const uint8_t *a, const uint8_t *b, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

static int a7r3p_all_zero(const uint8_t *p, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        if (p[i] != 0u)
            return 0;
    }
    return 1;
}

const char *a7r3p_manifest_name(unsigned slot)
{
    if (slot == A7R3P_SLOT_A) return "SLOT_A.MF";
    if (slot == A7R3P_SLOT_B) return "SLOT_B.MF";
    return (const char *)0;
}

const char *a7r3p_plugin_name(unsigned slot)
{
    if (slot == A7R3P_SLOT_A) return "PLUGIN_A.SO";
    if (slot == A7R3P_SLOT_B) return "PLUGIN_B.SO";
    return (const char *)0;
}

const char *a7r3p_fl4_name(unsigned slot)
{
    if (slot == A7R3P_SLOT_A) return "FL4_A.KO";
    if (slot == A7R3P_SLOT_B) return "FL4_B.KO";
    return (const char *)0;
}

int a7r3p_manifest_parse(struct a7r3p_manifest *out,
                         const uint8_t *raw, uint32_t len)
{
    uint8_t digest[32];
    uint32_t i;

    if (!out || !raw)
        return 0;

    /* Check the fixed envelope first, then every field before exposing it. */
    if (len != A7R3P_MANIFEST_SIZE)
        return 0;
    if (!a7r3p_eq(raw, a7r3p_manifest_magic, 8u))
        return 0;
    if (a7r3p_le16(raw + 8u) != A7R3P_FORMAT_VERSION)
        return 0;
    if (a7r3p_le16(raw + 10u) != A7R3P_MANIFEST_SIZE)
        return 0;
    if (raw[12] >= A7R3P_SLOT_COUNT)
        return 0;
    if (raw[13] != A7R3P_LOADER_ABI)
        return 0;
    if (raw[14] != A7R3P_FL4_ABI_REQUIRED)
        return 0;
    if (raw[15] != 0u)                       /* flags/reserved */
        return 0;

    {
        uint32_t seq = a7r3p_le32(raw + 16u);
        uint32_t psize = a7r3p_le32(raw + 20u);
        uint32_t fsize = a7r3p_le32(raw + 24u);
        if (seq == 0u)
            return 0;
        if (a7r3p_le32(raw + 28u) != 0u)      /* flags/reserved */
            return 0;
        if (psize < A7R3P_PLUGIN_MIN || psize > A7R3P_PLUGIN_MAX)
            return 0;
        if (fsize < A7R3P_FL4_MIN || fsize > A7R3P_FL4_MAX)
            return 0;

        if (!a7r3p_all_zero(raw + 96u, 32u)) /* reserved */
            return 0;

        /* The manifest is committed last by the builder; its self-digest
         * catches a torn or hand-edited header, not a deliberate rewrite. */
        a7r3p_sha256(raw, 128u, digest);
        if (!a7r3p_eq(digest, raw + 128u, 32u))
            return 0;

        for (i = 0; i < A7R3P_MANIFEST_SIZE; i++)
            out->raw[i] = raw[i];
        out->slot_id = raw[12];
        out->fl4_abi_required = raw[14];
        out->slot_seq = seq;
        out->plugin_size = psize;
        out->fl4_size = fsize;
        for (i = 0; i < 32u; i++) {
            out->plugin_sha256[i] = raw[32u + i];
            out->fl4_sha256[i] = raw[64u + i];
            out->digest[i] = raw[128u + i];
        }
    }
    return 1;
}

int a7r3p_state_parse(struct a7r3p_state *out,
                      const uint8_t *raw, uint32_t len)
{
    uint8_t digest[32];
    uint32_t i;

    if (!out || !raw || len != A7R3P_STATE_SIZE)
        return 0;
    if (!a7r3p_eq(raw, a7r3p_state_magic, 8u))
        return 0;
    if (a7r3p_le16(raw + 8u) != A7R3P_FORMAT_VERSION)
        return 0;
    if (a7r3p_le16(raw + 10u) != A7R3P_STATE_SIZE)
        return 0;
    if (raw[12] != A7R3P_STATE_OK && raw[12] != A7R3P_STATE_TRYING)
        return 0;
    if (raw[13] >= A7R3P_SLOT_COUNT)
        return 0;
    if (raw[14] != A7R3P_LOADER_ABI)
        return 0;
    if (raw[15] != 0u)
        return 0;
    if (a7r3p_le32(raw + 16u) == 0u)
        return 0;
    if (!a7r3p_all_zero(raw + 20u, 12u))
        return 0;
    a7r3p_sha256(raw, 64u, digest);
    if (!a7r3p_eq(digest, raw + 64u, 32u))
        return 0;

    for (i = 0; i < A7R3P_STATE_SIZE; i++)
        out->raw[i] = raw[i];
    out->state = raw[12];
    out->slot_id = raw[13];
    out->slot_seq = a7r3p_le32(raw + 16u);
    for (i = 0; i < 32u; i++)
        out->manifest_digest[i] = raw[32u + i];
    return 1;
}

int a7r3p_state_encode(uint8_t state, uint8_t slot_id, uint32_t slot_seq,
                       const uint8_t manifest_digest[32],
                       uint8_t out[A7R3P_STATE_SIZE])
{
    uint8_t digest[32];
    uint32_t i;

    if (!out || !manifest_digest)
        return 0;
    if (state != A7R3P_STATE_OK && state != A7R3P_STATE_TRYING)
        return 0;
    if (slot_id >= A7R3P_SLOT_COUNT || slot_seq == 0u)
        return 0;

    for (i = 0; i < A7R3P_STATE_SIZE; i++)
        out[i] = 0u;
    for (i = 0; i < 8u; i++)
        out[i] = a7r3p_state_magic[i];
    a7r3p_put_le16(out + 8u, A7R3P_FORMAT_VERSION);
    a7r3p_put_le16(out + 10u, A7R3P_STATE_SIZE);
    out[12] = state;
    out[13] = slot_id;
    out[14] = A7R3P_LOADER_ABI;
    out[15] = 0u;
    a7r3p_put_le32(out + 16u, slot_seq);
    for (i = 0; i < 32u; i++)
        out[32u + i] = manifest_digest[i];
    a7r3p_sha256(out, 64u, digest);
    for (i = 0; i < 32u; i++)
        out[64u + i] = digest[i];
    return 1;
}

static int a7r3p_elf32_header(const uint8_t *b, uint32_t n,
                              uint32_t want_type)
{
    if (!b || n < 52u)
        return 0;
    if (b[0] != 0x7fu || b[1] != 'E' || b[2] != 'L' || b[3] != 'F')
        return 0;
    if (b[4] != 1u || b[5] != 1u || b[6] != 1u)   /* ELF32, LSB, EV_CURRENT */
        return 0;
    if (a7r3p_le16(b + 16u) != want_type)
        return 0;
    if (a7r3p_le16(b + 18u) != 40u)                /* EM_ARM */
        return 0;
    if (a7r3p_le32(b + 20u) != 1u)                  /* e_version */
        return 0;
    if (a7r3p_le16(b + 40u) != 52u)                 /* e_ehsize */
        return 0;
    return 1;
}

/* Structural sanity only: e_phnum is bounded, e_phentsize must be the ELF32
 * program-header size, and e_phoff + e_phnum*e_phentsize must fit in the
 * verified file (64-bit arithmetic, no overflow).  This is not ABI
 * validation: the kernel's init_module / the dynamic linker still decides
 * whether the image actually works on this A7R3A build. */
static int a7r3p_elf32_phdr_bounds(const uint8_t *b, uint32_t n,
                                   uint32_t max_phnum, int allow_zero)
{
    uint32_t phoff = a7r3p_le32(b + 28u);
    uint32_t phentsize = a7r3p_le16(b + 42u);
    uint32_t phnum = a7r3p_le16(b + 44u);
    uint64_t bytes;

    if (phnum == 0u)
        return allow_zero;
    if (phnum > max_phnum)
        return 0;
    if (phentsize != 32u)
        return 0;
    if (phoff < 52u || phoff > n)
        return 0;
    bytes = (uint64_t)phnum * (uint64_t)phentsize;
    if (bytes > (uint64_t)(n - phoff))
        return 0;
    return 1;
}

int a7r3p_check_plugin_elf(const uint8_t *buf, uint32_t len)
{
    if (!a7r3p_elf32_header(buf, len, 3u))          /* ET_DYN */
        return 0;
    /* A loadable DSO needs at least one bounded program header. */
    return a7r3p_elf32_phdr_bounds(buf, len, 64u, 0);
}

int a7r3p_check_fl4_elf(const uint8_t *buf, uint32_t len)
{
    uint32_t i, vlen;
    if (!a7r3p_elf32_header(buf, len, 1u))          /* ET_REL */
        return 0;
    if (!a7r3p_elf32_phdr_bounds(buf, len, 64u, 1))
        return 0;
    /* Vermagic is a bounded byte-substring search, not a .modinfo section
     * parser.  The kernel repeats the authoritative check at init_module. */
    vlen = (uint32_t)(sizeof(a7r3p_vermagic) - 1u);
    if (len < vlen)
        return 0;
    for (i = 0; i + vlen <= len; i++) {
        uint32_t j = 0;
        while (j < vlen && buf[i + j] == (uint8_t)a7r3p_vermagic[j])
            j++;
        if (j == vlen)
            return 1;
    }
    return 0;
}

int a7r3p_device_name_allowed(const char *device_name, uint32_t name_len)
{
    static const char prefix[] = "/dev/mmc";
    uint32_t i;

    if (!device_name || name_len < 9u || name_len > 64u)
        return 0;
    for (i = 0; i < 8u; i++) {
        if (device_name[i] != prefix[i])
            return 0;
    }
    /* Everything after "/dev/mmc" must be ASCII alphanumeric.  No '/', '\\',
     * '.', ':', NUL or other punctuation can pass, so path traversal and
     * arbitrary names are rejected even if they share the prefix. */
    for (i = 8u; i < name_len; i++) {
        unsigned char c = (unsigned char)device_name[i];
        if (!((c >= '0' && c <= '9') ||
              (c >= 'A' && c <= 'Z') ||
              (c >= 'a' && c <= 'z')))
            return 0;
    }
    return 1;
}

int a7r3p_drive_allowed(const char *device_name, uint32_t name_len,
                        uint32_t fs_type)
{
    if (!a7r3p_device_name_allowed(device_name, name_len))
        return 0;
    if (fs_type > 0xFFu)                             /* not an 8-bit driver field */
        return 0;
    if (fs_type == A7R3P_FS_TYPE_TNTFS)
        return 0;
    /* Positive whitelist only.  The sentinel default matches no 8-bit value,
     * so nothing is allowed until a real FAT fs_type is confirmed (TODO). */
    return fs_type == A7R3P_FS_TYPE_CONFIRMED_FAT;
}
