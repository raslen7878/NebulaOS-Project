#include "../../../include/nebula/ui/button.h"
#include "../../../include/nebula/event.h"
#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/theme.h"
#include "../../../include/nebula/color.h"
#include "element_internal.h"
#include "button_internal.h"

#define UI_BUTTON_MAX 64u

struct nebula_button {
    nebula_window_t *window;
    nebula_i32 x, y;
    nebula_u32 width, height;
    int active;
    nebula_bool enabled;
    int pressed;
    nebula_button_style_t style;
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
    g_buttons[i].pressed = 0;
    g_buttons[i].style = BUTTON_PRIMARY;
    g_buttons[i].userdata = 0;
    copy_text(g_buttons[i].text, text);
    return &g_buttons[i];
}

void ui_button_destroy(nebula_button_t *button)
{
    if (!valid_button(button)) return;
    button->active = 0;
    button->pressed = 0;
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

nebula_bool ui_button_set_style(nebula_button_t *button,
                                nebula_button_style_t style)
{
    if (!valid_button(button) || (unsigned)style > (unsigned)BUTTON_DANGER)
        return NEBULA_FALSE;
    button->style = style;
    return NEBULA_TRUE;
}

int ui_button_release_press(void)
{
    nebula_u32 i;
    int changed = 0;
    for (i = 0u; i < UI_BUTTON_MAX; ++i)
        if (g_buttons[i].pressed) {
            g_buttons[i].pressed = 0;
            changed = 1;
        }
    return changed;
}

/* Cuts text to `fit` characters, ending in "..." when it does not fit. */
static nebula_u32 fit_text(char *out, const char *text, nebula_u32 fit)
{
    nebula_u32 length = 0u, i;
    while (text[length]) ++length;
    if (fit > NEBULA_BUTTON_TEXT_MAX - 1u) fit = NEBULA_BUTTON_TEXT_MAX - 1u;
    if (length <= fit) fit = length;
    for (i = 0u; i < fit; ++i)
        out[i] = length > fit && i + 3u >= fit ? '.' : text[i];
    out[fit] = '\0';
    return fit;
}

static nebula_color_t darken(nebula_color_t c)
{
    c.r = (nebula_u8)(c.r * 3u / 4u);
    c.g = (nebula_u8)(c.g * 3u / 4u);
    c.b = (nebula_u8)(c.b * 3u / 4u);
    return c;
}

void ui_button_draw(nebula_button_t *button)
{
    window_info_t info;
    nebula_i32 x, y;
    if (!valid_button(button) || !window_get_info(button->window, &info)) return;
    x = (nebula_i32)info.x + button->x;
    y = (nebula_i32)info.y + button->y;
    const nebula_theme_t *t = theme_get();
    nebula_color_t fill = t->accent, ink = t->accent_text, edge;
    if (button->style == BUTTON_SECONDARY) {
        fill = t->surface;
        ink = t->text;
    } else if (button->style == BUTTON_DANGER) {
        fill = color_rgb(184u, 50u, 74u);
        ink = color_rgb(255u, 255u, 255u);
    }
    edge = button->style == BUTTON_SECONDARY ? t->border : fill;
    if (!button->enabled) {
        fill = edge = t->surface;
        ink = t->text_muted;
    } else if (button->pressed) {
        fill = darken(fill);
        edge = darken(edge);
    }
    theme_draw_box(x, y, button->width, button->height, t->radius, fill, edge);

    char label[NEBULA_BUTTON_TEXT_MAX];
    nebula_u32 fit = button->width > 12u ? (button->width - 12u) / 8u : 0u;
    nebula_u32 length = fit_text(label, button->text, fit);
    nebula_u32 pixels = screen_text_width(label);
    nebula_i32 pad = button->width > pixels
        ? (nebula_i32)((button->width - pixels) / 2u) : 0;
    (void)length;
    /* a pressed button moves its label down by one pixel */
    screen_draw_text(x + pad,
                     y + (nebula_i32)(button->height / 2u) - 4 + button->pressed,
                     label, 1u, ink);
}

void ui_button_dispatch_event(const nebula_event_t *event)
{
    nebula_u32 i;
    if (!event || event->button != MOUSE_BUTTON_LEFT) return;
    if (event->type == EVENT_MOUSE_UP) {
        (void)ui_button_release_press();
        return;
    }
    if (event->type != EVENT_MOUSE_DOWN) return;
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
            (nebula_u32)(event->y - top) < button->height) {
            button->pressed = 1;
            button->callback(button->userdata);
        }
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

/* ---- per-window helpers used by the desktop ------------------------------ */
void ui_button_draw_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_BUTTON_MAX; ++i)
        if (g_buttons[i].active && g_buttons[i].window == window)
            ui_button_draw(&g_buttons[i]);
}

/* (x, y) in screen coordinates; only this window's buttons are tested */
void ui_button_click_window(nebula_window_t *window, nebula_i32 x, nebula_i32 y)
{
    nebula_u32 i;
    window_info_t info;
    if (!window_get_info(window, &info)) return;
    x -= (nebula_i32)info.x;
    y -= (nebula_i32)info.y;
    for (i = 0u; i < UI_BUTTON_MAX; ++i) {
        struct nebula_button *b = &g_buttons[i];
        if (b->active && b->window == window && b->enabled && b->callback &&
            x >= b->x && y >= b->y && (nebula_u32)(x - b->x) < b->width &&
            (nebula_u32)(y - b->y) < b->height) {
            b->pressed = 1;
            b->callback(b->userdata);
            return;             /* the callback may have closed the window */
        }
    }
}

void ui_button_release_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_BUTTON_MAX; ++i)
        if (g_buttons[i].active && g_buttons[i].window == window)
            ui_button_destroy(&g_buttons[i]);
}
