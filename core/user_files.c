/*
 *  NebulaOS per-process file table (step 6) - see include/user_files.h
 */
#include "user_files.h"
#include "user_console.h"
#include "process.h"
#include "fs.h"
#include "fatfs.h"
#include "string.h"

#define S_IFMT_MASK 0170000
#define S_IFREG_VAL 0100000

typedef struct {
    uint8_t  used;
    uint32_t pos;
    uint32_t flags;
    char     path[UFILE_PATH_MAX];
} ufile_t;

static ufile_t g_ufiles[MAX_PROCESSES][UFILE_MAX];
static char g_cwd[MAX_PROCESSES][UFILE_PATH_MAX];   /* "" means "/" */

static ufile_t *ufile_get(int slot, int fd)
{
    int idx = fd - UFILE_FIRST_FD;

    if (slot < 0 || slot >= MAX_PROCESSES || idx < 0 || idx >= UFILE_MAX)
        return NULL;
    return g_ufiles[slot][idx].used ? &g_ufiles[slot][idx] : NULL;
}

void ufile_clear(int slot)
{
    if (slot >= 0 && slot < MAX_PROCESSES)
        memset(g_ufiles[slot], 0, sizeof(g_ufiles[slot]));
    if (slot >= 0 && slot < MAX_PROCESSES)
        g_cwd[slot][0] = '\0';
    uconsole_clear(slot);          /* per-process state is reset together */
}

void ufile_clone(int from_slot, int to_slot)
{
    if (from_slot < 0 || from_slot >= MAX_PROCESSES ||
        to_slot < 0 || to_slot >= MAX_PROCESSES)
        return;
    memcpy(g_ufiles[to_slot], g_ufiles[from_slot], sizeof(g_ufiles[to_slot]));
    memcpy(g_cwd[to_slot], g_cwd[from_slot], sizeof(g_cwd[to_slot]));
    uconsole_clone(from_slot, to_slot);
}

/* FAT stores no owners, so the rule lives here: ring-3 programs may only read
 * below these folders. "." and ".." style components are refused so a path
 * cannot climb out of them; FAT also treats '\\' oddly, so it is refused too. */
static int ufile_allowed(const char *path)
{
    static const char *const roots[] = { "/home/", "/tmp/" };
    const char *p;
    uint32_t i, k;
    int only_dots = 1, length = 0;

    for (p = path + 1; ; ++p) {
        if (*p == '/' || *p == '\0') {
            if (length == 0 || only_dots)
                return 0;                  /* empty, ".", ".." and friends */
            if (*p == '\0')
                break;
            only_dots = 1;
            length = 0;
            continue;
        }
        if (*p == '\\')
            return 0;
        if (*p != '.' && *p != ' ')
            only_dots = 0;
        ++length;
    }
    for (i = 0; i < sizeof(roots) / sizeof(roots[0]); ++i) {
        for (k = 0; roots[i][k] && path[k] == roots[i][k]; ++k)
            ;
        if (!roots[i][k])
            return 1;
    }
    return 0;
}

static int path_ok(const char *path)
{
    return path && path[0] == '/' && strlen(path) < UFILE_PATH_MAX &&
           ufile_allowed(path);
}

/* /home and /tmp themselves may be looked at, but not changed */
static int look_ok(const char *path)
{
    return path && (!strcmp(path, "/home") || !strcmp(path, "/tmp") ||
                    path_ok(path));
}

/* 1 = folder, 0 = file, -1 = missing */
static int kind_of(const char *path)
{
    fs_stat_t st;
    if (fs_stat(path, &st) < 0)
        return -1;
    return ((uint32_t)st.st_mode & S_IFMT_MASK) != S_IFREG_VAL;
}

int ufile_open(int slot, const char *path, uint32_t flags)
{
    int i, kind;

    if (slot < 0 || slot >= MAX_PROCESSES || !path_ok(path) ||
        (flags & UFILE_O_ACCMODE) == UFILE_O_ACCMODE)
        return -1;
    if ((flags & (UFILE_O_CREAT | UFILE_O_TRUNC | UFILE_O_APPEND)) &&
        !(flags & UFILE_O_ACCMODE))
        return -1;                 /* these need write access */

    for (i = 0; i < UFILE_MAX && g_ufiles[slot][i].used; i++)
        ;
    if (i == UFILE_MAX)
        return -1;                 /* table full: do not touch the disk */

    kind = kind_of(path);
    if (kind == 1 || (kind < 0 && !(flags & UFILE_O_CREAT)))
        return -1;
    if (kind < 0 && fs_create_data(path, "", 0) < 0)
        return -1;
    if (kind == 0 && (flags & UFILE_O_TRUNC) && fs_write_data(path, "", 0) < 0)
        return -1;

    g_ufiles[slot][i].used = 1;
    g_ufiles[slot][i].pos = 0;
    g_ufiles[slot][i].flags = flags;
    memcpy(g_ufiles[slot][i].path, path, strlen(path) + 1);
    return UFILE_FIRST_FD + i;
}

int ufile_write(int slot, int fd, const void *buf, uint32_t count)
{
    ufile_t *f = ufile_get(slot, fd);
    fatfs_file_t file;
    int n;

    if (!f || !buf || !(f->flags & UFILE_O_ACCMODE) || count > 0x7FFFFFFu)
        return -1;
    if (fatfs_open(f->path, &file) < 0)
        return -1;
    if (f->flags & UFILE_O_APPEND)
        f->pos = file.size;
    n = fatfs_write(&file, f->pos, buf, (int)count);   /* fails past the end */
    if (n < 0)
        return -1;
    f->pos += (uint32_t)n;
    return n;
}

