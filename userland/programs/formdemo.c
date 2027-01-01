/* formdemo: a name field, a checkbox and an OK button. */
#include <stdio.h>
#include <gui.h>

int main(void)
{
    int win = gui_window("Form", 320, 240);
    int name, shout, ok, result, event;

    if (win < 0)
        return 1;
    gui_label(win, "Your name:", 24, 50);
    name = gui_input(win, 24, 72, 220, 32);
    shout = gui_checkbox(win, "Capital letters", 24, 118);
    ok = gui_button(win, "OK", 24, 150, 100, 34);
    result = gui_label(win, "", 24, 200);

    while ((event = gui_wait(win)) > 0) {
        if (event == shout)
            printf("formdemo: checkbox %d\n", gui_checked(win, shout));
        if (event == ok) {
            char who[32], text[GUI_TEXT_MAX] = "Hello ";
            int i, n = gui_get_text(win, name, who, sizeof(who));
            for (i = 0; i < n; i++) {
                char c = who[i];
                if (gui_checked(win, shout) == 1 && c >= 'a' && c <= 'z')
                    c = (char)(c - 'a' + 'A');
                text[6 + i] = c;
            }
            text[6 + (n > 0 ? n : 0)] = 0;
            gui_set_text(win, result, text);
            printf("formdemo: %s\n", text);
        }
    }
    gui_close(win);
    printf("formdemo: closed\n");
    return 0;
}
