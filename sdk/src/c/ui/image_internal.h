#ifndef NEBULA_UI_IMAGE_INTERNAL_H
#define NEBULA_UI_IMAGE_INTERNAL_H

#include "../../../include/nebula/window.h"

int ui_image_internal_info(void *element, nebula_window_t **window,
                           nebula_i32 *x, nebula_i32 *y);
void ui_image_internal_move(void *element, nebula_i32 x, nebula_i32 y);

#endif
