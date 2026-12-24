#ifndef NEBULA_CALCULATOR_H
#define NEBULA_CALCULATOR_H

#include "../../include/types.h"

/* Calculator window, managed by the window manager. */
int  calculator_open(void);            /* 0 on success */
int  calculator_is_open(void);
void calculator_close(void);
void calculator_draw(void);
void calculator_get_rect(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h);
void calculator_set_pos(uint32_t x, uint32_t y);
void calculator_handle_key(char key);
void calculator_handle_click(uint32_t x, uint32_t y);

#endif
