/*
 * NebulaOS Desktop UI
 *
 * Minimal desktop shell rendered in text mode with simple window objects.
 */

#include "../include/desktop.h"
#include "../include/vgacon.h"
#include "../include/mouse.h"
#include "../include/usb_mouse.h"
#include "../include/string.h"
#include "../include/framebuffer.h"
#include "../include/fs.h"
#include "../include/disk_fs.h"
#include "../include/ui_font.h"
#include "../include/nebula_paths.h"
#include "../include/shell.h"
#include "../include/pit.h"
#include "../apps/terminal/terminal.h"

#define FILE_MANAGER_INPUT_MAX 128
#define FILE_MANAGER_HISTORY_MAX 16

static int g_file_manager_open;
static int g_file_manager_search_active;
static char g_file_manager_search[FS_NAME_MAX];
static uint32_t g_file_manager_search_length;
static int g_file_manager_selected = -1;
static char g_file_manager_path[256] = "/";
static char g_file_manager_history[FILE_MANAGER_HISTORY_MAX][256];
static int g_file_manager_history_count;
static int g_file_manager_history_index;
static char g_file_manager_status[48] = "RAM file system";
static fs_dirent_t g_file_manager_entries[FS_DIRENT_MAX];
static int g_file_manager_entry_count;
static int g_file_manager_visible[FS_DIRENT_MAX];
static int g_file_manager_visible_count;
static uint32_t g_file_manager_scroll_offset;
static int g_file_manager_context_open;
static uint32_t g_file_manager_context_x;
static uint32_t g_file_manager_context_y;
static int g_file_manager_context_has_target;
static fs_dirent_t g_file_manager_context_target;
static char g_file_manager_action_source[256];
static int g_file_manager_create_kind;
static char g_file_manager_create_name[FILE_MANAGER_INPUT_MAX];
static uint32_t g_file_manager_create_length;
static char g_file_manager_create_error[32];

#define FILE_MANAGER_PLACE_COUNT 8u
#define FILE_MANAGER_COPY_DEPTH 8
#define FILE_MANAGER_CONTENT_MAX 16384 /* what the viewer/editor holds in RAM */

static char g_file_manager_clipboard[256]; /* full path, empty = nothing */
static int g_viewer_open;
static int g_viewer_editing;
static int g_viewer_truncated; /* file is bigger than the buffer: view only */
static int g_viewer_dirty;
static uint32_t g_viewer_scroll;
static uint32_t g_viewer_lines;
static uint32_t g_viewer_cursor;
static char g_viewer_name[FS_NAME_MAX];
static char g_viewer_path[256];
static char g_viewer_text[FILE_MANAGER_CONTENT_MAX];

static const char *g_file_manager_place_names[FILE_MANAGER_PLACE_COUNT] = {
    "Home", "Desktop", "Documents", "Downloads", "Pictures", "Music",
    "Videos", "Computer"
};
static const char *g_file_manager_place_paths[FILE_MANAGER_PLACE_COUNT] = {
    "/home", "/home/Desktop", "/home/Documents", "/home/Downloads",
    "/home/Pictures", "/home/Music", "/home/Videos", "/"
};

/* How many sidebar rows fit in a window of this height */
static uint32_t file_manager_place_fit(uint32_t window_h)
{
    uint32_t fit = window_h > 188u ? (window_h - 188u) / 36u : 0u;
    return fit < FILE_MANAGER_PLACE_COUNT ? fit : FILE_MANAGER_PLACE_COUNT;
}

/* First boot only: create the standard user folders. The marker file keeps
 * folders the user deleted from coming back. */
static void file_manager_create_defaults(void)
{
    static const char *folders[] = {
        "/home", "/etc", "/home/Desktop", "/home/Documents",
        "/home/Downloads", "/home/Pictures", "/home/Music", "/home/Videos"
    };
    fs_stat_t stat;
    uint32_t i;
    int complete = 1;

    if (fs_stat("/etc/.setup_done", &stat) == 0)
        return;
    for (i = 0; i < sizeof(folders) / sizeof(folders[0]); ++i) {
        if (fs_stat(folders[i], &stat) < 0 && fs_mkdir(folders[i]) < 0)
            complete = 0;
    }
    if (fs_stat("/home/Documents/Welcome.txt", &stat) < 0)
        (void)fs_create("/home/Documents/Welcome.txt", "Welcome to NebulaOS.\n");
    if (complete)
        (void)fs_create("/etc/.setup_done", "1");
}

/* System directories are recreated at every boot if one is missing. */
static void nebula_ensure_system_dirs(void)
{
    static const char *dirs[] = { NEBULA_SYSTEM_DIRS };
    fs_stat_t stat;
    uint32_t i;

    for (i = 0; i < sizeof(dirs) / sizeof(dirs[0]); ++i) {
        if (fs_stat(dirs[i], &stat) < 0)
            (void)fs_mkdir(dirs[i]);
    }
}

static void file_manager_set_storage_status(void)
{
    if (!disk_fs_is_ready())
        strcpy(g_file_manager_status, "RAM only");
    else if (fs_disk_save_ok())
        strcpy(g_file_manager_status, "Saved to disk");
    else
        strcpy(g_file_manager_status, "Disk save failed");
}

static char file_manager_lower_ascii(char value)
{
    return value >= 'A' && value <= 'Z'
               ? (char)(value - 'A' + 'a') : value;
}

static int file_manager_name_matches_search(const char *name)
{
    uint32_t start;
    if (!g_file_manager_search_length)
        return 1;
    for (start = 0; name[start]; ++start) {
        uint32_t offset = 0;
        while (g_file_manager_search[offset] && name[start + offset] &&
               file_manager_lower_ascii(name[start + offset]) ==
                   file_manager_lower_ascii(g_file_manager_search[offset]))
            ++offset;
        if (offset == g_file_manager_search_length)
            return 1;
    }
    return 0;
}

static void gui_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     uint32_t color);

static uint32_t gui_color(uint8_t r, uint8_t g, uint8_t b)
{
    return framebuffer_rgb(r, g, b);
}

/* Theme: "event horizon" */
#define C_WINDOW    gui_color(8u, 8u, 11u)
#define C_TITLE     gui_color(13u, 13u, 18u)
#define C_SIDEBAR   gui_color(12u, 12u, 16u)
#define C_SURFACE   gui_color(5u, 5u, 8u)
#define C_FIELD     gui_color(3u, 3u, 5u)
#define C_LINE      gui_color(36u, 33u, 48u)
#define C_HOVER     gui_color(25u, 22u, 36u)
#define C_SELECT    gui_color(22u, 15u, 40u)
#define C_ACCENT    gui_color(139u, 92u, 246u)
#define C_TEXT      gui_color(206u, 202u, 218u)
#define C_MUTED     gui_color(108u, 102u, 126u)
#define C_DANGER    gui_color(184u, 50u, 74u)
#define C_SHADOW    gui_color(1u, 1u, 2u)

/*
 * Flicker-free drawing: the window is composed in RAM one horizontal strip at
 * a time, and only the finished strip is copied to the screen.
 */
#define GUI_BAND_W 1216u
#define GUI_BAND_H 32u

static uint32_t g_band[GUI_BAND_W * GUI_BAND_H];
static int g_band_active;
static uint32_t g_band_x, g_band_y, g_band_w, g_band_h;

static volatile uint32_t *gui_screen_pixel(uint32_t x, uint32_t y)
{
    return (volatile uint32_t *)(uintptr_t)(framebuffer_get_address() +
               y * framebuffer_get_pitch() + x * 4u);
}

static void gui_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     uint32_t color)
{
    uint32_t left, top, right, bottom, px, py;
    if (!g_band_active) {
        framebuffer_fill_rect(x, y, w, h, color);
        return;
    }
    left = x > g_band_x ? x : g_band_x;
    top = y > g_band_y ? y : g_band_y;
    right = x + w < g_band_x + g_band_w ? x + w : g_band_x + g_band_w;
    bottom = y + h < g_band_y + g_band_h ? y + h : g_band_y + g_band_h;
    for (py = top; py < bottom; ++py)
        for (px = left; px < right; ++px)
            g_band[(py - g_band_y) * g_band_w + (px - g_band_x)] = color;
}

/* Alpha-blend one pixel. Works byte by byte, so any 8:8:8 channel order is fine. */
static void gui_blend_pixel(uint32_t x, uint32_t y, uint32_t color, uint32_t alpha)
{
    uint32_t under, result = 0u, shift;
    uint32_t *band = NULL;
    if (alpha == 0u)
        return;
    if (g_band_active) {
        if (x < g_band_x || x >= g_band_x + g_band_w ||
            y < g_band_y || y >= g_band_y + g_band_h)
            return;
        band = &g_band[(y - g_band_y) * g_band_w + (x - g_band_x)];
    } else if (x >= framebuffer_get_width() || y >= framebuffer_get_height()) {
        return;
    }
    if (alpha >= 255u) {
        if (band)
            *band = color;
        else
            framebuffer_put_pixel(x, y, color);
        return;
    }
    under = band ? *band : *gui_screen_pixel(x, y);
    for (shift = 0u; shift < 24u; shift += 8u) {
        uint32_t a = (color >> shift) & 0xFFu;
        uint32_t b = (under >> shift) & 0xFFu;
        result |= ((a * alpha + b * (255u - alpha)) / 255u) << shift;
    }
    if (band)
        *band = result;
    else
        framebuffer_put_pixel(x, y, result);
}

/* Filled rectangle with anti-aliased rounded corners. */
static void gui_round_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                           uint32_t r, uint32_t color)
{
    uint32_t px, py;
    if (w < 2u * r || h < 2u * r) {
        gui_fill(x, y, w, h, color);
        return;
    }
    gui_fill(x + r, y, w - 2u * r, r, color);
    gui_fill(x, y + r, w, h - 2u * r, color);
    gui_fill(x + r, y + h - r, w - 2u * r, r, color);
    for (py = 0u; py < r; ++py) {
        for (px = 0u; px < r; ++px) {
            uint32_t hits = 0u, sx, sy, alpha;
            for (sy = 0u; sy < 4u; ++sy) {
                for (sx = 0u; sx < 4u; ++sx) {
                    uint32_t dx = 8u * r - (8u * px + 2u * sx + 1u);
                    uint32_t dy = 8u * r - (8u * py + 2u * sy + 1u);
                    if (dx * dx + dy * dy <= 64u * r * r)
                        ++hits;
                }
            }
            alpha = hits * 255u / 16u;
            gui_blend_pixel(x + px, y + py, color, alpha);
            gui_blend_pixel(x + w - 1u - px, y + py, color, alpha);
            gui_blend_pixel(x + px, y + h - 1u - py, color, alpha);
            gui_blend_pixel(x + w - 1u - px, y + h - 1u - py, color, alpha);
        }
    }
}

/* Rounded box with a one pixel border. */
static void gui_box(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t r,
                    uint32_t border, uint32_t fill)
{
    gui_round_rect(x, y, w, h, r, border);
    gui_round_rect(x + 1u, y + 1u, w - 2u, h - 2u, r - 1u, fill);
}

static uint32_t gui_glyph_index(char ch)
{
    return (ch >= 32 && ch <= 126) ? (uint32_t)(ch - 32) : (uint32_t)('?' - 32);
}

static uint32_t gui_text_width(const char *text, int bold)
{
    uint32_t width = 0u;
    const uint8_t *widths = bold ? ui_bold_width : ui_regular_width;
    while (text && *text)
        width += widths[gui_glyph_index(*text++)];
    return width;
}

