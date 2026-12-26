#include "../../../include/nebula/ui/checkbox.h"
#include "../../../include/nebula/event.h"
#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/theme.h"
#include "../../../include/nebula/color.h"
#include "checkbox_internal.h"

#define UI_CHECKBOX_MAX 32u
#define CHECKBOX_BOX_SIZE 16u
#define CHECKBOX_ROW_WIDTH 280u

struct nebula_checkbox {
    nebula_window_t *window;
    nebula_i32 x, y;
    int active;
    nebula_bool checked, enabled;
    char text[NEBULA_CHECKBOX_TEXT_MAX];
};

static struct nebula_checkbox g_checkboxes[UI_CHECKBOX_MAX];

static nebula_bool valid_checkbox(const nebula_checkbox_t *checkbox)
{
    nebula_u32 i;
    if (!checkbox) return NEBULA_FALSE;
    for (i = 0u; i < UI_CHECKBOX_MAX; ++i)
        if (&g_checkboxes[i] == checkbox && g_checkboxes[i].active)
            return NEBULA_TRUE;
    return NEBULA_FALSE;
}

static void copy_text(char *out, const char *text)
{
    nebula_u32 i = 0u;
    if (!text) text = "";
    while (i + 1u < NEBULA_CHECKBOX_TEXT_MAX && text[i]) {
        out[i] = text[i];
        ++i;
    }
    out[i] = '\0';
}

nebula_checkbox_t *ui_checkbox_create(nebula_window_t *window,
                                      const char *text,
                                      nebula_i32 x, nebula_i32 y)
{
    window_info_t info;
    nebula_u32 i;
    if (!window || !text || !window_get_info(window, &info)) return 0;
    for (i = 0u; i < UI_CHECKBOX_MAX; ++i)
        if (!g_checkboxes[i].active) break;
    if (i == UI_CHECKBOX_MAX) return 0;
    g_checkboxes[i].window = window;
    g_checkboxes[i].x = x; g_checkboxes[i].y = y;
    g_checkboxes[i].active = 1;
    g_checkboxes[i].checked = NEBULA_FALSE;
    g_checkboxes[i].enabled = NEBULA_TRUE;
    copy_text(g_checkboxes[i].text, text);
    return &g_checkboxes[i];
}

void ui_checkbox_destroy(nebula_checkbox_t *checkbox)
{
    if (!valid_checkbox(checkbox)) return;
    checkbox->active = 0;
    checkbox->window = 0;
    checkbox->text[0] = '\0';
}

nebula_bool ui_checkbox_set_checked(nebula_checkbox_t *checkbox,
                                    nebula_bool checked)
{
    if (!valid_checkbox(checkbox)) return NEBULA_FALSE;
    checkbox->checked = checked ? NEBULA_TRUE : NEBULA_FALSE;
    return NEBULA_TRUE;
}

nebula_bool ui_checkbox_is_checked(const nebula_checkbox_t *checkbox)
{
    return valid_checkbox(checkbox) ? checkbox->checked : NEBULA_FALSE;
}

nebula_bool ui_checkbox_set_text(nebula_checkbox_t *checkbox, const char *text)
{
    if (!valid_checkbox(checkbox) || !text) return NEBULA_FALSE;
    copy_text(checkbox->text, text);
    return NEBULA_TRUE;
}

nebula_bool ui_checkbox_set_enabled(nebula_checkbox_t *checkbox,
                                    nebula_bool enabled)
{
    if (!valid_checkbox(checkbox)) return NEBULA_FALSE;
    checkbox->enabled = enabled ? NEBULA_TRUE : NEBULA_FALSE;
    return NEBULA_TRUE;
}

