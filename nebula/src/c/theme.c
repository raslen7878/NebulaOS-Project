#include "../../include/nebula/theme.h"
#include "../../include/nebula/screen.h"

#define RGB(r, g, b) { r, g, b, 255u }

static const nebula_theme_t g_themes[THEME_COUNT] = {
    { "Dark",
      RGB(15, 17, 26), RGB(30, 35, 51), RGB(58, 66, 92),
      RGB(236, 239, 248), RGB(135, 145, 170),
      RGB(40, 200, 225), RGB(8, 14, 22), RGB(56, 200, 125), 6u },
    { "Light",
      RGB(248, 249, 252), RGB(228, 231, 239), RGB(190, 196, 212),
      RGB(28, 32, 44), RGB(108, 116, 136),
      RGB(46, 98, 230), RGB(255, 255, 255), RGB(30, 160, 95), 6u },
    { "Purple",             /* the original "event horizon" desktop */
      RGB(3, 3, 5), RGB(13, 13, 18), RGB(36, 33, 48),
      RGB(206, 202, 218), RGB(108, 102, 126),
      RGB(139, 92, 246), RGB(255, 255, 255), RGB(80, 205, 150), 9u },
    { "Ocean",
      RGB(8, 28, 40), RGB(14, 48, 66), RGB(34, 90, 112),
      RGB(225, 245, 250), RGB(125, 170, 185),
      RGB(45, 212, 190), RGB(4, 32, 32), RGB(110, 215, 120), 4u }
};

static theme_id_t g_current = THEME_PURPLE;

const nebula_theme_t *theme_get(void) { return &g_themes[g_current]; }
theme_id_t theme_current(void) { return g_current; }

nebula_bool theme_set(theme_id_t id)
{
    if ((unsigned)id >= (unsigned)THEME_COUNT) return NEBULA_FALSE;
    g_current = id;
    return NEBULA_TRUE;
}

void theme_next(void)
{
    g_current = (theme_id_t)(((unsigned)g_current + 1u) % THEME_COUNT);
}

void theme_fill_round(nebula_i32 x, nebula_i32 y, nebula_u32 width,
                      nebula_u32 height, nebula_u32 radius,
                      nebula_color_t color)
{
    nebula_u32 row;
    if (!width || !height) return;
    if (radius > width / 2u) radius = width / 2u;
    if (radius > height / 2u) radius = height / 2u;
    for (row = 0u; row < radius; ++row) {
        /* integer circle test, measured at pixel centres */
        nebula_u32 dy = 2u * (radius - row) - 1u;
        nebula_u32 inset = 0u;
        while (inset < radius) {
            nebula_u32 dx = 2u * (radius - inset) - 1u;
            if (dx * dx + dy * dy <= 4u * radius * radius) break;
            ++inset;
        }
        screen_draw_rect(x + (nebula_i32)inset, y + (nebula_i32)row,
                         width - 2u * inset, 1u, color);
        screen_draw_rect(x + (nebula_i32)inset,
                         y + (nebula_i32)(height - 1u - row),
                         width - 2u * inset, 1u, color);
    }
    if (height > 2u * radius)
        screen_draw_rect(x, y + (nebula_i32)radius, width,
                         height - 2u * radius, color);
}

void theme_draw_box(nebula_i32 x, nebula_i32 y, nebula_u32 width,
                    nebula_u32 height, nebula_u32 radius,
                    nebula_color_t fill, nebula_color_t border)
{
    theme_fill_round(x, y, width, height, radius, border);
    if (width > 2u && height > 2u)
        theme_fill_round(x + 1, y + 1, width - 2u, height - 2u,
                         radius ? radius - 1u : 0u, fill);
}

void theme_draw_number(nebula_i32 x, nebula_i32 y, nebula_i32 value,
                       char suffix, nebula_color_t color)
{
    char out[16];
    int i = 15;
    nebula_u32 n = value < 0 ? 0u - (nebula_u32)value : (nebula_u32)value;
    out[i] = '\0';
    if (suffix) out[--i] = suffix;
    do { out[--i] = (char)('0' + n % 10u); n /= 10u; } while (n);
    if (value < 0) out[--i] = '-';
    screen_draw_text(x, y, out + i, 1u, color);
}