/* Draws text and clips it to max_w pixels, ending with ".." when cut. */
static void gui_text(uint32_t x, uint32_t y, const char *text, uint32_t max_w,
                     int bold, uint32_t color)
{
    const uint8_t *widths = bold ? ui_bold_width : ui_regular_width;
    const uint16_t *offsets = bold ? ui_bold_offset : ui_regular_offset;
    const uint8_t *alpha = bold ? ui_bold_alpha : ui_regular_alpha;
    uint32_t used = 0u, dots, limit;
    int cut, tail = 0;

    if (!text || (g_band_active && (y >= g_band_y + g_band_h ||
                                    y + UI_FONT_HEIGHT <= g_band_y)))
        return;
    cut = gui_text_width(text, bold) > max_w;
    dots = 2u * widths['.' - 32];
    limit = cut ? (max_w > dots ? max_w - dots : 0u) : max_w;

    while (tail < 2) {
        uint32_t glyph, gx, gy;
        char ch = *text;
        if (!ch || used + widths[gui_glyph_index(ch)] > limit) {
            if (!cut)
                break;
            ch = '.';
            ++tail;
        } else {
            ++text;
        }
        glyph = gui_glyph_index(ch);
        for (gy = 0u; gy < UI_FONT_HEIGHT; ++gy)
            for (gx = 0u; gx < widths[glyph]; ++gx)
                gui_blend_pixel(x + used + gx, y + gy, color,
                    alpha[offsets[glyph] + gy * widths[glyph] + gx]);
        used += widths[glyph];
    }
}

static void gui_text_centered(uint32_t x, uint32_t y, uint32_t w,
                              const char *text, int bold, uint32_t color)
{
    uint32_t text_w = gui_text_width(text, bold);
    gui_text(text_w < w ? x + (w - text_w) / 2u : x, y, text, w, bold, color);
}

static void gui_cross(uint32_t x, uint32_t y, uint32_t color)
{
    uint32_t i;
    for (i = 0u; i < 9u; ++i) {
        gui_fill(x + i, y + i, 2u, 1u, color);
        gui_fill(x + 8u - i, y + i, 2u, 1u, color);
    }
}

/* direction: 0 left, 1 right, 2 up, 3 down */
static void gui_chevron(uint32_t x, uint32_t y, int direction, uint32_t color)
{
    uint32_t i;
    for (i = 0u; i < 5u; ++i) {
        uint32_t d = i < 3u ? i : 4u - i;
        if (direction < 2)
            gui_fill(x + (direction ? d * 2u : 4u - d * 2u),
                                  y + i * 2u, 2u, 2u, color);
        else
            gui_fill(x + i * 2u,
                                  y + (direction == 3 ? d * 2u : 4u - d * 2u),
                                  2u, 2u, color);
    }
}

/* 56x44 folder: a black slab with a violet rim */
static void gui_folder_emblem(uint32_t x, uint32_t y, const char *name)
{
    uint32_t c = C_ACCENT, i;
    uint32_t body = gui_color(18u, 13u, 30u);
    if (strcmp(name, "Desktop") == 0) {
        gui_box(x + 19u, y + 17u, 18u, 12u, 2u, c, body);
        gui_fill(x + 27u, y + 29u, 2u, 3u, c);
        gui_fill(x + 23u, y + 32u, 10u, 1u, c);
    } else if (strcmp(name, "Documents") == 0) {
        for (i = 0u; i < 4u; ++i)
            gui_fill(x + 20u, y + 18u + i * 4u,
                                  i == 3u ? 10u : 16u, 2u, c);
    } else if (strcmp(name, "Downloads") == 0) {
        gui_fill(x + 27u, y + 16u, 2u, 11u, c);
        gui_chevron(x + 23u, y + 23u, 3, c);
        gui_fill(x + 20u, y + 31u, 16u, 2u, c);
    } else if (strcmp(name, "Pictures") == 0) {
        gui_round_rect(x + 32u, y + 17u, 6u, 6u, 3u, c);
        for (i = 0u; i < 10u; ++i)
            gui_fill(x + 25u - i, y + 22u + i, 2u * i + 2u, 1u, c);
    } else if (strcmp(name, "Music") == 0) {
        gui_fill(x + 29u, y + 17u, 2u, 13u, c);
        gui_fill(x + 31u, y + 17u, 5u, 3u, c);
        gui_round_rect(x + 22u, y + 26u, 9u, 7u, 3u, c);
    } else if (strcmp(name, "Videos") == 0) {
        for (i = 0u; i < 15u; ++i)
            gui_fill(x + 23u, y + 17u + i,
                                  2u + (i < 8u ? i : 14u - i) * 3u / 2u, 1u, c);
    } else {
        gui_fill(x + 8u, y + 36u, 40u, 1u, c);
    }
}

static void gui_folder_icon(uint32_t x, uint32_t y, const char *name)
{
    uint32_t rim = gui_color(94u, 66u, 158u);
    gui_box(x, y, 26u, 16u, 4u, rim, gui_color(18u, 13u, 30u));
    gui_box(x, y + 8u, 56u, 36u, 5u, rim, gui_color(18u, 13u, 30u));
    gui_fill(x + 1u, y + 9u, 24u, 7u, gui_color(18u, 13u, 30u));
    gui_folder_emblem(x, y, name);
}

/* 36x46 document with a folded corner and its extension */
static void gui_file_icon(uint32_t x, uint32_t y, uint32_t behind,
                          const char *name)
{
    char extension[4];
    const char *dot = NULL;
    uint32_t i, n = 0u;

    gui_box(x, y, 36u, 46u, 4u, gui_color(66u, 62u, 82u),
            gui_color(15u, 15u, 21u));
    for (i = 0u; i < 11u; ++i) {
        gui_fill(x + 25u + i, y + i, 11u - i, 1u, behind);
        gui_fill(x + 25u, y + i, i + 1u, 1u,
                              gui_color(66u, 62u, 82u));
    }
    for (i = 1u; name[0] && name[i]; ++i)
        if (name[i] == '.')
            dot = name + i + 1u;
    while (dot && dot[n] && n < 3u) {
        char ch = dot[n];
        extension[n++] = ch >= 'a' && ch <= 'z' ? (char)(ch - 'a' + 'A') : ch;
    }
    extension[n] = '\0';
    if (n) {
        gui_text_centered(x + 1u, y + 22u, 34u, extension, 0, C_ACCENT);
    } else {
        gui_fill(x + 8u, y + 24u, 20u, 1u, C_MUTED);
        gui_fill(x + 8u, y + 30u, 14u, 1u, C_MUTED);
    }
}

/* Targeting brackets around the selected item */
static void gui_brackets(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                         uint32_t color)
{
    uint32_t i;
    for (i = 0u; i < 4u; ++i) {
        uint32_t cx = (i & 1u) ? x + w - 12u : x;
        uint32_t cy = (i & 2u) ? y + h - 2u : y;
        gui_fill(cx, cy, 12u, 2u, color);
        gui_fill((i & 1u) ? x + w - 2u : x,
                              (i & 2u) ? y + h - 12u : y, 2u, 12u, color);
    }
}

/* Faint, fixed stars so the empty space is not flat */
static void gui_stars(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t i, seed = 2463u;
    for (i = 0u; i < 90u; ++i) {
        uint32_t sx, sy, glow;
        seed = seed * 1103515245u + 12345u;
        sx = (seed >> 8) % w;
        seed = seed * 1103515245u + 12345u;
        sy = (seed >> 8) % h;
        glow = i % 9u == 0u ? 170u : 55u + i % 40u;
        gui_blend_pixel(x + sx, y + sy, gui_color(190u, 175u, 255u), glow);
    }
}

