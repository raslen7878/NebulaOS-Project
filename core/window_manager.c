#include "../include/window_manager.h"
#include "../include/framebuffer.h"
#include "../include/string.h"

typedef struct {
    wm_window_t info;
    uint32_t z;
    wm_rect_t restore;          /* where it was before it got maximized */
    uint32_t min_w, min_h;
} wm_entry_t;

#define RESIZE_EDGE   6u        /* grab zone along the left/right/bottom edge */
#define RESIZE_CORNER 16u       /* square grab zone at the three lower/left corners */
#define TOP_EDGE      4u        /* the top edge is thin: the title bar is right below */
#define TOP_CORNER    8u        /* top-right corner zone, kept small so the close button stays big */
#define TL_CORNER     10u       /* top-left corner: small too, the title bar starts right there */
#define EDGE_L 1u
#define EDGE_R 2u
#define EDGE_T 4u
#define EDGE_B 8u
#define DEFAULT_MIN_W 160u
#define DEFAULT_MIN_H 100u

/* g_windows keeps creation order (that is the order of the taskbar tabs);
 * the drawing order comes from each window's z. */
static wm_entry_t g_windows[WINDOW_MANAGER_MAX_WINDOWS];
static uint32_t g_count, g_next_id = 1u, g_next_z = 1u, g_focused;
static uint32_t g_tab_x[WINDOW_MANAGER_MAX_WINDOWS];
static uint32_t g_tab_w[WINDOW_MANAGER_MAX_WINDOWS];
static uint32_t g_tab_ids[WINDOW_MANAGER_MAX_WINDOWS];
static uint32_t g_tab_count, g_tab_y, g_tab_h;
static uint32_t g_drag_id;
static int32_t g_grab_x, g_grab_y;
static wm_hit_t g_resize_edge;         /* WM_HIT_NONE: moving, else resizing */
static uint32_t g_resize_x, g_resize_y, g_resize_w, g_resize_h;   /* rectangle at the start */
static uint32_t g_resize_px, g_resize_py;                         /* pointer at the start */
static uint32_t g_press_x, g_press_y;     /* where the title drag began */

/* which edges of the window a resize zone moves */
static uint32_t hit_edges(wm_hit_t hit)
{
    switch (hit) {
    case WM_HIT_RESIZE_L:  return EDGE_L;
    case WM_HIT_RESIZE_R:  return EDGE_R;
    case WM_HIT_RESIZE_T:  return EDGE_T;
    case WM_HIT_RESIZE_B:  return EDGE_B;
    case WM_HIT_RESIZE_TL: return EDGE_T | EDGE_L;
    case WM_HIT_RESIZE_TR: return EDGE_T | EDGE_R;
    case WM_HIT_RESIZE_BL: return EDGE_B | EDGE_L;
    case WM_HIT_RESIZE_BR: return EDGE_B | EDGE_R;
    default:               return 0u;
    }
}

int window_manager_hit_is_resize(wm_hit_t hit)
{
    return hit_edges(hit) != 0u;
}

static void draw_outline(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                         uint32_t color)
{
    if (!w || !h) return;
    framebuffer_fill_rect(x, y, w, 1u, color);
    if (h > 1u) framebuffer_fill_rect(x, y + h - 1u, w, 1u, color);
    framebuffer_fill_rect(x, y, 1u, h, color);
    if (w > 1u) framebuffer_fill_rect(x + w - 1u, y, 1u, h, color);
}

void window_manager_init(void)
{
    memset(g_windows, 0, sizeof(g_windows));
    memset(g_tab_ids, 0, sizeof(g_tab_ids));
    g_count = g_focused = g_tab_count = 0;
    g_next_id = g_next_z = 1u;
    g_drag_id = 0;
    g_resize_edge = WM_HIT_NONE;
}

static int find_id(uint32_t id)
{
    uint32_t i;
    if (!id) return -1;
    for (i = 0; i < g_count; ++i)
        if (g_windows[i].info.id == id) return (int)i;
    return -1;
}

/* index of the visible window with the highest z, or -1 */
static int top_visible_index(void)
{
    uint32_t i, best_z = 0;
    int best = -1;
    for (i = 0; i < g_count; ++i)
        if (!g_windows[i].info.minimized && g_windows[i].z >= best_z) {
            best_z = g_windows[i].z;
            best = (int)i;
        }
    return best;
}

