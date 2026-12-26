#include "../../../include/nebula/ui/choice.h"
#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/theme.h"
#include "choice_internal.h"

#define UI_CHOICE_MAX 16u
#define ROW 20u             /* radio, list and dropdown items */
#define BAR 24u             /* dropdown box and tab bar */
#define ARROW_W 16u         /* list scroll strip */

enum { RADIO, DROPDOWN, LIST, TABS };

struct nebula_choice {
    nebula_window_t *window;
    nebula_i32 x, y;
    nebula_u32 width, rows, count, first;
    int active, kind, selected, open;
    nebula_choice_callback_t callback;
    void *userdata;
    char items[NEBULA_CHOICE_ITEMS_MAX][NEBULA_CHOICE_TEXT_MAX];
};

static struct nebula_choice g_choices[UI_CHOICE_MAX];

static int valid(const struct nebula_choice *c)
{
    nebula_u32 i;
    for (i = 0u; i < UI_CHOICE_MAX; ++i)
        if (&g_choices[i] == c) return c->active;
    return 0;
}

static nebula_choice_t *create(nebula_window_t *window, int kind,
                               nebula_i32 x, nebula_i32 y,
                               nebula_u32 width, nebula_u32 rows)
{
    window_info_t info;
    nebula_u32 i;
    if (!window || width < 40u || !rows || !window_get_info(window, &info))
        return 0;
    for (i = 0u; i < UI_CHOICE_MAX; ++i) {
        struct nebula_choice *c = &g_choices[i];
        if (c->active) continue;
        c->window = window; c->kind = kind;
        c->x = x; c->y = y; c->width = width; c->rows = rows;
        c->count = 0u; c->first = 0u;
        c->selected = -1; c->open = 0; c->active = 1;
        c->callback = 0; c->userdata = 0;
        return c;
    }
    return 0;
}

nebula_choice_t *ui_radio_create(nebula_window_t *w, nebula_i32 x,
                                 nebula_i32 y, nebula_u32 width)
{
    return create(w, RADIO, x, y, width, 1u);
}

nebula_choice_t *ui_dropdown_create(nebula_window_t *w, nebula_i32 x,
                                    nebula_i32 y, nebula_u32 width)
{
    return create(w, DROPDOWN, x, y, width, 1u);
}

nebula_choice_t *ui_list_create(nebula_window_t *w, nebula_i32 x,
                                nebula_i32 y, nebula_u32 width,
                                nebula_u32 rows)
{
    return create(w, LIST, x, y, width, rows);
}

nebula_choice_t *ui_tabs_create(nebula_window_t *w, nebula_i32 x,
                                nebula_i32 y, nebula_u32 width)
{
    return create(w, TABS, x, y, width, 1u);
}

void ui_choice_destroy(nebula_choice_t *c)
{
    if (!valid(c)) return;
    c->active = 0;
    c->open = 0;
    c->window = 0;
}

nebula_bool ui_choice_add(nebula_choice_t *c, const char *text)
{
    nebula_u32 i = 0u;
    if (!valid(c) || !text || c->count >= NEBULA_CHOICE_ITEMS_MAX)
        return NEBULA_FALSE;
    while (i + 1u < NEBULA_CHOICE_TEXT_MAX && text[i]) {
        c->items[c->count][i] = text[i];
        ++i;
    }
    c->items[c->count][i] = '\0';
    /* radios, dropdowns and tabs always show a choice */
    if (!c->count++ && c->kind != LIST) c->selected = 0;
    return NEBULA_TRUE;
}

void ui_choice_clear(nebula_choice_t *c)
{
    if (!valid(c)) return;
    c->count = 0u; c->first = 0u;
    c->selected = -1; c->open = 0;
}

int ui_choice_selected(const nebula_choice_t *c)
{
    return valid(c) ? c->selected : -1;
}

nebula_bool ui_choice_select(nebula_choice_t *c, int index)
{
    if (!valid(c) || index < 0 || (nebula_u32)index >= c->count)
        return NEBULA_FALSE;
    c->selected = index;
    if (c->kind == LIST) {          /* scroll it into view */
        if ((nebula_u32)index < c->first) c->first = (nebula_u32)index;
        else if ((nebula_u32)index >= c->first + c->rows)
            c->first = (nebula_u32)index - c->rows + 1u;
    }
    return NEBULA_TRUE;
}

