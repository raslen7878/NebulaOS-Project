#include "../../include/nebula/ui/textarea.h"
#include "../../include/nebula/ui/menu.h"

/* a click the popup menu used must not reach the mouse handler too */
static int g_menu_took_click;
#include "../../include/nebula/window.h"
#include "ui/button_internal.h"
#include "ui/input_internal.h"
#include "ui/checkbox_internal.h"
#include "ui/switch_internal.h"
#include "ui/slider_internal.h"
#include "ui/element_internal.h"
#include "ui/choice_internal.h"
#include "../../../include/window_manager.h"

struct nebula_window {
    nebula_u32 id;
    int active;
    char title[NEBULA_WINDOW_TITLE_MAX];
    nebula_u32 type;
    nebula_window_draw_t draw;
    nebula_window_click_t click;
    nebula_window_key_t key;
    nebula_window_mouse_t mouse;
    void *mouse_userdata;
    nebula_window_close_t close;
    void *close_userdata;
    nebula_window_request_t request;
    void *request_userdata;
};

static struct nebula_window g_windows[WINDOW_MANAGER_MAX_WINDOWS];
static nebula_u32 g_next_app_type = 64u;   /* built-in window types stay below */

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

/* Takes the handler out first, so it runs once even if it opens a window. */
static void notify_closed(struct nebula_window *entry)
{
    nebula_window_close_t close = entry->close;
    void *userdata = entry->close_userdata;
    entry->close = 0;
    if (close) close(userdata);
}

/* The user can close a window from its title bar: free those slots. */
static void release_closed(void)
{
    nebula_u32 i;
    wm_rect_t rect;
    for (i = 0u; i < WINDOW_MANAGER_MAX_WINDOWS; ++i)
        if (g_windows[i].active &&
            window_manager_get_rect(g_windows[i].id, &rect) < 0) {
            ui_button_release_window(&g_windows[i]);
            ui_input_release_window(&g_windows[i]);
            ui_checkbox_release_window(&g_windows[i]);
            ui_switch_release_window(&g_windows[i]);
            ui_slider_release_window(&g_windows[i]);
            ui_progress_release_window(&g_windows[i]);
            ui_label_release_window(&g_windows[i]);
            ui_panel_release_window(&g_windows[i]);
            ui_image_release_window(&g_windows[i]);
            ui_choice_release_window(&g_windows[i]);
            ui_textarea_release_window(&g_windows[i]);
            ui_menu_release_window(&g_windows[i]);
            g_windows[i].active = 0;
            notify_closed(&g_windows[i]);
        }
}

void window_poll_closed(void)
{
    release_closed();
}

nebula_bool window_set_close_handler(nebula_window_t *window,
                                     nebula_window_close_t close, void *userdata)
{
    struct nebula_window *entry = find_window(window);
    if (!entry) return NEBULA_FALSE;
    entry->close = close;
    entry->close_userdata = userdata;
    return NEBULA_TRUE;
}

nebula_bool window_set_handlers(nebula_window_t *window,
                                nebula_window_draw_t draw,
                                nebula_window_click_t click,
                                nebula_window_key_t key)
{
    struct nebula_window *entry = find_window(window);
    if (!entry) return NEBULA_FALSE;
    entry->draw = draw;
    entry->click = click;
    entry->key = key;
    return NEBULA_TRUE;
}

nebula_bool window_set_mouse_handler(nebula_window_t *window,
                                     nebula_window_mouse_t mouse, void *userdata)
{
    struct nebula_window *entry = find_window(window);
    if (!entry) return NEBULA_FALSE;
    entry->mouse = mouse;
    entry->mouse_userdata = userdata;
    return NEBULA_TRUE;
}

int window_mouse_event(nebula_u32 type, int event, int screen_x, int screen_y)
{
    nebula_u32 i;
    wm_rect_t rect;
    if (event == NB_MOUSE_DOWN && g_menu_took_click) {
        g_menu_took_click = 0;
        return 0;
    }
    for (i = 0u; i < WINDOW_MANAGER_MAX_WINDOWS; ++i)
        if (g_windows[i].active && g_windows[i].type == type &&
            g_windows[i].mouse &&
            window_manager_get_rect(g_windows[i].id, &rect) == 0) {
            g_windows[i].mouse(event, screen_x - (int)rect.x,
                               screen_y - (int)rect.y, g_windows[i].mouse_userdata);
            return 1;
        }
    return 0;
}

nebula_bool window_lookup_type(nebula_u32 type, const char **title,
                               nebula_window_draw_t *draw,
                               nebula_window_click_t *click,
                               nebula_window_key_t *key)
{
    nebula_u32 i;
    for (i = 0u; i < WINDOW_MANAGER_MAX_WINDOWS; ++i)
        if (g_windows[i].active && g_windows[i].type == type) {
            *title = g_windows[i].title;
            *draw = g_windows[i].draw;
            *click = g_windows[i].click;
            *key = g_windows[i].key;
            return NEBULA_TRUE;
        }
    return NEBULA_FALSE;
}

