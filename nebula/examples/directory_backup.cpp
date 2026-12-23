#include <nebula/file.h>
#include <nebula/directory.h>
#include <stdio.h>

using namespace Nebula;

void backup_directory(const char *source_path, const char *backup_path)
{
    if (!Directory::exists(backup_path) && !Directory::create_all(backup_path))
        return;

    auto dir = Directory::open(source_path);
    if (!dir)
        return;

    while (dir.has_next()) {
        auto entry = dir.next();
        if (entry.is_directory)
            continue;

        char source[512];
        char destination[512];
        snprintf(source, sizeof(source), "%s/%s", source_path, entry.name);
        snprintf(destination, sizeof(destination), "%s/%s", backup_path, entry.name);

        auto input = File::open(source, Read);
        if (!input)
            continue;
        auto output = File::create(destination);
        if (!output) {
            input.close();
            continue;
        }

        char buffer[4096];
        while (true) {
            auto bytes = input.read(buffer, sizeof(buffer));
            if (bytes <= 0)
                break;
            if (output.write(buffer, (nebula_size)bytes) < 0)
                break;
        }
        input.close();
        output.close();
    }
    dir.close();
}
