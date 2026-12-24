#ifndef NEBULA_IMAGE_VIEWER_H
#define NEBULA_IMAGE_VIEWER_H

#include "../../include/types.h"

/* Framed viewer; its image canvas stays transparent until a picture is chosen. */
int         image_viewer_open(const char *path);    /* 0 = showing it */
int         image_viewer_open_empty(void);          /* open with no image selected */
const char *image_viewer_error(void);               /* why the last open failed */
int         image_viewer_is_open(void);
void        image_viewer_close(void);
void        image_viewer_draw(void);
void        image_viewer_handle_key(char key);
int         image_viewer_handle_click(uint32_t x, uint32_t y);   /* 1 = redraw; 2 = browse */

/* Dragging: call every pass of the desktop loop with the pointer position and
 * the left button state. It returns 1 when image_viewer_redraw() must be called
 * (it repaints only the picture, which is what a drag changes). */
int         image_viewer_pointer(uint32_t x, uint32_t y, int down);
void        image_viewer_redraw(void);

/* Spare time: decode one neighbour's thumbnail. Call image_viewer_idle() from
 * the desktop loop while image_viewer_wants_idle() says yes. */
int         image_viewer_wants_idle(void);
void        image_viewer_idle(void);

#endif
