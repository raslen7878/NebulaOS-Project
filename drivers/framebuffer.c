#include "../include/notify.h"
#include "../include/settings.h"
#include "../include/framebuffer.h"
#include "../include/multiboot.h"
#include "../include/serial.h"
#include "../include/string.h"
#include "../include/icon_loader.h"
#include "../include/sysstat.h"
#include "../include/rtc.h"
#include "../include/wallpaper.h"
#include "../include/ui_font.h"

typedef struct {
    int available;
    uintptr_t address;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t bpp;
    uint32_t type;
    uint8_t red_field_position;
    uint8_t red_mask_size;
    uint8_t green_field_position;
    uint8_t green_mask_size;
    uint8_t blue_field_position;
    uint8_t blue_mask_size;
} framebuffer_state_t;

static framebuffer_state_t g_framebuffer = { 0 };
static uint32_t g_cursor_saved[16][16];
static uint32_t g_cursor_px;
static uint32_t g_cursor_py;
static int g_cursor_drawn;

static const uint16_t g_cursor_shape[16] = {
    0x001u, 0x003u, 0x005u, 0x009u,
    0x011u, 0x021u, 0x041u, 0x07Fu,
    0x0FFu, 0x1FFu, 0x3FFu, 0x3FFu,
    0x1CFu, 0x18Cu, 0x108u, 0x100u
};

static uint32_t framebuffer_pack_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t color = 0;

    if (g_framebuffer.red_mask_size == 0 && g_framebuffer.green_mask_size == 0 && g_framebuffer.blue_mask_size == 0) {
        return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }

    if (g_framebuffer.red_mask_size > 0) {
        uint32_t red_bits = (uint32_t)(r >> (8u - g_framebuffer.red_mask_size));
        color |= (red_bits & ((1u << g_framebuffer.red_mask_size) - 1u)) << g_framebuffer.red_field_position;
    }

    if (g_framebuffer.green_mask_size > 0) {
        uint32_t green_bits = (uint32_t)(g >> (8u - g_framebuffer.green_mask_size));
        color |= (green_bits & ((1u << g_framebuffer.green_mask_size) - 1u)) << g_framebuffer.green_field_position;
    }

    if (g_framebuffer.blue_mask_size > 0) {
        uint32_t blue_bits = (uint32_t)(b >> (8u - g_framebuffer.blue_mask_size));
        color |= (blue_bits & ((1u << g_framebuffer.blue_mask_size) - 1u)) << g_framebuffer.blue_field_position;
    }

    return color;
}

static uint32_t framebuffer_color(uint8_t r, uint8_t g, uint8_t b)
{
    return framebuffer_pack_rgb(r, g, b);
}

uint32_t framebuffer_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return framebuffer_pack_rgb(r, g, b);
}

typedef struct {
    char character;
    uint8_t columns[5];
} framebuffer_glyph_t;

static const framebuffer_glyph_t g_desktop_font[] = {
    { 'A', { 0x7E, 0x11, 0x11, 0x11, 0x7E } },
    { 'B', { 0x7F, 0x49, 0x49, 0x49, 0x36 } },
    { 'C', { 0x3E, 0x41, 0x41, 0x41, 0x22 } },
    { 'D', { 0x7F, 0x41, 0x41, 0x22, 0x1C } },
    { 'E', { 0x7F, 0x49, 0x49, 0x49, 0x41 } },
    { 'F', { 0x7F, 0x09, 0x09, 0x09, 0x01 } },
    { 'G', { 0x3E, 0x41, 0x49, 0x49, 0x7A } },
    { 'H', { 0x7F, 0x08, 0x08, 0x08, 0x7F } },
    { 'I', { 0x00, 0x41, 0x7F, 0x41, 0x00 } },
    { 'K', { 0x7F, 0x08, 0x14, 0x22, 0x41 } },
    { 'L', { 0x7F, 0x40, 0x40, 0x40, 0x40 } },
    { 'M', { 0x7F, 0x02, 0x0C, 0x02, 0x7F } },
    { 'N', { 0x7F, 0x04, 0x08, 0x10, 0x7F } },
    { 'O', { 0x3E, 0x41, 0x41, 0x41, 0x3E } },
    { 'P', { 0x7F, 0x09, 0x09, 0x09, 0x06 } },
    { 'R', { 0x7F, 0x09, 0x19, 0x29, 0x46 } },
    { 'S', { 0x46, 0x49, 0x49, 0x49, 0x31 } },
    { 'T', { 0x01, 0x01, 0x7F, 0x01, 0x01 } },
    { 'U', { 0x3F, 0x40, 0x40, 0x40, 0x3F } },
    { 'W', { 0x3F, 0x40, 0x38, 0x40, 0x3F } },
    { 'X', { 0x63, 0x14, 0x08, 0x14, 0x63 } },
    { 'Y', { 0x03, 0x04, 0x78, 0x04, 0x03 } },
    { '1', { 0x00, 0x42, 0x7F, 0x40, 0x00 } },
    { '0', { 0x3E, 0x51, 0x49, 0x45, 0x3E } },
    { '2', { 0x42, 0x61, 0x51, 0x49, 0x46 } },
    { '3', { 0x21, 0x41, 0x45, 0x4B, 0x31 } },
    { '4', { 0x18, 0x14, 0x12, 0x7F, 0x10 } },
    { '5', { 0x27, 0x45, 0x45, 0x45, 0x39 } },
    { '6', { 0x3C, 0x4A, 0x49, 0x49, 0x30 } },
    { '7', { 0x01, 0x71, 0x09, 0x05, 0x03 } },
    { '8', { 0x36, 0x49, 0x49, 0x49, 0x36 } },
    { '9', { 0x06, 0x49, 0x49, 0x29, 0x1E } },
    { '.', { 0x00, 0x60, 0x60, 0x00, 0x00 } },
    { '/', { 0x20, 0x10, 0x08, 0x04, 0x02 } },
    { '-', { 0x08, 0x08, 0x08, 0x08, 0x08 } },
    { '_', { 0x40, 0x40, 0x40, 0x40, 0x40 } },
    { '+', { 0x08, 0x08, 0x3E, 0x08, 0x08 } },
    { '%', { 0x23, 0x13, 0x08, 0x64, 0x62 } },
    { '|', { 0x00, 0x00, 0x7F, 0x00, 0x00 } },
    { ':', { 0x00, 0x36, 0x36, 0x00, 0x00 } },
    { 'J', { 0x20, 0x40, 0x41, 0x3F, 0x01 } },
    { 'Q', { 0x3E, 0x41, 0x51, 0x21, 0x5E } },
    { 'V', { 0x1F, 0x20, 0x40, 0x20, 0x1F } },
    { 'Z', { 0x61, 0x51, 0x49, 0x45, 0x43 } }
};

void framebuffer_draw_text(uint32_t x, uint32_t y,
                           const char *text, uint32_t scale,
                           uint32_t color)
{
    uint32_t cursor = x;

    if (!text || scale == 0u)
        return;

    while (*text) {
        uint32_t glyph_index;
        const uint8_t *columns = 0;
        uint32_t column, row;

        for (glyph_index = 0;
             glyph_index < sizeof(g_desktop_font) / sizeof(g_desktop_font[0]);
             ++glyph_index) {
            if (g_desktop_font[glyph_index].character == *text) {
                columns = g_desktop_font[glyph_index].columns;
                break;
            }
        }

        if (*text != ' ' && columns) {
            for (column = 0; column < 5u; ++column) {
                for (row = 0; row < 7u; ++row) {
                    if (columns[column] & (1u << row))
                        framebuffer_fill_rect(cursor + column * scale,
                                              y + row * scale,
                                              scale, scale, color);
                }
            }
        }
        cursor += 6u * scale;
        ++text;
    }
}

static uint32_t framebuffer_blend_color(uint32_t under, uint32_t over,
                                        uint32_t alpha);

int framebuffer_init(void)
{
    const multiboot_info_t *info = multiboot_info();

    memset(&g_framebuffer, 0, sizeof(g_framebuffer));

    if (!multiboot_valid() || !info) {
        serial_write_line("[nebula] framebuffer unavailable");
        return -1;
    }

    serial_write("[fb] flags: ");
    serial_write_hex(info->flags);
    serial_write_line("");

    if ((info->flags & MULTIBOOT_INFO_FLAG_FRAMEBUFFER) == 0U) {
        serial_write_line("[nebula] framebuffer unavailable");
        return -1;
    }

    g_framebuffer.address = (uint32_t)(info->framebuffer_addr & 0xFFFFFFFFu);
    g_framebuffer.pitch = info->framebuffer_pitch;
    g_framebuffer.width = info->framebuffer_width;
    g_framebuffer.height = info->framebuffer_height;
    g_framebuffer.bpp = info->framebuffer_bpp;
    g_framebuffer.type = info->framebuffer_type;

    if (g_framebuffer.address == 0u || g_framebuffer.width == 0u || g_framebuffer.height == 0u || g_framebuffer.pitch == 0u) {
        serial_write_line("[fb] invalid framebuffer geometry");
        return -1;
    }

    if (g_framebuffer.type != MULTIBOOT_FRAMEBUFFER_TYPE_RGB) {
        serial_write_line("[fb] unsupported framebuffer type");
        return -1;
    }

    if (g_framebuffer.bpp != 32u) {
        serial_write_line("[fb] unsupported framebuffer bpp");
        return -1;
    }

    g_framebuffer.red_field_position = info->red_field_position;
    g_framebuffer.red_mask_size = info->red_mask_size;
    g_framebuffer.green_field_position = info->green_field_position;
    g_framebuffer.green_mask_size = info->green_mask_size;
    g_framebuffer.blue_field_position = info->blue_field_position;
    g_framebuffer.blue_mask_size = info->blue_mask_size;

    if (g_framebuffer.pitch > 0x1000000u || g_framebuffer.width > 0x10000u || g_framebuffer.height > 0x10000u) {
        serial_write_line("[fb] framebuffer bounds exceed safe limits");
        return -1;
    }

    g_framebuffer.available = 1;

    /* the NebulaOS wallpaper from the very first frame */
    if (!wallpaper_draw())
        framebuffer_draw_background();
    framebuffer_draw_desktop_shell();
    return 0;
}

