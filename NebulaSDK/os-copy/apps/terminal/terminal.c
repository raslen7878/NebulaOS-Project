/* NebulaOS graphical terminal: UI, input line, scrollback and command bridge. */

#include "terminal.h"
#include "../../include/framebuffer.h"
#include "../../include/shell.h"
#include "../../include/string.h"
#include "../../include/ui_font.h"
#include "../../include/vgacon.h"
#include "../../include/desktop.h"
#include "../../include/fs.h"

#define TERM_INPUT_MAX  SHELL_MAX_CMD_LEN
#define TERM_OUTPUT_MAX 16384u
#define TERM_CAPTURE_MAX 8192
#define TERM_HISTORY_MAX 16u

#define TERM_BG       framebuffer_rgb(5u, 7u, 13u)
#define TERM_PANEL    framebuffer_rgb(10u, 13u, 22u)
#define TERM_TITLE    framebuffer_rgb(15u, 18u, 30u)
#define TERM_LINE     framebuffer_rgb(38u, 50u, 70u)
#define TERM_TEXT     framebuffer_rgb(222u, 232u, 246u)
#define TERM_MUTED    framebuffer_rgb(118u, 137u, 163u)
#define TERM_CYAN     framebuffer_rgb(48u, 221u, 245u)
#define TERM_MAGENTA  framebuffer_rgb(229u, 70u, 218u)
#define TERM_GREEN    framebuffer_rgb(98u, 226u, 171u)
#define TERM_INPUT_BG framebuffer_rgb(12u, 17u, 34u)
#define TERM_DIM      framebuffer_rgb(74u, 86u, 116u)

static int g_open;
static int g_has_origin, g_has_size, g_focused = 1;
static uint32_t g_origin_x, g_origin_y, g_size_w, g_size_h;
static uint32_t g_frame;      /* يزيد كل 100ms */
static uint32_t g_last_ms;
static uint32_t g_cur_x, g_cur_y, g_win_x, g_win_y, g_win_w, g_win_h;
static uint32_t g_box_x, g_box_y, g_box_w;      /* الـ input bar */
static uint32_t g_scroll;     /* قداش من سطر طالعين للفوق (0 = اللخر) */
static char g_input[TERM_INPUT_MAX];
static uint32_t g_input_length;
static char g_output[TERM_OUTPUT_MAX];
static uint32_t g_output_length;
static char g_capture[TERM_CAPTURE_MAX];
static shell_cmd_t g_command;
static char g_history[TERM_HISTORY_MAX][TERM_INPUT_MAX];
static uint32_t g_history_count;
static uint32_t g_history_position;
static uint32_t g_cursor;       /* insert position inside g_input */
static char g_cur_char[2];      /* letter under the cursor, "" at the end */
static uint32_t g_rows_cache, g_rows_width;     /* wrapped rows of g_output */
static int g_rows_valid;

static uint32_t term_glyph_index(char ch)
{
    return ch >= 32 && ch <= 126 ? (uint32_t)(ch - 32) : (uint32_t)('?' - 32);
}

static uint32_t term_char_width(char ch)
{
    return ui_regular_width[term_glyph_index(ch)];
}

static uint32_t term_text_width(const char *text)
{
    uint32_t width = 0u;
    while (text && *text)
        width += term_char_width(*text++);
    return width;
}

/* width of the first `count` characters of `text` */
static uint32_t term_range_width(const char *text, uint32_t count)
{
    uint32_t width = 0u;
    while (count-- && *text)
        width += term_char_width(*text++);
    return width;
}

static void term_draw_pixel(uint32_t x, uint32_t y, uint32_t color, uint32_t alpha)
{
    uint32_t under, result = 0u, shift;
    if (!alpha || x >= framebuffer_get_width() || y >= framebuffer_get_height())
        return;
    if (alpha >= 255u) {
        framebuffer_put_pixel(x, y, color);
        return;
    }
    under = framebuffer_get_pixel(x, y);
    for (shift = 0u; shift < 24u; shift += 8u) {
        uint32_t a = (color >> shift) & 0xFFu;
        uint32_t b = (under >> shift) & 0xFFu;
        result |= ((a * alpha + b * (255u - alpha)) / 255u) << shift;
    }
    framebuffer_put_pixel(x, y, result);
}

static void term_draw_text(uint32_t x, uint32_t y, const char *text,
                           uint32_t max_width, uint32_t color)
{
    uint32_t used = 0u;
    while (text && *text) {
        char ch = *text++;
        uint32_t glyph, gx, gy, width;
        if (ch < 32 || ch > 126)
            ch = '?';
        glyph = term_glyph_index(ch);
        width = ui_regular_width[glyph];
        if (used + width > max_width)
            break;
        for (gy = 0u; gy < UI_FONT_HEIGHT; ++gy) {
            for (gx = 0u; gx < width; ++gx) {
                term_draw_pixel(x + used + gx, y + gy, color,
                    ui_regular_alpha[ui_regular_offset[glyph] + gy * width + gx]);
            }
        }
        used += width;
    }
}

static void term_draw_outline(uint32_t x, uint32_t y, uint32_t w,
                              uint32_t h, uint32_t color)
{
    if (w < 2u || h < 2u)
        return;
    framebuffer_fill_rect(x, y, w, 1u, color);
    framebuffer_fill_rect(x, y + h - 1u, w, 1u, color);
    framebuffer_fill_rect(x, y, 1u, h, color);
    framebuffer_fill_rect(x + w - 1u, y, 1u, h, color);
}

/* t من 0 إلى max: تدرج cyan -> magenta */
static uint32_t term_mix(uint32_t t, uint32_t max)
{
    if (!max) max = 1u;
    if (t > max) t = max;
    return framebuffer_rgb(48u + 181u * t / max,
                           221u - 151u * t / max,
                           245u - 27u * t / max);
}

static void term_gradient_line(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t i;
    for (i = 0u; i < w; i += 8u)
        framebuffer_fill_rect(x + i, y, w - i < 8u ? w - i : 8u, h,
                              term_mix((i + g_frame * 24u) % (2u * w) > w
                                  ? 2u * w - (i + g_frame * 24u) % (2u * w)
                                  : (i + g_frame * 24u) % (2u * w), w));
}

/* خلفية فضاء: تدرج عمودي + نجوم ثابتة (نفس الأماكن في كل رسم) */
static void term_draw_space(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t i, seed = 0x4E42554Cu;
    if (w < 8u || h < 8u)
        return;
    for (i = 0u; i < h; ++i)
        framebuffer_fill_rect(x, y + i, w, 1u,
            framebuffer_rgb(7u + 15u * i / h, 9u, 20u + 18u * i / h));
    for (i = 0u; i < 110u; ++i) {
        uint32_t sx, sy, size;
        seed = seed * 1664525u + 1013904223u;
        sx = (seed >> 8) % (w - 2u);
        seed = seed * 1664525u + 1013904223u;
        sy = (seed >> 8) % (h - 2u);
        size = i % 17u == 0u ? 2u : 1u;
        framebuffer_fill_rect(x + sx, y + sy, size, size,
            size == 2u ? term_mix(sx, w)
            : framebuffer_rgb(80u, 92u, 130u));
    }
}

