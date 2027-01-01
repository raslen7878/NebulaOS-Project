/* guidemo: a window with one button. */
#include <stdio.h>
#include <gui.h>

int main(void)
{
    int clicks = 0;
    int win = gui_open("My First App", "Click me");

    if (win < 0) {
        printf("guidemo: cannot open a window\n");
        return 1;
    }
    while (gui_wait(win) == 1)
        printf("guidemo: clicked %d\n", ++clicks);
    printf("guidemo: window closed after %d clicks\n", clicks);
    gui_close(win);
    return 0;
}
