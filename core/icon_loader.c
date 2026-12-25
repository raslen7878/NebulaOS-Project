#include "../include/icon_loader.h"
#include "../include/framebuffer.h"
#include "../include/string.h"

static uint16_t icon_read_u16(const uint8_t *data)
{
    return (uint16_t)data[0] | ((uint16_t)data[1] << 8);
}

static uint32_t icon_read_u32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

static int icon_draw_bmp(const uint8_t *data, uint32_t size,
                         uint32_t x, uint32_t y,
                         uint32_t draw_width, uint32_t draw_height)
{
    uint32_t pixel_offset, dib_size, width, height, bits_per_pixel;
    uint32_t compression, row_stride, pixel_bytes, row, col;
    int32_t signed_width, signed_height;
    int top_down, has_alpha = 0;

    if (!data || size < 54u || draw_width == 0u || draw_height == 0u ||
        data[0] != 'B' || data[1] != 'M')
        return 0;

    pixel_offset = icon_read_u32(data + 10u);
    dib_size = icon_read_u32(data + 14u);
    signed_width = (int32_t)icon_read_u32(data + 18u);
    signed_height = (int32_t)icon_read_u32(data + 22u);
    if (dib_size < 40u || signed_width <= 0 || signed_width > 256 ||
        signed_height == 0 || signed_height > 256 || signed_height < -256 ||
        icon_read_u16(data + 26u) != 1u)
        return 0;

    bits_per_pixel = icon_read_u16(data + 28u);
    compression = icon_read_u32(data + 30u);
    if ((bits_per_pixel != 24u && bits_per_pixel != 32u) || compression != 0u)
        return 0;

    width = (uint32_t)signed_width;
    top_down = signed_height < 0;
    height = (uint32_t)(top_down ? -signed_height : signed_height);
    row_stride = ((width * bits_per_pixel + 31u) / 32u) * 4u;
    pixel_bytes = row_stride * height;
    if (pixel_offset > size || pixel_bytes > size - pixel_offset)
        return 0;

    if (bits_per_pixel == 32u) {
        for (row = 0; row < height && !has_alpha; ++row) {
            const uint8_t *scan = data + pixel_offset + row * row_stride;
            for (col = 0; col < width; ++col) {
                if (scan[col * 4u + 3u] != 0u) {
                    has_alpha = 1;
                    break;
                }
            }
        }
    }

    if (!framebuffer_visible(x, y, draw_width, draw_height))
        return 1;

    for (row = 0; row < draw_height; ++row) {
        uint32_t source_y = row * height / draw_height;
        uint32_t bmp_y = top_down ? source_y : height - 1u - source_y;
        const uint8_t *scan = data + pixel_offset + bmp_y * row_stride;
        for (col = 0; col < draw_width; ++col) {
            uint32_t source_x = col * width / draw_width;
            const uint8_t *pixel = scan + source_x * (bits_per_pixel / 8u);
            uint8_t blue = pixel[0];
            uint8_t green = pixel[1];
            uint8_t red = pixel[2];
            if (bits_per_pixel == 32u && has_alpha && pixel[3] < 255u) {
                /* soft edges: mix with what is already under the icon */
                uint32_t a = pixel[3], under, fg, mixed = 0u, shift;
                if (a == 0u)
                    continue;
                under = framebuffer_get_pixel(x + col, y + row);
                fg = framebuffer_rgb(red, green, blue);
                for (shift = 0u; shift < 24u; shift += 8u)
                    mixed |= ((((fg >> shift) & 0xFFu) * a +
                               ((under >> shift) & 0xFFu) * (255u - a)) / 255u)
                             << shift;
                framebuffer_put_pixel(x + col, y + row, mixed);
                continue;
            }
            framebuffer_put_pixel(x + col, y + row,
                                  framebuffer_rgb(red, green, blue));
        }
    }
    return 1;
}

int icon_draw_named(const char *name, uint32_t x, uint32_t y,
                    uint32_t width, uint32_t height)
{
    uint32_t i;
    if (!name)
        return 0;
    for (i = 0; i < nebula_embedded_icon_count; ++i) {
        if (strcmp(name, nebula_embedded_icons[i].name) == 0)
            return icon_draw_bmp(nebula_embedded_icons[i].data,
                                 nebula_embedded_icons[i].size,
                                 x, y, width, height);
    }
    return 0;
}
