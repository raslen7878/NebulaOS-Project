#include "../../../include/nebula/ui/input.h"
#include "../../../include/nebula/event.h"
#include "../../../include/nebula/screen.h"
#include "../../../include/nebula/theme.h"
#include "../../../include/nebula/color.h"
#include "element_internal.h"

#define UI_INPUT_MAX 16u

struct nebula_input {
    nebula_window_t *window;
    nebula_i32 x, y;
    nebula_u32 width, height, max_length, length, cursor;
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
    g_inputs[i].cursor = 0u;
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
    input->cursor = input->length;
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
        if (input->cursor > max_length) input->cursor = max_length;
    }
    return NEBULA_TRUE;
}

/* characters that fit in the box, allowing 8 px each */
static nebula_u32 input_fit(const struct nebula_input *input)
{
    return input->width > 16u ? (input->width - 16u) / 8u : 0u;
}

/* first visible character: scrolls so that the cursor stays in the box */
static nebula_u32 input_start(const struct nebula_input *input)
{
    nebula_u32 fit = input_fit(input);
    return input->cursor > fit ? input->cursor - fit : 0u;
}

/* px is measured from the left edge of the box */
static void input_place_cursor(struct nebula_input *input, nebula_i32 px)
{
    nebula_u32 at = input_start(input);
    char one[2] = {0, 0};
    nebula_i32 edge = 8;
    while (at < input->length) {
        one[0] = input->text[at];
        nebula_i32 w = (nebula_i32)screen_text_width(one);
        if (px < edge + w / 2) break;
        edge += w;
        ++at;
    }
    input->cursor = at > input->length ? input->length : at;
}

/* removes the character at `at` */
static void input_remove(struct nebula_input *input, nebula_u32 at)
{
    nebula_u32 i;
    if (at >= input->length) return;
    for (i = at; i < input->length; ++i)
        input->text[i] = input->text[i + 1u];
    --input->length;
}

void ui_input_draw(nebula_input_t *input)
{
    window_info_t info;
    nebula_i32 x, y;
    if (!valid_input(input) || !window_get_info(input->window, &info)) return;
    x = (nebula_i32)info.x + input->x;
    y = (nebula_i32)info.y + input->y;
    const nebula_theme_t *t = theme_get();
    theme_draw_box(x, y, input->width, input->height, t->radius, t->background,
                   g_focused_input == input ? t->accent : t->border);
    char visible[NEBULA_INPUT_TEXT_MAX + 1u];
    nebula_u32 fit = input_fit(input), start = input_start(input), n;
    const char *source = input->length ? input->text + start
                                       : input->placeholder;
    nebula_i32 text_y = y + (nebula_i32)(input->height / 2u) - 4;
    for (n = 0u; n < fit && n < NEBULA_INPUT_TEXT_MAX && source[n]; ++n)
        visible[n] = source[n];
    visible[n] = '\0';
    screen_draw_text(x + 8, text_y, visible, 1u,
                     input->length ? t->text : t->text_muted);
    if (g_focused_input == input) {
        nebula_u32 before = input->length ? input->cursor - start : 0u;
        visible[before < n ? before : n] = '\0';
        screen_draw_rect(x + 8 + (nebula_i32)screen_text_width(visible),
                         text_y - 3, 1u, 14u, t->accent);
    }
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
                input_place_cursor(input, event->x - left);
                break;
            }
        }
    } else if (event->type == EVENT_TEXT_INPUT && g_focused_input &&
               valid_input(g_focused_input)) {
        char c = event->character;
        struct nebula_input *in = g_focused_input;
        if (c == '\b' && in->cursor) {
            input_remove(in, --in->cursor);
        } else if (c >= 32 && c != 127 && in->length < in->max_length) {
            nebula_u32 j;
            for (j = in->length + 1u; j > in->cursor; --j)
                in->text[j] = in->text[j - 1u];
            in->text[in->cursor++] = c;
            ++in->length;
        }
    } else if (event->type == EVENT_KEY_DOWN && valid_input(g_focused_input)) {
        struct nebula_input *in = g_focused_input;
        if (event->key == NEBULA_KEY_LEFT && in->cursor) --in->cursor;
        else if (event->key == NEBULA_KEY_RIGHT && in->cursor < in->length)
            ++in->cursor;
        else if (event->key == NEBULA_KEY_HOME) in->cursor = 0u;
        else if (event->key == NEBULA_KEY_END) in->cursor = in->length;
        else if (event->key == NEBULA_KEY_DELETE) input_remove(in, in->cursor);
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

/* ---- per-window helpers used by the desktop ------------------------------ */
void ui_input_draw_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_INPUT_MAX; ++i)
        if (g_inputs[i].active && g_inputs[i].window == window)
            ui_input_draw(&g_inputs[i]);
}

/* A click focuses the input under it, or takes the focus away. */
void ui_input_click_window(nebula_window_t *window, nebula_i32 x, nebula_i32 y)
{
    nebula_u32 i;
    window_info_t info;
    if (!window_get_info(window, &info)) return;
    x -= (nebula_i32)info.x;
    y -= (nebula_i32)info.y;
    g_focused_input = 0;
    for (i = 0u; i < UI_INPUT_MAX; ++i) {
        struct nebula_input *in = &g_inputs[i];
        if (in->active && in->window == window && x >= in->x && y >= in->y &&
            (nebula_u32)(x - in->x) < in->width &&
            (nebula_u32)(y - in->y) < in->height) {
            g_focused_input = in;
            input_place_cursor(in, x - in->x);
        }
    }
}

/* 1 if the focused input of this window took the key */
int ui_input_key_window(nebula_window_t *window, char key)
{
    nebula_event_t event = {0};
    if (!valid_input(g_focused_input) || g_focused_input->window != window)
        return 0;
    event.type = EVENT_KEY_DOWN;
    /* the codes the kernel keyboard driver sends for the editing keys */
    switch (key) {
    case 0x01: event.key = NEBULA_KEY_HOME; break;
    case 0x02: event.key = NEBULA_KEY_LEFT; break;
    case 0x05: event.key = NEBULA_KEY_END; break;
    case 0x06: event.key = NEBULA_KEY_RIGHT; break;
    case 0x7F: event.key = NEBULA_KEY_DELETE; break;
    default:
        if (key != '\b' && (key < 32 || key > 126)) return 0;
        event.type = EVENT_TEXT_INPUT;
        event.character = key;
    }
    ui_input_dispatch_event(&event);
    return 1;
}

void ui_input_release_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_INPUT_MAX; ++i)
        if (g_inputs[i].active && g_inputs[i].window == window)
            ui_input_destroy(&g_inputs[i]);
}
