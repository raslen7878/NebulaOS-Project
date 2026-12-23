#include <nebula/screen.h>
#include <nebula/color.h>
#include <nebula/file.h>
#include <nebula/directory.h>
#include <nebula/path.h>

#define MAX_ENTRIES 20

void draw_file_explorer(const char *folder_path)
{
    int width = (int)screen_width();
    int height = (int)screen_height();
    screen_clear(COLOR_DARK_BACKGROUND);
    screen_draw_rect(50, 40, (nebula_u32)(width - 100),
                     (nebula_u32)(height - 80), COLOR_WINDOW);
    screen_draw_rect(50, 40, (nebula_u32)(width - 100), 40, COLOR_DARK_PANEL);
    screen_draw_text(65, 53, "NebulaOS File Explorer", COLOR_CYAN);
    screen_draw_text(65, 100, folder_path, COLOR_WHITE);

    auto dir = Nebula::Directory::open(folder_path);
    if (!dir) {
        screen_draw_text(65, 140, "Cannot open directory!", COLOR_RED);
        return;
    }

    int y = 140;
    int count = 0;
    while (dir.has_next() && count < MAX_ENTRIES && y < height - 70) {
        auto entry = dir.next();
        char full_path[512];
        char normalized[512];
        if (!path_join(folder_path, entry.name, full_path, sizeof(full_path)) ||
            !path_normalize(full_path, normalized, sizeof(normalized)))
            continue;

        if (entry.is_directory) {
            screen_draw_text(70, y, "[DIR]", COLOR_CYAN);
        } else {
            screen_draw_text(70, y, "[FILE]", COLOR_WHITE);
            auto file = Nebula::File::open(normalized, Nebula::Read);
            if (file) file.close();
        }
        screen_draw_text(140, y, entry.name, COLOR_WHITE);
        y += 25;
        ++count;
    }
    dir.close();
    screen_draw_text(65, height - 60, "NebulaOS File Explorer", COLOR_CYAN);
}
