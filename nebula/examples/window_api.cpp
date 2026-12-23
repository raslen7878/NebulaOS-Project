#include <nebula.h>

int main()
{
    window_t *win = window_create("Nebula Explorer", 800, 500);
    if (!win) return -1;

    window_move(win, 100, 100);
    window_show(win);
    window_info_t info;
    if (window_get_info(win, &info)) {
        /* info contains geometry, state, and the API title. */
    }
    window_set_title(win, "My Explorer");
    window_resize(win, 700, 450);
    window_minimize(win);
    window_show(win);
    window_maximize(win);
    window_destroy(win);
    return 0;
}
