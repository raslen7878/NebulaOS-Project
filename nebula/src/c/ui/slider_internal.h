#ifndef NEBULA_UI_SLIDER_INTERNAL_H
#define NEBULA_UI_SLIDER_INTERNAL_H

#include "../../../include/nebula/event.h"
#include "../../../include/nebula/window.h"

void ui_slider_dispatch_event(const nebula_event_t *event);
void ui_slider_draw_window(nebula_window_t *window);
void ui_slider_click_window(nebula_window_t *window, nebula_i32 x, nebula_i32 y);
void ui_slider_release_window(nebula_window_t *window);
int ui_slider_drag(nebula_i32 x);
void ui_slider_release_drag(void);
int ui_slider_internal_info(void *element, nebula_window_t **window,
                            nebula_i32 *x, nebula_i32 *y);
void ui_slider_internal_move(void *element, nebula_i32 x, nebula_i32 y);

#endif
