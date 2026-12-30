#ifndef A7R3_SD_FILE_H
#define A7R3_SD_FILE_H

#include <stdint.h>

/*
 * SD-only file I/O layer shared by in-camera double exposure and future
 * V2.10 ports.
 *
 * Provenance: adapted from the SD whole-file helpers in V2.10
 * (tag 48ea637) a7r3_shutter_sfx.c and the streaming open/read/write/seek
 * usage in a7r3_double_exp.c.  It is a separate module so the locally
 * verified shutter-sound stack (34 WAVs, custom aliases, ADF/DMM path) is
 * not replaced or perturbed.
 *
 * Safety rules:
 *   - Only drives whose dev_name starts with "/dev/mmc" are exposed.  The
 *     internal nflash device and unknown block devices are rejected before
 *     any file operation.
 *   - Paths are drive-root relative; absolute paths, drive prefixes, ".."
 *     segments and forbidden characters are rejected.
 *   - Every opened drive is locked once and unlocked on every exit path.
 *
 * A7R3A fw1.00 symbol evidence is pinned in a7r3_sd_file.c and checked by
 * tests/test_sd_file_port.py against the A7R3A rootfs ELF exports:
 *   /lib/libInfraFsys.so          SHA-256 0cc7cd1f…3e77c9
 *   /lib/libInfraMediaCommon.so   included in the same n15 rootfs
 */

#define A7R3_SD_PATH_MAX 64u

struct a7r3_sd_drive {
    char dev_name[16];   /* production fills the verified "/dev/mmc" prefix */
    char path_letter;    /* fsys prefix letter used for paths ('A'..'Z') */
    unsigned char fs_type; /* 0x10 = TNTFS, otherwise PrFILE2/exFAT */
    void *drv;           /* backend-private drive object */
    void *ctx;           /* backend-private fsys context */
    int mutex;           /* backend-private device mutex id */
};

struct a7r3_sd_ops {
    unsigned (*mount_drives)(void);
    int (*open_drive)(char drive, struct a7r3_sd_drive *out);
    void (*close_drive)(struct a7r3_sd_drive *d);
    void *(*fopen)(struct a7r3_sd_drive *d, const char *path, const char *mode);
    int (*fread)(void *fp, uint8_t *buf, uint32_t max_len, unsigned char is_tntfs);
    int (*fwrite)(void *fp, const uint8_t *buf, uint32_t len, unsigned char is_tntfs);
    int (*fseek)(void *fp, uint32_t off, unsigned char is_tntfs);
    int (*fclose)(void *fp, unsigned char is_tntfs);
    int (*fsync)(void *fp, unsigned char is_tntfs);
    int (*mkdir)(struct a7r3_sd_drive *d, const char *path);
};

struct a7r3_sd_stream {
    struct a7r3_sd_drive drive;
    const struct a7r3_sd_ops *ops;
    void *fp;
    unsigned char open;
    unsigned char is_tntfs;
    unsigned char writable;
};

/* Install/teardown the production A7R3A filesystem binding.  Init is lazy:
 * read/write/stream calls also initialise on first use.  Failure returns -1
 * and leaves every later operation fail-closed. */
int  a7r3_sd_file_init(void);
void a7r3_sd_file_shutdown(void);
int  a7r3_sd_file_ready(void);

/* Whole-file helpers.  rel_path is relative to the SD drive root, e.g.
 * "A7R3EXT\\DEXP_IDX.TXT".  Reads return bytes (>0) or -1.  Writes return
 * len or -1; dir_name is an optional single directory component that is
 * created first and must match the leading rel_path component. */
int a7r3_sd_file_read(const char *rel_path, uint8_t *buf, unsigned cap);
int a7r3_sd_file_write(const char *dir_name, const char *rel_path,
                       const uint8_t *buf, unsigned len);

/* Single-drive variants used by the tests and by callers that already hold a
 * mounted drive letter.  They still enforce the "/dev/mmc" guard. */
int a7r3_sd_file_read_on_drive(char drive, const char *rel_path,
                               uint8_t *buf, unsigned cap);
int a7r3_sd_file_write_on_drive(char drive, const char *dir_name,
                                const char *rel_path,
                                const uint8_t *buf, unsigned len);

/* Streaming API for 36 MB+ JPEGs.  `path` is a full drive-letter path from a
 * directory scan (e.g. "E:\\DCIM\\100MSDCF\\_DSC0001.JPG") and `drive` is the
 * mounted drive letter used to acquire its lock.  TNTFS vs PrFILE2 and the
 * matching open mode are selected from the drive's fs_type, not from caller
 * guesswork. */
int  a7r3_sd_stream_open_read(struct a7r3_sd_stream *s, char drive,
                              const char *path);
int  a7r3_sd_stream_open_write(struct a7r3_sd_stream *s, char drive,
                               const char *path, const char *dir_name);
int  a7r3_sd_stream_read(struct a7r3_sd_stream *s, uint8_t *buf,
                         uint32_t max_len);
int  a7r3_sd_stream_write(struct a7r3_sd_stream *s, const uint8_t *buf,
                          uint32_t len);
int  a7r3_sd_stream_seek(struct a7r3_sd_stream *s, uint32_t off);
void a7r3_sd_stream_close(struct a7r3_sd_stream *s);

/* Test seam: bind a fake backend.  Production code leaves this untouched and
 * uses the verified A7R3A binding installed by a7r3_sd_file_init(). */
void a7r3_sd_file_bind_ops(const struct a7r3_sd_ops *ops);

#endif /* A7R3_SD_FILE_H */
