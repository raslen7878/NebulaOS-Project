#include "../../include/nebula/color.h"

nebula_color_t color_rgb(nebula_u8 r, nebula_u8 g, nebula_u8 b)
{
    nebula_color_t color = { r, g, b, 255u };
    return color;
}

nebula_color_t color_rgba(nebula_u8 r, nebula_u8 g, nebula_u8 b,
                           nebula_u8 a)
{
    nebula_color_t color = { r, g, b, a };
    return color;
}

nebula_color_t color_blend(nebula_color_t foreground,
                            nebula_color_t background)
{
    nebula_color_t result;
    nebula_u32 fa = foreground.a, ba = background.a;
    nebula_u32 inverse = 255u - fa;
    nebula_u32 out_a = fa + (ba * inverse + 127u) / 255u;
    if (!out_a) return COLOR_TRANSPARENT;
#define BLEND_CHANNEL(ch) \
    result.ch = (nebula_u8)(((nebula_u32)foreground.ch * fa + \
        ((nebula_u32)background.ch * ba * inverse + 127u) / 255u + \
        out_a / 2u) / out_a)
    BLEND_CHANNEL(r);
    BLEND_CHANNEL(g);
    BLEND_CHANNEL(b);
#undef BLEND_CHANNEL
    result.a = (nebula_u8)out_a;
    return result;
}