/* شعار Nebula (pixel art): runs أفقية، اللون RGB444 */
#define LOGO_W 92
#define LOGO_H 68
#define LOGO_RUNS 992
static const uint8_t logo_x[] = {
    74, 74, 75, 27, 28, 30, 38, 39, 42, 26, 27, 30, 32, 33, 34, 37,
    38, 40, 42, 63, 64, 65, 66, 68, 69, 70, 71, 72, 73, 74, 75, 76,
    77, 78, 79, 25, 26, 27, 30, 32, 34, 37, 39, 40, 42, 43, 44, 60,
    61, 62, 63, 65, 66, 67, 68, 70, 71, 73, 78, 79, 80, 81, 25, 26,
    27, 28, 29, 32, 34, 35, 36, 37, 42, 43, 44, 60, 63, 66, 68, 73,
    78, 79, 81, 25, 29, 30, 34, 35, 36, 37, 39, 44, 45, 77, 24, 25,
    26, 27, 28, 29, 31, 32, 35, 36, 37, 41, 42, 43, 44, 45, 47, 75,
    76, 77, 78, 82, 83, 24, 25, 27, 28, 43, 44, 45, 46, 47, 54, 55,
    56, 57, 77, 82, 83, 24, 25, 26, 27, 43, 44, 45, 47, 55, 56, 77,
    78, 82, 24, 25, 27, 28, 29, 45, 46, 47, 49, 50, 77, 78, 83, 84,
    24, 25, 26, 45, 46, 47, 48, 50, 77, 78, 82, 84, 24, 25, 28, 47,
    48, 50, 51, 77, 78, 82, 84, 24, 25, 26, 27, 28, 29, 33, 34, 35,
    36, 38, 41, 43, 44, 45, 47, 48, 50, 51, 77, 78, 82, 84, 27, 28,
    50, 78, 79, 80, 82, 13, 24, 25, 27, 50, 51, 54, 77, 83, 84, 12,
    13, 14, 24, 25, 51, 52, 54, 77, 82, 84, 13, 24, 25, 26, 27, 28,
    29, 34, 41, 42, 51, 52, 54, 76, 77, 82, 27, 77, 78, 80, 81, 24,
    25, 27, 53, 54, 55, 56, 57, 74, 76, 82, 22, 24, 25, 26, 27, 28,
    33, 36, 46, 47, 48, 53, 54, 55, 57, 58, 59, 74, 75, 76, 81, 22,
    24, 25, 27, 54, 55, 57, 59, 74, 80, 81, 26, 27, 28, 74, 75, 77,
    24, 25, 27, 28, 57, 58, 59, 60, 71, 76, 79, 16, 17, 18, 19, 24,
    25, 28, 36, 57, 58, 60, 61, 71, 73, 76, 16, 17, 18, 19, 20, 24,
    25, 26, 27, 28, 57, 58, 60, 61, 62, 71, 74, 75, 76, 78, 25, 26,
    27, 60, 61, 63, 64, 68, 69, 71, 74, 76, 13, 14, 15, 17, 18, 24,
    25, 27, 37, 38, 39, 60, 61, 63, 64, 68, 69, 72, 75, 76, 14, 15,
    24, 25, 26, 37, 38, 39, 40, 41, 60, 61, 62, 63, 64, 68, 69, 70,
    71, 74, 76, 11, 14, 25, 26, 27, 28, 40, 41, 44, 65, 66, 68, 69,
    70, 71, 73, 11, 13, 14, 15, 24, 25, 26, 40, 41, 42, 44, 65, 66,
    69, 70, 72, 73, 10, 11, 12, 13, 14, 15, 24, 25, 27, 40, 41, 44,
    55, 56, 57, 58, 63, 64, 65, 66, 69, 71, 73, 11, 24, 25, 26, 27,
    40, 41, 44, 63, 64, 65, 66, 67, 68, 69, 70, 71, 73, 86, 87, 8,
    11, 12, 24, 25, 26, 43, 44, 46, 47, 60, 61, 63, 65, 66, 68, 70,
    86, 6, 7, 8, 9, 10, 11, 12, 24, 25, 26, 27, 28, 43, 44, 45,
    47, 60, 63, 64, 65, 67, 68, 69, 70, 7, 8, 9, 10, 25, 26, 27,
    28, 45, 46, 47, 58, 60, 61, 64, 66, 8, 9, 10, 24, 25, 26, 27,
    45, 46, 47, 48, 57, 58, 60, 62, 63, 64, 65, 66, 25, 26, 27, 28,
    46, 50, 55, 56, 57, 58, 60, 62, 63, 64, 65, 71, 4, 5, 7, 8,
    9, 24, 25, 26, 27, 28, 46, 47, 48, 50, 54, 55, 56, 58, 60, 63,
    65, 71, 73, 4, 5, 7, 8, 24, 25, 26, 27, 28, 47, 48, 49, 50,
    54, 55, 57, 60, 62, 70, 71, 73, 4, 5, 8, 24, 25, 27, 51, 52,
    54, 55, 57, 60, 62, 71, 73, 26, 27, 52, 53, 54, 55, 56, 57, 58,
    59, 2, 3, 4, 6, 7, 24, 25, 27, 48, 49, 50, 52, 53, 55, 57,
    58, 59, 71, 72, 73, 2, 4, 6, 24, 25, 26, 27, 28, 47, 48, 49,
    52, 54, 56, 71, 73, 2, 4, 6, 24, 25, 26, 45, 46, 47, 48, 52,
    53, 55, 56, 71, 73, 25, 26, 27, 45, 46, 47, 48, 49, 51, 54, 55,
    0, 1, 2, 3, 4, 5, 24, 25, 28, 40, 42, 43, 44, 45, 50, 53,
    71, 72, 73, 0, 1, 4, 5, 24, 25, 26, 27, 28, 40, 41, 45, 46,
    50, 57, 58, 59, 71, 73, 0, 1, 2, 3, 4, 5, 6, 24, 25, 27,
    36, 37, 39, 40, 45, 47, 50, 55, 56, 57, 58, 59, 71, 73, 28, 37,
    38, 39, 41, 42, 47, 48, 50, 55, 57, 58, 59, 0, 3, 5, 32, 36,
    37, 38, 40, 41, 42, 44, 57, 58, 59, 60, 61, 62, 71, 72, 73, 0,
    1, 2, 4, 5, 6, 7, 31, 32, 38, 43, 44, 45, 57, 58, 59, 61,
    62, 71, 73, 0, 1, 2, 4, 5, 7, 8, 26, 27, 29, 30, 31, 32,
    38, 59, 60, 61, 62, 63, 70, 71, 73, 0, 8, 9, 25, 26, 27, 28,
    29, 30, 31, 32, 33, 34, 37, 40, 59, 60, 62, 63, 64, 71, 72, 73,
    63, 64, 2, 3, 4, 5, 11, 12, 13, 21, 22, 26, 31, 35, 37, 61,
    62, 64, 71, 72, 73, 2, 3, 4, 5, 6, 7, 8, 10, 11, 13, 14,
    22, 24, 26, 30, 32, 34, 62, 63, 64, 65, 66, 67, 70, 71, 73, 2,
    3, 4, 5, 6, 8, 11, 12, 13, 14, 15, 16, 17, 20, 27, 28, 29,
    31, 32, 34, 62, 63, 65, 68, 69, 70, 71, 73, 65, 66, 67, 6, 7,
    8, 9, 11, 12, 13, 14, 15, 17, 18, 24, 25, 26, 27, 65, 66, 67,
    68, 70, 71, 72, 73, 8, 9, 10, 11, 14, 17, 18, 19, 21, 22, 23,
    24, 25, 65, 66, 67, 68, 73, 9, 68, 69, 73, 68, 69, 70, 71, 73,
};
static const uint8_t logo_y[] = {
    1, 2, 2, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 6, 6,
    6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
    6, 6, 6, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 8, 8,
    8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8,
    8, 8, 8, 8, 8, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9,
    9, 9, 9, 9, 9, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
    10, 10, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11,
    12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 13, 13, 13, 13,
    13, 13, 13, 13, 13, 13, 13, 14, 14, 14, 14, 14, 14, 14, 14, 14,
    14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 15, 15,
    15, 15, 15, 15, 15, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 17,
    17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 18, 18, 18, 18, 18, 18,
    18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 19, 19, 19, 19, 19, 20,
    20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 21, 21, 21, 21, 21, 21,
    21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 22,
    22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 23, 23, 23, 23, 23, 23,
    24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 25, 25, 25, 25, 25,
    25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 26, 26, 26, 26, 26, 26,
    26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 27, 27,
    27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 28, 28, 28, 28, 28, 28,
    28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 29, 29,
    29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29,
    29, 29, 29, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30,
    30, 30, 30, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31,
    31, 31, 31, 31, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32,
    32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 33, 33, 33, 33, 33,
    33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 34,
    34, 34, 34, 34, 34, 34, 34, 34, 34, 34, 34, 34, 34, 34, 34, 34,
    34, 35, 35, 35, 35, 35, 35, 35, 35, 35, 35, 35, 35, 35, 35, 35,
    35, 35, 35, 35, 35, 35, 35, 35, 35, 36, 36, 36, 36, 36, 36, 36,
    36, 36, 36, 36, 36, 36, 36, 36, 36, 37, 37, 37, 37, 37, 37, 37,
    37, 37, 37, 37, 37, 37, 37, 37, 37, 37, 37, 37, 38, 38, 38, 38,
    38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 39, 39, 39, 39,
    39, 39, 39, 39, 39, 39, 39, 39, 39, 39, 39, 39, 39, 39, 39, 39,
    39, 39, 39, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40,
    40, 40, 40, 40, 40, 40, 40, 40, 41, 41, 41, 41, 41, 41, 41, 41,
    41, 41, 41, 41, 41, 41, 41, 42, 42, 42, 42, 42, 42, 42, 42, 42,
    42, 43, 43, 43, 43, 43, 43, 43, 43, 43, 43, 43, 43, 43, 43, 43,
    43, 43, 43, 43, 43, 44, 44, 44, 44, 44, 44, 44, 44, 44, 44, 44,
    44, 44, 44, 44, 44, 45, 45, 45, 45, 45, 45, 45, 45, 45, 45, 45,
    45, 45, 45, 45, 45, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46,
    47, 47, 47, 47, 47, 47, 47, 47, 47, 47, 47, 47, 47, 47, 47, 47,
    47, 47, 47, 48, 48, 48, 48, 48, 48, 48, 48, 48, 48, 48, 48, 48,
    48, 48, 48, 48, 48, 48, 49, 49, 49, 49, 49, 49, 49, 49, 49, 49,
    49, 49, 49, 49, 49, 49, 49, 49, 49, 49, 49, 49, 49, 49, 50, 50,
    50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 51, 51, 51, 51, 51,
    51, 51, 51, 51, 51, 51, 51, 51, 51, 51, 51, 51, 51, 51, 51, 52,
    52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52,
    52, 52, 52, 53, 53, 53, 53, 53, 53, 53, 53, 53, 53, 53, 53, 53,
    53, 53, 53, 53, 53, 53, 53, 53, 53, 54, 54, 54, 54, 54, 54, 54,
    54, 54, 54, 54, 54, 54, 54, 54, 54, 54, 54, 54, 54, 54, 54, 54,
    55, 55, 56, 56, 56, 56, 56, 56, 56, 56, 56, 56, 56, 56, 56, 56,
    56, 56, 56, 56, 56, 57, 57, 57, 57, 57, 57, 57, 57, 57, 57, 57,
    57, 57, 57, 57, 57, 57, 57, 57, 57, 57, 57, 57, 57, 57, 57, 58,
    58, 58, 58, 58, 58, 58, 58, 58, 58, 58, 58, 58, 58, 58, 58, 58,
    58, 58, 58, 58, 58, 58, 58, 58, 58, 58, 58, 59, 59, 59, 60, 60,
    60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60,
    60, 60, 60, 60, 60, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61,
    61, 61, 61, 61, 61, 61, 61, 62, 62, 62, 62, 63, 63, 63, 63, 63,
};
static const uint8_t logo_n[] = {
    1, 1, 1, 1, 2, 8, 1, 3, 1, 1, 3, 2, 1, 1, 3, 1,
    2, 2, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 3, 2, 2, 3, 2, 1, 2, 1, 1, 1, 1,
    1, 1, 2, 1, 1, 1, 2, 1, 2, 5, 1, 1, 1, 1, 1, 1,
    1, 1, 3, 2, 1, 1, 1, 5, 1, 1, 1, 3, 3, 2, 5, 5,
    1, 2, 1, 4, 1, 4, 1, 1, 1, 2, 5, 1, 2, 5, 1, 1,
    1, 1, 1, 2, 1, 3, 1, 1, 4, 1, 1, 1, 1, 2, 1, 1,
    1, 1, 4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 5, 1, 1, 1, 1, 1, 2, 1, 1, 2, 1, 1, 1, 1,
    4, 1, 1, 2, 1, 1, 1, 1, 1, 2, 1, 1, 1, 5, 1, 1,
    1, 1, 3, 1, 1, 1, 2, 1, 1, 4, 2, 1, 1, 3, 1, 1,
    2, 1, 1, 1, 4, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    2, 3, 2, 1, 1, 2, 1, 2, 1, 1, 1, 4, 2, 1, 1, 1,
    2, 1, 1, 2, 1, 1, 1, 2, 2, 1, 3, 1, 6, 1, 1, 1,
    1, 1, 1, 4, 1, 2, 1, 5, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 6, 1, 2, 1, 1, 5, 1, 2, 1, 2, 1, 1, 1,
    2, 2, 1, 1, 1, 1, 1, 2, 6, 1, 2, 1, 1, 1, 1, 1,
    3, 2, 1, 1, 3, 1, 1, 2, 1, 1, 1, 1, 1, 5, 1, 2,
    1, 2, 2, 1, 2, 2, 1, 6, 1, 1, 1, 1, 1, 1, 2, 2,
    1, 2, 1, 1, 1, 1, 1, 2, 5, 3, 1, 1, 1, 1, 2, 1,
    3, 1, 2, 1, 2, 1, 1, 2, 3, 3, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 2, 1, 1, 1, 3, 1, 1, 2, 1, 1, 1,
    2, 1, 2, 1, 1, 1, 2, 3, 2, 1, 1, 1, 2, 1, 1, 1,
    2, 2, 1, 1, 1, 1, 2, 1, 1, 1, 3, 3, 1, 1, 1, 3,
    1, 1, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    3, 2, 1, 1, 1, 1, 1, 1, 1, 1, 3, 1, 1, 2, 1, 1,
    1, 2, 1, 2, 1, 1, 1, 1, 1, 3, 1, 1, 2, 1, 1, 3,
    1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 1, 3, 1,
    1, 1, 1, 1, 1, 1, 1, 3, 2, 2, 1, 2, 1, 1, 1, 2,
    1, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 3,
    1, 1, 1, 1, 3, 1, 2, 1, 1, 1, 2, 2, 1, 2, 2, 1,
    2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2,
    1, 3, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 2, 1, 3, 2, 2, 1, 1, 1, 1, 1, 1, 2,
    1, 1, 1, 2, 1, 2, 2, 1, 1, 1, 1, 2, 1, 1, 1, 1,
    4, 1, 1, 1, 1, 2, 2, 1, 1, 1, 1, 2, 1, 2, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 2, 2, 3, 2,
    1, 2, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 2, 3, 2, 1, 1, 2, 1, 1, 3, 1, 1, 2, 2, 1, 2,
    1, 2, 3, 2, 1, 2, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 2, 1, 1, 1, 2, 2, 1, 1, 2, 1, 2, 2, 1,
    1, 1, 1, 1, 1, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 3,
    2, 2, 1, 2, 1, 2, 2, 1, 1, 1, 3, 1, 1, 1, 4, 1,
    2, 1, 1, 2, 1, 1, 1, 2, 1, 1, 1, 1, 2, 3, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 3, 1, 2, 1, 1, 1, 5, 3, 1,
    1, 1, 1, 1, 3, 1, 1, 1, 1, 1, 1, 1, 1, 4, 1, 4,
    1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2,
    1, 2, 1, 5, 2, 3, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1,
    1, 2, 1, 5, 1, 2, 1, 2, 1, 1, 1, 1, 2, 1, 4, 1,
    1, 2, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 2, 1, 1, 1, 1, 1, 6, 5, 1, 1, 1, 1, 1, 2, 1,
    1, 2, 1, 1, 1, 2, 1, 2, 1, 1, 1, 2, 1, 1, 1, 6,
    5, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 3, 3, 3, 1, 2, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 6, 1, 1, 8, 1, 4, 5, 4, 2, 1, 1,
    2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 2, 1, 8,
    2, 2, 4, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1,
    1, 1, 1, 2, 3, 1, 1, 1, 1, 1, 1, 3, 7, 1, 1, 2,
    1, 2, 1, 1, 2, 3, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1,
    1, 2, 1, 1, 1, 1, 2, 1, 6, 1, 1, 1, 1, 1, 1, 1,
    2, 1, 1, 1, 1, 1, 1, 1, 3, 3, 1, 1, 2, 1, 1, 1,
    1, 1, 1, 1, 1, 5, 1, 1, 1, 4, 1, 1, 1, 1, 2, 1,
};
static const uint16_t logo_c[] = {
    0x045, 0x058, 0x056, 0xB09, 0xA09, 0xA0A, 0xA1B, 0x91B, 0x506, 0x806, 0xF1E, 0xF1E,
    0xF0E, 0xF0F, 0xF1F, 0xE1F, 0xE1F, 0xD1F, 0x81A, 0x239, 0x126, 0x036, 0x149, 0x05A,
    0x05B, 0x05A, 0x06B, 0x08C, 0x05A, 0x08B, 0x08C, 0x06B, 0x0AE, 0x09D, 0x0BE, 0x806,
    0xB0A, 0xF0E, 0xF0E, 0xF0F, 0xF1F, 0xE1F, 0xE0F, 0xD0F, 0xB1D, 0x609, 0x508, 0x318,
    0x329, 0x33B, 0x45F, 0x26F, 0x28F, 0x39F, 0x19F, 0x09F, 0x0AF, 0x0BF, 0x0CF, 0x0BF,
    0x058, 0x068, 0x504, 0x908, 0xB0A, 0xB09, 0xA09, 0xA0A, 0xA1A, 0xB0B, 0xA0B, 0x90A,
    0x80A, 0x809, 0x609, 0x216, 0x126, 0x136, 0x036, 0x046, 0x048, 0x046, 0x056, 0x908,
    0x808, 0x908, 0x808, 0x806, 0x606, 0x808, 0x809, 0x609, 0x508, 0x046, 0x908, 0xF0D,
    0xF1D, 0xF0D, 0xF0E, 0xA09, 0x909, 0x908, 0x808, 0x809, 0x909, 0x809, 0x90A, 0xC0E,
    0xB1D, 0xB1F, 0x609, 0x058, 0x06A, 0x1CF, 0x0BF, 0x06A, 0x046, 0x605, 0xE0C, 0xF0D,
    0xF0E, 0x90B, 0x609, 0xB1F, 0xB1F, 0x81B, 0x316, 0x82F, 0x83F, 0x215, 0x0BF, 0x09E,
    0x09D, 0x605, 0xA08, 0xC0A, 0xD0B, 0x406, 0x405, 0x81C, 0x60B, 0x52B, 0x51B, 0x08C,
    0x08B, 0x046, 0x504, 0x908, 0xA09, 0xA0A, 0x605, 0x406, 0x619, 0x61A, 0x51A, 0x408,
    0x035, 0x06A, 0x069, 0x045, 0xA09, 0xF1D, 0xF1E, 0x406, 0x609, 0x91E, 0xB1F, 0x81D,
    0x06A, 0x0BF, 0x0CF, 0x08B, 0x909, 0xF0E, 0xF1E, 0x60B, 0xA1F, 0x91E, 0x306, 0x06A,
    0x0BF, 0x0CF, 0x08B, 0x908, 0xE0C, 0xE0D, 0xF0E, 0xF1F, 0x606, 0x606, 0x808, 0x809,
    0x808, 0x608, 0x609, 0x608, 0x508, 0x506, 0x60B, 0xA1F, 0x91F, 0x61C, 0x06A, 0x0BF,
    0x0BF, 0x08A, 0x605, 0x606, 0x305, 0x035, 0x06B, 0x08D, 0x046, 0x519, 0x909, 0xF0E,
    0xE0E, 0xA2F, 0x92F, 0x51A, 0x0BF, 0x0BE, 0x09B, 0x316, 0x82D, 0x418, 0x909, 0xF0E,
    0x61C, 0x92F, 0x41A, 0x0BF, 0x0AE, 0x068, 0x306, 0x909, 0xE0D, 0xF0E, 0xF0F, 0xF0F,
    0x808, 0x505, 0x506, 0x406, 0x61C, 0x92F, 0x51A, 0x035, 0x0BF, 0x09C, 0x606, 0x05A,
    0x048, 0x058, 0x048, 0xA0A, 0xF1F, 0xE1F, 0x306, 0x51C, 0x62F, 0x83F, 0x216, 0x1BF,
    0x0BF, 0x0AE, 0x809, 0xB0B, 0xF1F, 0xF0F, 0xE0F, 0xE1F, 0x506, 0x405, 0x306, 0x305,
    0x306, 0x205, 0x419, 0x83F, 0x53C, 0x42B, 0x318, 0x0AF, 0x0AF, 0x0BF, 0x08B, 0x505,
    0xB0B, 0xF1F, 0xE0F, 0x418, 0x83F, 0x63F, 0x42A, 0x0BF, 0x0CF, 0x08B, 0x505, 0x606,
    0x506, 0x05B, 0x05A, 0x08C, 0x909, 0xE1F, 0xE1F, 0xE2F, 0x43A, 0x64F, 0x54F, 0x44F,
    0x0AF, 0x0BF, 0x09D, 0x909, 0xB0A, 0xB1B, 0xE1E, 0x90A, 0xE1F, 0xE1F, 0x406, 0x43B,
    0x54F, 0x44F, 0x55F, 0x1AF, 0x0AF, 0x0BF, 0x909, 0x809, 0xA0A, 0xA0B, 0x90A, 0x809,
    0xC1D, 0xD1E, 0xD1F, 0xD1E, 0x32A, 0x53F, 0x44F, 0x54F, 0x226, 0x1AF, 0x0AF, 0x1BF,
    0x0BF, 0x0BF, 0x506, 0x609, 0x81A, 0x226, 0x22A, 0x23A, 0x239, 0x059, 0x05A, 0x06B,
    0x09E, 0x048, 0x809, 0xE0E, 0xD0E, 0xE0E, 0x808, 0x80A, 0xD1F, 0xD1F, 0x305, 0x61A,
    0x519, 0x43D, 0x44F, 0x45F, 0x45E, 0x19F, 0x1AF, 0x0AF, 0x1BF, 0x05A, 0x808, 0x606,
    0x90B, 0xC1E, 0xC1F, 0x406, 0x81C, 0x81B, 0x509, 0x408, 0x43D, 0x54F, 0x44F, 0x34F,
    0x34E, 0x19F, 0x19F, 0x0AF, 0x1AF, 0x1BF, 0x06A, 0x505, 0x505, 0x405, 0x506, 0x819,
    0x81A, 0x315, 0x316, 0x305, 0x025, 0x036, 0x06B, 0x06C, 0x06B, 0x08B, 0x05A, 0xE1E,
    0xE0E, 0xF0F, 0xB0B, 0x80A, 0xC0F, 0xC1F, 0x92F, 0x92F, 0xA2F, 0x82E, 0x18E, 0x19F,
    0x1AF, 0x0AF, 0x0BF, 0x08C, 0x808, 0xF1F, 0xF0E, 0xD0D, 0xA0A, 0x808, 0x80A, 0xC1F,
    0xC1F, 0x92F, 0xA2F, 0x82E, 0x206, 0x216, 0x115, 0x216, 0x14C, 0x25C, 0x29F, 0x19F,
    0x1AF, 0x0BF, 0x08C, 0x808, 0x506, 0x80A, 0x91C, 0xA1E, 0x519, 0x51A, 0x419, 0x26F,
    0x26F, 0x18F, 0x19F, 0x19F, 0x08E, 0x19F, 0x19F, 0x06A, 0x046, 0x09D, 0x09C, 0x909,
    0x808, 0x606, 0x406, 0x81A, 0x61A, 0x51A, 0x52A, 0x41A, 0x315, 0x23A, 0x24A, 0x14B,
    0x04A, 0x15B, 0x06C, 0x05A, 0x035, 0x505, 0x506, 0xE1E, 0xF0E, 0xE0D, 0x909, 0x809,
    0x509, 0xA1D, 0xA1E, 0xA1F, 0xA1F, 0x61B, 0x62C, 0x93F, 0x52A, 0x36F, 0x26F, 0x28F,
    0x18F, 0x19F, 0x18D, 0x06C, 0x059, 0x808, 0xE0E, 0xF0F, 0xD0D, 0x509, 0x91D, 0xA1F,
    0xB1F, 0x92F, 0x82F, 0x51B, 0x228, 0x25F, 0x26F, 0x28F, 0x19F, 0x808, 0x909, 0x608,
    0x408, 0x80B, 0x90D, 0xA1F, 0x62D, 0x61D, 0x51C, 0x41A, 0x228, 0x44E, 0x35F, 0x25F,
    0x26F, 0x26F, 0x28E, 0x18E, 0x408, 0x519, 0x61B, 0x61C, 0x52B, 0x215, 0x126, 0x228,
    0x239, 0x23B, 0x24B, 0x24A, 0x14D, 0x25E, 0x048, 0x035, 0xE0F, 0xE1F, 0xE0F, 0xD0D,
    0xA0A, 0x61A, 0xA1F, 0xA2F, 0xA2F, 0xA1F, 0x41A, 0x52C, 0x83F, 0x52C, 0x229, 0x44F,
    0x45F, 0x35F, 0x36F, 0x28F, 0x048, 0x0BF, 0x08B, 0xC0D, 0xF0F, 0xE0F, 0x809, 0x406,
    0x61B, 0x92D, 0xA2F, 0xA1F, 0x215, 0x41A, 0x42A, 0x216, 0x33A, 0x45F, 0x35F, 0x36F,
    0x25D, 0x048, 0x0BF, 0x08B, 0xA0B, 0x90A, 0x506, 0x60A, 0xA1F, 0xA1F, 0x219, 0x53F,
    0x44F, 0x45F, 0x35F, 0x36F, 0x24C, 0x08C, 0x058, 0x306, 0x409, 0x32B, 0x219, 0x115,
    0x129, 0x229, 0x22A, 0x129, 0x118, 0xE1F, 0xD1F, 0xD0F, 0x90A, 0x608, 0x50A, 0x91E,
    0x91F, 0x218, 0x53F, 0x54F, 0x44F, 0x45F, 0x35F, 0x34F, 0x24F, 0x24E, 0x0BF, 0x0BF,
    0x08B, 0xC1E, 0xD0F, 0x506, 0x306, 0x61B, 0x81D, 0x92F, 0x91F, 0x215, 0x43C, 0x54F,
    0x44F, 0x45F, 0x46F, 0x0BF, 0x08B, 0xD1F, 0xD0F, 0x506, 0x519, 0x91E, 0x91F, 0x63F,
    0x63F, 0x53F, 0x54F, 0x55F, 0x44F, 0x35F, 0x45F, 0x0BF, 0x06B, 0x305, 0x306, 0x408,
    0x319, 0x31A, 0x319, 0x218, 0x216, 0x226, 0x126, 0x115, 0x90B, 0x608, 0xA0C, 0xA1C,
    0xA0C, 0x90C, 0x408, 0x61C, 0x61D, 0x52C, 0x52D, 0x53D, 0x52D, 0x43D, 0x33D, 0x23B,
    0x08B, 0x08C, 0x058, 0xB0D, 0x90B, 0x80A, 0x90B, 0x408, 0x81E, 0x82E, 0x92F, 0x92F,
    0x83F, 0x63F, 0x64F, 0x54F, 0x43D, 0x126, 0x239, 0x128, 0x0BF, 0x08B, 0xC0E, 0xC1E,
    0xC1F, 0xD1F, 0xC1E, 0xD1F, 0x405, 0x51A, 0x92F, 0x92F, 0x418, 0x52B, 0x42C, 0x63F,
    0x64F, 0x54F, 0x43D, 0x34E, 0x33E, 0x34F, 0x45F, 0x34D, 0x0BF, 0x06A, 0x305, 0x419,
    0x319, 0x318, 0x319, 0x329, 0x229, 0x228, 0x215, 0x229, 0x23B, 0x23C, 0x229, 0x608,
    0x406, 0x416, 0x419, 0x319, 0x318, 0x319, 0x329, 0x319, 0x329, 0x32A, 0x239, 0x35E,
    0x24C, 0x149, 0x14A, 0x025, 0x058, 0x059, 0x035, 0xC1E, 0xB1D, 0xB1E, 0xB1D, 0xC1E,
    0xA1C, 0xA0C, 0x305, 0x82F, 0x63F, 0x53E, 0x64F, 0x43B, 0x13A, 0x25D, 0x26F, 0x28F,
    0x14A, 0x0BF, 0x08B, 0xB0E, 0xB1E, 0xC1F, 0xB0D, 0xB0E, 0xB0D, 0x506, 0x408, 0x51A,
    0x82E, 0x92F, 0x62D, 0x82F, 0x63F, 0x26F, 0x26F, 0x18F, 0x15C, 0x036, 0x035, 0x0BF,
    0x08B, 0x508, 0x405, 0x809, 0x61C, 0x81C, 0x82D, 0x82C, 0x61C, 0x81D, 0x61C, 0x61D,
    0x61E, 0x61D, 0x52C, 0x42B, 0x14B, 0x15C, 0x04A, 0x048, 0x035, 0x059, 0x05A, 0x035,
    0x025, 0x035, 0xA0D, 0xD1F, 0xC1F, 0xC1F, 0xC0F, 0xB0F, 0xB1F, 0xB2F, 0xA2F, 0x92F,
    0x82F, 0x83F, 0x319, 0x28F, 0x29F, 0x2AF, 0x0BF, 0x0CF, 0x08B, 0x81A, 0xB1D, 0x91C,
    0xA1E, 0xB1F, 0xB1E, 0xB0E, 0xA0E, 0xB0F, 0xB1F, 0xB1F, 0xA1F, 0xA2F, 0x92F, 0x82F,
    0x83F, 0x41B, 0x048, 0x29F, 0x19F, 0x05B, 0x06C, 0x048, 0x046, 0x0CF, 0x08B, 0x619,
    0x81A, 0x406, 0x509, 0x609, 0x60A, 0x60B, 0x60A, 0x81C, 0x91D, 0x81C, 0x90D, 0x91D,
    0x81D, 0x82D, 0x62D, 0x61D, 0x52D, 0x62D, 0x419, 0x048, 0x19F, 0x0AF, 0x0AF, 0x0AF,
    0x0AF, 0x0BF, 0x06A, 0x026, 0x04B, 0x14A, 0x609, 0x608, 0xA1C, 0xA1D, 0x90C, 0x90D,
    0xA0D, 0xA1D, 0x91D, 0xA1D, 0x91D, 0x81C, 0x82D, 0x519, 0x416, 0x09E, 0x0AF, 0x0BF,
    0x09E, 0x0AF, 0x0AE, 0x09E, 0x09D, 0x60A, 0xA1D, 0x80A, 0x80B, 0x90C, 0x91C, 0x81C,
    0x91D, 0x61A, 0x60A, 0x61A, 0x51A, 0x519, 0x059, 0x06A, 0x05A, 0x0BF, 0x08D, 0x619,
    0x0AF, 0x0BF, 0x09E, 0x09F, 0x0AF, 0x09F, 0x0AF, 0x08D,
};

