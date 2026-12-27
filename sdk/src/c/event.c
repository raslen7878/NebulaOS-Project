#include "../../include/nebula/event.h"
#include "ui/button_internal.h"
#include "ui/input_internal.h"
#include "ui/checkbox_internal.h"
#include "ui/switch_internal.h"
#include "ui/slider_internal.h"
#include "ui/choice_internal.h"

static nebula_event_t g_queue[NEBULA_EVENT_QUEUE_CAPACITY];
static nebula_u32 g_head, g_count;
static nebula_u8 g_key_state[0x200u];
static nebula_i32 g_mouse_x, g_mouse_y;
static nebula_bool g_mouse_initialized;
static nebula_bool g_left, g_right, g_middle;

static nebula_bool push_copy(const nebula_event_t *event)
{
    nebula_u32 tail;
    if (!event || event->type <= EVENT_NONE || event->type > EVENT_BUTTON_UP ||
        g_count >= NEBULA_EVENT_QUEUE_CAPACITY)
        return NEBULA_FALSE;
    tail = (g_head + g_count) % NEBULA_EVENT_QUEUE_CAPACITY;
    g_queue[tail] = *event;
    ++g_count;
    return NEBULA_TRUE;
}

nebula_bool event_push(const nebula_event_t *event)
{
    return push_copy(event);
}

static void push_key(nebula_u32 key, nebula_bool down)
{
    nebula_event_t event = {0};
    event.type = down ? EVENT_KEY_DOWN : EVENT_KEY_UP;
    event.key = (nebula_key_t)key;
    (void)push_copy(&event);
}

static void pump_keys(void)
{
    static const nebula_u32 keys[] = {
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,
        0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16,
        0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x20, 0x21,
        0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C,
        0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37,
        0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42,
        0x43, 0x44, 0x45, 0x46, 0x57, 0x58, 0x11C, 0x11D, 0x138, 0x147,
        0x148, 0x149, 0x14B, 0x14D, 0x14F, 0x150, 0x151, 0x152, 0x153
    };
    nebula_u32 i;
    for (i = 0u; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        nebula_u32 key = keys[i];
        nebula_bool down = keyboard_is_pressed((nebula_key_t)key);
        if (down != (g_key_state[key] ? NEBULA_TRUE : NEBULA_FALSE)) {
            g_key_state[key] = down ? 1u : 0u;
            push_key(key, down);
        }
    }
    {
        char character = keyboard_get_char();
        if (character) {
            nebula_event_t event = {0};
            event.type = EVENT_TEXT_INPUT;
            event.character = character;
            (void)push_copy(&event);
        }
    }
}

static void push_button(mouse_button_t button, nebula_bool down,
                        nebula_i32 x, nebula_i32 y)
{
    nebula_event_t event = {0};
    event.type = down ? EVENT_MOUSE_DOWN : EVENT_MOUSE_UP;
    event.button = button;
    event.x = x;
    event.y = y;
    (void)push_copy(&event);
}

static void pump_mouse(void)
{
    nebula_i32 x = 0, y = 0;
    nebula_i32 dx, dy, scroll;
    nebula_bool left, right, middle;
    nebula_event_t event = {0};
    mouse_get_position(&x, &y);
    mouse_get_delta(&dx, &dy);
    left = mouse_is_pressed(MOUSE_BUTTON_LEFT);
    right = mouse_is_pressed(MOUSE_BUTTON_RIGHT);
    middle = mouse_is_pressed(MOUSE_BUTTON_MIDDLE);
    if (g_mouse_initialized && (x != g_mouse_x || y != g_mouse_y)) {
        event.type = EVENT_MOUSE_MOVE;
        event.x = x; event.y = y;
        event.dx = dx; event.dy = dy;
        (void)push_copy(&event);
    }
    if (left != g_left) push_button(MOUSE_BUTTON_LEFT, left, x, y);
    if (right != g_right) push_button(MOUSE_BUTTON_RIGHT, right, x, y);
    if (middle != g_middle) push_button(MOUSE_BUTTON_MIDDLE, middle, x, y);
    scroll = mouse_scroll();
    if (scroll) {
        event.type = EVENT_MOUSE_SCROLL;
        event.x = x; event.y = y;
        event.scroll = scroll;
        (void)push_copy(&event);
    }
    g_mouse_x = x; g_mouse_y = y;
    g_left = left; g_right = right; g_middle = middle;
    g_mouse_initialized = NEBULA_TRUE;
}

static void pump_inputs(void)
{
    pump_keys();
    pump_mouse();
}

nebula_bool event_poll(nebula_event_t *out_event)
{
    if (!out_event) return NEBULA_FALSE;
    pump_inputs();
    if (!g_count) return NEBULA_FALSE;
    *out_event = g_queue[g_head];
    g_head = (g_head + 1u) % NEBULA_EVENT_QUEUE_CAPACITY;
    --g_count;
    if (!ui_choice_dispatch_event(out_event)) {
        ui_button_dispatch_event(out_event);
        ui_input_dispatch_event(out_event);
        ui_checkbox_dispatch_event(out_event);
        ui_switch_dispatch_event(out_event);
        ui_slider_dispatch_event(out_event);
    }
    return NEBULA_TRUE;
}

nebula_bool event_wait(nebula_event_t *out_event)
{
    if (!out_event) return NEBULA_FALSE;
    while (!event_poll(out_event)) { }
    return NEBULA_TRUE;
}

nebula_bool event_peek(nebula_event_t *out_event)
{
    if (!out_event) return NEBULA_FALSE;
    pump_inputs();
    if (!g_count) return NEBULA_FALSE;
    *out_event = g_queue[g_head];
    return NEBULA_TRUE;
}

void event_clear(void)
{
    g_head = 0u;
    g_count = 0u;
}

nebula_bool event_pending(void)
{
    pump_inputs();
    return g_count ? NEBULA_TRUE : NEBULA_FALSE;
}
