#ifndef SDK_NEBULA_MOUSE_H
#define SDK_NEBULA_MOUSE_H

#include "types.h"

typedef enum {
    MOUSE_BUTTON_LEFT = 1,
    MOUSE_BUTTON_RIGHT = 2,
    MOUSE_BUTTON_MIDDLE = 4
} mouse_button_t;

typedef struct {
    nebula_i32 x, y;
    nebula_i32 dx, dy;
    nebula_bool left, right, middle;
} nebula_mouse_state_t;

#ifdef __cplusplus
extern "C" {
#endif

nebula_bool mouse_is_pressed(mouse_button_t button);
void mouse_get_position(nebula_i32 *x, nebula_i32 *y);
void mouse_get_delta(nebula_i32 *dx, nebula_i32 *dy);
nebula_i32 mouse_scroll(void); /* signed wheel steps; positive is up */

#ifdef __cplusplus
}

namespace Nebula {
using ::mouse_is_pressed;
using ::mouse_get_position;
using ::mouse_get_delta;
using ::mouse_scroll;
}
#endif

#endif
