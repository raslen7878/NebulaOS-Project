#ifndef SDK_NEBULA_DIRECTORY_H
#define SDK_NEBULA_DIRECTORY_H

#include "types.h"
#include "file.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef nebula_i32 directory_handle_t;

typedef struct {
    char name[NEBULA_NAME_MAX];
    nebula_size size;
    file_type_t type;
} directory_entry_t;

nebula_i32 directory_create(const char *path);
nebula_i32 directory_create_all(const char *path);
nebula_i32 directory_remove(const char *path); /* succeeds for empty dirs */
nebula_bool directory_exists(const char *path);
directory_handle_t directory_open(const char *path);
/* 1 = entry returned, 0 = end, negative = error. */
nebula_i32 directory_next(directory_handle_t directory,
                          directory_entry_t *out_entry);
nebula_i32 directory_close(directory_handle_t directory);

#ifdef __cplusplus
}

#define INVALID_DIRECTORY_HANDLE ((directory_handle_t)-1)

namespace Nebula {

struct DirectoryEntry {
    char name[NEBULA_NAME_MAX];
    nebula_size size;
    bool is_directory;
};

class Directory {
public:
    Directory() : handle_(-1), cached_(false), ended_(false) {}
    ~Directory() { close(); }
    Directory(const Directory &) = delete;
    Directory &operator=(const Directory &) = delete;
    Directory(Directory &&other)
        : handle_(other.handle_), cached_(other.cached_), ended_(other.ended_),
          entry_(other.entry_) {
        other.handle_ = -1;
        other.cached_ = false;
        other.ended_ = true;
    }
    Directory &operator=(Directory &&other) {
        if (this != &other) {
            close();
            handle_ = other.handle_;
            cached_ = other.cached_;
            ended_ = other.ended_;
            entry_ = other.entry_;
            other.handle_ = -1;
            other.cached_ = false;
            other.ended_ = true;
        }
        return *this;
    }

    static Directory open(const char *path) {
        Directory result;
        result.handle_ = directory_open(path);
        return result;
    }
    static bool exists(const char *path) { return directory_exists(path) != 0; }
    static bool create(const char *path) { return directory_create(path) == NEBULA_OK; }
    static bool create_all(const char *path) {
        return directory_create_all(path) == NEBULA_OK;
    }
    static bool remove(const char *path) { return directory_remove(path) == NEBULA_OK; }

    explicit operator bool() const { return handle_ >= 0; }
    bool has_next() {
        if (handle_ < 0 || ended_) return false;
        if (cached_) return true;
        directory_entry_t raw;
        nebula_i32 result = directory_next(handle_, &raw);
        if (result <= 0) {
            ended_ = true;
            return false;
        }
        nebula_size i = 0;
        while (i + 1u < sizeof(entry_.name) && raw.name[i]) {
            entry_.name[i] = raw.name[i];
            ++i;
        }
        entry_.name[i] = '\0';
        entry_.size = raw.size;
        entry_.is_directory = raw.type == FILE_TYPE_DIRECTORY;
        cached_ = true;
        return true;
    }
    DirectoryEntry next() {
        DirectoryEntry result = {};
        if (!has_next()) return result;
        result = entry_;
        cached_ = false;
        return result;
    }
    nebula_i32 close() {
        if (handle_ < 0) return NEBULA_OK;
        nebula_i32 result = directory_close(handle_);
        handle_ = -1;
        cached_ = false;
        ended_ = true;
        return result;
    }

private:
    directory_handle_t handle_;
    bool cached_;
    bool ended_;
    DirectoryEntry entry_;
};

}
#endif

#endif
