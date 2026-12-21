/*
 *  NebulaOS Filesystem
 *
 *  A thin layer over the FAT32 driver (drivers/disk/fatfs.c): real folders,
 *  long names, files up to what FAT32 allows. Nothing is kept in RAM except
 *  a few open-file slots. With no disk attached a small FAT32 image in
 *  memory is used instead, so the rest of the system does not care.
 *
 *  Disks written by older NebulaOS builds (/NEBULA.DAT, formats NBLAFS01/02/03)
 *  are imported once into real files and the old image is kept as
 *  /NEBULA.OLD.
 */

#include "../include/fs.h"
#include "../include/string.h"
#include "../include/disk_fs.h"
#include "../include/fatfs.h"

#define S_IRWXU     00700
#define S_IRUSR     00400
#define S_IWUSR     00200
#define S_IRGRP     00040
#define S_IROTH     00004
#define S_IXGRP     00010
#define S_IXOTH     00001
#define S_IWGRP     00020
#define S_IWOTH     00002

static int g_on_disk;
static int g_last_ok = 1;

int fs_disk_save_ok(void)
{
    return g_on_disk && g_last_ok;
}

int fs_on_disk(void)
{
    return g_on_disk;
}

static int done(int rc)
{
    g_last_ok = rc >= 0;
    return rc < 0 ? -1 : 0;
}

/* names must fit fs_dirent_t, or they could be created but never listed */
static int leaf_ok(const char *path)
{
    const char *leaf = path, *p;
    size_t n = 0;
    if (!path || !*path)
        return 0;
    for (p = path; *p; ++p)
        if (*p == '/' && p[1])
            leaf = p + 1;
    while (leaf[n] && leaf[n] != '/')
        ++n;
    return n > 0 && n < FS_NAME_MAX;
}

/* ============================================================
   stat / readdir
   ============================================================ */
int fs_stat(const char *path, fs_stat_t *st)
{
    fatfs_info_t info;
    if (!path || !st || fatfs_stat(path, &info) < 0)
        return -1;
    if (info.is_dir)
        st->st_mode = S_IFDIR | S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH;
    else
        st->st_mode = S_IFREG | S_IRUSR | ((info.attr & 1) ? 0 : S_IWUSR) |
                      S_IRGRP | S_IROTH;
    st->st_size = info.size;
    st->st_ino = info.cluster ? info.cluster : 1u;
    st->st_nlink = 1;
    st->st_uid = 0;
    st->st_gid = 0;
    return 0;
}

typedef struct {
    fs_dirent_t *out;
    int count, max;
    uint32_t skip;
    int more;
} list_ctx_t;

static int list_cb(const char *name, const fatfs_info_t *info, void *vctx)
{
    list_ctx_t *c = (list_ctx_t *)vctx;
    fs_dirent_t *e;
    size_t n = strlen(name);

    if (n >= FS_NAME_MAX)
        return 0;                       /* cannot be shown, skip */
    if (c->skip) {
        --c->skip;
        return 0;
    }
    if (c->count >= c->max) {
        c->more = 1;
        return 1;
    }
    e = &c->out[c->count++];
    memcpy(e->name, name, n + 1);
    e->inode = info->cluster ? info->cluster : 0x80000000u + (uint32_t)c->count;
    e->type = info->is_dir ? FS_TYPE_DIR : FS_TYPE_FILE;
    e->size = info->size;
    return 0;
}

/* entries after the first `skip`, without "." and "..". *more says if the
 * folder holds more than what fit. Returns the number stored, or -1. */
int fs_readdir_from(const char *path, uint32_t skip, fs_dirent_t *entries,
                    int max_entries, int *more)
{
    list_ctx_t ctx;
    fatfs_info_t info;
    if (!path || !entries || max_entries < 1 || fatfs_stat(path, &info) < 0 ||
        !info.is_dir)
        return -1;
    ctx.out = entries; ctx.count = 0; ctx.max = max_entries;
    ctx.skip = skip; ctx.more = 0;
    if (fatfs_foreach(path, list_cb, &ctx) < 0)
        return -1;
    if (more)
        *more = ctx.more;
    return ctx.count;
}

int fs_readdir(const char *path, fs_dirent_t *entries, int max_entries)
{
    int n;
    fatfs_info_t info;

    if (!path || !entries || max_entries < 2 || fatfs_stat(path, &info) < 0 ||
        !info.is_dir)
        return -1;
    strcpy(entries[0].name, ".");
    entries[0].inode = info.cluster ? info.cluster : 1u;
    entries[0].type = FS_TYPE_DIR;
    entries[0].size = 0;
    strcpy(entries[1].name, "..");
    entries[1].inode = 1u;
    entries[1].type = FS_TYPE_DIR;
    entries[1].size = 0;
    n = fs_readdir_from(path, 0, entries + 2, max_entries - 2, 0);
    return n < 0 ? -1 : n + 2;
}

