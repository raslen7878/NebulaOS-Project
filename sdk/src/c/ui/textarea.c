#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/theme.h"
#include "../../../include/nebula/ui/textarea.h"

#define AREAS  4
#define LINE_H 18
#define BAR_W  24

struct nebula_textarea {
    nebula_window_t *window;              /* 0 = free */
    int x, y;
    unsigned width, height;
    char text[UI_TEXTAREA_CAP];
    int length, cursor, top, focused;     /* top = first visible line */
    void (*changed)(void *);
    void *userdata;
};
static struct nebula_textarea g_areas[AREAS];

static int char_width(char c)
{
    char one[2] = { c, 0 };
    return c == '\r' ? 0 : (int)screen_text_width(one);
}

/* where the visual line after the one starting at `start` begins */
static int next_line(const struct nebula_textarea *a, int start)
{
    int i = start, used = 0, room = (int)a->width - BAR_W - 12;
    while (i < a->length && a->text[i] != '\n') {
        used += char_width(a->text[i]);
        if (used > room && i > start)
            return i;
        ++i;
    }
    return i < a->length ? i + 1 : i;
}

static int line_count(const struct nebula_textarea *a)
{
    int start = 0, n = 1, next;
    for (;;) {
        next = next_line(a, start);
        if (next >= a->length &&
            !(next > start && a->text[next - 1] == '\n'))
            return n;
        start = next;
        ++n;
    }
}

static int line_start(const struct nebula_textarea *a, int line)
{
    int start = 0;
    while (line-- > 0)
        start = next_line(a, start);
    return start;
}

static int cursor_line(const struct nebula_textarea *a)
{
    int n = line_count(a), line = 0, start = 0;
    while (line + 1 < n && next_line(a, start) <= a->cursor) {
        start = next_line(a, start);
        ++line;
    }
    return line;
}

static int rows(const struct nebula_textarea *a)
{
    int r = ((int)a->height - 8) / LINE_H;
    return r > 0 ? r : 1;
}

static void follow_cursor(struct nebula_textarea *a)
{
    int line = cursor_line(a);
    if (line < a->top) a->top = line;
    if (line >= a->top + rows(a)) a->top = line - rows(a) + 1;
}

/* position in `line` closest to pixel column px */
static int position_at(const struct nebula_textarea *a, int line, int px)
{
    int i = line_start(a, line), x = 0;
    int end = next_line(a, i);
    if (line + 1 < line_count(a) && end > i)
        --end;                             /* stay on this line */
    while (i < end) {
        int w = char_width(a->text[i]);
        if (x + w / 2 >= px) break;
        x += w;
        ++i;
    }
    return i;
}

static int column_of_cursor(const struct nebula_textarea *a)
{
    int i = line_start(a, cursor_line(a)), x = 0;
    for (; i < a->cursor; ++i)
        x += char_width(a->text[i]);
    return x;
}

static void move_lines(struct nebula_textarea *a, int delta)
{
    int line = cursor_line(a) + delta, last = line_count(a) - 1;
    int column = column_of_cursor(a);
    if (line < 0) line = 0;
    if (line > last) line = last;
    a->cursor = position_at(a, line, column);
}

static int insert(struct nebula_textarea *a, char c)
{
    int i;
    if (a->length >= UI_TEXTAREA_CAP - 1)
        return 0;
    for (i = a->length; i >= a->cursor; --i)
        a->text[i + 1] = a->text[i];
    a->text[a->cursor++] = c;
    ++a->length;
    return 1;
}

static int erase(struct nebula_textarea *a, int at)
{
    int i;
    if (at < 0 || at >= a->length)
        return 0;
    for (i = at; i < a->length; ++i)
        a->text[i] = a->text[i + 1];
    --a->length;
    return 1;
}

nebula_textarea_t *ui_textarea_create(nebula_window_t *window, int x, int y,
                                      unsigned width, unsigned height)
{
    int i;
    if (!window || width < 80u || height < 40u)
        return 0;
    for (i = 0; i < AREAS; ++i)
        if (!g_areas[i].window) {
            struct nebula_textarea *a = &g_areas[i];
            a->window = window;
            a->x = x; a->y = y; a->width = width; a->height = height;
            a->text[0] = '\0';
            a->length = a->cursor = a->top = 0;
            a->focused = 1;
            a->changed = 0;
            a->userdata = 0;
            return a;
        }
    return 0;
}

nebula_bool ui_textarea_set_text(nebula_textarea_t *a, const char *text)
{
    int n = 0;
    if (!a || !text)
        return NEBULA_FALSE;
    while (text[n] && n < UI_TEXTAREA_CAP)
        ++n;
    if (n >= UI_TEXTAREA_CAP)
        return NEBULA_FALSE;
    for (a->length = 0; a->length < n; ++a->length)
        a->text[a->length] = text[a->length];
    a->text[n] = '\0';
    a->cursor = a->top = 0;
    return NEBULA_TRUE;
}

