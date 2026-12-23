#include "../../include/nebula/directory.h"
#include "../../backend/project/include/fs.h"
#include "../../include/nebula/path.h"

#define DIRECTORY_SLOTS 8u

typedef struct {
    nebula_u32 id;
    nebula_u32 cursor;
    int active;
    char path[NEBULA_PATH_MAX];
} directory_slot_t;

static directory_slot_t g_directories[DIRECTORY_SLOTS];
static nebula_u32 g_next_directory_id = 1u;

static file_type_t directory_type_from_entry(nebula_u8 type)
{
    return type == FS_TYPE_DIR ? FILE_TYPE_DIRECTORY :
           type == FS_TYPE_LINK ? FILE_TYPE_LINK : FILE_TYPE_REGULAR;
}

nebula_i32 directory_create(const char *path)
{
    if (!path || !path[0])
        return NEBULA_INVALID_ARGUMENT;
    return fs_mkdir(path);
}

nebula_i32 directory_create_all(const char *path)
{
    char current[NEBULA_PATH_MAX];
    nebula_size length = 0u, i, start;
    nebula_i32 result;
    if (!path || !path[0])
        return NEBULA_INVALID_ARGUMENT;
    while (path[length]) {
        if (length + 1u >= sizeof(current))
            return NEBULA_INVALID_ARGUMENT;
        ++length;
    }
    if (path[0] == '/') {
        current[0] = '/';
        current[1] = '\0';
        i = 1u;
    } else {
        current[0] = '\0';
        i = 0u;
    }
    while (i < length) {
        while (i < length && path[i] == '/') ++i;
        start = i;
        while (i < length && path[i] != '/') ++i;
        if (start == i) continue;
        {
            nebula_size used = 0u;
            while (current[used]) ++used;
            if (used && current[used - 1u] != '/') current[used++] = '/';
            while (start < i) current[used++] = path[start++];
            current[used] = '\0';
        }
        if (!directory_exists(current)) {
            result = directory_create(current);
            if (result < 0 && !directory_exists(current))
                return result;
        }
    }
    return directory_exists(current) ? NEBULA_OK : NEBULA_ERROR;
}

nebula_i32 directory_remove(const char *path)
{
    fs_stat_t stat;
    if (!path || !path[0])
        return NEBULA_INVALID_ARGUMENT;
    if (fs_stat(path, &stat) < 0)
        return NEBULA_NOT_FOUND;
    if ((stat.st_mode & S_IFMT) != S_IFDIR)
        return NEBULA_INVALID_ARGUMENT;
    /* The VFS removes empty directories; non-empty ones return an error. */
    return fs_delete(path);
}

nebula_bool directory_exists(const char *path)
{
    fs_stat_t stat;
    return path && fs_stat(path, &stat) == 0 &&
           (stat.st_mode & S_IFMT) == S_IFDIR;
}

directory_handle_t directory_open(const char *path)
{
    fs_stat_t stat;
    nebula_u32 i;
    if (!path || fs_stat(path, &stat) < 0 ||
        (stat.st_mode & S_IFMT) != S_IFDIR)
        return -1;
    for (i = 0; i < DIRECTORY_SLOTS; ++i) {
        directory_slot_t *slot = &g_directories[i];
        if (!slot->active) {
            nebula_u32 id = g_next_directory_id++;
            if (!id) id = g_next_directory_id++;
            if (!path_normalize(path, slot->path, sizeof(slot->path)))
                return -1;
            slot->id = id;
            slot->cursor = 0u;
            slot->active = 1;
            return (directory_handle_t)id;
        }
    }
    return -1;
}

nebula_i32 directory_next(directory_handle_t directory,
                          directory_entry_t *out_entry)
{
    nebula_u32 i;
    fs_dirent_t entry;
    int more = 0;
    for (i = 0; i < DIRECTORY_SLOTS; ++i) {
        directory_slot_t *slot = &g_directories[i];
        int count;
        if (!slot->active || slot->id != (nebula_u32)directory)
            continue;
        if (!out_entry)
            return NEBULA_INVALID_ARGUMENT;
        count = fs_readdir_from(slot->path, slot->cursor, &entry, 1, &more);
        if (count < 0)
            return NEBULA_ERROR;
        if (count == 0)
            return NEBULA_END_OF_DIRECTORY;
        ++slot->cursor;
        {
            nebula_size n = 0u;
            while (n + 1u < sizeof(out_entry->name) && entry.name[n]) {
                out_entry->name[n] = entry.name[n];
                ++n;
            }
            out_entry->name[n] = '\0';
        }
        out_entry->size = entry.size;
        out_entry->type = directory_type_from_entry(entry.type);
        return 1;
    }
    return NEBULA_INVALID_ARGUMENT;
}

nebula_i32 directory_close(directory_handle_t directory)
{
    nebula_u32 i;
    for (i = 0; i < DIRECTORY_SLOTS; ++i) {
        if (g_directories[i].active &&
            g_directories[i].id == (nebula_u32)directory) {
            g_directories[i].active = 0;
            g_directories[i].path[0] = '\0';
            return NEBULA_OK;
        }
    }
    return NEBULA_INVALID_ARGUMENT;
}
