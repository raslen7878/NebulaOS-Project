#ifndef SDK_NEBULA_UI_IMAGE_H
#define SDK_NEBULA_UI_IMAGE_H

#include "../types.h"
#include "../window.h"

typedef enum {
    NEBULA_IMAGE_STRETCH = 0,
    NEBULA_IMAGE_FIT = 1,
    NEBULA_IMAGE_FILL = 2
} nebula_image_scale_t;

typedef struct nebula_image nebula_image_t;

#ifdef __cplusplus
extern "C" {
#endif

nebula_image_t *ui_image_create(nebula_window_t *window, const char *source,
                                nebula_i32 x, nebula_i32 y,
                                nebula_u32 width, nebula_u32 height);
void ui_image_destroy(nebula_image_t *image);
nebula_bool ui_image_set_source(nebula_image_t *image, const char *source);
nebula_bool ui_image_set_position(nebula_image_t *image,
                                  nebula_i32 x, nebula_i32 y);
nebula_bool ui_image_set_size(nebula_image_t *image,
                              nebula_u32 width, nebula_u32 height);
nebula_bool ui_image_set_scale_mode(nebula_image_t *image,
                                    nebula_image_scale_t mode);
nebula_bool ui_image_set_visible(nebula_image_t *image,
                                 nebula_bool visible);
void ui_image_draw(nebula_image_t *image);

#ifdef __cplusplus
}
#endif

#endif
