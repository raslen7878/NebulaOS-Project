#include "../../include/nebula/window.h"
#include "../../backend/project/include/window_manager.h"

struct nebula_window {
    nebula_u32 id;
    int active;
    char title[NEBULA_WINDOW_TITLE_MAX];
};

static struct nebula_window g_windows[WINDOW_MANAGER_MAX_WINDOWS];
static nebula_u32 g_next_app_type = 3u;

static nebula_size text_length(const char *text)
{
    nebula_size n = 0u;
    if (text) while (text[n]) ++n;
    return n;
}

static void text_copy(char *out, nebula_size capacity, const char *text)
{
    nebula_size i = 0u;
    if (!capacity) return;
    if (text) while (i + 1u < capacity && text[i]) {
        out[i] = text[i];
        ++i;
    }
    out[i] = '\0';
}

static struct nebula_window *find_window(const nebula_window_t *window)
{
    nebula_u32 i;
    if (!window) return 0;
    for (i = 0u; i < WINDOW_MANAGER_MAX_WINDOWS; ++i)
        if (&g_windows[i] == window && g_windows[i].active)
            return &g_windows[i];
    return 0;
}

nebula_window_t *window_create(const char *title,
                               nebula_u32 width, nebula_u32 height)
{
    nebula_u32 i, id;
    if (!title || !title[0] || !width || !height)
        return 0;
    for (i = 0u; i < WINDOW_MANAGER_MAX_WINDOWS; ++i)
        if (!g_windows[i].active) break;
    if (i == WINDOW_MANAGER_MAX_WINDOWS) return 0;

    /* The current manager identifies built-in windows by type. Give each
       SDK window a distinct type value so multiple app windows can coexist. */
    if (g_next_app_type == 0xFFFFFFFFu) return 0;
    id = window_manager_open((wm_window_type_t)g_next_app_type++, title);
    if (!id) return 0;
    g_windows[i].id = id;
    g_windows[i].active = 1;
    text_copy(g_windows[i].title, sizeof(g_windows[i].title), title);
    if (window_manager_set_rect(id, 40u, 60u, width, height) < 0) {
        window_manager_close(id);
        g_windows[i].active = 0;
        return 0;
    }
    return &g_windows[i];
}

void window_destroy(nebula_window_t *window)
{
    struct nebula_window *entry = find_window(window);
    if (!entry) return;
    window_manager_close(entry->id);
    entry->active = 0;
    entry->id = 0u;
    entry->title[0] = '\0';
}

nebula_bool window_show(nebula_window_t *window)
{
    struct nebula_window *entry = find_window(window);
    return entry && window_manager_focus(entry->id) == 0 ? NEBULA_TRUE : NEBULA_FALSE;
}

nebula_bool window_hide(nebula_window_t *window)
{
    struct nebula_window *entry = find_window(window);
    return entry && window_manager_minimize(entry->id) == 0 ? NEBULA_TRUE : NEBULA_FALSE;
}

nebula_bool window_move(nebula_window_t *window, nebula_u32 x, nebula_u32 y)
{
    struct nebula_window *entry = find_window(window);
    wm_rect_t rect;
    if (!entry || window_manager_get_rect(entry->id, &rect) < 0)
        return NEBULA_FALSE;
    return window_manager_set_rect(entry->id, x, y, rect.w, rect.h) == 0
        ? NEBULA_TRUE : NEBULA_FALSE;
}

nebula_bool window_resize(nebula_window_t *window,
                          nebula_u32 width, nebula_u32 height)
{
    struct nebula_window *entry = find_window(window);
    wm_rect_t rect;
    if (!entry || !width || !height ||
        window_manager_get_rect(entry->id, &rect) < 0)
        return NEBULA_FALSE;
    return window_manager_set_rect(entry->id, rect.x, rect.y, width, height) == 0
        ? NEBULA_TRUE : NEBULA_FALSE;
}

nebula_bool window_minimize(nebula_window_t *window)
{
    return window_hide(window);
}

nebula_bool window_maximize(nebula_window_t *window)
{
    struct nebula_window *entry = find_window(window);
    if (!entry) return NEBULA_FALSE;
    if (window_manager_is_minimized(entry->id) &&
        window_manager_focus(entry->id) != 0)
        return NEBULA_FALSE;
    if (window_manager_is_maximized(entry->id)) return NEBULA_TRUE;
    return window_manager_toggle_maximize(entry->id, 0, 0)
        ? NEBULA_TRUE : NEBULA_FALSE;
}

nebula_bool window_get_info(const nebula_window_t *window,
                            window_info_t *out_info)
{
    struct nebula_window *entry = find_window(window);
    wm_rect_t rect;
    if (!entry || !out_info || window_manager_get_rect(entry->id, &rect) < 0)
        return NEBULA_FALSE;
    out_info->x = rect.x;
    out_info->y = rect.y;
    out_info->width = rect.w;
    out_info->height = rect.h;
    out_info->state = window_manager_is_minimized(entry->id)
        ? WINDOW_STATE_MINIMIZED
        : window_manager_is_maximized(entry->id)
            ? WINDOW_STATE_MAXIMIZED : WINDOW_STATE_OPEN;
    text_copy(out_info->title, sizeof(out_info->title), entry->title);
    return NEBULA_TRUE;
}

nebula_bool window_set_title(nebula_window_t *window, const char *title)
{
    struct nebula_window *entry = find_window(window);
    if (!entry || !title || !title[0] ||
        text_length(title) >= NEBULA_WINDOW_TITLE_MAX)
        return NEBULA_FALSE;
    text_copy(entry->title, sizeof(entry->title), title);
    return NEBULA_TRUE;
}
