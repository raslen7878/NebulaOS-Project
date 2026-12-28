/* Widget Gallery: every SDK widget in one window, plus API self tests. */
#include "../include/nebula.h"

#define DIR_  "/sdkgal"
#define FILE_ "/sdkgal/a.txt"
#define BMP_  "/sdkgal/i.bmp"

static nebula_window_t *win;
static nebula_slider_t *slider;
static nebula_progress_t *bar;
static nebula_label_t *status, *result[4];
static int shown;      /* test image already added */

static void say(const char *s) { ui_label_set_text(status, s); }
static int same(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static int seconds, timer_id;

static void on_tick(void *u)
{
    char text[24] = "Timer: ";
    int n = ++seconds, i = 7;
    (void)u;
    if (n >= 100) text[i++] = (char)('0' + n / 100 % 10);
    if (n >= 10)  text[i++] = (char)('0' + n / 10 % 10);
    text[i++] = (char)('0' + n % 10);
    text[i++] = 's';
    text[i] = '\0';
    say(text);
}
static void on_timer(void *u)
{
    (void)u;
    if (timer_id) {
        ui_timer_stop(timer_id);
        timer_id = 0;
    } else {
        seconds = 0;
        timer_id = ui_timer_start(1000u, on_tick, 0, 1);
    }
}
static void on_close(void *u)
{
    (void)u;
    ui_timer_stop(timer_id);       /* the label it writes to is gone */
    timer_id = 0;
}
static void on_answer(int yes, void *u)
{
    (void)u;
    say(yes ? "You said Yes" : "You said No");
}
static void on_dialog(void *u)
{
    (void)u;
    ui_dialog_confirm("Confirm", "Do you like NebulaOS?", on_answer, 0);
}

static void on_file(const char *path, void *u)
{
    (void)u;
    say(path);
}
static void on_open(void *u)
{
    (void)u;
    ui_dialog_open_file("/", on_file, 0);
}
static void on_save(void *u)
{
    (void)u;
    ui_dialog_save_file("/", "note.txt", on_file, 0);
}

void sdk_paint_open(void);
static void on_paint(void *u) { (void)u; sdk_paint_open(); }

static void on_apply(void *u)
{
    (void)u;
    ui_progress_set_value(bar, ui_slider_get_value(slider));
    say("Progress = slider value");
}
static void on_theme(void *u) { (void)u; theme_next(); say("Theme changed"); }
static void on_choice(int index, void *u)
{
    (void)index;
    say((const char *)u);
}

static void report(int i, const char *name, int ok)
{
    char text[64];
    int n = 0;
    const char *end = ok ? ": OK" : ": FAIL";
    while (*name) text[n++] = *name++;
    while (*end) text[n++] = *end++;
    text[n] = '\0';
    ui_label_set_text(result[i], text);
}

/* a 2x2 24-bit BMP, written to disk so the image widget has a file */
static void make_bmp(void)
{
    static const unsigned char bmp[70] = {
        'B','M',70,0,0,0,0,0,0,0,54,0,0,0, 40,0,0,0, 2,0,0,0, 2,0,0,0,
        1,0,24,0, 0,0,0,0, 16,0,0,0, 19,11,0,0, 19,11,0,0, 0,0,0,0, 0,0,0,0,
        246,92,139, 200,200,40, 0,0,   230,70,200, 90,200,120, 0,0 };
    directory_create(DIR_);
    file_write(BMP_, bmp, sizeof(bmp));
}

static void on_tests(void *u)
{
    char buf[16] = {0}, path[64];
    directory_entry_t entry;
    directory_handle_t d;
    file_handle_t f;
    int ok, found = 0;
    (void)u;

    directory_create(DIR_);
    report(0, "directory_create", directory_exists(DIR_));
    if (!directory_exists(DIR_)) {     /* no working disk: stop here */
        say("Disk not available");
        return;
    }
    if (!shown) {
        make_bmp();
        shown = ui_image_create(win, BMP_, 360, 278, 48u, 48u) != 0;
    }

    ok = file_write(FILE_, "nebula", 6u) >= 0 && (f = file_open(FILE_)) >= 0;
    if (ok) {
        ok = file_read(f, buf, 6u) == 6 && same(buf, "nebula");
        file_close(f);
    }
    report(1, "file write/read", ok);

    d = directory_open(DIR_);
    if (d >= 0) {
        while (directory_next(d, &entry) > 0)
            if (same(entry.name, "a.txt")) found = 1;
        directory_close(d);
    }
    report(2, "directory listing", found);

    ok = path_join(DIR_, "a.txt", path, sizeof(path)) && same(path, FILE_) &&
         same(path_filename(path), "a.txt");
    report(3, "path functions", ok);
    file_remove(FILE_);
    say("Tests finished");
}

void sdk_gallery_open(void)
{
    window_info_t info;
    nebula_button_t *b;
    nebula_choice_t *c;
    nebula_panel_t *panel;
    int i;

    if (win && window_get_info(win, &info) && info.state != WINDOW_STATE_CLOSED) {
        window_show(win);
        return;
    }
    shown = 0;
    win = window_create("Widget Gallery", 620u, 480u);
    if (!win)
        return;
    window_set_close_handler(win, on_close, 0);

    c = ui_tabs_create(win, 20, 52, 280u);
    ui_choice_add(c, "One"); ui_choice_add(c, "Two"); ui_choice_add(c, "Three");
    ui_choice_on_change(c, on_choice, "Tabs changed");

    ui_checkbox_create(win, "Checkbox", 20, 96);
    ui_switch_create(win, "Switch", 160, 96);
    ui_input_create(win, 20, 132, 280u, 30u);

    slider = ui_slider_create(win, 20, 180, 220u, 20u);
    ui_slider_set_range(slider, 0, 100);
    ui_slider_set_value(slider, 40);
    ui_slider_set_show_value(slider, NEBULA_TRUE);
    bar = ui_progress_create(win, 20, 214, 220u, 14u);
    ui_progress_set_value(bar, 40);
    ui_progress_set_show_value(bar, NEBULA_TRUE);

    b = ui_button_create(win, "Apply", 20, 244, 90u, 30u);
    ui_button_set_callback(b, on_apply, 0);
    b = ui_button_create(win, "Theme", 120, 244, 90u, 30u);
    ui_button_set_callback(b, on_theme, 0);
    b = ui_button_create(win, "Run tests", 220, 244, 100u, 30u);
    ui_button_set_callback(b, on_tests, 0);

    c = ui_radio_create(win, 340, 56, 120u);
    ui_choice_add(c, "Radio A"); ui_choice_add(c, "Radio B");
    ui_choice_on_change(c, on_choice, "Radio changed");
    c = ui_list_create(win, 340, 130, 250u, 4u);
    ui_choice_add(c, "Files"); ui_choice_add(c, "Notes");
    ui_choice_add(c, "Clock"); ui_choice_add(c, "Docs");
    ui_choice_on_change(c, on_choice, "List changed");

    panel = ui_panel_create(win, 340, 248, 250u, 90u);
    ui_panel_set_title(panel, "Panel + image");

    b = ui_button_create(win, "Dialog", 20, 398, 90u, 30u);
    ui_button_set_callback(b, on_dialog, 0);
    b = ui_button_create(win, "Timer", 120, 398, 90u, 30u);
    ui_button_set_callback(b, on_timer, 0);

    b = ui_button_create(win, "Open", 220, 398, 80u, 30u);
    ui_button_set_callback(b, on_open, 0);
    b = ui_button_create(win, "Save", 310, 398, 80u, 30u);
    ui_button_set_callback(b, on_save, 0);

    b = ui_button_create(win, "Paint", 400, 398, 80u, 30u);
    ui_button_set_callback(b, on_paint, 0);

    for (i = 0; i < 4; ++i)
        result[i] = ui_label_create(win, "-", 20, 296 + i * 26);
    status = ui_label_create(win, "Ready", 20, 440);

    /* last, so the open list covers the widgets under it */
    c = ui_dropdown_create(win, 340, 360, 180u);
    ui_choice_add(c, "Dropdown 1"); ui_choice_add(c, "Dropdown 2");
    ui_choice_on_change(c, on_choice, "Dropdown changed");
}

static void gallery_register(void)
{
    /* name, open function, in the menu, in search */
    ui_app_register("Widgets", sdk_gallery_open, NEBULA_TRUE, NEBULA_TRUE);
}
NB_APP(gallery_register);