void window_draw_widgets(nebula_u32 type)
{
    nebula_u32 i;
    for (i = 0u; i < WINDOW_MANAGER_MAX_WINDOWS; ++i)
        if (g_windows[i].active && g_windows[i].type == type)
        {
            /* panels are backgrounds, so they go first; then the
             * display widgets, then the clickable ones on top */
            ui_panel_draw_window(&g_windows[i]);
            ui_image_draw_window(&g_windows[i]);
            ui_label_draw_window(&g_windows[i]);
            ui_progress_draw_window(&g_windows[i]);
            ui_button_draw_window(&g_windows[i]);
            ui_input_draw_window(&g_windows[i]);
            ui_checkbox_draw_window(&g_windows[i]);
            ui_switch_draw_window(&g_windows[i]);
            ui_slider_draw_window(&g_windows[i]);
            ui_textarea_draw_window(&g_windows[i]);
            ui_choice_draw_window(&g_windows[i]);
            ui_menu_draw_window(&g_windows[i]);      /* on top of everything */
        }
}

void window_click_widgets(nebula_u32 type, int x, int y)
{
    nebula_u32 i;
    for (i = 0u; i < WINDOW_MANAGER_MAX_WINDOWS; ++i)
        if (g_windows[i].active && g_windows[i].type == type) {
            /* first: an open dropdown covers the widgets under it */
            g_menu_took_click = ui_menu_click_window(&g_windows[i], x, y);
            if (g_menu_took_click) return;
            if (ui_choice_click_window(&g_windows[i], x, y)) return;
            ui_textarea_click_window(&g_windows[i], x, y);
            ui_input_click_window(&g_windows[i], x, y);
            ui_checkbox_click_window(&g_windows[i], x, y);
            ui_switch_click_window(&g_windows[i], x, y);
            ui_slider_click_window(&g_windows[i], x, y);
            ui_button_click_window(&g_windows[i], x, y);
            return;
        }
}

int window_key_widgets(nebula_u32 type, char key)
{
    nebula_u32 i;
    for (i = 0u; i < WINDOW_MANAGER_MAX_WINDOWS; ++i)
        if (g_windows[i].active && g_windows[i].type == type) {
            if (ui_menu_key_window(&g_windows[i], key)) return 1;
            return ui_textarea_key_window(&g_windows[i], key) ||
                   ui_input_key_window(&g_windows[i], key);
        }
    return 0;
}

int window_release_widgets(void)
{
    ui_slider_release_drag();
    return ui_button_release_press();
}

int window_animate_widgets(void)
{
    int moved = ui_switch_animate();
    moved |= ui_progress_animate();
    return moved;
}

int window_drag_widgets(int x, int y)
{
    (void)y;                    /* sliders are horizontal */
    return ui_slider_drag(x);
}

nebula_bool window_set_close_request_handler(nebula_window_t *window,
                                             nebula_window_request_t request,
                                             void *userdata)
{
    struct nebula_window *entry = find_window(window);
    if (!entry) return NEBULA_FALSE;
    entry->request = request;
    entry->request_userdata = userdata;
    return NEBULA_TRUE;
}

int window_may_close(nebula_u32 window_id)
{
    nebula_u32 i;
    for (i = 0u; i < WINDOW_MANAGER_MAX_WINDOWS; ++i)
        if (g_windows[i].active && g_windows[i].id == window_id &&
            g_windows[i].request)
            return g_windows[i].request(g_windows[i].request_userdata) != 0;
    return 1;
}

nebula_window_t *window_create(const char *title,
                               nebula_u32 width, nebula_u32 height)
{
    nebula_u32 i, id;
    if (!title || !title[0] || !width || !height)
        return 0;
    release_closed();
    for (i = 0u; i < WINDOW_MANAGER_MAX_WINDOWS; ++i)
        if (!g_windows[i].active) break;
    if (i == WINDOW_MANAGER_MAX_WINDOWS) return 0;

    /* The current manager identifies built-in windows by type. Give each
       SDK window a distinct type value so multiple app windows can coexist. */
    if (g_next_app_type == 0xFFFFFFFFu) return 0;
    g_windows[i].type = g_next_app_type++;
    g_windows[i].draw = 0;
    g_windows[i].click = 0;
    g_windows[i].key = 0;
    g_windows[i].mouse = 0;
    g_windows[i].mouse_userdata = 0;
    g_windows[i].close = 0;
    g_windows[i].close_userdata = 0;
    g_windows[i].request = 0;
    g_windows[i].request_userdata = 0;
    id = window_manager_open((wm_window_type_t)g_windows[i].type, title);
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
    ui_button_release_window(entry);
    ui_input_release_window(entry);
    ui_checkbox_release_window(entry);
    ui_switch_release_window(entry);
    ui_slider_release_window(entry);
    ui_progress_release_window(entry);
    ui_label_release_window(entry);
    ui_panel_release_window(entry);
    ui_image_release_window(entry);
    ui_choice_release_window(entry);
    ui_textarea_release_window(entry);
    ui_menu_release_window(entry);
    window_manager_close(entry->id);
    entry->active = 0;
    entry->id = 0u;
    entry->title[0] = '\0';
    notify_closed(entry);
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
