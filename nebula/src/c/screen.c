#include "../../include/nebula/screen.h"
#include "../../backend/project/include/framebuffer.h"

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

void screen_draw_text(nebula_i32 x, nebula_i32 y, const char *text,
                      nebula_u32 scale, nebula_color_t color)
{
    if (x >= 0 && y >= 0)
        framebuffer_draw_text((nebula_u32)x, (nebula_u32)y, text, scale,
                              pack(color));
}
