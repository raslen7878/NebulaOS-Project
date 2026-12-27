#ifndef SDK_NEBULA_UI_INPUT_H
#define SDK_NEBULA_UI_INPUT_H

#include "../types.h"
#include "../window.h"

#define NEBULA_INPUT_TEXT_MAX 127u
#define NEBULA_INPUT_PLACEHOLDER_MAX 63u

typedef struct nebula_input nebula_input_t;

#ifdef __cplusplus
extern "C" {
#endif

nebula_input_t *ui_input_create(nebula_window_t *window,
                                nebula_i32 x, nebula_i32 y,
                                nebula_u32 width, nebula_u32 height);
void ui_input_destroy(nebula_input_t *input);
nebula_bool ui_input_get_text(const nebula_input_t *input,
                              char *buffer, nebula_size capacity);
nebula_bool ui_input_set_text(nebula_input_t *input, const char *text);
nebula_bool ui_input_set_placeholder(nebula_input_t *input,
                                     const char *placeholder);
nebula_bool ui_input_set_max_length(nebula_input_t *input,
                                    nebula_u32 max_length);
void ui_input_draw(nebula_input_t *input);

#ifdef __cplusplus
}
#endif

#endif
