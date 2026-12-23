#include "../../include/nebula/mouse.h"
#include "../../backend/project/include/mouse.h"

nebula_bool mouse_is_pressed(mouse_button_t button)
{
    mouse_state_t state;
    mouse_get_state(&state);
    switch (button) {
    case MOUSE_BUTTON_LEFT: return state.left ? NEBULA_TRUE : NEBULA_FALSE;
    case MOUSE_BUTTON_RIGHT: return state.right ? NEBULA_TRUE : NEBULA_FALSE;
    case MOUSE_BUTTON_MIDDLE: return state.middle ? NEBULA_TRUE : NEBULA_FALSE;
    default: return NEBULA_FALSE;
    }
}

void mouse_get_delta(nebula_i32 *dx, nebula_i32 *dy)
{
    mouse_state_t state;
    mouse_get_state(&state);
    if (dx) *dx = state.dx;
    if (dy) *dy = state.dy;
}

nebula_i32 mouse_scroll(void)
{
    return mouse_take_scroll();
}
