/*
 *  Windows for user programs: one window with one button.
 *
 *  A syscall only records what the program wants. The window itself is created,
 *  and destroyed, by the desktop loop (ugui_poll), so ring-3 code never runs
 *  inside the window manager.
 */
#ifndef NEBULA_USER_GUI_H
#define NEBULA_USER_GUI_H

#include "types.h"

#define UGUI_TEXT_MAX 48

/* syscall side, interrupts off. Strings are kernel copies. */
int ugui_open(int slot, const char *title, const char *button);  /* handle or -1 */
int ugui_wait(int slot, int handle);   /* sleeps: 1 click, 0 window closed, -1 */
int ugui_close(int slot, int handle);

/* desktop loop, once per frame */
void ugui_poll(void);

#endif
