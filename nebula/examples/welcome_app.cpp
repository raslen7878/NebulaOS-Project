#include <nebula.h>

static void on_start(void *userdata)
{
    nebula_label_t *label = (nebula_label_t *)userdata;
    ui_label_set_text(label, "NebulaOS Started!");
    ui_label_set_color(label, color_rgb(0, 255, 120));
}

int main()
{
    nebula_window_t *window = window_create("NebulaOS Welcome", 600, 400);
    if (!window) return -1;

    nebula_label_t *title = ui_label_create(window, "Welcome to NebulaOS", 50, 40);
    nebula_label_t *status = ui_label_create(window, "System Ready", 50, 100);
    nebula_button_t *button = ui_button_create(window, "Start", 50, 160, 140, 45);
    if (!title || !status || !button) {
        if (button) ui_button_destroy(button);
        if (title) ui_label_destroy(title);
        if (status) ui_label_destroy(status);
        window_destroy(window);
        return -1;
    }
    ui_label_set_color(title, color_rgb(0, 220, 255));
    ui_button_set_callback(button, on_start, status);
    window_show(window);

    nebula_event_t event;
    for (;;) {
        while (event_poll(&event))
            if (event.type == EVENT_KEY_DOWN && event.key == NEBULA_KEY_ESCAPE)
                goto done;
        ui_label_draw(title);
        ui_label_draw(status);
        ui_button_draw(button);
    }

done:
    ui_button_destroy(button);
    ui_label_destroy(title);
    ui_label_destroy(status);
    window_destroy(window);
    return 0;
}
