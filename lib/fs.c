/*
 *  NebulaOS Filesystem - Simple RAM Filesystem
 *
 *  مستخرج من linux/fs/ (readdir.c, namei.c, open.c, stat.c)
 *  مع تبسيط هائل لنظام حقيقي - RAM-based filesystem
 */

#include "../include/fs.h"
#include "../include/string.h"
#include "../include/disk_fs.h"

/* ============================================================
   RAM Filesystem Structures (مستخرج من linux/fs/stat.c + linux/include/linux/stat.h)
   ============================================================ */

/* File types (من stat.c) */
#define S_IFMT      0170000  /* mask for file type */
#define S_IFREG     0100000  /* regular file */
#define S_IFDIR     0040000  /* directory */
#define S_IFLNK     0120000  /* symbolic link */

/* File permissions (من stat.c) */
#define S_IRWXU     00700    /* owner rwx */
#define S_IRUSR     00400    /* owner read */
#define S_IWUSR     00200    /* owner write */
#define S_IXUSR     00100    /* owner execute */
#define S_IRWXG     00070    /* group rwx */
#define S_IRGRP     00040    /* group read */
#define S_IWGRP     00020    /* group write */
#define S_IXGRP     00010    /* group execute */
#define S_IRWXO     00007    /* other rwx */
#define S_IROTH     00004    /* other read */
#define S_IWOTH     00002    /* other write */
#define S_IXOTH     00001    /* other execute */

/* ============================================================
   RAM Filesystem Internal Structures (مستخرج من linux/fs/internal.h)
   ============================================================ */

#define MAX_FILES     128     /* أقصى عدد ملفات */
#define V1_MAX_FILES  64      /* the old NBLAFS01 image */
#define MAX_NAME      64      /* أقصى طول اسم */
#define MAX_PATH      256     /* أقصى طول مسار */
#define MAX_CONTENT   1024    /* أقصى حجم محتوى الملف */

typedef struct {
    char name[MAX_NAME];          /* اسم الملف */
    uint16_t mode;                /* النوع + الصلاحيات */
    uint32_t size;                /* حجم الملف */
    uint32_t inode;               /* رقم inode */
    uint32_t parent_inode;        /* inode الأب */
    uint32_t uid;                 /* المالك */
    uint32_t gid;                 /* المجموعة */
    char content[MAX_CONTENT];    /* محتوى الملف */
    bool in_use;                  /* هل الملف مستخدم؟ */
} ram_file_t;

/* ============================================================
   Global State (مستخرج من linux/fs/filesystems.c)
   ============================================================ */
static ram_file_t g_files[MAX_FILES];
static uint32_t g_next_inode = 1;

/* Old format: always the whole 64-entry table. Read only, for upgrading. */
typedef struct {
    char magic[8];
    uint32_t version;
    uint32_t next_inode;
    uint32_t checksum;
    ram_file_t files[V1_MAX_FILES];
} fs_disk_image_v1_t;

/* Current format: this header followed by `count` used entries only. */
typedef struct {
    char magic[8];
    uint32_t version;
    uint32_t next_inode;
    uint32_t count;
    uint32_t checksum;
} fs_disk_header_t;

#define FS_IMAGE_MAX (sizeof(fs_disk_header_t) + MAX_FILES * sizeof(ram_file_t))

static uint8_t g_image[FS_IMAGE_MAX + 1u] __attribute__((aligned(4)));
static int g_disk_save_ok;
static int g_disk_image_conflict;

int fs_disk_save_ok(void)
{
    return g_disk_save_ok;
}

static uint32_t fs_checksum(const void *data, uint32_t length,
                            uint32_t next_inode)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t hash = 2166136261u;
    uint32_t i;
    for (i = 0; i < length; ++i)
        hash = (hash ^ bytes[i]) * 16777619u;
    hash = (hash ^ next_inode) * 16777619u;
    return hash;
}

