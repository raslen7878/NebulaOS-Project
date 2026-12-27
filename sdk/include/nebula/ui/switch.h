#ifndef SDK_NEBULA_UI_SWITCH_H
#define SDK_NEBULA_UI_SWITCH_H

#include "../types.h"
#include "../window.h"

#define NEBULA_SWITCH_TEXT_MAX 64u

typedef struct nebula_switch nebula_switch_t;

#ifdef __cplusplus
extern "C" {
#endif

nebula_switch_t *ui_switch_create(nebula_window_t *window, const char *text,
                                  nebula_i32 x, nebula_i32 y);
void ui_switch_destroy(nebula_switch_t *toggle);
nebula_bool ui_switch_set_state(nebula_switch_t *toggle, nebula_bool enabled);
nebula_bool ui_switch_get_state(const nebula_switch_t *toggle);
nebula_bool ui_switch_toggle(nebula_switch_t *toggle);
nebula_bool ui_switch_set_enabled(nebula_switch_t *toggle,
                                  nebula_bool enabled);
void ui_switch_draw(nebula_switch_t *toggle);

#ifdef __cplusplus
}
#endif

#endif
