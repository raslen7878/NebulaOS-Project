#ifndef SDK_NEBULA_UI_PANEL_H
#define SDK_NEBULA_UI_PANEL_H

#include "../types.h"
#include "../window.h"
#include "../color.h"

typedef struct nebula_panel nebula_panel_t;

#ifdef __cplusplus
extern "C" {
#endif

nebula_panel_t *ui_panel_create(nebula_window_t *window,
                                nebula_i32 x, nebula_i32 y,
                                nebula_u32 width, nebula_u32 height);
void ui_panel_destroy(nebula_panel_t *panel);
nebula_bool ui_panel_add(nebula_panel_t *panel, void *element);
nebula_bool ui_panel_remove(nebula_panel_t *panel, void *element);
nebula_bool ui_panel_set_background(nebula_panel_t *panel,
                                    nebula_color_t color);
nebula_bool ui_panel_set_position(nebula_panel_t *panel,
                                  nebula_i32 x, nebula_i32 y);
nebula_bool ui_panel_set_size(nebula_panel_t *panel,
                              nebula_u32 width, nebula_u32 height);
void ui_panel_draw(nebula_panel_t *panel);
nebula_bool ui_panel_set_border(nebula_panel_t *panel, nebula_bool show);
/* Title at the top of the panel, 0 or "" for none. It uses the first 24 px,
 * so place the panel's children below that. */
nebula_bool ui_panel_set_title(nebula_panel_t *panel, const char *title);

#ifdef __cplusplus
}
#endif

#endif