static void fs_save_to_disk(void)
{
    fs_disk_header_t *header = (fs_disk_header_t *)g_image;
    ram_file_t *records = (ram_file_t *)(g_image + sizeof(fs_disk_header_t));
    uint32_t i, count = 0, length;

    if (!disk_fs_is_ready() || g_disk_image_conflict) {
        g_disk_save_ok = 0;
        return;
    }
    for (i = 0; i < MAX_FILES; ++i)
        if (g_files[i].in_use)
            memcpy(&records[count++], &g_files[i], sizeof(ram_file_t));
    memcpy(header->magic, "NBLAFS02", 8);
    header->version = 2;
    header->next_inode = g_next_inode;
    header->count = count;
    header->checksum = fs_checksum(records, count * sizeof(ram_file_t),
                                   g_next_inode);
    length = sizeof(fs_disk_header_t) + count * sizeof(ram_file_t);
    g_disk_save_ok = disk_fs_write_file("/NEBULA.DAT", (const char *)g_image,
                                        (int)length) == (int)length;
}

static int fs_records_valid(const ram_file_t *files, uint32_t count)
{
    uint32_t i, j;
    if (!files[0].in_use || files[0].inode != 1 || !(files[0].mode & S_IFDIR))
        return 0;
    for (i = 0; i < count; ++i) {
        if (!files[i].in_use)
            continue;
        if (files[i].name[MAX_NAME - 1] != '\0' ||
            files[i].size >= MAX_CONTENT)
            return 0;
        for (j = 0; j < count; ++j)
            if (files[j].in_use && files[j].inode == files[i].parent_inode)
                break;
        if (j == count)
            return 0;
    }
    return 1;
}

static void fs_use_records(const ram_file_t *files, uint32_t count,
                           uint32_t next_inode)
{
    memset(g_files, 0, sizeof(g_files));
    memcpy(g_files, files, count * sizeof(ram_file_t));
    g_next_inode = next_inode;
}

static void fs_load_from_disk(void)
{
    const fs_disk_header_t *header = (const fs_disk_header_t *)g_image;
    const fs_disk_image_v1_t *old = (const fs_disk_image_v1_t *)g_image;
    const ram_file_t *records =
        (const ram_file_t *)(g_image + sizeof(fs_disk_header_t));
    int bytes;

    if (!disk_fs_is_ready())
        return;
    bytes = disk_fs_read_file("/NEBULA.DAT", (char *)g_image, sizeof(g_image));
    if (bytes == -4)
        return;                         /* first boot */

    if (bytes >= (int)sizeof(fs_disk_header_t) &&
        memcmp(header->magic, "NBLAFS02", 8) == 0 && header->version == 2 &&
        header->count >= 1 && header->count <= MAX_FILES &&
        bytes == (int)(sizeof(fs_disk_header_t) +
                       header->count * sizeof(ram_file_t)) &&
        header->checksum == fs_checksum(records,
            header->count * sizeof(ram_file_t), header->next_inode) &&
        fs_records_valid(records, header->count)) {
        fs_use_records(records, header->count, header->next_inode);
        g_disk_save_ok = 1;
        return;
    }

    if (bytes == (int)sizeof(fs_disk_image_v1_t) &&
        memcmp(old->magic, "NBLAFS01", 8) == 0 && old->version == 1 &&
        old->checksum == fs_checksum(old->files, sizeof(old->files),
                                     old->next_inode) &&
        fs_records_valid(old->files, V1_MAX_FILES)) {
        fs_use_records(old->files, V1_MAX_FILES, old->next_inode);
        /* Keep the original before converting. No backup, no overwrite. */
        if (disk_fs_write_file("/NEBULA.BAK", (const char *)g_image,
                               bytes) != bytes) {
            g_disk_image_conflict = 1;
            return;
        }
        fs_save_to_disk();
        return;
    }

    /* Unknown or damaged: leave the file untouched. */
    g_disk_image_conflict = 1;
}

static void fs_ensure_directory(const char *path)
{
    fs_stat_t stat;
    if (fs_stat(path, &stat) < 0)
        (void)fs_mkdir(path);
}

