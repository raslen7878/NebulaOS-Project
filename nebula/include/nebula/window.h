#ifndef NEBULA_WINDOW_H
#define NEBULA_WINDOW_H

#include "types.h"

#define NEBULA_WINDOW_TITLE_MAX 64u

typedef struct nebula_window nebula_window_t;

typedef enum {
    WINDOW_STATE_CLOSED = 0,
    WINDOW_STATE_OPEN = 1,
    WINDOW_STATE_MINIMIZED = 2,
    WINDOW_STATE_MAXIMIZED = 3
} window_state_t;

typedef struct {
    nebula_u32 x, y, width, height;
    window_state_t state;
    char title[NEBULA_WINDOW_TITLE_MAX];
} window_info_t;

#ifdef __cplusplus
extern "C" {
#endif

nebula_window_t *window_create(const char *title,
                               nebula_u32 width, nebula_u32 height);
void window_destroy(nebula_window_t *window);
nebula_bool window_show(nebula_window_t *window);
nebula_bool window_hide(nebula_window_t *window);
nebula_bool window_move(nebula_window_t *window,
                        nebula_u32 x, nebula_u32 y);
nebula_bool window_resize(nebula_window_t *window,
                          nebula_u32 width, nebula_u32 height);
nebula_bool window_minimize(nebula_window_t *window);
nebula_bool window_maximize(nebula_window_t *window);
nebula_bool window_get_info(const nebula_window_t *window,
                            window_info_t *out_info);
nebula_bool window_set_title(nebula_window_t *window, const char *title);

#ifdef __cplusplus
}

typedef nebula_window_t window_t;
#endif

#endif
