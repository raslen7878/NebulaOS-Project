#include "../../../include/nebula/ui/switch.h"
#include "../../../include/nebula/event.h"
#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/theme.h"
#include "../../../include/nebula/color.h"
#include "switch_internal.h"

#define UI_SWITCH_MAX 32u
#define SWITCH_WIDTH 42u
#define SWITCH_HEIGHT 20u
#define SWITCH_ROW_WIDTH 260u
#define SWITCH_TRAVEL 22    /* knob movement from off to on, in pixels */
#define SWITCH_STEP 4       /* pixels per animation frame */

struct nebula_switch {
    nebula_window_t *window;
    nebula_i32 x, y;
    int active;
    nebula_bool state, enabled;
    nebula_i32 offset;          /* where the knob is drawn now */
    char text[NEBULA_SWITCH_TEXT_MAX];
};

static struct nebula_switch g_switches[UI_SWITCH_MAX];
/* set once the host calls ui_switch_animate(); until then knobs jump */
static int g_animated;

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
    g_switches[i].offset = 0;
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
    /* a value set by the program appears at once, without animation */
    toggle->offset = toggle->state ? SWITCH_TRAVEL : 0;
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
    const nebula_theme_t *t = theme_get();
    if (!g_animated) toggle->offset = toggle->state ? SWITCH_TRAVEL : 0;
    track = !toggle->enabled ? t->border :
            toggle->state ? t->success : t->surface;
    theme_fill_round(x, y, SWITCH_WIDTH, SWITCH_HEIGHT, SWITCH_HEIGHT / 2u,
                     track);
    theme_fill_round(x + 3 + toggle->offset, y + 3, 14u, 14u, 7u,
                     toggle->state ? t->accent_text : t->text_muted);
    screen_draw_text(x + (nebula_i32)SWITCH_WIDTH + 10, y + 4,
                     toggle->text, 1u,
                     toggle->enabled ? t->text : t->text_muted);
}

int ui_switch_animate(void)
{
    nebula_u32 i;
    int moved = 0;
    g_animated = 1;
    for (i = 0u; i < UI_SWITCH_MAX; ++i) {
        struct nebula_switch *w = &g_switches[i];
        nebula_i32 target = w->state ? SWITCH_TRAVEL : 0;
        if (!w->active || w->offset == target) continue;
        if (w->offset < target) {
            w->offset += SWITCH_STEP;
            if (w->offset > target) w->offset = target;
        } else {
            w->offset -= SWITCH_STEP;
            if (w->offset < target) w->offset = target;
        }
        moved = 1;
    }
    return moved;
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

/* ---- per-window helpers used by the desktop ------------------------------ */
void ui_switch_draw_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_SWITCH_MAX; ++i)
        if (g_switches[i].active && g_switches[i].window == window)
            ui_switch_draw(&g_switches[i]);
}

/* (x, y) in screen coordinates */
void ui_switch_click_window(nebula_window_t *window, nebula_i32 x, nebula_i32 y)
{
    nebula_u32 i;
    window_info_t info;
    if (!window_get_info(window, &info)) return;
    x -= (nebula_i32)info.x;
    y -= (nebula_i32)info.y;
    for (i = 0u; i < UI_SWITCH_MAX; ++i) {
        struct nebula_switch *w = &g_switches[i];
        if (!w->active || w->window != window || !w->enabled ||
            x < w->x || y < w->y) continue;
        if ((nebula_u32)(x - w->x) < SWITCH_ROW_WIDTH &&
            (nebula_u32)(y - w->y) < SWITCH_HEIGHT + 8u)
            w->state = w->state ? NEBULA_FALSE : NEBULA_TRUE;
    }
}

void ui_switch_release_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_SWITCH_MAX; ++i)
        if (g_switches[i].active && g_switches[i].window == window)
            ui_switch_destroy(&g_switches[i]);
}
