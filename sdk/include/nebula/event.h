#ifndef SDK_NEBULA_EVENT_H
#define SDK_NEBULA_EVENT_H

#include "types.h"
#include "keyboard.h"
#include "mouse.h"

#define NEBULA_EVENT_QUEUE_CAPACITY 64u

typedef enum {
    EVENT_NONE = 0,
    EVENT_KEY_DOWN,
    EVENT_KEY_UP,
    EVENT_TEXT_INPUT,
    EVENT_MOUSE_MOVE,
    EVENT_MOUSE_DOWN,
    EVENT_MOUSE_UP,
    EVENT_MOUSE_SCROLL,
    EVENT_WINDOW_CLOSE,
    EVENT_WINDOW_RESIZE,
    EVENT_BUTTON_DOWN,
    EVENT_BUTTON_UP
} nebula_event_type_t;

typedef struct {
    nebula_event_type_t type;
    nebula_key_t key;
    char character;
    mouse_button_t button;
    nebula_i32 x, y;
    nebula_i32 dx, dy;
    nebula_i32 scroll;
    nebula_u32 window_id;
    nebula_u32 width, height;
    nebula_u32 control_id;
} nebula_event_t;

#ifdef __cplusplus
extern "C" {
#endif

nebula_bool event_poll(nebula_event_t *out_event);
nebula_bool event_wait(nebula_event_t *out_event);
nebula_bool event_peek(nebula_event_t *out_event);
void event_clear(void);
nebula_bool event_pending(void);
nebula_bool event_push(const nebula_event_t *event);

#ifdef __cplusplus
}
#endif

#endif
