/*
 * Host-side round-trip and fail-closed checks for local/modules/a7r3_sd_file.c.
 *
 * This harness supplies a fake libInfraFsys/MediaCommon backend and drives the
 * real module code (compiled with -DA7R3_SD_HOST_TEST).  It covers whole-file
 * read/write selection, dual-card update/anchor fallback, strict /dev/mmc
 * guard, locking balance, path rejection, streaming read/write/seek, and both
 * PrFILE2 and TNTFS ABI path/mode selection.
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "a7r3_sd_file.h"

#define MOCK_DRIVES 8
#define MOCK_FILES  96
#define MOCK_DIRS   24
#define MOCK_DATA   2048

struct mock_file {
    char path[128];
    uint8_t data[MOCK_DATA];
    unsigned len;
    unsigned pos;
    int active;
    unsigned char is_tntfs;
};

struct mock_drive {
    int used;
    int mounted;
    char mount_letter;
    char path_letter;
    char dev_name[16];
    unsigned char fs_type;
    int writable;
    int lock_count;
    int open_calls;
    int mkdir_calls;
    char dirs[MOCK_DIRS][64];
    int ndirs;
    struct mock_file files[MOCK_FILES];
    int nfiles;
};

static struct mock_drive g_drives[MOCK_DRIVES];
static unsigned g_mount_mask;
static int g_locks, g_unlocks;
static int g_mkdir_calls, g_fsync_calls, g_open_calls, g_close_calls;
static int g_open_files, g_max_open_files;
static int g_contract_errors;
static int g_write_limit = -1;
static int g_fail_mkdir;
static char g_last_mode[8];
static char g_last_path[128];

static void mock_reset(void)
{
    memset(g_drives, 0, sizeof(g_drives));
    g_mount_mask = 0u;
    g_locks = g_unlocks = 0;
    g_mkdir_calls = g_fsync_calls = g_open_calls = g_close_calls = 0;
    g_open_files = g_max_open_files = 0;
    g_contract_errors = 0;
    g_write_limit = -1;
    g_fail_mkdir = 0;
    g_last_mode[0] = '\0';
    g_last_path[0] = '\0';
}

static struct mock_drive *mock_add_drive(char mount, char path_letter,
                                         const char *dev, unsigned char fs_type,
                                         int writable)
{
    unsigned i;
    struct mock_drive *d = NULL;
    for (i = 0u; i < MOCK_DRIVES; i++) {
        if (!g_drives[i].used) {
            d = &g_drives[i];
            break;
        }
    }
    if (!d) {
        g_contract_errors++;
        return NULL;
    }
    memset(d, 0, sizeof(*d));
    d->used = 1;
    d->mounted = 1;
    d->mount_letter = mount;
    d->path_letter = path_letter;
    d->fs_type = fs_type;
    d->writable = writable;
    strncpy(d->dev_name, dev, sizeof(d->dev_name) - 1u);
    g_mount_mask |= (1u << (unsigned)(mount - 'A'));
    return d;
}

static void mock_add_dir(struct mock_drive *d, const char *rel)
{
    unsigned i;
    for (i = 0u; i < (unsigned)d->ndirs; i++) {
        if (strcmp(d->dirs[i], rel) == 0)
            return;
    }
    if (d->ndirs >= MOCK_DIRS) {
        g_contract_errors++;
        return;
    }
    strncpy(d->dirs[d->ndirs++], rel, sizeof(d->dirs[0]) - 1u);
}

static int mock_dir_exists(const struct mock_drive *d, const char *rel)
{
    unsigned i;
    for (i = 0u; i < (unsigned)d->ndirs; i++) {
        if (strcmp(d->dirs[i], rel) == 0)
            return 1;
    }
    return 0;
}

static void mock_build_path(const struct mock_drive *d, const char *rel,
                            char *out, unsigned cap)
{
    snprintf(out, cap, "%c:\\%s", d->path_letter, rel);
}

static struct mock_file *mock_add_file(struct mock_drive *d, const char *rel,
                                       const void *data, unsigned len)
{
    char path[128];
    unsigned i;
    struct mock_file *f = NULL;
    mock_build_path(d, rel, path, sizeof(path));
    for (i = 0u; i < (unsigned)d->nfiles; i++) {
        if (strcmp(d->files[i].path, path) == 0) {
            f = &d->files[i];
            break;
        }
    }
    if (!f) {
        if (d->nfiles >= MOCK_FILES || len > MOCK_DATA) {
            g_contract_errors++;
            return NULL;
        }
        f = &d->files[d->nfiles++];
        memset(f, 0, sizeof(*f));
        strncpy(f->path, path, sizeof(f->path) - 1u);
    }
    if (len > MOCK_DATA)
        len = MOCK_DATA;
    memset(f->data, 0, sizeof(f->data));
    if (data && len)
        memcpy(f->data, data, len);
    f->len = len;
    f->pos = 0u;
    f->is_tntfs = (d->fs_type == 0x10u) ? 1u : 0u;
    return f;
}

static struct mock_file *mock_find_file(struct mock_drive *d, const char *rel)
{
    char path[128];
    unsigned i;
    mock_build_path(d, rel, path, sizeof(path));
    for (i = 0u; i < (unsigned)d->nfiles; i++) {
        if (strcmp(d->files[i].path, path) == 0)
            return &d->files[i];
    }
    return NULL;
}

static struct mock_drive *mock_drive_by_mount(char mount)
{
    unsigned i;
    for (i = 0u; i < MOCK_DRIVES; i++) {
        if (g_drives[i].used && g_drives[i].mounted &&
            g_drives[i].mount_letter == mount)
            return &g_drives[i];
    }
    return NULL;
}

static struct mock_drive *mock_drive_by_drv(const void *drv)
{
    unsigned i;
    for (i = 0u; i < MOCK_DRIVES; i++) {
        if (g_drives[i].used && (const void *)&g_drives[i] == drv)
            return &g_drives[i];
    }
    return NULL;
}

static unsigned mock_mount_drives(void)
{
    return g_mount_mask;
}

static int mock_open_drive(char drive, struct a7r3_sd_drive *out)
{
    struct mock_drive *d;
    if (!out || drive < 'A' || drive > 'Z')
        return -1;
    d = mock_drive_by_mount(drive);
    if (!d)
        return -1;
    if (strncmp(d->dev_name, "/dev/mmc", 8u) != 0)
        return -1;
    if (d->lock_count != 0) {
        g_contract_errors++;
        return -1;
    }
    d->lock_count = 1;
    g_locks++;
    memset(out, 0, sizeof(*out));
    strncpy(out->dev_name, d->dev_name, sizeof(out->dev_name) - 1u);
    out->path_letter = d->path_letter;
    out->fs_type = d->fs_type;
    out->drv = d;
    out->mutex = 1;
    return 0;
}

static void mock_close_drive(struct a7r3_sd_drive *d)
{
    struct mock_drive *md;
    if (!d) {
        g_contract_errors++;
        return;
    }
    md = mock_drive_by_drv(d->drv);
    if (!md || md->lock_count != 1) {
        g_contract_errors++;
        return;
    }
    md->lock_count = 0;
    g_unlocks++;
}

static int mock_parent_ok(const struct mock_drive *d, const char *rel)
{
    const char *sep = strrchr(rel, '\\');
    char parent[64];
    unsigned n;
    if (!sep)
        return 1;
    n = (unsigned)(sep - rel);
    if (n == 0u || n >= sizeof(parent)) {
        g_contract_errors++;
        return 0;
    }
    memcpy(parent, rel, n);
    parent[n] = '\0';
    return mock_dir_exists(d, parent);
}

static void *mock_fopen(struct a7r3_sd_drive *d, const char *path, const char *mode)
{
    struct mock_drive *md = mock_drive_by_drv(d ? d->drv : NULL);
    struct mock_file *f = NULL;
    unsigned i;
    int for_write;
    if (!md || !path || !mode) {
        g_contract_errors++;
        return NULL;
    }
    if (path[0] != md->path_letter || path[1] != ':' || path[2] != '\\') {
        g_contract_errors++;
        return NULL;
    }
    strncpy(g_last_mode, mode, sizeof(g_last_mode) - 1u);
    g_last_mode[sizeof(g_last_mode) - 1u] = '\0';
    strncpy(g_last_path, path, sizeof(g_last_path) - 1u);
    g_last_path[sizeof(g_last_path) - 1u] = '\0';
    for_write = (mode[0] == 'w');
    if (for_write) {
        if (!md->writable || !mock_parent_ok(md, path + 3))
            return NULL;
        for (i = 0u; i < (unsigned)md->nfiles; i++) {
            if (strcmp(md->files[i].path, path) == 0) {
                f = &md->files[i];
                break;
            }
        }
        if (!f) {
            if (md->nfiles >= MOCK_FILES)
                return NULL;
            f = &md->files[md->nfiles++];
            memset(f, 0, sizeof(*f));
            strncpy(f->path, path, sizeof(f->path) - 1u);
        }
        f->len = 0u;
        f->pos = 0u;
        f->is_tntfs = (md->fs_type == 0x10u) ? 1u : 0u;
    } else {
        for (i = 0u; i < (unsigned)md->nfiles; i++) {
            if (strcmp(md->files[i].path, path) == 0) {
                f = &md->files[i];
                break;
            }
        }
        if (!f)
            return NULL;
        f->pos = 0u;
    }
    if (f->active) {
        g_contract_errors++;
        return NULL;
    }
    f->active = 1;
    g_open_calls++;
    md->open_calls++;
    g_open_files++;
    if (g_open_files > g_max_open_files)
        g_max_open_files = g_open_files;
    return f;
}

static int mock_fread(void *fp, uint8_t *buf, uint32_t max_len, unsigned char is_tntfs)
{
    struct mock_file *f = (struct mock_file *)fp;
    unsigned avail;
    if (!f || !f->active || !buf || f->is_tntfs != is_tntfs) {
        g_contract_errors++;
        return -1;
    }
    if (f->pos >= f->len)
        return 0;
    avail = f->len - f->pos;
    if (avail > max_len)
        avail = max_len;
    memcpy(buf, f->data + f->pos, avail);
    f->pos += avail;
    return (int)avail;
}

static int mock_fwrite(void *fp, const uint8_t *buf, uint32_t len, unsigned char is_tntfs)
{
    struct mock_file *f = (struct mock_file *)fp;
    unsigned n;
    if (!f || !f->active || !buf || f->is_tntfs != is_tntfs) {
        g_contract_errors++;
        return -1;
    }
    n = len;
    if (g_write_limit >= 0) {
        unsigned lim = (unsigned)g_write_limit;
        if (n > lim)
            n = lim;
        g_write_limit -= (int)n;
    }
    if (f->pos + n > MOCK_DATA)
        return -1;
    memcpy(f->data + f->pos, buf, n);
    f->pos += n;
    if (f->pos > f->len)
        f->len = f->pos;
    return (int)n;
}

static int mock_fseek(void *fp, uint32_t off, unsigned char is_tntfs)
{
    struct mock_file *f = (struct mock_file *)fp;
    if (!f || !f->active || f->is_tntfs != is_tntfs || off > f->len) {
        g_contract_errors++;
        return -1;
    }
    f->pos = off;
    return 0;
}

static int mock_fsync(void *fp, unsigned char is_tntfs)
{
    struct mock_file *f = (struct mock_file *)fp;
    if (!f || !f->active || f->is_tntfs != is_tntfs) {
        g_contract_errors++;
        return -1;
    }
    g_fsync_calls++;
    return 0;
}

static int mock_fclose(void *fp, unsigned char is_tntfs)
{
    struct mock_file *f = (struct mock_file *)fp;
    if (!f || !f->active || f->is_tntfs != is_tntfs) {
        g_contract_errors++;
        return -1;
    }
    f->active = 0;
    f->pos = 0u;
    g_open_files--;
    g_close_calls++;
    return 0;
}

static int mock_mkdir(struct a7r3_sd_drive *d, const char *path)
{
    struct mock_drive *md = mock_drive_by_drv(d ? d->drv : NULL);
    if (!md || !path) {
        g_contract_errors++;
        return -1;
    }
    if (path[0] != md->path_letter || path[1] != ':' || path[2] != '\\') {
        g_contract_errors++;
        return -1;
    }
    md->mkdir_calls++;
    g_mkdir_calls++;
    if (!md->writable || g_fail_mkdir)
        return -1;
    mock_add_dir(md, path + 3);
    return 0;
}

static const struct a7r3_sd_ops g_mock_ops = {
    mock_mount_drives,
    mock_open_drive,
    mock_close_drive,
    mock_fopen,
    mock_fread,
    mock_fwrite,
    mock_fseek,
    mock_fclose,
    mock_fsync,
    mock_mkdir,
};

static int g_checks, g_fails;

static void check_impl(int cond, const char *expr, int line)
{
    g_checks++;
    if (!cond) {
        g_fails++;
        printf("FAIL line %d: %s\n", line, expr);
    }
}

#define CHECK(expr) check_impl((expr) != 0, #expr, __LINE__)

static void check_balanced(void)
{
    CHECK(g_locks == g_unlocks);
    CHECK(g_open_files == 0);
    CHECK(g_close_calls == g_open_calls);
    CHECK(g_contract_errors == 0);
}

static void test_unbound_and_paths(void)
{
    uint8_t buf[8];
    static const char *const bad_paths[] = {
        "", "\\ABS.TXT", "/ABS.TXT", "C:\\ABS.TXT", "A7R3EXT\\..\\X.TXT",
        "A7R3EXT\\X:", "A7R3EXT//X.TXT", "A7R3EXT\\X*T", "A7R3EXT\\ X.TXT",
        "A7R3EXT\\X.TXT ",
    };
    unsigned i;

    mock_reset();
    a7r3_sd_file_bind_ops(NULL);
    CHECK(!a7r3_sd_file_ready());
    CHECK(a7r3_sd_file_init() == -1);
    CHECK(a7r3_sd_file_read("A7R3EXT\\X.TXT", buf, sizeof(buf)) == -1);
    CHECK(a7r3_sd_file_write("A7R3EXT", "A7R3EXT\\X.TXT", buf, 1u) == -1);

    a7r3_sd_file_bind_ops(&g_mock_ops);
    CHECK(a7r3_sd_file_ready());
    CHECK(a7r3_sd_file_init() == 0);
    CHECK(a7r3_sd_file_read("A7R3EXT\\X.TXT", buf, sizeof(buf)) == -1);
    for (i = 0u; i < sizeof(bad_paths) / sizeof(bad_paths[0]); i++)
        CHECK(a7r3_sd_file_read_on_drive('B', bad_paths[i], buf, sizeof(buf)) == -1);
    CHECK(a7r3_sd_file_read_on_drive('B', "A7R3EXT\\X.TXT", NULL, 8u) == -1);
    CHECK(a7r3_sd_file_read_on_drive('B', "A7R3EXT\\X.TXT", buf, 0u) == -1);
    CHECK(a7r3_sd_file_write_on_drive('B', "A7R3EXT", "OTHER\\X.TXT", buf, 1u) == -1);
    CHECK(a7r3_sd_file_write_on_drive('B', "A7\\B", "A7\\B\\X.TXT", buf, 1u) == -1);
    CHECK(a7r3_sd_file_write_on_drive('B', "A7R3EXT", "A7R3EXT\\X.TXT", buf, 0u) == -1);
    check_balanced();
}

static void test_read_selection_and_guard(void)
{
    uint8_t buf[32];
    struct mock_drive *nf, *b, *c;
    const char *data = "hello-123";

    mock_reset();
    nf = mock_add_drive('A', 'A', "/dev/nflash", 0u, 1);
    b = mock_add_drive('B', 'B', "/dev/mmcblk0", 0u, 1);
    c = mock_add_drive('C', 'C', "/dev/mmcblk1", 0u, 1);
    mock_add_file(nf, "A7R3EXT\\X.TXT", "bad-internal", 12u);
    mock_add_file(c, "A7R3EXT\\X.TXT", data, (unsigned)strlen(data));
    a7r3_sd_file_bind_ops(&g_mock_ops);

    memset(buf, 0, sizeof(buf));
    CHECK(a7r3_sd_file_read("A7R3EXT\\X.TXT", buf, sizeof(buf)) == 9);
    CHECK(memcmp(buf, data, 9u) == 0);
    CHECK(nf->open_calls == 0);
    CHECK(nf->files[0].active == 0);
    (void)b;
    CHECK(c->open_calls == 1);
    check_balanced();

    memset(buf, 0, sizeof(buf));
    CHECK(a7r3_sd_file_read("A7R3EXT\\X.TXT", buf, 4u) == 4);
    CHECK(memcmp(buf, "hell", 4u) == 0);
    CHECK(a7r3_sd_file_read("A7R3EXT\\MISSING.TXT", buf, sizeof(buf)) == -1);
    CHECK(a7r3_sd_file_read_on_drive('A', "A7R3EXT\\X.TXT", buf, sizeof(buf)) == -1);
    CHECK(nf->open_calls == 0);
    check_balanced();
}

static void test_write_existing_card_and_fallback(void)
{
    struct mock_drive *b, *c;
    const char *oldb = "old-b";
    const char *oldc = "old-c";
    const char *newdata = "new-index-content";
    struct mock_file *fb, *fc;

    mock_reset();
    b = mock_add_drive('B', 'B', "/dev/mmcblk0", 0u, 1);
    c = mock_add_drive('C', 'C', "/dev/mmcblk1", 0u, 1);
    mock_add_dir(b, "A7R3EXT");
    mock_add_dir(c, "A7R3EXT");
    fb = mock_add_file(b, "A7R3EXT\\DEXP_IDX.TXT", oldb, (unsigned)strlen(oldb));
    fc = mock_add_file(c, "A7R3EXT\\DEXP_IDX.TXT", oldc, (unsigned)strlen(oldc));
    a7r3_sd_file_bind_ops(&g_mock_ops);

    CHECK(a7r3_sd_file_write("A7R3EXT", "A7R3EXT\\DEXP_IDX.TXT",
                             (const uint8_t *)newdata,
                             (unsigned)strlen(newdata)) == (int)strlen(newdata));
    CHECK(fb->len == strlen(newdata));
    CHECK(memcmp(fb->data, newdata, strlen(newdata)) == 0);
    CHECK(fc->len == strlen(oldc));
    CHECK(memcmp(fc->data, oldc, strlen(oldc)) == 0);
    CHECK(g_fsync_calls == 1);
    CHECK(b->mkdir_calls == 1);
    CHECK(c->open_calls == 0);
    check_balanced();

    /* Existing file on a read-only first card must fall through to a
     * writable second card without corrupting the first. */
    mock_reset();
    b = mock_add_drive('B', 'B', "/dev/mmcblk0", 0u, 0);
    c = mock_add_drive('C', 'C', "/dev/mmcblk1", 0u, 1);
    mock_add_dir(c, "A7R3EXT");
    mock_add_file(b, "A7R3EXT\\DEXP_IDX.TXT", oldb, (unsigned)strlen(oldb));
    fc = mock_add_file(c, "A7R3EXT\\DEXP_IDX.TXT", oldc, (unsigned)strlen(oldc));
    CHECK(a7r3_sd_file_write("A7R3EXT", "A7R3EXT\\DEXP_IDX.TXT",
                             (const uint8_t *)newdata,
                             (unsigned)strlen(newdata)) == (int)strlen(newdata));
    CHECK(fc->len == strlen(newdata));
    CHECK(memcmp(fc->data, newdata, strlen(newdata)) == 0);
    check_balanced();
}

