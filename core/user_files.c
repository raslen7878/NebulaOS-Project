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

#define UFILE_FDS     (UFILE_FIRST_FD + UFILE_MAX)
#define OFILE_MAX     64          /* open files and pipe ends, whole system */
#define PIPE_MAX      8
#define PIPE_SIZE     4096u

/* One open file or pipe end. Descriptors copied by dup2() or fork() point to
 * the same one, so they share the position, as in POSIX. */
typedef struct {
    uint16_t refs;                /* 0 = free */
    uint8_t  kind;                /* UFILE_KIND_* */
    uint8_t  pipe;
    uint32_t pos;
    uint32_t flags;
    char     path[UFILE_PATH_MAX];
} ufile_t;

typedef struct {
    uint16_t readers, writers;    /* open ends; both 0 = free */
    uint32_t head, len;
    uint8_t  waiting[MAX_PROCESSES];
    char     data[PIPE_SIZE];
} upipe_t;

static ufile_t g_ofiles[OFILE_MAX];
static upipe_t g_pipes[PIPE_MAX];
static uint8_t g_fds[MAX_PROCESSES][UFILE_FDS];     /* index in g_ofiles + 1 */
static char    g_cwd[MAX_PROCESSES][UFILE_PATH_MAX];    /* "" means "/" */

static uint32_t irq_off(void)
{
    uint32_t f;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(f) :: "memory");
    return f;
}

static void irq_back(uint32_t f)
{
    __asm__ volatile("pushl %0; popfl" :: "r"(f) : "memory", "cc");
}

static ufile_t *ufile_get(int slot, int fd)
{
    if (slot < 0 || slot >= MAX_PROCESSES || fd < 0 || fd >= UFILE_FDS ||
        !g_fds[slot][fd])
        return NULL;
    return &g_ofiles[g_fds[slot][fd] - 1];
}

static void pipe_wake(upipe_t *p)
{
    int i;
    for (i = 0; i < MAX_PROCESSES; i++)
        if (p->waiting[i] && g_processes[i].state == PROCESS_SLEEPING)
            g_processes[i].state = PROCESS_READY;
}

/* interrupts must be off */
static void fd_drop(int slot, int fd)
{
    ufile_t *f = ufile_get(slot, fd);

    if (!f)
        return;
    g_fds[slot][fd] = 0;
    if (--f->refs)
        return;
    if (f->kind != UFILE_KIND_FILE) {
        upipe_t *p = &g_pipes[f->pipe];
        if (f->kind == UFILE_KIND_PIPE_READ)
            p->readers--;
        else
            p->writers--;
        pipe_wake(p);             /* end of file / broken pipe */
    }
    memset(f, 0, sizeof(*f));
}

void ufile_clear(int slot)
{
    if (slot >= 0 && slot < MAX_PROCESSES) {
        uint32_t flags = irq_off();
        int i;
        for (i = 0; i < UFILE_FDS; i++)
            fd_drop(slot, i);
        for (i = 0; i < PIPE_MAX; i++)
            g_pipes[i].waiting[slot] = 0;
        g_cwd[slot][0] = '\0';
        irq_back(flags);
    }
    uconsole_clear(slot);          /* per-process state is reset together */
}

void ufile_clone(int from_slot, int to_slot)
{
    int i;

    if (from_slot < 0 || from_slot >= MAX_PROCESSES ||
        to_slot < 0 || to_slot >= MAX_PROCESSES)
        return;
    for (i = 0; i < UFILE_FDS; i++) {
        g_fds[to_slot][i] = g_fds[from_slot][i];
        if (g_fds[to_slot][i])
            g_ofiles[g_fds[to_slot][i] - 1].refs++;
    }
    memcpy(g_cwd[to_slot], g_cwd[from_slot], sizeof(g_cwd[to_slot]));
    uconsole_clone(from_slot, to_slot);
}

/* lowest free descriptor from 3 up, tied to a new open-file entry */
static int fd_new(int slot, uint8_t kind)
{
    int fd, i;

    for (fd = UFILE_FIRST_FD; fd < UFILE_FDS && g_fds[slot][fd]; fd++)
        ;
    for (i = 0; i < OFILE_MAX && g_ofiles[i].refs; i++)
        ;
    if (fd == UFILE_FDS || i == OFILE_MAX)
        return -1;
    memset(&g_ofiles[i], 0, sizeof(g_ofiles[i]));
    g_ofiles[i].refs = 1;
    g_ofiles[i].kind = kind;
    g_fds[slot][fd] = (uint8_t)(i + 1);
    return fd;
}

int ufile_kind(int slot, int fd)
{
    ufile_t *f = ufile_get(slot, fd);
    return f ? f->kind : UFILE_KIND_NONE;
}

int ufile_dup2(int slot, int oldfd, int newfd)
{
    uint32_t flags;

    if (slot < 0 || slot >= MAX_PROCESSES || oldfd < 0 || oldfd >= UFILE_FDS ||
        newfd < 0 || newfd >= UFILE_FDS)
        return -1;
    if (!g_fds[slot][oldfd] && oldfd >= UFILE_FIRST_FD)
        return -1;
    if (oldfd == newfd)
        return newfd;
    flags = irq_off();
    fd_drop(slot, newfd);
    g_fds[slot][newfd] = g_fds[slot][oldfd];    /* 0 = the console (fd 0-2) */
    if (g_fds[slot][newfd])
        g_ofiles[g_fds[slot][newfd] - 1].refs++;
    irq_back(flags);
    return newfd;
}