/* ============================================================
   open / read
   ============================================================ */
#define FD_SLOTS 16
static struct { fatfs_file_t f; uint32_t pos; int used; } g_fd[FD_SLOTS];
static int g_fd_next;

/* Old callers never close, so the oldest slot is reused when all are taken. */
int fs_open(const char *path)
{
    int slot = -1, i;
    if (!path)
        return -1;
    for (i = 0; i < FD_SLOTS; ++i)
        if (!g_fd[i].used) {
            slot = i;
            break;
        }
    if (slot < 0) {
        slot = g_fd_next;
        g_fd_next = (g_fd_next + 1) % FD_SLOTS;
    }
    if (fatfs_open(path, &g_fd[slot].f) < 0) {
        g_fd[slot].used = 0;
        return -1;
    }
    g_fd[slot].pos = 0;
    g_fd[slot].used = 1;
    return slot + 1;
}

int fs_close(int fd)
{
    if (fd < 1 || fd > FD_SLOTS)
        return -1;
    g_fd[fd - 1].used = 0;
    return 0;
}

int fs_read(int fd, char *buf, int count)
{
    int n;
    if (fd < 1 || fd > FD_SLOTS || !g_fd[fd - 1].used || !buf || count < 0)
        return -1;
    n = fatfs_read(&g_fd[fd - 1].f, g_fd[fd - 1].pos, buf, count);
    if (n < 0)
        return -1;
    g_fd[fd - 1].pos += (uint32_t)n;
    return n;
}

int fs_seek(int fd, uint32_t offset)
{
    if (fd < 1 || fd > FD_SLOTS || !g_fd[fd - 1].used)
        return -1;
    g_fd[fd - 1].pos = offset;
    return 0;
}

/* ============================================================
   create / write / delete / rename
   ============================================================ */
int fs_mkdir(const char *path)
{
    if (!leaf_ok(path))
        return -1;
    return done(fatfs_mkdir(path));
}

int fs_write_data(const char *path, const void *data, int length)
{
    if (!path || (!data && length) || length < 0 || !leaf_ok(path))
        return -1;
    return done(fatfs_put(path, data, length));
}

int fs_create_data(const char *path, const void *data, int length)
{
    fatfs_info_t info;
    if (!path || (!data && length) || length < 0 || !leaf_ok(path))
        return -1;
    if (fatfs_stat(path, &info) == 0)
        return -1;
    return done(fatfs_put(path, data, length));
}

int fs_create(const char *path, const char *content)
{
    return fs_create_data(path, content ? content : "",
                          content ? (int)strlen(content) : 0);
}

int fs_write(const char *path, const char *content)
{
    if (!content)
        return -1;
    return fs_write_data(path, content, (int)strlen(content));
}

/* copy in 4 KB pieces; a half-written copy is removed again */
int fs_copy_file(const char *from, const char *to)
{
    static uint8_t piece[32768];
    fatfs_file_t src, dst;
    fatfs_info_t info;
    uint32_t off = 0;
    int rc;

    if (!from || !to || !leaf_ok(to) || fatfs_open(from, &src) < 0)
        return -1;
    if (fatfs_stat(to, &info) == 0)
        return -1;
    if ((rc = fatfs_create(to, &dst)) < 0)
        return done(rc);
    while (off < src.size) {
        int n = fatfs_read(&src, off, piece, (int)sizeof(piece));
        if (n <= 0 || fatfs_write(&dst, off, piece, n) != n) {
            (void)fatfs_remove(to);
            return done(FATFS_EIO);
        }
        off += (uint32_t)n;
    }
    return done(0);
}

int fs_delete(const char *path)
{
    if (!path || strcmp(path, "/") == 0)
        return -1;
    return done(fatfs_remove(path));
}

int fs_rename(const char *old_path, const char *new_path)
{
    if (!old_path || !new_path || !leaf_ok(new_path))
        return -1;
    return done(fatfs_rename(old_path, new_path));
}

int fs_chmod(const char *path, uint32_t mode)
{
    if (!path)
        return -1;
    /* FAT only knows "read-only" */
    return done(fatfs_set_readonly(path, !(mode & (S_IWUSR | S_IWGRP | S_IWOTH))));
}

int fs_chown(const char *path, uint32_t uid, uint32_t gid)
{
    fatfs_info_t info;
    (void)uid; (void)gid;
    return (path && fatfs_stat(path, &info) == 0) ? 0 : -1;
}

/* ============================================================
   Import of the old single-file image
   ============================================================ */
#define IMP_MAX     256
#define IMP_CONTENT 4096

