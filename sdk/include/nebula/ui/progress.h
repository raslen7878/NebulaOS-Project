#ifndef SDK_NEBULA_UI_PROGRESS_H
#define SDK_NEBULA_UI_PROGRESS_H

#include "../types.h"
#include "../window.h"
#include "../color.h"

typedef struct nebula_progress nebula_progress_t;

#ifdef __cplusplus
extern "C" {
#endif

nebula_progress_t *ui_progress_create(nebula_window_t *window,
                                      nebula_i32 x, nebula_i32 y,
                                      nebula_u32 width, nebula_u32 height);
void ui_progress_destroy(nebula_progress_t *progress);
nebula_bool ui_progress_set_value(nebula_progress_t *progress,
                                  nebula_i32 percentage);
nebula_i32 ui_progress_get_value(const nebula_progress_t *progress);
nebula_bool ui_progress_set_color(nebula_progress_t *progress,
                                  nebula_color_t color);
nebula_bool ui_progress_set_indeterminate(nebula_progress_t *progress,
                                          nebula_bool enabled);
void ui_progress_draw(nebula_progress_t *progress);
/* Writes the value to the right of the widget (leave about 40 px free). */
nebula_bool ui_progress_set_show_value(nebula_progress_t *progress, nebula_bool show);

#ifdef __cplusplus
}
#endif

#endif
