#ifndef SDK_NEBULA_UI_SLIDER_H
#define SDK_NEBULA_UI_SLIDER_H

#include "../types.h"
#include "../window.h"

typedef struct nebula_slider nebula_slider_t;

#ifdef __cplusplus
extern "C" {
#endif

nebula_slider_t *ui_slider_create(nebula_window_t *window,
                                  nebula_i32 x, nebula_i32 y,
                                  nebula_u32 width, nebula_u32 height);
void ui_slider_destroy(nebula_slider_t *slider);
nebula_bool ui_slider_set_value(nebula_slider_t *slider, nebula_i32 value);
nebula_i32 ui_slider_get_value(const nebula_slider_t *slider);
nebula_bool ui_slider_set_range(nebula_slider_t *slider,
                                nebula_i32 minimum, nebula_i32 maximum);
nebula_bool ui_slider_set_enabled(nebula_slider_t *slider,
                                  nebula_bool enabled);
void ui_slider_draw(nebula_slider_t *slider);
/* Writes the value to the right of the widget (leave about 40 px free). */
nebula_bool ui_slider_set_show_value(nebula_slider_t *slider, nebula_bool show);

#ifdef __cplusplus
}
#endif

#endif
