#ifndef SDK_NEBULA_UI_CHOICE_H
#define SDK_NEBULA_UI_CHOICE_H

/* Widgets that pick one item out of several: radio group, dropdown,
 * list and tabs. */

#include "../types.h"
#include "../window.h"

#define NEBULA_CHOICE_ITEMS_MAX 32u
#define NEBULA_CHOICE_TEXT_MAX 32u

typedef struct nebula_choice nebula_choice_t;
typedef void (*nebula_choice_callback_t)(int index, void *userdata);

#ifdef __cplusplus
extern "C" {
#endif

/* Radio buttons, one per row (20 px each). */
nebula_choice_t *ui_radio_create(nebula_window_t *window,
                                 nebula_i32 x, nebula_i32 y, nebula_u32 width);
/* A 24 px box; a click opens the items under it. Leave room for them
 * inside the window. */
nebula_choice_t *ui_dropdown_create(nebula_window_t *window,
                                    nebula_i32 x, nebula_i32 y,
                                    nebula_u32 width);
/* Shows `rows` items of 20 px, with scroll arrows when there are more. */
nebula_choice_t *ui_list_create(nebula_window_t *window,
                                nebula_i32 x, nebula_i32 y,
                                nebula_u32 width, nebula_u32 rows);
/* A 24 px bar; the items share the width. */
nebula_choice_t *ui_tabs_create(nebula_window_t *window,
                                nebula_i32 x, nebula_i32 y, nebula_u32 width);

void ui_choice_destroy(nebula_choice_t *choice);
nebula_bool ui_choice_add(nebula_choice_t *choice, const char *text);
void ui_choice_clear(nebula_choice_t *choice);
/* -1 when nothing is selected. select() does not call the callback. */
int ui_choice_selected(const nebula_choice_t *choice);
nebula_bool ui_choice_select(nebula_choice_t *choice, int index);
/* called when the user picks another item */
nebula_bool ui_choice_on_change(nebula_choice_t *choice,
                                nebula_choice_callback_t callback,
                                void *userdata);
void ui_choice_draw(nebula_choice_t *choice);

#ifdef __cplusplus
}
#endif

#endif
