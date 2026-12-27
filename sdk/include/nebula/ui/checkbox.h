#ifndef SDK_NEBULA_UI_CHECKBOX_H
#define SDK_NEBULA_UI_CHECKBOX_H

#include "../types.h"
#include "../window.h"

#define NEBULA_CHECKBOX_TEXT_MAX 96u

typedef struct nebula_checkbox nebula_checkbox_t;

#ifdef __cplusplus
extern "C" {
#endif

nebula_checkbox_t *ui_checkbox_create(nebula_window_t *window,
                                      const char *text,
                                      nebula_i32 x, nebula_i32 y);
void ui_checkbox_destroy(nebula_checkbox_t *checkbox);
nebula_bool ui_checkbox_set_checked(nebula_checkbox_t *checkbox,
                                    nebula_bool checked);
nebula_bool ui_checkbox_is_checked(const nebula_checkbox_t *checkbox);
nebula_bool ui_checkbox_set_text(nebula_checkbox_t *checkbox,
                                 const char *text);
nebula_bool ui_checkbox_set_enabled(nebula_checkbox_t *checkbox,
                                    nebula_bool enabled);
void ui_checkbox_draw(nebula_checkbox_t *checkbox);

#ifdef __cplusplus
}
#endif

#endif