static void fs_ensure_system_directories(void)
{
    fs_stat_t stat;
    fs_ensure_directory("/system");
    if (fs_stat("/system", &stat) < 0 ||
        (stat.st_mode & S_IFMT) != S_IFDIR)
        return;
    fs_ensure_directory("/system/icons");
    fs_ensure_directory("/system/wallpapers");
    fs_ensure_directory("/system/fonts");
    fs_ensure_directory("/system/themes");
}

/* ============================================================
   Helper: إيجاد ملف بالـ inode
   (مستخرج من namei.c - lookup_dcache)
   ============================================================ */
static ram_file_t *find_by_inode(uint32_t ino)
{
    int i;
    for (i = 0; i < MAX_FILES; i++) {
        if (g_files[i].in_use && g_files[i].inode == ino)
            return &g_files[i];
    }
    return NULL;
}

/* ============================================================
   Helper: إيجاد ملف بالاسم في مجلد
   (مستخرج من namei.c - __lookup_hash)
   ============================================================ */
static ram_file_t *find_by_name(uint32_t parent_ino, const char *name)
{
    int i;
    for (i = 0; i < MAX_FILES; i++) {
        if (g_files[i].in_use &&
            g_files[i].parent_inode == parent_ino &&
            strcmp(g_files[i].name, name) == 0)
            return &g_files[i];
    }
    return NULL;
}

static int parse_path(const char *path, char *dir_path, char *filename);

/* a listing also holds "." and "..", so a folder takes two fewer */
static int directory_is_full(uint32_t parent_ino)
{
    int i, children = 0;
    for (i = 0; i < MAX_FILES; i++)
        if (g_files[i].in_use && g_files[i].parent_inode == parent_ino &&
            g_files[i].inode != parent_ino)
            ++children;
    return children >= FS_DIRENT_MAX - 2;
}

static ram_file_t *lookup_path(const char *path)
{
    char component[MAX_NAME];
    ram_file_t *current = &g_files[0];
    uint32_t current_inode = 1;
    int index = 0;
    int component_index = 0;

    if (!path || path[0] == '\0')
        return NULL;

    if (strcmp(path, "/") == 0)
        return current;

    if (path[0] == '/')
        index = 1;

    while (1) {
        char ch = path[index];

        if (ch == '/' || ch == '\0') {
            if (component_index > 0) {
                component[component_index] = '\0';

                if (strcmp(component, ".") != 0) {
                    if (strcmp(component, "..") == 0)
                        current = find_by_inode(current->parent_inode);
                    else
                        current = find_by_name(current_inode, component);

                    if (!current)
                        return NULL;

                    current_inode = current->inode;
                }

                component_index = 0;
            }

            if (ch == '\0')
                return current;
        } else if (component_index < MAX_NAME - 1) {
            component[component_index++] = ch;
        } else {
            return NULL;  /* name too long */
        }

        index++;
    }
}

static int resolve_parent_and_name(const char *path, uint32_t *parent_ino, char *name_out)
{
    char dir_path[MAX_PATH];
    char filename[MAX_NAME];
    ram_file_t *parent;

    if (!path || !parent_ino || !name_out)
        return -1;

    if (parse_path(path, dir_path, filename) < 0 || filename[0] == '\0')
        return -1;

    parent = lookup_path(dir_path);
    if (!parent || !(parent->mode & S_IFDIR))
        return -1;

    *parent_ino = parent->inode;
    strcpy(name_out, filename);
    return 0;
}

/* ============================================================
   Helper: تحليل المسار
   (مستخرج من namei.c - path_init + link_path_walk)
   ============================================================ */
