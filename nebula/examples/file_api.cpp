#include <nebula/file.h>

using namespace Nebula;

void load_config()
{
    auto file = File::open("/system/config.ini", Read);
    if (!file)
        return;

    char buffer[1024];
    auto bytes = file.read(buffer, sizeof(buffer));
    (void)bytes;
    file.close();
}

void save_config()
{
    auto file = File::create("/home/user/config.ini");
    if (!file)
        return;

    file.write("theme=dark\n");
    file.write("animations=true\n");
    file.close();
}

void inspect_and_manage_files()
{
    auto file = File::open("/system/kernel.bin", Read);
    if (file) {
        auto info = file.info();
        (void)info.size;
    }

    File::copy("/home/user/file.txt", "/home/user/backup/file.txt");
    File::remove("/home/user/old.txt");
}