static void focus_top_visible(void)
{
    int i = top_visible_index();
    g_focused = i >= 0 ? g_windows[i].info.id : 0u;
}

uint32_t window_manager_open(wm_window_type_t type, const char *title)
{
    uint32_t i;
    if (type == WM_WINDOW_NONE) return 0;
    for (i = 0; i < g_count; ++i) {
        if (g_windows[i].info.type == type) {
            (void)window_manager_focus(g_windows[i].info.id);
            return g_windows[i].info.id;
        }
    }
    if (g_count >= WINDOW_MANAGER_MAX_WINDOWS) return 0;
    if (!g_next_id) g_next_id = 1u;
    memset(&g_windows[g_count], 0, sizeof(g_windows[g_count]));
    g_windows[g_count].info.id = g_next_id++;
    g_windows[g_count].info.type = type;
    strncpy(g_windows[g_count].info.title, title ? title : "Window",
            sizeof(g_windows[g_count].info.title) - 1u);
    g_windows[g_count].info.title[sizeof(g_windows[g_count].info.title) - 1u] = '\0';
    g_windows[g_count].z = g_next_z++;
    g_focused = g_windows[g_count].info.id;
    ++g_count;
    return g_focused;
}

void window_manager_close(uint32_t id)
{
    int index = find_id(id);
    uint32_t i;
    if (index < 0) return;
    if (g_drag_id == id) g_drag_id = 0;
    for (i = (uint32_t)index; i + 1u < g_count; ++i)
        g_windows[i] = g_windows[i + 1u];
    --g_count;
    memset(&g_windows[g_count], 0, sizeof(g_windows[g_count]));
    if (g_focused == id)
        focus_top_visible();
}

void window_manager_close_type(wm_window_type_t type)
{
    uint32_t i = 0;
    while (i < g_count) {
        if (g_windows[i].info.type == type)
            window_manager_close(g_windows[i].info.id);
        else ++i;
    }
}

int window_manager_focus(uint32_t id)
{
    int index = find_id(id);
    if (index < 0) return -1;
    if (!g_next_z) g_next_z = 1u;
    g_windows[index].info.minimized = 0;
    g_windows[index].z = g_next_z++;
    g_focused = id;
    return 0;
}

uint32_t window_manager_focused_id(void) { return g_focused; }

wm_window_type_t window_manager_focused_type(void)
{
    int i = find_id(g_focused);
    return i >= 0 ? g_windows[i].info.type : WM_WINDOW_NONE;
}

uint32_t window_manager_count(void) { return g_count; }

int window_manager_get_at(uint32_t index, wm_window_t *out)
{
    uint32_t rank, i, chosen = 0, last_z = 0;
    if (!out || index >= g_count) return -1;
    for (rank = 0; rank <= index; ++rank) {
        uint32_t best_z = 0;
        int found = 0;
        for (i = 0; i < g_count; ++i) {
            if (g_windows[i].z > last_z && (!found || g_windows[i].z < best_z)) {
                best_z = g_windows[i].z;
                chosen = i;
                found = 1;
            }
        }
        if (!found) return -1;
        last_z = best_z;
    }
    *out = g_windows[chosen].info;
    return 0;
}

uint32_t window_manager_next_id(uint32_t from, int dir)
{
    int i = find_id(from);
    int n = (int)g_count;
    if (n == 0) return 0;
    if (i < 0) i = dir > 0 ? -1 : 0;
    i = (i + (dir > 0 ? 1 : n - 1)) % n;
    return g_windows[i].info.id;
}

int window_manager_set_rect(uint32_t id, uint32_t x, uint32_t y,
                            uint32_t w, uint32_t h)
{
    int i = find_id(id);
    if (i < 0) return -1;
    g_windows[i].info.x = x;
    g_windows[i].info.y = y;
    g_windows[i].info.w = w;
    g_windows[i].info.h = h;
    /* an explicit rectangle makes it a normal window again */
    g_windows[i].info.maximized = 0;
    g_windows[i].info.snapped = 0;
    return 0;
}

int window_manager_get_rect(uint32_t id, wm_rect_t *out)
{
    int i = find_id(id);
    if (i < 0 || !out) return -1;
    out->x = g_windows[i].info.x;
    out->y = g_windows[i].info.y;
    out->w = g_windows[i].info.w;
    out->h = g_windows[i].info.h;
    return 0;
}

