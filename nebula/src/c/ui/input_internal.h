#ifndef NEBULA_UI_INPUT_INTERNAL_H
#define NEBULA_UI_INPUT_INTERNAL_H

#include "../../../include/nebula/event.h"
#include "../../../include/nebula/window.h"

void ui_input_dispatch_event(const nebula_event_t *event);
void ui_input_draw_window(nebula_window_t *window);
void ui_input_click_window(nebula_window_t *window, nebula_i32 x, nebula_i32 y);
int ui_input_key_window(nebula_window_t *window, char key);
void ui_input_release_window(nebula_window_t *window);

#endif
