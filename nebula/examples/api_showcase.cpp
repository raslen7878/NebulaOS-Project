#include <nebula/screen.h>
#include <nebula/color.h>
#include <nebula/path.h>
#include <nebula/directory.h>
#include <nebula/file.h>
#include <stdio.h>

using namespace Nebula;

static const char *ROOT_DIR = "/home/user";
static const char *REPORT_DIR = "/home/user/reports";
static const char *REPORT_FILE = "/home/user/reports/system.txt";

static Color BG = color_rgb(12, 15, 28);
static Color PANEL = color_rgb(24, 30, 48);
static Color PRIMARY = color_rgb(0, 220, 255);
static Color TEXT = color_rgb(230, 235, 245);
static Color MUTED = color_rgb(130, 145, 170);
static Color SUCCESS = color_rgb(50, 220, 130);

void draw_interface()
{
    screen_clear(BG);
    screen_draw_rect(0, 0, screen_width(), 55, PANEL);
    screen_draw_text(20, 18, "NEBULA FILE EXPLORER", PRIMARY);
    screen_draw_rect(0, 55, screen_width(), 2, PRIMARY);
    screen_draw_rect(15, 75, screen_width() - 30, 120, PANEL);
    screen_draw_rect(15, 210, screen_width() - 30, 200, PANEL);
    screen_draw_text(30, 90, "SYSTEM INFORMATION", PRIMARY);
    screen_draw_text(30, 125, "Screen:", TEXT);
    screen_draw_text(30, 150, "File Manager", SUCCESS);
    screen_draw_text(15, screen_height() - 30,
                     "NebulaOS | File Explorer Demo", MUTED);
}

void inspect_path()
{
    const char *full_path = path_join(ROOT_DIR, "documents/../config.ini");
    const char *normalized = path_normalize(full_path);
    const char *filename = path_filename(normalized);
    const char *extension = path_extension(normalized);
    const char *directory = path_directory(normalized);
    bool absolute = path_is_absolute(normalized);
    (void)absolute;
    screen_draw_text(30, 235, "PATH INFORMATION", PRIMARY);
    screen_draw_text(30, 265, filename, TEXT);
    screen_draw_text(30, 290, extension, MUTED);
    screen_draw_text(30, 315, directory, MUTED);
}

void inspect_directory()
{
    if (!Directory::exists(ROOT_DIR)) Directory::create_all(ROOT_DIR);
    auto dir = Directory::open(ROOT_DIR);
    if (!dir) return;
    screen_draw_text(30, 340, "DIRECTORY CONTENTS:", PRIMARY);
    int y = 365;
    while (dir.has_next() && y < (int)screen_height() - 35) {
        auto entry = dir.next();
        screen_draw_text(30, y, entry.name, TEXT);
        y += 22;
    }
    dir.close();
}

void create_report()
{
    if (!Directory::exists(REPORT_DIR) && !Directory::create_all(REPORT_DIR))
        return;
    auto file = File::create(REPORT_FILE);
    if (!file) return;
    file.write("NebulaOS System Report\n");
    file.write("======================\n");
    file.write("System: NebulaOS\n");
    file.write("Application: File Explorer Demo\n");
    file.close();
}

void read_report()
{
    auto file = File::open(REPORT_FILE, Read);
    if (!file) return;
    char buffer[256] = {};
    nebula_i32 bytes = file.read(buffer, sizeof(buffer) - 1u);
    if (bytes < 0) bytes = 0;
    buffer[bytes] = '\0';
    screen_draw_text(30, 390, buffer, SUCCESS);
    file.close();
}

void backup_report()
{
    File::copy(REPORT_FILE, "/home/user/reports/system_backup.txt");
}

int main()
{
    draw_interface();
    inspect_path();
    inspect_directory();
    create_report();
    read_report();
    backup_report();
    return 0;
}