int window_manager_minimize(uint32_t id)
{
    int i = find_id(id);
    if (i < 0) return -1;
    if (g_drag_id == id) g_drag_id = 0;
    g_windows[i].info.minimized = 1;
    if (g_focused == id)
        focus_top_visible();
    return 0;
}

int window_manager_is_minimized(uint32_t id)
{
    int i = find_id(id);
    return i >= 0 && g_windows[i].info.minimized;
}

uint32_t window_manager_top_visible(void)
{
    int i = top_visible_index();
    return i >= 0 ? g_windows[i].info.id : 0u;
}

uint32_t window_manager_visible_count(void)
{
    uint32_t i, n = 0;
    for (i = 0; i < g_count; ++i)
        if (!g_windows[i].info.minimized) ++n;
    return n;
}

wm_hit_t window_manager_hit_test(uint32_t x, uint32_t y, uint32_t *id)
{
    uint32_t i, rank;
    uint32_t last_z = 0xFFFFFFFFu;
    /* walk the visible windows from the top (highest z) down */
    for (rank = 0; rank < g_count; ++rank) {
        int chosen = -1;
        uint32_t best_z = 0;
        for (i = 0; i < g_count; ++i) {
            if (g_windows[i].info.minimized || g_windows[i].z >= last_z)
                continue;
            if (chosen < 0 || g_windows[i].z > best_z) {
                chosen = (int)i;
                best_z = g_windows[i].z;
            }
        }
        if (chosen < 0) break;
        last_z = best_z;
        {
            const wm_window_t *w = &g_windows[chosen].info;
            if (!w->w || !w->h || x < w->x || y < w->y ||
                x >= w->x + w->w || y >= w->y + w->h)
                continue;
            if (id) *id = w->id;
            if (!w->maximized && w->w >= 64u && w->h >= 64u) {
                /* Resize zones come first. The three lower/left corners are
                 * squares; the top-right one is a thin L so the close button
                 * keeps its size, and the right edge stops at the title bar
                 * for the same reason. */
                uint32_t right_x = w->x + w->w, bottom_y = w->y + w->h;
                int l = x < w->x + RESIZE_EDGE;
                int r = x >= right_x - RESIZE_EDGE;
                int t = y < w->y + TOP_EDGE;
                int b = y >= bottom_y - RESIZE_EDGE;
                int in_title = y < w->y + WM_TITLE_H;
                int over_buttons = x >= right_x - WM_CLOSE_W - WM_MINIMIZE_W;
                int lsq = x < w->x + RESIZE_CORNER;
                int tl = x < w->x + TL_CORNER && y < w->y + TL_CORNER;
                int rsq = x >= right_x - RESIZE_CORNER;
                int bsq = y >= bottom_y - RESIZE_CORNER;
                if ((rsq && bsq) || (r && b)) return WM_HIT_RESIZE_BR;
                if ((lsq && bsq) || (l && b)) return WM_HIT_RESIZE_BL;
                if (tl || (l && t)) return WM_HIT_RESIZE_TL;
                if ((r && y < w->y + TOP_CORNER) ||
                    (t && x >= right_x - TOP_CORNER))
                    return WM_HIT_RESIZE_TR;
                if (l) return WM_HIT_RESIZE_L;
                if (b) return WM_HIT_RESIZE_B;
                if (t && !over_buttons) return WM_HIT_RESIZE_T;
                if (r && !in_title) return WM_HIT_RESIZE_R;
            }
            if (y < w->y + WM_TITLE_H) {
                if (x >= w->x + w->w - WM_CLOSE_W && w->w > WM_CLOSE_W)
                    return WM_HIT_CLOSE;
                if (x >= w->x + w->w - WM_CLOSE_W - WM_MINIMIZE_W &&
                    w->w > WM_CLOSE_W + WM_MINIMIZE_W)
                    return WM_HIT_MINIMIZE;
                return WM_HIT_TITLE;
            }
            return WM_HIT_BODY;
        }
    }
    return WM_HIT_NONE;
}

