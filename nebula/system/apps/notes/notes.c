/*
 *  NebulaOS Notes
 *
 *  Full-screen notes app: sidebar (All / Favorites / Trash / Tags), a list of
 *  note cards and an editor pane, drawn as one rounded window.
 *
 *  Every note is a plain .txt file in /home/Documents/Notes. Deleted notes
 *  move to Notes/.trash. Favorites and tags live in Notes/.notes_meta.
 *  The first lines of a note give its card title and preview.
 *
 *  Text uses a small Markdown subset in the reading view:
 *      # Heading   - bullet   - [ ] todo   - [x] done   > quote   ---   **bold**
 *  Click a checkbox in the reading view to tick it.
 *
 *  Keys: Ctrl+S save  Ctrl+N new  Ctrl+F search  Ctrl+Z undo  Ctrl+Y redo
 *        Ctrl+B bold  Esc leave edit / close.  Text is ASCII (other bytes are
 *  kept in the file and drawn as '?').
 */

#include "notes.h"
#include "../../include/framebuffer.h"
#include "../../include/fs.h"
#include "../../include/string.h"
#include "../../include/ui_font.h"

extern int fs_on_disk(void);
extern int fs_copy_file(const char *from, const char *to);

#define DIR_HOME   "/home"
#define DIR_DOCS   "/home/Documents"
#define DIR_NOTES  "/home/Documents/Notes"
#define DIR_TRASH  "/home/Documents/Notes/.trash"
#define META_FILE  "/home/Documents/Notes/.notes_meta"

#define TEXT_MAX   8192u
#define NOTES_MAX  64u
#define META_MAX   8192u
#define MAX_VL     (TEXT_MAX + 2u)
#define UNDO_N     16u
#define QUERY_MAX  24u
#define MAX_CHECKS 48u

#define FH         ((uint32_t)UI_FONT_HEIGHT)
#define LINE_H     (FH + 7u)
#define INDENT     26u

/* redraw regions */
#define R_FRAME    0x01u    /* background, window, dividers (full repaint) */
#define R_HEAD     0x02u    /* title bar and search box */
#define R_SIDE     0x04u
#define R_LIST     0x08u
#define R_PHEAD    0x10u    /* title, buttons, tag, stats */
#define R_CONTENT  0x20u
#define R_TOOL     0x40u
#define R_ALL      0x7Fu

/* palette (dark blue with a cyan accent) */
#define C_WIN     framebuffer_rgb(10u, 15u, 29u)
#define C_SIDE    framebuffer_rgb(13u, 19u, 36u)
#define C_LISTBG  framebuffer_rgb(11u, 17u, 32u)
#define C_CARD    framebuffer_rgb(20u, 28u, 48u)
#define C_CARDSEL framebuffer_rgb(17u, 38u, 70u)
#define C_FIELD   framebuffer_rgb(17u, 25u, 44u)
#define C_LINE    framebuffer_rgb(30u, 41u, 68u)
#define C_BORDER  framebuffer_rgb(48u, 62u, 104u)
#define C_TEXT    framebuffer_rgb(232u, 238u, 250u)
#define C_MUTED   framebuffer_rgb(138u, 150u, 176u)
#define C_ACCENT  framebuffer_rgb(24u, 160u, 251u)
#define C_ACCENTD framebuffer_rgb(26u, 86u, 140u)
#define C_STAR    framebuffer_rgb(255u, 196u, 61u)
#define C_DANGER  framebuffer_rgb(205u, 62u, 86u)
#define C_WHITE   framebuffer_rgb(255u, 255u, 255u)

/* tags: 0 = none, 1..4 */
static const char *const TAG_NAME[5] = { "No tag", "Work", "Personal", "Projects", "Ideas" };
static const uint8_t TAG_RGB[5][3] = {
    { 138, 150, 176 }, { 40, 150, 255 }, { 150, 92, 240 }, { 46, 200, 120 }, { 255, 150, 48 }
};

/* sidebar filters */
enum { F_ALL, F_FAV, F_TRASH, F_TAG1, F_TAG2, F_TAG3, F_TAG4, F_COUNT };

/* ---- data ----------------------------------------------------------- */
typedef struct {
    char     name[FS_NAME_MAX];
    uint32_t size;
    uint8_t  fav, tag, trashed, empty;
    char     title[40];
    char     p1[64];
    char     p2[64];
} note_t;

static note_t   g_notes[NOTES_MAX];
static uint32_t g_ncount;
static uint16_t g_view[NOTES_MAX];
static uint32_t g_vcount;
static int      g_cur = -1;                 /* index into g_notes */
static uint32_t c_all, c_fav, c_trash, c_tag[4];

static int      g_open;
static uint32_t g_redraw;
static int      g_filter;
static char     g_query[QUERY_MAX];
static uint32_t g_qlen;
static int      g_search_focus;
static int      g_focus_list;               /* wheel scrolls the list */
static uint32_t g_list_scroll;
static char     g_status[40];

static char     g_text[TEXT_MAX];
static uint32_t g_len, g_cursor, g_scroll;
static int      g_editing, g_dirty, g_locked;

/* edit-mode word wrap */
static uint16_t g_line_start[MAX_VL];
static uint32_t g_lines;

/* reading-mode layout */
typedef struct { uint16_t start, end, aux; uint8_t kind, flags; } vline_t;
enum { VK_TEXT, VK_HEAD, VK_TODO, VK_DONE, VK_BULLET, VK_QUOTE, VK_RULE, VK_BLANK };
#define VF_FIRST 1u
#define VF_BOLD  2u
static vline_t  g_vl[MAX_VL];
static uint32_t g_vlines;
typedef struct { uint32_t x, y, w, h, mark; } check_t;
static check_t  g_check[MAX_CHECKS];
static uint32_t g_ncheck;

/* undo / redo */
typedef struct { uint16_t len, cur; char data[TEXT_MAX]; } snap_t;
typedef struct { snap_t s[UNDO_N]; uint32_t top, n; } snapstack_t;
static snapstack_t g_undo, g_redo;
static int      g_last_kind;
static uint32_t g_burst;