static void gui_format_uint(uint32_t value, const char *suffix, char *out)
{
    char digits[10];
    uint32_t n = 0u, p = 0u;
    do {
        digits[n++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value);
    while (n)
        out[p++] = digits[--n];
    strcpy(out + p, suffix);
}

static void file_manager_layout(uint32_t *x, uint32_t *y,
                                uint32_t *w, uint32_t *h)
{
    uint32_t screen_w = framebuffer_get_width();
    uint32_t screen_h = framebuffer_get_height();
    *w = screen_w * 94u / 100u;
    *h = screen_h * 84u / 100u;
    if (*w > 1200u) *w = 1200u;
    if (*h > 720u) *h = 720u;
    if (*w < 520u) *w = screen_w > 24u ? screen_w - 24u : screen_w;
    if (*h < 360u) *h = screen_h > 40u ? screen_h - 40u : screen_h;
    *x = (screen_w - *w) / 2u;
    *y = (screen_h - *h) / 2u;
    if (*y > 12u)
        *y -= 12u;
}

static int file_manager_entry_before(const fs_dirent_t *a, const fs_dirent_t *b)
{
    uint32_t i;
    if ((a->type == FS_TYPE_DIR) != (b->type == FS_TYPE_DIR))
        return a->type == FS_TYPE_DIR;
    for (i = 0; a->name[i] && b->name[i]; ++i) {
        char left = file_manager_lower_ascii(a->name[i]);
        char right = file_manager_lower_ascii(b->name[i]);
        if (left != right)
            return left < right;
    }
    return !a->name[i] && b->name[i];
}

static void file_manager_sort_visible(void)
{
    int i, j;
    for (i = 1; i < g_file_manager_visible_count; ++i) {
        int current = g_file_manager_visible[i];
        for (j = i; j > 0 && file_manager_entry_before(
                 &g_file_manager_entries[current],
                 &g_file_manager_entries[g_file_manager_visible[j - 1]]); --j)
            g_file_manager_visible[j] = g_file_manager_visible[j - 1];
        g_file_manager_visible[j] = current;
    }
}

static void file_manager_refresh(void)
{
    g_file_manager_entry_count = fs_readdir(g_file_manager_path,
                                             g_file_manager_entries,
                                             FS_DIRENT_MAX);
    g_file_manager_visible_count = 0;
    g_file_manager_selected = -1;
    g_file_manager_scroll_offset = 0;
    if (g_file_manager_entry_count < 0) {
        g_file_manager_entry_count = 0;
        strcpy(g_file_manager_status, "Cannot read folder");
        return;
    }
    file_manager_set_storage_status();
    for (int i = 0; i < g_file_manager_entry_count; ++i) {
        if (g_file_manager_entries[i].name[0] != '.' &&
            file_manager_name_matches_search(g_file_manager_entries[i].name))
            g_file_manager_visible[g_file_manager_visible_count++] = i;
    }
    file_manager_sort_visible();
}

static int file_manager_navigate(const char *path, int record_history)
{
    fs_stat_t stat;
    int i;
    if (!path || path[0] != '/' || strlen(path) >= sizeof(g_file_manager_path) ||
        fs_stat(path, &stat) < 0 || (stat.st_mode & S_IFMT) != S_IFDIR)
        return -1;
    if (strcmp(path, g_file_manager_path) == 0)
        return 0;

    if (record_history) {
        if (g_file_manager_history_count == 0) {
            strcpy(g_file_manager_history[0], g_file_manager_path);
            g_file_manager_history_count = 1;
            g_file_manager_history_index = 0;
        }
        g_file_manager_history_count = g_file_manager_history_index + 1;
        if (g_file_manager_history_count == FILE_MANAGER_HISTORY_MAX) {
            for (i = 1; i < FILE_MANAGER_HISTORY_MAX; ++i)
                strcpy(g_file_manager_history[i - 1],
                       g_file_manager_history[i]);
            --g_file_manager_history_count;
            --g_file_manager_history_index;
        }
        strcpy(g_file_manager_history[g_file_manager_history_count], path);
        g_file_manager_history_index = g_file_manager_history_count++;
    }
    strcpy(g_file_manager_path, path);
    file_manager_refresh();
    return 0;
}

static void file_manager_history_reset(void)
{
    fs_stat_t stat;
    const char *start = fs_stat("/home", &stat) == 0 ? "/home" : "/";
    strcpy(g_file_manager_path, start);
    g_file_manager_search_active = 0;
    g_file_manager_search_length = 0;
    g_file_manager_search[0] = '\0';
    strcpy(g_file_manager_history[0], start);
    g_file_manager_history_count = 1;
    g_file_manager_history_index = 0;
    file_manager_refresh();
}

static int file_manager_history_move(int direction)
{
    int target = g_file_manager_history_index + direction;
    fs_stat_t stat;
    if (target < 0 || target >= g_file_manager_history_count)
        return -1;
    if (fs_stat(g_file_manager_history[target], &stat) < 0 ||
        (stat.st_mode & S_IFMT) != S_IFDIR) {
        strcpy(g_file_manager_status, "Path no longer exists");
        return -1;
    }
    g_file_manager_history_index = target;
    strcpy(g_file_manager_path, g_file_manager_history[target]);
    file_manager_refresh();
    return 0;
}

static void file_manager_content_layout(uint32_t x, uint32_t y,
                                       uint32_t w, uint32_t h,
                                       uint32_t *sidebar_w,
                                       uint32_t *content_x,
                                       uint32_t *content_y,
                                       uint32_t *content_w,
                                       uint32_t *details_x,
                                       int *show_details)
{
    uint32_t right = x + w - 16u;
    *sidebar_w = w < 680u ? 120u : 142u;
    *content_x = x + 16u + *sidebar_w + 12u;
    *content_y = y + 98u;
    *show_details = w >= 980u;
    *details_x = 0u;
    if (*show_details) {
        *details_x = right - 210u;
        *content_w = *details_x - 12u - *content_x;
    } else {
        *content_w = right - *content_x;
    }
    (void)h;
}

static void file_manager_grid_metrics(uint32_t content_w,
                                      uint32_t content_h,
                                      uint32_t *columns,
                                      uint32_t *rows,
                                      uint32_t *cell_w,
                                      uint32_t *cell_h,
                                      uint32_t *capacity)
{
    uint32_t usable_w = content_w > 18u ? content_w - 18u : content_w;
    *columns = usable_w / 112u;
    if (*columns == 0u) *columns = 1u;
    if (*columns > 6u) *columns = 6u;
    *rows = content_h > 36u ? (content_h - 36u) / 120u : 1u;
    if (*rows == 0u) *rows = 1u;
    *cell_w = usable_w / *columns;
    *cell_h = 120u;
    *capacity = *columns * *rows;
}

static uint32_t file_manager_scroll_max(uint32_t visible_rows);
static void file_manager_clamp_scroll(uint32_t visible_rows);

static int file_manager_grid_hit(uint32_t mouse_x, uint32_t mouse_y,
                                 uint32_t content_x, uint32_t grid_top,
                                 uint32_t content_w, uint32_t grid_h,
                                 uint32_t columns, uint32_t rows,
                                 uint32_t cell_w, uint32_t cell_h,
                                 uint32_t capacity, uint32_t *visible_index)
{
    uint32_t rel_x, rel_y, col, row, offset;
    if (mouse_x < content_x + 4u ||
        mouse_x >= content_x + content_w - 16u ||
        mouse_y < grid_top + 2u || mouse_y >= grid_top + grid_h)
        return 0;
    rel_x = mouse_x - (content_x + 4u);
    rel_y = mouse_y - (grid_top + 2u);
    col = rel_x / cell_w;
    row = rel_y / cell_h;
    offset = row * columns + col;
    if (col >= columns || row >= rows || offset >= capacity ||
        rel_x % cell_w >= cell_w - 8u ||
        rel_y % cell_h >= cell_h - 8u)
        return 0;
    *visible_index = g_file_manager_scroll_offset + offset;
    return *visible_index < (uint32_t)g_file_manager_visible_count;
}

static int file_manager_scrollbar_click(uint32_t mouse_y, uint32_t grid_top,
                                        uint32_t grid_h, uint32_t capacity)
{
    uint32_t scroll_max = file_manager_scroll_max(capacity);
    uint32_t track_top, track_height, thumb_height, thumb_y;
    uint32_t max_thumb_offset, relative_y;
    if (!scroll_max || mouse_y < grid_top || mouse_y >= grid_top + grid_h)
        return 0;
    track_top = grid_top + 16u;
    track_height = grid_h > 32u ? grid_h - 32u : 1u;
    thumb_height = track_height * capacity /
                   (uint32_t)g_file_manager_visible_count;
    if (thumb_height < 18u) thumb_height = 18u;
    if (thumb_height > track_height) thumb_height = track_height;
    max_thumb_offset = track_height - thumb_height;
    thumb_y = track_top + g_file_manager_scroll_offset * max_thumb_offset /
                           scroll_max;
    relative_y = mouse_y - grid_top;
    if (relative_y < 16u) {
        g_file_manager_scroll_offset =
            g_file_manager_scroll_offset > capacity
                ? g_file_manager_scroll_offset - capacity : 0u;
    } else if (relative_y >= grid_h - 16u || mouse_y >= thumb_y + thumb_height) {
        g_file_manager_scroll_offset += capacity;
    } else if (mouse_y < thumb_y) {
        g_file_manager_scroll_offset =
            g_file_manager_scroll_offset > capacity
                ? g_file_manager_scroll_offset - capacity : 0u;
    } else if (max_thumb_offset) {
        uint32_t rel = mouse_y - track_top;
        if (rel > max_thumb_offset) rel = max_thumb_offset;
        g_file_manager_scroll_offset = rel * scroll_max / max_thumb_offset;
    }
    file_manager_clamp_scroll(capacity);
    g_file_manager_selected = -1;
    return 1;
}

static uint32_t file_manager_scroll_max(uint32_t visible_rows)
{
    return g_file_manager_visible_count > (int)visible_rows
               ? (uint32_t)g_file_manager_visible_count - visible_rows : 0u;
}

static void file_manager_clamp_scroll(uint32_t visible_rows)
{
    uint32_t maximum = file_manager_scroll_max(visible_rows);
    if (g_file_manager_scroll_offset > maximum)
        g_file_manager_scroll_offset = maximum;
}

static void file_manager_go_up(void)
{
    char parent_path[256];
    int length = (int)strlen(g_file_manager_path);
    int index;

    if (length <= 1)
        return;
    strcpy(parent_path, g_file_manager_path);
    while (length > 1 && parent_path[length - 1] == '/')
        parent_path[--length] = '\0';
    for (index = length - 1; index >= 0 && parent_path[index] != '/'; --index)
        ;
    if (index <= 0)
        parent_path[1] = '\0';
    else
        parent_path[index] = '\0';
    (void)file_manager_navigate(parent_path, 1);
}

static void file_manager_enter(const fs_dirent_t *entry)
{
    char next_path[256];
    uint32_t length;

    if (!entry || entry->type != FS_TYPE_DIR)
        return;
    if (strcmp(entry->name, ".") == 0)
        return;
    if (strcmp(entry->name, "..") == 0) {
        file_manager_go_up();
        return;
    }

    length = (uint32_t)strlen(g_file_manager_path);
    if (length + (length > 1u ? 1u : 0u) + strlen(entry->name) >= sizeof(next_path))
        return;
    strcpy(next_path, g_file_manager_path);
    if (length > 1u) {
        next_path[length++] = '/';
        next_path[length] = '\0';
    }
    strcpy(next_path + length, entry->name);
    (void)file_manager_navigate(next_path, 1);
}

static void file_manager_draw_context_menu(void)
{
    uint32_t x = g_file_manager_context_x;
    uint32_t y = g_file_manager_context_y;
    uint32_t w = 180u;
    uint32_t row_h = 36u;
    uint32_t h = (g_file_manager_context_has_target ? 5u : 3u) * row_h;

    gui_round_rect(x + 3u, y + 5u, w, h, 8u, C_SHADOW);
    gui_box(x, y, w, h, 8u, C_LINE, C_TITLE);
    if (g_file_manager_context_has_target) {
        gui_text(x + 14u, y + 10u, "Rename", 150u, 0, C_TEXT);
        gui_text(x + 14u, y + row_h + 10u, "Copy", 150u, 0, C_TEXT);
        gui_text(x + 14u, y + row_h * 2u + 10u, "Move to...", 150u, 0, C_TEXT);
        gui_fill(x + 8u, y + row_h * 3u, w - 16u, 1u, C_LINE);
        gui_text(x + 14u, y + row_h * 3u + 10u, "Delete", 150u, 0, C_DANGER);
        gui_text(x + 14u, y + row_h * 4u + 10u,
                 "Open Terminal Here", 158u, 0, C_ACCENT);
    } else {
        gui_text(x + 14u, y + 10u, "New folder", 150u, 0, C_TEXT);
        gui_text(x + 14u, y + row_h + 10u, "New file", 150u, 0, C_TEXT);
        gui_fill(x + 8u, y + row_h * 2u, w - 16u, 1u, C_LINE);
        gui_text(x + 14u, y + row_h * 2u + 10u, "Paste", 150u, 0,
                 g_file_manager_clipboard[0] ? C_TEXT : C_MUTED);
    }
}

static void file_manager_dialog_layout(uint32_t *x, uint32_t *y,
                                       uint32_t *w, uint32_t *h)
{
    uint32_t screen_w = framebuffer_get_width();
    uint32_t screen_h = framebuffer_get_height();
    *w = 380u;
    *h = 190u;
    *x = screen_w > *w ? (screen_w - *w) / 2u : 0u;
    *y = screen_h > *h ? (screen_h - *h) / 2u : 0u;
}

static void file_manager_draw_create_dialog(void)
{
    uint32_t x, y, w, h;
    const char *dialog_title;
    const char *field_label;
    const char *button_label;

    if (!g_file_manager_create_kind)
        return;
    file_manager_dialog_layout(&x, &y, &w, &h);
    gui_round_rect(x + 4u, y + 8u, w, h, 10u, C_SHADOW);
    gui_box(x, y, w, h, 10u, C_LINE, C_TITLE);
    dialog_title = g_file_manager_create_kind == 1 ? "New folder" :
                   g_file_manager_create_kind == 2 ? "New file" :
                   g_file_manager_create_kind == 3 ? "Rename" :
                   g_file_manager_create_kind == 4 ? "Move item" :
                   g_file_manager_create_kind == 5 ? "Delete item?" : "Go to folder";
    gui_text(x + 20u, y + 16u, dialog_title, w - 40u, 1, C_TEXT);

    if (g_file_manager_create_kind == 5) {
        gui_text(x + 20u, y + 62u, g_file_manager_context_target.name,
                 w - 40u, 0, C_TEXT);
        gui_text(x + 20u, y + 88u,
                 g_file_manager_context_target.type == FS_TYPE_DIR
                     ? "Everything inside is deleted too."
                     : "This cannot be undone.", w - 40u, 0, C_MUTED);
        button_label = "Delete";
    } else {
        const char *shown = g_file_manager_create_name;
        field_label = g_file_manager_create_kind == 6 ? "Absolute path" :
                      g_file_manager_create_kind == 4 ? "Destination folder" :
                      g_file_manager_create_kind == 3 ? "New name" : "Name";
        gui_text(x + 20u, y + 54u, field_label, w - 40u, 0, C_MUTED);
        gui_box(x + 18u, y + 77u, w - 36u, 32u, 6u, C_ACCENT, C_FIELD);
        if (g_file_manager_create_length > 0u) {
            /* keep the end of long input visible */
            while (*shown && gui_text_width(shown, 0) > w - 60u)
                ++shown;
            gui_text(x + 28u, y + 84u, shown, w - 56u, 0, C_TEXT);
        } else {
            gui_text(x + 28u, y + 84u,
                     g_file_manager_create_kind == 6 ? "/home/documents" :
                     g_file_manager_create_kind == 4 ? "/home" : "Type a name",
                     w - 56u, 0, C_MUTED);
        }
        gui_fill(x + 28u + gui_text_width(shown, 0), y + 85u,
                              1u, 15u, C_ACCENT);
        button_label = g_file_manager_create_kind == 6 ? "Go" :
                       g_file_manager_create_kind == 3 ? "Rename" :
                       g_file_manager_create_kind == 4 ? "Move" : "Create";
    }
    if (g_file_manager_create_error[0])
        gui_text(x + 20u, y + 117u, g_file_manager_create_error,
                 w - 40u, 0, C_DANGER);
    gui_round_rect(x + 174u, y + 143u, 92u, 30u, 6u,
                   g_file_manager_create_kind == 5 ? C_DANGER : C_ACCENT);
    gui_text_centered(x + 174u, y + 149u, 92u, button_label, 1,
                      gui_color(255u, 255u, 255u));
    gui_round_rect(x + 276u, y + 143u, 84u, 30u, 6u, C_HOVER);
    gui_text_centered(x + 276u, y + 149u, 84u, "Cancel", 0, C_TEXT);
}

static int file_manager_create_current_item(void)
{
    char full_path[256];
    uint32_t path_length;
    int created_kind = g_file_manager_create_kind;

    if (g_file_manager_create_length == 0u ||
        g_file_manager_create_name[0] == ' ' ||
        g_file_manager_create_name[g_file_manager_create_length - 1u] == ' ' ||
        strcmp(g_file_manager_create_name, ".") == 0 ||
        strcmp(g_file_manager_create_name, "..") == 0) {
        strcpy(g_file_manager_create_error, "Invalid name");
        return -1;
    }

    path_length = (uint32_t)strlen(g_file_manager_path);
    if (path_length + (path_length > 1u ? 1u : 0u) +
        g_file_manager_create_length >= sizeof(full_path)) {
        strcpy(g_file_manager_create_error, "Name too long");
        return -1;
    }

    strcpy(full_path, g_file_manager_path);
    if (path_length > 1u) {
        full_path[path_length++] = '/';
        full_path[path_length] = '\0';
    }
    strcpy(full_path + path_length, g_file_manager_create_name);

    if (g_file_manager_create_kind == 1) {
        if (fs_mkdir(full_path) < 0) {
            strcpy(g_file_manager_create_error, "Name exists or full");
            return -1;
        }
    } else {
        if (fs_create(full_path, "") < 0) {
            strcpy(g_file_manager_create_error, "Name exists or full");
            return -1;
        }
    }

    g_file_manager_create_kind = 0;
    g_file_manager_create_length = 0;
    g_file_manager_create_name[0] = '\0';
    g_file_manager_create_error[0] = '\0';
    file_manager_refresh();
    (void)created_kind;
    file_manager_set_storage_status();
    return 0;
}

static int file_manager_make_child_path(const char *parent, const char *name,
                                        char *output, uint32_t output_size)
{
    uint32_t parent_length;
    uint32_t name_length;

    if (!parent || !name || !output || output_size == 0u)
        return -1;
    parent_length = (uint32_t)strlen(parent);
    name_length = (uint32_t)strlen(name);
    if (name_length == 0u || parent_length +
        (parent_length > 1u ? 1u : 0u) + name_length >= output_size)
        return -1;

    strcpy(output, parent);
    if (parent_length > 1u) {
        output[parent_length++] = '/';
        output[parent_length] = '\0';
    }
    strcpy(output + parent_length, name);
    return 0;
}

/* Static, one slot per level: these are too large for the kernel stack. */
static fs_dirent_t g_copy_entries[FILE_MANAGER_COPY_DEPTH][FS_DIRENT_MAX];
static char g_copy_from[FILE_MANAGER_COPY_DEPTH][256];
static char g_copy_to[FILE_MANAGER_COPY_DEPTH][256];

static int file_manager_is_dots(const char *name)
{
    return strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
}

/* Removes a file or a whole folder: walk down to a leaf, delete it, repeat. */
static int file_manager_remove_tree(const char *path)
{
    static char current[256];
    static char child[256];
    fs_stat_t stat;
    int count, i;

    while (fs_stat(path, &stat) == 0) {
        strcpy(current, path);
        for (;;) {
            if (fs_stat(current, &stat) < 0)
                return -1;
            if ((stat.st_mode & S_IFMT) != S_IFDIR)
                break;
            count = fs_readdir(current, g_copy_entries[0], FS_DIRENT_MAX);
            for (i = 0; i < count &&
                     file_manager_is_dots(g_copy_entries[0][i].name); ++i)
                ;
            if (i >= count)
                break;
            if (file_manager_make_child_path(current, g_copy_entries[0][i].name,
                                             child, sizeof(child)) < 0)
                return -1;
            strcpy(current, child);
        }
        if (fs_delete(current) < 0)
            return -1;
    }
    return 0;
}

static int file_manager_copy_tree(const char *from, const char *to, int depth)
{
    fs_stat_t stat;
    int count, i;

    if (fs_stat(from, &stat) < 0)
        return -1;
    if ((stat.st_mode & S_IFMT) != S_IFDIR) {
        return fs_copy_file(from, to);
    }
    if (depth >= FILE_MANAGER_COPY_DEPTH || fs_mkdir(to) < 0)
        return -1;
    count = fs_readdir(from, g_copy_entries[depth], FS_DIRENT_MAX);
    if (count >= FS_DIRENT_MAX)
        return -1;                      /* too many items to copy safely */
    for (i = 0; i < count; ++i) {
        const char *name = g_copy_entries[depth][i].name;
        if (file_manager_is_dots(name))
            continue;
        if (file_manager_make_child_path(from, name, g_copy_from[depth],
                sizeof(g_copy_from[depth])) < 0 ||
            file_manager_make_child_path(to, name, g_copy_to[depth],
                sizeof(g_copy_to[depth])) < 0 ||
            file_manager_copy_tree(g_copy_from[depth], g_copy_to[depth],
                                   depth + 1) < 0)
            return -1;
    }
    return count < 0 ? -1 : 0;
}

/* name, name_copy, name_copy2 ... keeping the extension of files */
static int file_manager_free_name(const char *name, int is_dir,
                                  char *path, uint32_t path_size)
{
    char candidate[FS_NAME_MAX];
    fs_stat_t stat;
    uint32_t length = (uint32_t)strlen(name);
    uint32_t stem = length, i, attempt;

    if (!is_dir)
        for (i = 1u; i < length; ++i)
            if (name[i] == '.')
                stem = i;
    for (attempt = 0u; attempt < 10u; ++attempt) {
        char suffix[8] = "";
        uint32_t suffix_length, extension = length - stem, keep = stem;
        if (attempt) {
            strcpy(suffix, "_copy");
            if (attempt > 1u) {
                suffix[5] = (char)('0' + attempt);
                suffix[6] = '\0';
            }
        }
        suffix_length = (uint32_t)strlen(suffix);
        if (suffix_length + extension >= FS_NAME_MAX)
            return -1;
        if (keep + suffix_length + extension >= FS_NAME_MAX)
            keep = FS_NAME_MAX - 1u - suffix_length - extension;
        memcpy(candidate, name, keep);
        strcpy(candidate + keep, suffix);
        strcpy(candidate + keep + suffix_length, name + stem);
        if (file_manager_make_child_path(g_file_manager_path, candidate,
                                         path, path_size) < 0)
            return -1;
        if (fs_stat(path, &stat) < 0)
            return 0;
    }
    return -1;
}

static void file_manager_paste(void)
{
    char destination[256];
    const char *name = g_file_manager_clipboard;
    const char *message;
    fs_stat_t stat;
    uint32_t i, length;

    if (!g_file_manager_clipboard[0])
        return;
    length = (uint32_t)strlen(g_file_manager_clipboard);
    for (i = 0; i < length; ++i)
        if (g_file_manager_clipboard[i] == '/')
            name = g_file_manager_clipboard + i + 1u;

    for (i = 0; i < length &&
             g_file_manager_path[i] == g_file_manager_clipboard[i]; ++i)
        ;
    if (fs_stat(g_file_manager_clipboard, &stat) < 0) {
        message = "Copied item no longer exists";
    } else if (i == length && (g_file_manager_path[i] == '/' ||
                               g_file_manager_path[i] == '\0')) {
        message = "Cannot paste a folder into itself";
    } else if (file_manager_free_name(name,
                   (stat.st_mode & S_IFMT) == S_IFDIR,
                   destination, sizeof(destination)) < 0) {
        message = "Could not choose a name";
    } else if (file_manager_copy_tree(g_file_manager_clipboard,
                                      destination, 0) < 0) {
        (void)file_manager_remove_tree(destination);
        message = "Paste failed: no space left";
    } else {
        message = !disk_fs_is_ready() ? "Pasted (RAM only)" :
                  fs_disk_save_ok() ? "Pasted" : "Disk save failed";
    }
    file_manager_refresh();
    strcpy(g_file_manager_status, message);
}

static int file_manager_is_protected(const char *path)
{
    static const char *dirs[] = { NEBULA_SYSTEM_DIRS, "/bin" };
    uint32_t i;
    for (i = 0; i < sizeof(dirs) / sizeof(dirs[0]); ++i)
        if (strcmp(path, dirs[i]) == 0)
            return 1;
    return 0;
}

static int file_manager_submit_action(void)
{
    char destination[256];
    int kind = g_file_manager_create_kind;

    if (kind == 1 || kind == 2)
        return file_manager_create_current_item();

    if (kind == 6) {
        fs_stat_t destination_stat;
        if (g_file_manager_create_length == 0u ||
            g_file_manager_create_name[0] != '/') {
            strcpy(g_file_manager_create_error, "Use an absolute path");
            return -1;
        }
        if (fs_stat(g_file_manager_create_name, &destination_stat) < 0 ||
            (destination_stat.st_mode & S_IFMT) != S_IFDIR) {
            strcpy(g_file_manager_create_error, "Folder not found");
            return -1;
        }
        strcpy(destination, g_file_manager_create_name);
        g_file_manager_create_kind = 0;
        g_file_manager_create_length = 0;
        g_file_manager_create_name[0] = '\0';
        g_file_manager_create_error[0] = '\0';
        return file_manager_navigate(destination, 1);
    }

    if (kind >= 3 && kind <= 5 &&
        file_manager_is_protected(g_file_manager_action_source)) {
        strcpy(g_file_manager_create_error, "System folder is protected");
        return -1;
    }

    if (kind == 3) {
        if (g_file_manager_create_length == 0u ||
            g_file_manager_create_name[0] == ' ' ||
            g_file_manager_create_name[g_file_manager_create_length - 1u] == ' ' ||
            strcmp(g_file_manager_create_name, ".") == 0 ||
            strcmp(g_file_manager_create_name, "..") == 0 ||
            file_manager_make_child_path(g_file_manager_path,
                                         g_file_manager_create_name,
                                         destination, sizeof(destination)) < 0) {
            strcpy(g_file_manager_create_error, "Invalid name");
            return -1;
        }
        if (fs_rename(g_file_manager_action_source, destination) < 0) {
            strcpy(g_file_manager_create_error, "Name exists or invalid");
            return -1;
        }
    } else if (kind == 4) {
        fs_stat_t destination_stat;
        uint32_t length;
        if (g_file_manager_create_length == 0u ||
            g_file_manager_create_name[0] != '/') {
            strcpy(g_file_manager_create_error, "Use an absolute path");
            return -1;
        }
        if (fs_stat(g_file_manager_create_name, &destination_stat) < 0 ||
            (destination_stat.st_mode & S_IFMT) != S_IFDIR) {
            strcpy(g_file_manager_create_error, "Not a folder");
            return -1;
        }
        length = (uint32_t)strlen(g_file_manager_create_name);
        if (length + (length > 1u ? 1u : 0u) +
            strlen(g_file_manager_context_target.name) >= sizeof(destination)) {
            strcpy(g_file_manager_create_error, "Path too long");
            return -1;
        }
        strcpy(destination, g_file_manager_create_name);
        if (length > 1u && destination[length - 1u] != '/') {
            destination[length++] = '/';
            destination[length] = '\0';
        }
        strcpy(destination + length, g_file_manager_context_target.name);
        if (fs_rename(g_file_manager_action_source, destination) < 0) {
            strcpy(g_file_manager_create_error, "Move not allowed");
            return -1;
        }
    } else if (kind == 5) {
        if (file_manager_remove_tree(g_file_manager_action_source) < 0) {
            strcpy(g_file_manager_create_error, "Cannot delete item");
            return -1;
        }
    } else {
        return -1;
    }

    g_file_manager_create_kind = 0;
    g_file_manager_create_length = 0;
    g_file_manager_create_name[0] = '\0';
    g_file_manager_create_error[0] = '\0';
    g_file_manager_context_open = 0;
    file_manager_refresh();
    file_manager_set_storage_status();
    return 0;
}

static void file_manager_draw_details(uint32_t x, uint32_t y, uint32_t w,
                                     uint32_t h)
{
    fs_dirent_t *entry = NULL;
    uint32_t line_y = y + 24u;
    char size_text[24];

    gui_round_rect(x, y, w, h, 8u, C_SIDEBAR);
    if (g_file_manager_selected >= 0 &&
        g_file_manager_selected < g_file_manager_visible_count)
        entry = &g_file_manager_entries[
            g_file_manager_visible[g_file_manager_selected]];
    if (!entry) {
        gui_text_centered(x, y + h / 2u, w, "Select an item", 0, C_MUTED);
        return;
    }

    if (entry->type == FS_TYPE_DIR)
        gui_folder_icon(x + (w - 56u) / 2u, line_y, entry->name);
    else
        gui_file_icon(x + (w - 36u) / 2u, line_y, C_SIDEBAR, entry->name);
    line_y += 62u;
    gui_text_centered(x + 12u, line_y, w - 24u, entry->name, 1, C_TEXT);
    line_y += 36u;
    gui_text(x + 14u, line_y, "Type", w - 28u, 0, C_MUTED);
    gui_text(x + 14u, line_y + 18u,
             entry->type == FS_TYPE_DIR ? "Folder" : "File", w - 28u, 0, C_TEXT);
    line_y += 46u;
    gui_text(x + 14u, line_y, "Size", w - 28u, 0, C_MUTED);
    if (entry->type == FS_TYPE_DIR)
        strcpy(size_text, "--");
    else
        gui_format_uint(entry->size, " B", size_text);
    gui_text(x + 14u, line_y + 18u, size_text, w - 28u, 0, C_TEXT);
    line_y += 46u;
    if (line_y + 36u < y + h) {
        gui_text(x + 14u, line_y, "Location", w - 28u, 0, C_MUTED);
        gui_text(x + 14u, line_y + 18u, g_file_manager_path, w - 28u, 0, C_TEXT);
    }
}

/* Text viewer/editor, drawn over the file manager window. */
static void file_manager_viewer_layout(uint32_t *x, uint32_t *y,
                                       uint32_t *w, uint32_t *h)
{
    file_manager_layout(x, y, w, h);
    *x += 40u;
    *y += 56u;
    *w -= 80u;
    *h -= 100u;
}

static void file_manager_viewer_cursor_position(uint32_t index, uint32_t max_width,
                                               uint32_t *row, uint32_t *column)
{
    uint32_t i, used = 0u, line = 0u;
    for (i = 0u; i < index && g_viewer_text[i]; ++i) {
        char ch = g_viewer_text[i];
        uint32_t advance;
        if (ch == '\r')
            continue;
        if (ch == '\n') {
            ++line;
            used = 0u;
            continue;
        }
        if (ch == '\t')
            ch = ' ';
        if (ch < 32 || ch > 126)
            ch = '?';
        advance = ui_regular_width[gui_glyph_index(ch)];
        if (used && used + advance > max_width) {
            ++line;
            used = 0u;
        }
        used += advance;
    }
    *row = line;
    *column = used;
}

static uint32_t file_manager_viewer_hit_test(uint32_t px, uint32_t py,
                                             uint32_t x, uint32_t y, uint32_t w)
{
    uint32_t target_row, target_x, i, length = strlen(g_viewer_text);
    uint32_t best = g_viewer_cursor, best_distance = 0xFFFFFFFFu;
    uint32_t max_width = w - 70u;
    if (py < y + 46u)
        target_row = 0u;
    else
        target_row = (py - (y + 50u)) / 18u + g_viewer_scroll;
    target_x = px > x + 52u ? px - (x + 52u) : 0u;
    for (i = 0u; i <= length; ++i) {
        uint32_t row, column, distance;
        file_manager_viewer_cursor_position(i, max_width, &row, &column);
        if (row != target_row)
            continue;
        distance = column > target_x ? column - target_x : target_x - column;
        if (distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    return best;
}

static void file_manager_viewer_keep_cursor_visible(void)
{
    uint32_t x, y, w, h, row, column, rows;
    file_manager_viewer_layout(&x, &y, &w, &h);
    (void)x;
    (void)y;
    rows = (h - 80u) / 18u;
    file_manager_viewer_cursor_position(g_viewer_cursor, w - 70u,
                                        &row, &column);
    (void)column;
    if (row < g_viewer_scroll)
        g_viewer_scroll = row;
    else if (row >= g_viewer_scroll + rows)
        g_viewer_scroll = row - rows + 1u;
}

static void file_manager_draw_viewer(void)
{
    uint32_t x, y, w, h, rows, line = 0u, used = 0u, n = 0u, i;
    uint32_t logical_line = 1u, cursor_line = 1u, cursor_row = 0u, cursor_x = 0u;
    int draw_line_number = 1;
    static char buffer[256];
    static char number[16];

    file_manager_viewer_layout(&x, &y, &w, &h);
    rows = (h - 80u) / 18u;
    gui_round_rect(x + 4u, y + 8u, w, h, 8u, C_SHADOW);
    gui_box(x, y, w, h, 8u, C_ACCENT, C_FIELD);
    gui_text(x + 18u, y + 11u, g_viewer_name, w - 230u, 1, C_TEXT);
    gui_round_rect(x + w - 208u, y + 6u, 50u, 28u, 6u,
                   g_viewer_dirty ? C_ACCENT : C_LINE);
    gui_box(x + w - 207u, y + 7u, 48u, 26u, 5u,
            g_viewer_dirty ? C_ACCENT : C_HOVER,
            g_viewer_dirty ? C_ACCENT : C_HOVER);
    gui_text(x + w - 200u, y + 13u,
             g_viewer_editing ? "Save" : "Edit", 38u, 0, C_TEXT);
    if (g_viewer_editing) {
        gui_round_rect(x + w - 152u, y + 6u, 42u, 28u, 6u, C_LINE);
        gui_box(x + w - 151u, y + 7u, 40u, 26u, 5u, C_LINE, C_SURFACE);
        gui_text(x + w - 147u, y + 13u, "Cancel", 34u, 0, C_MUTED);
    }
    gui_cross(x + w - 30u, y + 15u, C_DANGER);
    gui_fill(x + 1u, y + 40u, w - 2u, 1u, C_LINE);
    gui_fill(x + 1u, y + h - 30u, w - 2u, 29u, C_TITLE);
    {
        char status[48];
        uint32_t i, line = 1u, col = 1u;
        for (i = 0u; i < g_viewer_cursor && g_viewer_text[i]; ++i) {
            if (g_viewer_text[i] == '\n') {
                ++line;
                col = 1u;
            } else if (g_viewer_text[i] != '\r') {
                ++col;
            }
        }
        gui_text(x + 18u, y + h - 22u, "Ln", 18u, 0, C_MUTED);
        gui_format_uint(line, "", status);
        gui_text(x + 39u, y + h - 22u, status, 26u, 0, C_TEXT);
        gui_text(x + 76u, y + h - 22u, "Col", 24u, 0, C_MUTED);
        gui_format_uint(col, "", status);
        gui_text(x + 103u, y + h - 22u, status, 30u, 0, C_TEXT);
        gui_text(x + 150u, y + h - 22u,
                 g_viewer_dirty ? "Unsaved" : (g_viewer_editing ? "Editing" : (g_viewer_truncated ? "Read only (first 16 KB)" : "Read only")),
                 w - 250u, 0, g_viewer_dirty ? C_ACCENT : C_MUTED);
        if (g_viewer_editing)
            gui_text(x + w - 82u, y + h - 22u, "Ctrl+S", 60u, 0, C_MUTED);
        cursor_line = line;
    }

    file_manager_viewer_cursor_position(g_viewer_cursor, w - 70u,
                                        &cursor_row, &cursor_x);

    if (!g_viewer_text[0])
        gui_text_centered(x, y + h / 2u, w, "Empty file", 0, C_MUTED);

    /* wrap into lines; draw the ones that are on screen */
    for (i = 0u; ; ++i) {
        char ch = g_viewer_text[i];
        uint32_t advance;
        if (ch == '\r')
            continue;
        if (ch == '\t')
            ch = ' ';
        if (ch && ch != '\n' && (ch < 32 || ch > 126))
            ch = '?';
        advance = (ch && ch != '\n') ? ui_regular_width[gui_glyph_index(ch)] : 0u;
        if (!ch || ch == '\n' || used + advance > w - 70u ||
            n + 1u >= sizeof(buffer)) {
            buffer[n] = '\0';
            if (line >= g_viewer_scroll && line < g_viewer_scroll + rows) {
                uint32_t text_y = y + 50u + (line - g_viewer_scroll) * 18u;
                if (line == cursor_row)
                    gui_fill(x + 42u, text_y - 2u, w - 54u,
                                          18u, C_HOVER);
                if (draw_line_number) {
                    gui_format_uint(logical_line, "", number);
                    gui_text(x + 10u, text_y, number, 28u, 0,
                             logical_line == cursor_line ? C_ACCENT : C_MUTED);
                }
                gui_text(x + 52u, text_y, buffer, w - 70u, 0, C_TEXT);
            }
            ++line;
            n = 0u;
            used = 0u;
            if (!g_viewer_text[i])
                break;
            if (ch == '\n') {
                ++logical_line;
                draw_line_number = 1;
                continue;
            }
            draw_line_number = 0;
        }
        buffer[n++] = ch;
        used += advance;
    }
    g_viewer_lines = line;
    gui_chevron(x + w - 98u, y + 17u, 2, g_viewer_scroll ? C_TEXT : C_LINE);
    gui_chevron(x + w - 66u, y + 17u, 3,
                g_viewer_scroll + rows < g_viewer_lines ? C_TEXT : C_LINE);
    if (g_viewer_editing) {
        if (cursor_row >= g_viewer_scroll && cursor_row < g_viewer_scroll + rows)
            gui_fill(x + 52u + cursor_x,
                y + 49u + (cursor_row - g_viewer_scroll) * 18u,
                2u, 15u, C_ACCENT);
    }
}

static void file_manager_open_viewer(const fs_dirent_t *entry)
{
    char path[256];
    int fd, length;

    if (file_manager_make_child_path(g_file_manager_path, entry->name,
                                     path, sizeof(path)) < 0)
        return;
    fd = fs_open(path);
    length = fd < 0 ? -1 : fs_read(fd, g_viewer_text,
                                   FILE_MANAGER_CONTENT_MAX - 1);
    if (length < 0) {
        strcpy(g_file_manager_status, "Cannot open file");
        return;
    }
    g_viewer_text[length] = '\0';
    g_viewer_truncated = entry->size > (uint32_t)length;
    strcpy(g_viewer_name, entry->name);
    strcpy(g_viewer_path, path);
    g_viewer_editing = 0;
    g_viewer_dirty = 0;
    g_viewer_cursor = (uint32_t)length;
    g_viewer_scroll = 0u;
    g_viewer_lines = 0u;
    g_viewer_open = 1;
}

static void file_manager_viewer_save(void)
{
    if (fs_write(g_viewer_path, g_viewer_text) == 0) {
        g_viewer_dirty = 0;
        g_viewer_editing = 0;
        strcpy(g_file_manager_status, "File saved");
    } else {
        strcpy(g_file_manager_status, "Could not save file");
    }
}

static void file_manager_viewer_click(uint32_t px, uint32_t py)
{
    uint32_t x, y, w, h, rows;
    file_manager_viewer_layout(&x, &y, &w, &h);
    rows = (h - 80u) / 18u;
    if (py < y || py >= y + h - 30u || px >= x + w)
        return;
    if (py < y + 40u && px >= x + w - 40u) {
        if (g_viewer_dirty) {
            strcpy(g_file_manager_status, "Save changes before closing");
        } else {
            g_viewer_open = 0;
        }
    } else if (py < y + 40u && px >= x + w - 210u && px < x + w - 154u) {
        if (g_viewer_editing) {
            file_manager_viewer_save();
        } else if (g_viewer_truncated) {
            strcpy(g_file_manager_status, "File too large to edit here");
        } else {
            g_viewer_editing = 1;
            g_viewer_cursor = strlen(g_viewer_text);
            strcpy(g_file_manager_status, "Type to edit; Save writes to disk");
        }
    } else if (py < y + 40u && g_viewer_editing &&
               px >= x + w - 154u && px < x + w - 110u) {
        int fd = fs_open(g_viewer_path);
        int length = fd < 0 ? -1 : fs_read(fd, g_viewer_text,
            FILE_MANAGER_CONTENT_MAX - 1);
        if (length >= 0) {
            g_viewer_text[length] = '\0';
            g_viewer_cursor = (uint32_t)length;
            g_viewer_dirty = 0;
            g_viewer_editing = 0;
            strcpy(g_file_manager_status, "Changes discarded");
        } else {
            strcpy(g_file_manager_status, "Could not reload file");
        }
    } else if (py < y + 40u && px >= x + w - 74u && px < x + w - 40u) {
        if (g_viewer_scroll + rows < g_viewer_lines)
            g_viewer_scroll += rows / 2u;
    } else if (py < y + 40u && px >= x + w - 108u && px < x + w - 74u) {
        g_viewer_scroll = g_viewer_scroll > rows / 2u
                              ? g_viewer_scroll - rows / 2u : 0u;
    } else if (g_viewer_editing && py >= y + 40u) {
        g_viewer_cursor = file_manager_viewer_hit_test(px, py, x, y, w);
        file_manager_viewer_keep_cursor_visible();
    }
}

static void file_manager_render(void)
{
    uint32_t x, y, w, h;
    uint32_t sidebar_x, sidebar_y, sidebar_w, content_x, content_y, content_w;
    uint32_t details_x;
    int show_details;
    uint32_t rows, columns, cell_w, cell_h, capacity, scroll_max;
    uint32_t content_h, grid_top, grid_h, i;
    char count_text[24];
    if (!framebuffer_is_available() || framebuffer_get_width() < 420u ||
        framebuffer_get_height() < 360u)
        return;

    file_manager_layout(&x, &y, &w, &h);

    /* Window and title bar */
    gui_round_rect(x + 5u, y + 8u, w, h, 6u, C_SHADOW);
    gui_box(x, y, w, h, 6u, C_LINE, C_WINDOW);
    gui_round_rect(x + 1u, y + 1u, w - 2u, 42u, 5u, C_TITLE);
    gui_fill(x + 1u, y + 30u, w - 2u, 14u, C_TITLE);
    {
        uint32_t column, half = (w - 2u) / 2u;
        gui_fill(x + 1u, y + 44u, w - 2u, 1u, C_LINE);
        for (column = 0u; column < w - 2u; ++column) {
            uint32_t distance = column > half ? column - half : half - column;
            if (distance < half)
                gui_blend_pixel(x + 1u + column, y + 44u, C_ACCENT,
                                255u - distance * 255u / half);
        }
    }
    gui_round_rect(x + 18u, y + 12u, 20u, 20u, 10u, C_ACCENT);
    gui_round_rect(x + 20u, y + 13u, 17u, 17u, 8u, C_SHADOW);
    gui_text_centered(x, y + 13u, w, "N E B U L A    /    F I L E S", 1, C_TEXT);

    /* Close control */
    gui_box(x + w - 36u, y + 8u, 24u, 24u, 4u, C_DANGER, C_TITLE);
    gui_cross(x + w - 29u, y + 16u, C_DANGER);

    /* Toolbar: back, forward, path, search */
    gui_round_rect(x + 19u, y + 56u, 22u, 26u, 6u,
                   g_file_manager_history_index > 0 ? C_HOVER : C_WINDOW);
    gui_chevron(x + 27u, y + 64u, 0,
                g_file_manager_history_index > 0 ? C_TEXT : C_LINE);
    gui_round_rect(x + 45u, y + 56u, 22u, 26u, 6u,
                   g_file_manager_history_index + 1 <
                           g_file_manager_history_count ? C_HOVER : C_WINDOW);
    gui_chevron(x + 53u, y + 64u, 1,
                g_file_manager_history_index + 1 <
                        g_file_manager_history_count ? C_TEXT : C_LINE);
    gui_box(x + 74u, y + 55u, w - 274u, 28u, 7u, C_LINE, C_FIELD);
    gui_text(x + 86u, y + 60u, g_file_manager_path, w - 298u, 0, C_TEXT);
    {
        uint32_t search_x = x + w - 192u;
        gui_box(search_x, y + 55u, 176u, 28u, 7u,
                g_file_manager_search_active ? C_ACCENT : C_LINE, C_FIELD);
        gui_round_rect(search_x + 9u, y + 63u, 10u, 10u, 5u, C_MUTED);
        gui_round_rect(search_x + 11u, y + 65u, 6u, 6u, 3u, C_FIELD);
        gui_fill(search_x + 17u, y + 71u, 3u, 3u, C_MUTED);
        gui_fill(search_x + 19u, y + 73u, 3u, 3u, C_MUTED);
        if (g_file_manager_search_length) {
            gui_text(search_x + 28u, y + 60u, g_file_manager_search,
                     120u, 0, C_TEXT);
            gui_cross(search_x + 157u, y + 65u, C_MUTED);
        } else {
            gui_text(search_x + 28u, y + 60u, "Search", 120u, 0, C_MUTED);
        }
    }

    file_manager_content_layout(x, y, w, h, &sidebar_w, &content_x,
                                &content_y, &content_w, &details_x,
                                &show_details);
    content_h = h - 150u;

    /* Sidebar */
    sidebar_x = x + 16u;
    sidebar_y = y + 98u;
    gui_round_rect(sidebar_x, sidebar_y, sidebar_w, content_h, 8u, C_SIDEBAR);
    gui_text(sidebar_x + 14u, sidebar_y + 11u, "PLACES", sidebar_w - 28u,
             1, C_MUTED);
    {
        for (i = 0; i < file_manager_place_fit(h); ++i) {
            uint32_t py = sidebar_y + 38u + i * 36u;
            int active = strcmp(g_file_manager_path,
                                g_file_manager_place_paths[i]) == 0;
            if (active) {
                gui_fill(sidebar_x + 6u, py - 5u,
                                      sidebar_w - 12u, 30u, C_SELECT);
                gui_fill(sidebar_x + 6u, py - 5u, 2u, 30u,
                                      C_ACCENT);
            }
            gui_round_rect(sidebar_x + 19u, py + 6u, 8u, 8u, 4u,
                           active ? C_ACCENT : C_LINE);
            gui_text(sidebar_x + 40u, py + 2u, g_file_manager_place_names[i],
                     sidebar_w - 48u, 0, C_TEXT);
        }
    }

    /* File grid */
    gui_round_rect(content_x, content_y, content_w, content_h, 8u, C_SURFACE);
    gui_stars(content_x + 4u, content_y + 36u, content_w - 24u, content_h - 40u);
    gui_text(content_x + 14u, content_y + 9u, "CONTENTS", 120u, 1, C_MUTED);
    gui_fill(content_x + 10u, content_y + 32u, content_w - 20u,
                          1u, C_LINE);

    file_manager_grid_metrics(content_w, content_h, &columns, &rows,
                              &cell_w, &cell_h, &capacity);
    if (capacity > (uint32_t)g_file_manager_visible_count)
        capacity = (uint32_t)g_file_manager_visible_count;
    file_manager_clamp_scroll(capacity);
    scroll_max = file_manager_scroll_max(capacity);
    grid_top = content_y + 34u;
    grid_h = content_h - 34u;

    for (i = 0; i < capacity; ++i) {
        uint32_t item_index = g_file_manager_scroll_offset + i;
        uint32_t card_x = content_x + 4u + (i % columns) * cell_w;
        uint32_t card_y = grid_top + 2u + (i / columns) * cell_h;
        uint32_t card_w = cell_w > 8u ? cell_w - 8u : cell_w;
        fs_dirent_t *entry =
            &g_file_manager_entries[g_file_manager_visible[item_index]];
        int selected = item_index == (uint32_t)g_file_manager_selected;
        uint32_t behind = selected ? C_SELECT : C_SURFACE;
        if (selected)
            {
            gui_fill(card_x, card_y, card_w, cell_h - 8u,
                                  C_SELECT);
            gui_brackets(card_x, card_y, card_w, cell_h - 8u, C_ACCENT);
        }
        if (entry->type == FS_TYPE_DIR)
            gui_folder_icon(card_x + (card_w - 56u) / 2u, card_y + 16u,
                            entry->name);
        else
            gui_file_icon(card_x + (card_w - 36u) / 2u, card_y + 15u, behind,
                          entry->name);
        gui_text_centered(card_x + 6u, card_y + 74u, card_w - 12u,
                          entry->name, 0, C_TEXT);
    }

    if (g_file_manager_visible_count == 0)
        gui_text_centered(content_x, grid_top + grid_h / 2u, content_w,
                          g_file_manager_search_length ? "No matches"
                                                       : "Nothing here but void",
                          0, C_MUTED);

    if (scroll_max) {
        uint32_t bar_x = content_x + content_w - 14u;
        uint32_t track_top = grid_top + 16u;
        uint32_t track_height = grid_h > 32u ? grid_h - 32u : 1u;
        uint32_t thumb_height = track_height * capacity /
                                (uint32_t)g_file_manager_visible_count;
        uint32_t thumb_y;
        if (thumb_height < 18u) thumb_height = 18u;
        if (thumb_height > track_height) thumb_height = track_height;
        thumb_y = track_top + g_file_manager_scroll_offset *
                  (track_height - thumb_height) / scroll_max;
        gui_chevron(bar_x + 1u, grid_top + 5u, 2, C_MUTED);
        gui_chevron(bar_x + 1u, grid_top + grid_h - 11u, 3, C_MUTED);
        gui_round_rect(bar_x + 3u, thumb_y, 6u, thumb_height, 3u, C_MUTED);
    }

    if (show_details)
        file_manager_draw_details(details_x, content_y, 210u, content_h);

    /* Status bar */
    gui_text(x + 18u, y + h - 30u, g_file_manager_status, w - 180u, 0, C_MUTED);
    gui_format_uint((uint32_t)g_file_manager_visible_count,
                    g_file_manager_visible_count == 1 ? " item" : " items",
                    count_text);
    gui_text(x + w - 18u - gui_text_width(count_text, 0), y + h - 30u,
             count_text, 120u, 0, C_MUTED);

    if (g_file_manager_context_open)
        file_manager_draw_context_menu();
    if (g_file_manager_create_kind)
        file_manager_draw_create_dialog();
    if (g_viewer_open)
        file_manager_draw_viewer();
}

static void file_manager_draw(void)
{
    uint32_t x, y, w, h, width, height, top, px, py;

    if (!framebuffer_is_available() || framebuffer_get_width() < 420u ||
        framebuffer_get_height() < 360u)
        return;
    file_manager_layout(&x, &y, &w, &h);
    width = w + 6u;     /* include the drop shadow */
    height = h + 9u;
    if (x + width > framebuffer_get_width())
        width = framebuffer_get_width() - x;
    if (y + height > framebuffer_get_height())
        height = framebuffer_get_height() - y;
    if (width > GUI_BAND_W) {
        file_manager_render();
        return;
    }

    g_band_x = x;
    g_band_w = width;
    for (top = 0u; top < height; top += GUI_BAND_H) {
        g_band_y = y + top;
        g_band_h = height - top < GUI_BAND_H ? height - top : GUI_BAND_H;
        for (py = 0u; py < g_band_h; ++py) {
            volatile uint32_t *row = gui_screen_pixel(g_band_x, g_band_y + py);
            for (px = 0u; px < g_band_w; ++px)
                g_band[py * g_band_w + px] = row[px];
        }
        g_band_active = 1;
        file_manager_render();
        g_band_active = 0;
        for (py = 0u; py < g_band_h; ++py) {
            volatile uint32_t *row = gui_screen_pixel(g_band_x, g_band_y + py);
            for (px = 0u; px < g_band_w; ++px)
                row[px] = g_band[py * g_band_w + px];
        }
    }
}

static void file_manager_restore_desktop(void)
{
    __asm__ volatile("cli");
    framebuffer_draw_background();
    framebuffer_draw_desktop_shell();
    __asm__ volatile("sti");
}

int desktop_open_file_manager_at(const char *path)
{
    fs_stat_t stat;
    if (!path || path[0] != '/' || fs_stat(path, &stat) < 0 ||
        !(stat.st_mode & S_IFDIR))
        return -1;
    file_manager_create_defaults();
    if (shell_set_current_dir(path) < 0)
        return -1;
    if (!g_file_manager_history_count)
        file_manager_history_reset();
    (void)file_manager_navigate(path, 1);
    g_file_manager_open = 1;
    g_file_manager_context_open = 0;
    terminal_app_close();
    return 0;
}

void desktop_gui_poll(void)
{
    int click_x, click_y;
    int had_search_focus;
    uint32_t dock_item;
    uint32_t x, y, w, h;

    mouse_poll();
    mouse_apply_usb_packet();

    if (!framebuffer_is_available() || framebuffer_get_width() < 420u ||
        framebuffer_get_height() < 360u)
        return;

    /* أنيميشن الترمنال: pit 100Hz => ticks * 10 = ms */
    if (terminal_app_is_open() &&
        terminal_app_tick(pit_get_ticks() * 10u)) {
        mouse_clear_cursor();
        terminal_app_draw_anim();
        mouse_draw_cursor();
    }

    {
        static int system_dirs_checked;
        if (!system_dirs_checked) {
            system_dirs_checked = 1;
            nebula_ensure_system_dirs();
        }
    }

    {
        static uint32_t last_background_tick;
        uint32_t tick = pit_get_ticks();
        if (!g_file_manager_open && !g_viewer_open &&
            !terminal_app_is_open() && !g_file_manager_create_kind &&
            tick - last_background_tick >= 8u) {
            last_background_tick = tick;
            mouse_clear_cursor();
            (void)framebuffer_animate_background(tick);
            mouse_draw_cursor();
        }
    }

    if (mouse_take_right_click(&click_x, &click_y)) {
        mouse_clear_cursor();
        if (g_viewer_open || terminal_app_is_open()) {
            mouse_draw_cursor();
            return;
        }
        had_search_focus = g_file_manager_search_active;
        g_file_manager_search_active = 0;
        if (g_file_manager_open && !g_file_manager_create_kind) {
            file_manager_layout(&x, &y, &w, &h);
            if ((uint32_t)click_x >= x && (uint32_t)click_x < x + w &&
                (uint32_t)click_y >= y && (uint32_t)click_y < y + h) {
                uint32_t sidebar_w, content_x, content_y, content_w, details_x;
                uint32_t columns, rows, cell_w, cell_h, capacity, content_h;
                uint32_t grid_top, grid_h;
                uint32_t menu_h;
                int show_details;

                file_manager_content_layout(x, y, w, h, &sidebar_w,
                    &content_x, &content_y, &content_w, &details_x,
                    &show_details);
                (void)sidebar_w;
                (void)details_x;
                (void)show_details;
                content_h = h - 150u;
                file_manager_grid_metrics(content_w, content_h, &columns,
                    &rows, &cell_w, &cell_h, &capacity);
                if (capacity > (uint32_t)g_file_manager_visible_count)
                    capacity = (uint32_t)g_file_manager_visible_count;
                file_manager_clamp_scroll(capacity);
                grid_top = content_y + 34u;
                grid_h = content_h - 34u;
                g_file_manager_context_has_target = 0;
                {
                    uint32_t visible_index;
                    if (file_manager_grid_hit((uint32_t)click_x,
                            (uint32_t)click_y, content_x, grid_top, content_w,
                            grid_h, columns, rows, cell_w, cell_h, capacity,
                            &visible_index)) {
                        int entry_index = g_file_manager_visible[visible_index];
                        fs_dirent_t *entry = &g_file_manager_entries[entry_index];
                        if (strcmp(entry->name, ".") != 0 &&
                            strcmp(entry->name, "..") != 0 &&
                            file_manager_make_child_path(g_file_manager_path,
                                entry->name, g_file_manager_action_source,
                                sizeof(g_file_manager_action_source)) == 0) {
                            g_file_manager_context_target = *entry;
                            g_file_manager_context_has_target = 1;
                            g_file_manager_selected = (int)visible_index;
                        }
                    }
                }
                g_file_manager_context_x = (uint32_t)click_x;
                g_file_manager_context_y = (uint32_t)click_y;
                menu_h = g_file_manager_context_has_target ? 180u : 108u;
                if (g_file_manager_context_x + 188u > x + w)
                    g_file_manager_context_x = x + w - 188u;
                if (g_file_manager_context_y + menu_h + 8u > y + h)
                    g_file_manager_context_y = y + h - menu_h - 8u;
                g_file_manager_context_open = 1;
                file_manager_draw();
            } else if (g_file_manager_context_open) {
                g_file_manager_context_open = 0;
                file_manager_draw();
            } else if (had_search_focus) {
                file_manager_draw();
            }
        }
        mouse_draw_cursor();
        return;
    }

    if (!mouse_take_left_click(&click_x, &click_y))
        return;

    mouse_clear_cursor();
    if (terminal_app_is_open()) {
        terminal_app_handle_click((uint32_t)click_x, (uint32_t)click_y);
        if (terminal_app_is_open()) {
            terminal_app_draw();
        } else {
            file_manager_restore_desktop();
        }
        mouse_draw_cursor();
        return;
    }
    if (g_viewer_open) {
        file_manager_viewer_click((uint32_t)click_x, (uint32_t)click_y);
        file_manager_draw();
        mouse_draw_cursor();
        return;
    }
    if (g_file_manager_search_active) {
        uint32_t search_x;
        file_manager_layout(&x, &y, &w, &h);
        search_x = x + w - 192u;
        if ((uint32_t)click_x < search_x ||
            (uint32_t)click_x >= search_x + 176u ||
            (uint32_t)click_y < y + 58u ||
            (uint32_t)click_y >= y + 80u) {
            g_file_manager_search_active = 0;
            file_manager_draw();
        }
    }
    if (g_file_manager_create_kind) {
        uint32_t dx, dy, dw, dh;
        file_manager_dialog_layout(&dx, &dy, &dw, &dh);
        (void)dw;
        (void)dh;
        if ((uint32_t)click_y >= dy + 143u && (uint32_t)click_y < dy + 173u &&
            (uint32_t)click_x >= dx + 174u && (uint32_t)click_x < dx + 266u) {
            (void)file_manager_submit_action();
            file_manager_draw();
        } else if ((uint32_t)click_y >= dy + 143u &&
                   (uint32_t)click_y < dy + 173u &&
                   (uint32_t)click_x >= dx + 276u && (uint32_t)click_x < dx + 360u) {
            g_file_manager_create_kind = 0;
            g_file_manager_create_length = 0;
            g_file_manager_create_name[0] = '\0';
            g_file_manager_create_error[0] = '\0';
            file_manager_draw();
        }
    } else if (g_file_manager_context_open) {
        uint32_t cx = g_file_manager_context_x;
        uint32_t cy = g_file_manager_context_y;
        g_file_manager_context_open = 0;
        {
            uint32_t rows = g_file_manager_context_has_target ? 5u : 3u;
            if ((uint32_t)click_x >= cx && (uint32_t)click_x < cx + 180u &&
                (uint32_t)click_y >= cy &&
                (uint32_t)click_y < cy + rows * 36u) {
                uint32_t row = ((uint32_t)click_y - cy) / 36u;
                g_file_manager_create_length = 0;
                g_file_manager_create_name[0] = '\0';
                g_file_manager_create_error[0] = '\0';
                if (g_file_manager_context_has_target && row == 4u) {
                    char terminal_path[256];
                    if (g_file_manager_context_target.type == FS_TYPE_DIR) {
                        if (file_manager_make_child_path(g_file_manager_path,
                            g_file_manager_context_target.name, terminal_path,
                            sizeof(terminal_path)) < 0)
                            terminal_path[0] = '\0';
                    } else {
                        strcpy(terminal_path, g_file_manager_path);
                    }
                    if (terminal_path[0] &&
                        shell_set_current_dir(terminal_path) == 0) {
                        (void)file_manager_navigate(terminal_path, 1);
                        g_file_manager_open = 0;
                        file_manager_restore_desktop();
                        terminal_app_open();
                        terminal_app_draw();
                    } else {
                        strcpy(g_file_manager_status, "Cannot open terminal here");
                    }
                } else if (g_file_manager_context_has_target && row == 1u) {
                    strcpy(g_file_manager_clipboard,
                           g_file_manager_action_source);
                    strcpy(g_file_manager_status, "Copied");
                } else if (g_file_manager_context_has_target) {
                    g_file_manager_create_kind = row == 0u ? 3 :
                                                 row == 2u ? 4 : 5;
                    if (row == 0u) {
                        strcpy(g_file_manager_create_name,
                               g_file_manager_context_target.name);
                        g_file_manager_create_length =
                            (uint32_t)strlen(g_file_manager_create_name);
                    }
                } else if (row == 2u) {
                    file_manager_paste();
                } else {
                    g_file_manager_create_kind = row == 0u ? 1 : 2;
                }
            }
        }
        if (g_file_manager_open)
            file_manager_draw();
        else if (terminal_app_is_open())
            terminal_app_draw();
    } else if (!g_file_manager_open) {
        if (framebuffer_dock_hit_test((uint32_t)click_x, (uint32_t)click_y,
                                      &dock_item)) {
            if (dock_item == 1u) {
                g_file_manager_open = 1;
                file_manager_create_defaults();
                if (!g_file_manager_history_count)
                    file_manager_history_reset();
                else
                    file_manager_refresh();
                file_manager_draw();
            } else if (dock_item == 2u) {
                terminal_app_open();
                terminal_app_draw();
            }
        }
    } else {
        file_manager_layout(&x, &y, &w, &h);
        if ((uint32_t)click_x >= x + w - 40u && (uint32_t)click_x < x + w &&
            (uint32_t)click_y >= y && (uint32_t)click_y < y + 40u) {
            g_file_manager_open = 0;
            g_file_manager_context_open = 0;
            file_manager_restore_desktop();
        } else if ((uint32_t)click_y >= y + 54u &&
                   (uint32_t)click_y < y + 84u &&
                   (uint32_t)click_x >= x + 16u &&
                   (uint32_t)click_x < x + w - 16u) {
            uint32_t search_x = x + w - 192u;
            if ((uint32_t)click_x >= search_x &&
                (uint32_t)click_x < search_x + 176u) {
                g_file_manager_search_active = 1;
                if (g_file_manager_search_length &&
                    (uint32_t)click_x >= search_x + 150u) {
                    g_file_manager_search_length = 0;
                    g_file_manager_search[0] = '\0';
                    file_manager_refresh();
                }
                file_manager_draw();
            } else if ((uint32_t)click_x >= x + 18u && (uint32_t)click_x < x + 42u) {
                (void)file_manager_history_move(-1);
                file_manager_draw();
            } else if ((uint32_t)click_x >= x + 44u &&
                       (uint32_t)click_x < x + 68u) {
                (void)file_manager_history_move(1);
                file_manager_draw();
            } else if ((uint32_t)click_x >= x + 72u) {
                g_file_manager_create_kind = 6;
                g_file_manager_create_length = 0;
                g_file_manager_create_name[0] = '\0';
                g_file_manager_create_error[0] = '\0';
                file_manager_draw();
            }
        } else if ((uint32_t)click_y >= y + 98u &&
                   (uint32_t)click_y < y + h - 52u &&
                   (uint32_t)click_x >= x + 16u &&
                   (uint32_t)click_x < x + 16u + (w < 680u ? 120u : 142u)) {
            uint32_t place;
            if ((uint32_t)click_y >= y + 131u) {
                place = ((uint32_t)click_y - (y + 131u)) / 36u;
                if (place < file_manager_place_fit(h)) {
                    (void)file_manager_navigate(
                        g_file_manager_place_paths[place], 1);
                    file_manager_draw();
                }
            }
        } else {
            uint32_t sidebar_w, content_x, content_y, content_w, details_x;
            uint32_t columns, rows, cell_w, cell_h, capacity, content_h;
            uint32_t grid_top, grid_h;
            int show_details;
            file_manager_content_layout(x, y, w, h, &sidebar_w,
                &content_x, &content_y, &content_w, &details_x, &show_details);
            (void)sidebar_w;
            (void)details_x;
            (void)show_details;
            content_h = h - 150u;
            file_manager_grid_metrics(content_w, content_h, &columns, &rows,
                &cell_w, &cell_h, &capacity);
            if (capacity > (uint32_t)g_file_manager_visible_count)
                capacity = (uint32_t)g_file_manager_visible_count;
            file_manager_clamp_scroll(capacity);
            grid_top = content_y + 34u;
            grid_h = content_h - 34u;
            if (file_manager_scroll_max(capacity) &&
                (uint32_t)click_x >= content_x + content_w - 16u &&
                file_manager_scrollbar_click((uint32_t)click_y, grid_top,
                                             grid_h, capacity)) {
                file_manager_draw();
            } else {
                uint32_t visible_index;
                if (file_manager_grid_hit((uint32_t)click_x,
                        (uint32_t)click_y, content_x, grid_top, content_w,
                        grid_h, columns, rows, cell_w, cell_h, capacity,
                        &visible_index)) {
                    int entry_index = g_file_manager_visible[visible_index];
                    fs_dirent_t *entry = &g_file_manager_entries[entry_index];
                    if (entry->type == FS_TYPE_DIR) {
                        file_manager_enter(entry);
                        file_manager_draw();
                    } else {
                        if (g_file_manager_selected == (int)visible_index) {
                            file_manager_open_viewer(entry);
                        } else {
                            char info[48];
                            g_file_manager_selected = (int)visible_index;
                            gui_format_uint(entry->size,
                                " B - click again to open", info);
                            strcpy(g_file_manager_status, info);
                        }
                        file_manager_draw();
                    }
                }
            }
        }
    }

    mouse_draw_cursor();
}

/* اختصار الكيبورد (T): يرجع 1 كان فتح الترمنال */
int desktop_gui_open_terminal(void)
{
    if (!framebuffer_is_available() || terminal_app_is_open())
        return 0;
    mouse_clear_cursor();
    terminal_app_open();
    terminal_app_draw();
    mouse_draw_cursor();
    return 1;
}

int desktop_gui_wants_keyboard(void)
{
    return terminal_app_is_open() || g_viewer_open || g_file_manager_search_active ||
           (g_file_manager_create_kind >= 1 && g_file_manager_create_kind <= 4) ||
           g_file_manager_create_kind == 6;
}

void desktop_gui_handle_key(char key)
{
    int accepted = 0;
    uint32_t input_limit;
    if (terminal_app_is_open()) {
        mouse_clear_cursor();
        terminal_app_handle_key(key);
        if (terminal_app_is_open())
            terminal_app_draw();
        else if (g_file_manager_open) {
            file_manager_restore_desktop();
            file_manager_draw();
        } else {
            file_manager_restore_desktop();
        }
        mouse_draw_cursor();
        return;
    }
    if (g_viewer_open) {
        if (key == 0x1B) {
            mouse_clear_cursor();
            if (g_viewer_editing) {
                int fd = fs_open(g_viewer_path);
                int length = fd < 0 ? -1 : fs_read(fd, g_viewer_text,
                    FILE_MANAGER_CONTENT_MAX - 1);
                g_viewer_editing = 0;
                g_viewer_dirty = 0;
                if (length >= 0)
                    g_viewer_text[length] = '\0';
                g_viewer_cursor = length >= 0 ? (uint32_t)length : 0u;
            } else if (!g_viewer_dirty) {
                g_viewer_open = 0;
            }
            file_manager_draw();
            mouse_draw_cursor();
        } else if (g_viewer_editing) {
            uint32_t length = strlen(g_viewer_text);
            mouse_clear_cursor();
            if (key == 0x13) {
                file_manager_viewer_save();
            } else if ((key == '\b' || key == 0x7F) && g_viewer_cursor) {
                memmove(g_viewer_text + g_viewer_cursor - 1u,
                        g_viewer_text + g_viewer_cursor,
                        length - g_viewer_cursor + 1u);
                --g_viewer_cursor;
                g_viewer_dirty = 1;
            } else if (key == 0x04 && g_viewer_cursor < length) {
                memmove(g_viewer_text + g_viewer_cursor,
                        g_viewer_text + g_viewer_cursor + 1u,
                        length - g_viewer_cursor);
                g_viewer_dirty = 1;
            } else if ((key == '\n' || key == '\r') &&
                       length < FILE_MANAGER_CONTENT_MAX - 1u) {
                memmove(g_viewer_text + g_viewer_cursor + 1u,
                        g_viewer_text + g_viewer_cursor,
                        length - g_viewer_cursor + 1u);
                g_viewer_text[g_viewer_cursor++] = '\n';
                g_viewer_dirty = 1;
            } else if (key >= 0x20 && key <= 0x7E &&
                       length < FILE_MANAGER_CONTENT_MAX - 1u) {
                memmove(g_viewer_text + g_viewer_cursor + 1u,
                        g_viewer_text + g_viewer_cursor,
                        length - g_viewer_cursor + 1u);
                g_viewer_text[g_viewer_cursor++] = key;
                g_viewer_dirty = 1;
            }
            file_manager_viewer_keep_cursor_visible();
            file_manager_draw();
            mouse_draw_cursor();
        }
        return;
    }
    if (g_file_manager_search_active) {
        mouse_clear_cursor();
        if (key == 0x1B) {
            g_file_manager_search_active = 0;
            g_file_manager_search_length = 0;
            g_file_manager_search[0] = '\0';
            file_manager_refresh();
        } else if (key == '\n' || key == '\r') {
            g_file_manager_search_active = 0;
        } else if (key == '\b' || key == 0x7F) {
            if (g_file_manager_search_length) {
                g_file_manager_search[--g_file_manager_search_length] = '\0';
                file_manager_refresh();
            }
        } else if (key >= 0x20 && key <= 0x7E &&
                   g_file_manager_search_length < FS_NAME_MAX - 1u) {
            g_file_manager_search[g_file_manager_search_length++] = key;
            g_file_manager_search[g_file_manager_search_length] = '\0';
            file_manager_refresh();
        }
        file_manager_draw();
        mouse_draw_cursor();
        return;
    }
    if (!g_file_manager_create_kind)
        return;
    input_limit = (g_file_manager_create_kind == 4 ||
                   g_file_manager_create_kind == 6)
                      ? FILE_MANAGER_INPUT_MAX - 1u : FS_NAME_MAX - 1u;

    mouse_clear_cursor();
    if (key == 0x1B) {
        g_file_manager_create_kind = 0;
        g_file_manager_create_length = 0;
        g_file_manager_create_name[0] = '\0';
        g_file_manager_create_error[0] = '\0';
    } else if (key == '\b' || key == 0x7F) {
        if (g_file_manager_create_length > 0u) {
            g_file_manager_create_name[--g_file_manager_create_length] = '\0';
            g_file_manager_create_error[0] = '\0';
        }
    } else if (key == '\n' || key == '\r') {
        (void)file_manager_submit_action();
    } else if (key >= 0x20 && key <= 0x7E &&
               g_file_manager_create_length < input_limit) {
        accepted = (key >= 'a' && key <= 'z') ||
                   (key >= 'A' && key <= 'Z') ||
                   (key >= '0' && key <= '9') ||
                   key == '_' || key == '-' || key == '.' ||
                   ((g_file_manager_create_kind == 4 ||
                     g_file_manager_create_kind == 6) && key == '/') ||
                   key == ' ';
        if (accepted) {
            g_file_manager_create_name[g_file_manager_create_length++] = key;
            g_file_manager_create_name[g_file_manager_create_length] = '\0';
            g_file_manager_create_error[0] = '\0';
        }
    }
    file_manager_draw();
    mouse_draw_cursor();
}

static void draw_horizontal_line(int row, int start_col, int end_col, char ch)
{
    int col;
    for (col = start_col; col <= end_col; col++) {
        vgacon_set_cursor(row, col);
        vgacon_putchar(ch);
    }
}

static void draw_vertical_line(int col, int start_row, int end_row, char ch)
{
    int row;
    for (row = start_row; row <= end_row; row++) {
        vgacon_set_cursor(row, col);
        vgacon_putchar(ch);
    }
}

static void draw_label(int row, int col, const char *text)
{
    if (!text) return;
    vgacon_set_cursor(row, col);
    vgacon_print(text);
}

void desktop_draw_window(int top, int left, int bottom, int right, const char *title)
{
    int row;
    int col;

    for (row = top; row <= bottom; row++) {
        for (col = left; col <= right; col++) {
            vgacon_set_cursor(row, col);
            vgacon_putchar(' ');
        }
    }

    for (row = top; row <= bottom; row++) {
        vgacon_set_cursor(row, left);
        vgacon_putchar('|');
        vgacon_set_cursor(row, right);
        vgacon_putchar('|');
    }

    for (col = left; col <= right; col++) {
        vgacon_set_cursor(top, col);
        vgacon_putchar('-');
        vgacon_set_cursor(bottom, col);
        vgacon_putchar('-');
    }

    vgacon_set_cursor(top, left + 2);
    vgacon_putchar('[');
    vgacon_print(title ? title : "Window");
    vgacon_putchar(']');
}

void desktop_draw_calculator_window(void)
{
    const char *label = "Calculator";
    int top = 3, left = 4, bottom = 12, right = 24;
    int row = top + 2;

    desktop_draw_window(top, left, bottom, right, label);
    draw_label(top + 2, left + 2, "       42");
    draw_label(row + 2, left + 2, "7 8 9 /");
    draw_label(row + 3, left + 2, "4 5 6 *");
    draw_label(row + 4, left + 2, "1 2 3 -");
    draw_label(row + 5, left + 2, "0 . = +");
}

void desktop_draw_file_explorer_window(void)
{
    const char *label = "Files";
    int top = 3, left = 28, bottom = 15, right = 56;
    int row;
    const char *items[] = {"/", "/bin", "/etc", "/home", "/tmp"};

    desktop_draw_window(top, left, bottom, right, label);
    for (row = 0; row < 5; row++) {
        draw_label(top + 2 + row, left + 2, items[row]);
    }
}

void desktop_draw_system_window(void)
{
    const char *label = "System";
    int top = 16, left = 4, bottom = 22, right = 35;

    desktop_draw_window(top, left, bottom, right, label);
    draw_label(top + 2, left + 2, "NebulaOS");
    draw_label(top + 3, left + 2, "CPU: x86");
    draw_label(top + 4, left + 2, "PIT: ready");
    draw_label(top + 5, left + 2, "FS: active");
    draw_label(top + 6, left + 2, "USB: ready");
}

void desktop_draw_usb_mouse_window(void)
{
    const char *label = "USB Mouse";
    int top = 16, left = 39, bottom = 22, right = 76;
    int dx = 0;
    int dy = 0;
    bool left_btn = false;
    bool right_btn = false;
    bool middle_btn = false;

    usb_mouse_read_packet(&dx, &dy, &left_btn, &right_btn, &middle_btn);
    desktop_draw_window(top, left, bottom, right, label);
    draw_label(top + 2, left + 2, "Vendor: 0000");
    draw_label(top + 3, left + 2, "Product: 3825");
    draw_label(top + 4, left + 2, "Name: USB OPTICAL MOUSE");
    draw_label(top + 5, left + 2, "dx/dy: 0 / 0");
    draw_label(top + 6, left + 2, "Buttons: L=0 R=0 M=0");
}

void desktop_draw_background(void)
{
    int row, col;

    vgacon_clear();

    for (row = 0; row < 25; row++) {
        for (col = 0; col < 80; col++) {
            vgacon_set_cursor(row, col);
            vgacon_putchar(' ');
        }
    }

    draw_horizontal_line(0, 0, 79, '-');
    draw_horizontal_line(24, 0, 79, '=');
    draw_vertical_line(0, 0, 24, '|');
    draw_vertical_line(79, 0, 24, '|');
}

void desktop_draw_status_bar(const char *message)
{
    const char *text = message ? message : "NebulaOS desktop";
    int row = 24;
    int col = 2;

    draw_horizontal_line(row, 0, 79, '=');

    vgacon_set_cursor(row, col);
    vgacon_print(text);
    vgacon_set_cursor(row, 68);
    vgacon_print("READY");
}

void desktop_draw_center_banner(const char *message)
{
    const char *text = message ? message : "NebulaOS works";
    int len = (int)strlen(text);
    int row = 11;
    int col = (80 - len) / 2;

    if (col < 0) col = 0;

    vgacon_set_cursor(row, col);
    vgacon_print(text);

    vgacon_set_cursor(row + 1, (80 - 18) / 2);
    vgacon_print("System online");
}

void desktop_render(const char *message)
{
    desktop_draw_background();
    desktop_draw_calculator_window();
    desktop_draw_file_explorer_window();
    desktop_draw_system_window();
    desktop_draw_usb_mouse_window();
    desktop_draw_center_banner(message);
    desktop_draw_status_bar("NebulaOS Desktop");

    mouse_draw_cursor();
}
