#ifndef NEBULA_FRAMEBUFFER_H
#define NEBULA_FRAMEBUFFER_H

#include "types.h"

#define FRAMEBUFFER_TYPE_INDEXED 0u
#define FRAMEBUFFER_TYPE_RGB     1u
#define FRAMEBUFFER_TYPE_EGA_TEXT 2u

int framebuffer_init(void);
int framebuffer_is_available(void);

uintptr_t framebuffer_get_address(void);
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
/* item_index: 0..6 are the apps in dock order, FRAMEBUFFER_DOCK_MENU is the
 * start menu button. */
/* must never equal an app index: it was 6, which is also the Clock app */
#define FRAMEBUFFER_DOCK_MENU 100u
/* CPU / RAM / Disk card under the clock. */
int framebuffer_stats_widget_rect(uint32_t *x, uint32_t *y,
                                  uint32_t *w, uint32_t *h);
/* 0 when a render target is active and the box lies wholly outside it. */
int framebuffer_visible(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
/* Magnify the dock slot under the pointer (0 = menu button, -1 = none).
 * Returns 1 when it changed and the dock area needs repainting. */
int framebuffer_dock_set_hover(int slot);
/* The slot under the point, or -1. */
int framebuffer_dock_slot_at(uint32_t x, uint32_t y);
/* Everything the dock can paint, including a magnified icon and the glow. */
void framebuffer_dock_area(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h);
/* The notification card under the widgets, and the pop-up bottom right.
 * `slide` pushes the pop-up that many pixels back towards the edge. */
int framebuffer_notify_card_rect(uint32_t *x, uint32_t *y,
                                 uint32_t *w, uint32_t *h);
int framebuffer_notify_toast_rect(uint32_t *x, uint32_t *y,
                                  uint32_t *w, uint32_t *h);
void framebuffer_draw_notify_card(void);
void framebuffer_draw_notify_center(uint32_t x, uint32_t y, uint32_t w,
                                    uint32_t h, uint32_t first, uint32_t rows);
void framebuffer_draw_notify_toast(uint32_t slide);
/* One open window on the top bar. A tab narrower than its name shows only
 * the icon. */
uint32_t framebuffer_tab_width(const char *name);
void framebuffer_draw_tab(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                          const char *icon, const char *name,
                          int focused, int minimized);
int framebuffer_dock_hit_test(uint32_t x, uint32_t y, uint32_t *item_index);

#endif /* NEBULA_FRAMEBUFFER_H */