int window_manager_begin_drag(uint32_t id, uint32_t x, uint32_t y)
{
    int i = find_id(id);
    if (i < 0 || g_windows[i].info.minimized || g_windows[i].info.maximized)
        return -1;
    g_drag_id = id;
    g_resize_edge = WM_HIT_NONE;
    g_grab_x = (int32_t)x - (int32_t)g_windows[i].info.x;
    g_grab_y = (int32_t)y - (int32_t)g_windows[i].info.y;
    g_press_x = x;
    g_press_y = y;
    return 0;
}

int window_manager_dragging(void) { return g_drag_id != 0; }
uint32_t window_manager_drag_id(void) { return g_drag_id; }
void window_manager_end_drag(void) { g_drag_id = 0; }

int window_manager_drag_to(uint32_t x, uint32_t y,
                           wm_rect_t *before, wm_rect_t *after)
{
    int i = find_id(g_drag_id);
    int32_t nx, ny, max_x, max_y, min_y;
    uint32_t screen_w, screen_h;
    wm_window_t *w;
    if (i < 0) {
        g_drag_id = 0;
        return 0;
    }
    w = &g_windows[i].info;
    screen_w = framebuffer_get_width();
    screen_h = framebuffer_get_height();
    if (w->snapped) {
        /* dragging a snapped window away gives it its old size back, with
         * the pointer at the same relative spot of the title bar */
        uint32_t dxp = x > g_press_x ? x - g_press_x : g_press_x - x;
        uint32_t dyp = y > g_press_y ? y - g_press_y : g_press_y - y;
        if (dxp + dyp < 4u)
            return 0;               /* just a click so far */
        if (before) { before->x = w->x; before->y = w->y; before->w = w->w; before->h = w->h; }
        if (g_windows[i].restore.w) {
            g_grab_x = (int32_t)((uint32_t)g_grab_x * g_windows[i].restore.w / w->w);
            w->w = g_windows[i].restore.w;
            w->h = g_windows[i].restore.h;
        }
        w->snapped = 0;
        nx = (int32_t)x - g_grab_x;
        ny = (int32_t)y - g_grab_y;
        min_y = (int32_t)framebuffer_top_bar_height();
        max_x = screen_w > w->w ? (int32_t)(screen_w - w->w) : 0;
        max_y = screen_h > w->h ? (int32_t)(screen_h - w->h) : 0;
        if (max_y < min_y) max_y = min_y;
        if (nx < 0) nx = 0;
        if (nx > max_x) nx = max_x;
        if (ny < min_y) ny = min_y;
        if (ny > max_y) ny = max_y;
        w->x = (uint32_t)nx;
        w->y = (uint32_t)ny;
        if (after) { after->x = w->x; after->y = w->y; after->w = w->w; after->h = w->h; }
        return 1;
    }
    nx = (int32_t)x - g_grab_x;
    ny = (int32_t)y - g_grab_y;
    /* stay on the screen, under the top bar */
    min_y = (int32_t)framebuffer_top_bar_height();
    max_x = screen_w > w->w ? (int32_t)(screen_w - w->w) : 0;
    max_y = screen_h > w->h ? (int32_t)(screen_h - w->h) : 0;
    if (max_y < min_y) max_y = min_y;
    if (nx < 0) nx = 0;
    if (nx > max_x) nx = max_x;
    if (ny < min_y) ny = min_y;
    if (ny > max_y) ny = max_y;
    if ((uint32_t)nx == w->x && (uint32_t)ny == w->y)
        return 0;
    if (before) { before->x = w->x; before->y = w->y; before->w = w->w; before->h = w->h; }
    w->x = (uint32_t)nx;
    w->y = (uint32_t)ny;
    if (after) { after->x = w->x; after->y = w->y; after->w = w->w; after->h = w->h; }
    return 1;
}

int window_manager_set_min_size(uint32_t id, uint32_t w, uint32_t h)
{
    int i = find_id(id);
    if (i < 0) return -1;
    g_windows[i].min_w = w;
    g_windows[i].min_h = h;
    return 0;
}

int window_manager_begin_resize(uint32_t id, wm_hit_t edge, uint32_t x, uint32_t y)
{
    int i = find_id(id);
    if (i < 0 || g_windows[i].info.minimized || g_windows[i].info.maximized)
        return -1;
    if (!hit_edges(edge))
        return -1;
    g_drag_id = id;
    g_resize_edge = edge;
    g_resize_x = g_windows[i].info.x;
    g_resize_y = g_windows[i].info.y;
    g_resize_w = g_windows[i].info.w;
    g_resize_h = g_windows[i].info.h;
    g_resize_px = x;
    g_resize_py = y;
    return 0;
}

