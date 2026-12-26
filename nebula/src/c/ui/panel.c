#include "../../../include/nebula/ui/panel.h"
#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/theme.h"
#include "element_internal.h"

#define UI_PANEL_MAX 16u
#define UI_PANEL_CHILDREN_MAX 32u

typedef struct {
    void *element;
    int kind;
} panel_child_t;

struct nebula_panel {
    nebula_window_t *window;
    nebula_i32 x, y;
    nebula_u32 width, height, child_count;
    int active, border;
    char title[32];
    nebula_color_t background;
    int custom_color;
    panel_child_t children[UI_PANEL_CHILDREN_MAX];
};

static struct nebula_panel g_panels[UI_PANEL_MAX];

static nebula_bool valid_panel(const nebula_panel_t *panel)
{
    nebula_u32 i;
    if (!panel) return NEBULA_FALSE;
    for (i = 0u; i < UI_PANEL_MAX; ++i)
        if (&g_panels[i] == panel && g_panels[i].active)
            return NEBULA_TRUE;
    return NEBULA_FALSE;
}

static int element_info(int kind, void *element, nebula_window_t **window,
                        nebula_i32 *x, nebula_i32 *y)
{
    if (kind == 1) return ui_button_internal_info(element, window, x, y);
    if (kind == 2) return ui_label_internal_info(element, window, x, y);
    if (kind == 3) return ui_input_internal_info(element, window, x, y);
    if (kind == 4) return ui_checkbox_internal_info(element, window, x, y);
    if (kind == 5) return ui_switch_internal_info(element, window, x, y);
    if (kind == 6) return ui_slider_internal_info(element, window, x, y);
    if (kind == 7) return ui_progress_internal_info(element, window, x, y);
    if (kind == 8) return ui_image_internal_info(element, window, x, y);
    return 0;
}

static void element_move(int kind, void *element, nebula_i32 x, nebula_i32 y)
{
    if (kind == 1) ui_button_internal_move(element, x, y);
    else if (kind == 2) ui_label_internal_move(element, x, y);
    else if (kind == 3) ui_input_internal_move(element, x, y);
    else if (kind == 4) ui_checkbox_internal_move(element, x, y);
    else if (kind == 5) ui_switch_internal_move(element, x, y);
    else if (kind == 6) ui_slider_internal_move(element, x, y);
    else if (kind == 7) ui_progress_internal_move(element, x, y);
    else if (kind == 8) ui_image_internal_move(element, x, y);
}

nebula_panel_t *ui_panel_create(nebula_window_t *window,
                                nebula_i32 x, nebula_i32 y,
                                nebula_u32 width, nebula_u32 height)
{
    nebula_u32 i;
    window_info_t info;
    if (!window || !width || !height || !window_get_info(window, &info)) return 0;
    for (i = 0u; i < UI_PANEL_MAX; ++i)
        if (!g_panels[i].active) break;
    if (i == UI_PANEL_MAX) return 0;
    g_panels[i].window = window;
    g_panels[i].x = x; g_panels[i].y = y;
    g_panels[i].width = width; g_panels[i].height = height;
    g_panels[i].child_count = 0u;
    g_panels[i].active = 1;
    g_panels[i].border = 0;
    g_panels[i].title[0] = '\0';
    g_panels[i].custom_color = 0;
    return &g_panels[i];
}

void ui_panel_destroy(nebula_panel_t *panel)
{
    if (!valid_panel(panel)) return;
    panel->active = 0;
    panel->window = 0;
    panel->child_count = 0u;
}

nebula_bool ui_panel_add(nebula_panel_t *panel, void *element)
{
    nebula_window_t *window = 0;
    nebula_i32 x, y;
    nebula_u32 i;
    int kind;
    if (!valid_panel(panel) || !element || panel->child_count >= UI_PANEL_CHILDREN_MAX)
        return NEBULA_FALSE;
    for (kind = 1; kind <= 8 && !element_info(kind, element, &window, &x, &y); ++kind) { }
    if (kind > 8 || window != panel->window) return NEBULA_FALSE;
    for (i = 0u; i < panel->child_count; ++i)
        if (panel->children[i].element == element) return NEBULA_FALSE;
    panel->children[panel->child_count].element = element;
    panel->children[panel->child_count].kind = kind;
    ++panel->child_count;
    return NEBULA_TRUE;
}