static void term_draw_logo(uint32_t cx, uint32_t y, uint32_t scale)
{
    uint32_t x0 = cx - LOGO_W * scale / 2u, i;
    for (i = 0u; i < LOGO_RUNS; ++i) {
        uint32_t c = logo_c[i];
        framebuffer_fill_rect(x0 + logo_x[i] * scale, y + logo_y[i] * scale,
                              logo_n[i] * scale, scale,
                              framebuffer_rgb(((c >> 8) & 15u) * 17u,
                                              ((c >> 4) & 15u) * 17u,
                                              (c & 15u) * 17u));
    }
}

static void term_append(const char *text)
{
    uint32_t length, discard;
    if (!text || !text[0])
        return;
    length = (uint32_t)strlen(text);
    if (length >= TERM_OUTPUT_MAX) {
        text += length - (TERM_OUTPUT_MAX - 1u);
        length = TERM_OUTPUT_MAX - 1u;
        g_output_length = 0u;
    } else if (g_output_length + length >= TERM_OUTPUT_MAX) {
        discard = g_output_length + length - (TERM_OUTPUT_MAX - 1u);
        memmove(g_output, g_output + discard, g_output_length - discard);
        g_output_length -= discard;
    }
    memcpy(g_output + g_output_length, text, length);
    g_output_length += length;
    g_output[g_output_length] = '\0';
    g_rows_valid = 0;
}

