#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/theme.h"
#include "../../../include/nebula/ui/menu.h"

#define MENU_W 170
#define ROW_H  28
#define TITLE_W 72
#define BAR_Y  40
#define BARS   4

static struct {
    nebula_window_t *window;             /* 0 = no popup open */
    int x, y, count, hot;                /* hot = keyboard row, -1 none */
    int from_bar;                        /* bar menu index, -1 for a popup */
    const char *const *items;
    void (*selected)(int, void *);
    void *userdata;
} g;

static struct bar {
    nebula_window_t *window;             /* 0 = free */
    const ui_menu_t *menus;
    int count;
    void (*selected)(int, int, void *);
    void *userdata;
} g_bars[BARS];

static struct bar *bar_of(nebula_window_t *window)
{
    int i;
    for (i = 0; i < BARS; ++i)
        if (g_bars[i].window == window)
            return &g_bars[i];
    return 0;
}

static int separator(const char *item)
{
    return item[0] == '-' && !item[1];
}

static void open_at(nebula_window_t *window, int x, int y,
                    const char *const *items, int count)
{
    window_info_t info;
    g.window = 0;
    if (!items || count <= 0 || !window_get_info(window, &info))
        return;
    if (count > UI_MENU_ITEMS)
        count = UI_MENU_ITEMS;
    if (x + MENU_W > (int)info.width) x = (int)info.width - MENU_W;
    if (y + count * ROW_H + 4 > (int)info.height)
        y = (int)info.height - count * ROW_H - 4;
    g.window = window;
    g.x = x < 0 ? 0 : x;
    g.y = y < BAR_Y ? BAR_Y : y;          /* below the title bar */
    g.items = items;
    g.count = count;
    g.hot = -1;
    g.from_bar = -1;
}

void ui_menu_popup(nebula_window_t *window, int x, int y,
                   const char *const *items, int count,
                   void (*selected)(int, void *), void *userdata)
{
    open_at(window, x, y, items, count);
    g.selected = selected;
    g.userdata = userdata;
}

static void open_bar_menu(struct bar *b, int index)
{
    open_at(b->window, 8 + index * TITLE_W, BAR_Y + UI_MENUBAR_H,
            b->menus[index].items, b->menus[index].count);
    g.from_bar = index;
}

nebula_bool ui_menubar_create(nebula_window_t *window, const ui_menu_t *menus,
                              int count, void (*selected)(int, int, void *),
                              void *userdata)
{
    struct bar *b = bar_of(window);
    if (!window || !menus || count <= 0)
        return NEBULA_FALSE;
    if (!b)
        b = bar_of(0);
    if (!b)
        return NEBULA_FALSE;
    b->window = window;
    b->menus = menus;
    b->count = count > UI_MENUBAR_MENUS ? UI_MENUBAR_MENUS : count;
    b->selected = selected;
    b->userdata = userdata;
    return NEBULA_TRUE;
}

/* close the popup, then run the callback (which may close the window) */
static void choose(int index)
{
    struct bar *b = g.from_bar >= 0 ? bar_of(g.window) : 0;
    int menu = g.from_bar;
    g.window = 0;
    if (index < 0 || index >= g.count || separator(g.items[index]))
        return;
    if (b) {
        if (b->selected)
            b->selected(menu, index, b->userdata);
    } else if (g.selected) {
        g.selected(index, g.userdata);
    }
}

void ui_menu_draw_window(nebula_window_t *window)
{
    const nebula_theme_t *t = theme_get();
    struct bar *b = bar_of(window);
    window_info_t info;
    int x, y, i;

    if (!window_get_info(window, &info))
        return;
    if (window && b) {
        x = (int)info.x;
        y = (int)info.y + BAR_Y;
        screen_draw_rect(x, y, info.width, UI_MENUBAR_H, t->surface);
        for (i = 0; i < b->count; ++i) {
            if (g.window == window && g.from_bar == i)
                screen_draw_rect(x + 8 + i * TITLE_W, y + 2, TITLE_W - 4,
                                 UI_MENUBAR_H - 4, t->accent);
            screen_draw_text(x + 20 + i * TITLE_W, y + 9, b->menus[i].title,
                             1u, t->text);
        }
    }
    if (g.window != window)
        return;
    x = (int)info.x + g.x;
    y = (int)info.y + g.y;
    screen_draw_rect(x, y, MENU_W, (unsigned)(g.count * ROW_H + 4), t->accent);
    screen_draw_rect(x + 1, y + 1, MENU_W - 2, (unsigned)(g.count * ROW_H + 2),
                     t->surface);
    for (i = 0; i < g.count; ++i) {
        int row = y + 2 + i * ROW_H;
        if (separator(g.items[i])) {
            screen_draw_rect(x + 10, row + ROW_H / 2, MENU_W - 20, 1u,
                             t->border);
            continue;
        }
        if (i == g.hot)
            screen_draw_rect(x + 3, row, MENU_W - 6, ROW_H, t->accent);
        screen_draw_text(x + 14, row + 10, g.items[i], 1u, t->text);
    }
}

int ui_menu_click_window(nebula_window_t *window, int x, int y)
{
    struct bar *b = window ? bar_of(window) : 0;
    window_info_t info;
    int was_open = -1, took = 0, index;

    if (!window_get_info(window, &info))
        return 0;
    x -= (int)info.x;
    y -= (int)info.y;
    if (g.window == window) {
        int mx = x - g.x, my = y - g.y - 2;
        if (mx >= 0 && mx < MENU_W && my >= 0 && my < g.count * ROW_H) {
            choose(my / ROW_H);
            return 1;
        }
        was_open = g.from_bar;
        g.window = 0;                     /* a click elsewhere closes it */
        took = 1;
    }
    if (b && y >= BAR_Y && y < BAR_Y + UI_MENUBAR_H) {
        index = x >= 8 ? (x - 8) / TITLE_W : -1;
        if (index >= 0 && index < b->count && index != was_open)
            open_bar_menu(b, index);
        return 1;
    }
    return took;
}

static void step(int delta)
{
    int tries;
    for (tries = 0; tries < g.count; ++tries) {
        g.hot = g.hot < 0 ? (delta > 0 ? 0 : g.count - 1)
                          : (g.hot + delta + g.count) % g.count;
        if (!separator(g.items[g.hot]))
            return;
    }
}

int ui_menu_key_window(nebula_window_t *window, char key)
{
    struct bar *b;
    if (!window || g.window != window)
        return 0;
    b = g.from_bar >= 0 ? bar_of(window) : 0;
    if (key == 0x0E) {                               /* down */
        step(1);
    } else if (key == 0x10) {                        /* up */
        step(-1);
    } else if (key == '\n' || key == '\r') {
        choose(g.hot);
    } else if (b && (key == 0x02 || key == 0x06)) {  /* left, right */
        open_bar_menu(b, (g.from_bar + (key == 0x06 ? 1 : b->count - 1)) %
                         b->count);
    } else {
        g.window = 0;
        return key == 0x1B;               /* other keys go on to the window */
    }
    return 1;
}

void ui_menu_release_window(nebula_window_t *window)
{
    struct bar *b = window ? bar_of(window) : 0;
    if (g.window == window)
        g.window = 0;
    if (b)
        b->window = 0;
}
