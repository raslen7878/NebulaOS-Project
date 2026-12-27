#ifndef SDK_NEBULA_UI_BUTTON_H
#define SDK_NEBULA_UI_BUTTON_H

#include "../types.h"
#include "../window.h"

#define NEBULA_BUTTON_TEXT_MAX 64u

typedef struct nebula_button nebula_button_t;
typedef void (*nebula_button_callback_t)(void *userdata);

typedef enum {
    BUTTON_PRIMARY = 0,
    BUTTON_SECONDARY,
    BUTTON_DANGER
} nebula_button_style_t;

#ifdef __cplusplus
extern "C" {
#endif

nebula_bool ui_button_set_style(nebula_button_t *button,
                                nebula_button_style_t style);

nebula_button_t *ui_button_create(nebula_window_t *window, const char *text,
                                  nebula_i32 x, nebula_i32 y,
                                  nebula_u32 width, nebula_u32 height);
void ui_button_destroy(nebula_button_t *button);
nebula_bool ui_button_set_text(nebula_button_t *button, const char *text);
nebula_bool ui_button_set_enabled(nebula_button_t *button, nebula_bool enabled);
nebula_bool ui_button_set_callback(nebula_button_t *button,
                                   nebula_button_callback_t callback,
                                   void *userdata);
void ui_button_draw(nebula_button_t *button);

#ifdef __cplusplus
}
#endif

#endif