static void term_clear_output(void)
{
    g_output[0] = '\0';
    g_output_length = 0u;
    g_rows_valid = 0;
}

static int term_input_is_sensitive(void)
{
    const char *command = g_input;
    while (*command == ' ' || *command == '\t')
        ++command;
    return (command[0] == 's' && command[1] == 'u' &&
            (command[2] == ' ' || command[2] == '\t')) ||
           (command[0] == 'u' && command[1] == 's' && command[2] == 'e' &&
            command[3] == 'r' && command[4] == 'a' && command[5] == 'd' &&
            command[6] == 'd' && (command[7] == ' ' || command[7] == '\t'));
}

static void term_append_prompt(void)
{
    char prompt[300];
    uint32_t used = 0u;
    const char *cwd = shell_get_current_dir();
    const char *prefix = "nebula:";
    while (*prefix && used + 1u < sizeof(prompt))
        prompt[used++] = *prefix++;
    while (cwd && *cwd && used + 1u < sizeof(prompt))
        prompt[used++] = *cwd++;
    prefix = "$ ";
    while (*prefix && used + 1u < sizeof(prompt))
        prompt[used++] = *prefix++;
    prompt[used] = '\0';
    term_append(prompt);
    term_append(term_input_is_sensitive() ? "[protected command]" : g_input);
    term_append("\n");
}

