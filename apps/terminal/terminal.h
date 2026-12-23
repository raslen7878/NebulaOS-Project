#ifndef NEBULA_TERMINAL_APP_H
#define NEBULA_TERMINAL_APP_H

#include "../../include/types.h"

void terminal_app_open(void);
void terminal_app_close(void);
int terminal_app_is_open(void);
void terminal_app_handle_key(char key);
void terminal_app_handle_click(uint32_t x, uint32_t y);
void terminal_app_draw(void);
int terminal_app_tick(uint32_t now_ms);
void terminal_app_draw_anim(void);
/* window manager hooks: current rectangle, move it, mark it (un)focused */
void terminal_app_get_rect(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h);
void terminal_app_set_origin(uint32_t x, uint32_t y);
void terminal_app_set_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
void terminal_app_set_focused(int focused);

#endif
