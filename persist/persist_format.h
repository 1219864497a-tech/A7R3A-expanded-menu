/* A7R3A SD persistence prototype: on-disk manifest/state format.
 *
 * This is an offline design prototype.  Nothing here was exercised on a
 * camera.  The SD layout is documented in docs/A7R3A-AUTOLOADER-DESIGN.md.
 *
 * All multi-byte fields are little-endian.  SHA-256 gives corruption
 * detection only (no signature, no authenticity against an SD-card writer).
 */
#ifndef A7R3P_FORMAT_H
#define A7R3P_FORMAT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define A7R3P_FORMAT_VERSION     1u
#define A7R3P_LOADER_ABI         1u
#define A7R3P_FL4_ABI_REQUIRED   3u

#define A7R3P_MANIFEST_SIZE      160u
#define A7R3P_STATE_SIZE         96u
#define A7R3P_SLOT_COUNT         2u
#define A7R3P_SLOT_A             0u
#define A7R3P_SLOT_B             1u

#define A7R3P_STATE_OK           1u
#define A7R3P_STATE_TRYING       2u

/* Fixed caps.  They must stay above the current artifacts:
 *   build/addon_lut.so      1,987,060 B  (ELF32 ARM ET_DYN)
 *   build/a7r3_fl4_r3a.ko      34,620 B  (ELF32 ARM ET_REL, ABI 3)
 * The numbers are a design choice for the prototype, not a device-verified
 * memory budget. */
#define A7R3P_PLUGIN_MIN         4096u
#define A7R3P_PLUGIN_MAX         (3u * 1024u * 1024u)
#define A7R3P_FL4_MIN            1024u
#define A7R3P_FL4_MAX            (256u * 1024u)

#define A7R3P_NAME_DISABLE       "DISABLE"
#define A7R3P_NAME_STATE         "STATE.BIN"

struct a7r3p_manifest {
    uint8_t  raw[A7R3P_MANIFEST_SIZE];
    uint8_t  slot_id;
    uint8_t  fl4_abi_required;
    uint32_t slot_seq;
    uint32_t plugin_size;
    uint32_t fl4_size;
    uint8_t  plugin_sha256[32];
    uint8_t  fl4_sha256[32];
    uint8_t  digest[32];              /* SHA-256 over raw[0..128] */
};

struct a7r3p_state {
    uint8_t  raw[A7R3P_STATE_SIZE];
    uint8_t  state;                   /* OK or TRYING */
    uint8_t  slot_id;
    uint32_t slot_seq;
    uint8_t  manifest_digest[32];     /* a7r3p_manifest.digest */
};

/* File names below A7R3EXT\PERSIST\ ; NULL for an invalid slot. */
const char *a7r3p_manifest_name(unsigned slot);
const char *a7r3p_plugin_name(unsigned slot);
const char *a7r3p_fl4_name(unsigned slot);

/* Returns 1 on a fully valid fixed-size manifest, 0 otherwise.  All reserved
 * bytes, versions, the slot id, sizes and the self-digest are checked. */
int a7r3p_manifest_parse(struct a7r3p_manifest *out,
                         const uint8_t *raw, uint32_t len);

/* Returns 1 on OK/TRYING state with a valid self-digest. */
int a7r3p_state_parse(struct a7r3p_state *out,
                      const uint8_t *raw, uint32_t len);

/* Fills a 96-byte state record.  Returns 1 on success. */
int a7r3p_state_encode(uint8_t state, uint8_t slot_id, uint32_t slot_seq,
                       const uint8_t manifest_digest[32],
                       uint8_t out[A7R3P_STATE_SIZE]);

/* ELF32 structural sanity checks shared by the host prototype and the future
 * device port.  These check the ELF header and program-header table bounds
 * only; they are NOT ABI validation.  Actual compatibility is decided when
 * the kernel's init_module / the dynamic linker accepts the image (neither is
 * part of this offline prototype).  The FL4 vermagic check is a byte-substring
 * search, not a .modinfo section parser. */
int a7r3p_check_plugin_elf(const uint8_t *buf, uint32_t len);
int a7r3p_check_fl4_elf(const uint8_t *buf, uint32_t len);

/* 0x10 is the only fs_type named by the current A7R3A code: a7r3_lut.c and
 * a7r3_config.c treat 0x10 as TNTFS; config.c skips it on the SD write path.
 * No positive value for the PRFILE/FAT path was found in the current tree or
 * docs, so the prototype does NOT guess one.  Define
 * A7R3P_FS_TYPE_CONFIRMED_FAT to a value only after confirming it for a known
 * A7R3A FAT card; until then the sentinel matches no 8-bit fs_type and
 * a7r3p_drive_allowed() rejects every drive (fail closed). */
#define A7R3P_FS_TYPE_TNTFS          0x10u
#ifndef A7R3P_FS_TYPE_CONFIRMED_FAT
#define A7R3P_FS_TYPE_CONFIRMED_FAT  0xFFFFFFFFu  /* TODO: unconfirmed => deny */
#endif

/* Name-only strict whitelist: exactly "/dev/mmc" followed by 1..56 ASCII
 * alphanumeric characters, no separators, dots, backslashes, NUL or other
 * punctuation.  Rejects /dev/nflash*, /dev/mmcblk0/../x, etc. */
int a7r3p_device_name_allowed(const char *device_name, uint32_t name_len);

/* Name whitelist plus an explicitly confirmed FAT fs_type.  Never accepts
 * TNTFS (0x10) or any unconfirmed value.  With the default sentinel this is
 * fail-closed for every drive; see A7R3P_FS_TYPE_CONFIRMED_FAT TODO above. */
int a7r3p_drive_allowed(const char *device_name, uint32_t name_len,
                        uint32_t fs_type);

#ifdef __cplusplus
}
#endif

#endif /* A7R3P_FORMAT_H */
