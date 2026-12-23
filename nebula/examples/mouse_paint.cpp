#include <nebula/mouse.h>
#include <nebula/screen.h>
#include <nebula/color.h>

int main()
{
    int brush_size = 5;
    auto bg = color_rgb(12, 15, 28);
    auto brush = color_rgb(0, 220, 255);
    auto panel = color_rgb(25, 32, 50);
    auto white = color_rgb(240, 245, 255);
    screen_clear(bg);

    while (true) {
        nebula_i32 x = 0, y = 0;
        mouse_get_position(&x, &y);
        screen_draw_rect(0, 0, screen_width(), 45, panel);
        screen_draw_text(15, 15, "NEBULA PAINT", brush);

        if (mouse_is_pressed(MOUSE_BUTTON_LEFT) && y >= 45)
            screen_draw_rect(x, y, (nebula_u32)brush_size,
                             (nebula_u32)brush_size, brush);
        if (mouse_is_pressed(MOUSE_BUTTON_RIGHT))
            screen_clear(bg);

        nebula_i32 scroll = mouse_scroll();
        if (scroll > 0 && brush_size < 30) ++brush_size;
        if (scroll < 0 && brush_size > 1) --brush_size;
        screen_draw_rect(x, y, 3, 3, white);
    }
    return 0;
}
