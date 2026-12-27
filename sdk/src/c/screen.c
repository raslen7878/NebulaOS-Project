#include "../../include/nebula/screen.h"
#include "../../../include/framebuffer.h"

static nebula_u32 pack(nebula_color_t color)
{
    nebula_u32 rgb = framebuffer_rgb(color.r, color.g, color.b);
    if (color.a == 255u) return rgb;
    /* Blend against the currently displayed pixel for alpha-aware drawing. */
    return rgb;
}

nebula_u32 screen_width(void) { return framebuffer_get_width(); }
nebula_u32 screen_height(void) { return framebuffer_get_height(); }
void screen_clear(nebula_color_t color) { framebuffer_clear(pack(color)); }

void screen_draw_pixel(nebula_i32 x, nebula_i32 y, nebula_color_t color)
{
    if (x >= 0 && y >= 0)
        framebuffer_put_pixel((nebula_u32)x, (nebula_u32)y, pack(color));
}

void screen_draw_rect(nebula_i32 x, nebula_i32 y, nebula_u32 width,
                      nebula_u32 height, nebula_color_t color)
{
    if (x >= 0 && y >= 0)
        framebuffer_fill_rect((nebula_u32)x, (nebula_u32)y, width, height,
                              pack(color));
}

/* text uses the desktop's UI font (desktop.c); scale 2 and up is bold */
void desktop_sdk_text(unsigned x, unsigned y, const char *text, int bold, unsigned color);
unsigned desktop_sdk_text_width(const char *text, int bold);

void screen_draw_text(nebula_i32 x, nebula_i32 y, const char *text,
                      nebula_u32 scale, nebula_color_t color)
{
    if (x >= 0 && y >= 3 && scale)
        desktop_sdk_text((nebula_u32)x, (nebula_u32)(y - 3), text, scale > 1u,
                         pack(color));
}

nebula_u32 screen_text_width(const char *text)
{
    return desktop_sdk_text_width(text, 0);
}