int framebuffer_is_available(void)
{
    return g_framebuffer.available;
}

uintptr_t framebuffer_get_address(void)
{
    return g_framebuffer.address;
}

uint32_t framebuffer_get_width(void)
{
    return g_framebuffer.width;
}

uint32_t framebuffer_get_height(void)
{
    return g_framebuffer.height;
}

uint32_t framebuffer_get_pitch(void)
{
    return g_framebuffer.pitch;
}

uint32_t framebuffer_get_bpp(void)
{
    return g_framebuffer.bpp;
}

uint32_t framebuffer_get_type(void)
{
    return g_framebuffer.type;
}


/* ---- render target -------------------------------------------------------
 * While a target is set, every drawing call (put_pixel, fill_rect, text,
 * icons, wallpaper...) goes into a RAM buffer that covers one rectangle of
 * the screen instead of the screen itself. The window manager uses this to
 * compose a strip of the desktop in RAM and copy it to the screen in one go.
 * The mouse cursor always draws straight to the screen. */
static uint32_t *g_target;
static uint32_t g_target_x, g_target_y, g_target_w, g_target_h;

void framebuffer_target_begin(uint32_t *buffer, uint32_t x, uint32_t y,
                              uint32_t width, uint32_t height)
{
    g_target = buffer;
    g_target_x = x;
    g_target_y = y;
    g_target_w = width;
    g_target_h = height;
}

void framebuffer_target_end(void)
{
    g_target = 0;
}

int framebuffer_target_rect(uint32_t *x, uint32_t *y,
                            uint32_t *width, uint32_t *height)
{
    if (!g_target)
        return 0;
    if (x) *x = g_target_x;
    if (y) *y = g_target_y;
    if (width) *width = g_target_w;
    if (height) *height = g_target_h;
    return 1;
}

/* Copy the target buffer to the screen (rows are clipped to the screen). */
void framebuffer_target_present(void)
{
    uint32_t row, col, w, h;
    if (!g_target || !g_framebuffer.available || g_framebuffer.bpp != 32u)
        return;
    if (g_target_x >= g_framebuffer.width || g_target_y >= g_framebuffer.height)
        return;
    w = g_target_w;
    h = g_target_h;
    if (g_target_x + w > g_framebuffer.width)
        w = g_framebuffer.width - g_target_x;
    if (g_target_y + h > g_framebuffer.height)
        h = g_framebuffer.height - g_target_y;
    for (row = 0u; row < h; ++row) {
        volatile uint32_t *line = (volatile uint32_t *)(size_t)
            (g_framebuffer.address + (g_target_y + row) * g_framebuffer.pitch +
             g_target_x * 4u);
        const uint32_t *src = g_target + row * g_target_w;
        for (col = 0u; col < w; ++col)
            line[col] = src[col];
    }
}

/* Read a pixel from the target if one is set, otherwise from the screen. */
uint32_t framebuffer_get_pixel(uint32_t x, uint32_t y)
{
    if (!g_framebuffer.available || x >= g_framebuffer.width ||
        y >= g_framebuffer.height || g_framebuffer.bpp != 32u)
        return 0u;
    if (g_target) {
        if (x < g_target_x || y < g_target_y ||
            x >= g_target_x + g_target_w || y >= g_target_y + g_target_h)
            return 0u;
        return g_target[(y - g_target_y) * g_target_w + (x - g_target_x)];
    }
    return *(volatile uint32_t *)(size_t)
        (g_framebuffer.address + y * g_framebuffer.pitch + x * 4u);
}

/* Always the real screen: used by the cursor and the wallpaper twinkle. */
static void framebuffer_raw_put(uint32_t x, uint32_t y, uint32_t color)
{
    if (!g_framebuffer.available || x >= g_framebuffer.width ||
        y >= g_framebuffer.height || g_framebuffer.bpp != 32u ||
        g_framebuffer.pitch == 0u)
        return;
    *(volatile uint32_t *)(size_t)
        (g_framebuffer.address + y * g_framebuffer.pitch + x * 4u) = color;
}

void framebuffer_put_pixel(uint32_t x, uint32_t y, uint32_t color)
{
    uint8_t *pixel_addr;

    if (!g_framebuffer.available) {
        return;
    }

    if (x >= g_framebuffer.width || y >= g_framebuffer.height) {
        return;
    }

    if (g_framebuffer.bpp != 32u || g_framebuffer.pitch == 0u) {
        return;
    }

    if (g_target) {
        if (x < g_target_x || y < g_target_y ||
            x >= g_target_x + g_target_w || y >= g_target_y + g_target_h)
            return;
        g_target[(y - g_target_y) * g_target_w + (x - g_target_x)] = color;
        return;
    }

    pixel_addr = (uint8_t *)g_framebuffer.address;
    pixel_addr += (size_t)y * (size_t)g_framebuffer.pitch;
    pixel_addr += (size_t)x * 4u;

    *(volatile uint32_t *)pixel_addr = color;
}

void framebuffer_fill_rect(uint32_t x, uint32_t y,
                          uint32_t width, uint32_t height,
                          uint32_t color)
{
    uint32_t yy;
    uint32_t xx;

    if (!g_framebuffer.available) {
        return;
    }

    if (width == 0u || height == 0u) {
        return;
    }

    if (x >= g_framebuffer.width || y >= g_framebuffer.height) {
        return;
    }

    if ((x + width) > g_framebuffer.width) {
        width = g_framebuffer.width - x;
    }
    if ((y + height) > g_framebuffer.height) {
        height = g_framebuffer.height - y;
    }

    /* The rectangle is clipped above, so write whole rows directly instead
     * of paying a function call and bounds checks for every pixel. */
    if (g_framebuffer.bpp != 32u || g_framebuffer.pitch == 0u) {
        return;
    }
    if (g_target) {
        uint32_t left = x > g_target_x ? x : g_target_x;
        uint32_t top = y > g_target_y ? y : g_target_y;
        uint32_t right = x + width < g_target_x + g_target_w
                             ? x + width : g_target_x + g_target_w;
        uint32_t bottom = y + height < g_target_y + g_target_h
                              ? y + height : g_target_y + g_target_h;
        for (yy = top; yy < bottom; ++yy) {
            uint32_t *row = g_target + (yy - g_target_y) * g_target_w +
                            (left - g_target_x);
            for (xx = left; xx < right; ++xx)
                *row++ = color;
        }
        return;
    }
    for (yy = 0; yy < height; ++yy) {
        volatile uint32_t *row = (volatile uint32_t *)
            (g_framebuffer.address + (y + yy) * g_framebuffer.pitch + x * 4u);
        for (xx = 0; xx < width; ++xx) {
            row[xx] = color;
        }
    }
}

/* ---- mouse cursor ---------------------------------------------------------
 * The sprite is 12x16 with a hotspot: the tip of the arrow, or the middle of a
 * resize cursor. The pixels under it are saved so it can be erased. */
static int g_cursor_shape_id;
static int32_t g_cursor_ox, g_cursor_oy;       /* top-left of the drawn sprite */
static uint16_t g_shape_masks[FRAMEBUFFER_CURSOR_COUNT][16];
static int g_shape_ready;

static void cursor_build_shapes(void)
{
    uint32_t r, c, i;
    /* the horizontal double arrow, 14 x 7; the vertical one is the same
     * turned on its side */
    static const char *horizontal[7] = {
        "   #      #   ",
        "  ##      ##  ",
        " ############ ",
        "##############",
        " ############ ",
        "  ##      ##  ",
        "   #      #   "
    };
    uint16_t *h = g_shape_masks[FRAMEBUFFER_CURSOR_RESIZE_H];
    uint16_t *v = g_shape_masks[FRAMEBUFFER_CURSOR_RESIZE_V];
    uint16_t *d = g_shape_masks[FRAMEBUFFER_CURSOR_RESIZE_DIAG];
    uint16_t *d2 = g_shape_masks[FRAMEBUFFER_CURSOR_RESIZE_DIAG2];

    for (r = 0u; r < 16u; ++r) {
        g_shape_masks[FRAMEBUFFER_CURSOR_ARROW][r] = g_cursor_shape[r];
        h[r] = v[r] = d[r] = d2[r] = 0u;
    }
    /* 16x16 box with the hotspot at (8, 8) and a free pixel all round */
    for (r = 0u; r < 7u; ++r)
        for (c = 0u; c < 14u; ++c)
            if (horizontal[r][c] == '#') {
                h[5u + r] |= (uint16_t)(1u << (1u + c));
                v[1u + c] |= (uint16_t)(1u << (5u + r));
            }
    /* diagonal: a 3 px wide shaft and a triangle at each end */
    for (i = 0u; i < 14u; ++i) {
        d[1u + i] |= (uint16_t)(1u << (1u + i));
        if (i > 0u) d[1u + i] |= (uint16_t)(1u << i);
        if (i < 13u) d[1u + i] |= (uint16_t)(1u << (2u + i));
    }
    for (r = 0u; r < 6u; ++r)
        for (c = 0u; c < 6u - r; ++c) {
            d[1u + r] |= (uint16_t)(1u << (1u + c));
            d[14u - r] |= (uint16_t)(1u << (14u - c));
        }
    /* the other diagonal is the same picture mirrored left to right */
    for (r = 0u; r < 16u; ++r)
        for (c = 0u; c < 16u; ++c)
            if ((d[r] >> c) & 1u)
                d2[r] |= (uint16_t)(1u << (15u - c));
    g_shape_ready = 1;
}

