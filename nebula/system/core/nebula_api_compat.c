/* Local build adapters for optional kernel hooks absent in this snapshot. */
#include "../include/mouse.h"
#include "../include/keyboard.h"
#include "../apps/terminal/terminal.h"

int kbd_key_is_pressed(uint8_t scancode, int extended)
{
    (void)scancode;
    (void)extended;
    return 0;
}

int mouse_get_state(mouse_state_t *state)
{
    if (!state) return 0;
    mouse_get_position(&state->x, &state->y);
    state->dx = state->dy = 0;
    state->left = mouse_left_down() != 0;
    state->right = state->middle = false;
    state->visible = true;
    return 1;
}

int mouse_take_scroll(void) { return 0; }

void terminal_app_get_rect(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h)
{
    if (x) *x = 80; if (y) *y = 55; if (w) *w = 640; if (h) *h = 400;
}
void terminal_app_set_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{ (void)x; (void)y; (void)w; (void)h; }
void terminal_app_set_focused(int focused) { (void)focused; }