/* The pointer has moved (x, y): the edges being dragged follow it, the others
 * stay where they were when the drag began. Each edge is limited by the
 * screen and by the minimum size (the minimum wins on tiny screens). */
static int resize_update(uint32_t x, uint32_t y, wm_rect_t *before, wm_rect_t *after)
{
    int i = find_id(g_drag_id);
    wm_window_t *w;
    uint32_t e = hit_edges(g_resize_edge);
    int32_t left, right, top, bottom, min_w, min_h, min_top;
    int32_t dx = (int32_t)x - (int32_t)g_resize_px;
    int32_t dy = (int32_t)y - (int32_t)g_resize_py;
    int32_t screen_w = (int32_t)framebuffer_get_width();
    int32_t screen_h = (int32_t)framebuffer_get_height();
    if (i < 0) { g_drag_id = 0; return 0; }
    w = &g_windows[i].info;
    left = (int32_t)g_resize_x;
    right = left + (int32_t)g_resize_w;
    top = (int32_t)g_resize_y;
    bottom = top + (int32_t)g_resize_h;
    min_w = (int32_t)(g_windows[i].min_w ? g_windows[i].min_w : DEFAULT_MIN_W);
    min_h = (int32_t)(g_windows[i].min_h ? g_windows[i].min_h : DEFAULT_MIN_H);
    min_top = (int32_t)framebuffer_top_bar_height();
    if (e & EDGE_L) {
        left += dx;
        if (left < 0) left = 0;
        if (right - left < min_w) left = right - min_w;
    }
    if (e & EDGE_R) {
        right += dx;
        if (right > screen_w) right = screen_w;
        if (right - left < min_w) right = left + min_w;
    }
    if (e & EDGE_T) {
        top += dy;
        if (top < min_top) top = min_top;
        if (bottom - top < min_h) top = bottom - min_h;
    }
    if (e & EDGE_B) {
        bottom += dy;
        if (bottom > screen_h) bottom = screen_h;
        if (bottom - top < min_h) bottom = top + min_h;
    }
    if (left < 0) left = 0;                 /* tiny screens */
    if (top < 0) top = 0;
    if ((uint32_t)left == w->x && (uint32_t)top == w->y &&
        (uint32_t)(right - left) == w->w && (uint32_t)(bottom - top) == w->h)
        return 0;
    if (before) { before->x = w->x; before->y = w->y; before->w = w->w; before->h = w->h; }
    w->x = (uint32_t)left;
    w->y = (uint32_t)top;
    w->w = (uint32_t)(right - left);
    w->h = (uint32_t)(bottom - top);
    w->snapped = 0;
    if (after) { after->x = w->x; after->y = w->y; after->w = w->w; after->h = w->h; }
    return 1;
}

wm_hit_t window_manager_drag_edge(void)
{
    return g_drag_id ? g_resize_edge : WM_HIT_NONE;
}

int window_manager_drag_update(uint32_t x, uint32_t y,
                               wm_rect_t *before, wm_rect_t *after)
{
    if (!g_drag_id)
        return 0;
    if (g_resize_edge != WM_HIT_NONE)
        return resize_update(x, y, before, after);
    return window_manager_drag_to(x, y, before, after);
}

int window_manager_is_maximized(uint32_t id)
{
    int i = find_id(id);
    return i >= 0 && g_windows[i].info.maximized;
}

