/*
 *  NebulaOS image loader: PNG, JPEG, GIF (first frame), BMP, TGA, PGM/PPM, PSD (flattened),
 *  HDR (tone-mapped), QOI.
 *  Decoding is done by stb_image (public domain, include/third_party).
 *  Pixels come back as 8-bit RGBA, 4 bytes per pixel, row after row.
 *  Memory comes from a private 48 MB pool, so big images never touch the
 *  kernel heap and free() really gives the space back.
 */
#ifndef NEBULA_IMAGE_H
#define NEBULA_IMAGE_H

#include "types.h"

#define IMAGE_OK           0
#define IMAGE_ERR_OPEN    -1   /* cannot read the file */
#define IMAGE_ERR_FORMAT  -2   /* not an image we can decode (or corrupt) */
#define IMAGE_ERR_SIZE    -4   /* too many pixels / out of memory */

#define IMAGE_MAX_PIXELS  (6u * 1000u * 1000u)

typedef struct {
    uint32_t w, h;
    uint8_t *rgba;              /* w * h * 4 bytes, R G B A */
} image_t;

/* Size without decoding. 0 = ok */
int  image_info(const char *path, uint32_t *w, uint32_t *h);
/* Decode a whole file. 0 = ok, then call image_free() when done. */
int  image_load(const char *path, image_t *img);
void image_free(image_t *img);
/* Decode an image that is already in memory. Same result as image_load(). */
int  image_load_memory(const uint8_t *data, uint32_t len, image_t *img);

/* By file name: .png .jpg .jpeg .gif .bmp .tga .ppm .pgm .pnm .psd .hdr .qoi */
int  image_is_name(const char *name);

/* Bytes of the pool in use (for tests) */
uint32_t image_pool_used(void);

#endif
