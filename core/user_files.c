/*
 *  NebulaOS per-process file table (step 6) - see include/user_files.h
 */
#include "user_files.h"
#include "user_console.h"
#include "process.h"
#include "fs.h"
#include "string.h"

#define S_IFMT_MASK 0170000
#define S_IFREG_VAL 0100000

typedef struct {
    uint8_t  used;
    uint32_t pos;
    char     path[UFILE_PATH_MAX];
} ufile_t;

static ufile_t g_ufiles[MAX_PROCESSES][UFILE_MAX];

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
    uconsole_clear(slot);          /* per-process state is reset together */
}

void ufile_clone(int from_slot, int to_slot)
{
    if (from_slot < 0 || from_slot >= MAX_PROCESSES ||
        to_slot < 0 || to_slot >= MAX_PROCESSES)
        return;
    memcpy(g_ufiles[to_slot], g_ufiles[from_slot], sizeof(g_ufiles[to_slot]));
    uconsole_clone(from_slot, to_slot);
}

int ufile_open(int slot, const char *path)
{
    fs_stat_t st;
    uint32_t len;
    int i;

    if (slot < 0 || slot >= MAX_PROCESSES || !path || path[0] != '/')
        return -1;
    len = (uint32_t)strlen(path);
    if (len == 0 || len >= UFILE_PATH_MAX)
        return -1;
    if (fs_stat(path, &st) < 0 || ((uint32_t)st.st_mode & S_IFMT_MASK) != S_IFREG_VAL)
        return -1;                 /* missing, or a folder */

    for (i = 0; i < UFILE_MAX; i++) {
        if (!g_ufiles[slot][i].used) {
            g_ufiles[slot][i].used = 1;
            g_ufiles[slot][i].pos = 0;
            memcpy(g_ufiles[slot][i].path, path, len + 1);
            return UFILE_FIRST_FD + i;
        }
    }
    return -1;                     /* table full */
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