typedef struct {
    char     name[FS_NAME_MAX];
    uint16_t mode;
    uint32_t size, inode, parent, off;
} imp_t;

static imp_t g_imp[IMP_MAX];
static int g_imp_n;
static uint8_t g_chunk[512];
static uint8_t g_content[IMP_CONTENT];

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int rd_at(fatfs_file_t *f, uint32_t off, void *buf, int n)
{
    return fatfs_read(f, off, buf, n) == n;
}

/* FNV-1a over [off, off+len), then mixed with next_inode */
static int checksum_ok(fatfs_file_t *f, uint32_t off, uint32_t len,
                       uint32_t next_inode, uint32_t expect)
{
    uint32_t h = 2166136261u, i;
    while (len) {
        uint32_t n = len > sizeof(g_chunk) ? (uint32_t)sizeof(g_chunk) : len;
        if (!rd_at(f, off, g_chunk, (int)n))
            return 0;
        for (i = 0; i < n; ++i)
            h = (h ^ g_chunk[i]) * 16777619u;
        off += n; len -= n;
    }
    h = (h ^ next_inode) * 16777619u;
    return h == expect;
}

static void imp_fill(imp_t *r, const uint8_t *rec, uint32_t size_off,
                     uint32_t content_off)
{
    size_t n = 0;
    while (n < FS_NAME_MAX - 1 && rec[n])
        ++n;
    memcpy(r->name, rec, n);
    r->name[n] = 0;
    r->mode = (uint16_t)(rec[64] | (rec[65] << 8));
    r->size = rd32(rec + size_off);
    r->inode = rd32(rec + size_off + 4);
    r->parent = rd32(rec + size_off + 8);
    r->off = content_off;
}

/* 1 = loaded into g_imp, 0 = not an image we know */
static int imp_parse(fatfs_file_t *f)
{
    uint8_t h[32];
    static uint8_t rec[96];
    uint32_t count, next, i, pos;

    g_imp_n = 0;
    if (f->size < 24 || !rd_at(f, 0, h, 24))
        return 0;
    next = rd32(h + 12);

    if (memcmp(h, "NBLAFS03", 8) == 0 && f->size >= 28) {
        uint32_t plen;
        if (!rd_at(f, 0, h, 28))
            return 0;
        count = rd32(h + 16); plen = rd32(h + 20);
        if (rd32(h + 8) != 3 || count < 1 || count > IMP_MAX ||
            f->size != 28u + plen ||
            !checksum_ok(f, 28, plen, next, rd32(h + 24)))
            return 0;
        pos = 28;
        for (i = 0; i < count; ++i) {
            imp_t *r = &g_imp[g_imp_n];
            if (pos + 86u > f->size || !rd_at(f, pos, rec, 86))
                return 0;
            imp_fill(r, rec, 66, pos + 86u);
            if (r->size > IMP_CONTENT || pos + 86u + r->size > f->size)
                return 0;
            pos += 86u + r->size;
            ++g_imp_n;
        }
        return pos == f->size;
    }
    if (memcmp(h, "NBLAFS02", 8) == 0) {
        count = rd32(h + 16);
        if (rd32(h + 8) != 2 || count < 1 || count > 128 ||
            f->size != 24u + count * 1116u ||
            !checksum_ok(f, 24, count * 1116u, next, rd32(h + 20)))
            return 0;
        for (i = 0; i < count; ++i) {
            uint32_t base = 24u + i * 1116u;
            uint8_t used;
            if (!rd_at(f, base, rec, 88) || !rd_at(f, base + 1112u, &used, 1))
                return 0;
            if (!used)
                continue;
            imp_fill(&g_imp[g_imp_n], rec, 68, base + 88u);
            if (g_imp[g_imp_n].size > 1024)
                return 0;
            ++g_imp_n;
        }
        return 1;
    }
    if (memcmp(h, "NBLAFS01", 8) == 0) {
        if (rd32(h + 8) != 1 || f->size != 20u + 64u * 1116u ||
            !checksum_ok(f, 20, 64u * 1116u, next, rd32(h + 16)))
            return 0;
        for (i = 0; i < 64; ++i) {
            uint32_t base = 20u + i * 1116u;
            uint8_t used;
            if (!rd_at(f, base, rec, 88) || !rd_at(f, base + 1112u, &used, 1))
                return 0;
            if (!used)
                continue;
            imp_fill(&g_imp[g_imp_n], rec, 68, base + 88u);
            if (g_imp[g_imp_n].size > 1024)
                return 0;
            ++g_imp_n;
        }
        return 1;
    }
    return 0;
}

static int imp_index(uint32_t inode)
{
    int i;
    for (i = 0; i < g_imp_n; ++i)
        if (g_imp[i].inode == inode)
            return i;
    return -1;
}

