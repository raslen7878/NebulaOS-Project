#ifndef SDK_NEBULA_FILE_H
#define SDK_NEBULA_FILE_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef nebula_i32 file_handle_t;

typedef enum {
    FILE_TYPE_UNKNOWN = 0,
    FILE_TYPE_REGULAR = 1,
    FILE_TYPE_DIRECTORY = 2,
    FILE_TYPE_LINK = 3
} file_type_t;

typedef struct {
    nebula_size size;
    nebula_u32 inode;
    file_type_t type;
    nebula_bool read_only;
} file_info_t;

/* Reads advance the open handle. Writes replace the complete file at path. */
file_handle_t file_open(const char *path);
nebula_i32 file_read(file_handle_t file, void *buffer, nebula_size size);
nebula_i32 file_write(const char *path, const void *buffer, nebula_size size);
nebula_i32 file_seek(file_handle_t file, nebula_u32 position);
nebula_i32 file_close(file_handle_t file);
nebula_i32 file_info(const char *path, file_info_t *out_info);
nebula_i32 file_create(const char *path);
nebula_i32 file_append(const char *path, const void *buffer, nebula_size size);
nebula_i32 file_copy(const char *source, const char *destination);
nebula_i32 file_remove(const char *path);

#ifdef __cplusplus
}

namespace Nebula {

enum OpenMode { Read = 1 };

struct FileInfo {
    nebula_size size;
    nebula_u32 inode;
    file_type_t type;
    nebula_bool read_only;
};

class File {
public:
    File() : handle_(-1), path_(0) {}
    ~File() { close(); }

    File(const File &) = delete;
    File &operator=(const File &) = delete;

    File(File &&other) : handle_(other.handle_), path_(other.path_) {
        other.handle_ = -1;
        other.path_ = 0;
    }

    File &operator=(File &&other) {
        if (this != &other) {
            close();
            handle_ = other.handle_;
            path_ = other.path_;
            other.handle_ = -1;
            other.path_ = 0;
        }
        return *this;
    }

    static File open(const char *path, OpenMode mode = Read) {
        File result;
        if (mode == Read && path) {
            result.handle_ = file_open(path);
            if (result.handle_ >= 0)
                result.path_ = path;
        }
        return result;
    }

    static File create(const char *path) {
        File result;
        if (path && file_create(path) >= 0) {
            result.handle_ = file_open(path);
            if (result.handle_ >= 0)
                result.path_ = path;
        }
        return result;
    }

    explicit operator bool() const { return handle_ >= 0; }
    nebula_i32 read(void *buffer, nebula_size size) {
        return file_read(handle_, buffer, size);
    }
    nebula_i32 write(const void *buffer, nebula_size size) {
        return path_ ? file_append(path_, buffer, size) : NEBULA_INVALID_ARGUMENT;
    }
    nebula_i32 write(const char *text) {
        nebula_size length = 0;
        if (!text) return NEBULA_INVALID_ARGUMENT;
        while (text[length]) ++length;
        return write(text, length);
    }
    nebula_i32 seek(nebula_u32 position) { return file_seek(handle_, position); }
    nebula_i32 close() {
        if (handle_ < 0) return NEBULA_OK;
        nebula_i32 result = file_close(handle_);
        handle_ = -1;
        path_ = 0;
        return result;
    }
    FileInfo info() const {
        FileInfo result = {};
        if (path_) {
            file_info_t info;
            if (file_info(path_, &info) == NEBULA_OK) {
                result.size = info.size;
                result.inode = info.inode;
                result.type = info.type;
                result.read_only = info.read_only;
            }
        }
        return result;
    }

    static nebula_i32 copy(const char *source, const char *destination) {
        return file_copy(source, destination);
    }
    static nebula_i32 remove(const char *path) { return file_remove(path); }

private:
    file_handle_t handle_;
    const char *path_;
};

}
#endif

#endif