static void cursor_hotspot(int shape, int32_t *hx, int32_t *hy)
{
    *hx = shape == FRAMEBUFFER_CURSOR_ARROW ? 0 : 8;
    *hy = shape == FRAMEBUFFER_CURSOR_ARROW ? 0 : 8;
}

void framebuffer_erase_cursor(void)
{
    uint32_t row, col;

    if (!g_framebuffer.available || !g_cursor_drawn)
        return;

    for (row = 0; row < 16u; ++row) {
        for (col = 0; col < 16u; ++col) {
            int32_t px = g_cursor_ox + (int32_t)col;
            int32_t py = g_cursor_oy + (int32_t)row;
            if (px >= 0 && py >= 0)
                framebuffer_raw_put((uint32_t)px, (uint32_t)py,
                                    g_cursor_saved[row][col]);
        }
    }
    g_cursor_drawn = 0;
}

void framebuffer_draw_cursor(uint32_t x, uint32_t y)
{
    uint32_t row, col;
    uint32_t outline, fill, accent;
    const uint16_t *mask;
    int32_t hx, hy;

    if (!g_framebuffer.available)
        return;
    if (!g_shape_ready)
        cursor_build_shapes();

    framebuffer_erase_cursor();
    cursor_hotspot(g_cursor_shape_id, &hx, &hy);
    g_cursor_px = x;
    g_cursor_py = y;
    g_cursor_ox = (int32_t)x - hx;
    g_cursor_oy = (int32_t)y - hy;
    mask = g_shape_masks[g_cursor_shape_id];

    for (row = 0; row < 16u; ++row) {
        for (col = 0; col < 16u; ++col) {
            int32_t px = g_cursor_ox + (int32_t)col;
            int32_t py = g_cursor_oy + (int32_t)row;
            if (px >= 0 && py >= 0 && (uint32_t)px < g_framebuffer.width &&
                (uint32_t)py < g_framebuffer.height)
                g_cursor_saved[row][col] = *(volatile uint32_t *)
                    ((uint8_t *)(size_t)g_framebuffer.address +
                     (size_t)py * (size_t)g_framebuffer.pitch + (size_t)px * 4u);
            else
                g_cursor_saved[row][col] = 0u;
        }
    }

    outline = framebuffer_color(4u, 8u, 18u);
    fill = framebuffer_color(242u, 248u, 255u);
    accent = framebuffer_color(45u, 218u, 255u);

    if (g_cursor_shape_id != FRAMEBUFFER_CURSOR_ARROW) {
        /* resize cursors: white shape with a dark outline all around it */
        for (row = 0; row < 16u; ++row) {
            for (col = 0; col < 16u; ++col) {
                int32_t px = g_cursor_ox + (int32_t)col;
                int32_t py = g_cursor_oy + (int32_t)row;
                int inside = (mask[row] >> col) & 1u;
                int near = 0;
                int dr, dc;
                if (px < 0 || py < 0)
                    continue;
                if (!inside)
                    for (dr = -1; dr <= 1 && !near; ++dr)
                        for (dc = -1; dc <= 1 && !near; ++dc) {
                            int rr = (int)row + dr, cc = (int)col + dc;
                            if (rr >= 0 && rr < 16 && cc >= 0 && cc < 16 &&
                                ((mask[rr] >> cc) & 1u))
                                near = 1;
                        }
                if (inside)
                    framebuffer_raw_put((uint32_t)px, (uint32_t)py, fill);
                else if (near)
                    framebuffer_raw_put((uint32_t)px, (uint32_t)py, outline);
            }
        }
        g_cursor_drawn = 1;
        return;
    }

    for (row = 0; row < 16u; ++row) {
        for (col = 0; col < 12u; ++col) {
            uint16_t here = mask[row];
            uint16_t above = row == 0u ? 0u : mask[row - 1u];
            uint16_t below = row == 15u ? 0u : mask[row + 1u];
            uint16_t bit = (uint16_t)(1u << col);
            int32_t px = g_cursor_ox + (int32_t)col;
            int32_t py = g_cursor_oy + (int32_t)row;
            int edge;

            if ((here & bit) == 0u)
                continue;

            edge = col == 0u || col == 11u || row == 0u || row == 15u ||
                   (here & (uint16_t)(1u << (col - (col != 0u)))) == 0u ||
                   (col == 11u || (here & (uint16_t)(1u << (col + 1u))) == 0u) ||
                   (above & bit) == 0u || (below & bit) == 0u;

            if (px >= 0 && py >= 0)
                framebuffer_raw_put((uint32_t)px, (uint32_t)py,
                                    edge ? outline
                                         : (g_cursor_shape_id == FRAMEBUFFER_CURSOR_ARROW &&
                                            row > 10u ? accent : fill));
        }
    }
    g_cursor_drawn = 1;
}

/* Change the cursor's look. If it is on screen it is redrawn in place. */
void framebuffer_set_cursor_shape(int shape)
{
    if (shape < 0 || shape >= FRAMEBUFFER_CURSOR_COUNT || shape == g_cursor_shape_id)
        return;
    if (g_cursor_drawn) {
        framebuffer_erase_cursor();
        g_cursor_shape_id = shape;
        framebuffer_draw_cursor(g_cursor_px, g_cursor_py);
    } else {
        g_cursor_shape_id = shape;
    }
}

int framebuffer_get_cursor_shape(void)
{
    return g_cursor_shape_id;
}

void framebuffer_clear(uint32_t color)
{
    if (!g_framebuffer.available) {
        return;
    }

    framebuffer_fill_rect(0u, 0u, g_framebuffer.width, g_framebuffer.height, color);
}

typedef struct {
    uint32_t x;
    uint32_t y;
    uint32_t under;
} framebuffer_animation_pixel_t;

static framebuffer_animation_pixel_t g_animation_pixels[64];
static uint32_t g_animation_pixel_count;
static uint32_t g_animation_last_tick;
static int g_animation_started;

static uint32_t framebuffer_read_pixel(uint32_t x, uint32_t y)
{
    uintptr_t address = g_framebuffer.address +
                       y * g_framebuffer.pitch + x * 4u;
    return *(volatile uint32_t *)address;
}

static uint32_t framebuffer_blend_color(uint32_t under, uint32_t over,
                                        uint32_t alpha)
{
    uint32_t result = 0u, shift;
    if (alpha > 255u)
        alpha = 255u;
    for (shift = 0u; shift < 24u; shift += 8u) {
        uint32_t a = (over >> shift) & 0xFFu;
        uint32_t b = (under >> shift) & 0xFFu;
        result |= ((a * alpha + b * (255u - alpha)) / 255u) << shift;
    }
    return result;
}

static void framebuffer_animate_pixel(uint32_t x, uint32_t y,
                                      uint32_t color, uint32_t alpha)
{
    framebuffer_animation_pixel_t *pixel;
    if (!alpha || x >= g_framebuffer.width || y >= g_framebuffer.height ||
        g_animation_pixel_count >=
            sizeof(g_animation_pixels) / sizeof(g_animation_pixels[0]))
        return;
    pixel = &g_animation_pixels[g_animation_pixel_count++];
    pixel->x = x;
    pixel->y = y;
    pixel->under = framebuffer_read_pixel(x, y);
    framebuffer_raw_put(x, y,
        framebuffer_blend_color(pixel->under, color, alpha));
}

