#include "../../../include/nebula/ui/slider.h"
#include "../../../include/nebula/event.h"
#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/theme.h"
#include "../../../include/nebula/color.h"
#include "slider_internal.h"

#define UI_SLIDER_MAX 32u
#define SLIDER_TRACK_H 6u
#define SLIDER_KNOB_W 12u

struct nebula_slider {
    nebula_window_t *window;
    nebula_i32 x, y;
    nebula_u32 width, height;
    nebula_i32 minimum, maximum, value;
    int active, dragging, show_value;
    nebula_bool enabled;
};

static struct nebula_slider g_sliders[UI_SLIDER_MAX];

static nebula_bool valid_slider(const nebula_slider_t *slider)
{
    nebula_u32 i;
    if (!slider) return NEBULA_FALSE;
    for (i = 0u; i < UI_SLIDER_MAX; ++i)
        if (&g_sliders[i] == slider && g_sliders[i].active)
            return NEBULA_TRUE;
    return NEBULA_FALSE;
}

static nebula_i32 clamp_value(const struct nebula_slider *slider,
                              nebula_i32 value)
{
    if (value < slider->minimum) return slider->minimum;
    if (value > slider->maximum) return slider->maximum;
    return value;
}

static void value_from_pointer(struct nebula_slider *slider, nebula_i32 px,
                               nebula_i32 left)
{
    nebula_u32 travel = slider->width > SLIDER_KNOB_W
        ? slider->width - SLIDER_KNOB_W : 1u;
    nebula_i32 offset = px - left - (nebula_i32)(SLIDER_KNOB_W / 2u);
    long long range = (long long)slider->maximum - slider->minimum;
    if (offset < 0) offset = 0;
    if ((nebula_u32)offset > travel) offset = (nebula_i32)travel;
    slider->value = (nebula_i32)((long long)slider->minimum +
        (range * offset + (long long)travel / 2) / travel);
}

nebula_slider_t *ui_slider_create(nebula_window_t *window,
                                  nebula_i32 x, nebula_i32 y,
                                  nebula_u32 width, nebula_u32 height)
{
    window_info_t info;
    nebula_u32 i;
    if (!window || width < SLIDER_KNOB_W || height < SLIDER_TRACK_H ||
        !window_get_info(window, &info) || width > info.width ||
        height > info.height) return 0;
    for (i = 0u; i < UI_SLIDER_MAX; ++i)
        if (!g_sliders[i].active) break;
    if (i == UI_SLIDER_MAX) return 0;
    g_sliders[i].window = window;
    g_sliders[i].x = x; g_sliders[i].y = y;
    g_sliders[i].width = width; g_sliders[i].height = height;
    g_sliders[i].minimum = 0; g_sliders[i].maximum = 100;
    g_sliders[i].value = 0;
    g_sliders[i].active = 1; g_sliders[i].dragging = 0;
    g_sliders[i].show_value = 0;
    g_sliders[i].enabled = NEBULA_TRUE;
    return &g_sliders[i];
}

void ui_slider_destroy(nebula_slider_t *slider)
{
    if (!valid_slider(slider)) return;
    slider->active = 0;
    slider->dragging = 0;
    slider->window = 0;
}

nebula_bool ui_slider_set_value(nebula_slider_t *slider, nebula_i32 value)
{
    if (!valid_slider(slider)) return NEBULA_FALSE;
    slider->value = clamp_value(slider, value);
    return NEBULA_TRUE;
}

nebula_i32 ui_slider_get_value(const nebula_slider_t *slider)
{
    return valid_slider(slider) ? slider->value : 0;
}

nebula_bool ui_slider_set_range(nebula_slider_t *slider,
                                nebula_i32 minimum, nebula_i32 maximum)
{
    if (!valid_slider(slider) || minimum >= maximum) return NEBULA_FALSE;
    slider->minimum = minimum;
    slider->maximum = maximum;
    slider->value = clamp_value(slider, slider->value);
    return NEBULA_TRUE;
}

nebula_bool ui_slider_set_enabled(nebula_slider_t *slider,
                                  nebula_bool enabled)
{
    if (!valid_slider(slider)) return NEBULA_FALSE;
    slider->enabled = enabled ? NEBULA_TRUE : NEBULA_FALSE;
    if (!slider->enabled) slider->dragging = 0;
    return NEBULA_TRUE;
}

nebula_bool ui_slider_set_show_value(nebula_slider_t *slider, nebula_bool show)
{
    if (!valid_slider(slider)) return NEBULA_FALSE;
    slider->show_value = show != 0;
    return NEBULA_TRUE;
}

