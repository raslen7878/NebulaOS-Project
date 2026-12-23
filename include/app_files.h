#ifndef NEBULA_APP_FILES_H
#define NEBULA_APP_FILES_H

#include "fs.h"

/* Small, stable file API for applications. All paths are absolute VFS paths. */
int app_file_open(const char *path);
int app_file_close(int handle);
int app_file_seek(int handle, uint32_t offset);
int app_file_read_handle(int handle, void *buffer, uint32_t capacity,
                         uint32_t *bytes_read);
int app_file_read(const char *path, void *buffer, uint32_t capacity,
                  uint32_t *bytes_read);
int app_file_load_text(const char *path, char *buffer, uint32_t capacity,
                       uint32_t *length);
int app_file_save(const char *path, const void *data, uint32_t length);
int app_file_save_text(const char *path, const char *text);
int app_file_create(const char *path, const void *data, uint32_t length);
int app_file_stat(const char *path, fs_stat_t *stat);
int app_file_list(const char *path, fs_dirent_t *entries, int capacity);
int app_file_join(const char *directory, const char *name, char *out,
                  uint32_t capacity);
typedef void (*app_file_picker_callback_t)(const char *path, void *context);
/* Opens the desktop file chooser and returns immediately. The callback gets
 * the selected absolute path, or NULL if the chooser is cancelled. The path
 * is valid only during the callback; copy it if it must be retained. */
int app_file_choose(const char *start_path,
                    app_file_picker_callback_t callback, void *context);

#endif
