#include <nebula.h>

extern "C" int snprintf(char *buffer, unsigned int size,
                         const char *format, ...);

using namespace Nebula;

struct DemoState {
    nebula_window_t *window;
    nebula_panel_t *panel;
    nebula_label_t *title;
    nebula_label_t *path_label;
    nebula_label_t *status;
    nebula_label_t *input_value;
    nebula_input_t *input;
    nebula_checkbox_t *check;
    nebula_switch_t *toggle;
    nebula_slider_t *slider;
    nebula_progress_t *progress;
    nebula_image_t *image;
    nebula_button_t *apply;
    nebula_button_t *save;
};

static Color g_bg;
static Color g_panel;
static Color g_accent;
static Color g_text;

static void apply_settings(void *userdata)
{
    DemoState *demo = (DemoState *)userdata;
    char text[80];
    snprintf(text, sizeof(text), "Volume %d%% | Wi-Fi %s | Animations %s",
             (int)ui_slider_get_value(demo->slider),
             ui_switch_get_state(demo->toggle) ? "ON" : "OFF",
             ui_checkbox_is_checked(demo->check) ? "ON" : "OFF");
    ui_label_set_text(demo->status, text);
    ui_progress_set_value(demo->progress, ui_slider_get_value(demo->slider));
}

static void save_report(void *userdata)
{
    DemoState *demo = (DemoState *)userdata;
    const char *folder = "/home/user/NebulaDemo";
    const char *file_path = path_join(folder, "report.txt");
    if (!Directory::exists(folder) && !Directory::create_all(folder)) {
        ui_label_set_text(demo->status, "Cannot create report directory");
        return;
    }
    auto file = File::create(file_path);
    if (!file) {
        ui_label_set_text(demo->status, "Cannot create report file");
        return;
    }
    char value[64];
    snprintf(value, sizeof(value), "slider=%d\n", (int)ui_slider_get_value(demo->slider));
    file.write("NebulaOS API showcase\n");
    file.write(value);
    file.write(ui_switch_get_state(demo->toggle) ? "wifi=on\n" : "wifi=off\n");
    file.write(ui_checkbox_is_checked(demo->check) ? "animations=on\n" : "animations=off\n");
    file.close();
    ui_label_set_text(demo->status, "Report saved in /home/user/NebulaDemo");
}

static bool create_controls(DemoState *demo)
{
    const char *folder = "/home/user/NebulaDemo";
    demo->window = window_create("NebulaOS API Showcase", 850, 620);
    if (!demo->window) return false;
    window_move(demo->window, 70, 55);

    demo->panel = ui_panel_create(demo->window, 20, 55, 800, 535);
    demo->title = ui_label_create(demo->window, "NebulaOS API Showcase", 40, 25);
    demo->path_label = ui_label_create(demo->window, "Path: preparing...", 45, 95);
    demo->status = ui_label_create(demo->window, "Ready", 45, 500);
    demo->input_value = ui_label_create(demo->window, "Input: ", 45, 165);
    demo->input = ui_input_create(demo->window, 45, 125, 260, 34);
    demo->check = ui_checkbox_create(demo->window, "Enable animations", 45, 220);
    demo->toggle = ui_switch_create(demo->window, "Wi-Fi", 45, 260);
    demo->slider = ui_slider_create(demo->window, 45, 305, 280, 26);
    demo->progress = ui_progress_create(demo->window, 45, 355, 280, 20);
    demo->apply = ui_button_create(demo->window, "Apply", 45, 405, 110, 38);
    demo->save = ui_button_create(demo->window, "Save report", 175, 405, 140, 38);
    demo->image = ui_image_create(demo->window, "/system/wallpapers/nebula.png",
                                  370, 125, 390, 300);

    if (!demo->panel || !demo->title || !demo->path_label || !demo->status ||
        !demo->input_value || !demo->input || !demo->check || !demo->toggle ||
        !demo->slider || !demo->progress || !demo->apply || !demo->save) {
        if (demo->window) window_destroy(demo->window);
        return false;
    }
    ui_label_set_color(demo->title, g_accent);
    ui_panel_set_background(demo->panel, g_panel);
    ui_panel_add(demo->panel, demo->title);
    ui_panel_add(demo->panel, demo->path_label);
    ui_panel_add(demo->panel, demo->status);
    ui_panel_add(demo->panel, demo->input_value);
    ui_panel_add(demo->panel, demo->input);
    ui_panel_add(demo->panel, demo->check);
    ui_panel_add(demo->panel, demo->toggle);
    ui_panel_add(demo->panel, demo->slider);
    ui_panel_add(demo->panel, demo->progress);
    ui_panel_add(demo->panel, demo->apply);
    ui_panel_add(demo->panel, demo->save);

    ui_input_set_placeholder(demo->input, "Type a note...");
    ui_checkbox_set_checked(demo->check, NEBULA_TRUE);
    ui_switch_set_state(demo->toggle, NEBULA_TRUE);
    ui_slider_set_range(demo->slider, 0, 100);
    ui_slider_set_value(demo->slider, 62);
    ui_progress_set_value(demo->progress, 62);
    ui_progress_set_color(demo->progress, g_accent);
    ui_button_set_callback(demo->apply, apply_settings, demo);
    ui_button_set_callback(demo->save, save_report, demo);

    const char *joined = path_join("/home/user", "documents/../NebulaDemo");
    const char *normalized = path_normalize(joined);
    char path_info[160];
    snprintf(path_info, sizeof(path_info), "Path: %s | %s | %s",
             path_filename(normalized), path_extension(normalized),
             path_directory(normalized));
    ui_label_set_text(demo->path_label, path_info);

    if (Directory::exists(folder)) {
        auto dir = Directory::open(folder);
        int entries = 0;
        if (dir) {
            while (dir.has_next()) { (void)dir.next(); ++entries; }
            dir.close();
        }
        snprintf(path_info, sizeof(path_info), "Files in demo folder: %d", entries);
        ui_label_set_text(demo->status, path_info);
    }

    if (demo->image)
        ui_image_set_scale_mode(demo->image, NEBULA_IMAGE_FIT);
    return true;
}

