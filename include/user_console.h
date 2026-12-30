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

/* ---- keyboard input (fd 0) of console programs ---- */
#define UCONSOLE_INPUT 512u

/* Terminal side. push returns how many bytes fit. */
uint32_t uconsole_input_push(const char *buf, uint32_t count);
void     uconsole_input_eof(void);                  /* Ctrl+D */
/* Syscall side, called with interrupts off: sleeps until there is input.
 * Returns up to max bytes (never past a newline), or 0 on end of input. */
uint32_t uconsole_input_read(int slot, char *dst, uint32_t max);

#endif
