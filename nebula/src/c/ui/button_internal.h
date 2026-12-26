#ifndef NEBULA_UI_BUTTON_INTERNAL_H
#define NEBULA_UI_BUTTON_INTERNAL_H

#include "../../../include/nebula/event.h"
#include "../../../include/nebula/window.h"

void ui_button_dispatch_event(const nebula_event_t *event);
void ui_button_draw_window(nebula_window_t *window);
void ui_button_click_window(nebula_window_t *window, nebula_i32 x, nebula_i32 y);
void ui_button_release_window(nebula_window_t *window);
int ui_button_release_press(void);

#endif
