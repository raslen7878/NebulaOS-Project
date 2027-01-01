#ifndef NEBULA_GUI_H
#define NEBULA_GUI_H

/* Up to 4 windows, 12 widgets each, texts up to 127 characters. x and y are
 * measured from the top left of the window (the title bar is about 40 high).
 * A window closes by itself when the program exits. */
#define GUI_TEXT_MAX 128
#define GUI_AREA_MAX 32768  /* textarea text */

int gui_window(const char *title, int width, int height);   /* handle or -1 */

/* each returns the widget's id (1, 2, ...) or -1 */
int gui_label(int win, const char *text, int x, int y);
int gui_button(int win, const char *text, int x, int y, int w, int h);
int gui_input(int win, int x, int y, int w, int h);
int gui_checkbox(int win, const char *text, int x, int y);

int gui_slider(int win, int x, int y, int w, int h);     /* 0..100 */
int gui_progress(int win, int x, int y, int w, int h);   /* 0..100 */
int gui_textarea(int win, int x, int y, int w, int h);   /* one per window */
/* A menu of the bar under the title: "File|New|-|Quit" (title, then items,
 * 127 characters in all, up to 4 menus). Put widgets at y >= 70 then. A choice
 * arrives from gui_wait() as GUI_ITEM(menu, item); items count from 0. */
int gui_menu(int win, const char *spec);
#define GUI_ITEM(menu, item) ((menu) * 100 + (item))

int gui_value(int win, int id);                 /* slider or progress */
int gui_set_value(int win, int id, int value);
int gui_set_text(int win, int id, const char *text);
int gui_get_text(int win, int id, char *out, int size);   /* length or -1 */
int gui_checked(int win, int id);                          /* 1, 0 or -1 */

/* sleeps: id of a clicked button or changed checkbox, slider or textarea,
 * a GUI_ITEM for a menu choice, 0 = closed, -1 */
int gui_wait(int win);
int gui_close(int win);

/* shortcut: a window with one button (its id is 1) */
int gui_open(const char *title, const char *button);

#endif
