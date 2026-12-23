#include "../../../include/nebula/ui/switch.h"
#include "../../../include/nebula/event.h"
#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/color.h"
#include "switch_internal.h"

#define UI_SWITCH_MAX 32u
#define SWITCH_WIDTH 42u
#define SWITCH_HEIGHT 20u
#define SWITCH_ROW_WIDTH 260u

struct nebula_switch {
    nebula_window_t *window;
    nebula_i32 x, y;
    int active;
    nebula_bool state, enabled;
    char text[NEBULA_SWITCH_TEXT_MAX];
};

static struct nebula_switch g_switches[UI_SWITCH_MAX];

static nebula_bool valid_switch(const nebula_switch_t *toggle)
{
    nebula_u32 i;
    if (!toggle) return NEBULA_FALSE;
    for (i = 0u; i < UI_SWITCH_MAX; ++i)
        if (&g_switches[i] == toggle && g_switches[i].active)
            return NEBULA_TRUE;
    return NEBULA_FALSE;
}

static void copy_text(char *out, const char *text)
{
    nebula_u32 i = 0u;
    if (!text) text = "";
    while (i + 1u < NEBULA_SWITCH_TEXT_MAX && text[i]) {
        out[i] = text[i];
        ++i;
    }
    out[i] = '\0';
}

nebula_switch_t *ui_switch_create(nebula_window_t *window, const char *text,
                                  nebula_i32 x, nebula_i32 y)
{
    window_info_t info;
    nebula_u32 i;
    if (!window || !text || !window_get_info(window, &info)) return 0;
    for (i = 0u; i < UI_SWITCH_MAX; ++i)
        if (!g_switches[i].active) break;
    if (i == UI_SWITCH_MAX) return 0;
    g_switches[i].window = window;
    g_switches[i].x = x; g_switches[i].y = y;
    g_switches[i].active = 1;
    g_switches[i].state = NEBULA_FALSE;
    g_switches[i].enabled = NEBULA_TRUE;
    copy_text(g_switches[i].text, text);
    return &g_switches[i];
}

void ui_switch_destroy(nebula_switch_t *toggle)
{
    if (!valid_switch(toggle)) return;
    toggle->active = 0;
    toggle->window = 0;
    toggle->text[0] = '\0';
}

nebula_bool ui_switch_set_state(nebula_switch_t *toggle, nebula_bool enabled)
{
    if (!valid_switch(toggle)) return NEBULA_FALSE;
    toggle->state = enabled ? NEBULA_TRUE : NEBULA_FALSE;
    return NEBULA_TRUE;
}

nebula_bool ui_switch_get_state(const nebula_switch_t *toggle)
{
    return valid_switch(toggle) ? toggle->state : NEBULA_FALSE;
}

nebula_bool ui_switch_toggle(nebula_switch_t *toggle)
{
    if (!valid_switch(toggle) || !toggle->enabled) return NEBULA_FALSE;
    toggle->state = toggle->state ? NEBULA_FALSE : NEBULA_TRUE;
    return toggle->state;
}

nebula_bool ui_switch_set_enabled(nebula_switch_t *toggle,
                                  nebula_bool enabled)
{
    if (!valid_switch(toggle)) return NEBULA_FALSE;
    toggle->enabled = enabled ? NEBULA_TRUE : NEBULA_FALSE;
    return NEBULA_TRUE;
}

void ui_switch_draw(nebula_switch_t *toggle)
{
    window_info_t info;
    nebula_i32 x, y;
    nebula_color_t track;
    if (!valid_switch(toggle) || !window_get_info(toggle->window, &info)) return;
    x = (nebula_i32)info.x + toggle->x;
    y = (nebula_i32)info.y + toggle->y;
    track = !toggle->enabled ? COLOR_GRAY :
            toggle->state ? COLOR_GREEN : COLOR_DARK_PANEL;
    screen_draw_rect(x, y, SWITCH_WIDTH, SWITCH_HEIGHT, track);
    screen_draw_rect(x + (toggle->state ? 23 : 3), y + 3, 14u, 14u, COLOR_WHITE);
    screen_draw_text(x + (nebula_i32)SWITCH_WIDTH + 10, y + 4,
                     toggle->text, 1u,
                     toggle->enabled ? COLOR_WHITE : COLOR_GRAY);
}

void ui_switch_dispatch_event(const nebula_event_t *event)
{
    nebula_u32 i;
    if (!event || event->type != EVENT_MOUSE_DOWN ||
        event->button != MOUSE_BUTTON_LEFT) return;
    for (i = 0u; i < UI_SWITCH_MAX; ++i) {
        struct nebula_switch *toggle = &g_switches[i];
        window_info_t info;
        nebula_i32 left, top;
        if (!toggle->active || !toggle->enabled ||
            !window_get_info(toggle->window, &info)) continue;
        left = (nebula_i32)info.x + toggle->x;
        top = (nebula_i32)info.y + toggle->y;
        if (event->x >= left && event->y >= top &&
            (nebula_u32)(event->x - left) < SWITCH_ROW_WIDTH &&
            (nebula_u32)(event->y - top) < SWITCH_HEIGHT + 8u)
            toggle->state = toggle->state ? NEBULA_FALSE : NEBULA_TRUE;
    }
}

int ui_switch_internal_info(void *element, nebula_window_t **window,
                            nebula_i32 *x, nebula_i32 *y)
{
    struct nebula_switch *toggle = (struct nebula_switch *)element;
    if (!valid_switch(toggle)) return 0;
    if (window) *window = toggle->window;
    if (x) *x = toggle->x;
    if (y) *y = toggle->y;
    return 1;
}

void ui_switch_internal_move(void *element, nebula_i32 x, nebula_i32 y)
{
    struct nebula_switch *toggle = (struct nebula_switch *)element;
    if (valid_switch(toggle)) { toggle->x = x; toggle->y = y; }
}
