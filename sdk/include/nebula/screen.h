#ifndef SDK_NEBULA_SCREEN_H
#define SDK_NEBULA_SCREEN_H

#include "types.h"
#include "color.h"

#ifdef __cplusplus
extern "C" {
#endif

nebula_u32 screen_width(void);
nebula_u32 screen_height(void);
void screen_clear(nebula_color_t color);
void screen_draw_pixel(nebula_i32 x, nebula_i32 y, nebula_color_t color);
nebula_u32 screen_text_width(const char *text); /* pixels, at scale 1 */
void screen_draw_rect(nebula_i32 x, nebula_i32 y, nebula_u32 width,
                      nebula_u32 height, nebula_color_t color);
void screen_draw_text(nebula_i32 x, nebula_i32 y, const char *text,
                      nebula_u32 scale, nebula_color_t color);

#ifdef __cplusplus
}

inline void screen_draw_text(nebula_i32 x, nebula_i32 y, const char *text,
                             nebula_color_t color)
{
    screen_draw_text(x, y, text, 1u, color);
}
#endif

#endif
