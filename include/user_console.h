/*
 *  NebulaOS console for user programs started from the GUI terminal
 *
 *  A process marked "console" sends what it writes to fd 1 and 2 into a small
 *  ring buffer instead of the VGA text screen. The terminal drains the ring
 *  every frame, so output appears while the program runs and the desktop never
 *  has to wait for it. If the ring is full the oldest bytes are dropped.
 *  The flag is inherited by fork and kept by execve.
 */
#ifndef NEBULA_USER_CONSOLE_H
#define NEBULA_USER_CONSOLE_H

#include "types.h"

#define UCONSOLE_RING 4096u

int      uconsole_is(int slot);
void     uconsole_set(int slot, int on);
void     uconsole_clear(int slot);                  /* process slot reused / freed */
void     uconsole_clone(int from_slot, int to_slot);

/* Appends to the ring (any context: interrupts are blocked inside). */
uint32_t uconsole_write(const char *buf, uint32_t count);
/* Moves up to max bytes out of the ring. Returns how many. */
uint32_t uconsole_read(char *dst, uint32_t max);
void     uconsole_flush(void);                      /* forget pending output */

#endif
