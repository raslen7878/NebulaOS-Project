#include "../../../include/nebula/window.h"
#include "../../../include/nebula/directory.h"
#include "../../../include/nebula/path.h"
#include "../../../include/nebula/ui/button.h"
#include "../../../include/nebula/ui/input.h"
#include "../../../include/nebula/ui/label.h"
#include "../../../include/nebula/ui/dialog.h"
#include "../../../include/nebula/ui/filedialog.h"

#define ROWS 7
#define PATH_CAP 256

static struct {
    nebula_window_t *window;
    nebula_label_t *where;
    nebula_input_t *name;                 /* save dialog only */
    nebula_button_t *row[ROWS];
    char names[ROWS][NEBULA_NAME_MAX];
    int is_dir[ROWS];
    char folder[PATH_CAP];
    int first;                            /* entries skipped (paging) */
    int more;                             /* entries exist after this page */
    ui_file_callback_t done;
    void *userdata;
} g;

static void copy(char *to, const char *from, int cap)
{
    int i = 0;
    while (from[i] && i < cap - 1) { to[i] = from[i]; ++i; }
    to[i] = '\0';
}

static void show(void)
{
    directory_entry_t e;
    directory_handle_t d = directory_open(g.folder);
    int seen = 0, used = 0, i;

    g.more = 0;
    ui_label_set_text(g.where, g.folder);
    if (d >= 0) {
        while (directory_next(d, &e) > 0) {
            char text[NEBULA_NAME_MAX + 2];
            int n = 0;
            if (e.name[0] == '.')
                continue;
            if (seen++ < g.first)
                continue;
            if (used == ROWS) { g.more = 1; break; }
            copy(g.names[used], e.name, NEBULA_NAME_MAX);
            g.is_dir[used] = e.type == FILE_TYPE_DIRECTORY;
            copy(text, e.name, NEBULA_NAME_MAX);
            while (text[n]) ++n;
            if (g.is_dir[used]) { text[n++] = '/'; text[n] = '\0'; }
            ui_button_set_text(g.row[used], text);
            ui_button_set_enabled(g.row[used], NEBULA_TRUE);
            ++used;
        }
        directory_close(d);
    }
    for (i = used; i < ROWS; ++i) {
        g.names[i][0] = '\0';
        ui_button_set_text(g.row[i], i == 0 && d < 0 ? "Cannot read folder" : "");
        ui_button_set_enabled(g.row[i], NEBULA_FALSE);
    }
}

static void finish(const char *name)
{
    char path[PATH_CAP];
    ui_file_callback_t done = g.done;
    void *userdata = g.userdata;

    if (!name[0] || !path_join(g.folder, name, path, sizeof(path))) {
        ui_dialog_message("File", "Invalid name");
        return;
    }
    window_destroy(g.window);
    if (done)
        done(path, userdata);
}

static void on_pick(void *userdata)
{
    int i = (int)((int *)userdata - g.is_dir);
    char next[PATH_CAP];

    if (g.is_dir[i]) {
        if (path_join(g.folder, g.names[i], next, sizeof(next))) {
            copy(g.folder, next, PATH_CAP);
            g.first = 0;
            show();
        }
    } else if (g.name) {
        ui_input_set_text(g.name, g.names[i]);
    } else {
        finish(g.names[i]);
    }
}

static void on_up(void *u)
{
    int i, slash = 0;
    (void)u;
    for (i = 0; g.folder[i]; ++i)
        if (g.folder[i] == '/' && g.folder[i + 1])
            slash = i;
    g.folder[slash ? slash : 1] = '\0';
    g.first = 0;
    show();
}

static void on_prev(void *u)
{
    (void)u;
    if (g.first) { g.first -= ROWS; show(); }
}

static void on_next(void *u)
{
    (void)u;
    if (g.more) { g.first += ROWS; show(); }
}

static void on_save(void *u)
{
    char name[NEBULA_NAME_MAX];
    int i;
    (void)u;
    if (!ui_input_get_text(g.name, name, sizeof(name)))
        return;
    for (i = 0; name[i]; ++i)
        if (name[i] == '/') { name[0] = '\0'; break; }
    finish(name);
}

static void button(const char *text, int x, int y, unsigned w,
                   void (*callback)(void *))
{
    nebula_button_t *b = ui_button_create(g.window, text, x, y, w, 30u);
    ui_button_set_callback(b, callback, 0);
}

static int open_dialog(const char *folder, const char *name, int save,
                       ui_file_callback_t done, void *userdata)
{
    window_info_t info;
    int i;

    if (g.window && window_get_info(g.window, &info) &&
        info.state != WINDOW_STATE_CLOSED) {
        g.done = 0;
        window_destroy(g.window);
    }
    g.window = window_create(save ? "Save file" : "Open file", 420u, 420u);
    if (!g.window)
        return 0;
    window_move(g.window, 260, 110);
    copy(g.folder, folder && folder[0] == '/' ? folder : "/", PATH_CAP);
    g.first = 0;
    g.done = done;
    g.userdata = userdata;
    g.name = 0;

    button("Up", 16, 48, 60u, on_up);
    g.where = ui_label_create(g.window, "", 88, 56);
    for (i = 0; i < ROWS; ++i) {
        g.row[i] = ui_button_create(g.window, "", 16, 86 + i * 36, 388u, 30u);
        ui_button_set_callback(g.row[i], on_pick, &g.is_dir[i]);
    }
    button("Prev", 16, 340, 80u, on_prev);
    button("Next", 104, 340, 80u, on_next);
    if (save) {
        g.name = ui_input_create(g.window, 16, 378, 290u, 30u);
        ui_input_set_text(g.name, name ? name : "");
        button("Save", 316, 378, 88u, on_save);
    }
    show();
    return 1;
}

int ui_dialog_open_file(const char *folder, ui_file_callback_t done,
                        void *userdata)
{
    return open_dialog(folder, 0, 0, done, userdata);
}

int ui_dialog_save_file(const char *folder, const char *name,
                        ui_file_callback_t done, void *userdata)
{
    return open_dialog(folder, name, 1, done, userdata);
}