static void test_anchor_and_first_writable(void)
{
    struct mock_drive *nf, *b, *c, *d;
    const char *payload = "anchor-target-payload";
    struct mock_file *f;

    mock_reset();
    b = mock_add_drive('B', 'B', "/dev/mmcblk0", 0u, 1);
    c = mock_add_drive('C', 'C', "/dev/mmcblk1", 0u, 1);
    mock_add_dir(b, "A7R3EXT");
    mock_add_dir(c, "A7R3EXT");
    mock_add_file(c, "A7R3EXT\\DUALHUD.BIN", "anchor", 6u);
    a7r3_sd_file_bind_ops(&g_mock_ops);

    CHECK(a7r3_sd_file_write("A7R3EXT", "A7R3EXT\\NEW_IDX.TXT",
                             (const uint8_t *)payload,
                             (unsigned)strlen(payload)) == (int)strlen(payload));
    CHECK(mock_find_file(b, "A7R3EXT\\NEW_IDX.TXT") == NULL);
    f = mock_find_file(c, "A7R3EXT\\NEW_IDX.TXT");
    CHECK(f != NULL);
    if (f) {
        CHECK(f->len == strlen(payload));
        CHECK(memcmp(f->data, payload, strlen(payload)) == 0);
    }
    check_balanced();

    /* Never write the internal nflash; skip a read-only card; pick the first
     * writable SD. */
    mock_reset();
    nf = mock_add_drive('A', 'A', "/dev/nflash", 0u, 1);
    b = mock_add_drive('B', 'B', "/dev/mmcblk0", 0u, 0);
    c = mock_add_drive('C', 'C', "/dev/mmcblk1", 0u, 1);
    d = mock_add_drive('D', 'D', "/dev/mmcblk2", 0u, 1);
    mock_add_dir(nf, "A7R3EXT");
    mock_add_dir(b, "A7R3EXT");
    mock_add_dir(c, "A7R3EXT");
    mock_add_dir(d, "A7R3EXT");
    CHECK(a7r3_sd_file_write("A7R3EXT", "A7R3EXT\\FIRST.TXT",
                             (const uint8_t *)payload,
                             (unsigned)strlen(payload)) == (int)strlen(payload));
    CHECK(nf->open_calls == 0);
    CHECK(nf->nfiles == 0);
    CHECK(mock_find_file(b, "A7R3EXT\\FIRST.TXT") == NULL);
    CHECK(mock_find_file(c, "A7R3EXT\\FIRST.TXT") != NULL);
    CHECK(mock_find_file(d, "A7R3EXT\\FIRST.TXT") == NULL);
    check_balanced();
}

