#include <nebula.h>
#include <stdio.h>

struct Installer {
    nebula_progress_t *progress;
    nebula_label_t *status;
};

static void on_install(void *userdata)
{
    Installer *installer = (Installer *)userdata;
    for (int i = 0; i <= 100; i += 10) {
        char text[64];
        ui_progress_set_value(installer->progress, i);
        snprintf(text, sizeof(text), "Installing... %d%%", i);
        ui_label_set_text(installer->status, text);
        ui_progress_draw(installer->progress);
        ui_label_draw(installer->status);
    }
    ui_label_set_text(installer->status, "Installation complete!");
    ui_label_draw(installer->status);
}

int main()
{
    nebula_window_t *window = window_create("NebulaOS Installer", 500, 300);
    if (!window) return -1;
    nebula_label_t *title = ui_label_create(window, "Installing NebulaOS", 40, 30);
    nebula_progress_t *progress = ui_progress_create(window, 40, 110, 350, 25);
    nebula_label_t *status = ui_label_create(window, "Ready to install", 40, 160);
    nebula_button_t *install = ui_button_create(window, "Install", 40, 210, 120, 40);
    if (!title || !progress || !status || !install) {
        if (install) ui_button_destroy(install);
        if (progress) ui_progress_destroy(progress);
        if (title) ui_label_destroy(title);
        if (status) ui_label_destroy(status);
        window_destroy(window);
        return -1;
    }
    ui_label_set_color(title, color_rgb(0, 220, 255));
    ui_progress_set_value(progress, 0);
    ui_progress_set_color(progress, color_rgb(0, 220, 255));
    Installer installer = {progress, status};
    ui_button_set_callback(install, on_install, &installer);
    window_show(window);

    nebula_event_t event;
    for (;;) {
        while (event_poll(&event))
            if (event.type == EVENT_KEY_DOWN && event.key == NEBULA_KEY_ESCAPE)
                goto done;
        ui_label_draw(title);
        ui_progress_draw(progress);
        ui_label_draw(status);
        ui_button_draw(install);
    }

done:
    ui_button_destroy(install);
    ui_progress_destroy(progress);
    ui_label_destroy(title);
    ui_label_destroy(status);
    window_destroy(window);
    return 0;
}
