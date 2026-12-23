/*
 *  NebulaOS per-process file table (step 6)
 *
 *  User processes see file descriptors 3.. ; 0, 1 and 2 stay stdin/stdout/stderr.
 *  Each descriptor remembers the path and the read position. A read re-opens
 *  the file for the duration of the call, so a descriptor never depends on the
 *  global slot table inside fs.c (which recycles its slots).
 *  Files are read-only for now. The table is indexed by process slot.
 */
#ifndef NEBULA_USER_FILES_H
#define NEBULA_USER_FILES_H

#include "types.h"

#define UFILE_FIRST_FD   3
#define UFILE_MAX        12
#define UFILE_PATH_MAX   112

/* path must be absolute. Returns the descriptor (>= 3) or -1. */
int ufile_open(int slot, const char *path);
/* Returns the number of bytes read (0 = end of file) or -1. */
int ufile_read(int slot, int fd, void *buf, uint32_t count);
/* whence: 0 = SET, 1 = CUR, 2 = END. Returns the new position or -1. */
int ufile_lseek(int slot, int fd, int offset, int whence);
int ufile_close(int slot, int fd);

/* process lifetime hooks (core/process.c) */
void ufile_clear(int slot);
void ufile_clone(int from_slot, int to_slot);

#endif
