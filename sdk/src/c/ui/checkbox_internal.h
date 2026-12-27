#ifndef NEBULA_UI_CHECKBOX_INTERNAL_H
#define NEBULA_UI_CHECKBOX_INTERNAL_H

#include "../../../include/nebula/event.h"
#include "../../../include/nebula/window.h"

void ui_checkbox_dispatch_event(const nebula_event_t *event);
void ui_checkbox_draw_window(nebula_window_t *window);
void ui_checkbox_click_window(nebula_window_t *window, nebula_i32 x, nebula_i32 y);
void ui_checkbox_release_window(nebula_window_t *window);
int ui_checkbox_internal_info(void *element, nebula_window_t **window,
                              nebula_i32 *x, nebula_i32 *y);
void ui_checkbox_internal_move(void *element, nebula_i32 x, nebula_i32 y);

#endif
