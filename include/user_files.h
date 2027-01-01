/*
 *  NebulaOS per-process file table (step 6)
 *
 *  User processes see file descriptors 3.. ; 0, 1 and 2 stay stdin/stdout/stderr.
 *  Each descriptor remembers the path and the read position. A read re-opens
 *  the file for the duration of the call, so a descriptor never depends on the
 *  global slot table inside fs.c (which recycles its slots).
 *  Programs can write, only below /home and /tmp. The table is indexed by process slot.
 */
#ifndef NEBULA_USER_FILES_H
#define NEBULA_USER_FILES_H

#include "types.h"

#define UFILE_FIRST_FD   3
#define UFILE_MAX        12
#define UFILE_PATH_MAX   112

/* path must be absolute. Returns the descriptor (>= 3) or -1. */
#define UFILE_O_ACCMODE 0x003u
#define UFILE_O_CREAT   0x040u
#define UFILE_O_TRUNC   0x200u
#define UFILE_O_APPEND  0x400u

typedef struct { uint32_t size, is_dir; } ufile_stat_t;
typedef struct { char name[64]; uint32_t size, is_dir; } ufile_dirent_t;

int ufile_open(int slot, const char *path, uint32_t flags);
/* Returns the number of bytes written or -1. */
int ufile_write(int slot, int fd, const void *buf, uint32_t count);
/* 0 on success, -1 on any error */
int ufile_unlink(const char *path);
int ufile_rmdir(const char *path);
int ufile_mkdir(const char *path);
int ufile_rename(const char *from, const char *to);
int ufile_stat(const char *path, ufile_stat_t *out);
/* entry number `index` of a folder: 1 = filled, 0 = no more, -1 = error */
int ufile_readdir(const char *path, uint32_t index, ufile_dirent_t *out);
/* Returns the number of bytes read (0 = end of file) or -1. */
int ufile_read(int slot, int fd, void *buf, uint32_t count);
/* whence: 0 = SET, 1 = CUR, 2 = END. Returns the new position or -1. */
int ufile_lseek(int slot, int fd, int offset, int whence);
int ufile_close(int slot, int fd);

/* Working directory of each program. ufile_resolve turns a relative path into
 * an absolute one ("." and ".." are applied here); absolute paths are copied
 * unchanged. The access rules are still checked on the result. 0 or -1. */
int ufile_resolve(int slot, const char *path, char *out);
void ufile_set_cwd(int slot, const char *path);     /* absolute; used at spawn */
const char *ufile_cwd(int slot);
int ufile_chdir(int slot, const char *path);        /* below /home and /tmp */

/* Pipes and dup2. A descriptor 0-2 with nothing attached is the console. */
#define UFILE_KIND_NONE       0
#define UFILE_KIND_FILE       1
#define UFILE_KIND_PIPE_READ  2
#define UFILE_KIND_PIPE_WRITE 3
int ufile_kind(int slot, int fd);
int ufile_dup2(int slot, int oldfd, int newfd);
int ufile_pipe(int slot, int fds[2]);
int ufile_pipe_wait(int slot, int fd);
uint32_t ufile_pipe_get(int slot, int fd, char *dst, uint32_t max);
uint32_t ufile_pipe_put(int slot, int fd, const char *src, uint32_t count);

/* process lifetime hooks (core/process.c) */
void ufile_clear(int slot);
void ufile_clone(int from_slot, int to_slot);

#endif