static void term_remember_command(void)
{
    if (!g_input_length || term_input_is_sensitive())
        return;
    if (g_history_count &&
        strcmp(g_history[g_history_count - 1u], g_input) == 0) {
        g_history_position = g_history_count;       /* same as the last one */
        return;
    }
    if (g_history_count == TERM_HISTORY_MAX) {
        memmove(g_history, g_history + 1,
                (TERM_HISTORY_MAX - 1u) * sizeof(g_history[0]));
        --g_history_count;
    }
    strcpy(g_history[g_history_count++], g_input);
    g_history_position = g_history_count;
}

/* the remembered commands, oldest first (never the protected ones) */
static void term_show_history(void)
{
    char line[TERM_INPUT_MAX + 5u];
    uint32_t i, n;

    if (!g_history_count) {
        term_append("History is empty.\n");
        return;
    }
    for (i = 0u; i < g_history_count; ++i) {
        n = i + 1u;                     /* TERM_HISTORY_MAX < 100 */
        line[0] = n >= 10u ? (char)('0' + n / 10u) : ' ';
        line[1] = (char)('0' + n % 10u);
        line[2] = ' ';
        line[3] = ' ';
        strcpy(line + 4, g_history[i]);
        term_append(line);
        term_append("\n");
    }
}

static void term_run_command(void)
{
    int result, captured;
    term_append_prompt();
    if (!g_input_length) {
        g_input[0] = '\0';
        return;
    }
    term_remember_command();
    if (shell_parse(g_input, &g_command) == 0) {
        if (strcmp(g_command.cmd, "clear") == 0 ||
            strcmp(g_command.cmd, "cls") == 0) {
            term_clear_output();
        } else if (strcmp(g_command.cmd, "history") == 0) {
            term_show_history();
        } else if (strcmp(g_command.cmd, "exit") == 0) {
            g_input[0] = '\0';
            g_input_length = 0u;
            terminal_app_close();
            return;
        } else if (strcmp(g_command.cmd, "login") == 0) {
            term_append("login: interactive login is unavailable in this window.\n");
        } else if (strcmp(g_command.cmd, "files") == 0) {
            char path[256];
            const char *cwd = shell_get_current_dir();
            const char *requested = g_command.argc > 1 ? g_command.args[1] : cwd;
            uint32_t length;
            if (g_command.argc > 2 || !requested) {
                term_append("Usage: files [folder]\n");
            } else if (requested[0] == '/') {
                if (strlen(requested) >= sizeof(path)) {
                    term_append("files: path is too long.\n");
                } else {
                    strcpy(path, requested);
                    if (desktop_open_file_manager_at(path) < 0)
                        term_append("files: folder not found.\n");
                }
            } else {
                length = (uint32_t)strlen(cwd);
                if (length + strlen(requested) + 2u > sizeof(path)) {
                    term_append("files: path is too long.\n");
                } else {
                    strcpy(path, cwd);
                    if (length > 1u && path[length - 1u] != '/')
                        path[length++] = '/';
                    strcpy(path + length, requested);
                    if (desktop_open_file_manager_at(path) < 0)
                        term_append("files: folder not found.\n");
                }
            }
        } else {
            vgacon_capture_begin(g_capture, sizeof(g_capture));
            result = shell_execute(&g_command);
            captured = vgacon_capture_end();
            if (captured > 0) {
                g_capture[captured] = '\0';
                term_append(g_capture);
                if (g_capture[captured - 1] != '\n')
                    term_append("\n");
                if (strcmp(g_command.cmd, "help") == 0)
                    term_append("Terminal commands: files [folder], history, clear, exit.\n");
            } else if (result < 0) {
                term_append("Command failed.\n");
            }
        }
    }
    g_input_length = 0u;
    g_input[0] = '\0';
}

