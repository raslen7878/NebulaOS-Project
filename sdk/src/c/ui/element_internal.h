#ifndef NEBULA_UI_ELEMENT_INTERNAL_H
#define NEBULA_UI_ELEMENT_INTERNAL_H

#include "../../../include/nebula/window.h"

int ui_button_internal_info(void *element, nebula_window_t **window,
                            nebula_i32 *x, nebula_i32 *y);
void ui_button_internal_move(void *element, nebula_i32 x, nebula_i32 y);
int ui_label_internal_info(void *element, nebula_window_t **window,
                           nebula_i32 *x, nebula_i32 *y);
void ui_label_internal_move(void *element, nebula_i32 x, nebula_i32 y);
int ui_input_internal_info(void *element, nebula_window_t **window,
                           nebula_i32 *x, nebula_i32 *y);
void ui_input_internal_move(void *element, nebula_i32 x, nebula_i32 y);
int ui_checkbox_internal_info(void *element, nebula_window_t **window,
                              nebula_i32 *x, nebula_i32 *y);
void ui_checkbox_internal_move(void *element, nebula_i32 x, nebula_i32 y);
int ui_switch_internal_info(void *element, nebula_window_t **window,
                            nebula_i32 *x, nebula_i32 *y);
void ui_switch_internal_move(void *element, nebula_i32 x, nebula_i32 y);
int ui_slider_internal_info(void *element, nebula_window_t **window,
                            nebula_i32 *x, nebula_i32 *y);
void ui_slider_internal_move(void *element, nebula_i32 x, nebula_i32 y);
int ui_progress_internal_info(void *element, nebula_window_t **window,
                              nebula_i32 *x, nebula_i32 *y);
void ui_progress_internal_move(void *element, nebula_i32 x, nebula_i32 y);
int ui_progress_animate(void);
void ui_progress_release_window(nebula_window_t *window);
void ui_label_release_window(nebula_window_t *window);
void ui_panel_release_window(nebula_window_t *window);
void ui_panel_draw_window(nebula_window_t *window);
void ui_label_draw_window(nebula_window_t *window);
void ui_progress_draw_window(nebula_window_t *window);
void ui_image_draw_window(nebula_window_t *window);
void ui_image_release_window(nebula_window_t *window);
int ui_image_internal_info(void *element, nebula_window_t **window,
                           nebula_i32 *x, nebula_i32 *y);
void ui_image_internal_move(void *element, nebula_i32 x, nebula_i32 y);

#endif
