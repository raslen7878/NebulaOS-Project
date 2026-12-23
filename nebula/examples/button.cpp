#include <nebula.h>

static void on_click(void *userdata)
{
    nebula_color_t color = *(nebula_color_t *)userdata;
    screen_clear(color);
}

int main()
{
    auto window = window_create("Nebula App", 500, 350);
    if (!window) return -1;
    auto clear_color = color_rgb(20, 20, 30);
    auto button = ui_button_create(window, "Clear Screen", 50, 50, 150, 45);
    if (!button) {
        window_destroy(window);
        return -1;
    }
    ui_button_set_callback(button, on_click, &clear_color);
    window_show(window);

    nebula_event_t event;
    while (true) {
        ui_button_draw(button);
        while (event_poll(&event)) {
            if (event.type == EVENT_KEY_DOWN && event.key == NEBULA_KEY_ESCAPE)
                goto done;
        }
    }
done:
    ui_button_draw(button);
    ui_button_destroy(button);
    window_destroy(window);
    return 0;
}
