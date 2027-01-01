/* guitest: checks the limits of the window calls. */
#include <stdio.h>
#include <gui.h>

static int bad;
static void check(const char *what, int ok)
{
    printf("guitest: %s %s\n", ok ? "ok  " : "FAIL", what);
    bad += !ok;
}

int main(void)
{
    static char big[GUI_AREA_MAX], back[GUI_AREA_MAX];
    int win = gui_window("Limits", 420, 300);
    int area, i, n = 20000;

    check("window", win >= 0);
    check("too small widget reports -1", gui_textarea(win, 20, 80, 10, 10) < 0);
    area = gui_textarea(win, 20, 80, 380, 180);
    check("textarea", area > 0);
    check("second textarea refused", gui_textarea(win, 20, 80, 380, 180) < 0);
    check("long menu", gui_menu(win, "File|New document|Open a file|Save the file|"
                                "Save under another name|-|Close this window") > 0);
    for (i = 0; i < n; i++)
        big[i] = i % 50 == 49 ? '\n' : (char)('a' + i % 26);
    check("set 20000 characters", gui_set_text(win, area, big) == 0);
    check("read them back", gui_get_text(win, area, back, sizeof(back)) == n &&
                            back[n - 2] == big[n - 2]);
    printf("guitest: done, %d failed, type one letter then close\n", bad);
    while (gui_wait(win) > 0)
        printf("guitest: length %d\n", gui_get_text(win, area, back, sizeof(back)));
    gui_close(win);
    return bad != 0;
}
