#ifndef SDK_NEBULA_COLOR_H
#define SDK_NEBULA_COLOR_H

#include "types.h"

typedef struct {
    nebula_u8 r, g, b, a;
} nebula_color_t;

#ifdef __cplusplus
typedef nebula_color_t Color;
#endif

#ifdef __cplusplus
extern "C" {
#endif
nebula_color_t color_rgb(nebula_u8 r, nebula_u8 g, nebula_u8 b);
nebula_color_t color_rgba(nebula_u8 r, nebula_u8 g, nebula_u8 b,
                           nebula_u8 a);
nebula_color_t color_blend(nebula_color_t foreground,
                            nebula_color_t background);
#ifdef __cplusplus
}
#endif

/* Shared palette. C++ gets typed constants; C gets compound-literal macros. */
#ifdef __cplusplus
static const nebula_color_t COLOR_BLACK = {0u, 0u, 0u, 255u};
static const nebula_color_t COLOR_WHITE = {255u, 255u, 255u, 255u};
static const nebula_color_t COLOR_RED = {255u, 64u, 80u, 255u};
static const nebula_color_t COLOR_GREEN = {56u, 220u, 130u, 255u};
static const nebula_color_t COLOR_BLUE = {55u, 130u, 255u, 255u};
static const nebula_color_t COLOR_CYAN = {40u, 220u, 235u, 255u};
static const nebula_color_t COLOR_GRAY = {145u, 155u, 175u, 255u};
static const nebula_color_t COLOR_DARK_BACKGROUND = {10u, 12u, 20u, 255u};
static const nebula_color_t COLOR_DARK_PANEL = {25u, 30u, 44u, 255u};
static const nebula_color_t COLOR_WINDOW = {18u, 22u, 34u, 255u};
static const nebula_color_t COLOR_TRANSPARENT = {0u, 0u, 0u, 0u};
#else
#define COLOR_BLACK       ((nebula_color_t){0u, 0u, 0u, 255u})
#define COLOR_WHITE       ((nebula_color_t){255u, 255u, 255u, 255u})
#define COLOR_RED         ((nebula_color_t){255u, 64u, 80u, 255u})
#define COLOR_GREEN       ((nebula_color_t){56u, 220u, 130u, 255u})
#define COLOR_BLUE        ((nebula_color_t){55u, 130u, 255u, 255u})
#define COLOR_CYAN        ((nebula_color_t){40u, 220u, 235u, 255u})
#define COLOR_GRAY        ((nebula_color_t){145u, 155u, 175u, 255u})
#define COLOR_DARK_BACKGROUND ((nebula_color_t){10u, 12u, 20u, 255u})
#define COLOR_DARK_PANEL  ((nebula_color_t){25u, 30u, 44u, 255u})
#define COLOR_WINDOW      ((nebula_color_t){18u, 22u, 34u, 255u})
#define COLOR_TRANSPARENT ((nebula_color_t){0u, 0u, 0u, 0u})
#endif

#endif