void ui_slider_draw(nebula_slider_t *slider)
{
    window_info_t info;
    nebula_i32 x, y, knob_x;
    nebula_u32 travel;
    long long range, value_offset;
    if (!valid_slider(slider) || !window_get_info(slider->window, &info)) return;
    x = (nebula_i32)info.x + slider->x;
    y = (nebula_i32)info.y + slider->y;
    travel = slider->width - SLIDER_KNOB_W;
    range = (long long)slider->maximum - slider->minimum;
    value_offset = ((long long)slider->value - slider->minimum) * travel / range;
    knob_x = x + (nebula_i32)value_offset;
    const nebula_theme_t *t = theme_get();
    nebula_i32 track_y = y + (nebula_i32)(slider->height - SLIDER_TRACK_H) / 2;
    theme_fill_round(x, track_y, slider->width, SLIDER_TRACK_H, 3u, t->surface);
    /* filled part, up to the middle of the knob */
    theme_fill_round(x, track_y,
                     (nebula_u32)value_offset + SLIDER_KNOB_W / 2u,
                     SLIDER_TRACK_H, 3u,
                     slider->enabled ? t->accent : t->border);
    theme_fill_round(knob_x, y + ((nebula_i32)slider->height - 16) / 2,
                     SLIDER_KNOB_W, 16u, SLIDER_KNOB_W / 2u,
                     slider->enabled ? t->accent : t->text_muted);
    if (slider->show_value)
        theme_draw_number(x + (nebula_i32)slider->width + 8,
                          y + (nebula_i32)(slider->height / 2u) - 4,
                          slider->value, 0,
                          slider->enabled ? t->text : t->text_muted);
}

void ui_slider_dispatch_event(const nebula_event_t *event)
{
    nebula_u32 i;
    if (!event) return;
    for (i = 0u; i < UI_SLIDER_MAX; ++i) {
        struct nebula_slider *slider = &g_sliders[i];
        window_info_t info;
        nebula_i32 left, top;
        if (!slider->active || !slider->enabled ||
            !window_get_info(slider->window, &info)) continue;
        left = (nebula_i32)info.x + slider->x;
        top = (nebula_i32)info.y + slider->y;
        if (event->type == EVENT_MOUSE_DOWN && event->button == MOUSE_BUTTON_LEFT &&
            event->x >= left && event->x < left + (nebula_i32)slider->width &&
            event->y >= top && event->y < top + (nebula_i32)slider->height) {
            slider->dragging = 1;
            value_from_pointer(slider, event->x, left);
        } else if (slider->dragging && event->type == EVENT_MOUSE_MOVE) {
            value_from_pointer(slider, event->x, left);
        } else if (event->type == EVENT_MOUSE_UP &&
                   event->button == MOUSE_BUTTON_LEFT) {
            slider->dragging = 0;
        }
    }
}

int ui_slider_internal_info(void *element, nebula_window_t **window,
                            nebula_i32 *x, nebula_i32 *y)
{
    struct nebula_slider *slider = (struct nebula_slider *)element;
    if (!valid_slider(slider)) return 0;
    if (window) *window = slider->window;
    if (x) *x = slider->x;
    if (y) *y = slider->y;
    return 1;
}

void ui_slider_internal_move(void *element, nebula_i32 x, nebula_i32 y)
{
    struct nebula_slider *slider = (struct nebula_slider *)element;
    if (valid_slider(slider)) { slider->x = x; slider->y = y; }
}

/* ---- per-window helpers used by the desktop ------------------------------ */
void ui_slider_draw_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_SLIDER_MAX; ++i)
        if (g_sliders[i].active && g_sliders[i].window == window)
            ui_slider_draw(&g_sliders[i]);
}

/* (x, y) in screen coordinates */
void ui_slider_click_window(nebula_window_t *window, nebula_i32 x, nebula_i32 y)
{
    nebula_u32 i;
    window_info_t info;
    if (!window_get_info(window, &info)) return;
    x -= (nebula_i32)info.x;
    y -= (nebula_i32)info.y;
    for (i = 0u; i < UI_SLIDER_MAX; ++i) {
        struct nebula_slider *w = &g_sliders[i];
        if (!w->active || w->window != window || !w->enabled ||
            x < w->x || y < w->y) continue;
        if ((nebula_u32)(x - w->x) < w->width &&
            (nebula_u32)(y - w->y) < w->height) {
            w->dragging = 1;
            value_from_pointer(w, x, w->x);
        }
    }
}

/* (x, y) in screen coordinates; returns 1 if a value changed */
int ui_slider_drag(nebula_i32 x)
{
    nebula_u32 i;
    int changed = 0;
    for (i = 0u; i < UI_SLIDER_MAX; ++i) {
        struct nebula_slider *w = &g_sliders[i];
        window_info_t info;
        nebula_i32 before = w->value;
        if (!w->active || !w->dragging ||
            !window_get_info(w->window, &info)) continue;
        value_from_pointer(w, x, (nebula_i32)info.x + w->x);
        if (w->value != before) changed = 1;
    }
    return changed;
}

void ui_slider_release_drag(void)
{
    nebula_u32 i;
    for (i = 0u; i < UI_SLIDER_MAX; ++i)
        g_sliders[i].dragging = 0;
}

void ui_slider_release_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_SLIDER_MAX; ++i)
        if (g_sliders[i].active && g_sliders[i].window == window)
            ui_slider_destroy(&g_sliders[i]);
}
