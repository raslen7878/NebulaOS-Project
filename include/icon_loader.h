#ifndef NEBULA_ICON_LOADER_H
#define NEBULA_ICON_LOADER_H

#include "types.h"

typedef struct {
    const char *name;
    const uint8_t *data;
    uint32_t size;
} embedded_icon_asset_t;

extern const embedded_icon_asset_t nebula_embedded_icons[];
extern const uint32_t nebula_embedded_icon_count;

/* Draws a named BMP resource scaled to the requested size. Returns 1 on success. */
int icon_draw_named(const char *name, uint32_t x, uint32_t y,
                    uint32_t width, uint32_t height);

#endif