void terminal_app_open(void)
{
    if (!g_open) {
        g_open = 1;
        g_has_origin = 0;
        g_has_size = 0;
        g_input_length = 0u;
        g_cursor = 0u;
        g_input[0] = '\0';
        g_history_position = g_history_count;
        if (!g_output_length) {
            term_append("Type 'help' for shell commands; 'files [folder]' opens File Manager.\n\n");
        }
    }
}

void terminal_app_close(void)
{
    g_open = 0;
}

int terminal_app_is_open(void)
{
    return g_open;
}

int terminal_app_tick(uint32_t now_ms)
{
    if (!g_open || now_ms - g_last_ms < 100u)
        return 0;
    g_last_ms = now_ms;
    ++g_frame;
    return 1; /* لازم تعاود ترسم */
}

/* insert one character at the cursor; 0 when the line is full */
static int term_insert(char c)
{
    if (g_input_length >= TERM_INPUT_MAX - 1u)
        return 0;
    memmove(g_input + g_cursor + 1u, g_input + g_cursor,
            g_input_length - g_cursor + 1u);
    g_input[g_cursor++] = c;
    ++g_input_length;
    return 1;
}

/* ---- Tab completion: command names, then folder entries through fs_* ---- */
static const char *const term_cmds[] = {
    "alias", "basename", "cat", "cd", "clear", "cls", "cmp", "cp", "diff",
    "diskinfo", "diskls", "echo", "exit", "file", "files", "find", "fsinfo",
    "grep", "groupadd", "groups", "head", "help", "hexdump", "history", "id",
    "login", "logout", "ls", "mkdir", "mv", "nl", "ping", "pwd", "rm",
    "schedtest", "sed", "size", "stat", "strings", "su", "sz", "tail", "touch",
    "unalias", "uniq", "uptime", "usb", "useradd", "wc", "whoami", "write"
};

static struct {
    char common[FS_NAME_MAX];   /* longest start shared by every match */
    char list[384];             /* the matches, for display */
    uint32_t clen, count, list_len;
    int dir, cut;
} g_comp;

static char term_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

/* case-insensitive (FAT): does `name` begin with the n characters of `pre`? */
static int term_starts_with(const char *name, const char *pre, uint32_t n)
{
    uint32_t i;
    for (i = 0u; i < n; ++i)
        if (!name[i] || term_lower(name[i]) != term_lower(pre[i]))
            return 0;
    return 1;
}

static void term_comp_add(const char *name, int is_dir)
{
    uint32_t i, n = (uint32_t)strlen(name);
    if (n >= sizeof(g_comp.common))
        return;
    if (!g_comp.count) {
        memcpy(g_comp.common, name, n + 1u);
        g_comp.clen = n;
        g_comp.dir = is_dir;
    } else {
        for (i = 0u; i < g_comp.clen && i < n &&
                     term_lower(g_comp.common[i]) == term_lower(name[i]); ++i)
            ;
        g_comp.clen = i;
    }
    ++g_comp.count;
    if (g_comp.list_len + n + 4u < sizeof(g_comp.list)) {
        memcpy(g_comp.list + g_comp.list_len, name, n);
        g_comp.list_len += n;
        if (is_dir)
            g_comp.list[g_comp.list_len++] = '/';
        g_comp.list[g_comp.list_len++] = ' ';
        g_comp.list[g_comp.list_len++] = ' ';
        g_comp.list[g_comp.list_len] = '\0';
    } else {
        g_comp.cut = 1;
    }
}

static void term_complete(void)
{
    char dir[256];
    fs_dirent_t entries[16];
    const char *tok, *base;
    uint32_t start = g_cursor, plen, slash, blen, i, n;
    int first_word = 1;

    if (term_input_is_sensitive())
        return;
    while (start && g_input[start - 1u] != ' ' && g_input[start - 1u] != '\t')
        --start;
    for (i = 0u; i < start; ++i)
        if (g_input[i] != ' ' && g_input[i] != '\t')
            first_word = 0;
    tok = g_input + start;
    plen = g_cursor - start;
    slash = plen;
    while (slash && tok[slash - 1u] != '/')
        --slash;
    base = tok + slash;
    blen = plen - slash;
    memset(&g_comp, 0, sizeof(g_comp));
    if (first_word && !slash) {
        for (i = 0u; i < sizeof(term_cmds) / sizeof(term_cmds[0]); ++i)
            if (term_starts_with(term_cmds[i], tok, plen))
                term_comp_add(term_cmds[i], 0);
    } else {
        const char *cwd = shell_get_current_dir();
        uint32_t skip = 0u;
        int more = 1, count;
        n = 0u;
        if (!slash || tok[0] != '/') {          /* relative: from the current folder */
            for (; cwd && cwd[n] && n + 1u < sizeof(dir); ++n)
                dir[n] = cwd[n];
            if (n > 1u && n + 1u < sizeof(dir))
                dir[n++] = '/';
        }
        for (i = 0u; i < slash && n + 1u < sizeof(dir); ++i)
            dir[n++] = tok[i];
        dir[n] = '\0';
        while (n > 1u && dir[n - 1u] == '/')
            dir[--n] = '\0';
        while (more) {
            count = fs_readdir_from(dir, skip, entries, 16, &more);
            if (count <= 0)
                break;
            for (i = 0u; i < (uint32_t)count; ++i)
                if (term_starts_with(entries[i].name, base, blen))
                    term_comp_add(entries[i].name,
                                  entries[i].type == FS_TYPE_DIR);
            skip += (uint32_t)count;
        }
    }
    if (!g_comp.count)
        return;
    for (i = blen; i < g_comp.clen; ++i)        /* tok/base end here: insert only */
        if (!term_insert(g_comp.common[i]))
            return;
    if (g_comp.count == 1) {
        (void)term_insert(g_comp.dir ? '/' : ' ');
    } else if (g_comp.clen == blen) {           /* nothing to add: show the choices */
        term_append(g_comp.list);
        term_append(g_comp.cut ? "...\n" : "\n");
    }
    g_history_position = g_history_count;
}

