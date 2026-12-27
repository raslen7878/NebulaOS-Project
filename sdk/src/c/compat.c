/* Adapters for kernel hooks the SDK expects. */
#include "../../../include/mouse.h"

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

int mouse_take_scroll(void) { return 0; }     /* no wheel support yet */
