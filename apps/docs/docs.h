#ifndef NEBULA_DOCS_H
#define NEBULA_DOCS_H

#include "../../include/types.h"

/* Document editor window, managed by the window manager. */
int  docs_open(void);              /* 0 on success */
int  docs_is_open(void);
void docs_close(void);             /* saves first */
void docs_draw(void);              /* only inside the compositor */
void docs_get_rect(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h);
void docs_set_pos(uint32_t x, uint32_t y);
void docs_handle_key(char key);
void docs_handle_click(uint32_t x, uint32_t y);

#endif
