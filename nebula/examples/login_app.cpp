#include <nebula.h>

struct LoginData {
    nebula_input_t *username;
    nebula_label_t *status;
};

static void on_login(void *userdata)
{
    LoginData *data = (LoginData *)userdata;
    char username[128];
    if (!ui_input_get_text(data->username, username, sizeof(username)) ||
        username[0] == '\0') {
        ui_label_set_text(data->status, "Please enter username!");
        return;
    }
    ui_label_set_text(data->status, "Welcome to NebulaOS!");
}

int main()
{
    nebula_window_t *window = window_create("NebulaOS Login", 500, 350);
    if (!window) return -1;
    nebula_label_t *title = ui_label_create(window, "Welcome Back", 40, 30);
    nebula_label_t *username_label = ui_label_create(window, "Username", 40, 90);
    nebula_input_t *username = ui_input_create(window, 40, 120, 300, 40);
    nebula_label_t *status = ui_label_create(window, "Please login", 40, 230);
    nebula_button_t *login = ui_button_create(window, "Login", 40, 180, 120, 40);
    if (!title || !username_label || !username || !status || !login) {
        if (login) ui_button_destroy(login);
        if (username) ui_input_destroy(username);
        if (title) ui_label_destroy(title);
        if (username_label) ui_label_destroy(username_label);
        if (status) ui_label_destroy(status);
        window_destroy(window);
        return -1;
    }
    ui_label_set_color(title, color_rgb(0, 220, 255));
    ui_input_set_placeholder(username, "Enter username...");
    ui_input_set_max_length(username, 64u);
    LoginData data = {username, status};
    ui_button_set_callback(login, on_login, &data);
    window_show(window);

    nebula_event_t event;
    for (;;) {
        while (event_poll(&event))
            if (event.type == EVENT_KEY_DOWN && event.key == NEBULA_KEY_ESCAPE)
                goto done;
        ui_label_draw(title);
        ui_label_draw(username_label);
        ui_input_draw(username);
        ui_button_draw(login);
        ui_label_draw(status);
    }

done:
    ui_button_destroy(login);
    ui_input_destroy(username);
    ui_label_destroy(title);
    ui_label_destroy(username_label);
    ui_label_destroy(status);
    window_destroy(window);
    return 0;
}