void terminal_app_handle_key(char key)
{
    if (!g_open)
        return;
    if (key == 0x15) {            /* Ctrl+U / PgUp: للفوق */
        g_scroll += 8u;
        return;
    }
    if (key == 0x04) {            /* Ctrl+D / PgDn: للوطا */
        g_scroll = g_scroll > 8u ? g_scroll - 8u : 0u;
        return;
    }
    g_scroll = 0u;                /* أي زر آخر يرجعك للخر */
    if (key == 0x1B) {
        terminal_app_close();
    } else if (key == 0x0C) {
        term_clear_output();
    } else if (key == 0x10) {
        if (g_history_position > 0u) {
            --g_history_position;
            strcpy(g_input, g_history[g_history_position]);
            g_input_length = (uint32_t)strlen(g_input);
            g_cursor = g_input_length;
        }
    } else if (key == 0x0E) {
        if (g_history_position < g_history_count)
            ++g_history_position;
        if (g_history_position == g_history_count) {
            g_input[0] = '\0';
            g_input_length = 0u;
        } else {
            strcpy(g_input, g_history[g_history_position]);
            g_input_length = (uint32_t)strlen(g_input);
        }
        g_cursor = g_input_length;
    } else if (key == '\n' || key == '\r') {
        term_run_command();
        g_cursor = g_input_length;
    } else if (key == 0x02) {                   /* Left / Ctrl+B */
        if (g_cursor)
            --g_cursor;
    } else if (key == 0x06) {                   /* Right / Ctrl+F */
        if (g_cursor < g_input_length)
            ++g_cursor;
    } else if (key == 0x01) {                   /* Home / Ctrl+A */
        g_cursor = 0u;
    } else if (key == 0x05) {                   /* End / Ctrl+E */
        g_cursor = g_input_length;
    } else if (key == '\b') {                   /* Backspace */
        if (g_cursor) {
            memmove(g_input + g_cursor - 1u, g_input + g_cursor,
                    g_input_length - g_cursor + 1u);
            --g_cursor;
            --g_input_length;
        }
    } else if (key == 0x7F) {                   /* Delete */
        if (g_cursor < g_input_length) {
            memmove(g_input + g_cursor, g_input + g_cursor + 1u,
                    g_input_length - g_cursor);
            --g_input_length;
        }
    } else if (key == '\t') {
        term_complete();
    } else if (key >= 0x20 && key <= 0x7E) {
        if (term_insert(key))
            g_history_position = g_history_count;
    }
}

static int term_contains(const char *text, const char *word)
{
    uint32_t n = (uint32_t)strlen(word);
    for (; *text; ++text)
        if (strlen(text) >= n && memcmp(text, word, n) == 0)
            return 1;
    return 0;
}

static void term_flush_display_line(const char *line, uint32_t length,
                                    uint32_t row, uint32_t first_row,
                                    uint32_t visible_rows, uint32_t x,
                                    uint32_t y, uint32_t max_width)
{
    char buffer[256];
    if (row < first_row || row >= first_row + visible_rows)
        return;
    if (length >= sizeof(buffer))
        length = sizeof(buffer) - 1u;
    memcpy(buffer, line, length);
    buffer[length] = '\0';
    y += (row - first_row) * 18u;
    if (length >= 7u && memcmp(buffer, "nebula:", 7u) == 0) {
        framebuffer_fill_rect(x - 10u, y, 3u, 15u, TERM_MAGENTA);
        term_draw_text(x, y, buffer, max_width, TERM_CYAN);
    } else if (term_contains(buffer, "failed") || term_contains(buffer, "not found") ||
               term_contains(buffer, "Usage:")) {
        term_draw_text(x, y, buffer, max_width, TERM_MAGENTA);
    } else {
        term_draw_text(x, y, buffer, max_width, TERM_TEXT);
    }
}

static uint32_t term_count_rows(uint32_t max_width)
{
    uint32_t i, rows = 0u, used = 0u;
    for (i = 0u; i < g_output_length; ++i) {
        char ch = g_output[i];
        uint32_t width;
        if (ch == '\r')
            continue;
        if (ch == '\n') {
            ++rows;
            used = 0u;
            continue;
        }
        if (ch < 32 || ch > 126)
            ch = '?';
        width = term_char_width(ch);
        if (used && used + width > max_width) {
            ++rows;
            used = 0u;
        }
        used += width;
    }
    if (used || (g_output_length && g_output[g_output_length - 1u] != '\n'))
        ++rows;
    return rows;
}

/* the row count only changes when the output or the width does */
static uint32_t term_total_output_rows(uint32_t max_width)
{
    if (!g_rows_valid || g_rows_width != max_width) {
        g_rows_cache = term_count_rows(max_width);
        g_rows_width = max_width;
        g_rows_valid = 1;
    }
    return g_rows_cache;
}

static void term_draw_output(uint32_t x, uint32_t y, uint32_t max_width,
                             uint32_t visible_rows)
{
    char line[256];
    uint32_t i, length = 0u, row = 0u, used = 0u;
    uint32_t total = term_total_output_rows(max_width);
    uint32_t hidden = total > visible_rows ? total - visible_rows : 0u;
    uint32_t first_row;
    if (g_scroll > hidden)
        g_scroll = hidden;
    first_row = hidden - g_scroll;
    if (hidden) {   /* scrollbar */
        uint32_t track = visible_rows * 18u;
        uint32_t thumb = track * visible_rows / total;
        if (thumb < 16u) thumb = 16u;
        if (thumb > track) thumb = track;
        framebuffer_fill_rect(x + max_width + 10u,
            y + (track - thumb) * first_row / hidden, 4u, thumb,
            g_scroll ? TERM_MAGENTA : TERM_LINE);
    }
    for (i = 0u; i < g_output_length; ++i) {
        char ch = g_output[i];
        uint32_t width;
        if (ch == '\r')
            continue;
        if (ch == '\n') {
            term_flush_display_line(line, length, row++, first_row,
                                    visible_rows, x, y, max_width);
            length = 0u;
            used = 0u;
            continue;
        }
        if (ch < 32 || ch > 126)
            ch = '?';
        width = term_char_width(ch);
        if ((used && used + width > max_width) || length + 1u >= sizeof(line)) {
            term_flush_display_line(line, length, row++, first_row,
                                    visible_rows, x, y, max_width);
            length = 0u;
            used = 0u;
        }
        line[length++] = ch;
        used += width;
    }
    if (length)
        term_flush_display_line(line, length, row, first_row,
                                visible_rows, x, y, max_width);
}

static void term_window_rect(uint32_t *x, uint32_t *y,
                             uint32_t *w, uint32_t *h)
{
    uint32_t screen_w = framebuffer_get_width();
    uint32_t screen_h = framebuffer_get_height();
    *w = screen_w > 64u ? screen_w - 64u : screen_w;
    if (*w > 1120u) *w = 1120u;
    *h = screen_h > 150u ? screen_h - 150u : screen_h;
    if (*h > 660u) *h = 660u;
    if (g_has_size) {                   /* ... or resized it */
        *w = g_size_w;
        *h = g_size_h;
    }
    if (g_has_origin) {                 /* the window manager moved it */
        *x = g_origin_x;
        *y = g_origin_y;
        return;
    }
    *x = (screen_w - *w) / 2u;
    *y = 50u + (screen_h > *h + 140u ?
                (screen_h - *h - 140u) / 2u : 0u);
}

void terminal_app_get_rect(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h)
{
    term_window_rect(x, y, w, h);
}

void terminal_app_set_origin(uint32_t x, uint32_t y)
{
    g_has_origin = 1;
    g_origin_x = x;
    g_origin_y = y;
}

void terminal_app_set_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    g_has_origin = 1;
    g_origin_x = x;
    g_origin_y = y;
    g_has_size = 1;
    g_size_w = w;
    g_size_h = h;
}

void terminal_app_set_focused(int focused)
{
    g_focused = focused ? 1 : 0;
}

void terminal_app_handle_click(uint32_t px, uint32_t py)
{
    uint32_t x, y, w, h;
    if (!g_open)
        return;
    term_window_rect(&x, &y, &w, &h);
    if (py >= y && py < y + 40u && px >= x + w - 40u && px < x + w)
        terminal_app_close();
}

/* الأنيميشن: cursor والخطوط المتدرجة برك (بلا إعادة رسم الكل) */
static void term_draw_cursor_blink(void)
{
    int on = g_frame % 10u < 6u;
    uint32_t cw = g_cur_char[0] ? term_char_width(g_cur_char[0]) : 8u;
    framebuffer_fill_rect(g_cur_x, g_cur_y, cw, 15u,
                          on ? TERM_GREEN : TERM_INPUT_BG);
    if (g_cur_char[0])          /* the letter under the cursor stays readable */
        term_draw_text(g_cur_x, g_cur_y, g_cur_char, cw + 1u,
                       on ? TERM_INPUT_BG : TERM_TEXT);
}

void terminal_app_draw_anim(void)
{
    if (!g_open || !g_win_w)
        return;
    term_gradient_line(g_win_x, g_win_y, g_win_w, 3u);
    term_gradient_line(g_win_x, g_win_y + g_win_h - 2u, g_win_w, 2u);
    if (g_box_w > 16u) {         /* حدود الـ input bar تجري زادة */
        term_gradient_line(g_box_x + 3u, g_box_y, g_box_w - 6u, 1u);
        term_gradient_line(g_box_x + 3u, g_box_y + 29u, g_box_w - 6u, 1u);
    }
    term_draw_cursor_blink();
}