/* Animate only a small set of pixels so the wallpaper stays inexpensive. */
int framebuffer_animate_background(uint32_t ticks)
{
    static const uint8_t twinkle_stars[][2] = {
        { 5, 21 }, { 13, 42 }, { 24, 12 }, { 29, 70 }, { 42, 45 },
        { 49, 18 }, { 61, 31 }, { 68, 68 }, { 70, 8 }, { 86, 46 },
        { 96, 61 }, { 37, 83 }
    };
    static const int16_t ring_directions[][2] = {
        { 256, 0 }, { 181, 181 }, { 0, 256 }, { -181, 181 },
        { -256, 0 }, { -181, -181 }, { 0, -256 }, { 181, -181 }
    };
    uint32_t i, width, height, center_x, center_y, radius;
    uint32_t pulse, cycle;

    if (!g_framebuffer.available)
        return 0;
    if (g_animation_started && ticks - g_animation_last_tick < 8u)
        return 0;
    g_animation_started = 1;
    g_animation_last_tick = ticks;

    for (i = 0u; i < g_animation_pixel_count; ++i)
        framebuffer_raw_put(g_animation_pixels[i].x, g_animation_pixels[i].y,
                            g_animation_pixels[i].under);
    g_animation_pixel_count = 0u;

    width = g_framebuffer.width;
    height = g_framebuffer.height;
    cycle = ticks / 8u;
    for (i = 0u; i < sizeof(twinkle_stars) / sizeof(twinkle_stars[0]); ++i) {
        uint32_t phase = (cycle + i * 5u) % 24u;
        uint32_t wave = phase <= 12u ? phase : 24u - phase;
        uint32_t alpha = wave * 11u;
        uint32_t sx = (uint32_t)twinkle_stars[i][0] * width / 100u;
        uint32_t sy = (uint32_t)twinkle_stars[i][1] * height / 100u;
        framebuffer_animate_pixel(sx, sy, framebuffer_rgb(126u, 225u, 255u), alpha);
        framebuffer_animate_pixel(sx + 1u, sy, framebuffer_rgb(98u, 185u, 255u), alpha / 3u);
        framebuffer_animate_pixel(sx, sy + 1u, framebuffer_rgb(205u, 145u, 255u), alpha / 3u);
    }

    center_x = width * 62u / 100u;
    center_y = height * 36u / 100u;
    radius = height * 23u / 100u;
    if (radius < 12u)
        radius = 12u;
    cycle = (ticks / 8u) % 32u;
    pulse = cycle <= 16u ? cycle : 32u - cycle;
    for (i = 0u; i < sizeof(ring_directions) / sizeof(ring_directions[0]); ++i) {
        int32_t px = (int32_t)center_x +
            (int32_t)((radius + 3u) * ring_directions[i][0] / 256);
        int32_t py = (int32_t)center_y +
            (int32_t)((radius + 3u) * ring_directions[i][1] / 256);
        uint32_t color = (i & 1u) ? framebuffer_rgb(211u, 83u, 229u)
                                  : framebuffer_rgb(49u, 207u, 255u);
        if (px >= 0 && py >= 0)
            framebuffer_animate_pixel((uint32_t)px, (uint32_t)py,
                                      color, 24u + pulse * 5u);
    }
    return 1;
}

/* ================= Nebula purple theme =================
 * Everything is integer-only and a pure function of (x, y), so partial
 * repaints through a render target match the full paint exactly. */

static uint32_t th_clamp(int32_t v) { return v < 0 ? 0u : v > 255 ? 255u : (uint32_t)v; }