int ufile_unlink(const char *path)
{
    return path_ok(path) && kind_of(path) == 0 ? fs_delete(path) : -1;
}

int ufile_rmdir(const char *path)
{
    return path_ok(path) && kind_of(path) == 1 ? fs_delete(path) : -1;
}

int ufile_mkdir(const char *path)
{
    return path_ok(path) ? fs_mkdir(path) : -1;
}

int ufile_rename(const char *from, const char *to)
{
    return path_ok(from) && path_ok(to) ? fs_rename(from, to) : -1;
}

int ufile_stat(const char *path, ufile_stat_t *out)
{
    fs_stat_t st;
    if (!look_ok(path) || fs_stat(path, &st) < 0)
        return -1;
    out->size = st.st_size;
    out->is_dir = ((uint32_t)st.st_mode & S_IFMT_MASK) != S_IFREG_VAL;
    return 0;
}

int ufile_readdir(const char *path, uint32_t index, ufile_dirent_t *out)
{
    static fs_dirent_t entry;
    int n, more;

    if (!look_ok(path))
        return -1;
    n = fs_readdir_from(path, index, &entry, 1, &more);
    if (n <= 0)
        return n;
    memset(out, 0, sizeof(*out));
    memcpy(out->name, entry.name, sizeof(out->name) - 1);
    out->size = entry.size;
    out->is_dir = entry.type == FS_TYPE_DIR;
    return 1;
}

int ufile_read(int slot, int fd, void *buf, uint32_t count)
{
    ufile_t *f = ufile_get(slot, fd);
    int kfd, n;

    if (!f || !buf)
        return -1;
    if (count == 0)
        return 0;
    if (count > 0x7FFFFFFu)
        count = 0x7FFFFFFu;

    kfd = fs_open(f->path);
    if (kfd < 0)
        return -1;
    if (fs_seek(kfd, f->pos) < 0) {
        fs_close(kfd);
        return -1;
    }
    n = fs_read(kfd, (char *)buf, (int)count);
    fs_close(kfd);
    if (n < 0)
        return -1;
    f->pos += (uint32_t)n;
    return n;
}

int ufile_lseek(int slot, int fd, int offset, int whence)
{
    ufile_t *f = ufile_get(slot, fd);
    uint32_t base, target, mag;
    fs_stat_t st;

    if (!f)
        return -1;
    if (whence == 0) {
        base = 0;
    } else if (whence == 1) {
        base = f->pos;
    } else if (whence == 2) {
        if (fs_stat(f->path, &st) < 0)
            return -1;
        base = (uint32_t)st.st_size;
    } else {
        return -1;
    }
    if (offset < 0) {
        mag = (uint32_t)(-(offset + 1)) + 1u;       /* safe for INT_MIN */
        if (mag > base)
            return -1;
        target = base - mag;
    } else {
        target = base + (uint32_t)offset;
        if (target < base)
            return -1;                              /* wrapped */
    }
    if (target > 0x7FFFFFFFu)
        return -1;
    f->pos = target;
    return (int)target;
}

int ufile_close(int slot, int fd)
{
    ufile_t *f = ufile_get(slot, fd);

    if (!f)
        return -1;
    memset(f, 0, sizeof(*f));
    return 0;
}

const char *ufile_cwd(int slot)
{
    return slot >= 0 && slot < MAX_PROCESSES && g_cwd[slot][0] ? g_cwd[slot] : "/";
}

void ufile_set_cwd(int slot, const char *path)
{
    if (slot >= 0 && slot < MAX_PROCESSES && path && path[0] == '/' &&
        strlen(path) < UFILE_PATH_MAX)
        memcpy(g_cwd[slot], path, strlen(path) + 1);
}

int ufile_resolve(int slot, const char *path, char *out)
{
    const char *cwd = ufile_cwd(slot);
    uint32_t len, n;

    if (!path || !path[0])
        return -1;
    if (path[0] == '/') {
        n = strlen(path);
        if (n >= UFILE_PATH_MAX)
            return -1;
        memcpy(out, path, n + 1);
        return 0;
    }
    len = strlen(cwd);
    memcpy(out, cwd, len);
    if (len == 1)
        len = 0;                               /* "/": components add the slash */
    while (*path) {
        for (n = 0; path[n] && path[n] != '/'; n++)
            ;
        if (n == 2 && path[0] == '.' && path[1] == '.') {
            while (len && out[--len] != '/')
                ;
        } else if (n && !(n == 1 && path[0] == '.')) {
            if (len + 1 + n >= UFILE_PATH_MAX)
                return -1;
            out[len++] = '/';
            memcpy(out + len, path, n);
            len += n;
        }
        path += n;
        if (*path == '/')
            path++;
    }
    if (!len)
        out[len++] = '/';
    out[len] = '\0';
    return 0;
}

int ufile_chdir(int slot, const char *path)
{
    if (slot < 0 || slot >= MAX_PROCESSES || !look_ok(path) || kind_of(path) != 1)
        return -1;
    ufile_set_cwd(slot, path);
    return 0;
}
