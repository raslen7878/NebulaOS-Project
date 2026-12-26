#include "app_registry.h"
#include "../../../include/nebula/window.h"
#include "../../../include/nebula/keyboard.h"
#include "../../../include/nebula/ui/button.h"
#include "../../../include/nebula/ui/input.h"
#include "../../../include/nebula/ui/checkbox.h"
#include "../../../include/nebula/ui/switch.h"
#include "../../../include/nebula/ui/slider.h"

static unsigned g_clicks;
static char g_typed[24];
static unsigned g_len;

static unsigned g_presses;
static nebula_slider_t *g_slider;

static void on_press(void *userdata)
{
    (void)userdata;
    ++g_presses;
}

static void api_draw(int x, int y, unsigned w, unsigned h)
{
    (void)w; (void)h;
    screen_draw_text(x + 20, y + 20, "Made with window_create()", 1u, COLOR_CYAN);
    screen_draw_text(x + 20, y + 45,
                     keyboard_is_pressed(NEBULA_KEY_TAB) ? "Tab: held" : "Tab: up",
                     2u, COLOR_GRAY);
    {
        char text[] = "Presses: 0";
        text[9] = (char)('0' + g_presses % 10u);
        screen_draw_text(x + 160, y + 80, text, 1u, COLOR_CYAN);
    }
    {
        char text[] = "000";
        int v = ui_slider_get_value(g_slider);
        text[0] = (char)('0' + v / 100);
        text[1] = (char)('0' + v / 10 % 10);
        text[2] = (char)('0' + v % 10);
        screen_draw_text(x + 235, y + 235, text, 1u, COLOR_CYAN);
    }
}

/* Tab in the Hello window opens a second window through the API */
static void open_api_window(void)
{
    nebula_window_t *win = window_create("API window", 300u, 320u);
    if (win) {
        window_move(win, 480u, 250u);
        window_set_handlers(win, api_draw, 0, 0);
        /* button position is from the window's top-left; title bar is 40 px */
        nebula_button_t *button = ui_button_create(win, "Press me", 20, 115, 120u, 30u);
        ui_button_set_callback(button, on_press, 0);
        nebula_input_t *input = ui_input_create(win, 20, 165, 200u, 28u);
        ui_input_set_placeholder(input, "Click and type...");
        ui_checkbox_create(win, "Checkbox", 20, 205);
        ui_switch_create(win, "Switch", 20, 235);
        g_slider = ui_slider_create(win, 20, 270, 200u, 20u);
    }
}

static void hello_draw(int x, int y, unsigned w, unsigned h)
{
    char count[] = "Clicks: 000";
    unsigned n = g_clicks % 1000u;
    (void)w; (void)h;
    count[8] = (char)('0' + n / 100u);
    count[9] = (char)('0' + n / 10u % 10u);
    count[10] = (char)('0' + n % 10u);
    screen_draw_text(x + 20, y + 20, "Hello from my own window!", 2u, COLOR_CYAN);
    screen_draw_text(x + 20, y + 60, count, 2u, COLOR_GRAY);
    screen_draw_text(x + 20, y + 100, "Type something (Tab: API window):", 1u, COLOR_GRAY);
    screen_draw_text(x + 20, y + 120, g_typed, 2u, COLOR_CYAN);
}

static void hello_click(int x, int y)
{
    (void)x; (void)y;
    ++g_clicks;
}

static void hello_key(char key)
{
    if (key == '\t') {
        open_api_window();
    } else if (key == '\b' || key == 0x7F) {
        if (g_len) g_typed[--g_len] = '\0';
    } else if (key >= 0x20 && key <= 0x7E && g_len + 1u < sizeof(g_typed)) {
        g_typed[g_len++] = key;
        g_typed[g_len] = '\0';
    }
}

const desktop_app_t hello_app = {
    "Hello", "hello", 420u, 240u, hello_draw, hello_click, hello_key
};
