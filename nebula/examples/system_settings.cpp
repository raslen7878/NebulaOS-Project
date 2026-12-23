#include <nebula.h>

struct Settings {
    nebula_switch_t *wifi;
    nebula_switch_t *bluetooth;
    nebula_checkbox_t *animations;
    nebula_label_t *status;
};

static void on_apply(void *userdata)
{
    Settings *settings = (Settings *)userdata;
    bool wifi_enabled = ui_switch_get_state(settings->wifi) != 0;
    bool bluetooth_enabled = ui_switch_get_state(settings->bluetooth) != 0;
    bool animations_enabled = ui_checkbox_is_checked(settings->animations) != 0;
    if (wifi_enabled && bluetooth_enabled)
        ui_label_set_text(settings->status, "Wi-Fi + Bluetooth ON");
    else if (animations_enabled)
        ui_label_set_text(settings->status, "Animations ON");
    else
        ui_label_set_text(settings->status, "Settings updated");
}

int main()
{
    nebula_window_t *window = window_create("System Settings", 550, 400);
    if (!window) return -1;
    nebula_label_t *title = ui_label_create(window, "System Settings", 40, 30);
    nebula_switch_t *wifi = ui_switch_create(window, "Wi-Fi", 40, 100);
    nebula_switch_t *bluetooth = ui_switch_create(window, "Bluetooth", 40, 150);
    nebula_checkbox_t *animations =
        ui_checkbox_create(window, "Enable animations", 40, 210);
    nebula_label_t *status = ui_label_create(window, "Ready", 40, 290);
    nebula_button_t *apply = ui_button_create(window, "Apply", 40, 330, 120, 40);
    if (!title || !wifi || !bluetooth || !animations || !status || !apply) {
        if (apply) ui_button_destroy(apply);
        if (wifi) ui_switch_destroy(wifi);
        if (bluetooth) ui_switch_destroy(bluetooth);
        if (animations) ui_checkbox_destroy(animations);
        if (title) ui_label_destroy(title);
        if (status) ui_label_destroy(status);
        window_destroy(window);
        return -1;
    }
    ui_label_set_color(title, color_rgb(0, 220, 255));
    ui_switch_set_state(wifi, NEBULA_TRUE);
    ui_switch_set_state(bluetooth, NEBULA_FALSE);
    ui_checkbox_set_checked(animations, NEBULA_TRUE);
    Settings settings = {wifi, bluetooth, animations, status};
    ui_button_set_callback(apply, on_apply, &settings);
    window_show(window);

    nebula_event_t event;
    for (;;) {
        while (event_poll(&event))
            if (event.type == EVENT_KEY_DOWN && event.key == NEBULA_KEY_ESCAPE)
                goto done;
        ui_label_draw(title);
        ui_switch_draw(wifi);
        ui_switch_draw(bluetooth);
        ui_checkbox_draw(animations);
        ui_button_draw(apply);
        ui_label_draw(status);
    }

done:
    ui_button_destroy(apply);
    ui_switch_destroy(wifi);
    ui_switch_destroy(bluetooth);
    ui_checkbox_destroy(animations);
    ui_label_destroy(title);
    ui_label_destroy(status);
    window_destroy(window);
    return 0;
}
