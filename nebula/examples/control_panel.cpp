#include <nebula.h>

static void on_apply(void *userdata)
{
    ui_label_set_text((nebula_label_t *)userdata, "Settings applied!");
}

int main()
{
    nebula_window_t *window = window_create("NebulaOS Settings", 600, 400);
    if (!window) return -1;
    nebula_panel_t *panel = ui_panel_create(window, 20, 20, 540, 330);
    nebula_label_t *title = ui_label_create(window, "System Settings", 50, 45);
    nebula_label_t *name_label = ui_label_create(window, "Device Name", 50, 110);
    nebula_input_t *name = ui_input_create(window, 50, 140, 250, 40);
    nebula_label_t *status = ui_label_create(window, "Ready", 50, 250);
    nebula_button_t *apply = ui_button_create(window, "Apply", 50, 200, 120, 40);
    if (!panel || !title || !name_label || !name || !status || !apply) {
        if (apply) ui_button_destroy(apply);
        if (name) ui_input_destroy(name);
        if (title) ui_label_destroy(title);
        if (name_label) ui_label_destroy(name_label);
        if (status) ui_label_destroy(status);
        if (panel) ui_panel_destroy(panel);
        window_destroy(window);
        return -1;
    }

    ui_panel_set_background(panel, color_rgb(25, 30, 45));
    ui_input_set_text(name, "NebulaOS");
    ui_button_set_callback(apply, on_apply, status);
    ui_panel_add(panel, title);
    ui_panel_add(panel, name_label);
    ui_panel_add(panel, name);
    ui_panel_add(panel, status);
    ui_panel_add(panel, apply);
    window_show(window);

    nebula_event_t event;
    for (;;) {
        while (event_poll(&event))
            if (event.type == EVENT_KEY_DOWN && event.key == NEBULA_KEY_ESCAPE)
                goto done;
        ui_panel_draw(panel);
        ui_label_draw(title);
        ui_label_draw(name_label);
        ui_input_draw(name);
        ui_label_draw(status);
        ui_button_draw(apply);
    }

done:
    ui_button_destroy(apply);
    ui_input_destroy(name);
    ui_label_destroy(title);
    ui_label_destroy(name_label);
    ui_label_destroy(status);
    ui_panel_destroy(panel);
    window_destroy(window);
    return 0;
}