static int parse_path(const char *path, char *dir_path, char *filename)
{
    /* نسخ المسار */
    int len = strlen(path);
    if (len >= MAX_PATH)
        return -1;

    /* إيجاد آخر / */
    int last_slash = -1;
    int i;
    for (i = 0; i < len; i++) {
        if (path[i] == '/')
            last_slash = i;
    }

    /* the name must fit in MAX_NAME and must not be . or .. */
    if (len - last_slash - 1 >= MAX_NAME ||
        strcmp(path + last_slash + 1, ".") == 0 ||
        strcmp(path + last_slash + 1, "..") == 0)
        return -1;

    if (last_slash < 0) {
        /* لا يوجد / - ملف في الجذر */
        strcpy(dir_path, "/");
        strcpy(filename, path);
        return 0;
    }

    if (last_slash == 0) {
        /* ملف في الجذر */
        strcpy(dir_path, "/");
        strcpy(filename, path + 1);
        return 0;
    }

    /* فصل المسار عن الاسم */
    strncpy(dir_path, path, last_slash);
    dir_path[last_slash] = '\0';
    strcpy(filename, path + last_slash + 1);

    return 0;
}

/* ============================================================
   fs_init - تهيئة نظام الملفات
   (مستخرج من filesystems.c - fs_init)
   ============================================================ */
int fs_init(void)
{
    /* مسح كل الملفات */
    memset(g_files, 0, sizeof(g_files));

    /* إنشاء الجذر / */
    g_files[0].in_use = true;
    g_files[0].inode = 1;
    g_files[0].parent_inode = 1;  /* الجذر أب لنفسه */
    g_files[0].mode = S_IFDIR | S_IRWXU | S_IRWXG | S_IRWXO;
    g_files[0].size = 0;
    g_files[0].uid = 0;
    g_files[0].gid = 0;
    strcpy(g_files[0].name, "/");

    /* إنشاء بعض المجلدات الافتراضية */
    /* /bin */
    g_files[1].in_use = true;
    g_files[1].inode = 2;
    g_files[1].parent_inode = 1;
    g_files[1].mode = S_IFDIR | S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH;
    g_files[1].size = 0;
    g_files[1].uid = 0;
    g_files[1].gid = 0;
    strcpy(g_files[1].name, "bin");

    /* /etc */
    g_files[2].in_use = true;
    g_files[2].inode = 3;
    g_files[2].parent_inode = 1;
    g_files[2].mode = S_IFDIR | S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH;
    g_files[2].size = 0;
    g_files[2].uid = 0;
    g_files[2].gid = 0;
    strcpy(g_files[2].name, "etc");

    /* /home */
    g_files[3].in_use = true;
    g_files[3].inode = 4;
    g_files[3].parent_inode = 1;
    g_files[3].mode = S_IFDIR | S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH;
    g_files[3].size = 0;
    g_files[3].uid = 0;
    g_files[3].gid = 0;
    strcpy(g_files[3].name, "home");

    /* ملف في /etc */
    g_files[4].in_use = true;
    g_files[4].inode = 5;
    g_files[4].parent_inode = 3;
    g_files[4].mode = S_IFREG | S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH;
    g_files[4].size = 16;
    g_files[4].uid = 0;
    g_files[4].gid = 0;
    strcpy(g_files[4].name, "hostname");
    strcpy(g_files[4].content, "nebula-os.local\n");

    g_next_inode = 6;

    fs_load_from_disk();
    fs_ensure_system_directories();

    return 0;
}

/* ============================================================
   fs_stat - الحصول على معلومات ملف
   (مستخرج من stat.c - vfs_stat)
   ============================================================ */
int fs_stat(const char *path, fs_stat_t *stat)
{
    ram_file_t *file;

    if (!path || !stat)
        return -1;

    file = lookup_path(path);
    if (!file)
        return -1;

    /* ملء struct stat */
    stat->st_mode = file->mode;
    stat->st_size = file->size;
    stat->st_ino = file->inode;
    stat->st_nlink = 1;
    stat->st_uid = file->uid;
    stat->st_gid = file->gid;

    return 0;
}

/* ============================================================
   fs_readdir - قراءة محتوى مجلد
   (مستخرج من readdir.c - iterate_dir)
   ============================================================ */
