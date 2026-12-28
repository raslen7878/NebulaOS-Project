/* Saves what is on the screen as a 24-bit BMP in /home/Pictures. */
#ifndef NEBULA_SCREENSHOT_H
#define NEBULA_SCREENSHOT_H

#include "types.h"

/* On success the file name (without the folder) is copied into `name`.
 * Returns -1 when it could not be written, for example on a full disk. */
int screenshot_save(char *name, uint32_t size);
/* Same, for one part of the screen. It is clipped to the screen edges. */
int screenshot_save_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                         char *name, uint32_t size);

#endif
