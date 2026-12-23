/*
 *  NebulaOS wallpaper: decode a BMP or PNG once, keep a screen-sized copy
 *  in memory, paint it whenever the desktop is redrawn.
 */
#ifndef NEBULA_WALLPAPER_H
#define NEBULA_WALLPAPER_H

#include "types.h"

#define WALLPAPER_OK           0
#define WALLPAPER_ERR_OPEN    -1   /* cannot read the file */
#define WALLPAPER_ERR_FORMAT  -2   /* not a BMP/PNG we understand */
#define WALLPAPER_ERR_UNSUPP  -3   /* valid, but interlaced / exotic */
#define WALLPAPER_ERR_SIZE    -4   /* too big */
#define WALLPAPER_ERR_SCREEN  -5   /* no framebuffer */

/* Decode `path` and make it the wallpaper. On failure there is no wallpaper
 * (the default background comes back). */
int  wallpaper_set(const char *path);
void wallpaper_clear(void);
int  wallpaper_active(void);
const char *wallpaper_path(void);

/* Paint it over the whole screen. Returns 1 if something was drawn. */
int  wallpaper_draw(void);

/* The file is a .bmp or .png (by name) */
int  wallpaper_is_image_name(const char *name);
/* Size of an image file without decoding it. 0 = ok */
int  wallpaper_image_info(const char *path, uint32_t *width, uint32_t *height);

/* Remember the choice in /etc/nebula/wallpaper.cfg */
int  wallpaper_save_config(void);
int  wallpaper_load_config(void);

/* For tests: the packed pixels, the scale factor to the screen */
const uint32_t *wallpaper_buffer(uint32_t *w, uint32_t *h, uint32_t *factor);

#endif
