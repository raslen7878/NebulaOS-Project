/*
 *  NebulaOS FAT32 driver, v2: real directories, long names, streaming I/O.
 *
 *  Everything lives on the disk. RAM only holds two 512-byte sector caches,
 *  so the number of files and their size are limited by FAT32 itself
 *  (files up to 4 GB - 1, folders of tens of thousands of entries).
 */

#ifndef NEBULA_FATFS_H
#define NEBULA_FATFS_H

#include "types.h"

#define FATFS_NAME_MAX   255

#define FATFS_OK           0
#define FATFS_EIO         -1
#define FATFS_ENOENT      -2
#define FATFS_EEXIST      -3
#define FATFS_ENOTDIR     -4
#define FATFS_EISDIR      -5
#define FATFS_ENOSPC      -6
#define FATFS_EINVAL      -7
#define FATFS_ENOTEMPTY   -8

typedef struct {
    uint8_t  is_dir;
    uint8_t  attr;          /* FAT attribute byte */
    uint32_t size;
    uint32_t cluster;       /* first cluster, 0 for an empty file */
} fatfs_info_t;

/* An open file. Plain struct: the caller owns it, nothing is global. */
typedef struct {
    uint32_t start;         /* first cluster */
    uint32_t size;
    uint32_t dir_lba;       /* where its directory entry lives (0 = none) */
    uint32_t dir_off;
    uint32_t c_idx;         /* cluster-walk cache */
    uint32_t c_cur;
} fatfs_file_t;

/* Called once per directory entry (never "." or ".."). Return non-zero to stop. */
typedef int (*fatfs_dir_cb)(const char *name, const fatfs_info_t *info,
                            void *ctx);

int  fatfs_init(void);
int  fatfs_ready(void);
int  fatfs_init_ram(void);     /* no disk: a small FAT32 in memory */
int  fatfs_on_ram(void);

int  fatfs_stat(const char *path, fatfs_info_t *info);
int  fatfs_foreach(const char *path, fatfs_dir_cb cb, void *ctx);

/* absolute sector and length of the first cluster of a file */
int  fatfs_first_extent(const fatfs_file_t *file, uint32_t *lba, uint32_t *secs);
int  fatfs_open(const char *path, fatfs_file_t *file);          /* existing file */
int  fatfs_create(const char *path, fatfs_file_t *file);        /* new, empty */
int  fatfs_read(fatfs_file_t *file, uint32_t offset, void *buf, int count);
int  fatfs_write(fatfs_file_t *file, uint32_t offset, const void *buf,
                 int count);                                     /* offset <= size */
int  fatfs_truncate(fatfs_file_t *file, uint32_t new_size);     /* shrink only */

/* Create or replace a whole file. The old content stays valid until the new
 * one is completely written (power-cut safe). */
int  fatfs_put(const char *path, const void *data, int count);

int  fatfs_mkdir(const char *path);
int  fatfs_remove(const char *path);                            /* file or empty dir */
int  fatfs_rename(const char *from, const char *to);
int  fatfs_set_readonly(const char *path, int readonly);

/* Count used clusters in steps: looks at up to `step` clusters from *next,
 * adds the used ones to *used, and sets *next to 0 after the last one.
 * Returns the number of clusters on the volume. */
uint32_t fatfs_scan_used(uint32_t *next, uint32_t *used);

#endif