int window_manager_toggle_maximize(uint32_t id, wm_rect_t *before, wm_rect_t *after)
{
    int i = find_id(id);
    wm_window_t *w;
    uint32_t screen_w, screen_h, top, bottom;
    if (i < 0 || g_windows[i].info.minimized) return 0;
    w = &g_windows[i].info;
    if (g_drag_id == id) g_drag_id = 0;
    if (before) { before->x = w->x; before->y = w->y; before->w = w->w; before->h = w->h; }
    if (w->maximized) {
        w->x = g_windows[i].restore.x;
        w->y = g_windows[i].restore.y;
        w->w = g_windows[i].restore.w;
        w->h = g_windows[i].restore.h;
        w->maximized = 0;
        w->snapped = 0;
    } else {
        screen_w = framebuffer_get_width();
        screen_h = framebuffer_get_height();
        top = framebuffer_top_bar_height();
        bottom = framebuffer_dock_top();
        /* leave the dock free if there is room for a useful window */
        bottom = bottom > top + 200u ? bottom - 6u : screen_h;
        if (!w->snapped) {          /* a snapped window already has its old rectangle saved */
            g_windows[i].restore.x = w->x;
            g_windows[i].restore.y = w->y;
            g_windows[i].restore.w = w->w;
            g_windows[i].restore.h = w->h;
        }
        w->x = 0;
        w->y = top;
        w->w = screen_w;
        w->h = bottom > top ? bottom - top : 0u;
        w->maximized = 1;
        w->snapped = 0;
    }
    if (after) { after->x = w->x; after->y = w->y; after->w = w->w; after->h = w->h; }
    return 1;
}

/* the screen between the top bar and the dock (same as a maximized window) */
static void work_area(wm_rect_t *a)
{
    uint32_t top = framebuffer_top_bar_height();
    uint32_t bottom = framebuffer_dock_top();
    uint32_t screen_h = framebuffer_get_height();
    bottom = bottom > top + 200u ? bottom - 6u : screen_h;
    a->x = 0;
    a->y = top;
    a->w = framebuffer_get_width();
    a->h = bottom > top ? bottom - top : 0u;
}

int window_manager_snap_rect(wm_snap_t zone, wm_rect_t *out)
{
    wm_rect_t a;
    work_area(&a);
    *out = a;
    if (zone == WM_SNAP_LEFT) {
        out->w = a.w / 2u;
    } else if (zone == WM_SNAP_RIGHT) {
        out->x = a.w / 2u;
        out->w = a.w - a.w / 2u;
    } else if (zone != WM_SNAP_TOP) {
        return -1;
    }
    return 0;
}

wm_snap_t window_manager_snap_zone(uint32_t id, uint32_t px, uint32_t py)
{
    int i = find_id(id);
    wm_snap_t zone = WM_SNAP_NONE;
    wm_rect_t r;
    uint32_t screen_w = framebuffer_get_width();
    if (i < 0 || g_drag_id != id || g_resize_edge != WM_HIT_NONE ||
        g_windows[i].info.maximized)
        return WM_SNAP_NONE;
    if (py < framebuffer_top_bar_height())
        zone = WM_SNAP_TOP;
    else if (px <= 2u)
        zone = WM_SNAP_LEFT;
    else if (px + 28u >= screen_w)       /* a USB pointer stops 24 px short of the edge */
        zone = WM_SNAP_RIGHT;
    if (zone == WM_SNAP_NONE || window_manager_snap_rect(zone, &r) != 0)
        return WM_SNAP_NONE;
    {
        uint32_t min_w = g_windows[i].min_w ? g_windows[i].min_w : DEFAULT_MIN_W;
        uint32_t min_h = g_windows[i].min_h ? g_windows[i].min_h : DEFAULT_MIN_H;
        if (r.w < min_w || r.h < min_h)
            return WM_SNAP_NONE;         /* would be too small to use */
    }
    return zone;
}

int window_manager_is_snapped(uint32_t id)
{
    int i = find_id(id);
    return i >= 0 && g_windows[i].info.snapped;
}

int window_manager_snap(uint32_t id, wm_snap_t zone, wm_rect_t *before, wm_rect_t *after)
{
    int i = find_id(id);
    wm_window_t *w;
    wm_rect_t r;
    if (i < 0 || g_windows[i].info.minimized || g_windows[i].info.maximized)
        return 0;
    if (zone == WM_SNAP_TOP)
        return window_manager_toggle_maximize(id, before, after);
    if (window_manager_snap_rect(zone, &r) != 0)
        return 0;
    w = &g_windows[i].info;
    if (before) { before->x = w->x; before->y = w->y; before->w = w->w; before->h = w->h; }
    if (!w->snapped) {
        g_windows[i].restore.x = w->x;
        g_windows[i].restore.y = w->y;
        g_windows[i].restore.w = w->w;
        g_windows[i].restore.h = w->h;
    }
    w->x = r.x; w->y = r.y; w->w = r.w; w->h = r.h;
    w->snapped = (int)zone;
    if (after) { after->x = w->x; after->y = w->y; after->w = w->w; after->h = w->h; }
    return 1;
}

