#ifndef NEBULA_WINDOW_MANAGER_H
#define NEBULA_WINDOW_MANAGER_H

#include "types.h"

#define WINDOW_MANAGER_MAX_WINDOWS 8u

/* Every window has a 40 px title bar. Its right end holds two buttons:
 *   [ minimize 36 px ][ close 40 px ]
 * and the rest of the bar drags the window. */
#define WM_TITLE_H        40u
#define WM_CLOSE_W        40u
#define WM_MINIMIZE_W     36u
/* The drop shadow the apps draw outside their rectangle. */
#define WM_SHADOW_W       6u
#define WM_SHADOW_H       9u

typedef enum {
    WM_WINDOW_NONE = 0,
    WM_WINDOW_FILES = 1,
    WM_WINDOW_TERMINAL = 2,
    WM_WINDOW_CALCULATOR = 3,
    WM_WINDOW_DOCS = 4,
    WM_WINDOW_CLOCK = 5,
    WM_WINDOW_SETTINGS = 6,
    WM_WINDOW_BROWSER = 7
} wm_window_type_t;

typedef struct {
    uint32_t id;
    wm_window_type_t type;
    char title[24];
    int minimized;
    int maximized;
    int snapped;              /* 0, or a wm_snap_t zone (left/right half) */
    uint32_t x, y, w, h;      /* 0 x 0 until the app sets it */
} wm_window_t;

typedef struct {
    uint32_t x, y, w, h;
} wm_rect_t;

typedef enum {
    WM_HIT_NONE = 0,          /* no window under the point */
    WM_HIT_BODY,
    WM_HIT_TITLE,
    WM_HIT_MINIMIZE,
    WM_HIT_CLOSE,
    WM_HIT_RESIZE_R,          /* right edge */
    WM_HIT_RESIZE_B,          /* bottom edge */
    WM_HIT_RESIZE_BR,         /* bottom-right corner */
    WM_HIT_RESIZE_L,          /* left edge */
    WM_HIT_RESIZE_T,          /* top edge */
    WM_HIT_RESIZE_TL,         /* top-left corner */
    WM_HIT_RESIZE_TR,         /* top-right corner */
    WM_HIT_RESIZE_BL          /* bottom-left corner */
} wm_hit_t;

/* 1 for every WM_HIT_RESIZE_* value */
int window_manager_hit_is_resize(wm_hit_t hit);

void window_manager_init(void);
uint32_t window_manager_open(wm_window_type_t type, const char *title);
void window_manager_close(uint32_t id);
void window_manager_close_type(wm_window_type_t type);

/* Raises the window and gives it the keyboard. Also restores it if it was
 * minimized. */
int window_manager_focus(uint32_t id);
uint32_t window_manager_focused_id(void);
wm_window_type_t window_manager_focused_type(void);
uint32_t window_manager_count(void);
/* Windows in drawing order: index 0 is the bottom one, the last is the top. */
int window_manager_get_at(uint32_t index, wm_window_t *out);

/* The window after (dir > 0) or before (dir < 0) `from` in taskbar order,
 * wrapping around; from == 0 starts at the first/last. 0 if there are none. */
uint32_t window_manager_next_id(uint32_t from, int dir);

/* Geometry */
int window_manager_set_rect(uint32_t id, uint32_t x, uint32_t y,
                            uint32_t w, uint32_t h);
int window_manager_get_rect(uint32_t id, wm_rect_t *out);

/* Minimize hides the window (it stays in the taskbar); the focus moves to the
 * next window that is still visible. */
int window_manager_minimize(uint32_t id);
int window_manager_is_minimized(uint32_t id);
/* Id of the top visible window, 0 if none is visible. */
uint32_t window_manager_top_visible(void);
uint32_t window_manager_visible_count(void);

/* Which part of which window is under (x, y). Minimized windows are skipped;
 * the topmost window wins. */
wm_hit_t window_manager_hit_test(uint32_t x, uint32_t y, uint32_t *id);

/* Dragging by the title bar. begin_drag remembers where in the window the
 * pointer grabbed it. drag_to moves the window so that spot follows (x, y),
 * keeping it on the screen below the top bar. It returns 1 if the window
 * moved, with its rectangle before and after. */
int window_manager_begin_drag(uint32_t id, uint32_t x, uint32_t y);
int window_manager_dragging(void);
uint32_t window_manager_drag_id(void);
int window_manager_drag_to(uint32_t x, uint32_t y,
                           wm_rect_t *before, wm_rect_t *after);
void window_manager_end_drag(void);

/* Resizing by any edge or corner (the edge is the WM_HIT_RESIZE_* value
 * hit_test returned). The edge opposite the one being dragged stays where it
 * is, the window never gets smaller than its minimum size and never leaves
 * the screen or goes under the top bar. Maximized windows can be neither
 * moved nor resized. */
int window_manager_set_min_size(uint32_t id, uint32_t w, uint32_t h);
int window_manager_begin_resize(uint32_t id, wm_hit_t edge, uint32_t x, uint32_t y);
/* WM_HIT_RESIZE_* while a resize drag runs, WM_HIT_NONE otherwise */
wm_hit_t window_manager_drag_edge(void);
/* One step of whatever drag is running (move or resize). 1 = rectangle changed. */
int window_manager_drag_update(uint32_t x, uint32_t y,
                               wm_rect_t *before, wm_rect_t *after);

/* Maximize fills the screen between the top bar and the dock; doing it again
 * brings back the old rectangle. 1 = the rectangle changed. */
int window_manager_toggle_maximize(uint32_t id, wm_rect_t *before, wm_rect_t *after);
int window_manager_is_maximized(uint32_t id);

/* Snapping: dragging a window by its title bar to the left or right edge of
 * the screen fills that half of the work area; to the top bar maximizes it.
 * The window gets its old size back when it is dragged away again. */
typedef enum {
    WM_SNAP_NONE = 0,
    WM_SNAP_LEFT,
    WM_SNAP_RIGHT,
    WM_SNAP_TOP
} wm_snap_t;

/* The zone the pointer is in while window `id` is being dragged. NONE if the
 * pointer is elsewhere or the window would be too small there. */
wm_snap_t window_manager_snap_zone(uint32_t id, uint32_t px, uint32_t py);
/* The rectangle the window would get */
int window_manager_snap_rect(wm_snap_t zone, wm_rect_t *out);
int window_manager_snap(uint32_t id, wm_snap_t zone, wm_rect_t *before, wm_rect_t *after);
int window_manager_is_snapped(uint32_t id);

/* Taskbar tabs in the top bar */
/* centre of the window's tab on the top bar; 0 if it has none */
int window_manager_tab_center(uint32_t id, uint32_t *x, uint32_t *y);
int window_manager_taskbar_hit_test(uint32_t x, uint32_t y, uint32_t *id);
void window_manager_draw_taskbar(void);

#endif
