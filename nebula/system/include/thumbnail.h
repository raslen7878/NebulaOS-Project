/*
 *  NebulaOS thumbnails: small previews of image files for the file manager.
 *
 *  The grid asks thumbnail_lookup() for every image it draws. A ready
 *  thumbnail comes back at once; otherwise the request is queued and the
 *  grid shows the normal icon. The desktop calls thumbnail_work() when it
 *  is idle: it decodes one queued image per call and returns 1 when a new
 *  thumbnail is ready (time to redraw).
 */
#ifndef NEBULA_THUMBNAIL_H
#define NEBULA_THUMBNAIL_H

#include "types.h"

#define THUMB_W 56u
#define THUMB_H 44u

/* Pixels (THUMB_W * THUMB_H, native framebuffer format) or NULL if not ready.
 * `size` is the file size: a changed size means a changed file. */
const uint32_t *thumbnail_lookup(const char *path, uint32_t size);

/* A pixel with this bit set is transparent (file-type icons). */
#define THUMB_CLEAR 0x80000000u

/* The same for a file-type icon (a small PNG): fitted, not cropped, with
 * transparent pixels around it. */
const uint32_t *thumbnail_lookup_icon(const char *path);

/* Look again for icons that were missing (call when a folder is opened). */
void thumbnail_retry_icons(void);

/* Call once at the start of every redraw: requests not repeated since then
 * (scrolled out of view, folder left) are dropped. */
void thumbnail_new_frame(void);

/* Decode one queued image. 1 = a thumbnail became ready. */
int thumbnail_work(void);

/* Forget everything */
void thumbnail_clear(void);

#endif