const char *ui_textarea_text(const nebula_textarea_t *a)
{
    return a ? a->text : "";
}

void ui_textarea_on_change(nebula_textarea_t *a, void (*changed)(void *),
                           void *userdata)
{
    if (a) { a->changed = changed; a->userdata = userdata; }
}

void ui_textarea_draw_window(nebula_window_t *window)
{
    const nebula_theme_t *t = theme_get();
    window_info_t info;
    char line[160];
    int i, row;

    if (!window_get_info(window, &info))
        return;
    for (i = 0; i < AREAS; ++i) {
        struct nebula_textarea *a = &g_areas[i];
        int x, y, start, n, caret;
        if (a->window != window)
            continue;
        x = (int)info.x + a->x;
        y = (int)info.y + a->y;
        screen_draw_rect(x, y, a->width, a->height, t->accent);
        screen_draw_rect(x + 1, y + 1, a->width - 2u, a->height - 2u,
                         t->background);
        screen_draw_rect(x + (int)a->width - BAR_W, y + 1, 1u,
                         a->height - 2u, t->accent);
        screen_draw_text(x + (int)a->width - 16, y + 8, "^", 1u, t->text);
        screen_draw_text(x + (int)a->width - 16, y + (int)a->height - 18,
                         "v", 1u, t->text);
        n = line_count(a);
        caret = cursor_line(a);
        start = line_start(a, a->top);
        for (row = 0; row < rows(a) && a->top + row < n; ++row) {
            int end = next_line(a, start), k = 0, j;
            for (j = start; j < end && k < (int)sizeof(line) - 1; ++j)
                if (a->text[j] != '\n' && a->text[j] != '\r')
                    line[k++] = a->text[j];
            line[k] = '\0';
            screen_draw_text(x + 6, y + 8 + row * LINE_H, line, 1u, t->text);
            if (a->focused && a->top + row == caret)
                screen_draw_rect(x + 6 + column_of_cursor(a),
                                 y + 5 + row * LINE_H, 1u, 14u, t->accent);
            start = end;
        }
    }
}

void ui_textarea_click_window(nebula_window_t *window, int x, int y)
{
    window_info_t info;
    int i;
    if (!window_get_info(window, &info))
        return;
    x -= (int)info.x;
    y -= (int)info.y;
    for (i = 0; i < AREAS; ++i) {
        struct nebula_textarea *a = &g_areas[i];
        int px, py, line, last;
        if (a->window != window)
            continue;
        px = x - a->x;
        py = y - a->y;
        a->focused = px >= 0 && py >= 0 && px < (int)a->width &&
                     py < (int)a->height;
        if (!a->focused)
            continue;
        last = line_count(a) - 1;
        if (px >= (int)a->width - BAR_W) {             /* scroll buttons */
            int step = rows(a) / 2 + 1;
            a->top += py < (int)a->height / 2 ? -step : step;
            if (a->top > last - rows(a) + 1) a->top = last - rows(a) + 1;
            if (a->top < 0) a->top = 0;
        } else {
            line = a->top + (py > 4 ? (py - 4) / LINE_H : 0);
            a->cursor = position_at(a, line > last ? last : line, px - 6);
        }
    }
}

int ui_textarea_key_window(nebula_window_t *window, char key)
{
    int i, k, changed = 0;
    for (i = 0; i < AREAS; ++i) {
        struct nebula_textarea *a = &g_areas[i];
        if (a->window != window || !a->focused)
            continue;
        switch (key) {
        case 0x02: if (a->cursor > 0) --a->cursor; break;          /* left */
        case 0x06: if (a->cursor < a->length) ++a->cursor; break;  /* right */
        case 0x10: move_lines(a, -1); break;                       /* up */
        case 0x0E: move_lines(a, 1); break;                        /* down */
        case 0x15: move_lines(a, -rows(a)); break;                 /* page up */
        case 0x04: move_lines(a, rows(a)); break;                  /* page down */
        case 0x01: a->cursor = line_start(a, cursor_line(a)); break;
        case 0x05: a->cursor = position_at(a, cursor_line(a), 1 << 20); break;
        case 0x7F: changed = erase(a, a->cursor); break;
        case '\b':
            if (a->cursor > 0) changed = erase(a, --a->cursor);
            break;
        case '\t':
            for (k = 0; k < 4; ++k) changed |= insert(a, ' ');
            break;
        case '\n':
        case '\r':
            changed = insert(a, '\n');
            break;
        default:
            if (key < ' ') return 0;
            changed = insert(a, key);
        }
        follow_cursor(a);
        if (changed && a->changed)
            a->changed(a->userdata);
        return 1;
    }
    return 0;
}

void ui_textarea_release_window(nebula_window_t *window)
{
    int i;
    for (i = 0; i < AREAS; ++i)
        if (g_areas[i].window == window)
            g_areas[i].window = 0;
}
