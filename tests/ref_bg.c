#include <stdint.h>
uint32_t framebuffer_rgb(uint8_t,uint8_t,uint8_t);
#define REFPUT(x,y,c) do{ if((x)<W&&(y)<H) out[(y)*W+(x)]=(c);}while(0)
void ref_background(uint32_t W, uint32_t H, uint32_t *out)
{
    uint32_t x, y;
    uint32_t width, height;
    uint32_t planet_x, planet_y, planet_r;
    uint32_t glow_a_x, glow_a_y, glow_b_x, glow_b_y;
    uint32_t max_glow_distance;

    

    width = W;
    height = H;
    planet_x = (width * 67u) / 100u;
    planet_y = (height * 55u) / 100u;
    planet_r = height / 4u;
    if (planet_r < 12u)
        planet_r = 12u;
    glow_a_x = (width * 40u) / 100u;
    glow_a_y = (height * 58u) / 100u;
    glow_b_x = (width * 82u) / 100u;
    glow_b_y = (height * 38u) / 100u;
    max_glow_distance = width / 3u;
    if (max_glow_distance == 0u)
        max_glow_distance = 1u;

    for (y = 0; y < height; ++y) {
        for (x = 0; x < width; ++x) {
            uint32_t dx_a = x > glow_a_x ? x - glow_a_x : glow_a_x - x;
            uint32_t dy_a = y > glow_a_y ? y - glow_a_y : glow_a_y - y;
            uint32_t dx_b = x > glow_b_x ? x - glow_b_x : glow_b_x - x;
            uint32_t dy_b = y > glow_b_y ? y - glow_b_y : glow_b_y - y;
            uint32_t dist_a = dx_a + dy_a / 2u;
            uint32_t dist_b = dx_b + dy_b / 2u;
            uint32_t glow_a = dist_a < max_glow_distance
                ? ((max_glow_distance - dist_a) * 30u) / max_glow_distance : 0u;
            uint32_t glow_b = dist_b < max_glow_distance
                ? ((max_glow_distance - dist_b) * 24u) / max_glow_distance : 0u;
            uint8_t red = (uint8_t)(5u + (x * 7u) / width + glow_b);
            uint8_t green = (uint8_t)(8u + (y * 5u) / height + glow_a / 2u);
            uint8_t blue = (uint8_t)(24u + ((height - y) * 18u) / height + glow_a + glow_b / 2u);
            uint32_t planet_dx = x > planet_x ? x - planet_x : planet_x - x;
            uint32_t planet_dy = y > planet_y ? y - planet_y : planet_y - y;
            uint32_t radius_sq = planet_r * planet_r;
            uint32_t dist_sq = radius_sq;

            /* Keep the squared-distance calculation in 32-bit range. */
            if (planet_dx < planet_r && planet_dy < planet_r)
                dist_sq = planet_dx * planet_dx + planet_dy * planet_dy;

            if (dist_sq < radius_sq) {
                uint32_t edge = radius_sq - dist_sq;
                red = (uint8_t)(8u + edge / (radius_sq / 22u));
                green = (uint8_t)(15u + edge / (radius_sq / 30u));
                blue = (uint8_t)(42u + edge / (radius_sq / 60u));
                if (dist_sq > radius_sq - (planet_r * 3u)) {
                    red = 25u;
                    green = 76u;
                    blue = 118u;
                }
            }

            REFPUT(x, y, framebuffer_rgb(red, green, blue));
        }
    }

    /* Deterministic star positions keep the wallpaper identical each boot. */
    {
        static const uint8_t stars[][2] = {
            { 8, 12 }, { 19, 29 }, { 31, 8 }, { 45, 21 }, { 57, 11 },
            { 72, 32 }, { 84, 14 }, { 93, 25 }, { 14, 63 }, { 38, 77 },
            { 54, 88 }, { 91, 69 }, { 76, 82 }, { 27, 46 }, { 64, 57 }
        };
        uint32_t i;
        for (i = 0; i < sizeof(stars) / sizeof(stars[0]); ++i) {
            uint32_t sx = ((uint32_t)stars[i][0] * width) / 100u;
            uint32_t sy = ((uint32_t)stars[i][1] * height) / 100u;
            REFPUT(sx, sy, framebuffer_rgb(150u, 205u, 255u));
            if (sx + 1u < width)
                REFPUT(sx + 1u, sy, framebuffer_rgb(62u, 101u, 153u));
        }
    }
}

