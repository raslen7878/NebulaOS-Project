#include <nebula.h>

int main()
{
    auto bg = color_rgb(12, 15, 28);
    auto cyan = color_rgb(0, 220, 255);
    nebula_event_t event;

    while (true) {
        while (event_poll(&event)) {
            switch (event.type) {
            case EVENT_KEY_DOWN:
                if (event.key == NEBULA_KEY_ESCAPE) return 0;
                break;
            case EVENT_MOUSE_MOVE:
            case EVENT_MOUSE_DOWN:
            case EVENT_MOUSE_UP:
            case EVENT_MOUSE_SCROLL:
                /* Update app input state from event.x/y/button/scroll. */
                break;
            case EVENT_WINDOW_CLOSE:
                if (event.window_id == 0u) return 0;
                break;
            default:
                break;
            }
        }
        screen_clear(bg);
        screen_draw_text(20, 20, "NEBULA EVENT SYSTEM", cyan);
    }
}
