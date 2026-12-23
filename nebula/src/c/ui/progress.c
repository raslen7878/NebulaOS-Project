#include "../../../include/nebula/ui/progress.h"
#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/color.h"
#include "element_internal.h"

#define UI_PROGRESS_MAX 32u

struct nebula_progress {
    nebula_window_t *window;
    nebula_i32 x, y, value;
    nebula_u32 width, height, phase;
    int active;
    nebula_bool indeterminate;
    nebula_color_t color;
};

static struct nebula_progress g_progress[UI_PROGRESS_MAX];

static nebula_bool valid_progress(const nebula_progress_t *progress)
{
    nebula_u32 i;
    if (!progress) return NEBULA_FALSE;
    for (i = 0u; i < UI_PROGRESS_MAX; ++i)
        if (&g_progress[i] == progress && g_progress[i].active)
            return NEBULA_TRUE;
    return NEBULA_FALSE;
}

nebula_progress_t *ui_progress_create(nebula_window_t *window,
                                      nebula_i32 x, nebula_i32 y,
                                      nebula_u32 width, nebula_u32 height)
{
    window_info_t info;
    nebula_u32 i;
    if (!window || !width || !height || !window_get_info(window, &info) ||
        width > info.width || height > info.height) return 0;
    for (i = 0u; i < UI_PROGRESS_MAX; ++i)
        if (!g_progress[i].active) break;
    if (i == UI_PROGRESS_MAX) return 0;
    g_progress[i].window = window;
    g_progress[i].x = x; g_progress[i].y = y;
    g_progress[i].width = width; g_progress[i].height = height;
    g_progress[i].value = 0;
    g_progress[i].phase = 0u;
    g_progress[i].active = 1;
    g_progress[i].indeterminate = NEBULA_FALSE;
    g_progress[i].color = COLOR_CYAN;
    return &g_progress[i];
}

void ui_progress_destroy(nebula_progress_t *progress)
{
    if (!valid_progress(progress)) return;
    progress->active = 0;
    progress->window = 0;
}

nebula_bool ui_progress_set_value(nebula_progress_t *progress,
                                  nebula_i32 percentage)
{
    if (!valid_progress(progress)) return NEBULA_FALSE;
    if (percentage < 0) percentage = 0;
    if (percentage > 100) percentage = 100;
    progress->value = percentage;
    return NEBULA_TRUE;
}

nebula_i32 ui_progress_get_value(const nebula_progress_t *progress)
{
    return valid_progress(progress) ? progress->value : -1;
}

nebula_bool ui_progress_set_color(nebula_progress_t *progress,
                                  nebula_color_t color)
{
    if (!valid_progress(progress)) return NEBULA_FALSE;
    progress->color = color;
    return NEBULA_TRUE;
}

nebula_bool ui_progress_set_indeterminate(nebula_progress_t *progress,
                                          nebula_bool enabled)
{
    if (!valid_progress(progress)) return NEBULA_FALSE;
    progress->indeterminate = enabled ? NEBULA_TRUE : NEBULA_FALSE;
    progress->phase = 0u;
    return NEBULA_TRUE;
}

void ui_progress_draw(nebula_progress_t *progress)
{
    window_info_t info;
    nebula_i32 x, y;
    nebula_u32 fill, inner_width, inner_height;
    if (!valid_progress(progress) || !window_get_info(progress->window, &info))
        return;
    x = (nebula_i32)info.x + progress->x;
    y = (nebula_i32)info.y + progress->y;
    screen_draw_rect(x, y, progress->width, progress->height, COLOR_DARK_PANEL);
    if (progress->width <= 2u || progress->height <= 2u) return;
    inner_width = progress->width - 2u;
    inner_height = progress->height - 2u;
    if (progress->indeterminate) {
        nebula_u32 segment = inner_width / 3u;
        nebula_u32 travel = inner_width > segment ? inner_width - segment : 0u;
        if (!segment) segment = 1u;
        fill = travel ? (progress->phase++ % (travel + 1u)) : 0u;
        if (fill + segment > inner_width) segment = inner_width - fill;
        screen_draw_rect(x + 1 + (nebula_i32)fill, y + 1, segment,
                         inner_height, progress->color);
    } else {
        fill = (inner_width / 100u) * (nebula_u32)progress->value +
               ((inner_width % 100u) * (nebula_u32)progress->value) / 100u;
        if (fill) screen_draw_rect(x + 1, y + 1, fill, inner_height, progress->color);
    }
}

int ui_progress_internal_info(void *element, nebula_window_t **window,
                              nebula_i32 *x, nebula_i32 *y)
{
    struct nebula_progress *progress = (struct nebula_progress *)element;
    if (!valid_progress(progress)) return 0;
    if (window) *window = progress->window;
    if (x) *x = progress->x;
    if (y) *y = progress->y;
    return 1;
}

void ui_progress_internal_move(void *element, nebula_i32 x, nebula_i32 y)
{
    struct nebula_progress *progress = (struct nebula_progress *)element;
    if (valid_progress(progress)) { progress->x = x; progress->y = y; }
}
