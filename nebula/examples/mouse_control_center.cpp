#include <nebula/screen.h>
#include <nebula/color.h>
#include <nebula/directory.h>
#include <nebula/file.h>
#include <nebula/keyboard.h>
#include <nebula/mouse.h>

using namespace Nebula;

static Color BG = color_rgb(10, 13, 25);
static Color PANEL = color_rgb(25, 32, 50);
static Color CYAN = color_rgb(0, 220, 255);
static Color WHITE = color_rgb(240, 245, 255);
static int selected = 0;
static const char *menu[] = {"Screen Information", "File Explorer",
                             "Create Report", "Exit"};
static const int MENU_COUNT = 4;

static void draw_interface()
{
    screen_clear(BG);
    screen_draw_rect(0, 0, screen_width(), 55, PANEL);
    screen_draw_text(20, 20, "NEBULA DESKTOP MANAGER", CYAN);
    for (int i = 0; i < MENU_COUNT; ++i) {
        int y = 90 + i * 55;
        screen_draw_rect(20, y - 8, 250, 40, i == selected ? CYAN : PANEL);
        screen_draw_text(32, y + 4, menu[i], i == selected ? BG : WHITE);
    }
}

static void show_screen_info()
{
    screen_clear(BG);
    screen_draw_text(20, 30, "SCREEN INFORMATION", CYAN);
    screen_draw_text(20, 80, "Display information", WHITE);
}

static void explore_files()
{
    auto dir = Directory::open("/home/user");
    if (!dir) return;
    screen_clear(BG);
    screen_draw_text(20, 30, "FILE EXPLORER", CYAN);
    int y = 75;
    while (dir.has_next() && y < (int)screen_height() - 40) {
        auto entry = dir.next();
        screen_draw_text(30, y, entry.name, WHITE);
        y += 25;
    }
    dir.close();
}

static void create_report()
{
    if (!Directory::exists("/home/user/reports") &&
        !Directory::create_all("/home/user/reports")) return;
    auto file = File::create("/home/user/reports/system.txt");
    if (!file) return;
    file.write("NebulaOS System Report\n");
    file.write("Control Center is running.\n");
    file.close();
}

int main()
{
    bool previous_left = false;
    bool previous_up = false;
    bool previous_down = false;
    bool previous_enter = false;
    bool previous_escape = false;
    while (true) {
        nebula_i32 x = 0, y = 0;
        mouse_get_position(&x, &y);
        bool left = mouse_is_pressed(MOUSE_BUTTON_LEFT) != 0;
        bool up = keyboard_is_pressed(NEBULA_KEY_UP) != 0;
        bool down = keyboard_is_pressed(NEBULA_KEY_DOWN) != 0;
        bool enter = keyboard_is_pressed(NEBULA_KEY_ENTER) != 0;
        bool escape = keyboard_is_pressed(NEBULA_KEY_ESCAPE) != 0;
        bool activate = false;

        if (left && !previous_left) {
            for (int i = 0; i < MENU_COUNT; ++i) {
                int button_y = 82 + i * 55;
                if (x >= 20 && x <= 270 && y >= button_y && y <= button_y + 40)
                    selected = i;
            }
            if (x >= 20 && x <= 270 && y >= 82 &&
                y <= 82 + (MENU_COUNT - 1) * 55 + 40)
                activate = true;
        }
        if (down && !previous_down && selected < MENU_COUNT - 1) ++selected;
        if (up && !previous_up && selected > 0) --selected;
        draw_interface();

        if ((enter && !previous_enter) || activate) {
            switch (selected) {
            case 0: show_screen_info(); break;
            case 1: explore_files(); break;
            case 2: create_report(); break;
            case 3: return 0;
            }
        }
        if (escape && !previous_escape) return 0;
        previous_left = left;
        previous_up = up;
        previous_down = down;
        previous_enter = enter;
        previous_escape = escape;
    }
}
