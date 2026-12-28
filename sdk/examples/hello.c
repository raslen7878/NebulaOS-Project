/* SDK demo: a window with a label, a text field and a button.
 * Apps run inside the kernel for now: use callbacks, never a blocking loop. */
#include "../include/nebula.h"

static nebula_window_t *win;
static nebula_input_t *name;
static nebula_label_t *result;

static void on_hello(void *userdata)
{
    char who[64], text[80] = "Hello ";
    int i = 6, j = 0;
    (void)userdata;
    if (!ui_input_get_text(name, who, sizeof(who)))
        return;
    while (who[j] && i < 78)
        text[i++] = who[j++];
    text[i++] = '!';
    text[i] = '\0';
    ui_label_set_text(result, text);
}
void sdk_hello_open(void)
{
    window_info_t info;
    nebula_button_t *ok;

    if (win && window_get_info(win, &info) && info.state != WINDOW_STATE_CLOSED) {
        window_show(win);
        return;
    }
    win = window_create("SDK Demo", 360u, 230u);
    if (!win)
        return;
    ui_label_create(win, "Your name:", 24, 60);
    name = ui_input_create(win, 24, 84, 220u, 32u);
    ok = ui_button_create(win, "OK", 260, 84, 76u, 32u);
    ui_button_set_callback(ok, on_hello, 0);
    result = ui_label_create(win, "", 24, 150);
}

static void hello_register(void)
{
    /* name, open function, in the menu, in search */
    ui_app_register("SDK Demo", sdk_hello_open, NEBULA_TRUE, NEBULA_TRUE);
}
NB_APP(hello_register);
