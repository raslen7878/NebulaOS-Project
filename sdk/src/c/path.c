#include "../../include/nebula/path.h"

static nebula_size path_length(const char *path)
{
    nebula_size n = 0u;
    if (path)
        while (path[n]) ++n;
    return n;
}

static int is_separator(char c) { return c == '/'; }

nebula_bool path_is_absolute(const char *path)
{
    return path && path[0] == '/' ? NEBULA_TRUE : NEBULA_FALSE;
}

nebula_bool path_normalize(const char *path, char *out_path,
                          nebula_size capacity)
{
    nebula_size marks[NEBULA_PATH_MAX / 2u + 1u];
    nebula_size mark_count = 0u, input = 0u, output = 0u, length;
    int absolute;
    if (!path || !out_path || !capacity)
        return NEBULA_FALSE;
    length = path_length(path);
    if (length >= NEBULA_PATH_MAX)
        return NEBULA_FALSE;
    absolute = path_is_absolute(path);
    if (absolute) {
        if (capacity < 2u) return NEBULA_FALSE;
        out_path[output++] = '/';
    }
    while (input < length) {
        nebula_size start, part_length;
        while (input < length && is_separator(path[input])) ++input;
        start = input;
        while (input < length && !is_separator(path[input])) ++input;
        part_length = input - start;
        if (!part_length) continue;
        if (part_length == 1u && path[start] == '.') continue;
        if (part_length == 2u && path[start] == '.' && path[start + 1u] == '.') {
            if (mark_count &&
                !(output >= marks[mark_count - 1u] + 2u &&
                  out_path[marks[mark_count - 1u]] == '.' &&
                  out_path[marks[mark_count - 1u] + 1u] == '.')) {
                output = marks[--mark_count];
                if (output > (nebula_size)absolute && out_path[output - 1u] == '/')
                    --output;
            } else if (!absolute) {
                nebula_size mark = output;
                if (output && out_path[output - 1u] != '/') {
                    if (output + 1u >= capacity) return NEBULA_FALSE;
                    out_path[output++] = '/';
                }
                marks[mark_count++] = mark;
                if (output + 2u >= capacity) return NEBULA_FALSE;
                out_path[output++] = '.';
                out_path[output++] = '.';
            }
            continue;
        }
        {
            nebula_size mark = output;
            if (output && out_path[output - 1u] != '/') {
                if (output + 1u >= capacity) return NEBULA_FALSE;
                out_path[output++] = '/';
            } else if (absolute && output == 1u && mark_count) {
                /* no-op; the existing root separator is reused */
            }
            if (mark_count >= sizeof(marks) / sizeof(marks[0]) ||
                output + part_length >= capacity)
                return NEBULA_FALSE;
            marks[mark_count++] = mark;
            while (part_length--)
                out_path[output++] = path[start++];
        }
    }
    if (!output) {
        if (capacity < 2u) return NEBULA_FALSE;
        out_path[output++] = absolute ? '/' : '.';
    }
    out_path[output] = '\0';
    return NEBULA_TRUE;
}

nebula_bool path_join(const char *base, const char *child,
                     char *out_path, nebula_size capacity)
{
    nebula_size a, b, need;
    if (!base || !child || !out_path || !capacity)
        return NEBULA_FALSE;
    if (path_is_absolute(child))
        return path_normalize(child, out_path, capacity);
    a = path_length(base);
    b = path_length(child);
    need = a + b + 2u;
    if (need > capacity || a + b + 1u >= NEBULA_PATH_MAX)
        return NEBULA_FALSE;
    {
        char joined[NEBULA_PATH_MAX];
        nebula_size i, n = 0u;
        for (i = 0; i < a; ++i) joined[n++] = base[i];
        if (n && joined[n - 1u] != '/') joined[n++] = '/';
        for (i = 0; i < b; ++i) joined[n++] = child[i];
        joined[n] = '\0';
        return path_normalize(joined, out_path, capacity);
    }
}

const char *path_filename(const char *path)
{
    const char *filename = path;
    if (!path) return "";
    while (*path) {
        if (*path == '/' && path[1]) filename = path + 1;
        ++path;
    }
    return filename;
}

const char *path_extension(const char *path)
{
    const char *filename, *dot = 0;
    if (!path) return "";
    filename = path_filename(path);
    while (*filename) {
        if (*filename == '.') dot = filename;
        ++filename;
    }
    return dot && dot != path_filename(path) ? dot : "";
}

nebula_bool path_directory(const char *path, char *out_path,
                          nebula_size capacity)
{
    nebula_size length, end;
    if (!path || !out_path || !capacity)
        return NEBULA_FALSE;
    length = path_length(path);
    end = length;
    while (end && path[end - 1u] == '/') --end;
    while (end && path[end - 1u] != '/') --end;
    if (!end) {
        if (capacity < 2u) return NEBULA_FALSE;
        out_path[0] = '.'; out_path[1] = '\0';
        return NEBULA_TRUE;
    }
    if (end == 1u) {
        if (capacity < 2u) return NEBULA_FALSE;
        out_path[0] = '/'; out_path[1] = '\0';
        return NEBULA_TRUE;
    }
    if (end >= capacity) return NEBULA_FALSE;
    while (end && path[end - 1u] == '/') --end;
    {
        nebula_size i;
        for (i = 0; i < end; ++i) out_path[i] = path[i];
        out_path[end] = '\0';
    }
    return NEBULA_TRUE;
}
