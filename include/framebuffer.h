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
enum {
    FRAMEBUFFER_CURSOR_ARROW = 0,
    FRAMEBUFFER_CURSOR_RESIZE_H,      /* <-> */
    FRAMEBUFFER_CURSOR_RESIZE_V,      /* up-down */
    FRAMEBUFFER_CURSOR_RESIZE_DIAG,   /* top-left to bottom-right */
    FRAMEBUFFER_CURSOR_RESIZE_DIAG2,  /* top-right to bottom-left */
    FRAMEBUFFER_CURSOR_COUNT
};
void framebuffer_set_cursor_shape(int shape);
int framebuffer_get_cursor_shape(void);
void framebuffer_draw_cursor(uint32_t x, uint32_t y);
void framebuffer_erase_cursor(void);
/* Render target: draw into a RAM buffer that covers (x, y, width, height) of
 * the screen. framebuffer_target_present() copies it to the screen. */
void framebuffer_target_begin(uint32_t *buffer, uint32_t x, uint32_t y,
                              uint32_t width, uint32_t height);
void framebuffer_target_end(void);
int framebuffer_target_rect(uint32_t *x, uint32_t *y,
                            uint32_t *width, uint32_t *height);
void framebuffer_target_present(void);
uint32_t framebuffer_get_pixel(uint32_t x, uint32_t y);
/* Pixels of the top bar and the dock, so windows can keep clear of them. */
uint32_t framebuffer_top_bar_height(void);
uint32_t framebuffer_dock_top(void);
/* The clock card on the desktop. 0 when the screen is too small for it. */
int framebuffer_clock_widget_rect(uint32_t *x, uint32_t *y,
                                  uint32_t *w, uint32_t *h);
/* item_index: 0..5 are the apps in dock order, FRAMEBUFFER_DOCK_MENU is the
 * start menu button. */
#define FRAMEBUFFER_DOCK_MENU 6u
/* CPU / RAM / Disk card under the clock. */
int framebuffer_stats_widget_rect(uint32_t *x, uint32_t *y,
                                  uint32_t *w, uint32_t *h);
/* 0 when a render target is active and the box lies wholly outside it. */
int framebuffer_visible(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
int framebuffer_dock_hit_test(uint32_t x, uint32_t y, uint32_t *item_index);

#endif /* NEBULA_FRAMEBUFFER_H */
