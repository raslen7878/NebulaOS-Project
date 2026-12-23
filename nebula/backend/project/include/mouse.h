/*
 * NebulaOS Mouse Driver (minimal pointer state)
 *
 * This is intentionally lightweight: it exposes pointer state and a
 * simple text-mode cursor so the desktop shell can be tested without a
 * full PS/2 stack.
 */

#ifndef NEBULA_BACKEND_BACKEND_MOUSE_H
#define NEBULA_BACKEND_BACKEND_MOUSE_H

#include "types.h"

typedef struct {
    int x;
    int y;
    int dx;
    int dy;
    bool left;
    bool right;
    bool middle;
    bool visible;
} mouse_state_t;

int mouse_init(void);
void mouse_irq_handler(void *ignored);
void mouse_poll(void);
void mouse_set_position(int x, int y);
void mouse_get_position(int *x, int *y);
void mouse_get_state(mouse_state_t *out);
int mouse_take_scroll(void);
int mouse_take_left_click(int *x, int *y);
/* 1 while the left button is held down (used for dragging windows) */
int mouse_left_down(void);
int mouse_take_right_click(int *x, int *y);
void mouse_set_visible(bool visible);
void mouse_draw_cursor(void);
void mouse_clear_cursor(void);
void mouse_apply_usb_packet(void);

#endif /* NEBULA_BACKEND_BACKEND_MOUSE_H */
