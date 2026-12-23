#include <nebula/keyboard.h>
#include <nebula/screen.h>
#include <nebula/color.h>

using namespace Nebula;

int main()
{
    char buffer[512] = {};
    int length = 0;
    auto bg = color_rgb(12, 15, 28);
    auto text = color_rgb(230, 235, 245);
    auto accent = color_rgb(0, 220, 255);

    while (true) {
        char c = keyboard_get_char();
        if (keyboard_is_pressed(NEBULA_KEY_ESCAPE)) break;

        if (c != '\0' && length < (int)sizeof(buffer) - 1) {
            if (c == '\b') {
                if (length > 0) buffer[--length] = '\0';
            } else {
                buffer[length++] = c;
                buffer[length] = '\0';
            }
        }

        screen_clear(bg);
        screen_draw_rect(0, 0, screen_width(), 45, accent);
        screen_draw_text(15, 15, "NEBULA TEXT EDITOR", bg);
        screen_draw_text(15, 65, buffer, text);
    }
    return 0;
}