int ufile_pipe(int slot, int fds[2])
{
    int i;

    if (slot < 0 || slot >= MAX_PROCESSES)
        return -1;
    for (i = 0; i < PIPE_MAX && (g_pipes[i].readers || g_pipes[i].writers); i++)
        ;
    if (i == PIPE_MAX)
        return -1;
    fds[0] = fd_new(slot, UFILE_KIND_PIPE_READ);
    if (fds[0] < 0)
        return -1;
    memset(&g_pipes[i], 0, sizeof(g_pipes[i]));
    g_pipes[i].readers = 1;
    ufile_get(slot, fds[0])->pipe = (uint8_t)i;
    fds[1] = fd_new(slot, UFILE_KIND_PIPE_WRITE);
    if (fds[1] < 0) {
        ufile_close(slot, fds[0]);
        return -1;
    }
    g_pipes[i].writers = 1;
    ufile_get(slot, fds[1])->pipe = (uint8_t)i;
    return 0;
}

/* Sleeps (interrupts off, as in every syscall) until the pipe end can make
 * progress. Read end: returns the bytes available, 0 = no writer left.
 * Write end: returns the free space, -1 = no reader left. */
int ufile_pipe_wait(int slot, int fd)
{
    ufile_t *f = ufile_get(slot, fd);
    upipe_t *p;
    int reading;

    if (!f || f->kind == UFILE_KIND_FILE)
        return -1;
    p = &g_pipes[f->pipe];
    reading = f->kind == UFILE_KIND_PIPE_READ;

    while (reading ? (!p->len && p->writers) : (p->len == PIPE_SIZE && p->readers)) {
        p->waiting[slot] = 1;
        g_processes[slot].state = PROCESS_SLEEPING;
        process_schedule();
        while (g_current_process == slot && g_processes[slot].state == PROCESS_SLEEPING) {
            __asm__ volatile("sti; hlt" ::: "memory");
            __asm__ volatile("cli" ::: "memory");
        }
    }
    p->waiting[slot] = 0;
    g_processes[slot].state = PROCESS_RUNNING;
    if (reading)
        return (int)p->len;
    return p->readers ? (int)(PIPE_SIZE - p->len) : -1;
}

/* copy without blocking; returns how many bytes moved */
uint32_t ufile_pipe_get(int slot, int fd, char *dst, uint32_t max)
{
    ufile_t *f = ufile_get(slot, fd);
    upipe_t *p;
    uint32_t n;

    if (!f || f->kind != UFILE_KIND_PIPE_READ)
        return 0;
    p = &g_pipes[f->pipe];
    for (n = 0; n < max && p->len; n++, p->len--) {
        dst[n] = p->data[p->head];
        p->head = (p->head + 1u) % PIPE_SIZE;
    }
    if (n)
        pipe_wake(p);
    return n;
}

uint32_t ufile_pipe_put(int slot, int fd, const char *src, uint32_t count)
{
    ufile_t *f = ufile_get(slot, fd);
    upipe_t *p;
    uint32_t n;

    if (!f || f->kind != UFILE_KIND_PIPE_WRITE)
        return 0;
    p = &g_pipes[f->pipe];
    for (n = 0; n < count && p->len < PIPE_SIZE; n++, p->len++)
        p->data[(p->head + p->len) % PIPE_SIZE] = src[n];
    if (n)
        pipe_wake(p);
    return n;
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
    ufile_t *f;
    int fd, i, kind;

    if (slot < 0 || slot >= MAX_PROCESSES || !path_ok(path) ||
        (flags & UFILE_O_ACCMODE) == UFILE_O_ACCMODE)
        return -1;
    if ((flags & (UFILE_O_CREAT | UFILE_O_TRUNC | UFILE_O_APPEND)) &&
        !(flags & UFILE_O_ACCMODE))
        return -1;                 /* these need write access */

    for (i = 0; i < OFILE_MAX && g_ofiles[i].refs; i++)
        ;
    for (fd = UFILE_FIRST_FD; fd < UFILE_FDS && g_fds[slot][fd]; fd++)
        ;
    if (i == OFILE_MAX || fd == UFILE_FDS)
        return -1;                 /* table full: do not touch the disk */

    kind = kind_of(path);
    if (kind == 1 || (kind < 0 && !(flags & UFILE_O_CREAT)))
        return -1;
    if (kind < 0 && fs_create_data(path, "", 0) < 0)
        return -1;
    if (kind == 0 && (flags & UFILE_O_TRUNC) && fs_write_data(path, "", 0) < 0)
        return -1;

    fd = fd_new(slot, UFILE_KIND_FILE);
    if (fd < 0)
        return -1;
    f = ufile_get(slot, fd);
    f->flags = flags;
    memcpy(f->path, path, strlen(path) + 1);
    return fd;
}

int ufile_write(int slot, int fd, const void *buf, uint32_t count)
{
    ufile_t *f = ufile_get(slot, fd);
    fatfs_file_t file;
    int n;

    if (f && f->kind != UFILE_KIND_FILE)
        return -1;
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

    if (f && f->kind != UFILE_KIND_FILE)
        return -1;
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

    if (f && f->kind != UFILE_KIND_FILE)
        return -1;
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
    uint32_t flags;

    if (!ufile_get(slot, fd))
        return -1;
    flags = irq_off();
    fd_drop(slot, fd);
    irq_back(flags);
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
