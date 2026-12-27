#ifndef SDK_NEBULA_PATH_H
#define SDK_NEBULA_PATH_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

nebula_bool path_join(const char *base, const char *child,
                      char *out_path, nebula_size capacity);
nebula_bool path_normalize(const char *path, char *out_path,
                           nebula_size capacity);
const char *path_extension(const char *path); /* points inside path, or "" */
const char *path_filename(const char *path);  /* points inside path */
nebula_bool path_directory(const char *path, char *out_path,
                           nebula_size capacity);
nebula_bool path_is_absolute(const char *path);

#ifdef __cplusplus
}

/* Convenience form; valid until the next path_directory() call. */
inline const char *path_directory(const char *path)
{
    static char result[NEBULA_PATH_MAX];
    return path_directory(path, result, sizeof(result)) ? result : "";
}

inline const char *path_join(const char *base, const char *child)
{
    static char result[NEBULA_PATH_MAX];
    return path_join(base, child, result, sizeof(result)) ? result : "";
}

inline const char *path_normalize(const char *path)
{
    static char result[NEBULA_PATH_MAX];
    return path_normalize(path, result, sizeof(result)) ? result : "";
}
#endif

#endif
