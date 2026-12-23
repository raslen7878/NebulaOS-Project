/*
 *  NebulaOS Filesystem Header
 *
 *  واجهة نظام الملفات - مستخرج من linux/fs/
 */

#ifndef NEBULA_BACKEND_BACKEND_FS_H
#define NEBULA_BACKEND_BACKEND_FS_H

#include "types.h"

/* ============================================================
   File Types (مستخرج من linux/include/linux/stat.h)
   ============================================================ */
#define S_IFMT      0170000
#define S_IFREG     0100000  /* regular file */
#define S_IFDIR     0040000  /* directory */
#define S_IFLNK     0120000  /* symbolic link */

/* ============================================================
   Stat Structure (مستخرج من linux/fs/stat.c)
   ============================================================ */
typedef struct {
    uint32_t st_mode;     /* نوع الملف + الصلاحيات */
    uint32_t st_size;     /* حجم الملف */
    uint32_t st_ino;      /* رقم inode */
    uint32_t st_nlink;    /* عدد الروابط */
    uint32_t st_uid;      /* المالك */
    uint32_t st_gid;      /* المجموعة */
} fs_stat_t;

/* ============================================================
   Directory Entry (مستخرج من linux/fs/readdir.c)
   ============================================================ */
#define FS_TYPE_FILE    0
#define FS_TYPE_DIR     1
#define FS_TYPE_LINK    2

#define FS_NAME_MAX     64
#define FS_DIRENT_MAX   512
#define FS_CONTENT_MAX  4096   /* max bytes per file */

typedef struct {
    char name[FS_NAME_MAX];   /* اسم الملف */
    uint32_t inode;           /* رقم inode */
    uint8_t type;             /* FS_TYPE_FILE أو FS_TYPE_DIR */
    uint32_t size;            /* حجم الملف */
} fs_dirent_t;

/* ============================================================
   Filesystem API
   ============================================================ */

/* تهيئة نظام الملفات */
int fs_init(void);
int fs_disk_save_ok(void);

/* الحصول على معلومات ملف */
int fs_stat(const char *path, fs_stat_t *stat);

/* قراءة محتوى مجلد */
int fs_readdir(const char *path, fs_dirent_t *entries, int max_entries);

/* فتح ملف */
int fs_open(const char *path);

/* قراءة ملف */
int fs_read(int fd, char *buf, int count);
int fs_write(const char *path, const char *content);
int fs_delete(const char *path);
int fs_rename(const char *old_path, const char *new_path);
int fs_chmod(const char *path, uint32_t mode);
int fs_chown(const char *path, uint32_t uid, uint32_t gid);

/* إنشاء مجلد */
int fs_mkdir(const char *path);

/* إنشاء ملف */
int fs_create(const char *path, const char *content);

/* binary data, any size FAT32 allows */
int fs_write_data(const char *path, const void *data, int length);   /* create or replace */
int fs_create_data(const char *path, const void *data, int length);  /* fails if it exists */
int fs_copy_file(const char *from, const char *to);   /* streams, any size */
int fs_close(int fd);
int fs_seek(int fd, uint32_t offset);

/* page through big folders: entries after `skip`, no "." / "..";
 * *more is set when the folder has more than what fit */
int fs_readdir_from(const char *path, uint32_t skip, fs_dirent_t *entries,
                    int max_entries, int *more);

/* 1 when files live on the disk, 0 when running from the in-memory fallback */
int fs_on_disk(void);

#endif /* NEBULA_BACKEND_BACKEND_FS_H */
