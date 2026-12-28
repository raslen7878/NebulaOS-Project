/* Paint: draw with the mouse. Shows window mouse events and custom drawing. */
#include "../include/nebula.h"

#define MAX_DOTS 3000

static nebula_window_t *win;
static struct { short x, y; } dots[MAX_DOTS];
static int count, last_x, last_y;

/* positions are kept relative to the window, so dragging it keeps the picture */
static void dot(int x, int y)
{
    if (x < 8 || y < 90 || x > 470 || y > 350 || count >= MAX_DOTS)
        return;
    dots[count].x = (short)x;
    dots[count].y = (short)y;
    ++count;
}

static void on_mouse(int event, int x, int y, void *u)
{
    int i, dx, dy, steps;
    (void)u;
    if (event == NB_MOUSE_DOWN) {
        dot(x, y);
    } else if (event == NB_MOUSE_DRAG) {       /* fill the gap with a line */
        dx = x - last_x;
        dy = y - last_y;
        steps = dx < 0 ? -dx : dx;
        if ((dy < 0 ? -dy : dy) > steps)
            steps = dy < 0 ? -dy : dy;
        steps = steps / 3 + 1;
        for (i = 1; i <= steps; ++i)
            dot(last_x + dx * i / steps, last_y + dy * i / steps);
    }
    last_x = x;
    last_y = y;
}

static void on_draw(int x, int y, unsigned w, unsigned h)
{
    window_info_t info;
    int i;
    (void)x; (void)y; (void)w; (void)h;
    if (!window_get_info(win, &info))
        return;
    for (i = 0; i < count; ++i)
        screen_draw_rect((int)info.x + dots[i].x - 2, (int)info.y + dots[i].y - 2,
                         4u, 4u, theme_get()->accent);
}

static void on_clear(void *u) { (void)u; count = 0; }

void sdk_paint_open(void)
{
    window_info_t info;
    nebula_button_t *b;

    if (win && window_get_info(win, &info) && info.state != WINDOW_STATE_CLOSED) {
        window_show(win);
        return;
    }
    count = 0;
    win = window_create("Paint", 480u, 360u);
    if (!win)
        return;
    window_move(win, 200, 120);
    window_set_handlers(win, on_draw, 0, 0);
    window_set_mouse_handler(win, on_mouse, 0);
    b = ui_button_create(win, "Clear", 16, 48, 90u, 30u);
    ui_button_set_callback(b, on_clear, 0);
    ui_label_create(win, "Hold the left button and draw", 120, 56);
}

static void paint_register(void)
{
    /* name, open function, in the menu, in search */
    ui_app_register("Paint", sdk_paint_open, NEBULA_TRUE, NEBULA_TRUE);
}
NB_APP(paint_register);