nebula_bool ui_choice_on_change(nebula_choice_t *c,
                                nebula_choice_callback_t callback,
                                void *userdata)
{
    if (!valid(c)) return NEBULA_FALSE;
    c->callback = callback;
    c->userdata = userdata;
    return NEBULA_TRUE;
}

/* text cut to the given width, 6 px a character */
static void text_in(nebula_i32 x, nebula_i32 y, nebula_u32 width,
                    const char *text, nebula_color_t color)
{
    char out[NEBULA_CHOICE_TEXT_MAX];
    nebula_u32 i, fit = width / 6u;
    for (i = 0u; i < fit && i + 1u < NEBULA_CHOICE_TEXT_MAX && text[i]; ++i)
        out[i] = text[i];
    out[i] = '\0';
    screen_draw_text(x, y, out, 1u, color);
}

static void rows_draw(const struct nebula_choice *c, nebula_i32 x,
                      nebula_i32 y, nebula_u32 width, nebula_u32 first,
                      nebula_u32 rows)
{
    const nebula_theme_t *t = theme_get();
    nebula_u32 r;
    for (r = 0u; r < rows && first + r < c->count; ++r) {
        int on = (int)(first + r) == c->selected;
        nebula_i32 top = y + (nebula_i32)(r * ROW);
        if (on)
            screen_draw_rect(x + 1, top, width - 2u, ROW, t->accent);
        text_in(x + 8, top + 6, width - 16u, c->items[first + r],
                on ? t->accent_text : t->text);
    }
}

/* the body of a widget; the open part of a dropdown is drawn separately */
static void body_draw(struct nebula_choice *c)
{
    const nebula_theme_t *t = theme_get();
    window_info_t info;
    nebula_i32 x, y;
    nebula_u32 i;
    if (!valid(c) || !window_get_info(c->window, &info)) return;
    x = (nebula_i32)info.x + c->x;
    y = (nebula_i32)info.y + c->y;
    if (c->kind == RADIO) {
        for (i = 0u; i < c->count; ++i) {
            nebula_i32 top = y + (nebula_i32)(i * ROW);
            int on = (int)i == c->selected;
            theme_draw_box(x, top + 2, 16u, 16u, 8u, t->background,
                           on ? t->accent : t->border);
            if (on) theme_fill_round(x + 4, top + 6, 8u, 8u, 4u, t->accent);
            text_in(x + 24, top + 6, c->width - 24u, c->items[i], t->text);
        }
    } else if (c->kind == DROPDOWN) {
        theme_draw_box(x, y, c->width, BAR, t->radius, t->surface,
                       c->open ? t->accent : t->border);
        if (c->selected >= 0)
            text_in(x + 8, y + 8, c->width - 28u, c->items[c->selected],
                    t->text);
        for (i = 0u; i < 4u; ++i)           /* small down arrow */
            screen_draw_rect(x + (nebula_i32)(c->width - 16u + i),
                             y + 10 + (nebula_i32)i, 8u - 2u * i, 1u,
                             t->text_muted);
    } else if (c->kind == LIST) {
        nebula_u32 h = c->rows * ROW + 2u;
        theme_draw_box(x, y, c->width, h, 4u, t->background, t->border);
        if (c->count > c->rows) {
            nebula_i32 ax = x + (nebula_i32)(c->width - ARROW_W);
            rows_draw(c, x, y + 1, c->width - ARROW_W, c->first, c->rows);
            text_in(ax + 5, y + 4, 6u, "^", t->text_muted);
            text_in(ax + 5, y + (nebula_i32)h - 12, 6u, "v", t->text_muted);
        } else {
            rows_draw(c, x, y + 1, c->width, 0u, c->rows);
        }
    } else if (c->count) {
        nebula_u32 each = c->width / c->count;
        screen_draw_rect(x, y + (nebula_i32)BAR - 1, c->width, 1u, t->border);
        for (i = 0u; i < c->count; ++i) {
            nebula_i32 left = x + (nebula_i32)(i * each);
            int on = (int)i == c->selected;
            text_in(left + 8, y + 8, each > 16u ? each - 16u : 0u,
                    c->items[i], on ? t->text : t->text_muted);
            if (on)
                screen_draw_rect(left, y + (nebula_i32)BAR - 3, each, 3u,
                                 t->accent);
        }
    }
}

static void popup_draw(const struct nebula_choice *c)
{
    const nebula_theme_t *t = theme_get();
    window_info_t info;
    nebula_i32 x, y;
    if (!c->open || !window_get_info(c->window, &info)) return;
    x = (nebula_i32)info.x + c->x;
    y = (nebula_i32)info.y + c->y + (nebula_i32)BAR + 2;
    theme_draw_box(x, y, c->width, c->count * ROW + 2u, 4u, t->surface,
                   t->border);
    rows_draw(c, x, y + 1, c->width, 0u, c->count);
}

