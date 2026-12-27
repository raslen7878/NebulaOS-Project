#ifndef SDK_NEBULA_UI_LABEL_H
#define SDK_NEBULA_UI_LABEL_H

#include "../types.h"
#include "../window.h"
#include "../color.h"

#define NEBULA_LABEL_TEXT_MAX 128u

typedef struct nebula_label nebula_label_t;

typedef enum {
    LABEL_NORMAL = 0,
    LABEL_TITLE,        /* twice as big */
    LABEL_SMALL         /* normal size, muted colour */
} nebula_label_size_t;

#ifdef __cplusplus
extern "C" {
#endif

nebula_label_t *ui_label_create(nebula_window_t *window, const char *text,
                                nebula_i32 x, nebula_i32 y);
void ui_label_destroy(nebula_label_t *label);
nebula_bool ui_label_set_text(nebula_label_t *label, const char *text);
nebula_bool ui_label_set_color(nebula_label_t *label, nebula_color_t color);
void ui_label_draw(nebula_label_t *label);
nebula_bool ui_label_set_size(nebula_label_t *label, nebula_label_size_t size);

#ifdef __cplusplus
}
#endif

#endif