static uint32_t th_hash(uint32_t x, uint32_t y)
{
    uint32_t h = x * 374761393u + y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

/* smooth value noise, 0..255, cell size is 1 << shift pixels */
static uint32_t th_noise(uint32_t x, uint32_t y, uint32_t shift)
{
    uint32_t xi = x >> shift, yi = y >> shift, m = (1u << shift) - 1u;
    uint32_t fx = ((x & m) << 8) >> shift, fy = ((y & m) << 8) >> shift;
    uint32_t a = th_hash(xi, yi) & 255u, b = th_hash(xi + 1u, yi) & 255u;
    uint32_t c = th_hash(xi, yi + 1u) & 255u, d = th_hash(xi + 1u, yi + 1u) & 255u;
    uint32_t top = (a * (256u - fx) + b * fx) >> 8;
    uint32_t bot = (c * (256u - fx) + d * fx) >> 8;
    return (top * (256u - fy) + bot * fy) >> 8;
}

static uint32_t th_isqrt(uint32_t v)
{
    uint32_t r = 0u, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}

static void th_blend(uint32_t x, uint32_t y, uint32_t color, uint32_t alpha)
{
    if (x >= g_framebuffer.width || y >= g_framebuffer.height || !alpha)
        return;
    if (alpha < 255u)
        color = framebuffer_blend_color(framebuffer_get_pixel(x, y), color, alpha);
    framebuffer_put_pixel(x, y, color);
}

/* rounded rectangle with alpha */
static void th_round(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     uint32_t r, uint32_t color, uint32_t alpha)
{
    uint32_t i, j;
    for (j = 0; j < h; ++j)
        for (i = 0; i < w; ++i) {
            int32_t dx = i < r ? (int32_t)(r - i) : i >= w - r ? (int32_t)(i - (w - r - 1u)) : 0;
            int32_t dy = j < r ? (int32_t)(r - j) : j >= h - r ? (int32_t)(j - (h - r - 1u)) : 0;
            if (dx * dx + dy * dy <= (int32_t)(r * r))
                th_blend(x + i, y + j, color, alpha);
        }
}

/* rounded panel with a 1 px glowing border */
static void th_panel(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t r)
{
    th_round(x, y, w, h, r, framebuffer_color(132u, 80u, 255u), 190u);
    th_round(x + 1u, y + 1u, w - 2u, h - 2u, r - 1u, framebuffer_color(18u, 10u, 44u), 225u);
}

/* tilted planet ring; front = only the half that passes in front */
static void th_ring(int32_t cx, int32_t cy, int32_t rx, int32_t ry, int32_t thick, int front)
{
    int32_t x, y, reach = rx + rx / 2;
    uint32_t color = framebuffer_color(190u, 120u, 255u);
    int32_t soft = ry > 16 ? 4 : 1;          /* small icons stay crisp */
    for (y = -reach; y <= reach; ++y)
        for (x = -reach; x <= reach; ++x) {
            /* rotate by about -27 degrees (cos 228/256, sin 116/256) */
            int32_t u = (x * 228 - y * 116) / 256;
            int32_t v = (x * 116 + y * 228) / 256;
            int32_t ex = u * 256 / rx, ey = v * 256 / ry, d;
            if (ex > 1024 || ex < -1024 || ey > 1024 || ey < -1024)
                continue;
            d = (int32_t)th_isqrt((uint32_t)(ex * ex + ey * ey)) - 256;
            d = (d < 0 ? -d : d) * ry / 256;
            if (d > thick + soft || (front && v < 0) || cx + x < 0 || cy + y < 0)
                continue;
            th_blend((uint32_t)(cx + x), (uint32_t)(cy + y), color,
                     d <= thick ? 255u : (uint32_t)((thick + soft + 1 - d) * (200 / (soft + 1))));
        }
}

/* small NebulaOS mark: a ball with a ring */
static void th_logo(uint32_t cx, uint32_t cy, uint32_t r)
{
    int32_t x, y, rr = (int32_t)r;
    for (y = -rr; y <= rr; ++y)
        for (x = -rr; x <= rr; ++x) {
            int32_t d = x * x + y * y;
            if (d <= rr * rr && d >= (rr * 2 / 3) * (rr * 2 / 3))
                th_blend((uint32_t)((int32_t)cx + x), (uint32_t)((int32_t)cy + y),
                         framebuffer_color(126u, 70u, 240u), 255u);
        }
    th_ring((int32_t)cx, (int32_t)cy, rr * 17 / 10, rr / 2 + 1, rr / 12 + 1, 1);
}

/* NebulaOS wallpaper: nebula sky, ringed planet, mountains and a lake. */
void framebuffer_draw_background(void)
{
    uint32_t x, y, width, height, horizon, pr, x0, y0, x1, y1;
    int32_t px, py;

    if (!g_framebuffer.available)
        return;

    width = g_framebuffer.width;
    height = g_framebuffer.height;
    horizon = height * 72u / 100u;
    px = (int32_t)(width * 62u / 100u);
    py = (int32_t)(height * 36u / 100u);
    pr = height * 23u / 100u;
    if (pr < 8u) pr = 8u;

    x0 = 0u; y0 = 0u; x1 = width; y1 = height;
    if (g_target) {
        x0 = g_target_x;
        y0 = g_target_y;
        x1 = g_target_x + g_target_w < width ? g_target_x + g_target_w : width;
        y1 = g_target_y + g_target_h < height ? g_target_y + g_target_h : height;
    }

    for (y = y0; y < y1; ++y) {
        for (x = x0; x < x1; ++x) {
            int water = y >= horizon;
            /* the lake mirrors the sky, with horizontal ripples */
            uint32_t sy = water ? 2u * horizon - y - 1u : y;
            uint32_t sx = water ? x + (th_noise(x >> 2, y, 2u) >> 5) : x;
            int32_t r, g, b, dx, dy, band;
            uint32_t n, d2, edge;

            /* sky + the diagonal nebula cloud */
            n = (th_noise(sx, sy, 7u) * 2u + th_noise(sx, sy, 5u) + th_noise(sx, sy, 3u) / 2u) * 2u / 7u;
            band = (int32_t)sy - (int32_t)(height * 62u / 100u) + (int32_t)(sx * height / width / 2u);
            if (band < 0) band = -band;
            band = 255 - band * 700 / (int32_t)height;
            if (band < 0) band = 0;
            band = band * (int32_t)(n > 60u ? n - 60u : 0u) / 110;
            r = 7 + (int32_t)(sy * 16u / height) + band * 110 / 256;
            g = 4 + (int32_t)(sy * 6u / height) + band * 36 / 256;
            b = 24 + (int32_t)(sy * 58u / height) + band * 215 / 256;

            if ((th_hash(sx, sy) & 1023u) == 7u) {
                uint32_t s = 90u + (th_hash(sy, sx) & 127u);
                r += (int32_t)s; g += (int32_t)s; b += (int32_t)s;
            }

            /* planet: dark body, violet light on the upper right rim */
            dx = (int32_t)sx - px;
            dy = (int32_t)sy - py;
            d2 = (uint32_t)(dx * dx + dy * dy);
            if (d2 < pr * pr) {
                int32_t lit = (dx * 2 - dy * 3) * 64 / (int32_t)pr;   /* -231..231 */
                edge = d2 / (pr * pr / 256u);                        /* 0..255 */
                edge = edge * edge / 255u;
                edge = edge * edge / 255u;
                lit = lit > 0 ? lit * (int32_t)edge / 200 : 0;
                r = 9 + lit * 170 / 256 + (int32_t)(n / 22u);
                g = 7 + lit * 100 / 256 + (int32_t)(n / 30u);
                b = 30 + lit + (int32_t)(n / 9u);
            } else {
                uint32_t dist = th_isqrt(d2) - pr;
                if (dist < 22u && dx * 2 - dy * 3 > 0) {
                    int32_t glow = (int32_t)(22u - dist) * 6;
                    r += glow / 2; g += glow / 4; b += glow;
                }
            }

            /* two ridges of mountains, higher at the sides than the middle */
            {
                uint32_t off = sx > width / 2u ? sx - width / 2u : width / 2u - sx;
                uint32_t rise = off * (height * 17u / 100u) / (width / 2u);
                uint32_t far_h = rise / 2u + th_noise(sx, 11u, 6u) * height / 2400u + th_noise(sx, 5u, 4u) / 16u;
                uint32_t near_h = rise * rise / (height * 17u / 100u + 1u) + th_noise(sx, 99u, 5u) * height / 2200u + th_noise(sx, 3u, 3u) / 20u;
                if (sy + near_h >= horizon) {
                    uint32_t top = sy + near_h - horizon;
                    r = 8; g = 4; b = 24;
                    if (top < 2u) { r = 70; g = 34; b = 150; }
                } else if (sy + far_h >= horizon) {
                    uint32_t top = sy + far_h - horizon;
                    r = 26; g = 13; b = 70;
                    if (top < 2u) { r = 110; g = 66; b = 210; }
                }
            }

            if (water) {
                uint32_t streak = th_noise(x >> 3, y, 1u);
                r = r * 5 / 8; g = g * 5 / 8; b = b * 3 / 4;
                if (streak > 205u && th_noise(x, y >> 2, 6u) > 120u) {
                    r += 30; g += 18; b += 70;
                }
                if (y == horizon) { r = 120; g = 80; b = 230; }
            }

            framebuffer_put_pixel(x, y, framebuffer_color((uint8_t)th_clamp(r),
                                  (uint8_t)th_clamp(g), (uint8_t)th_clamp(b)));
        }
    }

    /* the planet's ring and the centred logo are part of the wallpaper */
    th_ring(px, py - (int32_t)pr / 8, (int32_t)pr * 29 / 20, (int32_t)pr * 3 / 10, 1, 1);
    {
        uint32_t big = width >= 800u ? 6u : 3u, small = big / 3u;
        uint32_t cx = width / 2u, ly = height * 40u / 100u;
        th_logo(cx, ly, height / 15u);
        framebuffer_draw_text(cx - 24u * big, ly + height / 10u, "NEBULA", big,
                              framebuffer_color(240u, 236u, 255u));
        framebuffer_draw_text(cx + 12u * big, ly + height / 10u, "OS", big,
                              framebuffer_color(160u, 105u, 255u));
        framebuffer_draw_text(cx - 39u * small, ly + height / 10u + 7u * big + 14u,
                              "BEYOND LIMITS", small, framebuffer_color(190u, 180u, 230u));
    }
}

/* One place for the dock geometry: drawing and hit testing must agree. */
#define DOCK_SEP 14u            /* extra room for the line after the launcher */

static int g_dock_hover = -1;

static uint32_t th_slot_x(uint32_t fx, uint32_t tile, uint32_t gap, uint32_t i)
{
    return fx + i * (tile + gap) + (i ? DOCK_SEP : 0u);
}

static void th_dock_layout(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h,
                           uint32_t *tile, uint32_t *gap, uint32_t *first_x)
{
    uint32_t width = g_framebuffer.width, group;
    *y = framebuffer_dock_top();
    *h = g_framebuffer.height - *y - 8u;
    *tile = *h >= 60u ? 46u : *h - 14u;
    *gap = 16u;
    if (8u * *tile + 7u * *gap + DOCK_SEP + 48u > width - 20u) {
        *gap = 4u;
        if (8u * *tile + 7u * *gap + DOCK_SEP + 48u > width - 20u)
            *tile = (width - 68u - 7u * *gap - DOCK_SEP) / 8u;
    }
    group = 8u * *tile + 7u * *gap + DOCK_SEP;
    *w = group + 48u;
    *x = (width - *w) / 2u;
    *first_x = *x + 24u;
}

/* Icons drawn in code, on a 32 x 32 grid scaled to `s` pixels. */
static void th_box(uint32_t x, uint32_t y, uint32_t s, uint32_t gx, uint32_t gy,
                   uint32_t gw, uint32_t gh, uint32_t r, uint32_t color)
{
    th_round(x + gx * s / 32u, y + gy * s / 32u, gw * s / 32u, gh * s / 32u,
             r * s / 32u, color, 255u);
}

static void th_icon(uint32_t id, uint32_t x, uint32_t y, uint32_t s)
{
    uint32_t white = framebuffer_color(240u, 236u, 255u);
    uint32_t dark = framebuffer_color(20u, 16u, 40u);
    uint32_t violet = framebuffer_color(150u, 96u, 255u);
    uint32_t i;

    switch (id) {
    case 0u:                                              /* home: the mark */
        th_logo(x + s / 2u, y + s / 2u, s * 9u / 32u);
        break;
    case 1u:                                              /* files: folder */
        th_box(x, y, s, 3, 5, 13, 8, 3, framebuffer_color(120u, 60u, 220u));
        th_box(x, y, s, 3, 9, 26, 19, 3, framebuffer_color(130u, 68u, 232u));
        th_box(x, y, s, 3, 13, 26, 15, 3, framebuffer_color(172u, 104u, 255u));
        break;
    case 2u:                                              /* terminal */
        th_box(x, y, s, 2, 4, 28, 24, 4, violet);
        th_box(x, y, s, 3, 5, 26, 22, 3, dark);
        for (i = 0; i < 5u; ++i) {
            th_box(x, y, s, 7 + i, 10 + i, 3, 2, 0, white);
            th_box(x, y, s, 7 + i, 19 - i, 3, 2, 0, white);
        }
        th_box(x, y, s, 17, 21, 8, 2, 0, white);
        break;
    case 3u:                                              /* notes */
        th_box(x, y, s, 6, 3, 20, 26, 3, framebuffer_color(255u, 190u, 60u));
        for (i = 0; i < 4u; ++i)
            th_box(x, y, s, 10, 10 + i * 4u, i == 3u ? 8 : 12, 2, 0, dark);
        break;
    case 4u:                                              /* images */
        th_box(x, y, s, 3, 5, 26, 22, 4, violet);
        th_box(x, y, s, 5, 7, 22, 18, 3, dark);
        th_box(x, y, s, 19, 10, 5, 5, 2, white);
        for (i = 0; i < 6u; ++i)
            th_box(x, y, s, 12 - i, 16 + i, 2 + 2 * i, 2, 0, violet);
        break;
    case 5u:                                              /* settings: gear */
        th_box(x, y, s, 13, 2, 6, 28, 2, white);
        th_box(x, y, s, 2, 13, 28, 6, 2, white);
        th_box(x, y, s, 6, 6, 7, 7, 3, white);
        th_box(x, y, s, 19, 6, 7, 7, 3, white);
        th_box(x, y, s, 6, 19, 7, 7, 3, white);
        th_box(x, y, s, 19, 19, 7, 7, 3, white);
        th_box(x, y, s, 7, 7, 18, 18, 9, white);
        th_box(x, y, s, 11, 11, 10, 10, 5, dark);
        break;
    default:                                              /* power */
        th_box(x, y, s, 4, 4, 24, 24, 12, violet);
        th_box(x, y, s, 7, 7, 18, 18, 9, dark);
        th_box(x, y, s, 12, 2, 8, 12, 0, dark);
        th_box(x, y, s, 14, 3, 4, 13, 2, white);
        break;
    }
}

/* ---------- clock: smooth text, big digits, desktop widget ---------- */

/* the Inter font used by the file manager: anti-aliased, upper and lower case */
static uint32_t th_text_width(const char *text, int bold)
{
    const uint8_t *widths = bold ? ui_bold_width : ui_regular_width;
    uint32_t total = 0u;
    for (; *text; ++text)
        total += widths[(uint32_t)(*text - 32)];
    return total;
}

static void th_text(uint32_t x, uint32_t y, const char *text, int bold, uint32_t color)
{
    for (; *text; ++text) {
        uint32_t g = (uint32_t)(*text - 32), gx, gy;
        uint32_t w = bold ? ui_bold_width[g] : ui_regular_width[g];
        const uint8_t *alpha = bold ? ui_bold_alpha + ui_bold_offset[g]
                                    : ui_regular_alpha + ui_regular_offset[g];
        for (gy = 0u; gy < UI_FONT_HEIGHT; ++gy)
            for (gx = 0u; gx < w; ++gx)
                th_blend(x + gx, y + gy, color, alpha[gy * w + gx]);
        x += w;
    }
}

static char *th_put(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

static char *th_put2(char *p, uint32_t v)
{
    *p++ = (char)('0' + v / 10u % 10u);
    *p++ = (char)('0' + v % 10u);
    return p;
}

/* "Wed, Dec 23", plus ", 2026" when with_year is set */
static void th_date_text(const rtc_time_t *t, int with_year, char *out)
{
    static const char *days[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char *months[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                      "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    static const uint8_t shift[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    uint32_t m = t->month >= 1u && t->month <= 12u ? t->month : 1u;
    uint32_t y = t->year - (m < 3u ? 1u : 0u);
    uint32_t wd = (y + y / 4u - y / 100u + y / 400u + shift[m - 1u] + t->day) % 7u;

    out = th_put(out, days[wd]);
    out = th_put(out, ", ");
    out = th_put(out, months[m - 1u]);
    *out++ = ' ';
    if (t->day >= 10u)
        *out++ = (char)('0' + t->day / 10u);
    *out++ = (char)('0' + t->day % 10u);
    if (with_year) {
        out = th_put(out, ", ");
        out = th_put2(out, t->year / 100u);
        out = th_put2(out, t->year % 100u);
    }
    *out = '\0';
}

/* smooth thick line, coordinates in quarter pixels */
static void th_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                    int32_t half, uint32_t color, uint8_t *cover,
                    int32_t cw, int32_t ch)
{
    int32_t x, y, vx = x1 - x0, vy = y1 - y0, len2 = vx * vx + vy * vy;
    (void)color;
    for (y = 0; y < ch; ++y)
        for (x = 0; x < cw; ++x) {
            int32_t px = x * 4 + 2 - x0, py = y * 4 + 2 - y0;
            int32_t t = len2 ? (px * vx + py * vy) * 256 / len2 : 0;
            int32_t dx, dy, a;
            if (t < 0) t = 0;
            if (t > 256) t = 256;
            dx = px - vx * t / 256;
            dy = py - vy * t / 256;
            a = (half + 2 - (int32_t)th_isqrt((uint32_t)(dx * dx + dy * dy))) * 64;
            if (a > 255) a = 255;
            /* keep the strongest coverage so joints do not get darker */
            if (a > (int32_t)cover[y * cw + x])
                cover[y * cw + x] = (uint8_t)a;
        }
}

#define TH_DW 32
#define TH_DH 54

/* One large digit (or ':'), drawn from strokes on a 24 x 44 pixel grid. */
static uint32_t th_big_char(uint32_t x, uint32_t y, char c, uint32_t color)
{
    static const char *strokes[10] = {
        "50 B0 G7 Gh Bo 5o 0h 07 50",
        "39 A0 Ao",
        "18 50 B0 G7 GG 0o Go",
        "16 50 B0 F6 FI AO 5O | AO GV Gh Bo 5o 0i",
        "Co C0 0Y GY",
        "F0 20 1N AL GS Gg Bo 5o 0j",
        "D0 64 1H 0U 0g 5o Bo Gh GV BO 5O 0U",
        "00 G0 6o",
        "50 B0 F6 FI BO 5O 1I 16 50 | 5O 0V 0h 5o Bo Gh GV BO",
        "GK BQ 5Q 0J 07 50 B0 G8 GK FX Ak 3o",
    };
    static uint8_t cover[TH_DW * TH_DH];
    const char *p;
    int32_t i, px = 0, py = 0, have = 0;
    uint32_t width = c == ':' ? 18u : TH_DW + 4u;

    if (c == ':') {
        th_round(x + 6u, y + 17u, 7u, 7u, 3u, color, 255u);
        th_round(x + 6u, y + 35u, 7u, 7u, 3u, color, 255u);
        return width;
    }
    if (c < '0' || c > '9')
        return width;
    for (i = 0; i < TH_DW * TH_DH; ++i)
        cover[i] = 0;
    /* each pair is a point: x then y, one character per value ('0' = 0) */
    for (p = strokes[c - '0']; *p; ) {
        int32_t v[2], k;
        if (*p == ' ') { ++p; continue; }
        if (*p == '|') { ++p; have = 0; continue; }
        for (k = 0; k < 2; ++k, ++p)
            v[k] = *p <= '9' ? *p - '0' : *p <= 'Z' ? *p - 'A' + 10 : *p - 'a' + 36;
        /* grid 0..16 wide, 0..50 tall -> quarter pixels */
        v[0] = 16 + v[0] * 6;
        v[1] = 16 + v[1] * 184 / 50;
        if (have)
            th_line(px, py, v[0], v[1], 9, color, cover, TH_DW, TH_DH);
        px = v[0];
        py = v[1];
        have = 1;
    }
    for (i = 0; i < TH_DW * TH_DH; ++i)
        th_blend(x + (uint32_t)(i % TH_DW), y + (uint32_t)(i / TH_DW), color, cover[i]);
    return width;
}

int framebuffer_clock_widget_rect(uint32_t *x, uint32_t *y,
                                  uint32_t *w, uint32_t *h)
{
    if (!g_framebuffer.available || g_framebuffer.width < 800u ||
        g_framebuffer.height < 500u)
        return 0;
    *w = 250u;
    *h = 116u;
    *x = g_framebuffer.width - *w - 16u;
    *y = framebuffer_top_bar_height() + 16u;
    return 1;
}

int framebuffer_visible(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t tx, ty, tw, th;
    if (!framebuffer_target_rect(&tx, &ty, &tw, &th))
        return 1;
    return x < tx + tw && tx < x + w && y < ty + th && ty < y + h;
}

int framebuffer_stats_widget_rect(uint32_t *x, uint32_t *y,
                                  uint32_t *w, uint32_t *h)
{
    uint32_t cx, cy, cw, ch;
    if (!framebuffer_clock_widget_rect(&cx, &cy, &cw, &ch))
        return 0;
    *x = cx;
    *y = cy + ch + 10u;
    *w = cw;
    *h = 138u;
    return 1;
}

/* A round gauge: `percent` of the ring is lit, clockwise from the top. */
static void th_gauge(int32_t cx, int32_t cy, int percent, const char *label,
                     uint32_t lit)
{
    uint32_t white = framebuffer_color(240u, 236u, 255u);
    uint32_t track = framebuffer_color(62u, 40u, 120u);
    char text[8], *p = text;
    int32_t x, y;

    for (y = -30; y <= 30; ++y)
        for (x = -30; x <= 30; ++x) {
            /* distance in quarter pixels; the ring runs from 23 to 29 */
            int32_t d = (int32_t)th_isqrt((uint32_t)(x * x + y * y) * 16u);
            int32_t edge = d - 92 < 116 - d ? d - 92 : 116 - d;
            int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, a, turn;
            if (edge <= -2)
                continue;
            a = (edge + 2) * 64;
            /* angle as 0..800 clockwise from 12 o'clock, 100 per octant */
            turn = ax <= ay ? (ay ? ax * 100 / ay : 0) : 200 - ay * 100 / ax;
            if (x >= 0)
                turn = y < 0 ? turn : 400 - turn;
            else
                turn = y < 0 ? 800 - turn : 400 + turn;
            th_blend((uint32_t)(cx + x), (uint32_t)(cy + y),
                     percent > 0 && turn <= percent * 8 ? lit : track,
                     a > 255 ? 255u : (uint32_t)a);
        }

    if (percent < 0) {
        *p++ = '-';
        *p++ = '-';
    } else {
        if (percent >= 100) *p++ = '1';
        if (percent >= 10) *p++ = (char)('0' + percent / 10 % 10);
        *p++ = (char)('0' + percent % 10);
        *p++ = '%';
    }
    *p = '\0';
    th_text((uint32_t)cx - th_text_width(text, 1) / 2u,
            (uint32_t)cy - UI_FONT_HEIGHT / 2u, text, 1, white);
    th_text((uint32_t)cx - th_text_width(label, 0) / 2u, (uint32_t)cy + 34u,
            label, 0, framebuffer_color(190u, 180u, 230u));
}

static void th_stats_widget(void)
{
    const sysstat_t *s = sysstat_get();
    uint32_t x, y, w, h, i, j;

    if (!framebuffer_stats_widget_rect(&x, &y, &w, &h) ||
        !framebuffer_visible(x, y, w, h))
        return;
    th_panel(x, y, w, h, 16u);
    th_gauge((int32_t)x + 46, (int32_t)y + 40, s->cpu, "CPU",
             framebuffer_color(150u, 90u, 255u));
    th_gauge((int32_t)x + 125, (int32_t)y + 40, s->ram, "RAM",
             framebuffer_color(40u, 200u, 225u));
    th_gauge((int32_t)x + 204, (int32_t)y + 40, s->disk,
             s->disk_in_ram ? "Disk (RAM)" : "Disk",
             framebuffer_color(100u, 120u, 255u));

    /* the CPU history, one step of 4 pixels per second */
    for (i = 0u; i + 1u < SYSSTAT_HISTORY; ++i) {
        int32_t a = (int32_t)s->history[i] * 22 / 100;
        int32_t b = (int32_t)s->history[i + 1u] * 22 / 100;
        for (j = 0u; j < 4u; ++j) {
            int32_t v = a + (b - a) * (int32_t)j / 4;
            uint32_t px = x + 29u + i * 4u + j, py = y + h - 8u - (uint32_t)v;
            th_blend(px, py, framebuffer_color(180u, 120u, 255u), 255u);
            th_blend(px, py - 1u, framebuffer_color(180u, 120u, 255u), 110u);
        }
    }
}

static void th_clock_widget(const rtc_time_t *t)
{
    uint32_t x, y, w, h, cx, i, j;
    uint32_t white = framebuffer_color(240u, 236u, 255u);
    char text[24];
    char *p;

    if (!framebuffer_clock_widget_rect(&x, &y, &w, &h) ||
        !framebuffer_visible(x, y, w, h))
        return;
    th_panel(x, y, w, h, 16u);

    /* the violet arcs in the lower right corner */
    for (j = h / 2u; j < h - 2u; ++j)
        for (i = w / 2u; i < w - 2u; ++i) {
            int32_t dx = (int32_t)i - (int32_t)w, dy = (int32_t)j - (int32_t)(h + 34u);
            int32_t d = (int32_t)th_isqrt((uint32_t)(dx * dx + dy * dy * 2));
            if (d > 84 && d < 98)
                th_blend(x + i, y + j, framebuffer_color(150u, 80u, 255u), 200u);
            else if (d > 108 && d < 112)
                th_blend(x + i, y + j, framebuffer_color(190u, 130u, 255u), 150u);
        }

    p = th_put2(text, (uint32_t)settings_hour(t->hour));
    *p++ = ':';
    p = th_put2(p, t->minute);
    *p = '\0';
    cx = x + 18u;
    for (i = 0u; text[i]; ++i)
        cx += th_big_char(cx, y + 14u, text[i], white);

    th_date_text(t, 1, text);
    th_text(x + 20u, y + h - 30u, text, 0, white);
    if (g_settings.hour12)
        th_text(cx + 8u, y + 20u, t->hour < 12 ? "AM" : "PM", 1, white);
}

/* Top bar and floating dock. */
int framebuffer_notify_card_rect(uint32_t *x, uint32_t *y,
                                 uint32_t *w, uint32_t *h)
{
    uint32_t sx, sy, sw, sh;
    if (!g_settings.show_card)
        return 0;
    if (!framebuffer_stats_widget_rect(&sx, &sy, &sw, &sh))
        return 0;
    *x = sx;
    *y = sy + sh + 10u;
    *w = sw;
    *h = 40u + NOTIFY_CARD * 46u;
    return 1;
}

int framebuffer_notify_toast_rect(uint32_t *x, uint32_t *y,
                                  uint32_t *w, uint32_t *h)
{
    if (!g_framebuffer.available || g_framebuffer.width < 640u ||
        g_framebuffer.height < 400u)
        return 0;
    *w = 290u;
    *h = 60u;
    *x = g_framebuffer.width - *w - 12u;
    *y = g_framebuffer.height - 154u;
    return 1;
}

/* text cut short with ".." when it is wider than `max` */
static void th_text_fit(uint32_t x, uint32_t y, const char *text, int bold,
                        uint32_t max, uint32_t color)
{
    char cut[52];
    uint32_t n = 0u;

    while (text[n] && n + 3u < sizeof(cut)) {
        cut[n] = text[n];
        ++n;
    }
    cut[n] = '\0';
    if (th_text_width(cut, bold) > max) {
        while (n) {
            cut[n - 1u] = '.';
            cut[n] = '.';
            cut[n + 1u] = '\0';
            if (th_text_width(cut, bold) <= max)
                break;
            --n;
        }
    }
    th_text(x, y, cut, bold, color);
}

/* icon, title, message and time of one notification, in a `w` wide row */
static void th_notification(uint32_t x, uint32_t y, uint32_t w,
                            const notification_t *n)
{
    uint32_t white = framebuffer_color(240u, 236u, 255u);
    uint32_t faded = framebuffer_color(168u, 156u, 210u);
    char when[6];

    when[0] = (char)('0' + settings_hour(n->hour) / 10);
    when[1] = (char)('0' + settings_hour(n->hour) % 10);
    when[2] = ':';
    when[3] = (char)('0' + n->minute / 10u % 10u);
    when[4] = (char)('0' + n->minute % 10u);
    when[5] = '\0';
    if (!icon_draw_named(n->icon, x + 12u, y + 8u, 28u, 28u))
        th_round(x + 12u, y + 8u, 28u, 28u, 8u,
                 framebuffer_color(150u, 90u, 255u), 255u);
    th_text_fit(x + 50u, y + 4u, n->title, 1, w - 114u, white);
    th_text(x + w - 14u - th_text_width(when, 0), y + 4u, when, 0, faded);
    th_text_fit(x + 50u, y + 24u, n->body, 0, w - 64u, faded);
}

void framebuffer_draw_notify_card(void)
{
    uint32_t x, y, w, h, i, count = notify_count();
    uint32_t white = framebuffer_color(240u, 236u, 255u);
    uint32_t faded = framebuffer_color(168u, 156u, 210u);
    uint32_t accent = framebuffer_color(190u, 150u, 255u);

    if (!framebuffer_notify_card_rect(&x, &y, &w, &h))
        return;
    if (count > NOTIFY_CARD)
        count = NOTIFY_CARD;
    /* only as tall as what it holds */
    h = 40u + (count ? count : 1u) * 46u;
    if (!framebuffer_visible(x, y, w, h))
        return;
    th_panel(x, y, w, h, 16u);
    th_text(x + 14u, y + 10u, "Notifications", 1, white);
    if (!count) {
        th_text(x + 14u, y + 50u, "No notifications", 0, faded);
        return;
    }
    th_text(x + w - 14u - th_text_width("Clear", 0), y + 10u, "Clear", 0,
            accent);
    for (i = 0u; i < count; ++i) {
        th_round(x + 12u, y + 34u + i * 46u, w - 24u, 1u, 0u, accent, 70u);
        th_notification(x, y + 38u + i * 46u, w, notify_get(i));
    }
}

/* The list behind the bell: `rows` notifications starting at `first`. */
void framebuffer_draw_notify_center(uint32_t x, uint32_t y, uint32_t w,
                                    uint32_t h, uint32_t first, uint32_t rows)
{
    uint32_t i, count = notify_count();
    uint32_t white = framebuffer_color(240u, 236u, 255u);
    uint32_t faded = framebuffer_color(168u, 156u, 210u);
    uint32_t accent = framebuffer_color(190u, 150u, 255u);

    if (!framebuffer_visible(x, y, w, h))
        return;
    th_round(x, y, w, h, 16u, framebuffer_color(180u, 120u, 255u), 255u);
    th_round(x + 1u, y + 1u, w - 2u, h - 2u, 15u,
             framebuffer_color(22u, 13u, 50u), 255u);
    th_text(x + 14u, y + 10u, "All notifications", 1, white);
    if (!count) {
        th_text(x + 14u, y + 50u, "No notifications", 0, faded);
        return;
    }
    th_text(x + w - 14u - th_text_width("Clear all", 0), y + 10u, "Clear all",
            0, accent);
    for (i = 0u; i < rows && first + i < count; ++i) {
        th_round(x + 12u, y + 34u + i * 46u, w - 24u, 1u, 0u, accent, 70u);
        th_notification(x, y + 38u + i * 46u, w, notify_get(first + i));
    }
    if (count > rows) {
        uint32_t track = rows * 46u - 8u;
        uint32_t thumb = track * rows / count;
        if (thumb < 16u)
            thumb = 16u;
        th_round(x + w - 8u,
                 y + 40u + (track - thumb) * first / (count - rows),
                 4u, thumb, 2u, accent, 200u);
        th_text(x + 14u, y + h - 24u, "Scroll with the wheel or arrows", 0,
                faded);
    }
}

/* bell on the top bar, with a dot while there is something unread */
static void th_bell(int32_t cx, int32_t cy, uint32_t color)
{
    int32_t x, y;

    for (y = -9; y <= 9; ++y)
        for (x = -9; x <= 9; ++x) {
            int dome = y <= -2 && x * x + (y + 2) * (y + 2) <= 36;
            int body = y > -2 && y <= 3 && x >= -6 && x <= 6;
            int rim = y > 3 && y <= 5 && x >= -8 && x <= 8;
            int clapper = y >= 7 && x * x + (y - 6) * (y - 6) <= 8;
            if (dome || body || rim || clapper)
                th_blend((uint32_t)(cx + x), (uint32_t)(cy + y), color, 255u);
        }
    if (notify_unread())
        th_round((uint32_t)(cx + 3), (uint32_t)(cy - 11), 9u, 9u, 4u,
                 framebuffer_color(255u, 80u, 110u), 255u);
}

void framebuffer_draw_notify_toast(uint32_t slide)
{
    uint32_t x, y, w, h;
    const notification_t *n = notify_get(0u);

    if (!n || !framebuffer_notify_toast_rect(&x, &y, &w, &h) ||
        !framebuffer_visible(x, y, w, h) || slide >= w)
        return;
    x += slide;
    th_round(x, y, w, h, 14u, framebuffer_color(180u, 120u, 255u), 255u);
    th_round(x + 1u, y + 1u, w - 2u, h - 2u, 13u,
             framebuffer_color(34u, 20u, 72u), 248u);
    th_notification(x, y + 7u, w, n);
}

uint32_t framebuffer_tab_width(const char *name)
{
    return 40u + th_text_width(name, 0) + 8u;
}

void framebuffer_draw_tab(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                          const char *icon, const char *name,
                          int focused, int minimized)
{
    uint32_t white = framebuffer_color(240u, 236u, 255u);
    uint32_t faded = framebuffer_color(150u, 140u, 190u);
    uint32_t accent = framebuffer_color(180u, 120u, 255u);
    int named = w >= framebuffer_tab_width(name);
    uint32_t ix = named ? x + 10u : x + (w - 20u) / 2u;

    if (!framebuffer_visible(x, y, w, h))
        return;
    if (focused)
        th_round(x, y, w, h, 9u, framebuffer_color(104u, 52u, 220u), 235u);
    else
        th_round(x, y, w, h, 9u, framebuffer_color(46u, 28u, 92u),
                 minimized ? 110u : 200u);
    if (!icon_draw_named(icon, ix, y + (h - 20u) / 2u, 20u, 20u))
        th_round(ix, y + (h - 20u) / 2u, 20u, 20u, 5u, accent, 255u);
    if (named)
        th_text(x + 36u, y + (h - UI_FONT_HEIGHT) / 2u, name, 0,
                minimized ? faded : white);
    /* a line under the focused window, a short dash under a minimized one */
    if (focused)
        th_round(x + 10u, y + h - 3u, w - 20u, 2u, 1u, white, 230u);
    else if (minimized)
        th_round(x + w / 2u - 5u, y + h - 3u, 10u, 2u, 1u, faded, 255u);
}

void framebuffer_draw_desktop_shell(void)
{
    uint32_t width, height, bar_h, i;
    uint32_t dx, dy, dw, dh, tile, gap, fx;
    uint32_t white, violet;
    static const char *dock_icon_names[] = {
        "files", "terminal", "notes", "images", "calculator", "docs", "clock"
    };

    if (!g_framebuffer.available)
        return;

    width = g_framebuffer.width;
    height = g_framebuffer.height;
    if (width < 160u || height < 100u)
        return;

    bar_h = framebuffer_top_bar_height();
    white = framebuffer_color(232u, 228u, 252u);
    violet = framebuffer_color(132u, 80u, 255u);

    th_round(0u, 0u, width, bar_h, 0u, framebuffer_color(10u, 5u, 28u), 215u);
    for (i = 0u; i < width; ++i)
        th_blend(i, bar_h - 1u, violet, 120u);
    if (!icon_draw_named("launcher", 14u, (bar_h - 30u) / 2u, 30u, 30u))
        th_logo(27u, bar_h / 2u, bar_h / 4u);
    th_text(52u, (bar_h - UI_FONT_HEIGHT) / 2u, "NebulaOS", 1, white);


    {
        rtc_time_t now;
        char text[24];
        char *p;
        uint32_t tw;

        rtc_read(&now);
        th_date_text(&now, 0, text);
        for (p = text; *p; ++p)
            ;
        p = th_put(p, "   ");
        p = th_put2(p, (uint32_t)settings_hour(now.hour));
        *p++ = ':';
        p = th_put2(p, now.minute);
        if (g_settings.hour12)
            p = th_put(p, now.hour < 12 ? " AM" : " PM");
        *p = '\0';
        tw = th_text_width(text, 1);
        th_text(width > tw + 84u ? width - tw - 84u : 4u,
                (bar_h - UI_FONT_HEIGHT) / 2u, text, 1, white);
        if (g_settings.show_clock)
            th_clock_widget(&now);
        if (g_settings.show_stats)
            th_stats_widget();
    }

    th_bell((int32_t)width - 60, (int32_t)bar_h / 2, white);

    /* power button, top right: a ring with a gap and a bar through it */
    {
        int32_t cx = (int32_t)width - 24, cy = (int32_t)bar_h / 2, gx, gy;
        for (gy = -10; gy <= 10; ++gy)
            for (gx = -10; gx <= 10; ++gx) {
                int32_t d = (int32_t)th_isqrt((uint32_t)(gx * gx + gy * gy) * 16u);
                int32_t off = d > 31 ? d - 31 : 31 - d;      /* quarter pixels */
                int32_t a = (6 - off) * 64;
                if (gy < 0 && gx > -5 && gx < 5) a = 0;
                if ((gx == 0 || gx == -1) && gy >= -10 && gy <= -1) a = 255;
                if (a > 0)
                    th_blend((uint32_t)(cx + gx), (uint32_t)(cy + gy), white,
                             a > 255 ? 255u : (uint32_t)a);
            }
    }

    /* "System Ready", bottom right */
    if (width >= 900u || (width >= 800u && width - 146u > (width + 528u) / 2u)) {
        uint32_t px = width - 146u, py = height - 46u;
        th_panel(px, py, 134u, 32u, 16u);
        th_round(px + 14u, py + 12u, 9u, 9u, 4u, framebuffer_color(60u, 220u, 130u), 255u);
        th_text(px + 30u, py + (32u - UI_FONT_HEIGHT) / 2u, "System Ready", 0, white);
    }

    th_dock_layout(&dx, &dy, &dw, &dh, &tile, &gap, &fx);
    if (!framebuffer_visible(0u, dy, width, height - dy))
        return;                         /* the dock is last */
    th_panel(dx, dy, dw, dh, 20u);
    th_round(dx + 24u, dy + dh - 2u, dw - 48u, 3u, 1u,
             framebuffer_color(210u, 170u, 255u), 255u);
    {
        /* the glow the dock stands on, brightest at its lower edge */
        int32_t mid = (int32_t)(dx + dw / 2u), half = (int32_t)(dw / 2u) + 24;
        int32_t line = (int32_t)(dy + dh) - 1, gx, gy;
        uint32_t violet = framebuffer_color(170u, 90u, 255u);

        for (gy = line - 6; gy < (int32_t)height; ++gy) {
            int32_t dist = gy > line ? gy - line : line - gy;
            uint32_t row = dist < 9 ? (uint32_t)((9 - dist) * (9 - dist)) : 0u;
            if (!row || !framebuffer_visible(0u, (uint32_t)gy, width, 1u))
                continue;
            for (gx = -half + 1; gx < half; ++gx) {
                uint32_t fall = 256u - (uint32_t)(gx * gx) * 256u /
                                (uint32_t)(half * half);
                th_blend((uint32_t)(mid + gx), (uint32_t)gy, violet,
                         row * 190u / 81u * fall / 256u);
            }
        }
        /* separator between the launcher and the apps */
        for (gy = (int32_t)dy + 14; gy < (int32_t)(dy + dh) - 14; ++gy)
            th_blend(fx + tile + (gap + DOCK_SEP) / 2u, (uint32_t)gy, white, 80u);
    }

    for (i = 0u; i < 8u; ++i) {
        /* slot 0 is the start menu button, the apps follow it */
        uint32_t bx = th_slot_x(fx, tile, gap, i);
        uint32_t ty = dy + (dh - tile) / 2u - 1u;
        uint32_t size = tile;

        if ((int)i == g_dock_hover) {       /* grow upwards, bottom fixed */
            size = tile + 12u;
            bx -= 6u;
            ty -= 12u;
        }
        if (i == 0u) {
            if (!icon_draw_named("launcher", bx + 1u, ty + 1u,
                                 size - 2u, size - 2u))
                th_icon(0u, bx + 4u, ty + 4u, size - 8u);
        } else if (!icon_draw_named(dock_icon_names[i - 1u], bx + 1u, ty + 1u,
                                    size - 2u, size - 2u)) {
            /* no bitmap for this one: size plus the icon drawn in code */
            th_round(bx, ty, size, size, 10u, framebuffer_color(58u, 34u, 120u), 120u);
            if (i < 5u)
                th_icon(i, bx + 4u, ty + 4u, size - 8u);
            else
                framebuffer_draw_text(bx + size / 2u - 5u, ty + size / 2u - 7u,
                                      i == 5u ? "=" : i == 6u ? "D" : "K", 2u, white);
        }
    }
}

uint32_t framebuffer_top_bar_height(void)
{
    uint32_t bar_h;
    if (!g_framebuffer.available)
        return 0u;
    bar_h = g_framebuffer.height / 18u;
    if (bar_h < 30u) bar_h = 30u;
    if (bar_h > 50u) bar_h = 50u;
    return bar_h;
}

/* y of the top edge of the dock, so maximized windows can leave it free */
uint32_t framebuffer_dock_top(void)
{
    uint32_t dock_h, bar_h;
    if (!g_framebuffer.available || g_framebuffer.height < 100u)
        return 0u;
    bar_h = framebuffer_top_bar_height();
    dock_h = g_framebuffer.height / 11u;
    if (dock_h < 44u) dock_h = 44u;
    if (dock_h > 76u) dock_h = 76u;
    if (dock_h > g_framebuffer.height - bar_h - 8u)
        dock_h = g_framebuffer.height - bar_h - 8u;
    return g_framebuffer.height - dock_h - 8u;
}

int framebuffer_dock_slot_at(uint32_t px, uint32_t py)
{
    uint32_t dx, dy, dw, dh, tile, gap, fx, ty, i;

    if (!g_framebuffer.available || g_framebuffer.width < 160u ||
        g_framebuffer.height < 100u)
        return -1;
    th_dock_layout(&dx, &dy, &dw, &dh, &tile, &gap, &fx);
    ty = dy + (dh - tile) / 2u - 1u;
    if (py < ty || py >= ty + tile)
        return -1;
    for (i = 0u; i < 8u; ++i) {
        uint32_t bx = th_slot_x(fx, tile, gap, i);
        if (px >= bx && px < bx + tile)
            return (int)i;
    }
    return -1;
}

int framebuffer_dock_hit_test(uint32_t px, uint32_t py, uint32_t *item_index)
{
    int slot = framebuffer_dock_slot_at(px, py);

    if (slot < 0)
        return 0;
    if (item_index)
        *item_index = slot == 0 ? FRAMEBUFFER_DOCK_MENU : (uint32_t)slot - 1u;
    return 1;
}

int framebuffer_dock_set_hover(int slot)
{
    if (slot == g_dock_hover)
        return 0;
    g_dock_hover = slot;
    return 1;
}

void framebuffer_dock_area(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h)
{
    uint32_t dx, dy, dw, dh, tile, gap, fx;

    th_dock_layout(&dx, &dy, &dw, &dh, &tile, &gap, &fx);
    *x = dx > 30u ? dx - 30u : 0u;
    *y = dy - 16u;
    *w = dw + 60u;
    *h = g_framebuffer.height - *y;
}