static void test_write_failures(void)
{
    struct mock_drive *b, *c;
    uint8_t payload[10];
    unsigned i;

    mock_reset();
    memset(payload, 0x5a, sizeof(payload));
    b = mock_add_drive('B', 'B', "/dev/mmcblk0", 0u, 0);
    c = mock_add_drive('C', 'C', "/dev/mmcblk1", 0u, 1);
    mock_add_dir(c, "A7R3EXT");
    a7r3_sd_file_bind_ops(&g_mock_ops);

    /* No writable card -> fail closed and balanced. */
    CHECK(a7r3_sd_file_write_on_drive('B', "A7R3EXT", "A7R3EXT\\X.TXT",
                                      payload, sizeof(payload)) == -1);
    CHECK(b->nfiles == 0);
    check_balanced();

    /* Short write must return failure, still fsync/close/unlock. */
    g_write_limit = 4;
    CHECK(a7r3_sd_file_write_on_drive('C', "A7R3EXT", "A7R3EXT\\SHORT.TXT",
                                      payload, sizeof(payload)) == -1);
    CHECK(g_fsync_calls == 1);
    CHECK(mock_find_file(c, "A7R3EXT\\SHORT.TXT") != NULL);
    CHECK(mock_find_file(c, "A7R3EXT\\SHORT.TXT")->len == 4u);
    g_write_limit = -1;
    check_balanced();

    /* Missing directory + mkdir failure -> fopen fails, no file. */
    g_fail_mkdir = 1;
    CHECK(a7r3_sd_file_write_on_drive('C', "DCIM", "DCIM\\NOPE.JPG",
                                      payload, sizeof(payload)) == -1);
    CHECK(mock_find_file(c, "DCIM\\NOPE.JPG") == NULL);
    g_fail_mkdir = 0;
    check_balanced();

    /* Bad directory mismatch must not create anything. */
    for (i = 0u; i < sizeof(payload); i++)
        payload[i] = (uint8_t)i;
    CHECK(a7r3_sd_file_write_on_drive('C', "DCIM", "A7R3EXT\\BAD.TXT",
                                      payload, sizeof(payload)) == -1);
    check_balanced();
}