int window_manager_tab_center(uint32_t id, uint32_t *x, uint32_t *y)
{
    uint32_t i;
    for (i = 0; i < g_tab_count; ++i)
        if (g_tab_ids[i] == id) {
            *x = g_tab_x[i] + g_tab_w[i] / 2u;
            *y = g_tab_y + g_tab_h / 2u;
            return 1;
        }
    return 0;
}

int window_manager_taskbar_hit_test(uint32_t x, uint32_t y, uint32_t *id)
{
    uint32_t i;
    if (y < g_tab_y || y >= g_tab_y + g_tab_h) return 0;
    for (i = 0; i < g_tab_count; ++i)
        if (x >= g_tab_x[i] && x < g_tab_x[i] + g_tab_w[i]) {
            if (id) *id = g_tab_ids[i];
            return 1;
        }
    return 0;
}

void window_manager_draw_taskbar(void)
{
    uint32_t width, height, scale, bar_h, status_w, center_w;
    uint32_t start_x, end_x, gap = 4u, tab_w = 36u, i;
    uint32_t bg, border, active, text, muted, dim;
    g_tab_count = 0;
    if (!framebuffer_is_available() || !g_count) return;
    width = framebuffer_get_width();
    height = framebuffer_get_height();
    scale = (height >= 600u && width >= 600u) ? 2u : 1u;
    bar_h = height / 18u;
    if (bar_h < 30u) bar_h = 30u;
    if (bar_h > 50u) bar_h = 50u;
    status_w = 12u * 6u * scale + 8u;
    center_w = 11u * 6u * scale + 22u;
    start_x = (width - center_w) / 2u + center_w + 10u;
    end_x = width > status_w + 12u ? width - status_w - 12u : width;
    if (end_x <= start_x) return;
    while (tab_w > 22u && g_count * tab_w + (g_count - 1u) * gap > end_x - start_x)
        --tab_w;
    if (g_count * tab_w + (g_count - 1u) * gap > end_x - start_x) return;
    bg = framebuffer_rgb(14u, 22u, 38u);
    border = framebuffer_rgb(72u, 91u, 122u);
    active = framebuffer_rgb(22u, 203u, 220u);
    text = framebuffer_rgb(232u, 239u, 252u);
    muted = framebuffer_rgb(143u, 158u, 184u);
    dim = framebuffer_rgb(86u, 98u, 122u);
    g_tab_y = (bar_h - 24u) / 2u;
    g_tab_h = 24u;
    /* tabs keep creation order, so they do not jump around when the focus
     * changes */
    for (i = 0; i < g_count; ++i) {
        const wm_window_t *win = &g_windows[i].info;
        uint32_t x = start_x + i * (tab_w + gap);
        uint32_t color;
        char label[3];
        int focused = win->id == g_focused && !win->minimized;
        g_tab_x[i] = x;
        g_tab_w[i] = tab_w;
        g_tab_ids[i] = win->id;
        color = focused ? active : border;
        framebuffer_fill_rect(x, g_tab_y, tab_w, g_tab_h, bg);
        draw_outline(x, g_tab_y, tab_w, g_tab_h, color);
        label[0] = (char)('0' + i + 1u);
        label[1] = win->type == WM_WINDOW_FILES ? 'F' :
                   win->type == WM_WINDOW_CALCULATOR ? 'C' :
                   win->type == WM_WINDOW_DOCS ? 'D' :
                   win->type == WM_WINDOW_CLOCK ? 'K' : 'T';
        label[2] = '\0';
        framebuffer_draw_text(x + (tab_w - 12u) / 2u,
                              g_tab_y + (g_tab_h - 7u * scale) / 2u,
                              label, scale,
                              focused ? text : (win->minimized ? dim : muted));
        if (focused)
            framebuffer_fill_rect(x + 5u, g_tab_y + g_tab_h - 3u,
                                  tab_w - 10u, 2u, active);
        else if (win->minimized)   /* a dot under a minimized window */
            framebuffer_fill_rect(x + tab_w / 2u - 2u, g_tab_y + g_tab_h - 4u,
                                  4u, 2u, dim);
        ++g_tab_count;
    }
}
