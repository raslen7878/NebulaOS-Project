#include "../../../include/nebula/ui/button.h"
#include "../../../include/nebula/event.h"
#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/color.h"
#include "element_internal.h"

#define UI_BUTTON_MAX 32u

struct nebula_button {
    nebula_window_t *window;
    nebula_i32 x, y;
    nebula_u32 width, height;
    int active;
    nebula_bool enabled;
    char text[NEBULA_BUTTON_TEXT_MAX];
    nebula_button_callback_t callback;
    void *userdata;
};

static struct nebula_button g_buttons[UI_BUTTON_MAX];

static nebula_bool valid_button(const nebula_button_t *button)
{
    nebula_u32 i;
    if (!button) return NEBULA_FALSE;
    for (i = 0u; i < UI_BUTTON_MAX; ++i)
        if (&g_buttons[i] == button && g_buttons[i].active)
            return NEBULA_TRUE;
    return NEBULA_FALSE;
}

static void copy_text(char *out, const char *text)
{
    nebula_u32 i = 0u;
    if (!text) text = "";
    while (i + 1u < NEBULA_BUTTON_TEXT_MAX && text[i]) {
        out[i] = text[i];
        ++i;
    }
    out[i] = '\0';
}

nebula_button_t *ui_button_create(nebula_window_t *window, const char *text,
                                  nebula_i32 x, nebula_i32 y,
                                  nebula_u32 width, nebula_u32 height)
{
    nebula_u32 i;
    window_info_t info;
    if (!window || !text || !width || !height ||
        !window_get_info(window, &info))
        return 0;
    for (i = 0u; i < UI_BUTTON_MAX; ++i)
        if (!g_buttons[i].active) break;
    if (i == UI_BUTTON_MAX) return 0;
    g_buttons[i].window = window;
    g_buttons[i].x = x;
    g_buttons[i].y = y;
    g_buttons[i].width = width;
    g_buttons[i].height = height;
    g_buttons[i].active = 1;
    g_buttons[i].enabled = NEBULA_TRUE;
    g_buttons[i].callback = 0;
    g_buttons[i].userdata = 0;
    copy_text(g_buttons[i].text, text);
    return &g_buttons[i];
}

void ui_button_destroy(nebula_button_t *button)
{
    if (!valid_button(button)) return;
    button->active = 0;
    button->window = 0;
    button->callback = 0;
    button->userdata = 0;
    button->text[0] = '\0';
}

nebula_bool ui_button_set_text(nebula_button_t *button, const char *text)
{
    if (!valid_button(button) || !text) return NEBULA_FALSE;
    copy_text(button->text, text);
    return NEBULA_TRUE;
}

nebula_bool ui_button_set_enabled(nebula_button_t *button, nebula_bool enabled)
{
    if (!valid_button(button)) return NEBULA_FALSE;
    button->enabled = enabled ? NEBULA_TRUE : NEBULA_FALSE;
    return NEBULA_TRUE;
}

nebula_bool ui_button_set_callback(nebula_button_t *button,
                                   nebula_button_callback_t callback,
                                   void *userdata)
{
    if (!valid_button(button)) return NEBULA_FALSE;
    button->callback = callback;
    button->userdata = userdata;
    return NEBULA_TRUE;
}

void ui_button_draw(nebula_button_t *button)
{
    window_info_t info;
    nebula_i32 x, y;
    if (!valid_button(button) || !window_get_info(button->window, &info)) return;
    x = (nebula_i32)info.x + button->x;
    y = (nebula_i32)info.y + button->y;
    screen_draw_rect(x, y, button->width, button->height,
                     button->enabled ? COLOR_CYAN : COLOR_DARK_PANEL);
    screen_draw_text(x + 8, y + (nebula_i32)(button->height / 2u) - 4,
                     button->text, 1u,
                     button->enabled ? COLOR_DARK_BACKGROUND : COLOR_GRAY);
}

void ui_button_dispatch_event(const nebula_event_t *event)
{
    nebula_u32 i;
    if (!event || event->type != EVENT_MOUSE_DOWN ||
        event->button != MOUSE_BUTTON_LEFT)
        return;
    for (i = 0u; i < UI_BUTTON_MAX; ++i) {
        struct nebula_button *button = &g_buttons[i];
        window_info_t info;
        nebula_i32 left, top;
        if (!button->active || !button->enabled || !button->callback ||
            !window_get_info(button->window, &info))
            continue;
        left = (nebula_i32)info.x + button->x;
        top = (nebula_i32)info.y + button->y;
        if (event->x >= left && event->y >= top &&
            (nebula_u32)(event->x - left) < button->width &&
            (nebula_u32)(event->y - top) < button->height)
            button->callback(button->userdata);
    }
}

int ui_button_internal_info(void *element, nebula_window_t **window,
                            nebula_i32 *x, nebula_i32 *y)
{
    struct nebula_button *button = (struct nebula_button *)element;
    if (!valid_button(button)) return 0;
    if (window) *window = button->window;
    if (x) *x = button->x;
    if (y) *y = button->y;
    return 1;
}

void ui_button_internal_move(void *element, nebula_i32 x, nebula_i32 y)
{
    struct nebula_button *button = (struct nebula_button *)element;
    if (valid_button(button)) { button->x = x; button->y = y; }
}