void ui_checkbox_draw(nebula_checkbox_t *checkbox)
{
    window_info_t info;
    nebula_i32 x, y;
    if (!valid_checkbox(checkbox) || !window_get_info(checkbox->window, &info))
        return;
    x = (nebula_i32)info.x + checkbox->x;
    y = (nebula_i32)info.y + checkbox->y;
    const nebula_theme_t *t = theme_get();
    nebula_color_t mark = checkbox->enabled ? t->accent : t->text_muted;
    theme_draw_box(x, y, CHECKBOX_BOX_SIZE, CHECKBOX_BOX_SIZE, t->radius / 2u,
                   checkbox->checked ? mark : t->background,
                   checkbox->enabled ? t->accent : t->border);
    if (checkbox->checked) {
        /* tick: a short stroke down, then a long stroke up, 2 px thick */
        nebula_i32 i;
        for (i = 0; i < 3; ++i)
            screen_draw_rect(x + 3 + i, y + 7 + i, 2u, 2u, t->accent_text);
        for (i = 0; i < 6; ++i)
            screen_draw_rect(x + 6 + i, y + 9 - i, 2u, 2u, t->accent_text);
    }
    screen_draw_text(x + (nebula_i32)CHECKBOX_BOX_SIZE + 8, y + 4,
                     checkbox->text, 1u,
                     checkbox->enabled ? t->text : t->text_muted);
}

void ui_checkbox_dispatch_event(const nebula_event_t *event)
{
    nebula_u32 i;
    if (!event || event->type != EVENT_MOUSE_DOWN ||
        event->button != MOUSE_BUTTON_LEFT) return;
    for (i = 0u; i < UI_CHECKBOX_MAX; ++i) {
        struct nebula_checkbox *checkbox = &g_checkboxes[i];
        window_info_t info;
        nebula_i32 left, top;
        if (!checkbox->active || !checkbox->enabled ||
            !window_get_info(checkbox->window, &info)) continue;
        left = (nebula_i32)info.x + checkbox->x;
        top = (nebula_i32)info.y + checkbox->y;
        if (event->x >= left && event->y >= top &&
            (nebula_u32)(event->x - left) < CHECKBOX_ROW_WIDTH &&
            (nebula_u32)(event->y - top) < CHECKBOX_BOX_SIZE + 8u)
            checkbox->checked = checkbox->checked ? NEBULA_FALSE : NEBULA_TRUE;
    }
}

int ui_checkbox_internal_info(void *element, nebula_window_t **window,
                              nebula_i32 *x, nebula_i32 *y)
{
    struct nebula_checkbox *checkbox = (struct nebula_checkbox *)element;
    if (!valid_checkbox(checkbox)) return 0;
    if (window) *window = checkbox->window;
    if (x) *x = checkbox->x;
    if (y) *y = checkbox->y;
    return 1;
}

void ui_checkbox_internal_move(void *element, nebula_i32 x, nebula_i32 y)
{
    struct nebula_checkbox *checkbox = (struct nebula_checkbox *)element;
    if (valid_checkbox(checkbox)) { checkbox->x = x; checkbox->y = y; }
}

/* ---- per-window helpers used by the desktop ------------------------------ */
void ui_checkbox_draw_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_CHECKBOX_MAX; ++i)
        if (g_checkboxes[i].active && g_checkboxes[i].window == window)
            ui_checkbox_draw(&g_checkboxes[i]);
}

/* (x, y) in screen coordinates */
void ui_checkbox_click_window(nebula_window_t *window, nebula_i32 x, nebula_i32 y)
{
    nebula_u32 i;
    window_info_t info;
    if (!window_get_info(window, &info)) return;
    x -= (nebula_i32)info.x;
    y -= (nebula_i32)info.y;
    for (i = 0u; i < UI_CHECKBOX_MAX; ++i) {
        struct nebula_checkbox *w = &g_checkboxes[i];
        if (!w->active || w->window != window || !w->enabled ||
            x < w->x || y < w->y) continue;
        if ((nebula_u32)(x - w->x) < CHECKBOX_ROW_WIDTH &&
            (nebula_u32)(y - w->y) < CHECKBOX_BOX_SIZE + 8u)
            w->checked = w->checked ? NEBULA_FALSE : NEBULA_TRUE;
    }
}

void ui_checkbox_release_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_CHECKBOX_MAX; ++i)
        if (g_checkboxes[i].active && g_checkboxes[i].window == window)
            ui_checkbox_destroy(&g_checkboxes[i]);
}
