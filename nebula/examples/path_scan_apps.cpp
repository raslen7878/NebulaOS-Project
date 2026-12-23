#include <nebula/file.h>
#include <nebula/directory.h>
#include <nebula/path.h>
#include <string.h>

#define MAX_APPS 128

struct AppInfo {
    char filename[256];
    char full_path[512];
    char extension[32];
};

static bool copy_text(char *destination, unsigned int capacity,
                      const char *source)
{
    unsigned int i = 0;
    if (!destination || !source || !capacity) return false;
    while (source[i] && i + 1 < capacity) {
        destination[i] = source[i];
        ++i;
    }
    destination[i] = '\0';
    return source[i] == '\0';
}

int scan_applications(AppInfo *apps, int max_apps)
{
    const char *apps_path = "/system/apps";
    const char *backup_path = "/system/apps/backup";
    if (!apps || max_apps <= 0) return -1;
    if (!directory_exists(backup_path) && !directory_create(backup_path))
        return -1;

    auto dir = Nebula::Directory::open(apps_path);
    if (!dir) return -1;
    int count = 0;
    while (dir.has_next()) {
        auto entry = dir.next();
        if (entry.is_directory || count >= max_apps) continue;
        const char *extension = path_extension(entry.name);
        if (strcmp(extension, ".bin") != 0) continue;
        if (!path_join(apps_path, entry.name, apps[count].full_path,
                       sizeof(apps[count].full_path)))
            continue;

        char normalized[512];
        if (!path_normalize(apps[count].full_path, normalized, sizeof(normalized)))
            continue;
        if (!copy_text(apps[count].full_path, sizeof(apps[count].full_path), normalized) ||
            !copy_text(apps[count].filename, sizeof(apps[count].filename),
                       path_filename(apps[count].full_path)) ||
            !copy_text(apps[count].extension, sizeof(apps[count].extension), extension))
            continue;

        auto file = Nebula::File::open(apps[count].full_path, Nebula::Read);
        if (!file) continue;
        file.close();
        ++count;
    }
    dir.close();
    return count;
}
