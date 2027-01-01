/*
 *  Windows and widgets for user programs.
 *
 *  A syscall only records what the program wants. Windows and widgets are
 *  created and changed by the desktop loop (ugui_poll), so a program never
 *  runs inside the window manager.
 */
#ifndef NEBULA_USER_GUI_H
#define NEBULA_USER_GUI_H

#include "types.h"

#define UGUI_TEXT_MAX 128
#define UGUI_AREA_MAX 32768    /* textarea text, with the final NUL */

enum { UGUI_LABEL = 1, UGUI_BUTTON, UGUI_INPUT, UGUI_CHECKBOX,
       UGUI_SLIDER, UGUI_PROGRESS, UGUI_TEXTAREA, UGUI_MENU };

/* same layout as struct gui_spec in userland/libc/syscall.c */
typedef struct {
    int type, x, y, w, h;
    char text[UGUI_TEXT_MAX];
} ugui_spec_t;

/* syscall side, interrupts off. Strings are kernel copies. */
int ugui_open(int slot, const char *title, int w, int h);   /* handle or -1 */
int ugui_add(int slot, int handle, const ugui_spec_t *spec); /* sleeps until made: widget id or -1 */
int ugui_set(int slot, int handle, int id, const char *text);
/* *out points at the text; returns the value (checkbox 0/1, slider and
 * progress 0..100, else 0) or -1 */
int ugui_get(int slot, int handle, int id, const char **out);
int ugui_set_value(int slot, int handle, int id, int value);
/* sleeps: id of a clicked or changed widget, id * 100 + item for a menu,
 * 0 window closed, -1 */
int ugui_wait(int slot, int handle);
int ugui_close(int slot, int handle);

/* desktop loop, once per frame: returns 1 if a redraw is needed */
int ugui_poll(void);

#endif