int fs_readdir(const char *path, fs_dirent_t *entries, int max_entries)
{
    ram_file_t *dir;
    int i, count = 0;

    if (!path || !entries || max_entries < 2)
        return -1;

    dir = lookup_path(path);
    if (!dir || !(dir->mode & S_IFDIR))
        return -1;

    /* إضافة . و .. */
    entries[0].inode = dir->inode;
    strcpy(entries[0].name, ".");
    entries[0].type = FS_TYPE_DIR;
    entries[0].size = 0;
    count++;

    /* إيجاد .. */
    if (dir) {
        entries[1].inode = dir->parent_inode;
        strcpy(entries[1].name, "..");
        entries[1].type = FS_TYPE_DIR;
        entries[1].size = 0;
        count++;
    }

    /* قراءة الملفات في المجلد */
    for (i = 0; i < MAX_FILES && count < max_entries; i++) {
        if (g_files[i].in_use &&
            g_files[i].parent_inode == dir->inode &&
            g_files[i].inode != dir->inode) {
            entries[count].inode = g_files[i].inode;
            strcpy(entries[count].name, g_files[i].name);
            entries[count].type = (g_files[i].mode & S_IFDIR) ? FS_TYPE_DIR : FS_TYPE_FILE;
            entries[count].size = g_files[i].size;
            count++;
        }
    }

    return count;
}

/* ============================================================
   fs_open - فتح ملف
   (مستخرج من open.c - do_filp_open)
   ============================================================ */
int fs_open(const char *path)
{
    ram_file_t *file;

    if (!path)
        return -1;

    file = lookup_path(path);
    if (!file)
        return -1;

    return (int)file->inode;  /* نستخدم inode كـ file descriptor */
}

/* ============================================================
   fs_read - قراءة ملف
   (مستخرج من read_write.c - vfs_read)
   ============================================================ */
int fs_read(int fd, char *buf, int count)
{
    ram_file_t *file;

    if (fd <= 0 || !buf || count < 0)
        return -1;

    /* إيجاد الملف بالـ inode */
    file = find_by_inode((uint32_t)fd);
    if (!file || !(file->mode & S_IFREG))
        return -1;

    /* قراءة المحتوى */
    int to_read = count;
    if (to_read > (int)file->size)
        to_read = (int)file->size;

    memcpy(buf, file->content, to_read);

    return to_read;
}

/* ============================================================
   fs_mkdir - إنشاء مجلد
   (مستخرج من namei.c - vfs_mkdir)
   ============================================================ */
int fs_mkdir(const char *path)
{
    uint32_t parent_ino;
    char dirname[MAX_NAME];
    int i;

    if (!path)
        return -1;

    if (resolve_parent_and_name(path, &parent_ino, dirname) < 0)
        return -1;

    /* التحقق من عدم وجود الملف */
    if (find_by_name(parent_ino, dirname) || directory_is_full(parent_ino))
        return -1;

    /* إيجاد مكان فارغ */
    for (i = 0; i < MAX_FILES; i++) {
        if (!g_files[i].in_use) {
            g_files[i].in_use = true;
            g_files[i].inode = g_next_inode++;
            g_files[i].parent_inode = parent_ino;
            g_files[i].mode = S_IFDIR | S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH;
            g_files[i].size = 0;
            g_files[i].uid = 0;
            g_files[i].gid = 0;
            strcpy(g_files[i].name, dirname);
            fs_save_to_disk();
            return 0;
        }
    }

    return -1;  /* لا يوجد مكان */
}

/* ============================================================
   fs_create - إنشاء ملف
   (مستخرج من open.c - do_filp_open مع O_CREAT)
   ============================================================ */