static void test_streams_prfile(void)
{
    struct mock_drive *b;
    struct a7r3_sd_stream s;
    uint8_t out[64];
    const char *payload = "stream-jpeg-payload-0123456789";
    struct mock_file *f;
    int n;

    mock_reset();
    b = mock_add_drive('B', 'E', "/dev/mmcblk0", 0u, 1);
    mock_add_dir(b, "A7R3EXT");
    mock_add_dir(b, "DCIM\\100MSDCF");
    a7r3_sd_file_bind_ops(&g_mock_ops);

    memset(&s, 0, sizeof(s));
    CHECK(a7r3_sd_stream_open_write(&s, 'B', "E:\\A7R3EXT\\STREAM.JPG",
                                    "A7R3EXT") == 0);
    CHECK(s.open && s.fp && !s.is_tntfs && s.writable);
    CHECK(b->lock_count == 1);
    CHECK(strcmp(g_last_mode, "w") == 0);
    CHECK(strcmp(g_last_path, "E:\\A7R3EXT\\STREAM.JPG") == 0);
    CHECK(a7r3_sd_stream_write(&s, (const uint8_t *)payload, 10u) == 10);
    CHECK(a7r3_sd_stream_write(&s, (const uint8_t *)payload + 10u,
                               (uint32_t)strlen(payload) - 10u) ==
          (int)strlen(payload) - 10);
    a7r3_sd_stream_close(&s);
    CHECK(b->lock_count == 0);
    a7r3_sd_stream_close(&s); /* idempotent */
    check_balanced();

    f = mock_find_file(b, "A7R3EXT\\STREAM.JPG");
    CHECK(f != NULL);
    if (f) {
        CHECK(f->len == strlen(payload));
        CHECK(memcmp(f->data, payload, strlen(payload)) == 0);
    }
    CHECK(g_fsync_calls == 1);

    /* Reopen for read; read in chunks; seek; verify mode and lock balance. */
    memset(&s, 0, sizeof(s));
    CHECK(a7r3_sd_stream_open_read(&s, 'B', "E:\\A7R3EXT\\STREAM.JPG") == 0);
    CHECK(s.open && s.fp && !s.is_tntfs && !s.writable);
    CHECK(strcmp(g_last_mode, "r") == 0);
    CHECK(b->lock_count == 1);
    memset(out, 0, sizeof(out));
    n = a7r3_sd_stream_read(&s, out, 5u);
    CHECK(n == 5);
    CHECK(memcmp(out, payload, 5u) == 0);
    CHECK(a7r3_sd_stream_seek(&s, 5u) == 0);
    n = a7r3_sd_stream_read(&s, out + 5u, sizeof(out) - 5u);
    CHECK(n == (int)strlen(payload) - 5);
    CHECK(memcmp(out, payload, strlen(payload)) == 0);
    CHECK(a7r3_sd_stream_read(&s, out, 8u) == 0); /* EOF */
    a7r3_sd_stream_close(&s);
    CHECK(b->lock_count == 0);
    check_balanced();

    /* Wrong drive hint / path prefix must fail without leaking a lock. */
    CHECK(a7r3_sd_stream_open_read(&s, 'C', "E:\\A7R3EXT\\STREAM.JPG") == -1);
    CHECK(a7r3_sd_stream_open_read(&s, 'B', "C:\\A7R3EXT\\STREAM.JPG") == -1);
    CHECK(a7r3_sd_stream_open_read(&s, 'B', "E:\\..\\X") == -1);
    CHECK(a7r3_sd_stream_open_read(&s, 'B', "E:\\A7R3EXT\\NOPE.JPG") == -1);
    CHECK(a7r3_sd_stream_open_write(&s, 'B', "E:\\A7R3EXT\\X.JPG", "DCIM") == -1);
    CHECK(b->lock_count == 0);
    check_balanced();
}

