#ifndef NEBULA_FRAMEBUFFER_H
#define NEBULA_FRAMEBUFFER_H

#include "types.h"

#define FRAMEBUFFER_TYPE_INDEXED 0u
#define FRAMEBUFFER_TYPE_RGB     1u
#define FRAMEBUFFER_TYPE_EGA_TEXT 2u

int framebuffer_init(void);
int framebuffer_is_available(void);

uint32_t framebuffer_get_address(void);
uint32_t framebuffer_get_width(void);
uint32_t framebuffer_get_height(void);
uint32_t framebuffer_get_pitch(void);
uint32_t framebuffer_get_bpp(void);
uint32_t framebuffer_get_type(void);

void framebuffer_put_pixel(uint32_t x, uint32_t y, uint32_t color);
void framebuffer_fill_rect(uint32_t x, uint32_t y,
                          uint32_t width, uint32_t height,
                          uint32_t color);
void framebuffer_clear(uint32_t color);
uint32_t framebuffer_rgb(uint8_t r, uint8_t g, uint8_t b);
void framebuffer_draw_background(void);
int framebuffer_animate_background(uint32_t ticks);
void framebuffer_draw_desktop_shell(void);
void framebuffer_draw_text(uint32_t x, uint32_t y, const char *text,
                           uint32_t scale, uint32_t color);
void framebuffer_draw_cursor(uint32_t x, uint32_t y);
void framebuffer_erase_cursor(void);
int framebuffer_dock_hit_test(uint32_t x, uint32_t y, uint32_t *item_index);

#endif /* NEBULA_FRAMEBUFFER_H */