int fs_create(const char *path, const char *content)
{
    uint32_t parent_ino;
    char filename[MAX_NAME];
    int i;

    if (!path || (content && strlen(content) >= MAX_CONTENT))
        return -1;

    if (resolve_parent_and_name(path, &parent_ino, filename) < 0)
        return -1;

    /* التحقق من عدم وجود الملف */
    if (find_by_name(parent_ino, filename) || directory_is_full(parent_ino))
        return -1;

    /* إيجاد مكان فارغ */
    for (i = 0; i < MAX_FILES; i++) {
        if (!g_files[i].in_use) {
            g_files[i].in_use = true;
            g_files[i].inode = g_next_inode++;
            g_files[i].parent_inode = parent_ino;
            g_files[i].mode = S_IFREG | S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH;
            g_files[i].size = content ? strlen(content) : 0;
            g_files[i].uid = 0;
            g_files[i].gid = 0;
            strcpy(g_files[i].name, filename);
            if (content)
                strcpy(g_files[i].content, content);
            else
                g_files[i].content[0] = '\0';
            fs_save_to_disk();
            return 0;
        }
    }

    return -1;
}

int fs_write(const char *path, const char *content)
{
    ram_file_t *file;
    int content_len;

    if (!path || !content)
        return -1;

    file = lookup_path(path);
    if (!file)
        return fs_create(path, content);

    if (!(file->mode & S_IFREG))
        return -1;

    content_len = strlen(content);
    if (content_len >= MAX_CONTENT)
        content_len = MAX_CONTENT - 1;

    memcpy(file->content, content, content_len);
    file->content[content_len] = '\0';
    file->size = (uint32_t)content_len;
    fs_save_to_disk();
    return 0;
}

int fs_delete(const char *path)
{
    ram_file_t *file;
    int i;

    file = lookup_path(path);
    if (!file || file->inode == 1)
        return -1;

    if (file->mode & S_IFDIR) {
        for (i = 0; i < MAX_FILES; i++) {
            if (g_files[i].in_use && g_files[i].parent_inode == file->inode && g_files[i].inode != file->inode)
                return -1;
        }
    }

    memset(file, 0, sizeof(*file));
    fs_save_to_disk();
    return 0;
}

/* Rename an entry or move it to another directory without replacing data. */
int fs_rename(const char *old_path, const char *new_path)
{
    ram_file_t *source;
    ram_file_t *target_parent;
    ram_file_t *existing;
    ram_file_t *ancestor;
    uint32_t target_parent_inode;
    char target_name[MAX_NAME];

    if (!old_path || !new_path)
        return -1;

    source = lookup_path(old_path);
    if (!source || source->inode == 1u)
        return -1;

    if (resolve_parent_and_name(new_path, &target_parent_inode, target_name) < 0)
        return -1;
    target_parent = find_by_inode(target_parent_inode);
    if (!target_parent || !(target_parent->mode & S_IFDIR))
        return -1;

    if (source->parent_inode == target_parent_inode &&
        strcmp(source->name, target_name) == 0)
        return 0;

    existing = find_by_name(target_parent_inode, target_name);
    if (existing || (source->parent_inode != target_parent_inode &&
                     directory_is_full(target_parent_inode)))
        return -1;

    if (source->mode & S_IFDIR) {
        ancestor = target_parent;
        while (ancestor) {
            if (ancestor->inode == source->inode)
                return -1; /* A directory cannot be moved into its own subtree. */
            if (ancestor->inode == 1u)
                break;
            ancestor = find_by_inode(ancestor->parent_inode);
        }
        if (!ancestor)
            return -1;
    }

    source->parent_inode = target_parent_inode;
    strcpy(source->name, target_name);
    fs_save_to_disk();
    return 0;
}

int fs_chmod(const char *path, uint32_t mode)
{
    ram_file_t *file;

    file = lookup_path(path);
    if (!file) {
        return -1;
    }

    file->mode = (uint16_t)((file->mode & S_IFMT) | (mode & 0777));
    fs_save_to_disk();
    return 0;
}

int fs_chown(const char *path, uint32_t uid, uint32_t gid)
{
    ram_file_t *file;

    file = lookup_path(path);
    if (!file) {
        return -1;
    }

    if (uid != 0xFFFFFFFF) {
        file->uid = uid;
    }

    if (gid != 0xFFFFFFFF) {
        file->gid = gid;
    }

    fs_save_to_disk();
    return 0;
}
