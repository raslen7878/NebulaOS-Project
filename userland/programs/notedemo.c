/* notedemo: menu, textarea, slider and progress bar. */
#include <stdio.h>
#include <gui.h>

int main(void)
{
    static char text[GUI_AREA_MAX];
    int win = gui_window("Notes", 420, 300);
    int file, area, slider, bar, event;

    if (win < 0)
        return 1;
    file = gui_menu(win, "File|New|Count|-|Quit");
    area = gui_textarea(win, 20, 80, 380, 120);
    slider = gui_slider(win, 20, 220, 300, 24);
    bar = gui_progress(win, 20, 260, 300, 14);

    while ((event = gui_wait(win)) > 0) {
        if (event == slider) {
            gui_set_value(win, bar, gui_value(win, slider));
            printf("notedemo: slider %d\n", gui_value(win, slider));
        } else if (event == GUI_ITEM(file, 0)) {
            gui_set_text(win, area, "");
            printf("notedemo: new\n");
        } else if (event == GUI_ITEM(file, 1)) {
            printf("notedemo: %d characters\n",
                   gui_get_text(win, area, text, sizeof(text)));
        } else if (event == GUI_ITEM(file, 3)) {
            break;
        }
    }
    gui_close(win);
    printf("notedemo: closed\n");
    return 0;
}
