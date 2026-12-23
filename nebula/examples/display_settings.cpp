#include <nebula.h>

struct ApplyData {
    nebula_checkbox_t *animations;
    nebula_label_t *status;
};

static void on_apply(void *userdata)
{
    ApplyData *data = (ApplyData *)userdata;
    ui_label_set_text(data->status,
        ui_checkbox_is_checked(data->animations)
            ? "Animations enabled" : "Animations disabled");
}

int main()
{
    nebula_window_t *window = window_create("Display Settings", 500, 350);
    if (!window) return -1;
    nebula_label_t *title = ui_label_create(window, "Display Settings", 40, 30);
    nebula_checkbox_t *animations =
        ui_checkbox_create(window, "Enable animations", 40, 100);
    nebula_checkbox_t *shadows =
        ui_checkbox_create(window, "Enable shadows", 40, 140);
    nebula_label_t *status = ui_label_create(window, "Ready", 40, 280);
    nebula_button_t *apply = ui_button_create(window, "Apply", 40, 210, 120, 40);
    if (!title || !animations || !shadows || !status || !apply) {
        if (apply) ui_button_destroy(apply);
        if (animations) ui_checkbox_destroy(animations);
        if (shadows) ui_checkbox_destroy(shadows);
        if (title) ui_label_destroy(title);
        if (status) ui_label_destroy(status);
        window_destroy(window);
        return -1;
    }
    ui_label_set_color(title, color_rgb(0, 220, 255));
    ui_checkbox_set_checked(animations, NEBULA_TRUE);
    ui_checkbox_set_checked(shadows, NEBULA_TRUE);
    ApplyData data = {animations, status};
    ui_button_set_callback(apply, on_apply, &data);
    window_show(window);

    nebula_event_t event;
    for (;;) {
        while (event_poll(&event))
            if (event.type == EVENT_KEY_DOWN && event.key == NEBULA_KEY_ESCAPE)
                goto done;
        ui_label_draw(title);
        ui_checkbox_draw(animations);
        ui_checkbox_draw(shadows);
        ui_button_draw(apply);
        ui_label_draw(status);
    }

done:
    ui_button_destroy(apply);
    ui_checkbox_destroy(animations);
    ui_checkbox_destroy(shadows);
    ui_label_destroy(title);
    ui_label_destroy(status);
    window_destroy(window);
    return 0;
}
