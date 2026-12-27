#include "../../../include/nebula/window.h"
#include "../../../include/nebula/ui/button.h"
#include "../../../include/nebula/ui/label.h"
#include "../../../include/nebula/ui/dialog.h"

/* at most 8 windows exist, so a slot is free again long before it is reused */
static struct dialog {
    nebula_window_t *window;
    void (*answer)(int, void *);
    void *userdata;
} g_dialogs[8];
static unsigned g_next;

static void close_with(struct dialog *d, int yes)
{
    void (*answer)(int, void *) = d->answer;
    void *userdata = d->userdata;
    window_destroy(d->window);
    if (answer)
        answer(yes, userdata);
}

static void on_yes(void *d) { close_with(d, 1); }
static void on_no(void *d)  { close_with(d, 0); }

static int open_dialog(const char *title, const char *text, int confirm,
                       void (*answer)(int, void *), void *userdata)
{
    struct dialog *d = &g_dialogs[g_next % 8u];
    nebula_button_t *b;

    d->window = window_create(title, 360u, 170u);
    if (!d->window)
        return 0;
    ++g_next;
    d->answer = answer;
    d->userdata = userdata;
    window_move(d->window, 300, 220);
    ui_label_create(d->window, text, 24, 66);
    b = ui_button_create(d->window, confirm ? "Yes" : "OK", 248, 118, 90u, 32u);
    ui_button_set_callback(b, on_yes, d);
    if (confirm) {
        b = ui_button_create(d->window, "No", 148, 118, 90u, 32u);
        ui_button_set_callback(b, on_no, d);
    }
    return 1;
}

int ui_dialog_message(const char *title, const char *text)
{
    return open_dialog(title, text, 0, 0, 0);
}

int ui_dialog_confirm(const char *title, const char *text,
                      void (*answer)(int yes, void *userdata), void *userdata)
{
    return open_dialog(title, text, 1, answer, userdata);
}
