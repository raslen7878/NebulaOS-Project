#ifndef SDK_NEBULA_WINDOW_H
#define SDK_NEBULA_WINDOW_H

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

/* draw: the area under the title bar, in screen coordinates;
 * click: relative to that area; key: one translated character. */
typedef void (*nebula_window_draw_t)(int x, int y, unsigned w, unsigned h);
typedef void (*nebula_window_click_t)(int x, int y);
typedef void (*nebula_window_key_t)(char key);

/* request() is asked when the user clicks X or presses Esc. Return false to
 * keep the window open, for example while a confirm dialog is up, and call
 * window_destroy() later (that one does not ask). Shutdown does not ask. */
typedef nebula_bool (*nebula_window_request_t)(void *userdata);
nebula_bool window_set_close_request_handler(nebula_window_t *window,
                                             nebula_window_request_t request,
                                             void *userdata);
/* for the desktop: by window manager id */
int window_may_close(nebula_u32 window_id);

/* close(userdata) runs once when the window is gone (X, Esc or
 * window_destroy). Stop timers and save your data there. The window and its
 * widgets no longer exist: do not use them. */
typedef void (*nebula_window_close_t)(void *userdata);
nebula_bool window_set_close_handler(nebula_window_t *window,
                                     nebula_window_close_t close, void *userdata);
/* for the desktop loop: notices windows the user closed */
void window_poll_closed(void);

/* Mouse events in the body of a window (below the title bar). x and y are
 * measured from the top left of the window, like widget positions. A press
 * is followed by DRAG events while the button is held (also outside the
 * window) and then one UP. There are no hover events. */
/* NB_MOUSE_RIGHT: a single event for a right click. */
enum { NB_MOUSE_DOWN = 1, NB_MOUSE_DRAG = 2, NB_MOUSE_UP = 3,
       NB_MOUSE_RIGHT = 4 };
typedef void (*nebula_window_mouse_t)(int event, int x, int y, void *userdata);
nebula_bool window_set_mouse_handler(nebula_window_t *window,
                                     nebula_window_mouse_t mouse, void *userdata);
/* for the desktop: screen coordinates; returns 1 if a handler ran */
int window_mouse_event(nebula_u32 type, int event, int screen_x, int screen_y);

nebula_bool window_set_handlers(nebula_window_t *window,
                                nebula_window_draw_t draw,
                                nebula_window_click_t click,
                                nebula_window_key_t key);
/* Used by the desktop: the handlers behind a window manager type. */
nebula_bool window_lookup_type(nebula_u32 type, const char **title,
                               nebula_window_draw_t *draw,
                               nebula_window_click_t *click,
                               nebula_window_key_t *key);

/* Used by the desktop: draw and click the buttons of an API window. */
void window_draw_widgets(nebula_u32 type);
void window_click_widgets(nebula_u32 type, int x, int y);
int window_key_widgets(nebula_u32 type, char key);
/* Left button released: returns 1 if a pressed button needs a redraw. */
int window_release_widgets(void);
/* One animation frame: returns 1 if a widget moved and needs a redraw. */
int window_animate_widgets(void);
/* Pointer moved with the left button held (screen coordinates): returns 1
 * if a widget changed and needs a redraw. */
int window_drag_widgets(int x, int y);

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