static void test_tntfs_paths(void)
{
    struct mock_drive *d;
    struct a7r3_sd_stream s;
    uint8_t out[32];
    const char *payload = "tntfs-index";
    struct mock_file *f;

    mock_reset();
    d = mock_add_drive('D', 'D', "/dev/mmcblk0", 0x10u, 1);
    mock_add_dir(d, "A7R3EXT");
    mock_add_dir(d, "DCIM\\100MSDCF");
    a7r3_sd_file_bind_ops(&g_mock_ops);

    CHECK(a7r3_sd_file_write("A7R3EXT", "A7R3EXT\\DEXP_IDX.TXT",
                             (const uint8_t *)payload,
                             (unsigned)strlen(payload)) == (int)strlen(payload));
    CHECK(strcmp(g_last_mode, "w+") == 0);
    CHECK(strcmp(g_last_path, "D:\\A7R3EXT\\DEXP_IDX.TXT") == 0);
    check_balanced();

    memset(out, 0, sizeof(out));
    CHECK(a7r3_sd_file_read("A7R3EXT\\DEXP_IDX.TXT", out, sizeof(out)) ==
          (int)strlen(payload));
    CHECK(strcmp(g_last_mode, "rb") == 0);
    CHECK(memcmp(out, payload, strlen(payload)) == 0);
    check_balanced();

    memset(&s, 0, sizeof(s));
    CHECK(a7r3_sd_stream_open_write(&s, 'D', "D:\\DCIM\\100MSDCF\\DXP_0001.JPG",
                                    NULL) == 0);
    CHECK(s.open && s.is_tntfs && s.writable);
    CHECK(strcmp(g_last_mode, "w+") == 0);
    CHECK(a7r3_sd_stream_write(&s, (const uint8_t *)"abc", 3u) == 3);
    a7r3_sd_stream_close(&s);
    CHECK(d->lock_count == 0);
    f = mock_find_file(d, "DCIM\\100MSDCF\\DXP_0001.JPG");
    CHECK(f != NULL && f->len == 3u);
    check_balanced();

    memset(&s, 0, sizeof(s));
    CHECK(a7r3_sd_stream_open_read(&s, 'D', "D:\\DCIM\\100MSDCF\\DXP_0001.JPG") == 0);
    CHECK(s.is_tntfs && !s.writable);
    CHECK(strcmp(g_last_mode, "rb") == 0);
    memset(out, 0, sizeof(out));
    CHECK(a7r3_sd_stream_read(&s, out, sizeof(out)) == 3);
    CHECK(memcmp(out, "abc", 3u) == 0);
    a7r3_sd_stream_close(&s);
    CHECK(d->lock_count == 0);
    check_balanced();
}

int main(void)
{
    test_unbound_and_paths();
    test_read_selection_and_guard();
    test_write_existing_card_and_fallback();
    test_anchor_and_first_writable();
    test_write_failures();
    test_streams_prfile();
    test_tntfs_paths();
    a7r3_sd_file_shutdown();
    CHECK(!a7r3_sd_file_ready());
    printf("sd_file_host checks=%d fails=%d\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
