#include <nebula.h>

int main()
{
    nebula_window_t *window = window_create("Nebula Image Viewer", 800, 500);
    if (!window) return -1;
    window_move(window, 100, 100);

    nebula_image_t *image = ui_image_create(
        window, "/system/wallpapers/nebula.png", 50, 50, 700, 350);
    if (!image) {
        window_destroy(window);
        return -1;
    }
    ui_image_set_scale_mode(image, NEBULA_IMAGE_FIT);
    window_show(window);

    nebula_event_t event;
    for (;;) {
        while (event_poll(&event)) {
            if (event.type == EVENT_KEY_DOWN && event.key == NEBULA_KEY_ESCAPE)
                goto done;
            if (event.type == EVENT_KEY_DOWN && event.key == NEBULA_KEY_RIGHT)
                ui_image_set_source(image, "/system/wallpapers/second.png");
        }
        ui_image_draw(image);
    }

done:
    ui_image_destroy(image);
    window_destroy(window);
    return 0;
}
