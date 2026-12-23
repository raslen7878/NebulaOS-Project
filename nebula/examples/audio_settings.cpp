#include <nebula.h>
#include <stdio.h>

struct AudioSettings {
    nebula_slider_t *volume;
    nebula_label_t *status;
};

static void on_apply(void *userdata)
{
    AudioSettings *settings = (AudioSettings *)userdata;
    char text[64];
    snprintf(text, sizeof(text), "Volume: %d%%",
             (int)ui_slider_get_value(settings->volume));
    ui_label_set_text(settings->status, text);
}

int main()
{
    nebula_window_t *window = window_create("Audio Settings", 500, 350);
    if (!window) return -1;
    nebula_label_t *title = ui_label_create(window, "Audio Settings", 40, 30);
    nebula_label_t *volume_label = ui_label_create(window, "Volume", 40, 90);
    nebula_slider_t *volume = ui_slider_create(window, 40, 130, 300, 30);
    nebula_label_t *status = ui_label_create(window, "Volume: 70%", 40, 200);
    nebula_button_t *apply = ui_button_create(window, "Apply", 40, 250, 120, 40);
    if (!title || !volume_label || !volume || !status || !apply) {
        if (apply) ui_button_destroy(apply);
        if (volume) ui_slider_destroy(volume);
        if (title) ui_label_destroy(title);
        if (volume_label) ui_label_destroy(volume_label);
        if (status) ui_label_destroy(status);
        window_destroy(window);
        return -1;
    }
    ui_label_set_color(title, color_rgb(0, 220, 255));
    ui_slider_set_range(volume, 0, 100);
    ui_slider_set_value(volume, 70);
    AudioSettings settings = {volume, status};
    ui_button_set_callback(apply, on_apply, &settings);
    window_show(window);

    nebula_event_t event;
    for (;;) {
        while (event_poll(&event))
            if (event.type == EVENT_KEY_DOWN && event.key == NEBULA_KEY_ESCAPE)
                goto done;
        ui_label_draw(title);
        ui_label_draw(volume_label);
        ui_slider_draw(volume);
        ui_label_draw(status);
        ui_button_draw(apply);
    }

done:
    ui_button_destroy(apply);
    ui_slider_destroy(volume);
    ui_label_destroy(title);
    ui_label_destroy(volume_label);
    ui_label_destroy(status);
    window_destroy(window);
    return 0;
}
