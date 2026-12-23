#include "../include/app_files.h"
#include "../include/string.h"
#include "../include/desktop.h"

int app_file_open(const char *path)
{
    return (!path || path[0] != '/') ? -1 : fs_open(path);
}

int app_file_close(int handle)
{
    return handle < 0 ? -1 : fs_close(handle);
}

int app_file_seek(int handle, uint32_t offset)
{
    return handle < 0 ? -1 : fs_seek(handle, offset);
}

int app_file_read_handle(int handle, void *buffer, uint32_t capacity,
                         uint32_t *bytes_read)
{
    int amount;
    if (bytes_read) *bytes_read = 0;
    if (handle < 0 || !buffer || !capacity) return -1;
    amount = fs_read(handle, (char *)buffer,
                     capacity > 0x7FFFFFFFu ? 0x7FFFFFFF : (int)capacity);
    if (amount < 0) return -1;
    if (bytes_read) *bytes_read = (uint32_t)amount;
    return 0;
}

int app_file_read(const char *path, void *buffer, uint32_t capacity,
                  uint32_t *bytes_read)
{
    int fd, rc;
    if (bytes_read) *bytes_read = 0;
    if (!path || !buffer || !capacity || path[0] != '/') return -1;
    fd = app_file_open(path);
    if (fd < 0) return -1;
    rc = app_file_read_handle(fd, buffer, capacity, bytes_read);
    (void)app_file_close(fd);
    return rc;
}

int app_file_load_text(const char *path, char *buffer, uint32_t capacity,
                       uint32_t *length)
{
    uint32_t amount;
    fs_stat_t st;
    if (length) *length = 0;
    if (!buffer || capacity < 1u || app_file_stat(path, &st) < 0 ||
        (st.st_mode & S_IFMT) != S_IFREG)
        return -1;
    if (capacity == 1u) {
        buffer[0] = '\0';
        if (length) *length = 0;
        return st.st_size ? 1 : 0;
    }
    if (app_file_read(path, buffer, capacity - 1u, &amount) < 0)
        return -1;
    buffer[amount] = '\0';
    if (length) *length = amount;
    return st.st_size >= capacity ? 1 : 0;
}

int app_file_save(const char *path, const void *data, uint32_t length)
{
    if (!path || path[0] != '/' || (!data && length) || length > 0x7FFFFFFFu)
        return -1;
    return fs_write_data(path, data, (int)length);
}

int app_file_save_text(const char *path, const char *text)
{
    if (!text) return -1;
    return app_file_save(path, text, (uint32_t)strlen(text));
}

int app_file_create(const char *path, const void *data, uint32_t length)
{
    if (!path || path[0] != '/' || (!data && length) || length > 0x7FFFFFFFu)
        return -1;
    return fs_create_data(path, data, (int)length);
}

int app_file_stat(const char *path, fs_stat_t *stat)
{
    if (!path || path[0] != '/' || !stat) return -1;
    return fs_stat(path, stat);
}

int app_file_list(const char *path, fs_dirent_t *entries, int capacity)
{
    if (!path || path[0] != '/' || !entries || capacity <= 0) return -1;
    return fs_readdir(path, entries, capacity);
}

int app_file_join(const char *directory, const char *name, char *out,
                  uint32_t capacity)
{
    uint32_t d, n, pos;
    if (!directory || !name || !out || !capacity || directory[0] != '/' ||
        name[0] == '/' || !name[0])
        return -1;
    d = (uint32_t)strlen(directory);
    n = (uint32_t)strlen(name);
    if (d + n + 2u > capacity) return -1;
    memcpy(out, directory, d);
    pos = d;
    if (pos > 1u && out[pos - 1u] == '/') --pos;
    if (pos == 0u || out[pos - 1u] != '/') out[pos++] = '/';
    memcpy(out + pos, name, n + 1u);
    return 0;
}

int app_file_choose(const char *start_path,
                    app_file_picker_callback_t callback, void *context)
{
    return desktop_file_picker_open(start_path, callback, context);
}
