#include "../../../include/nebula/ui/input.h"
#include "../../../include/nebula/event.h"
#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/color.h"
#include "element_internal.h"

#define UI_INPUT_MAX 16u

struct nebula_input {
    nebula_window_t *window;
    nebula_i32 x, y;
    nebula_u32 width, height, max_length, length;
    int active;
    char text[NEBULA_INPUT_TEXT_MAX + 1u];
    char placeholder[NEBULA_INPUT_PLACEHOLDER_MAX + 1u];
};

static struct nebula_input g_inputs[UI_INPUT_MAX];
static struct nebula_input *g_focused_input;

static nebula_bool valid_input(const nebula_input_t *input)
{
    nebula_u32 i;
    if (!input) return NEBULA_FALSE;
    for (i = 0u; i < UI_INPUT_MAX; ++i)
        if (&g_inputs[i] == input && g_inputs[i].active)
            return NEBULA_TRUE;
    return NEBULA_FALSE;
}

static void copy_bounded(char *out, nebula_u32 capacity, const char *text,
                         nebula_u32 limit, nebula_u32 *out_length)
{
    nebula_u32 i = 0u;
    while (text && text[i] && i < limit && i + 1u < capacity) {
        out[i] = text[i];
        ++i;
    }
    out[i] = '\0';
    if (out_length) *out_length = i;
}

nebula_input_t *ui_input_create(nebula_window_t *window,
                                nebula_i32 x, nebula_i32 y,
                                nebula_u32 width, nebula_u32 height)
{
    window_info_t info;
    nebula_u32 i;
    if (!window || width < 5u || height < 5u ||
        !window_get_info(window, &info))
        return 0;
    for (i = 0u; i < UI_INPUT_MAX; ++i)
        if (!g_inputs[i].active) break;
    if (i == UI_INPUT_MAX) return 0;
    g_inputs[i].window = window;
    g_inputs[i].x = x;
    g_inputs[i].y = y;
    g_inputs[i].width = width;
    g_inputs[i].height = height;
    g_inputs[i].max_length = NEBULA_INPUT_TEXT_MAX;
    g_inputs[i].length = 0u;
    g_inputs[i].active = 1;
    g_inputs[i].text[0] = '\0';
    g_inputs[i].placeholder[0] = '\0';
    return &g_inputs[i];
}

void ui_input_destroy(nebula_input_t *input)
{
    if (!valid_input(input)) return;
    if (g_focused_input == input) g_focused_input = 0;
    input->active = 0;
    input->window = 0;
    input->length = 0u;
    input->text[0] = '\0';
}

nebula_bool ui_input_get_text(const nebula_input_t *input,
                              char *buffer, nebula_size capacity)
{
    nebula_u32 i = 0u;
    if (!valid_input(input) || !buffer || !capacity) return NEBULA_FALSE;
    while (i + 1u < capacity && i < input->length) {
        buffer[i] = input->text[i];
        ++i;
    }
    buffer[i] = '\0';
    return i == input->length ? NEBULA_TRUE : NEBULA_FALSE;
}

nebula_bool ui_input_set_text(nebula_input_t *input, const char *text)
{
    if (!valid_input(input) || !text) return NEBULA_FALSE;
    copy_bounded(input->text, sizeof(input->text), text,
                 input->max_length, &input->length);
    return NEBULA_TRUE;
}

nebula_bool ui_input_set_placeholder(nebula_input_t *input,
                                     const char *placeholder)
{
    if (!valid_input(input) || !placeholder) return NEBULA_FALSE;
    copy_bounded(input->placeholder, sizeof(input->placeholder), placeholder,
                 NEBULA_INPUT_PLACEHOLDER_MAX, 0);
    return NEBULA_TRUE;
}

nebula_bool ui_input_set_max_length(nebula_input_t *input,
                                    nebula_u32 max_length)
{
    if (!valid_input(input) || !max_length || max_length > NEBULA_INPUT_TEXT_MAX)
        return NEBULA_FALSE;
    input->max_length = max_length;
    if (input->length > max_length) {
        input->length = max_length;
        input->text[max_length] = '\0';
    }
    return NEBULA_TRUE;
}

void ui_input_draw(nebula_input_t *input)
{
    window_info_t info;
    nebula_i32 x, y;
    if (!valid_input(input) || !window_get_info(input->window, &info)) return;
    x = (nebula_i32)info.x + input->x;
    y = (nebula_i32)info.y + input->y;
    screen_draw_rect(x, y, input->width, input->height,
                     g_focused_input == input ? COLOR_CYAN : COLOR_DARK_PANEL);
    screen_draw_rect(x + 2, y + 2, input->width - 4u, input->height - 4u,
                     COLOR_DARK_BACKGROUND);
    screen_draw_text(x + 8, y + (nebula_i32)(input->height / 2u) - 4,
                     input->length ? input->text : input->placeholder, 1u,
                     input->length ? COLOR_WHITE : COLOR_GRAY);
}

void ui_input_dispatch_event(const nebula_event_t *event)
{
    nebula_u32 i;
    if (!event) return;
    if (event->type == EVENT_MOUSE_DOWN && event->button == MOUSE_BUTTON_LEFT) {
        g_focused_input = 0;
        for (i = 0u; i < UI_INPUT_MAX; ++i) {
            struct nebula_input *input = &g_inputs[i];
            window_info_t info;
            nebula_i32 left, top;
            if (!input->active || !window_get_info(input->window, &info)) continue;
            left = (nebula_i32)info.x + input->x;
            top = (nebula_i32)info.y + input->y;
            if (event->x >= left && event->y >= top &&
                (nebula_u32)(event->x - left) < input->width &&
                (nebula_u32)(event->y - top) < input->height) {
                g_focused_input = input;
                break;
            }
        }
    } else if (event->type == EVENT_TEXT_INPUT && g_focused_input &&
               valid_input(g_focused_input)) {
        char c = event->character;
        if ((c == '\b' || c == 0x7F) && g_focused_input->length) {
            --g_focused_input->length;
            g_focused_input->text[g_focused_input->length] = '\0';
        } else if (c >= 32 && c != 127 &&
                   g_focused_input->length < g_focused_input->max_length) {
            g_focused_input->text[g_focused_input->length++] = c;
            g_focused_input->text[g_focused_input->length] = '\0';
        }
    }
}

int ui_input_internal_info(void *element, nebula_window_t **window,
                           nebula_i32 *x, nebula_i32 *y)
{
    struct nebula_input *input = (struct nebula_input *)element;
    if (!valid_input(input)) return 0;
    if (window) *window = input->window;
    if (x) *x = input->x;
    if (y) *y = input->y;
    return 1;
}

void ui_input_internal_move(void *element, nebula_i32 x, nebula_i32 y)
{
    struct nebula_input *input = (struct nebula_input *)element;
    if (valid_input(input)) { input->x = x; input->y = y; }
}
