#ifndef NEBULA_GUI_H
#define NEBULA_GUI_H

/* One window with one button (texts up to 47 characters). The window closes
 * by itself when the program exits. */
int gui_open(const char *title, const char *button);  /* handle, or -1 */
int gui_wait(int win);   /* sleeps: 1 = button clicked, 0 = window closed */
int gui_close(int win);

#endif