static void draw_demo(DemoState *demo)
{
    char text[100];
    char input_text[48];
    nebula_i32 x = 0, y = 0;
    mouse_get_position(&x, &y);
    snprintf(text, sizeof(text), "Input: %s | Pointer: %d,%d",
             ui_input_get_text(demo->input, input_text, sizeof(input_text))
                 ? input_text : "", (int)x, (int)y);
    ui_label_set_text(demo->input_value, text);
    screen_clear(g_bg);
    ui_panel_draw(demo->panel);
    ui_label_draw(demo->title);
    ui_label_draw(demo->path_label);
    ui_label_draw(demo->input_value);
    ui_label_draw(demo->status);
    ui_input_draw(demo->input);
    ui_checkbox_draw(demo->check);
    ui_switch_draw(demo->toggle);
    ui_slider_draw(demo->slider);
    ui_progress_draw(demo->progress);
    if (demo->image) ui_image_draw(demo->image);
    ui_button_draw(demo->apply);
    ui_button_draw(demo->save);
    /* The desktop cursor is erased by screen_clear, so paint one in the app. */
    screen_draw_rect(x, y, 7u, 7u, g_accent);
    screen_draw_text(45, 555, "Keyboard: type in the field | ESC: exit", 1u, g_text);
}

extern "C" void nebula_api_demo_run(void)
{
    /* The freestanding kernel has no C++ global-constructor runtime. */
    g_bg = color_rgb(9, 12, 24);
    g_panel = color_rgb(23, 29, 46);
    g_accent = color_rgb(0, 215, 255);
    g_text = color_rgb(235, 241, 250);

    DemoState demo = {};
    if (!create_controls(&demo)) return;
    window_show(demo.window);

    nebula_event_t event;
    for (;;) {
        while (event_poll(&event)) {
            if (event.type == EVENT_KEY_DOWN && event.key == NEBULA_KEY_ESCAPE)
                goto done;
            if (event.type == EVENT_TEXT_INPUT && demo.input) {
                if ((unsigned char)event.character == 0x1B)
                    goto done;
                char text[128];
                if (ui_input_get_text(demo.input, text, sizeof(text)))
                    ui_label_set_text(demo.input_value, text);
            }
        }
        draw_demo(&demo);
        (void)color_blend(g_panel, color_rgba(0, 180, 255, 90));
        (void)keyboard_get_last_key();
    }

done:
    if (demo.image) ui_image_destroy(demo.image);
    ui_button_destroy(demo.apply);
    ui_button_destroy(demo.save);
    ui_progress_destroy(demo.progress);
    ui_slider_destroy(demo.slider);
    ui_switch_destroy(demo.toggle);
    ui_checkbox_destroy(demo.check);
    ui_input_destroy(demo.input);
    ui_label_destroy(demo.title);
    ui_label_destroy(demo.path_label);
    ui_label_destroy(demo.status);
    ui_label_destroy(demo.input_value);
    ui_panel_destroy(demo.panel);
    window_destroy(demo.window);
    return;
}