/* the old names allowed some characters FAT does not */
static void imp_clean(char *n)
{
    size_t i, len = strlen(n);
    for (i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)n[i];
        if (c < 0x20 || c == '\\' || c == '/' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
            n[i] = '_';
    }
    while (len && (n[len - 1] == ' ' || n[len - 1] == '.'))
        n[--len] = '_';
    if (!len)
        strcpy(n, "unnamed");
}

/* depth of entry i below the root, 0 when the parent chain is broken */
static int imp_depth(int i)
{
    int depth = 0;
    while (g_imp[i].inode != 1) {
        i = imp_index(g_imp[i].parent);
        if (i < 0 || ++depth > 32)
            return 0;
    }
    return depth;
}

/* "/a/b/c" for entry i; 0 when the parent chain is broken */
static int imp_path(int i, char *out, size_t cap)
{
    int chain[34], depth = 0, k;
    size_t used = 0;
    while (g_imp[i].inode != 1) {
        int p;
        if (depth >= 32)
            return 0;
        chain[depth++] = i;
        p = imp_index(g_imp[i].parent);
        if (p < 0)
            return 0;
        i = p;
    }
    out[0] = 0;
    for (k = depth - 1; k >= 0; --k) {
        char name[FS_NAME_MAX];
        size_t n;
        strcpy(name, g_imp[chain[k]].name);
        imp_clean(name);
        n = strlen(name);
        if (used + n + 2 > cap)
            return 0;
        out[used++] = '/';
        memcpy(out + used, name, n + 1);
        used += n;
    }
    return depth > 0;
}

static void import_legacy(void)
{
    fatfs_file_t f;
    char path[256];
    int i, d, ok = 1;

    if (fatfs_open("/NEBULA.DAT", &f) < 0 || !imp_parse(&f) || g_imp_n < 1)
        return;
    /* folders first, shallowest first */
    for (d = 1; d <= 32; ++d)
        for (i = 0; i < g_imp_n; ++i) {
            if (!(g_imp[i].mode & S_IFDIR) || g_imp[i].inode == 1 ||
                imp_depth(i) != d || !imp_path(i, path, sizeof(path)))
                continue;
            if (fatfs_mkdir(path) < 0) {
                fatfs_info_t info;
                if (fatfs_stat(path, &info) < 0 || !info.is_dir)
                    ok = 0;
            }
        }
    for (i = 0; i < g_imp_n && ok; ++i) {
        fatfs_info_t info;
        if ((g_imp[i].mode & S_IFDIR) || g_imp[i].inode == 1 ||
            !imp_path(i, path, sizeof(path)))
            continue;
        if (fatfs_stat(path, &info) == 0)
            continue;                   /* already there: keep what is on disk */
        if (g_imp[i].size &&
            !rd_at(&f, g_imp[i].off, g_content, (int)g_imp[i].size)) {
            ok = 0;
            break;
        }
        if (fatfs_put(path, g_content, (int)g_imp[i].size) < 0)
            ok = 0;
    }
    if (!ok)
        return;                         /* leave NEBULA.DAT, try again next boot */
    {
        static const char *names[] = {"/NEBULA.OLD", "/NEBULA.OL1", "/NEBULA.OL2",
                                      "/NEBULA.OL3", "/NEBULA.OL4"};
        for (i = 0; i < 5; ++i)
            if (fatfs_rename("/NEBULA.DAT", names[i]) == 0)
                break;
    }
}

/* ============================================================
   init
   ============================================================ */
static void ensure_dir(const char *path)
{
    fs_stat_t st;
    if (fs_stat(path, &st) < 0)
        (void)fs_mkdir(path);
}

static void ensure_system_directories(void)
{
    fs_stat_t st;
    ensure_dir("/system");
    if (fs_stat("/system", &st) < 0 || (st.st_mode & S_IFMT) != S_IFDIR)
        return;
    ensure_dir("/system/icons");
    ensure_dir("/system/wallpapers");
    ensure_dir("/system/fonts");
    ensure_dir("/system/themes");
}

int fs_init(void)
{
    fs_stat_t st;
    int i;

    for (i = 0; i < FD_SLOTS; ++i)
        g_fd[i].used = 0;
    g_on_disk = 0;
    if (disk_fs_is_ready() && fatfs_init() == 0) {
        g_on_disk = 1;
        import_legacy();
    } else {
        fatfs_init_ram();
    }
    ensure_dir("/bin");
    ensure_dir("/etc");
    ensure_dir("/home");
    if (fs_stat("/etc/hostname", &st) < 0)
        (void)fs_create("/etc/hostname", "nebula-os.local\n");
    ensure_system_directories();
    g_last_ok = 1;
    return 0;
}