void ui_choice_draw(nebula_choice_t *c)
{
    if (!valid(c)) return;
    body_draw(c);
    popup_draw(c);
}

void ui_choice_draw_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_CHOICE_MAX; ++i)
        if (g_choices[i].active && g_choices[i].window == window)
            body_draw(&g_choices[i]);
    /* open dropdowns last, so that they cover the widgets under them */
    for (i = 0u; i < UI_CHOICE_MAX; ++i)
        if (g_choices[i].active && g_choices[i].window == window)
            popup_draw(&g_choices[i]);
}

static void pick(struct nebula_choice *c, nebula_u32 index)
{
    if (index >= c->count || (int)index == c->selected) return;
    c->selected = (int)index;
    if (c->callback) c->callback(c->selected, c->userdata);
}

static void scroll(struct nebula_choice *c, int step)
{
    if (step < 0 && c->first) --c->first;
    else if (step > 0 && c->first + c->rows < c->count) ++c->first;
}

int ui_choice_click_window(nebula_window_t *window, nebula_i32 x, nebula_i32 y)
{
    window_info_t info;
    nebula_u32 i;
    if (!window_get_info(window, &info)) return 0;
    x -= (nebula_i32)info.x;
    y -= (nebula_i32)info.y;
    /* an open dropdown takes the next click, wherever it lands */
    for (i = 0u; i < UI_CHOICE_MAX; ++i) {
        struct nebula_choice *c = &g_choices[i];
        nebula_i32 top;
        if (!c->active || c->window != window || !c->open) continue;
        c->open = 0;
        top = c->y + (nebula_i32)BAR + 3;
        if (x >= c->x && x < c->x + (nebula_i32)c->width && y >= top)
            pick(c, (nebula_u32)(y - top) / ROW);
        return 1;
    }
    for (i = 0u; i < UI_CHOICE_MAX; ++i) {
        struct nebula_choice *c = &g_choices[i];
        nebula_u32 dx, dy;
        if (!c->active || c->window != window || x < c->x || y < c->y)
            continue;
        dx = (nebula_u32)(x - c->x);
        dy = (nebula_u32)(y - c->y);
        if (dx >= c->width) continue;
        if (c->kind == RADIO && dy < c->count * ROW) {
            pick(c, dy / ROW);
        } else if (c->kind == DROPDOWN && dy < BAR) {
            c->open = c->count != 0u;
        } else if (c->kind == LIST && dy < c->rows * ROW + 2u) {
            if (c->count > c->rows && dx >= c->width - ARROW_W)
                scroll(c, dy < c->rows * ROW / 2u ? -1 : 1);
            else if (dy >= 1u && (dy - 1u) / ROW < c->rows)
                pick(c, c->first + (dy - 1u) / ROW);
        } else if (c->kind == TABS && dy < BAR && c->count) {
            pick(c, dx / (c->width / c->count));
        } else {
            continue;
        }
        return 1;           /* the callback may have closed the window */
    }
    return 0;
}

/* for programs that run their own event loop */
int ui_choice_dispatch_event(const nebula_event_t *event)
{
    nebula_u32 i;
    if (!event) return 0;
    for (i = 0u; i < UI_CHOICE_MAX; ++i) {
        struct nebula_choice *c = &g_choices[i];
        window_info_t info;
        if (!c->active || !window_get_info(c->window, &info)) continue;
        if (event->type == EVENT_MOUSE_DOWN &&
            event->button == MOUSE_BUTTON_LEFT) {
            if (ui_choice_click_window(c->window, event->x, event->y))
                return 1;
        } else if (event->type == EVENT_MOUSE_SCROLL && c->kind == LIST) {
            nebula_i32 x = event->x - (nebula_i32)info.x - c->x;
            nebula_i32 y = event->y - (nebula_i32)info.y - c->y;
            if (x >= 0 && x < (nebula_i32)c->width && y >= 0 &&
                y < (nebula_i32)(c->rows * ROW))
                scroll(c, event->scroll > 0 ? -1 : 1);
        }
    }
    return 0;
}

void ui_choice_release_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_CHOICE_MAX; ++i)
        if (g_choices[i].active && g_choices[i].window == window)
            ui_choice_destroy(&g_choices[i]);
}
