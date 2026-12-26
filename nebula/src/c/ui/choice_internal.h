#ifndef NEBULA_UI_CHOICE_INTERNAL_H
#define NEBULA_UI_CHOICE_INTERNAL_H

#include "../../../include/nebula/event.h"
#include "../../../include/nebula/window.h"

/* (x, y) in screen coordinates; both return 1 when the click was used */
int ui_choice_click_window(nebula_window_t *window, nebula_i32 x, nebula_i32 y);
int ui_choice_dispatch_event(const nebula_event_t *event);
void ui_choice_draw_window(nebula_window_t *window);
void ui_choice_release_window(nebula_window_t *window);

#endif