void terminal_app_draw(void)
{
    uint32_t x, y, w, h, content_y, content_bottom, output_rows;
    char prompt[300];
    char masked_input[TERM_INPUT_MAX];
    const char *visible_input = g_input;
    const char *cwd, *prefix;
    uint32_t used = 0u, max_width, prompt_width, input_start = 0u;
    if (!g_open || !framebuffer_is_available())
        return;
    term_window_rect(&x, &y, &w, &h);
    framebuffer_fill_rect(x + 5u, y + 8u, w, h, framebuffer_rgb(0u, 0u, 0u));
    framebuffer_fill_rect(x, y, w, h, TERM_PANEL);
    term_draw_outline(x, y, w, h, TERM_LINE);
    framebuffer_fill_rect(x + 1u, y + 1u, w - 2u, 38u, TERM_TITLE);
    term_gradient_line(x, y, w, 3u);
    term_gradient_line(x, y + h - 2u, w, 2u);
    framebuffer_fill_rect(x + 1u, y + 39u, w - 2u, 1u, TERM_LINE);
    framebuffer_fill_rect(x + w - 36u, y + 12u, 18u, 18u, TERM_TITLE);
    /* minimize button: a dash in the same style as the close cross */
    framebuffer_fill_rect(x + w - 68u, y + 12u, 18u, 18u, TERM_TITLE);
    term_draw_outline(x + w - 68u, y + 12u, 18u, 18u, TERM_LINE);
    framebuffer_fill_rect(x + w - 64u, y + 25u, 10u, 2u, TERM_CYAN);
    {
        uint32_t d;
        for (d = 0u; d < 9u; ++d) {
            framebuffer_fill_rect(x + w - 32u + d, y + 16u + d,
                                  2u, 2u, TERM_MAGENTA);
            framebuffer_fill_rect(x + w - 22u - d, y + 16u + d,
                                  2u, 2u, TERM_MAGENTA);
        }
    }
    term_draw_text(x + 18u, y + 12u, "Nebula Terminal", w - 300u,
                   g_focused ? TERM_TEXT : TERM_MUTED);
    if (w > 600u)
        term_draw_text(x + w - 330u, y + 12u, shell_get_current_dir(),
                       240u, TERM_MUTED);

    content_y = y + 54u;
    content_bottom = y + h - 76u;
    max_width = w - 44u;
    output_rows = content_bottom > content_y
                      ? (content_bottom - content_y) / 18u : 1u;
    term_draw_space(x + 1u, y + 40u, w - 2u, h - 108u);
    if (term_total_output_rows(max_width) <= 2u && h > 360u && w > 500u) {
        term_draw_logo(x + w / 2u, y + h / 2u - 112u, 2u);
        term_draw_text(x + w / 2u - term_text_width("your system, your universe") / 2u,
                       y + h / 2u + 40u, "your system, your universe",
                       max_width, TERM_MUTED);
    }
    term_draw_output(x + 22u, content_y, max_width, output_rows);

    framebuffer_fill_rect(x + 1u, y + h - 68u, w - 2u, 1u, TERM_LINE);
    framebuffer_fill_rect(x + 1u, y + h - 67u, w - 2u, 39u, TERM_BG);
    cwd = shell_get_current_dir();
    prefix = cwd ? cwd : "/";
    while (*prefix && used + 1u < sizeof(prompt))
        prompt[used++] = *prefix++;
    prompt[used] = '\0';
    {
        /* ---- input bar: capsule بحدود متدرجة، badge، path، chevron ---- */
        uint32_t bx = x + 14u, by = y + h - 62u, bw = w - 28u, bh = 30u;
        uint32_t badge = term_text_width("nebula") + 16u;
        uint32_t px = bx + 8u + badge + 10u;
        uint32_t pw = term_text_width(prompt), cx, cy, d;
        uint32_t input_x, right_limit;

        if (pw > bw / 3u) pw = bw / 3u;
        framebuffer_fill_rect(bx + 1u, by + 1u, bw - 2u, bh - 2u, TERM_INPUT_BG);
        term_gradient_line(bx + 3u, by, bw - 6u, 1u);
        term_gradient_line(bx + 3u, by + bh - 1u, bw - 6u, 1u);
        framebuffer_fill_rect(bx, by + 3u, 1u, bh - 6u, TERM_CYAN);
        framebuffer_fill_rect(bx + bw - 1u, by + 3u, 1u, bh - 6u, TERM_MAGENTA);
        /* زوايا مدورة */
        framebuffer_fill_rect(bx + 1u, by + 1u, 1u, 1u, TERM_BG);
        framebuffer_fill_rect(bx + bw - 2u, by + 1u, 1u, 1u, TERM_BG);
        framebuffer_fill_rect(bx + 1u, by + bh - 2u, 1u, 1u, TERM_BG);
        framebuffer_fill_rect(bx + bw - 2u, by + bh - 2u, 1u, 1u, TERM_BG);
        framebuffer_fill_rect(bx + 2u, by + 1u, 1u, 1u, TERM_CYAN);
        framebuffer_fill_rect(bx + 1u, by + 2u, 1u, 1u, TERM_CYAN);
        framebuffer_fill_rect(bx + 2u, by + bh - 2u, 1u, 1u, TERM_CYAN);
        framebuffer_fill_rect(bx + 1u, by + bh - 3u, 1u, 1u, TERM_CYAN);
        framebuffer_fill_rect(bx + bw - 3u, by + 1u, 1u, 1u, TERM_MAGENTA);
        framebuffer_fill_rect(bx + bw - 2u, by + 2u, 1u, 1u, TERM_MAGENTA);
        framebuffer_fill_rect(bx + bw - 3u, by + bh - 2u, 1u, 1u, TERM_MAGENTA);
        framebuffer_fill_rect(bx + bw - 2u, by + bh - 3u, 1u, 1u, TERM_MAGENTA);
        g_box_x = bx; g_box_y = by; g_box_w = bw;

        /* badge */
        framebuffer_fill_rect(bx + 8u, by + 4u, badge, bh - 8u, TERM_CYAN);
        framebuffer_fill_rect(bx + 8u, by + 4u, 1u, 1u, TERM_INPUT_BG);
        framebuffer_fill_rect(bx + 7u + badge, by + 4u, 1u, 1u, TERM_INPUT_BG);
        framebuffer_fill_rect(bx + 8u, by + bh - 5u, 1u, 1u, TERM_INPUT_BG);
        framebuffer_fill_rect(bx + 7u + badge, by + bh - 5u, 1u, 1u, TERM_INPUT_BG);
        term_draw_text(bx + 16u, y + h - 55u, "nebula", badge, TERM_BG);
        /* path + chevron */
        term_draw_text(px, y + h - 55u, prompt, pw, TERM_CYAN);
        cx = px + pw + 10u;
        cy = by + 10u;
        for (d = 0u; d < 6u; ++d) {
            framebuffer_fill_rect(cx + d, cy + d, 2u, 2u, TERM_MAGENTA);
            framebuffer_fill_rect(cx + d, cy + 10u - d, 2u, 2u, TERM_MAGENTA);
        }
        input_x = cx + 20u;
        right_limit = bx + bw - (bw > 420u ? 80u : 14u);
        prompt_width = input_x - (x + 20u);
        max_width = right_limit > input_x ? right_limit - input_x : 0u;
        if (bw > 420u) {       /* chip: Enter */
            uint32_t cw = term_text_width("Enter") + 16u;
            uint32_t col = g_input_length ? TERM_MAGENTA : TERM_LINE;
            term_draw_outline(bx + bw - cw - 8u, by + 5u, cw, bh - 10u, col);
            term_draw_text(bx + bw - cw, by + 8u, "Enter", cw, col);
        }
    }
    if (term_input_is_sensitive()) {
        uint32_t i;
        for (i = 0u; i < g_input_length; ++i)
            masked_input[i] = '*';
        masked_input[g_input_length] = '\0';
        visible_input = masked_input;
    }
    if (term_range_width(visible_input, g_cursor) > max_width) {
        while (input_start < g_cursor &&
               term_range_width(visible_input + input_start,
                                g_cursor - input_start) > max_width - 14u)
            ++input_start;      /* keep the cursor inside the bar */
    }
    term_draw_text(x + 20u + prompt_width, y + h - 55u,
                   visible_input + input_start, max_width, TERM_TEXT);
    if (!g_input_length)
        term_draw_text(x + 20u + prompt_width + 14u, y + h - 55u,
                       "Type a command...", max_width, TERM_DIM);
    g_win_x = x; g_win_y = y; g_win_w = w; g_win_h = h;
    g_cur_x = x + 20u + prompt_width +
              term_range_width(visible_input + input_start, g_cursor - input_start);
    g_cur_char[0] = g_cursor < g_input_length ? visible_input[g_cursor] : '\0';
    g_cur_char[1] = '\0';
    g_cur_y = y + h - 55u;
    term_draw_cursor_blink();
    framebuffer_fill_rect(x + 1u, y + h - 28u, w - 2u, 27u, TERM_TITLE);
    term_draw_text(x + 18u, y + h - 22u,
                   "Enter Run   Tab Complete   Ctrl+P/N History   Ctrl+U/D Scroll   Ctrl+L Clear   Esc Close",
                   w - 36u, TERM_MUTED);
}
