#include "../include/framebuffer.h"
#include "../include/multiboot.h"
#include "../include/serial.h"
#include "../include/string.h"
#include "../include/icon_loader.h"

typedef struct {
    int available;
    uint32_t address;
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
        char character = *text;
        uint32_t glyph_index;
        const uint8_t *columns = 0;
        uint32_t column, row;

        /* The compact built-in bitmap font stores capital letters only.
         * Map lowercase ASCII to those glyphs so API labels remain legible. */
        if (character >= 'a' && character <= 'z')
            character = (char)(character - 'a' + 'A');

        for (glyph_index = 0;
             glyph_index < sizeof(g_desktop_font) / sizeof(g_desktop_font[0]);
             ++glyph_index) {
            if (g_desktop_font[glyph_index].character == character) {
                columns = g_desktop_font[glyph_index].columns;
                break;
            }
        }

        if (character != ' ' && columns) {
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

static void framebuffer_draw_outline(uint32_t x, uint32_t y,
                                     uint32_t width, uint32_t height,
                                     uint32_t color)
{
    if (width < 2u || height < 2u)
        return;
    framebuffer_fill_rect(x, y, width, 1u, color);
    framebuffer_fill_rect(x, y + height - 1u, width, 1u, color);
    framebuffer_fill_rect(x, y, 1u, height, color);
    framebuffer_fill_rect(x + width - 1u, y, 1u, height, color);
}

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

    framebuffer_draw_background();
    framebuffer_draw_desktop_shell();
    return 0;
}

int framebuffer_is_available(void)
{
    return g_framebuffer.available;
}

uint32_t framebuffer_get_address(void)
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
    uint32_t address = g_framebuffer.address +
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
        { 49, 18 }, { 61, 31 }, { 68, 68 }, { 79, 12 }, { 86, 46 },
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

    center_x = width * 67u / 100u;
    center_y = height * 55u / 100u;
    radius = height / 4u;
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

/* Static NebulaOS wallpaper: a dark space gradient, distant stars, and a
 * shaded planet. All geometry is derived from the active GRUB framebuffer. */
void framebuffer_draw_background(void)
{
    uint32_t x, y;
    uint32_t width, height;
    uint32_t planet_x, planet_y, planet_r;
    uint32_t glow_a_x, glow_a_y, glow_b_x, glow_b_y;
    uint32_t max_glow_distance;

    if (!g_framebuffer.available)
        return;

    width = g_framebuffer.width;
    height = g_framebuffer.height;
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

    /* With a render target only its rectangle is computed, so repainting a
     * small area of the wallpaper is cheap. Every pixel is a pure function of
     * (x, y), so a partial paint matches the full paint exactly. */
    {
        uint32_t x0 = 0u, y0 = 0u, x1 = width, y1 = height;
        uint32_t radius_sq = planet_r * planet_r;
        if (g_target) {
            x0 = g_target_x;
            y0 = g_target_y;
            x1 = g_target_x + g_target_w < width ? g_target_x + g_target_w : width;
            y1 = g_target_y + g_target_h < height ? g_target_y + g_target_h : height;
        }
        for (y = y0; y < y1; ++y) {
            uint32_t dy_a = y > glow_a_y ? y - glow_a_y : glow_a_y - y;
            uint32_t dy_b = y > glow_b_y ? y - glow_b_y : glow_b_y - y;
            uint32_t half_a = dy_a / 2u;
            uint32_t half_b = dy_b / 2u;
            uint32_t green_row = 8u + (y * 5u) / height;
            uint32_t blue_row = 24u + ((height - y) * 18u) / height;
            uint32_t planet_dy = y > planet_y ? y - planet_y : planet_y - y;
            for (x = x0; x < x1; ++x) {
                uint32_t dx_a = x > glow_a_x ? x - glow_a_x : glow_a_x - x;
                uint32_t dx_b = x > glow_b_x ? x - glow_b_x : glow_b_x - x;
                uint32_t dist_a = dx_a + half_a;
                uint32_t dist_b = dx_b + half_b;
                uint32_t glow_a = dist_a < max_glow_distance
                    ? ((max_glow_distance - dist_a) * 30u) / max_glow_distance : 0u;
                uint32_t glow_b = dist_b < max_glow_distance
                    ? ((max_glow_distance - dist_b) * 24u) / max_glow_distance : 0u;
                uint8_t red = (uint8_t)(5u + (x * 7u) / width + glow_b);
                uint8_t green = (uint8_t)(green_row + glow_a / 2u);
                uint8_t blue = (uint8_t)(blue_row + glow_a + glow_b / 2u);
                uint32_t planet_dx = x > planet_x ? x - planet_x : planet_x - x;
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

                framebuffer_put_pixel(x, y, framebuffer_color(red, green, blue));
            }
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
            framebuffer_put_pixel(sx, sy, framebuffer_color(150u, 205u, 255u));
            if (sx + 1u < width)
                framebuffer_put_pixel(sx + 1u, sy, framebuffer_color(62u, 101u, 153u));
        }
    }
}

/* First static desktop layer: a branded top bar and a simple bottom dock. */
void framebuffer_draw_desktop_shell(void)
{
    uint32_t width, height, bar_h, dock_h, dock_w, dock_x, dock_y, status_w;
    uint32_t scale, tile, gap, i;
    uint32_t panel, border, cyan, magenta, white, muted;
    static const char dock_marks[] = { 'H', 'F', 'T', 'N', 'S', 'P' };
    static const char *dock_icon_names[] = {
        "home", "files", "terminal", "notes", "settings", "power"
    };
    static const uint32_t dock_colors_rgb[][3] = {
        { 45u, 218u, 255u }, { 221u, 75u, 245u }, { 89u, 168u, 255u },
        { 255u, 196u, 61u }, { 73u, 230u, 188u }, { 255u, 122u, 203u }
    };

    if (!g_framebuffer.available)
        return;

    width = g_framebuffer.width;
    height = g_framebuffer.height;
    if (width < 160u || height < 100u)
        return;

    scale = (height >= 600u && width >= 600u) ? 2u : 1u;
    bar_h = height / 18u;
    if (bar_h < 30u) bar_h = 30u;
    if (bar_h > 50u) bar_h = 50u;
    dock_h = height / 11u;
    if (dock_h < 44u) dock_h = 44u;
    if (dock_h > 76u) dock_h = 76u;

    panel = framebuffer_color(10u, 15u, 30u);
    border = framebuffer_color(82u, 105u, 142u);
    cyan = framebuffer_color(45u, 218u, 255u);
    magenta = framebuffer_color(221u, 75u, 245u);
    white = framebuffer_color(232u, 239u, 252u);
    muted = framebuffer_color(143u, 158u, 184u);

    framebuffer_fill_rect(0u, 0u, width, bar_h, panel);
    framebuffer_fill_rect(0u, bar_h - 3u, width / 2u, 3u, cyan);
    framebuffer_fill_rect(width / 2u, bar_h - 3u, width - width / 2u, 3u, magenta);

    /* Compact Nebula mark and name. */
    {
        uint32_t logo_size = bar_h - 12u;
        uint32_t logo_x = 10u;
        uint32_t logo_y = (bar_h - logo_size) / 2u - 1u;
        framebuffer_fill_rect(logo_x, logo_y, logo_size, logo_size,
                              framebuffer_color(16u, 32u, 55u));
        framebuffer_draw_outline(logo_x, logo_y, logo_size, logo_size, cyan);
        framebuffer_draw_text(logo_x + (logo_size - 5u * scale) / 2u,
                              logo_y + (logo_size - 7u * scale) / 2u,
                              "N", scale, white);
        framebuffer_draw_text(logo_x + logo_size + 9u, (bar_h - 7u * scale) / 2u,
                              "NEBULA OS", scale, white);
    }

    /* Centered current workspace indicator. */
    {
        const char *workspace = "WORKSPACE 1";
        uint32_t text_w = 11u * 6u * scale;
        uint32_t box_w = text_w + 22u;
        uint32_t box_h = bar_h - 12u;
        uint32_t box_x = width > box_w ? (width - box_w) / 2u : 0u;
        uint32_t box_y = (bar_h - box_h) / 2u - 1u;
        framebuffer_fill_rect(box_x, box_y, box_w, box_h,
                              framebuffer_color(15u, 30u, 47u));
        framebuffer_draw_outline(box_x, box_y, box_w, box_h, border);
        framebuffer_fill_rect(box_x + 1u, box_y + 2u, 2u, box_h - 4u, cyan);
        framebuffer_draw_text(box_x + 11u, (bar_h - 7u * scale) / 2u,
                              workspace, scale, white);
    }

    /* The status sits at the right edge and remains static for this stage. */
    status_w = 12u * 6u * scale + 8u;
    framebuffer_draw_text(width > status_w ? width - status_w : 4u,
                          (bar_h - 7u * scale) / 2u,
                          "SYSTEM READY", scale, muted);

    /* Floating, centered dock. Embedded BMP icons override the letter fallback. */
    dock_w = width * 58u / 100u;
    if (dock_w > 620u) dock_w = 620u;
    if (dock_w > width - 20u) dock_w = width - 20u;
    if (dock_w < 180u) dock_w = width - 20u;
    dock_h = dock_h < height - bar_h - 8u ? dock_h : height - bar_h - 8u;
    dock_x = (width - dock_w) / 2u;
    dock_y = height - dock_h - 8u;
    framebuffer_fill_rect(dock_x, dock_y, dock_w, dock_h, panel);
    framebuffer_draw_outline(dock_x, dock_y, dock_w, dock_h, border);
    framebuffer_fill_rect(dock_x + 2u, dock_y + 1u, dock_w / 2u - 2u,
                          2u, cyan);
    framebuffer_fill_rect(dock_x + dock_w / 2u, dock_y + 1u,
                          dock_w / 2u - 2u, 2u, magenta);

    tile = dock_h > 55u ? 34u : 26u;
    gap = 14u;
    if (6u * tile + 5u * gap > dock_w - 20u) {
        gap = 2u;
        if (6u * tile + 5u * gap > dock_w - 20u)
            tile = (dock_w - 28u) / 6u;
    }
    {
        uint32_t group_w = 6u * tile + 5u * gap;
        uint32_t x = dock_x + (dock_w - group_w) / 2u;
        uint32_t y = dock_y + (dock_h - tile) / 2u - 1u;
        for (i = 0; i < 6u; ++i) {
            uint32_t accent = framebuffer_color((uint8_t)dock_colors_rgb[i][0],
                                                (uint8_t)dock_colors_rgb[i][1],
                                                (uint8_t)dock_colors_rgb[i][2]);
            uint32_t bx = x + i * (tile + gap);
            char mark[2] = { dock_marks[i], '\0' };
            framebuffer_fill_rect(bx, y, tile, tile,
                                  framebuffer_color(23u, 34u, 54u));
            framebuffer_draw_outline(bx, y, tile, tile, border);
            if (!icon_draw_named(dock_icon_names[i], bx + 4u, y + 4u,
                                 tile - 8u, tile - 8u))
                framebuffer_draw_text(bx + (tile - 5u * scale) / 2u,
                                      y + (tile - 7u * scale) / 2u,
                                      mark, scale, accent);
            framebuffer_fill_rect(bx + tile / 2u - 2u, dock_y + dock_h - 6u,
                                  4u, 2u, accent);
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

int framebuffer_dock_hit_test(uint32_t px, uint32_t py, uint32_t *item_index)
{
    uint32_t width, height, bar_h, dock_h, dock_w, dock_x, dock_y, tile, gap;
    uint32_t available_h, group_w, group_x, tile_y, index;

    if (!g_framebuffer.available)
        return 0;

    width = g_framebuffer.width;
    height = g_framebuffer.height;
    if (width < 160u || height < 100u)
        return 0;

    dock_h = height / 11u;
    if (dock_h < 44u) dock_h = 44u;
    if (dock_h > 76u) dock_h = 76u;
    bar_h = height / 18u;
    if (bar_h < 30u) bar_h = 30u;
    if (bar_h > 50u) bar_h = 50u;
    available_h = height - bar_h - 8u;
    if (dock_h > available_h) dock_h = available_h;

    dock_w = width * 58u / 100u;
    if (dock_w > 620u) dock_w = 620u;
    if (dock_w > width - 20u) dock_w = width - 20u;
    if (dock_w < 180u) dock_w = width - 20u;
    dock_x = (width - dock_w) / 2u;
    dock_y = height - dock_h - 8u;

    tile = dock_h > 55u ? 34u : 26u;
    gap = 14u;
    if (6u * tile + 5u * gap > dock_w - 20u) {
        gap = 2u;
        if (6u * tile + 5u * gap > dock_w - 20u)
            tile = (dock_w - 28u) / 6u;
    }
    group_w = 6u * tile + 5u * gap;
    group_x = dock_x + (dock_w - group_w) / 2u;
    tile_y = dock_y + (dock_h - tile) / 2u - 1u;

    if (py < tile_y || py >= tile_y + tile || px < group_x)
        return 0;
    index = (px - group_x) / (tile + gap);
    if (index >= 6u || (px - group_x) % (tile + gap) >= tile)
        return 0;
    if (item_index)
        *item_index = index;
    return 1;
}
