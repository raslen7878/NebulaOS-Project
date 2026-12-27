#ifndef SDK_NEBULA_THEME_H
#define SDK_NEBULA_THEME_H

#include "types.h"
#include "color.h"

typedef enum {
    THEME_DARK = 0,
    THEME_LIGHT,
    THEME_PURPLE,
    THEME_OCEAN,
    THEME_COUNT
} theme_id_t;

typedef struct {
    const char *name;
    nebula_color_t background;  /* window area, input and checkbox inside */
    nebula_color_t surface;     /* panels, tracks, disabled controls */
    nebula_color_t border;
    nebula_color_t text;
    nebula_color_t text_muted;
    nebula_color_t accent;
    nebula_color_t accent_text; /* text and knobs on top of accent */
    nebula_color_t success;     /* switch on */
    nebula_u32 radius;
} nebula_theme_t;

#ifdef __cplusplus
extern "C" {
#endif

const nebula_theme_t *theme_get(void);
theme_id_t theme_current(void);
nebula_bool theme_set(theme_id_t id);
void theme_next(void);

/* Filled rectangle with rounded corners, in screen coordinates. */
void theme_fill_round(nebula_i32 x, nebula_i32 y, nebula_u32 width,
                      nebula_u32 height, nebula_u32 radius,
                      nebula_color_t color);
/* Rounded box with a 1 px border. */
void theme_draw_box(nebula_i32 x, nebula_i32 y, nebula_u32 width,
                    nebula_u32 height, nebula_u32 radius,
                    nebula_color_t fill, nebula_color_t border);

/* Draws a whole number, with an optional suffix character ('%' or 0). */
void theme_draw_number(nebula_i32 x, nebula_i32 y, nebula_i32 value,
                       char suffix, nebula_color_t color);

#ifdef __cplusplus
}
#endif

#endif
