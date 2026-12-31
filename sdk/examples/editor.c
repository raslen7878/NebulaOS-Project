/* Text Editor: text area, file dialogs, confirm before losing changes. */
#include "../include/nebula.h"

static nebula_window_t *win;
static nebula_textarea_t *area;
static nebula_label_t *status;
static char path[256];
static char buffer[UI_TEXTAREA_CAP + 1];
static int modified;

static void on_change(void *u)
{
    (void)u;
    if (!modified)
        ui_label_set_text(status, "Modified");
    modified = 1;
}

static void on_load(const char *chosen, void *u)
{
    file_handle_t f = file_open(chosen);
    int n = -1, i = 0, k;
    (void)u;
    if (f >= 0) {
        n = file_read(f, buffer, UI_TEXTAREA_CAP);
        file_close(f);
    }
    while (i < n && buffer[i])
        ++i;
    /* refuse rather than cut: saving a cut file would destroy the rest */
    if (n < 0 || n >= UI_TEXTAREA_CAP || i != n) {
        ui_dialog_message("Editor", "Cannot open (too big or not text)");
        return;
    }
    buffer[n] = '\0';
    ui_textarea_set_text(area, buffer);
    for (k = 0; chosen[k] && k < 255; ++k)
        path[k] = chosen[k];
    path[k] = '\0';
    modified = 0;
    ui_label_set_text(status, path);
}

static void write_to(const char *to)
{
    const char *text = ui_textarea_text(area);
    unsigned n = 0;
    int k;
    while (text[n])
        ++n;
    if (file_write(to, text, n) < 0) {
        ui_dialog_message("Editor", "Could not save the file");
        return;
    }
    if (to != path) {
        for (k = 0; to[k] && k < 255; ++k)
            path[k] = to[k];
        path[k] = '\0';
    }
    modified = 0;
    ui_label_set_text(status, path);
    ui_notify("Text Editor", "File saved");
}

static void on_save_as(const char *chosen, void *u) { (void)u; write_to(chosen); }
static void on_save(void *u)
{
    (void)u;
    if (path[0])
        write_to(path);
    else
        ui_dialog_save_file("/home", "note.txt", on_save_as, 0);
}

static void do_new(int yes, void *u)
{
    (void)u;
    if (!yes)
        return;
    ui_textarea_set_text(area, "");
    path[0] = '\0';
    modified = 0;
    ui_label_set_text(status, "New file");
}
static void do_open(int yes, void *u)
{
    (void)u;
    if (yes)
        ui_dialog_open_file("/home", on_load, 0);
}

static void unless_modified(void (*action)(int, void *))
{
    if (modified)
        ui_dialog_confirm("Editor", "Discard your changes?", action, 0);
    else
        action(1, 0);
}
static void on_new(void *u)  { (void)u; unless_modified(do_new); }
static void on_open(void *u) { (void)u; unless_modified(do_open); }

static void do_close(int yes, void *u)
{
    (void)u;
    if (yes)
        window_destroy(win);          /* does not ask again */
}
static nebula_bool on_close_request(void *u)
{
    (void)u;
    if (!modified)
        return NEBULA_TRUE;
    ui_dialog_confirm("Editor", "Close without saving?", do_close, 0);
    return NEBULA_FALSE;
}

static void on_save_new_name(void *u)
{
    (void)u;
    ui_dialog_save_file("/home", "note.txt", on_save_as, 0);
}

static const char *const file_items[] = {
    "New", "Open", "Save", "Save as", "-", "Close" };
static const char *const help_items[] = { "About" };
static const ui_menu_t menus[] = {
    { "File", file_items, 6 },
    { "Help", help_items, 1 },
};

static void on_menubar(int menu, int item, void *u)
{
    (void)u;
    if (menu == 1) {
        ui_dialog_message("About", "NebulaOS Text Editor");
        return;
    }
    switch (item) {
    case 0: on_new(0); break;
    case 1: on_open(0); break;
    case 2: on_save(0); break;
    case 3: on_save_new_name(0); break;
    case 5:
        if (on_close_request(0))
            window_destroy(win);
        break;
    }
}

/* right click: the same File commands in a popup */
static void on_popup(int item, void *u) { on_menubar(0, item, u); }
static void on_mouse(int event, int x, int y, void *u)
{
    (void)u;
    if (event == NB_MOUSE_RIGHT)
        ui_menu_popup(win, x, y, file_items, 6, on_popup, 0);
}

void sdk_editor_open(void)
{
    window_info_t info;

    if (win && window_get_info(win, &info) && info.state != WINDOW_STATE_CLOSED) {
        window_show(win);
        return;
    }
    win = window_create("Text Editor", 560u, 440u);
    if (!win)
        return;
    window_move(win, 120, 80);
    window_set_close_request_handler(win, on_close_request, 0);
    window_set_mouse_handler(win, on_mouse, 0);      /* right click: menu */
    ui_menubar_create(win, menus, 2, on_menubar, 0);
    status = ui_label_create(win, "New file", 16, 76);
    area = ui_textarea_create(win, 16, 100, 528u, 324u);
    ui_textarea_on_change(area, on_change, 0);
    path[0] = '\0';
    modified = 0;
}

static void editor_register(void)
{
    ui_app_register("Text Editor", sdk_editor_open, NEBULA_TRUE, NEBULA_TRUE);
}
NB_APP(editor_register);