/* ---- small helpers -------------------------------------------------- */
static uint32_t clampu(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int is_digit(int c) { return c >= '0' && c <= '9'; }

static void set_status(const char *text)
{
    strncpy(g_status, text, sizeof(g_status) - 1u);
    g_status[sizeof(g_status) - 1u] = '\0';
}

static void utoa10(uint32_t value, char *out)
{
    char digits[12];
    uint32_t n = 0u, i;
    do {
        digits[n++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value && n < sizeof(digits));
    for (i = 0u; i < n; ++i)
        out[i] = digits[n - i - 1u];
    out[n] = '\0';
}

static void append(char *out, uint32_t cap, const char *text)
{
    uint32_t i = (uint32_t)strlen(out), j = 0u;
    while (text[j] && i + 1u < cap)
        out[i++] = text[j++];
    out[i] = '\0';
}

static int is_txt(const char *name)
{
    uint32_t n = (uint32_t)strlen(name);
    return n > 4u && name[n - 4u] == '.' && lower(name[n - 3u]) == 't' &&
           lower(name[n - 2u]) == 'x' && lower(name[n - 1u]) == 't';
}

/* "Note 2" sorts before "Note 10" */
static int natcmp(const char *a, const char *b)
{
    while (*a && *b) {
        if (is_digit(*a) && is_digit(*b)) {
            uint32_t x = 0u, y = 0u;
            while (is_digit(*a)) x = x * 10u + (uint32_t)(*a++ - '0');
            while (is_digit(*b)) y = y * 10u + (uint32_t)(*b++ - '0');
            if (x != y)
                return x < y ? -1 : 1;
        } else {
            int ca = lower((unsigned char)*a), cb = lower((unsigned char)*b);
            if (ca != cb)
                return ca < cb ? -1 : 1;
            ++a;
            ++b;
        }
    }
    return *a ? 1 : (*b ? -1 : 0);
}

static int contains_ci(const char *hay, const char *needle, uint32_t nlen)
{
    uint32_t i, j, hlen = (uint32_t)strlen(hay);
    if (!nlen)
        return 1;
    for (i = 0u; i + nlen <= hlen; ++i) {
        for (j = 0u; j < nlen; ++j)
            if (lower((unsigned char)hay[i + j]) != lower((unsigned char)needle[j]))
                break;
        if (j == nlen)
            return 1;
    }
    return 0;
}

static int starts(const char *t, uint32_t n, const char *prefix)
{
    uint32_t i = 0u;
    while (prefix[i]) {
        if (i >= n || t[i] != prefix[i])
            return 0;
        ++i;
    }
    return 1;
}

/* ---- text rendering (the proportional UI font, like desktop.c) ------ */
static uint32_t g_sw, g_sh;

static uint32_t glyph_of(unsigned char ch)
{
    return (ch >= 32u && ch <= 126u) ? (uint32_t)(ch - 32u) : (uint32_t)('?' - 32);
}

static uint32_t cwb(unsigned char ch, int bold)
{
    if (ch == '\r')
        return 0u;
    return bold ? ui_bold_width[glyph_of(ch)] : ui_regular_width[glyph_of(ch)];
}

static uint32_t str_w(const char *s, int bold)
{
    uint32_t w = 0u;
    while (*s)
        w += cwb((unsigned char)*s++, bold);
    return w;
}

static void blend(uint32_t x, uint32_t y, uint32_t color, uint32_t alpha)
{
    uint32_t under, result = 0u, shift;
    if (!alpha || x >= g_sw || y >= g_sh)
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

static uint32_t draw_glyph(uint32_t x, uint32_t y, unsigned char ch,
                           uint32_t color, int bold)
{
    const uint8_t *widths = bold ? ui_bold_width : ui_regular_width;
    const uint16_t *offsets = bold ? ui_bold_offset : ui_regular_offset;
    const uint8_t *alpha = bold ? ui_bold_alpha : ui_regular_alpha;
    uint32_t g = glyph_of(ch), gx, gy;
    for (gy = 0u; gy < FH; ++gy)
        for (gx = 0u; gx < widths[g]; ++gx)
            blend(x + gx, y + gy, color, alpha[offsets[g] + gy * widths[g] + gx]);
    return widths[g];
}

/* draws `s`, stopping before it would pass max_w pixels; returns width used */
static uint32_t draw_str(uint32_t x, uint32_t y, const char *s, uint32_t max_w,
                         uint32_t color, int bold)
{
    uint32_t used = 0u;
    while (*s) {
        unsigned char ch = (unsigned char)*s;
        uint32_t c = cwb(ch, bold);
        if (used + c > max_w)
            break;
        used += draw_glyph(x + used, y, ch, color, bold);
        ++s;
    }
    return used;
}

static void draw_str_center(uint32_t x, uint32_t y, uint32_t w, const char *s,
                            uint32_t color, int bold)
{
    uint32_t tw = str_w(s, bold);
    draw_str(tw < w ? x + (w - tw) / 2u : x, y, s, w, color, bold);
}

/* ---- shapes --------------------------------------------------------- */
static uint32_t isqrt32(uint32_t v)
{
    uint32_t r = 0u, bit = 1u << 30;
    while (bit > v)
        bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

/* coverage (0..255) of a pixel at (dx4,dy4) quarter-pixels from a circle centre */
static uint32_t cov_corner(int32_t dx4, int32_t dy4, uint32_t edge4)
{
    uint32_t d = isqrt32((uint32_t)(dx4 * dx4 + dy4 * dy4));
    int32_t a = (int32_t)edge4 + 2 - (int32_t)d;
    if (a <= 0)
        return 0u;
    if (a >= 4)
        return 255u;
    return (uint32_t)a * 255u / 4u;
}

static void rrect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t r,
                  uint32_t color)
{
    uint32_t i, j;
    if (!w || !h)
        return;
    if (r * 2u > w) r = w / 2u;
    if (r * 2u > h) r = h / 2u;
    if (!r) {
        framebuffer_fill_rect(x, y, w, h, color);
        return;
    }
    framebuffer_fill_rect(x + r, y, w - 2u * r, h, color);
    if (h > 2u * r) {
        framebuffer_fill_rect(x, y + r, r, h - 2u * r, color);
        framebuffer_fill_rect(x + w - r, y + r, r, h - 2u * r, color);
    }
    for (j = 0u; j < r; ++j) {
        for (i = 0u; i < r; ++i) {
            int32_t dx4 = (int32_t)(4u * r) - 4 * (int32_t)i - 2;
            int32_t dy4 = (int32_t)(4u * r) - 4 * (int32_t)j - 2;
            uint32_t a = cov_corner(dx4, dy4, 4u * r);
            if (!a)
                continue;
            blend(x + i, y + j, color, a);
            blend(x + w - 1u - i, y + j, color, a);
            blend(x + i, y + h - 1u - j, color, a);
            blend(x + w - 1u - i, y + h - 1u - j, color, a);
        }
    }
}

static void rrect_border(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                         uint32_t r, uint32_t border, uint32_t fill)
{
    rrect(x, y, w, h, r, border);
    if (w > 2u && h > 2u)
        rrect(x + 1u, y + 1u, w - 2u, h - 2u, r ? r - 1u : 0u, fill);
}

static void disc(uint32_t x, uint32_t y, uint32_t d, uint32_t color)
{
    uint32_t i, j;
    for (j = 0u; j < d; ++j) {
        for (i = 0u; i < d; ++i) {
            int32_t dx4 = 4 * (int32_t)i + 2 - 2 * (int32_t)d;
            int32_t dy4 = 4 * (int32_t)j + 2 - 2 * (int32_t)d;
            uint32_t a = cov_corner(dx4, dy4, 2u * d);
            if (a)
                blend(x + i, y + j, color, a);
        }
    }
}

static void line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t t,
                 uint32_t color)
{
    int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int32_t dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int32_t sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int32_t err = dx - dy;
    int32_t half = (int32_t)t / 2;
    for (;;) {
        int32_t e2;
        if (x0 - half >= 0 && y0 - half >= 0)
            disc((uint32_t)(x0 - half), (uint32_t)(y0 - half), t, color);
        if (x0 == x1 && y0 == y1)
            break;
        e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx)  { err += dx; y0 += sy; }
    }
}

/* filled polygon, points in a 0..100 box scaled to `size`, 3x3 supersampled */
static void poly(uint32_t x, uint32_t y, uint32_t size, const int8_t *pt,
                 uint32_t n, uint32_t color)
{
    uint32_t i, j, a, b, k;
    for (j = 0u; j < size; ++j) {
        for (i = 0u; i < size; ++i) {
            uint32_t hit = 0u;
            for (b = 0u; b < 3u; ++b) {
                for (a = 0u; a < 3u; ++a) {
                    int32_t u = (int32_t)(((i * 3u + a) * 2u + 1u) * 100u / (size * 6u));
                    int32_t v = (int32_t)(((j * 3u + b) * 2u + 1u) * 100u / (size * 6u));
                    int inside = 0;
                    for (k = 0u; k < n; ++k) {
                        uint32_t m = (k + 1u) % n;
                        int32_t xi = pt[2u * k], yi = pt[2u * k + 1u];
                        int32_t xj = pt[2u * m], yj = pt[2u * m + 1u];
                        if (((yi > v) != (yj > v)) &&
                            (u < (xj - xi) * (v - yi) / (yj - yi) + xi))
                            inside = !inside;
                    }
                    hit += (uint32_t)inside;
                }
            }
            if (hit)
                blend(x + i, y + j, color, hit * 255u / 9u);
        }
    }
}

/* ---- icons ---------------------------------------------------------- */
static const int8_t P_STAR[] = { 50, 4, 62, 37, 98, 39, 70, 60, 79, 94, 50, 75,
                                 21, 94, 30, 60, 2, 39, 38, 37 };
static const int8_t P_HOME[] = { 50, 8, 95, 50, 82, 50, 82, 92, 60, 92, 60, 62,
                                 40, 62, 40, 92, 18, 92, 18, 50, 5, 50 };
static const int8_t P_DOC[]  = { 18, 4, 62, 4, 86, 28, 86, 96, 18, 96 };
static const int8_t P_UNDO[] = { 4, 50, 42, 12, 42, 36, 96, 36, 96, 64, 42, 64, 42, 88 };
static const int8_t P_REDO[] = { 96, 50, 58, 12, 58, 36, 4, 36, 4, 64, 58, 64, 58, 88 };

static void icon_star(uint32_t x, uint32_t y, uint32_t s, uint32_t color)
{
    poly(x, y, s, P_STAR, 10u, color);
}

static void icon_check(uint32_t x, uint32_t y, uint32_t s, uint32_t color)
{
    int32_t px = (int32_t)x, py = (int32_t)y, u = (int32_t)s;
    line(px + u * 18 / 100, py + u * 54 / 100, px + u * 40 / 100, py + u * 76 / 100, 2u, color);
    line(px + u * 40 / 100, py + u * 76 / 100, px + u * 82 / 100, py + u * 26 / 100, 2u, color);
}

static void icon_plus(uint32_t x, uint32_t y, uint32_t s, uint32_t color)
{
    uint32_t m = s / 2u;
    framebuffer_fill_rect(x + m - 1u, y + 2u, 2u, s - 4u, color);
    framebuffer_fill_rect(x + 2u, y + m - 1u, s - 4u, 2u, color);
}

static void icon_x(uint32_t x, uint32_t y, uint32_t s, uint32_t color)
{
    line((int32_t)x + 3, (int32_t)y + 3, (int32_t)(x + s) - 4, (int32_t)(y + s) - 4, 2u, color);
    line((int32_t)(x + s) - 4, (int32_t)y + 3, (int32_t)x + 3, (int32_t)(y + s) - 4, 2u, color);
}

static void icon_trash(uint32_t x, uint32_t y, uint32_t s, uint32_t color)
{
    uint32_t w = s * 70u / 100u, ox = x + (s - w) / 2u;
    framebuffer_fill_rect(x + s * 12u / 100u, y + s * 18u / 100u, s * 76u / 100u, 2u, color);
    framebuffer_fill_rect(x + s * 38u / 100u, y + s * 8u / 100u, s * 24u / 100u, 2u, color);
    rrect(ox, y + s * 26u / 100u, w, s * 66u / 100u, 3u, color);
    framebuffer_fill_rect(x + s * 40u / 100u, y + s * 38u / 100u, 1u, s * 40u / 100u, C_WIN);
    framebuffer_fill_rect(x + s * 58u / 100u, y + s * 38u / 100u, 1u, s * 40u / 100u, C_WIN);
}

static void icon_search(uint32_t x, uint32_t y, uint32_t s, uint32_t color, uint32_t bg)
{
    uint32_t d = s * 68u / 100u;
    disc(x, y, d, color);
    disc(x + 2u, y + 2u, d - 4u, bg);
    line((int32_t)(x + d) - 2, (int32_t)(y + d) - 2, (int32_t)(x + s) - 2, (int32_t)(y + s) - 2, 2u, color);
}

static void icon_doc(uint32_t x, uint32_t y, uint32_t s, uint32_t color)
{
    poly(x, y, s, P_DOC, 5u, color);
    framebuffer_fill_rect(x + s * 30u / 100u, y + s * 52u / 100u, s * 40u / 100u, 1u, C_CARD);
    framebuffer_fill_rect(x + s * 30u / 100u, y + s * 68u / 100u, s * 40u / 100u, 1u, C_CARD);
}

/* ---- geometry ------------------------------------------------------- */
typedef struct {
    uint32_t px, py, pw, ph, head_h, body_y, body_h;
    uint32_t side_x, side_w, list_x, list_w, pane_x, pane_w;
    uint32_t search_x, search_y, search_w, search_h;
    uint32_t close_x, close_y, close_s;
    uint32_t new_x, new_y, new_w, new_h;
    uint32_t cards_y, card_h, cards_vis;
    uint32_t phead_h;
    uint32_t cx, cy, cw, ch, tool_y, rows;
    uint32_t radius;
    int      compact;
} geom_t;
static geom_t G;

typedef struct { uint32_t x, y, w, h; } rect_t;

static int in_rect(const rect_t *r, uint32_t x, uint32_t y)
{
    return r->w && x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static void update_geometry(void)
{
    uint32_t m, avail;
    g_sw = framebuffer_get_width();
    g_sh = framebuffer_get_height();
    m = g_sw >= 900u ? 12u : 6u;
    G.compact = g_sw < 760u;
    G.radius = 16u;
    G.px = m; G.py = m; G.pw = g_sw - 2u * m; G.ph = g_sh - 2u * m;
    G.head_h = 56u;
    G.body_y = G.py + G.head_h;
    G.body_h = G.ph - G.head_h;
    G.side_x = G.px;
    G.side_w = G.compact ? 56u : clampu(G.pw * 18u / 100u, 150u, 230u);
    G.list_x = G.side_x + G.side_w;
    G.list_w = clampu(G.pw * 27u / 100u, 170u, 360u);
    G.pane_x = G.list_x + G.list_w;
    G.pane_w = G.pw - G.side_w - G.list_w;

    G.search_h = 34u;
    G.search_y = G.py + 11u;
    avail = G.pw > 270u ? G.pw - 270u : 60u;
    G.search_w = clampu(G.pw / 3u, 60u, 340u);
    if (G.search_w > avail) G.search_w = avail;
    G.search_x = G.px + (G.pw - G.search_w) / 2u;
    if (G.search_x < G.px + 190u) G.search_x = G.px + 190u;
    if (G.search_x + G.search_w > G.px + G.pw - 70u)
        G.search_x = G.px + G.pw - 70u - G.search_w;
    G.close_s = 34u;
    G.close_x = G.px + G.pw - 18u - G.close_s;
    G.close_y = G.py + 11u;

    G.new_x = G.list_x + 14u;
    G.new_y = G.body_y + 14u;
    G.new_w = G.list_w - 28u;
    G.new_h = 36u;
    G.cards_y = G.new_y + G.new_h + 12u;
    G.card_h = 24u + 4u * (FH + 2u);
    G.cards_vis = G.body_h > (G.cards_y - G.body_y) + 6u
                  ? (G.body_h - (G.cards_y - G.body_y) - 6u) / (G.card_h + 8u) : 1u;
    if (!G.cards_vis) G.cards_vis = 1u;

    G.phead_h = 84u;
    G.cx = G.pane_x + 20u;
    G.cy = G.body_y + G.phead_h;
    G.cw = G.pane_w > 72u ? G.pane_w - 52u : 20u;
    G.tool_y = G.body_y + G.body_h - 50u;
    G.ch = G.tool_y > G.cy + 8u ? G.tool_y - G.cy - 8u : LINE_H;
    G.rows = G.ch / LINE_H;
    if (!G.rows) G.rows = 1u;
}

/* ---- note files ----------------------------------------------------- */
static void note_path(const note_t *n, char *out, uint32_t cap)
{
    out[0] = '\0';
    append(out, cap, n->trashed ? DIR_TRASH "/" : DIR_NOTES "/");
    append(out, cap, n->name);
}

static void path_in(const char *dir, const char *name, char *out, uint32_t cap)
{
    out[0] = '\0';
    append(out, cap, dir);
    append(out, cap, "/");
    append(out, cap, name);
}

/* title / two preview lines from raw note text */
static uint32_t clean_line(const char *s, uint32_t n, char *out, uint32_t cap)
{
    uint32_t i = 0u, o = 0u;
    while (i < n && (s[i] == ' ' || s[i] == '\t'))
        ++i;
    if (n - i >= 2u && s[i] == '#') {
        while (i < n && s[i] == '#') ++i;
        while (i < n && s[i] == ' ') ++i;
    } else if (n - i >= 6u && s[i] == '-' && s[i + 1u] == ' ' && s[i + 2u] == '[' &&
               s[i + 4u] == ']' && s[i + 5u] == ' ') {
        i += 6u;
    } else if (n - i >= 2u && (s[i] == '-' || s[i] == '*' || s[i] == '>') &&
               s[i + 1u] == ' ') {
        i += 2u;
    }
    while (i < n && o + 1u < cap) {
        unsigned char c = (unsigned char)s[i];
        if (c == '*' && i + 1u < n && s[i + 1u] == '*') { i += 2u; continue; }
        if (c == '\r') { ++i; continue; }
        out[o++] = (c >= 32u && c <= 126u) ? (char)c : '?';
        ++i;
    }
    out[o] = '\0';
    return o;
}

static void derive(note_t *n, const char *buf, uint32_t len)
{
    uint32_t i = 0u, which = 0u;
    n->title[0] = n->p1[0] = n->p2[0] = '\0';
    while (i <= len && which < 3u) {
        uint32_t le = i, m;
        char tmp[64];
        while (le < len && buf[le] != '\n')
            ++le;
        m = clean_line(buf + i, le - i, tmp, sizeof(tmp));
        if (m) {
            char *dst = which == 0u ? n->title : (which == 1u ? n->p1 : n->p2);
            uint32_t cap = which == 0u ? sizeof(n->title) : sizeof(n->p1);
            strncpy(dst, tmp, cap - 1u);
            dst[cap - 1u] = '\0';
            ++which;
        }
        if (le >= len)
            break;
        i = le + 1u;
    }
    n->empty = which == 0u;
}

static void head_read(note_t *n)
{
    char path[160], buf[512];
    int fd, len = 0;
    note_path(n, path, sizeof(path));
    fd = fs_open(path);
    if (fd >= 0) {
        len = fs_read(fd, buf, (int)sizeof(buf) - 1);
        (void)fs_close(fd);
    }
    if (len < 0)
        len = 0;
    buf[len] = '\0';
    derive(n, buf, (uint32_t)len);
}

static void scan_dir(const char *dir, int trashed)
{
    static fs_dirent_t ents[FS_DIRENT_MAX];
    int n = fs_readdir(dir, ents, FS_DIRENT_MAX), i;
    for (i = 0; i < n && g_ncount < NOTES_MAX; ++i) {
        note_t *nt;
        if (ents[i].type == FS_TYPE_DIR || !is_txt(ents[i].name))
            continue;
        nt = &g_notes[g_ncount];
        memset(nt, 0, sizeof(*nt));
        strncpy(nt->name, ents[i].name, FS_NAME_MAX - 1u);
        nt->size = ents[i].size;
        nt->trashed = (uint8_t)trashed;
        head_read(nt);
        ++g_ncount;
    }
}

static void meta_load(void)
{
    static char buf[META_MAX];
    int fd = fs_open(META_FILE), len = 0;
    uint32_t i = 0u;
    if (fd < 0)
        return;
    len = fs_read(fd, buf, (int)META_MAX - 1);
    (void)fs_close(fd);
    if (len <= 0)
        return;
    buf[len] = '\0';
    while (i < (uint32_t)len) {
        uint32_t e = i, a = 0u, b = 0u, k;
        while (e < (uint32_t)len && buf[e] != '\n')
            ++e;
        buf[e] = '\0';
        for (k = i; k < e && !a; ++k)
            if (buf[k] == '|') a = k;
        for (k = a + 1u; a && k < e && !b; ++k)
            if (buf[k] == '|') b = k;
        if (a && b && b + 1u < e + 1u) {
            buf[a] = '\0';
            for (k = 0u; k < g_ncount; ++k) {
                if (strcmp(g_notes[k].name, buf + i) == 0) {
                    g_notes[k].fav = buf[a + 1u] == '1';
                    g_notes[k].tag = (uint8_t)(buf[b + 1u] >= '0' && buf[b + 1u] <= '4'
                                               ? buf[b + 1u] - '0' : 0);
                }
            }
        }
        i = e + 1u;
    }
}

static void meta_save(void)
{
    static char buf[META_MAX];
    uint32_t i, used = 0u;
    for (i = 0u; i < g_ncount; ++i) {
        const note_t *n = &g_notes[i];
        uint32_t k, nl = (uint32_t)strlen(n->name);
        int ok = 1;
        if (!n->fav && !n->tag)
            continue;
        for (k = 0u; k < nl; ++k)
            if (n->name[k] == '|' || n->name[k] == '\n')
                ok = 0;
        if (!ok || used + nl + 6u >= META_MAX)
            continue;
        memmove(buf + used, n->name, nl);
        used += nl;
        buf[used++] = '|';
        buf[used++] = n->fav ? '1' : '0';
        buf[used++] = '|';
        buf[used++] = (char)('0' + n->tag);
        buf[used++] = '\n';
    }
    (void)fs_write_data(META_FILE, buf, (int)used);
}

static void count_notes(void)
{
    uint32_t i;
    c_all = c_fav = c_trash = 0u;
    c_tag[0] = c_tag[1] = c_tag[2] = c_tag[3] = 0u;
    for (i = 0u; i < g_ncount; ++i) {
        const note_t *n = &g_notes[i];
        if (n->trashed) {
            ++c_trash;
            continue;
        }
        ++c_all;
        if (n->fav) ++c_fav;
        if (n->tag) ++c_tag[n->tag - 1u];
    }
}

static int note_visible(const note_t *n)
{
    char hay[FS_NAME_MAX];
    if (g_filter == F_TRASH ? !n->trashed : n->trashed)
        return 0;
    if (g_filter == F_FAV && !n->fav)
        return 0;
    if (g_filter >= F_TAG1 && n->tag != g_filter - F_TAG1 + 1)
        return 0;
    if (g_qlen) {
        strcpy(hay, n->name);
        if (!contains_ci(n->title, g_query, g_qlen) &&
            !contains_ci(n->p1, g_query, g_qlen) &&
            !contains_ci(n->p2, g_query, g_qlen) &&
            !contains_ci(hay, g_query, g_qlen))
            return 0;
    }
    return 1;
}

/* the list can shrink (search, filter, delete): never scroll past its end */
static void clamp_list_scroll(void)
{
    uint32_t max = g_vcount > G.cards_vis ? g_vcount - G.cards_vis : 0u;
    if (g_list_scroll > max)
        g_list_scroll = max;
}

static void build_view(void)
{
    uint32_t i;
    g_vcount = 0u;
    for (i = 0u; i < g_ncount; ++i)
        if (note_visible(&g_notes[i]))
            g_view[g_vcount++] = (uint16_t)i;
    clamp_list_scroll();
}

static int view_pos_of(int idx)
{
    uint32_t i;
    for (i = 0u; i < g_vcount; ++i)
        if ((int)g_view[i] == idx)
            return (int)i;
    return -1;
}

static void keep_list_visible(void)
{
    int pos = view_pos_of(g_cur);
    if (pos < 0)
        return;
    if ((uint32_t)pos < g_list_scroll)
        g_list_scroll = (uint32_t)pos;
    else if ((uint32_t)pos >= g_list_scroll + G.cards_vis)
        g_list_scroll = (uint32_t)pos - G.cards_vis + 1u;
}

/* ---- text layout ---------------------------------------------------- */
static void relayout_edit(void)
{
    uint32_t i, w = 0u, start = 0u, last_space = 0u;
    int have_space = 0;

    g_lines = 0u;
    g_line_start[g_lines++] = 0u;
    for (i = 0u; i < g_len; ++i) {
        unsigned char ch = (unsigned char)g_text[i];
        uint32_t c;
        if (ch == '\n') {
            g_line_start[g_lines++] = (uint16_t)(i + 1u);
            start = i + 1u;
            w = 0u;
            have_space = 0;
            continue;
        }
        c = cwb(ch, 0);
        if (w + c > G.cw && i > start) {
            uint32_t brk = have_space ? last_space + 1u : i, k;
            g_line_start[g_lines++] = (uint16_t)brk;
            start = brk;
            w = 0u;
            have_space = 0;
            for (k = brk; k < i; ++k) {
                w += cwb((unsigned char)g_text[k], 0);
                if (g_text[k] == ' ') { have_space = 1; last_space = k; }
            }
        }
        w += c;
        if (ch == ' ') { have_space = 1; last_space = i; }
    }
}

static void parse_block(uint32_t ls, uint32_t le, uint32_t *kind, uint32_t *cs,
                        uint32_t *aux)
{
    uint32_t n = le - ls;
    const char *t = g_text + ls;
    *kind = VK_TEXT;
    *cs = ls;
    *aux = 0u;
    if (!n) { *kind = VK_BLANK; return; }
    if (n >= 3u) {
        uint32_t k = 0u;
        while (k < n && t[k] == '-') ++k;
        if (k == n) { *kind = VK_RULE; return; }
    }
    if (n >= 2u && t[0] == '#') {
        uint32_t k = 0u;
        while (k < n && t[k] == '#' && k < 3u) ++k;
        if (k < n && t[k] == ' ') { *kind = VK_HEAD; *cs = ls + k + 1u; return; }
    }
    if (n >= 6u && t[0] == '-' && t[1] == ' ' && t[2] == '[' && t[4] == ']' &&
        t[5] == ' ' && (t[3] == ' ' || t[3] == 'x' || t[3] == 'X')) {
        *kind = t[3] == ' ' ? VK_TODO : VK_DONE;
        *cs = ls + 6u;
        *aux = ls + 3u;
        return;
    }
    if (n >= 2u && (t[0] == '-' || t[0] == '*') && t[1] == ' ') {
        *kind = VK_BULLET; *cs = ls + 2u; return;
    }
    if (n >= 2u && t[0] == '>' && t[1] == ' ') {
        *kind = VK_QUOTE; *cs = ls + 2u; return;
    }
}

static void emit_vl(uint32_t start, uint32_t end, uint32_t kind, uint32_t flags,
                    uint32_t aux)
{
    if (g_vlines >= MAX_VL)
        return;
    g_vl[g_vlines].start = (uint16_t)start;
    g_vl[g_vlines].end = (uint16_t)end;
    g_vl[g_vlines].aux = (uint16_t)aux;
    g_vl[g_vlines].kind = (uint8_t)kind;
    g_vl[g_vlines].flags = (uint8_t)flags;
    ++g_vlines;
}

static void layout_block(uint32_t cs, uint32_t le, uint32_t kind, uint32_t aux,
                         uint32_t avail)
{
    uint32_t i = cs, ls = cs, w = 0u, last_space = 0u, k;
    int have_space = 0, tb = 0, ltb = 0, hb = kind == VK_HEAD, first = 1;

    while (i < le) {
        unsigned char ch = (unsigned char)g_text[i];
        uint32_t c;
        if (ch == '*' && i + 1u < le && g_text[i + 1u] == '*') {
            tb ^= 1;
            i += 2u;
            continue;
        }
        c = cwb(ch, hb || tb);
        if (w + c > avail && i > ls) {
            uint32_t brk = have_space ? last_space + 1u : i;
            int ntb = ltb, t2;
            for (k = ls; k < brk;) {
                if (g_text[k] == '*' && k + 1u < le && g_text[k + 1u] == '*') {
                    ntb ^= 1;
                    k += 2u;
                } else {
                    ++k;
                }
            }
            emit_vl(ls, brk, kind, (first ? VF_FIRST : 0u) | (ltb ? VF_BOLD : 0u), aux);
            first = 0;
            ls = brk;
            ltb = ntb;
            w = 0u;
            have_space = 0;
            t2 = ntb;
            for (k = brk; k < i;) {
                if (g_text[k] == '*' && k + 1u < le && g_text[k + 1u] == '*') {
                    t2 ^= 1;
                    k += 2u;
                    continue;
                }
                w += cwb((unsigned char)g_text[k], hb || t2);
                if (g_text[k] == ' ') { have_space = 1; last_space = k; }
                ++k;
            }
        }
        w += c;
        if (ch == ' ') { have_space = 1; last_space = i; }
        ++i;
    }
    emit_vl(ls, le, kind, (first ? VF_FIRST : 0u) | (ltb ? VF_BOLD : 0u), aux);
}

static void relayout_view(void)
{
    uint32_t i = 0u;
    g_vlines = 0u;
    for (;;) {
        uint32_t ls = i, le = i, kind, cs, aux, avail;
        while (le < g_len && g_text[le] != '\n')
            ++le;
        parse_block(ls, le, &kind, &cs, &aux);
        avail = (kind == VK_TODO || kind == VK_DONE || kind == VK_BULLET ||
                 kind == VK_QUOTE) ? (G.cw > INDENT ? G.cw - INDENT : 10u) : G.cw;
        if (kind == VK_RULE || kind == VK_BLANK)
            emit_vl(cs, le, kind, VF_FIRST, 0u);
        else
            layout_block(cs, le, kind, aux, avail);
        if (le >= g_len)
            break;
        i = le + 1u;
    }
}

static void relayout(void)
{
    if (g_editing)
        relayout_edit();
    else
        relayout_view();
}

static uint32_t total_lines(void)
{
    return g_editing ? g_lines : g_vlines;
}

static uint32_t line_end_edit(uint32_t l)
{
    return l + 1u < g_lines ? g_line_start[l + 1u] : g_len;
}

static uint32_t line_of(uint32_t index)
{
    uint32_t l = 0u;
    while (l + 1u < g_lines && g_line_start[l + 1u] <= index)
        ++l;
    return l;
}

static void clamp_scroll(void)
{
    uint32_t total = total_lines(), max = total > G.rows ? total - G.rows : 0u;
    if (g_scroll > max)
        g_scroll = max;
}

static void keep_cursor_visible(void)
{
    uint32_t l = line_of(g_cursor);
    if (l < g_scroll)
        g_scroll = l;
    else if (l >= g_scroll + G.rows)
        g_scroll = l - G.rows + 1u;
}

/* ---- undo / redo ---------------------------------------------------- */
static void ss_push(snapstack_t *st)
{
    snap_t *e = &st->s[st->top];
    memmove(e->data, g_text, g_len + 1u);
    e->len = (uint16_t)g_len;
    e->cur = (uint16_t)g_cursor;
    st->top = (st->top + 1u) % UNDO_N;
    if (st->n < UNDO_N)
        ++st->n;
}

static int ss_pop(snapstack_t *st)
{
    snap_t *e;
    if (!st->n)
        return 0;
    st->top = (st->top + UNDO_N - 1u) % UNDO_N;
    --st->n;
    e = &st->s[st->top];
    memmove(g_text, e->data, (uint32_t)e->len + 1u);
    g_len = e->len;
    g_cursor = e->cur;
    return 1;
}

static void history_clear(void)
{
    g_undo.n = g_undo.top = 0u;
    g_redo.n = g_redo.top = 0u;
    g_last_kind = 0;
    g_burst = 0u;
}

/* kind: 1 typing, 2 deleting, 3 anything else (always its own step) */
static void checkpoint(int kind)
{
    if (kind == 3 || kind != g_last_kind || ++g_burst >= 12u) {
        ss_push(&g_undo);
        g_burst = 0u;
    }
    g_redo.n = g_redo.top = 0u;
    g_last_kind = kind;
}

/* ---- loading and saving the open note ------------------------------- */
static void refresh_current_preview(void)
{
    note_t *n;
    if (g_cur < 0)
        return;
    n = &g_notes[g_cur];
    derive(n, g_text, g_len > 511u ? 511u : g_len);
    n->size = g_len;
}

static void load_text(void)
{
    char path[160];
    int fd, length = 0;

    g_len = g_cursor = g_scroll = 0u;
    g_dirty = g_locked = 0;
    g_editing = 0;
    g_text[0] = '\0';
    history_clear();
    if (g_cur >= 0) {
        note_t *n = &g_notes[g_cur];
        note_path(n, path, sizeof(path));
        fd = fs_open(path);
        length = fd < 0 ? -1 : fs_read(fd, g_text, (int)TEXT_MAX - 1);
        if (fd >= 0)
            (void)fs_close(fd);
        if (length < 0) {
            length = 0;
            g_locked = 1;
            set_status("Cannot read this note");
        } else if (n->size > TEXT_MAX - 1u) {
            g_locked = 1;
            set_status("Too large to edit (read only)");
        }
        g_len = (uint32_t)length;
        g_text[g_len] = '\0';
        if (n->trashed)
            g_locked = 1;
    }
    relayout();
}

static int save_note(void)
{
    char path[160];
    if (g_cur < 0 || g_notes[g_cur].trashed)
        return -1;
    if (g_locked) {
        set_status("Read only: cannot save");
        return -1;
    }
    note_path(&g_notes[g_cur], path, sizeof(path));
    if (fs_write_data(path, g_text, (int)g_len) < 0) {
        set_status("Save failed");
        return -1;
    }
    g_notes[g_cur].size = g_len;
    g_dirty = 0;
    set_status("Saved");
    return 0;
}

static void autosave(void)
{
    if (g_dirty && g_cur >= 0 && !g_locked)
        (void)save_note();
}

static void open_index(int idx)
{
    g_cur = idx;
    g_status[0] = '\0';
    load_text();
    keep_list_visible();
}

/* reread both folders; keep the same note open when it still exists */
static void rescan(const char *keep, int keep_trashed)
{
    uint32_t a, b;
    int found = -1;
    g_ncount = 0u;
    scan_dir(DIR_NOTES, 0);
    scan_dir(DIR_TRASH, 1);
    for (a = 1u; a < g_ncount; ++a) {                 /* live first, newest first */
        note_t tmp = g_notes[a];
        for (b = a; b > 0u; --b) {
            const note_t *p = &g_notes[b - 1u];
            int before = p->trashed != tmp.trashed ? p->trashed > tmp.trashed
                                                   : natcmp(p->name, tmp.name) < 0;
            if (!before)
                break;
            g_notes[b] = g_notes[b - 1u];
        }
        g_notes[b] = tmp;
    }
    meta_load();
    count_notes();
    build_view();
    if (keep)
        for (a = 0u; a < g_ncount; ++a)
            if (g_notes[a].trashed == keep_trashed && strcmp(g_notes[a].name, keep) == 0)
                found = (int)a;
    if (found < 0 && g_vcount)
        found = (int)g_view[0];
    open_index(found);
}

static int ensure_dir(const char *path)
{
    fs_stat_t st;
    if (fs_stat(path, &st) == 0)
        return 0;
    return fs_mkdir(path) < 0 ? -1 : 0;
}

static void make_unique_name(char *name, uint32_t cap)
{
    uint32_t n;
    for (n = 1u; n < 1000u; ++n) {
        char num[12], path[160];
        fs_stat_t st;
        name[0] = '\0';
        append(name, cap, "Note ");
        utoa10(n, num);
        append(name, cap, num);
        append(name, cap, ".txt");
        path_in(DIR_NOTES, name, path, sizeof(path));
        if (fs_stat(path, &st) < 0)
            return;
    }
}

/* ---- actions -------------------------------------------------------- */
static void new_note(void)
{
    char name[FS_NAME_MAX], path[160];
    int idx = -1;
    uint32_t i;
    autosave();
    if (g_ncount >= NOTES_MAX) {
        set_status("Too many notes");
        return;
    }
    if (g_filter == F_TRASH)
        g_filter = F_ALL;
    g_qlen = 0u;
    g_query[0] = '\0';
    make_unique_name(name, sizeof(name));
    path_in(DIR_NOTES, name, path, sizeof(path));
    if (fs_create(path, "") < 0) {
        set_status("Cannot create note");
        return;
    }
    rescan(name, 0);
    for (i = 0u; i < g_ncount; ++i)
        if (!g_notes[i].trashed && strcmp(g_notes[i].name, name) == 0)
            idx = (int)i;
    if (idx >= 0) {
        if (g_filter == F_FAV)
            g_notes[idx].fav = 1;
        if (g_filter >= F_TAG1)
            g_notes[idx].tag = (uint8_t)(g_filter - F_TAG1 + 1);
        meta_save();
        count_notes();
        build_view();
        open_index(idx);
        g_editing = 1;
        relayout();
    }
    set_status("New note");
}

static int move_note(int idx, int to_trash)
{
    char from[160], to[160], name[FS_NAME_MAX];
    fs_stat_t st;
    note_t *n = &g_notes[idx];
    if (to_trash && ensure_dir(DIR_TRASH) < 0)
        return -1;
    strcpy(name, n->name);
    note_path(n, from, sizeof(from));
    path_in(to_trash ? DIR_TRASH : DIR_NOTES, name, to, sizeof(to));
    if (fs_stat(to, &st) == 0) {
        if (to_trash) {
            (void)fs_delete(to);
        } else {
            make_unique_name(name, sizeof(name));
            path_in(DIR_NOTES, name, to, sizeof(to));
        }
    }
    if (fs_copy_file(from, to) < 0)
        return -1;
    (void)fs_delete(from);
    if (strcmp(name, n->name) != 0) {      /* restored under a new name */
        uint8_t fav = n->fav, tag = n->tag;
        strcpy(n->name, name);
        n->fav = fav;
        n->tag = tag;
    }
    n->trashed = (uint8_t)to_trash;
    return 0;
}

static void trash_current(void)
{
    char keep[FS_NAME_MAX];
    if (g_cur < 0 || g_notes[g_cur].trashed)
        return;
    autosave();
    strcpy(keep, g_notes[g_cur].name);
    if (move_note(g_cur, 1) < 0) {
        set_status("Cannot move to trash");
        return;
    }
    meta_save();
    rescan(0, 0);
    set_status("Moved to trash");
}

static void restore_current(void)
{
    char keep[FS_NAME_MAX];
    if (g_cur < 0 || !g_notes[g_cur].trashed)
        return;
    strcpy(keep, g_notes[g_cur].name);
    if (move_note(g_cur, 0) < 0) {
        set_status("Cannot restore");
        return;
    }
    meta_save();
    strcpy(keep, g_notes[g_cur].name);
    rescan(0, 0);
    set_status("Restored");
}

static void delete_forever(void)
{
    char path[160];
    if (g_cur < 0 || !g_notes[g_cur].trashed)
        return;
    note_path(&g_notes[g_cur], path, sizeof(path));
    (void)fs_delete(path);
    g_notes[g_cur].fav = g_notes[g_cur].tag = 0;
    meta_save();
    rescan(0, 0);
    set_status("Deleted");
}

static void empty_trash(void)
{
    uint32_t i;
    char path[160];
    for (i = 0u; i < g_ncount; ++i) {
        if (!g_notes[i].trashed)
            continue;
        note_path(&g_notes[i], path, sizeof(path));
        (void)fs_delete(path);
        g_notes[i].fav = g_notes[i].tag = 0;
    }
    meta_save();
    rescan(0, 0);
    set_status("Trash emptied");
}

static void toggle_fav(void)
{
    if (g_cur < 0 || g_notes[g_cur].trashed)
        return;
    g_notes[g_cur].fav ^= 1u;
    meta_save();
    count_notes();
    build_view();
}

static void cycle_tag(void)
{
    if (g_cur < 0 || g_notes[g_cur].trashed)
        return;
    g_notes[g_cur].tag = (uint8_t)((g_notes[g_cur].tag + 1u) % 5u);
    meta_save();
    count_notes();
    build_view();
}

static void set_filter(int f)
{
    autosave();
    g_filter = f;
    g_list_scroll = 0u;
    build_view();
    if (view_pos_of(g_cur) < 0)
        open_index(g_vcount ? (int)g_view[0] : -1);
    else
        keep_list_visible();
}

static void select_view_pos(uint32_t pos)
{
    if (pos >= g_vcount || (int)g_view[pos] == g_cur)
        return;
    autosave();
    open_index((int)g_view[pos]);
}

/* ---- editing -------------------------------------------------------- */
static int text_insert(uint32_t pos, const char *s, uint32_t n)
{
    if (g_locked || g_len + n >= TEXT_MAX || pos > g_len)
        return -1;
    memmove(g_text + pos + n, g_text + pos, g_len - pos + 1u);
    memmove(g_text + pos, s, n);
    g_len += n;
    return 0;
}

static void text_delete(uint32_t pos, uint32_t n)
{
    if (pos + n > g_len)
        return;
    memmove(g_text + pos, g_text + pos + n, g_len - pos - n + 1u);
    g_len -= n;
}

static void after_edit(void)
{
    uint32_t nl = 0u, i;
    if (!g_dirty) {
        g_dirty = 1;
        g_redraw |= R_LIST;
    }
    g_status[0] = '\0';
    relayout();
    clamp_scroll();
    if (g_editing)
        keep_cursor_visible();
    refresh_current_preview();
    for (i = 0u; i < g_cursor; ++i)
        if (g_text[i] == '\n' && ++nl >= 6u)
            break;
    if (nl < 6u)
        g_redraw |= R_LIST;          /* the card title or preview changed */
    g_redraw |= R_CONTENT | R_PHEAD;
}

static void enter_edit(uint32_t cursor)
{
    if (g_cur < 0 || g_locked || g_notes[g_cur].trashed) {
        if (g_cur >= 0 && g_locked)
            set_status("Read only");
        g_redraw |= R_PHEAD;
        return;
    }
    g_editing = 1;
    g_cursor = cursor > g_len ? g_len : cursor;
    g_last_kind = 0;
    g_scroll = 0u;
    relayout();
    keep_cursor_visible();
    clamp_scroll();
    g_redraw |= R_PHEAD | R_CONTENT;
}

static void leave_edit(void)
{
    uint32_t l;
    autosave();
    g_editing = 0;
    relayout();
    g_scroll = 0u;
    for (l = 0u; l < g_vlines; ++l)
        if (g_vl[l].start <= g_cursor)
            g_scroll = l;
    clamp_scroll();
    g_redraw |= R_PHEAD | R_CONTENT | R_LIST;
}

static void insert_char(char ch)
{
    if (!g_editing)
        enter_edit(g_len);
    if (!g_editing)
        return;
    checkpoint(1);
    if (text_insert(g_cursor, &ch, 1u) < 0) {
        set_status("Note is full");
        g_redraw |= R_PHEAD;
        return;
    }
    ++g_cursor;
    after_edit();
}

static void backspace(void)
{
    if (!g_editing || g_locked || !g_cursor)
        return;
    checkpoint(2);
    text_delete(g_cursor - 1u, 1u);
    --g_cursor;
    after_edit();
}

static void do_undo(int redo)
{
    snapstack_t *from = redo ? &g_redo : &g_undo, *to = redo ? &g_undo : &g_redo;
    if (!g_editing || !from->n)
        return;
    ss_push(to);
    (void)ss_pop(from);
    g_last_kind = 0;
    after_edit();
}

static uint32_t line_start_of(uint32_t pos)
{
    while (pos > 0u && g_text[pos - 1u] != '\n')
        --pos;
    return pos;
}

static uint32_t line_len_from(uint32_t ls)
{
    uint32_t e = ls;
    while (e < g_len && g_text[e] != '\n')
        ++e;
    return e - ls;
}

static uint32_t prefix_len(uint32_t ls)
{
    const char *t = g_text + ls;
    uint32_t n = line_len_from(ls);
    if (starts(t, n, "### ")) return 4u;
    if (starts(t, n, "## ")) return 3u;
    if (starts(t, n, "# ")) return 2u;
    if (starts(t, n, "- [ ] ") || starts(t, n, "- [x] ") || starts(t, n, "- [X] "))
        return 6u;
    if (starts(t, n, "- ") || starts(t, n, "* ") || starts(t, n, "> "))
        return 2u;
    return 0u;
}

static void toggle_prefix(const char *pfx)
{
    uint32_t ls, old, plen = (uint32_t)strlen(pfx);
    int same;
    if (!g_editing)
        enter_edit(g_cursor);
    if (!g_editing)
        return;
    ls = line_start_of(g_cursor);
    old = prefix_len(ls);
    same = old == plen && (starts(g_text + ls, old, pfx) ||
                           (plen == 6u && g_text[ls] == '-' && g_text[ls + 2u] == '['));
    checkpoint(3);
    if (old) {
        text_delete(ls, old);
        if (g_cursor > ls)
            g_cursor = g_cursor >= ls + old ? g_cursor - old : ls;
    }
    if (!same && text_insert(ls, pfx, plen) == 0)
        g_cursor += plen;
    after_edit();
}

static void insert_bold(void)
{
    if (!g_editing)
        enter_edit(g_cursor);
    if (!g_editing)
        return;
    checkpoint(3);
    if (text_insert(g_cursor, "****", 4u) == 0)
        g_cursor += 2u;
    after_edit();
}

static void insert_rule(void)
{
    if (!g_editing)
        enter_edit(g_cursor);
    if (!g_editing)
        return;
    checkpoint(3);
    if (text_insert(g_cursor, "\n---\n", 5u) == 0)
        g_cursor += 5u;
    after_edit();
}

enum { T_H, T_BOLD, T_TODO, T_BULLET, T_QUOTE, T_RULE, T_UNDO, T_REDO, T_COUNT };

static rect_t tool_rect(uint32_t i)
{
    rect_t r;
    r.w = 32u; r.h = 32u; r.y = G.tool_y + 8u;
    if (i >= T_UNDO)
        r.x = G.cx + G.cw - 32u - (T_REDO - i) * 38u;
    else
        r.x = G.cx + i * 38u;
    return r;
}

/* narrow panes: hide the buttons that do not fit instead of overflowing */
static int tool_fits(uint32_t i)
{
    rect_t r = tool_rect(i), undo = tool_rect(T_UNDO);
    int32_t left = (int32_t)G.cx, right = (int32_t)(G.cx + G.cw);
    if ((int32_t)r.x < left || (int32_t)(r.x + r.w) > right)
        return 0;
    if (i < T_UNDO && (int32_t)(r.x + r.w + 6u) > (int32_t)undo.x && (int32_t)undo.x >= left)
        return 0;                              /* would sit on top of undo/redo */
    return 1;
}

static void tool_action(uint32_t i)
{
    switch (i) {
    case T_H:      toggle_prefix("# "); break;
    case T_BOLD:   insert_bold(); break;
    case T_TODO:   toggle_prefix("- [ ] "); break;
    case T_BULLET: toggle_prefix("- "); break;
    case T_QUOTE:  toggle_prefix("> "); break;
    case T_RULE:   insert_rule(); break;
    case T_UNDO:   do_undo(0); break;
    case T_REDO:   do_undo(1); break;
    default: break;
    }
}

/* ---- pane header / sidebar geometry (shared by draw and click) ------ */
enum { PB_EDIT, PB_FAV, PB_TRASH, PB_RESTORE, PB_DELETE, PB_PILL, PB_COUNT };

static void pane_rects(rect_t *r)
{
    uint32_t right = G.pane_x + G.pane_w - 20u, y = G.body_y + 16u, i;
    uint32_t avail = G.pane_w > 40u ? G.pane_w - 40u : 0u;   /* room for buttons */
    int trashed = g_cur >= 0 && g_notes[g_cur].trashed;
    for (i = 0u; i < PB_COUNT; ++i)
        r[i].x = r[i].y = r[i].w = r[i].h = 0u;
    if (g_cur < 0)
        return;
    if (trashed) {
        uint32_t dw = 110u, rw = 92u;
        if (avail < dw + 8u + rw) {            /* narrow pane: shorter buttons */
            dw = 56u;
            rw = avail > dw + 8u + 40u ? avail - dw - 8u : 40u;
            if (rw > 92u) rw = 92u;
        }
        r[PB_DELETE].w = dw; r[PB_DELETE].h = 34u; r[PB_DELETE].y = y;
        r[PB_DELETE].x = right - r[PB_DELETE].w;
        r[PB_RESTORE].w = rw; r[PB_RESTORE].h = 34u; r[PB_RESTORE].y = y;
        r[PB_RESTORE].x = r[PB_DELETE].x - 8u - r[PB_RESTORE].w;
        return;
    }
    r[PB_TRASH].w = 34u; r[PB_TRASH].h = 34u; r[PB_TRASH].y = y;
    r[PB_TRASH].x = right - 34u;
    r[PB_FAV].w = 34u; r[PB_FAV].h = 34u; r[PB_FAV].y = y;
    r[PB_FAV].x = r[PB_TRASH].x - 8u - 34u;
    r[PB_EDIT].w = 84u;
    if (avail < 84u + 16u + 68u)               /* narrow pane: shrink Edit */
        r[PB_EDIT].w = avail > 16u + 68u + 44u ? avail - 16u - 68u : 44u;
    r[PB_EDIT].h = 34u; r[PB_EDIT].y = y;
    r[PB_EDIT].x = r[PB_FAV].x - 8u - 84u;
    r[PB_PILL].h = 24u;
    r[PB_PILL].y = G.body_y + 54u;
    r[PB_PILL].x = G.pane_x + 20u;
    r[PB_PILL].w = str_w(TAG_NAME[g_notes[g_cur].tag], 0) + 30u;
}

static rect_t side_row(uint32_t i)       /* 0..2 main rows, 3..6 tags */
{
    rect_t r;
    uint32_t pad = G.compact ? 6u : 10u;
    r.x = G.side_x + pad;
    r.w = G.side_w > 2u * pad ? G.side_w - 2u * pad : 0u;
    r.h = 38u;
    if (i < 3u) {
        r.y = G.body_y + 14u + i * 42u;
    } else {                                /* tag rows squeeze on short screens */
        uint32_t room = G.body_h > 184u + 10u ? G.body_h - 184u - 10u : 0u;
        uint32_t step = clampu(room / 4u, 26u, 38u);
        r.h = step < 36u ? step - 2u : 34u;
        r.y = G.body_y + 14u + 3u * 42u + 44u + (i - 3u) * step;
    }
    if (r.y + r.h + 4u > G.body_y + G.body_h)
        r.w = 0u;                           /* does not fit: hidden, not clickable */
    return r;
}

/* ---- drawing -------------------------------------------------------- */
static uint32_t bg_color(uint32_t y)
{
    uint32_t t = g_sh > 1u ? y * 255u / (g_sh - 1u) : 0u;
    return framebuffer_rgb((uint8_t)(3u + 14u * t / 255u),
                           (uint8_t)(6u + 6u * t / 255u),
                           (uint8_t)(18u + 26u * t / 255u));
}

static void draw_corners(void)
{
    uint32_t r = G.radius, i, j;
    for (j = 0u; j < r; ++j) {
        for (i = 0u; i < r; ++i) {
            int32_t dx4 = (int32_t)(4u * r) - 4 * (int32_t)i - 2;
            int32_t dy4 = (int32_t)(4u * r) - 4 * (int32_t)j - 2;
            uint32_t a = cov_corner(dx4, dy4, 4u * r);
            uint32_t out;
            if (a >= 255u)
                continue;
            out = 255u - a;
            blend(G.px + i, G.py + j, bg_color(G.py + j), out);
            blend(G.px + G.pw - 1u - i, G.py + j, bg_color(G.py + j), out);
            blend(G.px + i, G.py + G.ph - 1u - j, bg_color(G.py + G.ph - 1u - j), out);
            blend(G.px + G.pw - 1u - i, G.py + G.ph - 1u - j,
                  bg_color(G.py + G.ph - 1u - j), out);
        }
    }
}

static void draw_frame(void)
{
    uint32_t y;
    for (y = 0u; y < g_sh; ++y)
        framebuffer_fill_rect(0u, y, g_sw, 1u, bg_color(y));
    framebuffer_fill_rect(G.px, G.py, G.pw, G.ph, C_WIN);
    framebuffer_fill_rect(G.px, G.body_y - 1u, G.pw, 1u, C_LINE);
    /* panel outline between the rounded corners */
    framebuffer_fill_rect(G.px + G.radius, G.py, G.pw - 2u * G.radius, 1u, C_BORDER);
    framebuffer_fill_rect(G.px + G.radius, G.py + G.ph - 1u, G.pw - 2u * G.radius, 1u, C_BORDER);
    framebuffer_fill_rect(G.px, G.py + G.radius, 1u, G.ph - 2u * G.radius, C_BORDER);
    framebuffer_fill_rect(G.px + G.pw - 1u, G.py + G.radius, 1u, G.ph - 2u * G.radius, C_BORDER);
}

static void draw_head(void)
{
    uint32_t fill = C_WIN, ty = G.py + (G.head_h - FH) / 2u;
    char shown[QUERY_MAX + 2];

    framebuffer_fill_rect(G.px + G.radius, G.py + 1u, G.pw - 2u * G.radius, G.head_h - 2u, fill);
    framebuffer_fill_rect(G.px + 1u, G.py + G.radius, G.radius, G.head_h - G.radius - 1u, fill);
    framebuffer_fill_rect(G.px + G.pw - 1u - G.radius, G.py + G.radius, G.radius,
                          G.head_h - G.radius - 1u, fill);
    /* logo + name */
    rrect(G.px + 18u, G.py + 13u, 30u, 30u, 8u, C_ACCENT);
    draw_str_center(G.px + 18u, G.py + 13u + (30u - FH) / 2u, 30u, "N", C_WHITE, 1);
    draw_str(G.px + 58u, ty, "Nebula Note", 130u, C_TEXT, 1);
    /* search box */
    if (G.search_w >= 60u) {
        uint32_t bx = G.search_x, by = G.search_y, bw = G.search_w, bh = G.search_h;
        if (g_search_focus)
            rrect_border(bx, by, bw, bh, bh / 2u, C_ACCENT, C_FIELD);
        else
            rrect_border(bx, by, bw, bh, bh / 2u, C_LINE, C_FIELD);
        icon_search(bx + 14u, by + (bh - 16u) / 2u, 16u, C_MUTED, C_FIELD);
        if (g_qlen) {
            strcpy(shown, g_query);
            draw_str(bx + 40u, by + (bh - FH) / 2u, shown, bw - 56u, C_TEXT, 0);
        } else if (!g_search_focus) {
            draw_str(bx + 40u, by + (bh - FH) / 2u, "Search notes...", bw - 56u, C_MUTED, 0);
        }
        if (g_search_focus) {
            uint32_t cx = bx + 40u + str_w(g_query, 0);
            if (cx < bx + bw - 16u)
                framebuffer_fill_rect(cx, by + 8u, 2u, bh - 16u, C_ACCENT);
        }
    }
    /* close */
    rrect(G.close_x, G.close_y, G.close_s, G.close_s, 10u, C_FIELD);
    icon_x(G.close_x + 9u, G.close_y + 9u, 16u, C_TEXT);
}

static void draw_side(void)
{
    static const char *const main_names[3] = { "All Notes", "Favorites", "Trash" };
    uint32_t i, counts[7];
    framebuffer_fill_rect(G.side_x, G.body_y, G.side_w, G.body_h, C_SIDE);
    framebuffer_fill_rect(G.side_x + G.side_w - 1u, G.body_y, 1u, G.body_h, C_LINE);
    counts[0] = c_all; counts[1] = c_fav; counts[2] = c_trash;
    counts[3] = c_tag[0]; counts[4] = c_tag[1]; counts[5] = c_tag[2]; counts[6] = c_tag[3];

    for (i = 0u; i < 7u; ++i) {
        rect_t r = side_row(i);
        int sel = g_filter == (int)i;
        char num[12];
        if (!r.w)
            continue;
        uint32_t icx = G.compact ? r.x + (r.w - 18u) / 2u : r.x + 12u;
        uint32_t ty = r.y + (r.h - FH) / 2u, col;
        if (i == 3u && !G.compact) {       /* section title above the tags */
            draw_str(r.x + 10u, r.y - 30u, "Tags", r.w, C_MUTED, 1);
        } else if (i == 3u) {
            framebuffer_fill_rect(r.x + 8u, r.y - 20u, r.w - 16u, 1u, C_LINE);
        }
        if (sel)
            rrect(r.x, r.y, r.w, r.h, 9u, C_ACCENTD);
        col = sel ? C_WHITE : C_MUTED;
        if (i == 0u)
            poly(icx, r.y + (r.h - 18u) / 2u, 18u, P_HOME, 11u, sel ? C_WHITE : C_ACCENT);
        else if (i == 1u)
            icon_star(icx, r.y + (r.h - 18u) / 2u, 18u, C_STAR);
        else if (i == 2u)
            icon_trash(icx, r.y + (r.h - 18u) / 2u, 18u, sel ? C_WHITE : C_MUTED);
        else
            disc(icx + 2u, r.y + (r.h - 12u) / 2u, 12u,
                 framebuffer_rgb(TAG_RGB[i - 2u][0], TAG_RGB[i - 2u][1], TAG_RGB[i - 2u][2]));
        if (G.compact)
            continue;                      /* icons only on narrow screens */
        draw_str(r.x + 42u, ty, i < 3u ? main_names[i] : TAG_NAME[i - 2u],
                 r.w > 90u ? r.w - 90u : 10u, sel ? C_WHITE : C_TEXT, i < 3u && sel);
        utoa10(counts[i], num);
        draw_str(r.x + r.w - 14u - str_w(num, 0), ty, num, 40u, col, 0);
    }
    if (G.body_h >= 470u && !G.compact) {   /* footer: where notes live */
        uint32_t cy = G.body_y + G.body_h - 14u - 56u - 12u - 48u;
        uint32_t disk = fs_on_disk();
        char line2[24], num[12];
        rrect(G.side_x + 10u, cy, G.side_w - 20u, 56u, 10u, C_CARD);
        disc(G.side_x + 22u, cy + 17u, 22u, disk ? framebuffer_rgb(26u, 130u, 110u) : C_DANGER);
        icon_check(G.side_x + 28u, cy + 23u, 10u, C_WHITE);
        draw_str(G.side_x + 52u, cy + 8u, disk ? "Saved to disk" : "Memory only",
                 G.side_w - 70u, disk ? C_ACCENT : C_STAR, 1);
        utoa10(c_all + c_trash, num);
        line2[0] = '\0';
        append(line2, sizeof(line2), num);
        append(line2, sizeof(line2), " notes");
        draw_str(G.side_x + 52u, cy + 8u + FH + 4u, line2, G.side_w - 70u, C_MUTED, 0);
        disc(G.side_x + 14u, G.body_y + G.body_h - 14u - 36u, 36u,
             framebuffer_rgb(74u, 58u, 170u));
        draw_str_center(G.side_x + 14u, G.body_y + G.body_h - 14u - 36u + (36u - FH) / 2u,
                        36u, "N", C_WHITE, 1);
        draw_str(G.side_x + 58u, G.body_y + G.body_h - 14u - 36u + 2u, "NebulaOS",
                 G.side_w - 70u, C_TEXT, 1);
        draw_str(G.side_x + 58u, G.body_y + G.body_h - 14u - 36u + 2u + FH + 2u,
                 "Local notes", G.side_w - 70u, C_MUTED, 0);
    }
}

static uint32_t tag_color(uint32_t tag)
{
    return framebuffer_rgb(TAG_RGB[tag][0], TAG_RGB[tag][1], TAG_RGB[tag][2]);
}

static void draw_list(void)
{
    uint32_t i, list_h = G.body_h;
    uint32_t lx = G.list_x, lw = G.list_w;
    int trash = g_filter == F_TRASH;

    clamp_list_scroll();
    framebuffer_fill_rect(lx, G.body_y, lw - 1u, list_h, C_LISTBG);
    framebuffer_fill_rect(lx + lw - 1u, G.body_y, 1u, list_h, C_LINE);

    /* New Note / Empty Trash */
    rrect(G.new_x, G.new_y, G.new_w, G.new_h, 10u, trash ? C_DANGER : C_ACCENT);
    if (trash) {
        draw_str_center(G.new_x, G.new_y + (G.new_h - FH) / 2u, G.new_w, "Empty Trash",
                        C_WHITE, 1);
    } else {
        uint32_t tw = str_w("New Note", 1), gx = G.new_x + (G.new_w - tw - 24u) / 2u;
        icon_plus(gx, G.new_y + (G.new_h - 16u) / 2u, 16u, C_WHITE);
        draw_str(gx + 24u, G.new_y + (G.new_h - FH) / 2u, "New Note", tw + 2u, C_WHITE, 1);
    }

    if (!g_vcount) {
        draw_str_center(lx, G.cards_y + 30u, lw - 1u,
                        trash ? "Trash is empty" : (g_qlen ? "No matching notes" : "No notes here"),
                        C_MUTED, 0);
        return;
    }
    for (i = 0u; i < G.cards_vis && g_list_scroll + i < g_vcount; ++i) {
        const note_t *n = &g_notes[g_view[g_list_scroll + i]];
        uint32_t y = G.cards_y + i * (G.card_h + 8u), x = lx + 12u, w = lw - 24u;
        int sel = (int)g_view[g_list_scroll + i] == g_cur;
        uint32_t tx = x + 40u, tw = w > 52u + 24u ? w - 40u - 34u : 20u, ry;
        char info[24];

        if (y + G.card_h > G.body_y + G.body_h)
            break;
        if (sel)
            rrect_border(x, y, w, G.card_h, 10u, C_ACCENT, C_CARDSEL);
        else
            rrect(x, y, w, G.card_h, 10u, C_CARD);
        icon_doc(x + 12u, y + 12u, 20u, n->tag ? tag_color(n->tag) : C_ACCENT);
        draw_str(tx, y + 12u, n->empty ? "New note" : n->title, tw,
                 n->empty ? C_MUTED : C_TEXT, 1);
        if (n->fav)
            icon_star(x + w - 28u, y + 12u, 16u, C_STAR);
        ry = y + 12u + FH + 6u;
        draw_str(tx, ry, n->p1, w - 52u, C_MUTED, 0);
        draw_str(tx, ry + FH + 2u, n->p2, w - 52u, C_MUTED, 0);
        ry = y + G.card_h - FH - 10u;
        utoa10(n->size, info);
        append(info, sizeof(info), " chars");
        {
            uint32_t iw = str_w(info, 0), ix = x + w - 14u - iw;
            uint32_t left = tx + 14u;
            uint32_t room = ix > left + 8u ? ix - left - 8u : 0u;
            if (n->tag) {
                disc(tx, ry + (FH - 8u) / 2u, 8u, tag_color(n->tag));
                if (room >= 24u)           /* name only if it fits beside the size */
                    draw_str(left, ry, TAG_NAME[n->tag], room, C_MUTED, 0);
            }
            if (ix > tx + 10u)
                draw_str(ix, ry, info, iw + 2u, C_MUTED, 0);
        }
    }
    if (g_vcount > G.cards_vis) {                      /* scroll indicator */
        uint32_t track = G.cards_vis * (G.card_h + 8u);
        uint32_t thumb = track * G.cards_vis / g_vcount;
        uint32_t max = g_vcount - G.cards_vis;
        uint32_t t2 = thumb < 14u ? 14u : thumb;
        uint32_t pos = max ? (track - t2) * g_list_scroll / max : 0u;
        framebuffer_fill_rect(lx + lw - 6u, G.cards_y + pos, 3u, t2, C_LINE);
    }
}

static void draw_phead(void)
{
    rect_t r[PB_COUNT];
    uint32_t y = G.body_y, x = G.pane_x, w = G.pane_w;
    char line1[40], num[12];

    framebuffer_fill_rect(x, y, w - 1u, G.phead_h, C_WIN);
    if (g_cur < 0) {
        draw_str_center(x, G.cy + 60u, w - 1u,
                        "Select a note, or create a new one", C_MUTED, 0);
        return;
    }
    {
        const note_t *n = &g_notes[g_cur];
        uint32_t title_w, i, lines = 1u;
        pane_rects(r);
        icon_doc(x + 20u, y + 20u, 24u, n->tag ? tag_color(n->tag) : C_ACCENT);
        title_w = w > 40u + 40u ? w - 40u - 44u : 20u;
        {
            uint32_t bx = n->trashed ? r[PB_RESTORE].x : r[PB_EDIT].x;
            if (bx > x + 60u + 20u && title_w > bx - (x + 56u) - 12u)
                title_w = bx - (x + 56u) - 12u;
        }
        draw_str(x + 56u, y + 22u, n->empty ? "New note" : n->title, title_w,
                 n->empty ? C_MUTED : C_TEXT, 1);

        if (n->trashed) {
            rrect(r[PB_RESTORE].x, r[PB_RESTORE].y, r[PB_RESTORE].w, r[PB_RESTORE].h, 9u, C_ACCENT);
            draw_str_center(r[PB_RESTORE].x, r[PB_RESTORE].y + (34u - FH) / 2u, r[PB_RESTORE].w,
                            "Restore", C_WHITE, 1);
            rrect(r[PB_DELETE].x, r[PB_DELETE].y, r[PB_DELETE].w, r[PB_DELETE].h, 9u, C_DANGER);
            draw_str_center(r[PB_DELETE].x, r[PB_DELETE].y + (34u - FH) / 2u, r[PB_DELETE].w,
                            r[PB_DELETE].w >= 100u ? "Delete forever" : "Delete", C_WHITE, 1);
        } else {
            rrect(r[PB_EDIT].x, r[PB_EDIT].y, r[PB_EDIT].w, r[PB_EDIT].h, 9u,
                  g_editing ? framebuffer_rgb(26u, 130u, 110u) : C_ACCENT);
            draw_str_center(r[PB_EDIT].x, r[PB_EDIT].y + (34u - FH) / 2u, r[PB_EDIT].w,
                            g_editing ? "Done" : "Edit", C_WHITE, 1);
            rrect(r[PB_FAV].x, r[PB_FAV].y, 34u, 34u, 9u, C_FIELD);
            if (n->fav)
                icon_star(r[PB_FAV].x + 9u, r[PB_FAV].y + 9u, 16u, C_STAR);
            else
                icon_star(r[PB_FAV].x + 9u, r[PB_FAV].y + 9u, 16u, C_MUTED);
            rrect(r[PB_TRASH].x, r[PB_TRASH].y, 34u, 34u, 9u, C_FIELD);
            icon_trash(r[PB_TRASH].x + 8u, r[PB_TRASH].y + 8u, 18u, C_TEXT);

            /* tag pill */
            {
                uint32_t pc = tag_color(n->tag);
                if (n->tag)
                    rrect(r[PB_PILL].x, r[PB_PILL].y, r[PB_PILL].w, 24u, 12u,
                          framebuffer_rgb((uint8_t)(TAG_RGB[n->tag][0] / 4u + 6u),
                                          (uint8_t)(TAG_RGB[n->tag][1] / 4u + 10u),
                                          (uint8_t)(TAG_RGB[n->tag][2] / 4u + 18u)));
                else
                    rrect_border(r[PB_PILL].x, r[PB_PILL].y, r[PB_PILL].w, 24u, 12u, C_LINE, C_WIN);
                disc(r[PB_PILL].x + 10u, r[PB_PILL].y + 8u, 8u, pc);
                draw_str(r[PB_PILL].x + 24u, r[PB_PILL].y + (24u - FH) / 2u, TAG_NAME[n->tag],
                         r[PB_PILL].w, n->tag ? C_TEXT : C_MUTED, 0);
            }
        }
        /* stats and status on the second row */
        for (i = 0u; i < g_len; ++i)
            if (g_text[i] == '\n')
                ++lines;
        line1[0] = '\0';
        utoa10(g_len, num);
        append(line1, sizeof(line1), num);
        append(line1, sizeof(line1), " chars  -  ");
        utoa10(lines, num);
        append(line1, sizeof(line1), num);
        append(line1, sizeof(line1), lines == 1u ? " line" : " lines");
        {
            uint32_t sx = n->trashed ? x + 20u : r[PB_PILL].x + r[PB_PILL].w + 14u;
            uint32_t sy = y + 54u + (24u - FH) / 2u;
            const char *st = g_status[0] ? g_status
                             : (g_dirty ? "Unsaved changes" : (n->trashed ? "In trash" : "Saved"));
            draw_str(sx, sy, line1, 200u, C_MUTED, 0);
            draw_str(x + w - 20u - str_w(st, 0) - 2u, sy, st, 200u,
                     g_dirty && !g_status[0] ? C_ACCENT : C_MUTED, 0);
        }
    }
}

static void draw_edit_content(void)
{
    uint32_t l, first = g_scroll, last, cur_line = line_of(g_cursor);
    last = first + G.rows < g_lines ? first + G.rows : g_lines;
    if (!g_len)
        draw_str(G.cx, G.cy, "Write something...", G.cw, C_MUTED, 0);
    for (l = first; l < last; ++l) {
        uint32_t y = G.cy + (l - first) * LINE_H;
        uint32_t x = G.cx, k, end = line_end_edit(l);
        for (k = g_line_start[l]; k < end; ++k) {
            unsigned char ch = (unsigned char)g_text[k];
            if (ch == '\n' || ch == '\r')
                continue;
            x += draw_glyph(x, y, ch, C_TEXT, 0);
        }
        if (l == cur_line) {
            uint32_t cx = G.cx;
            for (k = g_line_start[l]; k < g_cursor && k < end; ++k)
                cx += cwb((unsigned char)g_text[k], 0);
            framebuffer_fill_rect(cx, y, 2u, FH + 2u, C_ACCENT);
        }
    }
}

static void draw_view_content(void)
{
    uint32_t l, first = g_scroll, last;
    last = first + G.rows < g_vlines ? first + G.rows : g_vlines;
    g_ncheck = 0u;
    if (!g_len)
        draw_str(G.cx, G.cy, g_locked ? "Empty" : "Empty note. Click here or just start typing.",
                 G.cw, C_MUTED, 0);
    for (l = first; l < last; ++l) {
        const vline_t *v = &g_vl[l];
        uint32_t y = G.cy + (l - first) * LINE_H, x = G.cx, k, color = C_TEXT;
        int tb = (v->flags & VF_BOLD) != 0, hb = v->kind == VK_HEAD;
        uint32_t indent = (v->kind == VK_TODO || v->kind == VK_DONE ||
                           v->kind == VK_BULLET || v->kind == VK_QUOTE) ? INDENT : 0u;
        if (v->kind == VK_RULE) {
            framebuffer_fill_rect(x, y + LINE_H / 2u - 1u, G.cw, 1u, C_LINE);
            continue;
        }
        if (v->kind == VK_QUOTE) {
            framebuffer_fill_rect(x + 2u, y, 3u, LINE_H, C_ACCENT);
            color = C_MUTED;
        } else if (v->kind == VK_DONE) {
            color = C_MUTED;
        }
        if (v->flags & VF_FIRST) {
            if (v->kind == VK_TODO || v->kind == VK_DONE) {
                uint32_t by = y + (FH > 16u ? (FH - 16u) / 2u : 0u);
                if (v->kind == VK_DONE) {
                    rrect(x, by, 16u, 16u, 5u, C_ACCENT);
                    icon_check(x + 2u, by + 2u, 12u, C_WHITE);
                } else {
                    rrect_border(x, by, 16u, 16u, 5u, C_BORDER, C_WIN);
                }
                if (g_ncheck < MAX_CHECKS) {
                    g_check[g_ncheck].x = x;
                    g_check[g_ncheck].y = by;
                    g_check[g_ncheck].w = 16u;
                    g_check[g_ncheck].h = 16u;
                    g_check[g_ncheck].mark = v->aux;
                    ++g_ncheck;
                }
            } else if (v->kind == VK_BULLET) {
                disc(x + 6u, y + (FH - 6u) / 2u + 1u, 6u, C_ACCENT);
            }
        }
        x += indent;
        for (k = v->start; k < v->end;) {
            unsigned char ch = (unsigned char)g_text[k];
            if (ch == '*' && k + 1u < v->end && g_text[k + 1u] == '*') {
                tb ^= 1;
                k += 2u;
                continue;
            }
            ++k;
            if (ch == '\n' || ch == '\r')
                continue;
            x += draw_glyph(x, y, ch, color, hb || tb);
        }
    }
}

static void draw_content(void)
{
    uint32_t total, track, thumb, max, pos, t2;
    framebuffer_fill_rect(G.pane_x, G.cy, G.pane_w - 1u, G.tool_y - G.cy, C_WIN);
    g_ncheck = 0u;
    if (g_cur < 0)
        return;
    if (g_editing)
        draw_edit_content();
    else
        draw_view_content();
    total = total_lines();
    if (total > G.rows) {
        track = G.rows * LINE_H;
        thumb = track * G.rows / total;
        t2 = thumb < 14u ? 14u : thumb;
        max = total - G.rows;
        pos = max ? (track - t2) * g_scroll / max : 0u;
        framebuffer_fill_rect(G.pane_x + G.pane_w - 12u, G.cy + pos, 4u, t2, C_LINE);
    }
}

static void draw_tool(void)
{
    uint32_t i;
    framebuffer_fill_rect(G.pane_x, G.tool_y, G.pane_w - 1u, G.body_y + G.body_h - G.tool_y - 6u, C_WIN);
    if (g_cur < 0 || g_notes[g_cur].trashed)
        return;
    framebuffer_fill_rect(G.cx, G.tool_y, G.cw, 1u, C_LINE);
    for (i = 0u; i < T_COUNT; ++i) {
        rect_t r = tool_rect(i);
        uint32_t col = (i == T_UNDO ? (g_undo.n ? C_TEXT : C_LINE)
                      : i == T_REDO ? (g_redo.n ? C_TEXT : C_LINE) : C_TEXT);
        uint32_t cx = r.x + 8u, cy = r.y + 8u;
        if (!tool_fits(i))
            continue;
        switch (i) {
        case T_H:    draw_str_center(r.x, r.y + (32u - FH) / 2u, 32u, "H", col, 1); break;
        case T_BOLD: draw_str_center(r.x, r.y + (32u - FH) / 2u, 32u, "B", col, 1); break;
        case T_TODO:
            rrect_border(cx, cy, 16u, 16u, 4u, col, C_WIN);
            icon_check(cx + 2u, cy + 2u, 12u, col);
            break;
        case T_BULLET:
            disc(cx, cy + 1u, 4u, col);
            framebuffer_fill_rect(cx + 8u, cy + 2u, 9u, 2u, col);
            disc(cx, cy + 7u, 4u, col);
            framebuffer_fill_rect(cx + 8u, cy + 8u, 9u, 2u, col);
            disc(cx, cy + 13u, 4u, col);
            framebuffer_fill_rect(cx + 8u, cy + 14u, 9u, 2u, col);
            break;
        case T_QUOTE:
            framebuffer_fill_rect(cx + 1u, cy, 3u, 16u, col);
            framebuffer_fill_rect(cx + 8u, cy + 3u, 9u, 2u, col);
            framebuffer_fill_rect(cx + 8u, cy + 8u, 7u, 2u, col);
            framebuffer_fill_rect(cx + 8u, cy + 13u, 9u, 2u, col);
            break;
        case T_RULE:
            framebuffer_fill_rect(cx, cy + 7u, 17u, 2u, col);
            break;
        case T_UNDO: poly(cx, cy, 16u, P_UNDO, 7u, col); break;
        default:     poly(cx, cy, 16u, P_REDO, 7u, col); break;
        }
    }
}

void notes_draw_update(void)
{
    uint32_t flags = g_redraw;
    if (!g_open || !framebuffer_is_available())
        return;
    update_geometry();
    g_redraw = 0u;
    if (flags & R_FRAME)   draw_frame();
    if (flags & R_HEAD)    draw_head();
    if (flags & R_SIDE)    draw_side();
    if (flags & R_LIST)    draw_list();
    if (flags & R_PHEAD)   draw_phead();
    if (flags & R_CONTENT) draw_content();
    if (flags & R_TOOL)    draw_tool();
    if (flags & (R_FRAME | R_HEAD | R_SIDE))
        draw_corners();
}

void notes_draw(void)
{
    if (!g_open)
        return;
    update_geometry();
    relayout();
    clamp_scroll();
    g_redraw = R_ALL;
    notes_draw_update();
}

/* ---- public: open / close ------------------------------------------- */
int notes_open(void)
{
    if (g_open)
        return 0;
    if (framebuffer_get_width() < 400u || framebuffer_get_height() < 320u)
        return -1;                      /* too small to lay the window out */
    update_geometry();
    if (ensure_dir(DIR_HOME) < 0 || ensure_dir(DIR_DOCS) < 0 || ensure_dir(DIR_NOTES) < 0)
        return -1;
    g_filter = F_ALL;
    g_qlen = 0u;
    g_query[0] = '\0';
    g_search_focus = 0;
    g_focus_list = 0;
    g_list_scroll = 0u;
    g_cur = -1;
    g_status[0] = '\0';
    rescan(0, 0);
    if (!c_all && !c_trash) {
        char path[160];
        path_in(DIR_NOTES, "Welcome.txt", path, sizeof(path));
        (void)fs_create(path,
            "# Welcome to Notes\n\n"
            "Every note is a plain text file in /home/Documents/Notes.\n\n"
            "- [x] Create notes with **New Note**\n"
            "- [x] Use # headings, - lists and > quotes\n"
            "- [ ] Click a checkbox to tick it\n\n"
            "> Ctrl+S saves, Ctrl+N makes a new note.\n\n---\n"
            "Notes save themselves when you switch or close.\n");
        rescan("Welcome.txt", 0);
    }
    g_open = 1;
    g_redraw = R_ALL;
    return 0;
}

int notes_is_open(void)
{
    return g_open;
}

void notes_close(void)
{
    if (!g_open)
        return;
    autosave();
    g_open = 0;
}

/* ---- input ---------------------------------------------------------- */
static void query_changed(void)
{
    g_query[g_qlen] = '\0';
    g_list_scroll = 0u;
    build_view();
    if (view_pos_of(g_cur) < 0 && g_vcount) {
        autosave();
        open_index((int)g_view[0]);
        g_redraw |= R_PHEAD | R_CONTENT | R_TOOL;
    }
    g_redraw |= R_HEAD | R_LIST;
}

static void scroll_by(int dir)
{
    if (g_focus_list) {
        uint32_t max = g_vcount > G.cards_vis ? g_vcount - G.cards_vis : 0u;
        if (dir < 0)
            g_list_scroll = g_list_scroll ? g_list_scroll - 1u : 0u;
        else
            g_list_scroll = g_list_scroll < max ? g_list_scroll + 1u : max;
        g_redraw |= R_LIST;
    } else {
        uint32_t total = total_lines(), max = total > G.rows ? total - G.rows : 0u;
        if (dir < 0)
            g_scroll = g_scroll > 3u ? g_scroll - 3u : 0u;
        else
            g_scroll = g_scroll + 3u < max ? g_scroll + 3u : max;
        g_redraw |= R_CONTENT;
    }
}

void notes_handle_key(char key)
{
    if (!g_open)
        return;
    update_geometry();

    if (g_search_focus) {
        if (key == 0x1B) {
            g_qlen = 0u;
            g_search_focus = 0;
            query_changed();
        } else if (key == '\n' || key == '\r') {
            g_search_focus = 0;
            g_redraw |= R_HEAD;
        } else if ((key == '\b' || key == 0x7F) && g_qlen) {
            --g_qlen;
            query_changed();
        } else if (key >= 0x20 && key <= 0x7E && g_qlen + 1u < QUERY_MAX) {
            g_query[g_qlen++] = key;
            query_changed();
        }
        return;
    }
    if (key == 0x1B) {
        if (g_editing)
            leave_edit();
        else
            notes_close();
        return;
    }
    if (key == 0x13) {                          /* Ctrl+S */
        (void)save_note();
        g_redraw |= R_PHEAD | R_LIST;
    } else if (key == 0x0E) {                   /* Ctrl+N */
        new_note();
        g_redraw = R_ALL;
    } else if (key == 0x06) {                   /* Ctrl+F */
        g_search_focus = 1;
        g_redraw |= R_HEAD;
    } else if (key == 0x1A) {                   /* Ctrl+Z */
        do_undo(0);
        g_redraw |= R_TOOL;
    } else if (key == 0x19) {                   /* Ctrl+Y */
        do_undo(1);
        g_redraw |= R_TOOL;
    } else if (key == 0x02) {                   /* Ctrl+B */
        insert_bold();
        g_redraw |= R_TOOL;
    } else if (key == 0x15) {
        scroll_by(-1);
    } else if (key == 0x04) {
        scroll_by(1);
    } else if (g_cur < 0 || g_notes[g_cur].trashed) {
        return;
    } else if (key == '\b' || key == 0x7F) {
        backspace();
        g_redraw |= R_TOOL;
    } else if (key == '\n' || key == '\r') {
        insert_char('\n');
        g_redraw |= R_TOOL;
    } else if (key == '\t') {
        insert_char(' ');
        insert_char(' ');
    } else if (key >= 0x20 && key <= 0x7E) {
        insert_char(key);
        g_redraw |= R_TOOL;
    }
}

static uint32_t edit_index_at(uint32_t px, uint32_t py)
{
    uint32_t row = py > G.cy ? (py - G.cy) / LINE_H : 0u;
    uint32_t l = g_scroll + row, k, end, w = 0u, dx;
    if (l >= g_lines)
        l = g_lines - 1u;
    end = line_end_edit(l);
    if (end > g_line_start[l] && g_text[end - 1u] == '\n')
        --end;
    dx = px > G.cx ? px - G.cx : 0u;
    for (k = g_line_start[l]; k < end; ++k) {
        uint32_t c = cwb((unsigned char)g_text[k], 0);
        if (dx < w + c / 2u)
            return k;
        w += c;
    }
    return end;
}

static uint32_t view_index_at(uint32_t px, uint32_t py)
{
    uint32_t row = py > G.cy ? (py - G.cy) / LINE_H : 0u;
    uint32_t l = g_scroll + row, k, x;
    const vline_t *v;
    int tb;
    if (!g_vlines)
        return 0u;
    if (l >= g_vlines)
        l = g_vlines - 1u;
    v = &g_vl[l];
    x = G.cx + ((v->kind == VK_TODO || v->kind == VK_DONE || v->kind == VK_BULLET ||
                 v->kind == VK_QUOTE) ? INDENT : 0u);
    tb = (v->flags & VF_BOLD) != 0;
    for (k = v->start; k < v->end;) {
        uint32_t c;
        if (g_text[k] == '*' && k + 1u < v->end && g_text[k + 1u] == '*') {
            tb ^= 1;
            k += 2u;
            continue;
        }
        c = cwb((unsigned char)g_text[k], v->kind == VK_HEAD || tb);
        if (px < x + c / 2u)
            return k;
        x += c;
        ++k;
    }
    return v->end;
}

static void click_content(uint32_t x, uint32_t y)
{
    uint32_t i;
    g_focus_list = 0;
    if (g_cur < 0)
        return;
    if (g_editing) {
        g_cursor = edit_index_at(x, y);
        g_last_kind = 0;
        g_redraw |= R_CONTENT;
        return;
    }
    for (i = 0u; i < g_ncheck; ++i) {
        const check_t *c = &g_check[i];
        if (x >= c->x && x < c->x + c->w + 8u && y >= c->y && y < c->y + c->h + 4u &&
            !g_locked && !g_notes[g_cur].trashed) {
            g_text[c->mark] = g_text[c->mark] == ' ' ? 'x' : ' ';
            g_dirty = 1;
            relayout();
            (void)save_note();
            refresh_current_preview();
            g_redraw |= R_CONTENT | R_PHEAD | R_LIST;
            return;
        }
    }
    enter_edit(view_index_at(x, y));
    g_redraw |= R_TOOL;
}

void notes_handle_click(uint32_t x, uint32_t y)
{
    rect_t r[PB_COUNT], cr;
    uint32_t i;
    if (!g_open)
        return;
    update_geometry();

    /* anything but the search box takes the focus away from it */
    cr.x = G.search_x; cr.y = G.search_y; cr.w = G.search_w; cr.h = G.search_h;
    if (g_search_focus && !in_rect(&cr, x, y)) {
        g_search_focus = 0;
        g_redraw |= R_HEAD;
    }
    if (in_rect(&cr, x, y)) {
        if (!g_search_focus) {
            g_search_focus = 1;
            g_redraw |= R_HEAD;
        }
        return;
    }
    cr.x = G.close_x; cr.y = G.close_y; cr.w = G.close_s; cr.h = G.close_s;
    if (in_rect(&cr, x, y)) {
        notes_close();
        return;
    }
    if (y < G.body_y || y >= G.body_y + G.body_h)
        return;

    if (x < G.list_x) {                                 /* sidebar */
        for (i = 0u; i < 7u; ++i) {
            rect_t row = side_row(i);
            if (in_rect(&row, x, y)) {
                set_filter((int)i);
                g_redraw = R_ALL;
                return;
            }
        }
        return;
    }
    if (x < G.pane_x) {                                 /* list */
        g_focus_list = 1;
        cr.x = G.new_x; cr.y = G.new_y; cr.w = G.new_w; cr.h = G.new_h;
        if (in_rect(&cr, x, y)) {
            if (g_filter == F_TRASH)
                empty_trash();
            else
                new_note();
            g_redraw = R_ALL;
            return;
        }
        if (y >= G.cards_y) {
            uint32_t k = (y - G.cards_y) / (G.card_h + 8u);
            if (k < G.cards_vis && g_list_scroll + k < g_vcount) {
                select_view_pos(g_list_scroll + k);
                g_redraw = R_ALL & ~(R_FRAME | R_HEAD | R_SIDE);
                g_redraw |= R_LIST | R_PHEAD | R_CONTENT | R_TOOL;
            }
        }
        return;
    }

    /* editor pane */
    pane_rects(r);
    if (in_rect(&r[PB_EDIT], x, y)) {
        if (g_editing)
            leave_edit();
        else
            enter_edit(g_len);
        g_redraw |= R_TOOL;
        return;
    }
    if (in_rect(&r[PB_FAV], x, y)) {
        toggle_fav();
        g_redraw |= R_PHEAD | R_LIST | R_SIDE;
        return;
    }
    if (in_rect(&r[PB_TRASH], x, y)) {
        trash_current();
        g_redraw = R_ALL;
        return;
    }
    if (in_rect(&r[PB_RESTORE], x, y)) {
        restore_current();
        g_redraw = R_ALL;
        return;
    }
    if (in_rect(&r[PB_DELETE], x, y)) {
        delete_forever();
        g_redraw = R_ALL;
        return;
    }
    if (in_rect(&r[PB_PILL], x, y)) {
        cycle_tag();
        g_redraw |= R_PHEAD | R_LIST | R_SIDE;
        return;
    }
    if (g_cur >= 0 && !g_notes[g_cur].trashed && y >= G.tool_y) {
        for (i = 0u; i < T_COUNT; ++i) {
            rect_t t = tool_rect(i);
            if (tool_fits(i) && in_rect(&t, x, y)) {
                tool_action(i);
                g_redraw |= R_TOOL;
                return;
            }
        }
        return;
    }
    if (y >= G.cy && y < G.tool_y && x >= G.pane_x)
        click_content(x, y);
}