nebula_bool ui_panel_remove(nebula_panel_t *panel, void *element)
{
    nebula_u32 i;
    if (!valid_panel(panel) || !element) return NEBULA_FALSE;
    for (i = 0u; i < panel->child_count; ++i) {
        if (panel->children[i].element == element) {
            nebula_u32 j;
            for (j = i; j + 1u < panel->child_count; ++j)
                panel->children[j] = panel->children[j + 1u];
            --panel->child_count;
            return NEBULA_TRUE;
        }
    }
    return NEBULA_FALSE;
}

nebula_bool ui_panel_set_background(nebula_panel_t *panel, nebula_color_t color)
{
    if (!valid_panel(panel)) return NEBULA_FALSE;
    panel->background = color;
    panel->custom_color = 1;
    return NEBULA_TRUE;
}

nebula_bool ui_panel_set_position(nebula_panel_t *panel,
                                  nebula_i32 x, nebula_i32 y)
{
    nebula_i32 dx, dy;
    nebula_u32 i;
    if (!valid_panel(panel)) return NEBULA_FALSE;
    dx = x - panel->x; dy = y - panel->y;
    panel->x = x; panel->y = y;
    for (i = 0u; i < panel->child_count; ++i) {
        nebula_window_t *window;
        nebula_i32 child_x, child_y;
        panel_child_t *child = &panel->children[i];
        if (element_info(child->kind, child->element, &window, &child_x, &child_y))
            element_move(child->kind, child->element, child_x + dx, child_y + dy);
    }
    return NEBULA_TRUE;
}

nebula_bool ui_panel_set_size(nebula_panel_t *panel,
                              nebula_u32 width, nebula_u32 height)
{
    if (!valid_panel(panel) || !width || !height) return NEBULA_FALSE;
    panel->width = width; panel->height = height;
    return NEBULA_TRUE;
}

nebula_bool ui_panel_set_border(nebula_panel_t *panel, nebula_bool show)
{
    if (!valid_panel(panel)) return NEBULA_FALSE;
    panel->border = show != 0;
    return NEBULA_TRUE;
}

nebula_bool ui_panel_set_title(nebula_panel_t *panel, const char *title)
{
    nebula_u32 i = 0u;
    if (!valid_panel(panel)) return NEBULA_FALSE;
    while (title && title[i] && i + 1u < sizeof(panel->title)) {
        panel->title[i] = title[i];
        ++i;
    }
    panel->title[i] = '\0';
    return NEBULA_TRUE;
}

void ui_panel_release_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_PANEL_MAX; ++i)
        if (g_panels[i].active && g_panels[i].window == window)
            ui_panel_destroy(&g_panels[i]);
}

void ui_panel_draw(nebula_panel_t *panel)
{
    window_info_t info;
    if (!valid_panel(panel) || !window_get_info(panel->window, &info)) return;
    const nebula_theme_t *t = theme_get();
    nebula_i32 x = (nebula_i32)info.x + panel->x;
    nebula_i32 y = (nebula_i32)info.y + panel->y;
    nebula_color_t fill = panel->custom_color ? panel->background : t->surface;
    theme_draw_box(x, y, panel->width, panel->height, t->radius, fill,
                   panel->border ? t->border : fill);
    if (panel->title[0] && panel->height >= 24u && panel->width > 16u) {
        char visible[32];
        nebula_u32 fit = (panel->width - 16u) / 6u, i;
        for (i = 0u; i < fit && i < 31u && panel->title[i]; ++i)
            visible[i] = panel->title[i];
        visible[i] = '\0';
        screen_draw_text(x + 8, y + 8, visible, 1u, t->text);
        screen_draw_rect(x + 1, y + 22, panel->width - 2u, 1u, t->border);
    }
}

void ui_panel_draw_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_PANEL_MAX; ++i)
        if (g_panels[i].active && g_panels[i].window == window)
            ui_panel_draw(&g_panels[i]);
}
