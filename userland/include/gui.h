#ifndef NEBULA_GUI_H
#define NEBULA_GUI_H

/* Up to 4 windows, 12 widgets each, texts up to 63 characters. x and y are
 * measured from the top left of the window (the title bar is about 40 high).
 * A window closes by itself when the program exits. */
#define GUI_TEXT_MAX 64

int gui_window(const char *title, int width, int height);   /* handle or -1 */

/* each returns the widget's id (1, 2, ...) or -1 */
int gui_label(int win, const char *text, int x, int y);
int gui_button(int win, const char *text, int x, int y, int w, int h);
int gui_input(int win, int x, int y, int w, int h);
int gui_checkbox(int win, const char *text, int x, int y);

int gui_set_text(int win, int id, const char *text);
int gui_get_text(int win, int id, char *out, int size);   /* length or -1 */
int gui_checked(int win, int id);                          /* 1, 0 or -1 */

/* sleeps: id of the clicked button or changed checkbox, 0 = closed, -1 */
int gui_wait(int win);
int gui_close(int win);

/* shortcut: a window with one button (its id is 1) */
int gui_open(const char *title, const char *button);

#endif
