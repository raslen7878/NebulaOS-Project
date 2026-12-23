#include "../../include/nebula/file.h"
#include "../../backend/project/include/fs.h"

extern void *kmalloc(nebula_u32 size);
extern void kfree(void *ptr);

static file_type_t file_type_from_mode(nebula_u32 mode)
{
    switch (mode & S_IFMT) {
    case S_IFREG: return FILE_TYPE_REGULAR;
    case S_IFDIR: return FILE_TYPE_DIRECTORY;
    case S_IFLNK: return FILE_TYPE_LINK;
    default: return FILE_TYPE_UNKNOWN;
    }
}

file_handle_t file_open(const char *path)
{
    if (!path || !path[0])
        return -1;
    return fs_open(path);
}

nebula_i32 file_read(file_handle_t file, void *buffer, nebula_size size)
{
    if (file < 0 || (!buffer && size) || size > 0x7FFFFFFFu)
        return NEBULA_INVALID_ARGUMENT;
    if (!size)
        return 0;
    return fs_read(file, (char *)buffer, (int)size);
}

nebula_i32 file_write(const char *path, const void *buffer, nebula_size size)
{
    if (!path || !path[0] || (!buffer && size) || size > 0x7FFFFFFFu)
        return NEBULA_INVALID_ARGUMENT;
    return fs_write_data(path, buffer, (int)size);
}

nebula_i32 file_seek(file_handle_t file, nebula_u32 position)
{
    if (file < 0)
        return NEBULA_INVALID_ARGUMENT;
    return fs_seek(file, position);
}

nebula_i32 file_close(file_handle_t file)
{
    if (file < 0)
        return NEBULA_INVALID_ARGUMENT;
    return fs_close(file);
}

nebula_i32 file_info(const char *path, file_info_t *out_info)
{
    fs_stat_t stat;
    if (!path || !out_info)
        return NEBULA_INVALID_ARGUMENT;
    if (fs_stat(path, &stat) < 0)
        return NEBULA_NOT_FOUND;
    out_info->size = stat.st_size;
    out_info->inode = stat.st_ino;
    out_info->type = file_type_from_mode(stat.st_mode);
    out_info->read_only = (stat.st_mode & 0200u) == 0u;
    return NEBULA_OK;
}

nebula_i32 file_create(const char *path)
{
    if (!path || !path[0])
        return NEBULA_INVALID_ARGUMENT;
    return fs_create_data(path, 0, 0);
}

nebula_i32 file_append(const char *path, const void *buffer, nebula_size size)
{
    fs_stat_t stat;
    int fd, got;
    char *combined;
    nebula_size old_size, i;
    nebula_i32 result;

    if (!path || !path[0] || (!buffer && size) || size > 0x7FFFFFFFu)
        return NEBULA_INVALID_ARGUMENT;
    if (fs_stat(path, &stat) < 0)
        return NEBULA_NOT_FOUND;
    old_size = stat.st_size;
    if (old_size > 0x7FFFFFFFu - size)
        return NEBULA_NO_SPACE;
    if (old_size == 0)
        return fs_write_data(path, buffer, (int)size);

    combined = (char *)kmalloc(old_size + size);
    if (!combined)
        return NEBULA_NO_SPACE;
    fd = fs_open(path);
    if (fd < 0) {
        kfree(combined);
        return NEBULA_ERROR;
    }
    got = fs_read(fd, combined, (int)old_size);
    fs_close(fd);
    if (got < 0 || (nebula_size)got != old_size) {
        kfree(combined);
        return NEBULA_ERROR;
    }
    for (i = 0; i < size; ++i)
        combined[old_size + i] = ((const char *)buffer)[i];
    result = fs_write_data(path, combined, (int)(old_size + size));
    kfree(combined);
    return result;
}

nebula_i32 file_copy(const char *source, const char *destination)
{
    if (!source || !destination || !source[0] || !destination[0])
        return NEBULA_INVALID_ARGUMENT;
    return fs_copy_file(source, destination);
}

nebula_i32 file_remove(const char *path)
{
    if (!path || !path[0])
        return NEBULA_INVALID_ARGUMENT;
    return fs_delete(path);
}
