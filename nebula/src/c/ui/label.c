#include "../../../include/nebula/ui/label.h"
#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/theme.h"
#include "element_internal.h"

#define UI_LABEL_MAX 64u

struct nebula_label {
    nebula_window_t *window;
    nebula_i32 x, y;
    int active;
    nebula_label_size_t size;
    char text[NEBULA_LABEL_TEXT_MAX];
    nebula_color_t color;
    int custom_color;
};

static struct nebula_label g_labels[UI_LABEL_MAX];

static nebula_bool valid_label(const nebula_label_t *label)
{
    nebula_u32 i;
    if (!label) return NEBULA_FALSE;
    for (i = 0u; i < UI_LABEL_MAX; ++i)
        if (&g_labels[i] == label && g_labels[i].active)
            return NEBULA_TRUE;
    return NEBULA_FALSE;
}

static void copy_text(char *out, const char *text)
{
    nebula_u32 i = 0u;
    if (!text) text = "";
    while (i + 1u < NEBULA_LABEL_TEXT_MAX && text[i]) {
        out[i] = text[i];
        ++i;
    }
    out[i] = '\0';
}

nebula_label_t *ui_label_create(nebula_window_t *window, const char *text,
                                nebula_i32 x, nebula_i32 y)
{
    window_info_t info;
    nebula_u32 i;
    if (!window || !text || !window_get_info(window, &info)) return 0;
    for (i = 0u; i < UI_LABEL_MAX; ++i)
        if (!g_labels[i].active) break;
    if (i == UI_LABEL_MAX) return 0;
    g_labels[i].window = window;
    g_labels[i].x = x;
    g_labels[i].y = y;
    g_labels[i].active = 1;
    g_labels[i].size = LABEL_NORMAL;
    g_labels[i].custom_color = 0;
    copy_text(g_labels[i].text, text);
    return &g_labels[i];
}

void ui_label_destroy(nebula_label_t *label)
{
    if (!valid_label(label)) return;
    label->active = 0;
    label->window = 0;
    label->text[0] = '\0';
}

nebula_bool ui_label_set_text(nebula_label_t *label, const char *text)
{
    if (!valid_label(label) || !text) return NEBULA_FALSE;
    copy_text(label->text, text);
    return NEBULA_TRUE;
}

nebula_bool ui_label_set_color(nebula_label_t *label, nebula_color_t color)
{
    if (!valid_label(label)) return NEBULA_FALSE;
    label->color = color;
    label->custom_color = 1;
    return NEBULA_TRUE;
}

nebula_bool ui_label_set_size(nebula_label_t *label, nebula_label_size_t size)
{
    if (!valid_label(label) || (unsigned)size > (unsigned)LABEL_SMALL)
        return NEBULA_FALSE;
    label->size = size;
    return NEBULA_TRUE;
}

void ui_label_release_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_LABEL_MAX; ++i)
        if (g_labels[i].active && g_labels[i].window == window)
            ui_label_destroy(&g_labels[i]);
}

void ui_label_draw(nebula_label_t *label)
{
    window_info_t info;
    if (!valid_label(label) || !window_get_info(label->window, &info)) return;
    screen_draw_text((nebula_i32)info.x + label->x,
                     (nebula_i32)info.y + label->y,
                     label->text, label->size == LABEL_TITLE ? 2u : 1u,
                     label->custom_color ? label->color :
                     label->size == LABEL_SMALL ? theme_get()->text_muted
                                                : theme_get()->text);
}

int ui_label_internal_info(void *element, nebula_window_t **window,
                           nebula_i32 *x, nebula_i32 *y)
{
    struct nebula_label *label = (struct nebula_label *)element;
    if (!valid_label(label)) return 0;
    if (window) *window = label->window;
    if (x) *x = label->x;
    if (y) *y = label->y;
    return 1;
}

void ui_label_internal_move(void *element, nebula_i32 x, nebula_i32 y)
{
    struct nebula_label *label = (struct nebula_label *)element;
    if (valid_label(label)) { label->x = x; label->y = y; }
}

void ui_label_draw_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_LABEL_MAX; ++i)
        if (g_labels[i].active && g_labels[i].window == window)
            ui_label_draw(&g_labels[i]);
}
