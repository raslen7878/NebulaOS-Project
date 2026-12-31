#ifndef SDK_NEBULA_UI_TEXTAREA_H
#define SDK_NEBULA_UI_TEXTAREA_H

#include "../window.h"

#define UI_TEXTAREA_CAP 4096        /* bytes, including the final NUL */

typedef struct nebula_textarea nebula_textarea_t;

/* Multi-line editor with soft wrap. Arrows, Home, End, PageUp/Down, Delete;
 * the two buttons on its right edge scroll. Returns 0 if none is free. */
nebula_textarea_t *ui_textarea_create(nebula_window_t *window, int x, int y,
                                      unsigned width, unsigned height);
/* Replaces the text. Returns false (and keeps the old one) if too long. */
nebula_bool ui_textarea_set_text(nebula_textarea_t *area, const char *text);
const char *ui_textarea_text(const nebula_textarea_t *area);
/* called after the user changes the text */
void ui_textarea_on_change(nebula_textarea_t *area,
                           void (*changed)(void *), void *userdata);

/* for the window code */
void ui_textarea_draw_window(nebula_window_t *window);
void ui_textarea_click_window(nebula_window_t *window, int x, int y);
int  ui_textarea_key_window(nebula_window_t *window, char key);
void ui_textarea_release_window(nebula_window_t *window);

#endif
