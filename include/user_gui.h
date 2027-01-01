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

#define UGUI_TEXT_MAX 64

enum { UGUI_LABEL = 1, UGUI_BUTTON, UGUI_INPUT, UGUI_CHECKBOX };

/* same layout as struct gui_spec in userland/libc/syscall.c */
typedef struct {
    int type, x, y, w, h;
    char text[UGUI_TEXT_MAX];
} ugui_spec_t;

/* syscall side, interrupts off. Strings are kernel copies. */
int ugui_open(int slot, const char *title, int w, int h);   /* handle or -1 */
int ugui_add(int slot, int handle, const ugui_spec_t *spec); /* widget id or -1 */
int ugui_set(int slot, int handle, int id, const char *text);
/* copies the text; returns 1 for a checked checkbox, else 0, or -1 */
int ugui_get(int slot, int handle, int id, char *out);
/* sleeps: id of a clicked button or changed checkbox, 0 window closed, -1 */
int ugui_wait(int slot, int handle);
int ugui_close(int slot, int handle);

/* desktop loop, once per frame: returns 1 if a redraw is needed */
int ugui_poll(void);

#endif
