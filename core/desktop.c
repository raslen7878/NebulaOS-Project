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
#include "../include/fatfs.h"
#include "../include/disk_fs.h"
#include "../include/ui_font.h"
#include "../include/nebula_paths.h"
#include "../include/shell.h"
#include "../include/pit.h"
#include "../include/wallpaper.h"
#include "../include/sysstat.h"
#include "../include/notify.h"
#include "../include/settings.h"
#include "../include/nic.h"
#include "../include/network.h"
#include "../include/screenshot.h"
#include "../include/hda.h"
#include "../apps/settings/settings.h"
#include "../include/system.h"
#include "../include/io.h"
#include "../include/rtc.h"
#include "../include/image.h"
#include "../include/thumbnail.h"
#include "../include/serial.h"
#include "../include/window_manager.h"
#include "../include/keyboard.h"
#include "../include/icon_loader.h"
#include "../include/app_files.h"
#include "../apps/terminal/terminal.h"
#include "../apps/image_viewer/image_viewer.h"
#include "../apps/notes/notes.h"
#include "../apps/calculator/calculator.h"
#include "../apps/docs/docs.h"
#include "../apps/clock/clock.h"
#include "../apps/browser/browser.h"
#include "../sdk/include/nebula/window.h"

#include "../sdk/include/nebula/app.h"
int ui_timers_run(unsigned ticks);
#define API_WINDOW_BASE 64u      /* window types made by the SDK */
#include "../include/acpi_driver.h"

/* the kernel's string.c has no strcat */
static char *fm_strcat(char *dst, const char *src)
{
    char *d = dst;
    while (*d)
        ++d;
    while ((*d++ = *src++) != '\0')
        ;
    return dst;
}
#define strcat fm_strcat

#define FILE_MANAGER_INPUT_MAX 128
#define FILE_MANAGER_HISTORY_MAX 16

static int g_file_manager_open;
static int g_file_manager_animation_active;
static uint32_t g_file_manager_animation_start;
static uint32_t g_file_manager_animation_last_frame;
static int g_file_picker_active;
static desktop_file_picker_callback_t g_file_picker_callback;
static void *g_file_picker_context;
static int g_window_manager_initialized;
static uint32_t g_file_manager_window_id;
static uint32_t g_terminal_window_id;
static uint32_t g_calc_window_id;
static uint32_t g_docs_window_id;
static uint32_t g_clock_window_id;
static uint32_t g_browser_window_id;
static uint32_t g_settings_window_id;
static int g_settings_page;
static clock_app_t g_clock;
static int g_clock_last_sec = -1;
static int g_file_manager_search_active;
static char g_file_manager_search[FS_NAME_MAX];
static uint32_t g_file_manager_search_length;
static int g_file_manager_selected = -1;

/* multi-selection (by entry index), clipboard and the rubber band */
#define FM_OPS_MAX 1024
static void desktop_notify(const char *icon, const char *title,
                           const char *body);
#define FM_TRASH "/home/.Trash"
/* entries shown in one folder; copy/delete/stats page through folders and have no limit */
#define FM_LIST_MAX 8192
static uint8_t g_sel[FM_LIST_MAX];
static int g_sel_count;
static int g_drag_multi;
static int g_band_x0, g_band_y0, g_band_x1, g_band_y1, g_band_lx, g_band_ly;
static char g_clip[FM_OPS_MAX][256];
static int g_clip_n;
static int g_clip_cut;
static char g_ops_name[FM_OPS_MAX][FS_NAME_MAX];
static int g_ops_n;
static char g_undo_a[FM_OPS_MAX][256], g_undo_b[FM_OPS_MAX][256];
static int g_undo_n, g_undo_kind;   /* 1: renames (b back to a), 2: copies made (a removed) */
static int g_fm_list;               /* 1 = list view */
static int g_sort_mode, g_sort_desc;   /* 0 name, 1 size, 2 type */
static const char *fm_sort_label(void);

static void fm_undo_begin(int kind)
{
    g_undo_n = 0;
    g_undo_kind = kind;
}

static void fm_undo_add(const char *a, const char *b)
{
    if (g_undo_n >= FM_OPS_MAX)
        return;
    strcpy(g_undo_a[g_undo_n], a);
    strcpy(g_undo_b[g_undo_n], b ? b : "");
    ++g_undo_n;
}

/* last path component (search results carry "folder/name") */
static const char *fm_base(const char *name)
{
    const char *base = name;
    for (; *name; ++name)
        if (*name == '/')
            base = name + 1;
    return base;
}

static int fm_in_trash(void);

static void fm_clear_marks(void)
{
    memset(g_sel, 0, sizeof(g_sel));
    g_sel_count = 0;
}

/* drag and drop: 0 idle, 1 pressed on an item, 2 dragging, 3 pressed on empty
 * space, 4 rubber band */
static int g_drag_state;
static uint32_t g_drag_visible;
static int g_drag_x0, g_drag_y0;
static int g_drag_hover_kind;           /* 0 none, 1 grid item, 2 sidebar place, 3 tab */
static int g_drag_hover_id = -1;
static int g_drag_is_dir;
static char g_drag_name[FS_NAME_MAX];
static char g_drag_src[256];
static char g_drag_dest[256];
static int g_drag_px, g_drag_py;        /* pointer at the last ghost redraw */
static int g_drag_copy_now;             /* Alt held, or dragging out of a ZIP */
static char g_file_manager_path[256] = "/";
static char g_file_manager_history[FILE_MANAGER_HISTORY_MAX][256];
static int g_file_manager_history_count;
static int g_file_manager_history_index;
static char g_file_manager_status[48] = "RAM file system";
static fs_dirent_t g_file_manager_entries[FM_LIST_MAX];
static int g_file_manager_entry_count;
static int g_file_manager_visible[FM_LIST_MAX];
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

#define FILE_MANAGER_PLACE_COUNT 9u
#define FILE_MANAGER_COPY_DEPTH 8
#define FILE_MANAGER_CONTENT_MAX (2u * 1024u * 1024u) /* what the editor holds in RAM */

static char g_file_manager_clipboard[256]; /* full path, empty = nothing */
static int g_viewer_open;
static int g_viewer_editing;
static uint32_t g_fm_columns = 1u;   /* grid size from the last draw, for the wheel */
static uint32_t g_fm_capacity = 1u;
static int g_viewer_truncated; /* file is bigger than the buffer: view only */
static int g_viewer_dirty;
static uint32_t g_viewer_scroll;
static uint32_t g_viewer_lines;
static uint32_t g_viewer_cursor;
static char g_viewer_name[FS_NAME_MAX];
static char g_viewer_path[256];
static char g_viewer_text[FILE_MANAGER_CONTENT_MAX];

static void file_picker_finish(const char *path);
static void file_picker_choose_selected(void);

static const char *g_file_manager_place_names[FILE_MANAGER_PLACE_COUNT] = {
    "Home", "Desktop", "Documents", "Downloads", "Pictures", "Music",
    "Videos", "Computer", "Trash"
};
static const char *g_file_manager_place_paths[FILE_MANAGER_PLACE_COUNT] = {
    "/home", "/home/Desktop", "/home/Documents", "/home/Downloads",
    "/home/Pictures", "/home/Music", "/home/Videos", "/", "/home/.Trash"
};

/* These names are embedded from the new PNG artwork as small transparent BMPs. */
static const char *file_manager_place_icon(uint32_t place)
{
    static const char *const names[FILE_MANAGER_PLACE_COUNT] = {
        "folder", "desktop", "documents", "downloads", "pictures",
        "music", "videos", "desktop", "folder"
    };
    return place < FILE_MANAGER_PLACE_COUNT ? names[place] : "folder";
}

static const char *file_manager_directory_icon(const char *name)
{
    static const char *const known[][2] = {
        { "Desktop", "desktop" }, { "Documents", "documents" },
        { "Downloads", "downloads" }, { "Music", "music" },
        { "Pictures", "pictures" }, { "Videos", "videos" },
        { "Guest", "guest" }, { "guest", "guest" },
        { "Root", "root" }, { "root", "root" },
        { "User", "user" }, { "user", "user" }
    };
    uint32_t i;
    for (i = 0u; i < sizeof(known) / sizeof(known[0]); ++i)
        if (strcmp(name, known[i][0]) == 0)
            return known[i][1];
    return "folder";
}

/* How many sidebar rows fit in a window of this height */
#define FM_FAV_MAX 8
#define FM_FAV_FILE "/etc/nebula/favorites.cfg"
static char g_fav[FM_FAV_MAX][256];
static int g_fav_n, g_fav_loaded;

static void fm_fav_load(void)
{
    char buf[FM_FAV_MAX * 257];
    int fd, n, i;
    uint32_t len = 0;

    g_fav_loaded = 1;
    g_fav_n = 0;
    fd = fs_open(FM_FAV_FILE);
    if (fd < 1)
        return;
    n = fs_read(fd, buf, (int)sizeof(buf) - 1);
    (void)fs_close(fd);
    if (n <= 0)
        return;
    buf[n] = '\0';
    for (i = 0; i <= n && g_fav_n < FM_FAV_MAX; ++i) {
        if (buf[i] == '\n' || buf[i] == '\0') {
            if (len > 1u && g_fav[g_fav_n][0] == '/') {
                g_fav[g_fav_n][len] = '\0';
                ++g_fav_n;
            }
            len = 0;
        } else if (len < 255u && buf[i] != '\r') {
            g_fav[g_fav_n][len++] = buf[i];
        }
    }
}

static void fm_fav_save(void)
{
    char buf[FM_FAV_MAX * 257];
    uint32_t n = 0, l;
    int i;

    for (i = 0; i < g_fav_n; ++i) {
        l = (uint32_t)strlen(g_fav[i]);
        memcpy(buf + n, g_fav[i], l);
        n += l;
        buf[n++] = '\n';
    }
    (void)fs_mkdir("/etc");
    (void)fs_mkdir("/etc/nebula");
    (void)fs_write_data(FM_FAV_FILE, buf, (int)n);
}

static int fm_fav_index(const char *path)
{
    int i;
    for (i = 0; i < g_fav_n; ++i)
        if (strcmp(g_fav[i], path) == 0)
            return i;
    return -1;
}

/* 1 = added, 0 = removed, -1 = full */
static int fm_fav_toggle(const char *path)
{
    int i = fm_fav_index(path);
    if (i >= 0) {
        for (; i + 1 < g_fav_n; ++i)
            strcpy(g_fav[i], g_fav[i + 1]);
        --g_fav_n;
        fm_fav_save();
        return 0;
    }
    if (g_fav_n >= FM_FAV_MAX)
        return -1;
    strcpy(g_fav[g_fav_n++], path);
    fm_fav_save();
    return 1;
}

static uint32_t fm_place_count(void)
{
    return FILE_MANAGER_PLACE_COUNT + (uint32_t)g_fav_n;
}

static const char *fm_place_path(uint32_t i)
{
    return i < FILE_MANAGER_PLACE_COUNT ? g_file_manager_place_paths[i]
                                        : g_fav[i - FILE_MANAGER_PLACE_COUNT];
}

static const char *fm_place_name(uint32_t i)
{
    const char *p, *base;
    if (i < FILE_MANAGER_PLACE_COUNT)
        return g_file_manager_place_names[i];
    base = p = g_fav[i - FILE_MANAGER_PLACE_COUNT];
    for (; *p; ++p)
        if (*p == '/' && p[1])
            base = p + 1;
    return base;
}

static uint32_t file_manager_place_fit(uint32_t window_h)
{
    uint32_t fit = window_h > 188u ? (window_h - 188u) / 36u : 0u;
    return fit < fm_place_count() ? fit : fm_place_count();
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
    if (fs_stat(FM_TRASH, &stat) < 0)
        (void)fs_mkdir(FM_TRASH);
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

/* Everything draws through the framebuffer, which may be redirected into a
 * RAM strip by the compositor (see desktop_compose). */
static void gui_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     uint32_t color)
{
    framebuffer_fill_rect(x, y, w, h, color);
}

/* Alpha-blend one pixel. Works byte by byte, so any 8:8:8 channel order is fine. */
static void gui_blend_pixel(uint32_t x, uint32_t y, uint32_t color, uint32_t alpha)
{
    uint32_t under, result = 0u, shift;
    if (alpha == 0u)
        return;
    if (x >= framebuffer_get_width() || y >= framebuffer_get_height())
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

static void gui_blend_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                           uint32_t color, uint32_t alpha)
{
    uint32_t px, py, tx, ty, tw, th;
    uint32_t x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (framebuffer_target_rect(&tx, &ty, &tw, &th)) {
        if (x0 < tx) x0 = tx;
        if (y0 < ty) y0 = ty;
        if (x1 > tx + tw) x1 = tx + tw;
        if (y1 > ty + th) y1 = ty + th;
    }
    if (x1 <= x0 || y1 <= y0)
        return;
    for (py = y0; py < y1; ++py)
        for (px = x0; px < x1; ++px)
            gui_blend_pixel(px, py, color, alpha);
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

    if (!text)
        return;
    {
        /* drawing into a strip: skip text that is wholly above or below it */
        uint32_t tx, ty, tw, th;
        if (framebuffer_target_rect(&tx, &ty, &tw, &th) &&
            (y >= ty + th || y + UI_FONT_HEIGHT <= ty))
            return;
    }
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

/* file kinds that get a drawn emblem above the extension */
enum { FK_NONE, FK_ARCHIVE, FK_CODE, FK_AUDIO, FK_VIDEO, FK_PDF, FK_EXEC };

static int gui_ext_in(const char *ext, const char *list)
{
    /* list is "a,b,c,"; ext is lower case */
    uint32_t n = (uint32_t)strlen(ext);
    const char *p = list;
    while (*p) {
        const char *q = p;
        while (*q && *q != ',')
            ++q;
        if ((uint32_t)(q - p) == n && strncmp(p, ext, n) == 0)
            return 1;
        p = *q ? q + 1 : q;
    }
    return 0;
}

static int gui_file_kind(const char *ext)
{
    if (gui_ext_in(ext, "zip,tar,gz,tgz,bz2,xz,7z,rar,iso,"))
        return FK_ARCHIVE;
    if (gui_ext_in(ext, "c,h,cpp,hpp,cc,py,js,ts,rs,go,java,asm,s,sh,html,css,json,xml,"))
        return FK_CODE;
    if (gui_ext_in(ext, "mp3,wav,ogg,flac,aac,m4a,mid,"))
        return FK_AUDIO;
    if (gui_ext_in(ext, "mp4,mkv,avi,mov,webm,mpg,mpeg,"))
        return FK_VIDEO;
    if (gui_ext_in(ext, "pdf,"))
        return FK_PDF;
    if (gui_ext_in(ext, "elf,exe,bin,app,out,"))
        return FK_EXEC;
    return FK_NONE;
}

/* 16x14 emblem, x/y is its top-left corner */
static void gui_file_emblem(uint32_t x, uint32_t y, int kind, uint32_t c)
{
    uint32_t i;
    switch (kind) {
    case FK_ARCHIVE:
        gui_fill(x + 7u, y, 2u, 14u, c);
        for (i = 0u; i < 14u; i += 4u) {
            gui_fill(x + 9u, y + i, 3u, 2u, c);
            gui_fill(x + 4u, y + i + 2u, 3u, 2u, c);
        }
        break;
    case FK_CODE:
        for (i = 0u; i < 6u; ++i) {
            gui_fill(x + 5u - i, y + 1u + i, 2u, 1u, c);
            gui_fill(x + 5u - i, y + 12u - i, 2u, 1u, c);
            gui_fill(x + 10u + i, y + 1u + i, 2u, 1u, c);
            gui_fill(x + 10u + i, y + 12u - i, 2u, 1u, c);
        }
        gui_fill(x + 7u, y + 3u, 2u, 8u, c);
        break;
    case FK_AUDIO:
        gui_fill(x + 9u, y, 2u, 11u, c);
        gui_fill(x + 11u, y, 4u, 3u, c);
        gui_round_rect(x + 3u, y + 8u, 8u, 6u, 3u, c);
        break;
    case FK_VIDEO:
        for (i = 0u; i < 14u; ++i)
            gui_fill(x + 3u, y + i,
                     2u + (i < 7u ? i : 13u - i) * 3u / 2u + 1u, 1u, c);
        break;
    case FK_PDF:
        gui_fill(x + 2u, y, 12u, 2u, c);
        gui_fill(x + 2u, y, 2u, 14u, c);
        gui_fill(x + 2u, y + 6u, 11u, 2u, c);
        gui_fill(x + 12u, y + 2u, 2u, 5u, c);
        break;
    case FK_EXEC:
        gui_fill(x + 1u, y, 14u, 1u, c);
        gui_fill(x + 1u, y + 13u, 14u, 1u, c);
        gui_fill(x + 1u, y, 1u, 14u, c);
        gui_fill(x + 14u, y, 1u, 14u, c);
        for (i = 0u; i < 3u; ++i) {
            gui_fill(x + 4u + i, y + 3u + i, 2u, 1u, c);
            gui_fill(x + 4u + i, y + 9u - i, 2u, 1u, c);
        }
        gui_fill(x + 9u, y + 9u, 4u, 2u, c);
        break;
    default:
        break;
    }
}

/* 36x46 document with a folded corner, an emblem and its extension */
static void gui_file_icon(uint32_t x, uint32_t y, uint32_t behind,
                          const char *name)
{
    char extension[4], lower[9];
    const char *dot = NULL;
    uint32_t i, n = 0u, l = 0u;
    int kind = FK_NONE;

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
    while (dot && dot[l] && l < 8u) {
        char ch = dot[l];
        lower[l++] = ch >= 'A' && ch <= 'Z' ? (char)(ch - 'A' + 'a') : ch;
    }
    lower[l] = '\0';
    if (dot && l < 8u)
        kind = gui_file_kind(lower);
    if (kind != FK_NONE) {
        gui_file_emblem(x + 10u, y + 11u, kind, C_ACCENT);
        gui_text_centered(x + 1u, y + 27u, 34u, extension, 0, C_MUTED);
    } else if (n) {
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

static void file_manager_default_layout(uint32_t *x, uint32_t *y,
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

/* Where the window is now: the window manager moves it when it is dragged. */
static void file_manager_layout(uint32_t *x, uint32_t *y,
                                uint32_t *w, uint32_t *h)
{
    wm_rect_t rect;
    if (g_file_manager_window_id &&
        window_manager_get_rect(g_file_manager_window_id, &rect) == 0 &&
        rect.w) {
        *x = rect.x; *y = rect.y; *w = rect.w; *h = rect.h;
        return;
    }
    file_manager_default_layout(x, y, w, h);
}

static int fm_name_cmp(const char *a, const char *b)
{
    for (; *a && *b; ++a, ++b) {
        char l = file_manager_lower_ascii(*a), r = file_manager_lower_ascii(*b);
        if (l != r)
            return l < r ? -1 : 1;
    }
    return *a ? 1 : (*b ? -1 : 0);
}

static const char *fm_ext_of(const char *name)
{
    const char *dot = NULL;
    uint32_t i;
    for (i = 1u; name[i]; ++i)
        if (name[i] == '.')
            dot = name + i + 1u;
    return dot ? dot : "";
}

static int file_manager_entry_before(const fs_dirent_t *a, const fs_dirent_t *b)
{
    int primary;
    if ((a->type == FS_TYPE_DIR) != (b->type == FS_TYPE_DIR))
        return a->type == FS_TYPE_DIR;
    if (g_sort_mode == 1 && a->type != FS_TYPE_DIR)
        primary = a->size < b->size ? -1 : (a->size > b->size ? 1 : 0);
    else if (g_sort_mode == 2 && a->type != FS_TYPE_DIR)
        primary = fm_name_cmp(fm_ext_of(a->name), fm_ext_of(b->name));
    else if (g_sort_mode == 0)
        primary = fm_name_cmp(a->name, b->name);
    else
        primary = 0;
    if (primary)
        return g_sort_desc ? primary > 0 : primary < 0;
    return fm_name_cmp(a->name, b->name) < 0;
}

static int g_sort_tmp[FM_LIST_MAX];

/* bottom-up merge sort: stays fast with thousands of entries, keeps order stable */
static void file_manager_sort_visible(void)
{
    int n = g_file_manager_visible_count, w, i;
    int *from = g_file_manager_visible, *to = g_sort_tmp;
    for (w = 1; w < n; w *= 2) {
        for (i = 0; i < n; i += 2 * w) {
            int p = i, m = i + w < n ? i + w : n, q = m;
            int r = i + 2 * w < n ? i + 2 * w : n, k = i;
            while (p < m && q < r)
                to[k++] = file_manager_entry_before(&g_file_manager_entries[from[q]],
                                                    &g_file_manager_entries[from[p]])
                              ? from[q++] : from[p++];
            while (p < m)
                to[k++] = from[p++];
            while (q < r)
                to[k++] = from[q++];
        }
        { int *t = from; from = to; to = t; }
    }
    if (from != g_file_manager_visible)
        memcpy(g_file_manager_visible, from, (size_t)n * sizeof(int));
}

/* search also looks into the sub-folders (3 levels, a few dozen folders):
 * those results are named "folder/file" so every path join still works */
static int file_manager_make_child_path(const char *parent, const char *name,
                                        char *output, uint32_t output_size);
static char g_deep_dir[40][256];
static uint8_t g_deep_depth[40];
static fs_dirent_t g_deep_ent[FS_DIRENT_MAX];

static int fm_search_deep(void)
{
    uint32_t root_len = (uint32_t)strlen(g_file_manager_path);
    uint32_t prefix = root_len > 1u ? root_len + 1u : 1u;
    int head = 0, tail = 0, added = 0, i;

    if (g_file_manager_search_length < 2u)
        return 0;
    for (i = 0; i < g_file_manager_entry_count && tail < 40; ++i)
        if (g_file_manager_entries[i].type == FS_TYPE_DIR &&
            g_file_manager_entries[i].name[0] != '.' &&
            file_manager_make_child_path(g_file_manager_path, g_file_manager_entries[i].name,
                          g_deep_dir[tail], sizeof(g_deep_dir[0])) == 0)
            g_deep_depth[tail++] = 0;
    while (head < tail) {
        const char *dir = g_deep_dir[head];
        uint32_t depth = g_deep_depth[head];
        int count = fs_readdir(dir, g_deep_ent, FS_DIRENT_MAX), j;
        ++head;
        for (j = 0; j < count; ++j) {
            fs_dirent_t *e = &g_deep_ent[j];
            char rel[FS_NAME_MAX + 64];
            uint32_t dl = (uint32_t)strlen(dir);
            if (e->name[0] == '.')
                continue;
            if (dl < prefix || dl - prefix + 1u + strlen(e->name) >= FS_NAME_MAX)
                continue;
            memcpy(rel, dir + prefix, dl - prefix);
            rel[dl - prefix] = '/';
            strcpy(rel + dl - prefix + 1u, e->name);
            if (added < 200 && g_file_manager_entry_count < FM_LIST_MAX &&
                file_manager_name_matches_search(e->name)) {
                g_file_manager_entries[g_file_manager_entry_count] = *e;
                strcpy(g_file_manager_entries[g_file_manager_entry_count].name, rel);
                g_file_manager_visible[g_file_manager_visible_count++] =
                    g_file_manager_entry_count++;
                ++added;
            }
            if (e->type == FS_TYPE_DIR && depth < 2u && tail < 40 &&
                file_manager_make_child_path(dir, e->name, g_deep_dir[tail],
                              sizeof(g_deep_dir[0])) == 0)
                g_deep_depth[tail++] = (uint8_t)(depth + 1u);
        }
    }
    return added;
}

#define FM_TABS_MAX 6
static char g_tab_path[FM_TABS_MAX][256];
static int g_tab_n, g_tab_cur;

static void fm_tab_init(void)
{
    if (!g_tab_n) {
        g_tab_n = 1;
        g_tab_cur = 0;
        strcpy(g_tab_path[0], g_file_manager_path);
    }
}

/* ================= ZIP archives (read only, virtual path) =================
 * A path like /home/a.zip/dir/sub is "inside" the archive: the file manager
 * lists it from the central directory and extracts files on demand. */
static int g_zip_mode;
static char g_zip_file[256];
static char g_zip_inner[256];
static char g_zip_err[40];
static uint32_t g_zip_cd_off, g_zip_total, g_zip_size;
static char g_zip_open_name[256];
static fatfs_file_t g_zf;
static uint8_t g_zip_tail[65557];
static uint8_t g_zb[4096];
static uint32_t g_zb_off, g_zb_len;

typedef struct {
    uint32_t crc, csize, usize, lho;
    uint16_t flags, method, nlen;
    char name[256];
} fm_zent_t;
static fm_zent_t g_ze;

static uint32_t fm_le16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t fm_le32(const uint8_t *p)
{
    return fm_le16(p) | (fm_le16(p + 2) << 16);
}

static uint32_t fm_zip_strip_h(void)
{
    return g_zip_mode ? 28u : 0u;
}

static void fm_zip_fail(const char *m)
{
    strncpy(g_zip_err, m, sizeof(g_zip_err) - 1u);
    g_zip_err[sizeof(g_zip_err) - 1u] = '\0';
}

static int fm_is_zip_name(const char *s)
{
    uint32_t n = (uint32_t)strlen(s);
    if (n < 5u || s[n - 4u] != '.')
        return 0;
    return (s[n - 3u] | 32) == 'z' && (s[n - 2u] | 32) == 'i' &&
           (s[n - 1u] | 32) == 'p';
}

/* 1 when `path` goes into a zip file: fills the file and the inner path */
static int fm_zip_resolve(const char *path, char *zf, char *inner)
{
    uint32_t i, n = (uint32_t)strlen(path);
    char pre[256];
    fs_stat_t st;

    for (i = 5u; i <= n && i < sizeof(pre); ++i) {
        const char *r;
        uint32_t len;
        if (i < n && path[i] != '/')
            continue;
        if (path[i - 4u] != '.')
            continue;
        memcpy(pre, path, i);
        pre[i] = '\0';
        if (!fm_is_zip_name(pre))
            continue;
        if (fs_stat(pre, &st) < 0 || (st.st_mode & S_IFMT) == S_IFDIR)
            continue;
        strcpy(zf, pre);
        r = path + i;
        while (*r == '/')
            ++r;
        strcpy(inner, r);
        len = (uint32_t)strlen(inner);
        while (len && inner[len - 1u] == '/')
            inner[--len] = '\0';
        return 1;
    }
    return 0;
}

static int fm_zip_rd(uint32_t off, void *dst, uint32_t n)
{
    if (n > sizeof(g_zb))
        return fatfs_read(&g_zf, off, dst, (int)n) == (int)n ? 0 : -1;
    if (!(off >= g_zb_off && g_zb_len && off + n <= g_zb_off + g_zb_len)) {
        uint32_t want = sizeof(g_zb);
        if (off >= g_zip_size || n > g_zip_size - off)
            return -1;
        if (want > g_zip_size - off)
            want = g_zip_size - off;
        if (fatfs_read(&g_zf, off, g_zb, (int)want) != (int)want) {
            g_zb_len = 0;
            return -1;
        }
        g_zb_off = off;
        g_zb_len = want;
    }
    memcpy(dst, g_zb + (off - g_zb_off), n);
    return 0;
}

static int fm_zip_open(const char *zf, int force)
{
    uint8_t t[22];
    const uint8_t *e = NULL;
    uint32_t total, cdoff, tl, i;

    g_zip_err[0] = '\0';
    if (!force && g_zip_open_name[0] && strcmp(g_zip_open_name, zf) == 0)
        return 0;
    g_zip_open_name[0] = '\0';
    g_zb_len = 0;
    if (fatfs_open(zf, &g_zf) < 0) {
        fm_zip_fail("Cannot open archive");
        return -1;
    }
    g_zip_size = g_zf.size;
    if (g_zip_size < 22u) {
        fm_zip_fail("Not a ZIP file");
        return -1;
    }
    if (fatfs_read(&g_zf, g_zip_size - 22u, t, 22) == 22 &&
        fm_le32(t) == 0x06054b50u) {
        e = t;
    } else {
        tl = g_zip_size < sizeof(g_zip_tail) ? g_zip_size
                                             : (uint32_t)sizeof(g_zip_tail);
        if (fatfs_read(&g_zf, g_zip_size - tl, g_zip_tail, (int)tl) != (int)tl) {
            fm_zip_fail("Cannot read archive");
            return -1;
        }
        for (i = tl - 22u + 1u; i-- > 0u;)
            if (fm_le32(g_zip_tail + i) == 0x06054b50u) {
                e = g_zip_tail + i;
                break;
            }
    }
    if (!e) {
        fm_zip_fail("Not a ZIP file");
        return -1;
    }
    total = fm_le16(e + 10);
    cdoff = fm_le32(e + 16);
    if (total == 0xFFFFu || cdoff == 0xFFFFFFFFu) {
        fm_zip_fail("ZIP64 is not supported");
        return -1;
    }
    if (cdoff > g_zip_size || (total && cdoff >= g_zip_size)) {
        fm_zip_fail("Broken ZIP");
        return -1;
    }
    g_zip_total = total;
    g_zip_cd_off = cdoff;
    strcpy(g_zip_open_name, zf);
    return 0;
}

/* next central directory record; names longer than 255 come back empty */
static int fm_zip_ent(uint32_t *pos, fm_zent_t *e)
{
    uint8_t h[46];
    uint32_t nl, el, cl, rd, i;

    if (fm_zip_rd(*pos, h, 46) < 0 || fm_le32(h) != 0x02014b50u)
        return -1;
    e->flags = (uint16_t)fm_le16(h + 8);
    e->method = (uint16_t)fm_le16(h + 10);
    e->crc = fm_le32(h + 16);
    e->csize = fm_le32(h + 20);
    e->usize = fm_le32(h + 24);
    nl = fm_le16(h + 28);
    el = fm_le16(h + 30);
    cl = fm_le16(h + 32);
    e->lho = fm_le32(h + 42);
    e->nlen = (uint16_t)nl;
    rd = nl < 255u ? nl : 255u;
    if (rd && fm_zip_rd(*pos + 46u, e->name, rd) < 0)
        return -1;
    e->name[rd] = '\0';
    if (nl > 255u)
        e->name[0] = '\0';
    for (i = 0; e->name[i]; ++i)
        if (e->name[i] == '\\')
            e->name[i] = '/';
    *pos += 46u + nl + el + cl;
    return 0;
}

/* entries directly inside `inner`; -1 when that folder is not in the zip */
static int fm_zip_list(const char *inner, fs_dirent_t *out, int max)
{
    uint32_t pos = g_zip_cd_off, idx, plen = (uint32_t)strlen(inner);
    int n = 0, seen = plen == 0u, k;

    for (idx = 0; idx < g_zip_total && n < max; ++idx) {
        const char *name, *rest;
        uint32_t c;
        int isdir;
        if (fm_zip_ent(&pos, &g_ze) < 0)
            break;
        name = g_ze.name;
        if (!name[0])
            continue;
        if (plen) {
            if (strncmp(name, inner, plen) != 0 || name[plen] != '/')
                continue;
            rest = name + plen + 1u;
        } else {
            rest = name;
        }
        seen = 1;
        if (!*rest)
            continue;
        for (c = 0; rest[c] && rest[c] != '/'; ++c)
            ;
        if (c == 0u || c >= FS_NAME_MAX)
            continue;
        if ((c == 1u && rest[0] == '.') ||
            (c == 2u && rest[0] == '.' && rest[1] == '.'))
            continue;
        isdir = rest[c] == '/';
        if (isdir) {
            int dup = 0;
            if (n && out[n - 1].type == FS_TYPE_DIR &&
                strlen(out[n - 1].name) == c &&
                memcmp(out[n - 1].name, rest, c) == 0)
                continue;
            for (k = 0; k < n && !dup; ++k)
                if (out[k].type == FS_TYPE_DIR && out[k].name[c] == '\0' &&
                    memcmp(out[k].name, rest, c) == 0)
                    dup = 1;
            if (dup)
                continue;
        }
        memcpy(out[n].name, rest, c);
        out[n].name[c] = '\0';
        out[n].type = isdir ? FS_TYPE_DIR : FS_TYPE_FILE;
        out[n].size = isdir ? 0u : g_ze.usize;
        out[n].inode = 0x80000000u + idx;
        ++n;
    }
    return seen ? n : -1;
}

/* 0 = not there, 1 = file, 2 = folder (archive must be open) */
static int fm_zip_kind(const char *inner)
{
    uint32_t pos = g_zip_cd_off, idx, plen = (uint32_t)strlen(inner);

    if (!plen)
        return 2;
    for (idx = 0; idx < g_zip_total; ++idx) {
        if (fm_zip_ent(&pos, &g_ze) < 0)
            break;
        if (strncmp(g_ze.name, inner, plen) != 0)
            continue;
        if (g_ze.name[plen] == '/')
            return 2;
        if (g_ze.name[plen] == '\0')
            return 1;
    }
    return 0;
}

/* a real folder, or a folder inside a zip */
static int fm_dir_ok(const char *path)
{
    char zf[256], zi[256];
    fs_stat_t st;

    g_zip_err[0] = '\0';
    if (fm_zip_resolve(path, zf, zi)) {
        if (fm_zip_open(zf, 1) < 0)
            return 0;
        if (fm_zip_kind(zi) != 2) {
            fm_zip_fail("Folder not found in archive");
            return 0;
        }
        return 1;
    }
    return fs_stat(path, &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR;
}

/* ---- inflate (RFC 1951), streaming: 32 KB window, 4 KB output chunks ---- */
typedef struct {
    uint16_t cnt[16];
    uint16_t sym[288];
} fm_huff_t;

static struct {
    uint32_t src, src_end;
    uint8_t ib[2048];
    uint32_t ip, il;
    uint32_t bb;
    int bc;
    int err;
    uint8_t win[32768];
    uint32_t wp;
    uint8_t ob[4096];
    uint32_t ol;
    uint32_t crc, total, woff;
    fatfs_file_t *of;
} g_inf;
static fm_huff_t g_hl, g_hd;
static uint32_t g_crc_t[256];
static int g_crc_ready;

static void fm_crc_upd(const uint8_t *p, uint32_t n)
{
    uint32_t c, i, k;
    if (!g_crc_ready) {
        for (i = 0; i < 256u; ++i) {
            c = i;
            for (k = 0; k < 8u; ++k)
                c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            g_crc_t[i] = c;
        }
        g_crc_ready = 1;
    }
    c = ~g_inf.crc;
    while (n--)
        c = g_crc_t[(c ^ *p++) & 0xFFu] ^ (c >> 8);
    g_inf.crc = ~c;
}

static int fm_inf_byte(void)
{
    if (g_inf.ip >= g_inf.il) {
        uint32_t want = g_inf.src_end - g_inf.src;
        if (!want) {
            g_inf.err = 1;
            return 0;
        }
        if (want > sizeof(g_inf.ib))
            want = sizeof(g_inf.ib);
        if (fm_zip_rd(g_inf.src, g_inf.ib, want) < 0) {
            g_inf.err = 1;
            return 0;
        }
        g_inf.src += want;
        g_inf.ip = 0;
        g_inf.il = want;
    }
    return g_inf.ib[g_inf.ip++];
}

static uint32_t fm_inf_bits(int need)
{
    uint32_t v = g_inf.bb;
    while (g_inf.bc < need) {
        v |= (uint32_t)fm_inf_byte() << g_inf.bc;
        g_inf.bc += 8;
    }
    g_inf.bb = v >> need;
    g_inf.bc -= need;
    return v & ((1u << need) - 1u);
}

static void fm_inf_flush(void)
{
    if (!g_inf.ol)
        return;
    fm_crc_upd(g_inf.ob, g_inf.ol);
    if (fatfs_write(g_inf.of, g_inf.woff, g_inf.ob, (int)g_inf.ol) !=
        (int)g_inf.ol)
        g_inf.err = 2;
    g_inf.woff += g_inf.ol;
    g_inf.ol = 0;
}

static void fm_inf_put(uint8_t b)
{
    g_inf.win[g_inf.wp++ & 32767u] = b;
    g_inf.ob[g_inf.ol++] = b;
    ++g_inf.total;
    if (g_inf.ol == sizeof(g_inf.ob))
        fm_inf_flush();
}

static int fm_huff_build(fm_huff_t *h, const uint16_t *len, int n)
{
    int sym, l, left;
    uint16_t offs[16];

    for (l = 0; l < 16; ++l)
        h->cnt[l] = 0;
    for (sym = 0; sym < n; ++sym)
        h->cnt[len[sym]]++;
    if (h->cnt[0] == n)
        return 0;
    left = 1;
    for (l = 1; l < 16; ++l) {
        left <<= 1;
        left -= h->cnt[l];
        if (left < 0)
            return left;
    }
    offs[1] = 0;
    for (l = 1; l < 15; ++l)
        offs[l + 1] = (uint16_t)(offs[l] + h->cnt[l]);
    for (sym = 0; sym < n; ++sym)
        if (len[sym])
            h->sym[offs[len[sym]]++] = (uint16_t)sym;
    return left;
}

static int fm_huff_dec(const fm_huff_t *h)
{
    int len, code = 0, first = 0, index = 0, count;
    for (len = 1; len < 16; ++len) {
        code |= (int)fm_inf_bits(1);
        count = h->cnt[len];
        if (code - count < first)
            return h->sym[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static int fm_inf_codes(const fm_huff_t *lc, const fm_huff_t *dc)
{
    static const uint16_t lb[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
        35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const uint16_t le[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
        3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const uint16_t db[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,
        193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,
        24577};
    static const uint16_t de[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,
        9,9,10,10,11,11,12,12,13,13};
    int sym;

    while (!g_inf.err) {
        sym = fm_huff_dec(lc);
        if (sym < 0)
            return -1;
        if (sym < 256) {
            fm_inf_put((uint8_t)sym);
        } else if (sym == 256) {
            return 0;
        } else {
            uint32_t len, dist;
            sym -= 257;
            if (sym >= 29)
                return -1;
            len = lb[sym] + fm_inf_bits(le[sym]);
            sym = fm_huff_dec(dc);
            if (sym < 0 || sym >= 30)
                return -1;
            dist = db[sym] + fm_inf_bits(de[sym]);
            if (dist > g_inf.total || dist > 32768u)
                return -1;
            while (len--)
                fm_inf_put(g_inf.win[(g_inf.wp - dist) & 32767u]);
        }
    }
    return -1;
}

static int fm_inf_fixed(void)
{
    uint16_t lens[288];
    int i;
    for (i = 0; i < 144; ++i) lens[i] = 8;
    for (; i < 256; ++i) lens[i] = 9;
    for (; i < 280; ++i) lens[i] = 7;
    for (; i < 288; ++i) lens[i] = 8;
    (void)fm_huff_build(&g_hl, lens, 288);
    for (i = 0; i < 30; ++i) lens[i] = 5;
    (void)fm_huff_build(&g_hd, lens, 30);
    return fm_inf_codes(&g_hl, &g_hd);
}

static int fm_inf_dynamic(void)
{
    static const uint8_t order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,
        14,1,15};
    uint16_t lens[320];
    int nlen, ndist, ncode, i, err;

    nlen = (int)fm_inf_bits(5) + 257;
    ndist = (int)fm_inf_bits(5) + 1;
    ncode = (int)fm_inf_bits(4) + 4;
    if (nlen > 286 || ndist > 30)
        return -1;
    for (i = 0; i < 19; ++i)
        lens[i] = 0;
    for (i = 0; i < ncode; ++i)
        lens[order[i]] = (uint16_t)fm_inf_bits(3);
    if (fm_huff_build(&g_hl, lens, 19) != 0)
        return -1;
    i = 0;
    while (i < nlen + ndist && !g_inf.err) {
        int sym = fm_huff_dec(&g_hl);
        if (sym < 0)
            return -1;
        if (sym < 16) {
            lens[i++] = (uint16_t)sym;
        } else {
            int len = 0, rep;
            if (sym == 16) {
                if (i == 0)
                    return -1;
                len = lens[i - 1];
                rep = 3 + (int)fm_inf_bits(2);
            } else if (sym == 17) {
                rep = 3 + (int)fm_inf_bits(3);
            } else {
                rep = 11 + (int)fm_inf_bits(7);
            }
            if (i + rep > nlen + ndist)
                return -1;
            while (rep--)
                lens[i++] = (uint16_t)len;
        }
    }
    if (g_inf.err || lens[256] == 0)
        return -1;
    err = fm_huff_build(&g_hl, lens, nlen);
    if (err < 0 || (err > 0 && nlen != g_hl.cnt[0] + g_hl.cnt[1]))
        return -1;
    err = fm_huff_build(&g_hd, lens + nlen, ndist);
    if (err < 0 || (err > 0 && ndist != g_hd.cnt[0] + g_hd.cnt[1]))
        return -1;
    return fm_inf_codes(&g_hl, &g_hd);
}

static int fm_inflate(void)
{
    int last, type;
    do {
        last = (int)fm_inf_bits(1);
        type = (int)fm_inf_bits(2);
        if (type == 0) {
            uint32_t len, nlen;
            g_inf.bb = 0;
            g_inf.bc = 0;
            len = (uint32_t)fm_inf_byte();
            len |= (uint32_t)fm_inf_byte() << 8;
            nlen = (uint32_t)fm_inf_byte();
            nlen |= (uint32_t)fm_inf_byte() << 8;
            if (len != (~nlen & 0xFFFFu))
                return -1;
            while (len-- && !g_inf.err)
                fm_inf_put((uint8_t)fm_inf_byte());
        } else if (type == 1) {
            if (fm_inf_fixed() < 0)
                return -1;
        } else if (type == 2) {
            if (fm_inf_dynamic() < 0)
                return -1;
        } else {
            return -1;
        }
        if (g_inf.err)
            return -1;
    } while (!last);
    fm_inf_flush();
    return g_inf.err ? -1 : 0;
}

/* write one archive entry to `dest` (must not exist) */
static int fm_zip_extract_ent(const fm_zent_t *e, const char *dest)
{
    uint8_t h[30];
    fatfs_file_t of;
    uint32_t dstart, i;
    int rc = 0;

    if (e->flags & 1u) {
        fm_zip_fail("Encrypted files are not supported");
        return -1;
    }
    if (e->method != 0 && e->method != 8) {
        fm_zip_fail("Unsupported compression");
        return -1;
    }
    if (fm_zip_rd(e->lho, h, 30) < 0 || fm_le32(h) != 0x04034b50u) {
        fm_zip_fail("Broken ZIP");
        return -1;
    }
    dstart = e->lho + 30u + fm_le16(h + 26) + fm_le16(h + 28);
    if (dstart > g_zip_size || e->csize > g_zip_size - dstart) {
        fm_zip_fail("Broken ZIP");
        return -1;
    }
    if (fatfs_create(dest, &of) < 0) {
        fm_zip_fail("Cannot create file");
        return -1;
    }
    g_inf.src = dstart;
    g_inf.src_end = dstart + e->csize;
    g_inf.ip = g_inf.il = 0;
    g_inf.bb = 0;
    g_inf.bc = 0;
    g_inf.err = 0;
    g_inf.wp = 0;
    g_inf.ol = 0;
    g_inf.crc = 0;
    g_inf.total = 0;
    g_inf.woff = 0;
    g_inf.of = &of;
    if (e->method == 0) {
        for (i = 0; i < e->csize && !g_inf.err; ++i)
            fm_inf_put((uint8_t)fm_inf_byte());
        fm_inf_flush();
    } else {
        rc = fm_inflate();
    }
    if (rc == 0 && g_inf.err == 0 && g_inf.total == e->usize &&
        g_inf.crc == e->crc)
        return 0;
    fm_zip_fail(g_inf.err == 2 ? "No space left" : "Corrupt data in archive");
    (void)fs_delete(dest);
    return -1;
}

static int fm_zip_unsafe(const char *n)
{
    const char *p = n;
    if (n[0] == '/')
        return 1;
    while (*p) {
        const char *q = p;
        while (*q && *q != '/')
            ++q;
        if (q - p == 2 && p[0] == '.' && p[1] == '.')
            return 1;
        if (q - p >= FS_NAME_MAX)
            return 1;
        p = *q ? q + 1 : q;
    }
    return 0;
}

/* create every folder of dest after index `from` (the last part is the file) */
static void fm_zip_mkparents(char *dest, uint32_t from)
{
    uint32_t i;
    fs_stat_t st;
    for (i = from; dest[i]; ++i)
        if (dest[i] == '/' && i > from) {
            dest[i] = '\0';
            if (fs_stat(dest, &st) < 0)
                (void)fs_mkdir(dest);
            dest[i] = '/';
        }
}

static int g_zip_ok, g_zip_skip, g_zip_bad;

/* extract `prefix` (a file or folder of the zip, "" = everything) under
 * `root`; `newleaf` renames the top item; merge skips existing files */
static int fm_zip_extract_to(const char *prefix, const char *root,
                             const char *newleaf, int merge)
{
    uint32_t pos = g_zip_cd_off, idx, plen = (uint32_t)strlen(prefix);
    uint32_t strip = 0, rl = (uint32_t)strlen(root), bl;
    char dest[256];
    fs_stat_t st;

    g_zip_ok = g_zip_skip = g_zip_bad = 0;
    g_zip_err[0] = '\0';
    if (plen) {
        strip = plen;
        while (strip && prefix[strip - 1u] != '/')
            --strip;
    }
    bl = rl > 1u ? rl + 1u : 1u;
    for (idx = 0; idx < g_zip_total; ++idx) {
        const char *name, *tail;
        uint32_t nl, tl;
        int isdir;
        if (fm_zip_ent(&pos, &g_ze) < 0)
            break;
        name = g_ze.name;
        if (!name[0])
            continue;
        if (plen && (strncmp(name, prefix, plen) != 0 ||
                     (name[plen] != '\0' && name[plen] != '/')))
            continue;
        if (fm_zip_unsafe(name)) {
            ++g_zip_bad;
            continue;
        }
        if (newleaf && plen)
            tail = name + plen;
        else
            tail = name + strip;
        nl = newleaf && plen ? (uint32_t)strlen(newleaf) : 0u;
        tl = (uint32_t)strlen(tail);
        if (bl + nl + tl + (nl && tl && tail[0] != '/' ? 1u : 0u) >= sizeof(dest)) {
            ++g_zip_bad;
            continue;
        }
        strcpy(dest, root);
        if (rl > 1u)
            strcat(dest, "/");
        if (nl) {
            strcat(dest, newleaf);
            strcat(dest, tail);
        } else {
            strcat(dest, tail);
        }
        isdir = dest[strlen(dest) - 1u] == '/';
        fm_zip_mkparents(dest, bl);
        if (isdir) {
            dest[strlen(dest) - 1u] = '\0';
            if (fs_stat(dest, &st) < 0)
                (void)fs_mkdir(dest);
            continue;
        }
        if (merge && fs_stat(dest, &st) == 0) {
            ++g_zip_skip;
            continue;
        }
        if (fm_zip_extract_ent(&g_ze, dest) == 0)
            ++g_zip_ok;
        else
            ++g_zip_bad;
    }
    return g_zip_ok;
}

static char g_zip_tmp[96];

/* extract one file of the open archive to /system/tmp for viewing */
static int fm_zip_to_temp(const char *inner_full, const char *leaf, char *out,
                          uint32_t outsz)
{
    uint32_t pos = g_zip_cd_off, idx, plen = (uint32_t)strlen(inner_full);
    fs_stat_t st;

    if (strlen(leaf) + 13u >= outsz || strlen(leaf) + 13u >= sizeof(g_zip_tmp)) {
        fm_zip_fail("Name too long");
        return -1;
    }
    for (idx = 0; idx < g_zip_total; ++idx) {
        if (fm_zip_ent(&pos, &g_ze) < 0)
            break;
        if (strncmp(g_ze.name, inner_full, plen) == 0 && g_ze.name[plen] == '\0')
            break;
    }
    if (idx >= g_zip_total) {
        fm_zip_fail("File not found in archive");
        return -1;
    }
    if (fs_stat("/system", &st) < 0)
        (void)fs_mkdir("/system");
    if (fs_stat("/system/tmp", &st) < 0)
        (void)fs_mkdir("/system/tmp");
    if (g_zip_tmp[0])
        (void)fs_delete(g_zip_tmp);
    strcpy(out, "/system/tmp/");
    strcat(out, leaf);
    (void)fs_delete(out);
    if (fm_zip_extract_ent(&g_ze, out) < 0)
        return -1;
    strcpy(g_zip_tmp, out);
    return 0;
}

static void file_manager_refresh(void)
{
    if (!g_fav_loaded)
        fm_fav_load();
    fm_tab_init();
    strcpy(g_tab_path[g_tab_cur], g_file_manager_path);
    g_zip_mode = fm_zip_resolve(g_file_manager_path, g_zip_file, g_zip_inner);
    if (g_zip_mode)
        g_file_manager_entry_count = fm_zip_open(g_zip_file, 1) < 0 ? -1 :
            fm_zip_list(g_zip_inner, g_file_manager_entries, FM_LIST_MAX);
    else
        g_file_manager_entry_count = fs_readdir(g_file_manager_path,
                                                 g_file_manager_entries,
                                                 FM_LIST_MAX);
    g_file_manager_visible_count = 0;
    g_file_manager_selected = -1;
    fm_clear_marks();
    thumbnail_retry_icons();
    g_file_manager_scroll_offset = 0;
    if (g_file_manager_entry_count < 0) {
        g_file_manager_entry_count = 0;
        strcpy(g_file_manager_status, g_zip_mode ? (g_zip_err[0] ? g_zip_err : "Cannot read archive") : "Cannot read folder");
        return;
    }
    file_manager_set_storage_status();
    if (g_zip_mode)
        strcpy(g_file_manager_status, "ZIP archive - read only");
    if (g_file_manager_entry_count >= FM_LIST_MAX)
        strcpy(g_file_manager_status, "Showing the first 8192 items");
    for (int i = 0; i < g_file_manager_entry_count; ++i) {
        if (g_file_manager_entries[i].name[0] != '.' &&
            file_manager_name_matches_search(g_file_manager_entries[i].name))
            g_file_manager_visible[g_file_manager_visible_count++] = i;
    }
    {
        int deep = g_zip_mode ? 0 : fm_search_deep();
        if (deep > 0) {
            char info[48];
            gui_format_uint((uint32_t)deep, " more in subfolders", info);
            strcpy(g_file_manager_status, info);
        }
    }
    file_manager_sort_visible();
}

static int file_manager_navigate(const char *path, int record_history)
{
    fs_stat_t stat;
    int i;
    (void)stat;
    if (!path || path[0] != '/' || strlen(path) >= sizeof(g_file_manager_path) ||
        !fm_dir_ok(path)) {
        if (path && g_zip_err[0])
            strcpy(g_file_manager_status, g_zip_err);
        return -1;
    }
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
    (void)stat;
    if (target < 0 || target >= g_file_manager_history_count)
        return -1;
    if (!fm_dir_ok(g_file_manager_history[target])) {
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
    *sidebar_w = w < 680u ? 132u : 198u;
    *content_x = x + 16u + *sidebar_w + 12u;
    *content_y = y + 116u;
    /* The reference design gives the full right side to the icon grid. */
    *show_details = 0;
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
    if (g_fm_list) {
        *columns = 1u;
        *rows = content_h > 36u ? (content_h - 36u) / 30u : 1u;
        if (*rows == 0u) *rows = 1u;
        *cell_w = usable_w;
        *cell_h = 30u;
        *capacity = *rows;
        return;
    }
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
    if (!entry || entry->type != FS_TYPE_DIR)
        return;
    if (strcmp(entry->name, ".") == 0)
        return;
    if (strcmp(entry->name, "..") == 0) {
        file_manager_go_up();
        return;
    }

    if (app_file_join(g_file_manager_path, entry->name, next_path,
                      sizeof(next_path)) < 0)
        return;
    if (fm_base(entry->name) != entry->name) {
        g_file_manager_search_length = 0;
        g_file_manager_search[0] = '\0';
    }
    (void)file_manager_navigate(next_path, 1);
}

enum {
    ACT_OPEN = 1, ACT_RENAME, ACT_COPY, ACT_MOVE, ACT_WALLPAPER, ACT_DELETE,
    ACT_TERMINAL, ACT_NEW_FOLDER, ACT_NEW_FILE, ACT_PASTE, ACT_DEFAULT_WALL,
    ACT_RESTORE, ACT_SELECT_ALL, ACT_EMPTY_TRASH, ACT_VIEW,
    ACT_SORT, ACT_PROPS, ACT_FAV
};

/* what the context menu holds right now; returns the number of rows */
static int file_manager_menu_actions(int *acts)
{
    int n = 0;
    if (g_zip_mode) {
        if (g_file_manager_context_has_target) {
            acts[n++] = ACT_OPEN;
            acts[n++] = ACT_COPY;
        } else {
            acts[n++] = ACT_SELECT_ALL;
            acts[n++] = ACT_VIEW;
            acts[n++] = ACT_SORT;
        }
        return n;
    }
    if (g_file_manager_context_has_target) {
        acts[n++] = ACT_OPEN;
        acts[n++] = ACT_RENAME;
        acts[n++] = ACT_COPY;
        acts[n++] = ACT_MOVE;
        if (g_file_manager_context_target.type != FS_TYPE_DIR &&
            wallpaper_is_image_name(g_file_manager_context_target.name))
            acts[n++] = ACT_WALLPAPER;
        if (fm_in_trash())
            acts[n++] = ACT_RESTORE;
        acts[n++] = ACT_DELETE;
        acts[n++] = ACT_TERMINAL;
        if (g_file_manager_context_target.type == FS_TYPE_DIR)
            acts[n++] = ACT_FAV;
        acts[n++] = ACT_PROPS;
    } else {
        if (!fm_in_trash()) {
            acts[n++] = ACT_NEW_FOLDER;
            acts[n++] = ACT_NEW_FILE;
        }
        acts[n++] = ACT_PASTE;
        acts[n++] = ACT_SELECT_ALL;
        acts[n++] = ACT_VIEW;
        acts[n++] = ACT_SORT;
        acts[n++] = ACT_PROPS;
        if (fm_in_trash())
            acts[n++] = ACT_EMPTY_TRASH;
        if (wallpaper_active())
            acts[n++] = ACT_DEFAULT_WALL;
    }
    return n;
}

static void file_manager_draw_context_menu(void)
{
    uint32_t x = g_file_manager_context_x;
    uint32_t y = g_file_manager_context_y;
    uint32_t w = 180u;
    uint32_t row_h = 36u;
    int acts[12], rows, i;

    rows = file_manager_menu_actions(acts);
    gui_round_rect(x + 3u, y + 5u, w, (uint32_t)rows * row_h, 8u, C_SHADOW);
    gui_box(x, y, w, (uint32_t)rows * row_h, 8u, C_LINE, C_TITLE);
    for (i = 0; i < rows; ++i) {
        uint32_t ry = y + (uint32_t)i * row_h;
        const char *label = "";
        uint32_t color = C_TEXT;
        int bold = 0;
        switch (acts[i]) {
        case ACT_OPEN: label = "Open"; bold = 1; break;
        case ACT_RENAME: label = "Rename"; break;
        case ACT_COPY: label = "Copy"; break;
        case ACT_MOVE: label = "Move to..."; break;
        case ACT_WALLPAPER: label = "Set as wallpaper"; color = C_ACCENT; break;
        case ACT_DELETE:
            label = fm_in_trash() ? "Delete forever" : "Move to Trash";
            color = C_DANGER; break;
        case ACT_RESTORE: label = "Restore"; color = C_ACCENT; break;
        case ACT_SELECT_ALL: label = "Select all"; break;
        case ACT_VIEW: label = g_fm_list ? "Grid view" : "List view"; break;
        case ACT_SORT: label = fm_sort_label(); break;
        case ACT_PROPS: label = "Properties"; break;
        case ACT_FAV:
            label = fm_fav_index(g_file_manager_action_source) >= 0
                        ? "Remove from Favorites" : "Add to Favorites";
            break;
        case ACT_EMPTY_TRASH: label = "Empty Trash"; color = C_DANGER; break;
        case ACT_TERMINAL: label = "Open Terminal Here"; color = C_ACCENT; break;
        case ACT_NEW_FOLDER: label = "New folder"; break;
        case ACT_NEW_FILE: label = "New file"; break;
        case ACT_PASTE: label = "Paste";
            color = g_clip_n ? C_TEXT : C_MUTED; break;
        case ACT_DEFAULT_WALL: label = "Default wallpaper"; color = C_ACCENT; break;
        }
        if (acts[i] == ACT_DELETE || acts[i] == ACT_PASTE || acts[i] == ACT_EMPTY_TRASH)
            gui_fill(x + 8u, ry, w - 16u, 1u, C_LINE);
        gui_text(x + 14u, ry + 10u, label, 158u, bold, color);
    }
}

static char g_prop[4][112];

static uint32_t fm_tab_width(uint32_t content_w)
{
    uint32_t avail = content_w > 90u ? content_w - 58u : 40u;
    uint32_t n = g_tab_n ? (uint32_t)g_tab_n : 1u, w = avail / n;
    return w > 150u ? 150u : (w < 54u ? 54u : w);
}

/* tab index, -2 for the "+" button, -1 for nothing; *close is set when the
 * little x of a tab was hit */
static int fm_tab_at(uint32_t ux, uint32_t uy, uint32_t content_x,
                     uint32_t content_y, uint32_t content_w, int *close)
{
    uint32_t tw = fm_tab_width(content_w), sx = content_x + 14u;
    uint32_t n = g_tab_n ? (uint32_t)g_tab_n : 1u, i;

    *close = 0;
    if (uy < content_y + 9u || uy >= content_y + 51u || ux < sx)
        return -1;
    for (i = 0u; i < n; ++i) {
        uint32_t tx = sx + i * tw;
        if (ux >= tx && ux < tx + tw - 4u) {
            *close = n > 1u && ux >= tx + tw - 26u;
            return (int)i;
        }
    }
    if (n < FM_TABS_MAX && ux >= sx + n * tw && ux < sx + n * tw + 40u)
        return -2;
    return -1;
}

static void fm_draw_tabs(uint32_t content_x, uint32_t content_y,
                         uint32_t content_w)
{
    uint32_t tw = fm_tab_width(content_w), sx = content_x + 14u, i;
    uint32_t n = g_tab_n ? (uint32_t)g_tab_n : 1u, ty = content_y + 10u;

    for (i = 0u; i < n; ++i) {
        uint32_t tx = sx + i * tw;
        int active = (int)i == g_tab_cur;
        int drop = g_drag_state == 2 && g_drag_hover_kind == 3 &&
                   g_drag_hover_id == (int)i;
        const char *path = g_tab_n ? g_tab_path[i] : g_file_manager_path;
        const char *p, *label = path;
        for (p = path; *p; ++p)
            if (*p == '/' && p[1])
                label = p + 1;
        gui_round_rect(tx, ty, tw - 4u, 40u, 6u,
                       active || drop ? C_SELECT : C_FIELD);
        if (active)
            gui_fill(tx + 6u, ty + 38u, tw - 16u, 2u, C_ACCENT);
        if (drop)
            gui_brackets(tx, ty, tw - 4u, 40u, C_ACCENT);
        gui_text(tx + 10u, ty + 4u, label, tw - (n > 1u ? 40u : 22u), 0,
                 active ? C_TEXT : C_MUTED);
        if (n > 1u)
            gui_cross(tx + tw - 20u, ty + 9u, C_MUTED);
    }
    if (n < FM_TABS_MAX) {
        uint32_t px = sx + n * tw;
        gui_round_rect(px, ty, 40u, 40u, 6u, C_FIELD);
        gui_fill(px + 15u, ty + 19u, 10u, 2u, C_MUTED);
        gui_fill(px + 19u, ty + 15u, 2u, 10u, C_MUTED);
    }
}

static void fm_tab_switch(int i)
{
    char path[256];
    if (i < 0 || i >= g_tab_n)
        return;
    g_tab_cur = i;
    strcpy(path, g_tab_path[i]);
    (void)file_manager_navigate(path, 1);
}

static void fm_tab_new(void)
{
    fm_tab_init();
    if (g_tab_n >= FM_TABS_MAX) {
        strcpy(g_file_manager_status, "Too many tabs");
        return;
    }
    strcpy(g_tab_path[g_tab_n], g_file_manager_path);
    g_tab_cur = g_tab_n++;
    strcpy(g_file_manager_status, "New tab");
}

static void fm_tab_close(int i)
{
    int k;
    fm_tab_init();
    if (g_tab_n <= 1 || i < 0 || i >= g_tab_n)
        return;
    for (k = i; k + 1 < g_tab_n; ++k)
        strcpy(g_tab_path[k], g_tab_path[k + 1]);
    --g_tab_n;
    if (g_tab_cur > i) {
        --g_tab_cur;
    } else if (g_tab_cur == i) {
        if (g_tab_cur >= g_tab_n)
            g_tab_cur = g_tab_n - 1;
        fm_tab_switch(g_tab_cur);
    }
}

static int fm_tab_click(int click_x, int click_y, uint32_t content_x,
                        uint32_t content_y, uint32_t content_w)
{
    int close, t = fm_tab_at((uint32_t)click_x, (uint32_t)click_y, content_x,
                             content_y, content_w, &close);
    if (t == -1)
        return 0;
    if (t == -2)
        fm_tab_new();
    else if (close)
        fm_tab_close(t);
    else if (t != g_tab_cur)
        fm_tab_switch(t);
    return 1;
}

static void file_manager_dialog_layout(uint32_t *x, uint32_t *y,
                                       uint32_t *w, uint32_t *h)
{
    uint32_t fx, fy, fw, fh;
    file_manager_layout(&fx, &fy, &fw, &fh);
    *w = 380u;
    *h = 190u;
    *x = fw > *w ? fx + (fw - *w) / 2u : fx;
    *y = fh > *h ? fy + (fh - *h) / 2u : fy;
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
                   g_file_manager_create_kind == 5 ? "Delete item?" :
                   g_file_manager_create_kind == 7 ? "Empty Trash?" :
                   g_file_manager_create_kind == 8 ? "Properties" : "Go to folder";
    gui_text(x + 20u, y + 16u, dialog_title, w - 40u, 1, C_TEXT);

    if (g_file_manager_create_kind == 8) {
        uint32_t k;
        for (k = 0u; k < 4u; ++k)
            gui_text(x + 20u, y + 48u + k * 24u, g_prop[k], w - 40u, 0,
                     k == 0u ? C_TEXT : C_MUTED);
        button_label = "Close";
    } else if (g_file_manager_create_kind == 7) {
        gui_text(x + 20u, y + 62u, "Everything in the Trash goes away.", w - 40u, 0, C_TEXT);
        gui_text(x + 20u, y + 88u, "This cannot be undone.", w - 40u, 0, C_MUTED);
        button_label = "Empty";
    } else if (g_file_manager_create_kind == 5) {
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
                   (g_file_manager_create_kind == 5 || g_file_manager_create_kind == 7) ? C_DANGER : C_ACCENT);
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
    if (path_length + g_file_manager_create_length + 2u >= sizeof(full_path) ||
        app_file_join(g_file_manager_path, g_file_manager_create_name,
                      full_path, sizeof(full_path)) < 0) {
        strcpy(g_file_manager_create_error, "Name too long");
        return -1;
    }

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
    return app_file_join(parent, name, output, output_size);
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
            count = fs_readdir_from(current, 0u, g_copy_entries[0], 1, 0);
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
    {
        uint32_t skip = 0u;
        int more = 1;
        while (more) {
            count = fs_readdir_from(from, skip, g_copy_entries[depth],
                                    FS_DIRENT_MAX, &more);
            if (count < 0)
                return -1;
            if (!count)
                break;
            skip += (uint32_t)count;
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
        }
    }
    return 0;
}

/* name, name_copy, name_copy2 ... keeping the extension of files */
static int file_manager_free_name_in(const char *dir, const char *name,
                                     int is_dir, char *path, uint32_t path_size)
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
        if (file_manager_make_child_path(dir, candidate, path, path_size) < 0)
            return -1;
        if (fs_stat(path, &stat) < 0)
            return 0;
    }
    return -1;
}

static int file_manager_free_name(const char *name, int is_dir,
                                  char *path, uint32_t path_size)
{
    return file_manager_free_name_in(g_file_manager_path, name, is_dir, path,
                                     path_size);
}

static int file_manager_is_protected(const char *path);
static const char *fm_zip_paste_out(const char *zf, const char *zi, const char *name);

/* one pasted item: NULL when it worked, else the reason it did not */
static const char *fm_paste_one(const char *src, int cut)
{
    char destination[256];
    const char *name = src;
    fs_stat_t stat;
    uint32_t i, length = (uint32_t)strlen(src), plen;

    for (i = 0; i < length; ++i)
        if (src[i] == '/')
            name = src + i + 1u;
    if (g_zip_mode)
        return "Archive is read only";
    {
        char zf[256], zi[256];
        if (fm_zip_resolve(src, zf, zi) && zi[0])
            return fm_zip_paste_out(zf, zi, name);
    }
    for (i = 0; i < length && g_file_manager_path[i] == src[i]; ++i)
        ;
    if (fs_stat(src, &stat) < 0)
        return "Item no longer exists";
    if (i == length && (g_file_manager_path[i] == '/' ||
                        g_file_manager_path[i] == '\0'))
        return "Cannot paste a folder into itself";
    plen = (uint32_t)(name - src);
    if (plen > 1u)
        --plen;
    if (cut && plen == (uint32_t)strlen(g_file_manager_path) &&
        memcmp(src, g_file_manager_path, plen) == 0)
        return "Already in this folder";
    if (cut && file_manager_is_protected(src))
        return "System folder is protected";
    if (file_manager_free_name(name, (stat.st_mode & S_IFMT) == S_IFDIR,
                               destination, sizeof(destination)) < 0)
        return "Could not choose a name";
    if (cut) {
        if (fs_rename(src, destination) < 0)
            return "Move not allowed";
        fm_undo_add(src, destination);
        return NULL;
    }
    if (file_manager_copy_tree(src, destination, 0) < 0) {
        (void)file_manager_remove_tree(destination);
        return "Paste failed: no space left";
    }
    fm_undo_add(destination, NULL);
    return NULL;
}

static void file_manager_paste(void)
{
    const char *last = NULL;
    char info[48];
    int k, ok = 0;

    if (!g_clip_n)
        return;
    fm_undo_begin(g_clip_cut ? 1 : 2);
    for (k = 0; k < g_clip_n; ++k) {
        const char *message = fm_paste_one(g_clip[k], g_clip_cut);
        if (message)
            last = message;
        else
            ++ok;
    }
    if (g_clip_cut && ok) {
        g_clip_n = 0;
        g_file_manager_clipboard[0] = '\0';
    }
    file_manager_refresh();
    if (last && !ok) {
        strcpy(g_file_manager_status, last);
    } else if (last) {
        gui_format_uint((uint32_t)ok, " pasted, some failed", info);
        strcpy(g_file_manager_status, info);
    } else if (ok > 1) {
        gui_format_uint((uint32_t)ok, g_clip_cut ? " items moved" : " items pasted", info);
        strcpy(g_file_manager_status, info);
    } else {
        strcpy(g_file_manager_status,
               !disk_fs_is_ready() ? "Pasted (RAM only)" :
               fs_disk_save_ok() ? "Pasted" : "Disk save failed");
    }
}

static int file_manager_is_protected(const char *path)
{
    static const char *dirs[] = { NEBULA_SYSTEM_DIRS, "/bin", FM_TRASH };
    uint32_t i;
    for (i = 0; i < sizeof(dirs) / sizeof(dirs[0]); ++i)
        if (strcmp(path, dirs[i]) == 0)
            return 1;
    return 0;
}


static int fm_in_trash(void)
{
    uint32_t n = (uint32_t)strlen(FM_TRASH);
    return strncmp(g_file_manager_path, FM_TRASH, n) == 0 &&
           (g_file_manager_path[n] == '\0' || g_file_manager_path[n] == '/');
}

/* the items an operation acts on: the marked ones when `primary` is one of
 * them (or there is no primary), else just `primary`, else the keyboard
 * selection */
static void fm_collect(const char *primary)
{
    int i;

    g_ops_n = 0;
    if (g_sel_count > 0) {
        int use = primary == NULL;
        for (i = 0; !use && i < g_file_manager_entry_count; ++i)
            if (g_sel[i] && strcmp(g_file_manager_entries[i].name, primary) == 0)
                use = 1;
        if (use) {
            for (i = 0; i < g_file_manager_entry_count && g_ops_n < FM_OPS_MAX; ++i)
                if (g_sel[i] && !file_manager_is_dots(g_file_manager_entries[i].name))
                    strcpy(g_ops_name[g_ops_n++], g_file_manager_entries[i].name);
            if (g_ops_n >= FM_OPS_MAX && g_sel_count > g_ops_n)
                strcpy(g_file_manager_status, "Only the first 1024 selected items");
            return;
        }
    }
    if (primary) {
        strcpy(g_ops_name[g_ops_n++], primary);
    } else if (g_file_manager_selected >= 0 &&
               g_file_manager_selected < g_file_manager_visible_count) {
        const char *name = g_file_manager_entries[
            g_file_manager_visible[g_file_manager_selected]].name;
        if (!file_manager_is_dots(name))
            strcpy(g_ops_name[g_ops_n++], name);
    }
}

static void fm_status_count(uint32_t n, const char *suffix)
{
    char info[48];
    gui_format_uint(n, suffix, info);
    strcpy(g_file_manager_status, info);
}

static void fm_clip_set(const char *primary, int cut)
{
    int k;

    fm_collect(primary);
    if (g_zip_mode)
        cut = 0;
    g_clip_n = 0;
    for (k = 0; k < g_ops_n; ++k)
        if (file_manager_make_child_path(g_file_manager_path, g_ops_name[k],
                g_clip[g_clip_n], sizeof(g_clip[0])) == 0)
            ++g_clip_n;
    g_clip_cut = cut;
    strcpy(g_file_manager_clipboard, g_clip_n ? g_clip[0] : "");
    if (!g_clip_n)
        strcpy(g_file_manager_status, "Nothing selected");
    else if (g_clip_n == 1)
        strcpy(g_file_manager_status, cut ? "Cut" : "Copied");
    else
        fm_status_count((uint32_t)g_clip_n, cut ? " items cut" : " items copied");
}

/* move the items to `dir` under a free name */
static int fm_move_items(const char *dir, const char *primary, int *failed)
{
    char from[256], to[256];
    fs_stat_t stat;
    int k, ok = 0;

    fm_collect(primary);
    *failed = 0;
    fm_undo_begin(1);
    for (k = 0; k < g_ops_n; ++k) {
        if (file_manager_make_child_path(g_file_manager_path, g_ops_name[k],
                from, sizeof(from)) < 0 || file_manager_is_protected(from) ||
            fs_stat(from, &stat) < 0 ||
            file_manager_free_name_in(dir, fm_base(g_ops_name[k]),
                (stat.st_mode & S_IFMT) == S_IFDIR, to, sizeof(to)) < 0 ||
            fs_rename(from, to) < 0)
            ++*failed;
        else {
            ++ok;
            fm_undo_add(from, to);
        }
    }
    return ok;
}

static void fm_trash_items(const char *primary)
{
    fs_stat_t stat;
    int failed, ok;

    if (g_zip_mode) {
        strcpy(g_file_manager_status, "Archive is read only");
        return;
    }
    if (fs_stat(FM_TRASH, &stat) < 0)
        (void)fs_mkdir(FM_TRASH);
    ok = fm_move_items(FM_TRASH, primary, &failed);
    file_manager_refresh();
    if (!ok && !failed)
        strcpy(g_file_manager_status, "Nothing selected");
    else if (!ok)
        strcpy(g_file_manager_status, "Cannot move to Trash");
    else if (failed)
        fm_status_count((uint32_t)ok, " moved to Trash, some failed");
    else if (ok == 1)
        strcpy(g_file_manager_status, "Moved to Trash");
    else
        fm_status_count((uint32_t)ok, " items moved to Trash");
    if (ok > 0)
        desktop_notify("files", "Files", g_file_manager_status);
}

static void fm_restore_items(const char *primary)
{
    int failed, ok = fm_move_items(NEBULA_HOME_DIR, primary, &failed);
    file_manager_refresh();
    if (!ok)
        strcpy(g_file_manager_status, failed ? "Cannot restore" : "Nothing selected");
    else
        fm_status_count((uint32_t)ok, ok == 1 ? " item restored to /home"
                                              : " items restored to /home");
}

static int fm_empty_trash(void)
{
    char path[256];
    int count, i;

    for (;;) {
        int more = 0;
        count = fs_readdir_from(FM_TRASH, 0u, g_copy_entries[1], FS_DIRENT_MAX, &more);
        if (count <= 0)
            break;
        for (i = 0; i < count; ++i) {
            if (file_manager_is_dots(g_copy_entries[1][i].name))
                continue;
            if (file_manager_make_child_path(FM_TRASH, g_copy_entries[1][i].name,
                                             path, sizeof(path)) < 0 ||
                file_manager_remove_tree(path) < 0)
                return -1;
        }
        if (!more)
            break;
    }
    return 0;
}

static void fm_select_all(void)
{
    int i;
    fm_clear_marks();
    for (i = 0; i < g_file_manager_visible_count; ++i) {
        int e = g_file_manager_visible[i];
        if (!file_manager_is_dots(g_file_manager_entries[e].name)) {
            g_sel[e] = 1;
            ++g_sel_count;
        }
    }
    g_file_manager_selected = -1;
    if (g_sel_count)
        fm_status_count((uint32_t)g_sel_count, g_sel_count == 1 ? " item selected" : " items selected");
}

static void fm_fmt_size(uint32_t bytes, char *out)
{
    if (bytes >= 1073741824u)
        gui_format_uint(bytes / 1073741824u, " GB", out);
    else if (bytes >= 1048576u)
        gui_format_uint(bytes / 1048576u, " MB", out);
    else if (bytes >= 1024u)
        gui_format_uint(bytes / 1024u, " KB", out);
    else
        gui_format_uint(bytes, " B", out);
}

static char g_pq[96][256];

static void fm_dir_stats(const char *root, uint32_t *files, uint32_t *dirs,
                         uint32_t *bytes, int *truncated)
{
    int head = 0, tail = 1, n, j;

    strcpy(g_pq[0], root);
    *files = *dirs = *bytes = 0u;
    *truncated = 0;
    while (head < tail) {
        int cur = head++;
        uint32_t skip = 0u;
        int more = 1;
        while (more) {
        n = fs_readdir_from(g_pq[cur], skip, g_deep_ent, FS_DIRENT_MAX, &more);
        if (n <= 0)
            break;
        skip += (uint32_t)n;
        for (j = 0; j < n; ++j) {
            fs_dirent_t *e = &g_deep_ent[j];
            if (file_manager_is_dots(e->name))
                continue;
            if (e->type == FS_TYPE_DIR) {
                ++*dirs;
                if (tail < 96 && file_manager_make_child_path(g_pq[cur],
                        e->name, g_pq[tail], sizeof(g_pq[0])) == 0)
                    ++tail;
                else
                    *truncated = 1;
            } else {
                ++*files;
                *bytes += e->size;
            }
        }
        }
    }
}

static void fm_prop_line(int k, const char *label, const char *value)
{
    uint32_t n = 0, i;
    for (i = 0; label[i] && n < sizeof(g_prop[0]) - 1u; ++i)
        g_prop[k][n++] = label[i];
    for (i = 0; value[i] && n < sizeof(g_prop[0]) - 1u; ++i)
        g_prop[k][n++] = value[i];
    g_prop[k][n] = '\0';
}

/* the Properties dialog for the context target, or the current folder */
static void fm_properties(void)
{
    char path[256], text[64], a[24], b[24], c[24];
    const char *name, *p;
    int is_dir, has = g_file_manager_context_has_target;
    uint32_t size = 0;

    if (has) {
        strcpy(path, g_file_manager_action_source);
        name = g_file_manager_context_target.name;
        is_dir = g_file_manager_context_target.type == FS_TYPE_DIR;
        size = g_file_manager_context_target.size;
    } else {
        strcpy(path, g_file_manager_path);
        name = path;
        for (p = path; *p; ++p)
            if (*p == '/' && p[1])
                name = p + 1;
        is_dir = 1;
    }
    fm_prop_line(0, "Name:  ", name);
    fm_prop_line(1, "Path:  ", path);
    if (is_dir) {
        uint32_t files, dirs, bytes;
        int truncated;
        fm_prop_line(2, "Type:  ", "Folder");
        fm_dir_stats(path, &files, &dirs, &bytes, &truncated);
        gui_format_uint(files, files == 1u ? " file" : " files", a);
        gui_format_uint(dirs, dirs == 1u ? " folder" : " folders", b);
        fm_fmt_size(bytes, c);
        strcpy(text, a);
        strcat(text, ", ");
        strcat(text, b);
        strcat(text, ", ");
        strcat(text, c);
        if (truncated)
            strcat(text, "+");
        fm_prop_line(3, "Holds: ", text);
    } else {
        const char *ext = fm_ext_of(name);
        char kind[40];
        strcpy(kind, ext[0] ? ext : "file");
        strcat(kind, ext[0] ? " file" : "");
        fm_prop_line(2, "Type:  ", kind);
        fm_fmt_size(size, a);
        gui_format_uint(size, " bytes", b);
        strcpy(text, a);
        strcat(text, "  (");
        strcat(text, b);
        strcat(text, ")");
        fm_prop_line(3, "Size:  ", text);
    }
    g_file_manager_create_error[0] = '\0';
    g_file_manager_create_kind = 8;
}

static const char *fm_sort_label(void)
{
    static const char *const labels[6] = {
        "Sort: Name A-Z", "Sort: Name Z-A", "Sort: Size small",
        "Sort: Size big", "Sort: Type A-Z", "Sort: Type Z-A"
    };
    return labels[(g_sort_mode * 2 + g_sort_desc) % 6];
}

static void fm_sort_cycle(void)
{
    int state = (g_sort_mode * 2 + g_sort_desc + 1) % 6;
    g_sort_mode = state / 2;
    g_sort_desc = state % 2;
    file_manager_refresh();
    strcpy(g_file_manager_status, fm_sort_label() + 6);
}

static void fm_fav_toggle_target(void)
{
    int r;
    if (!g_file_manager_context_has_target ||
        g_file_manager_context_target.type != FS_TYPE_DIR)
        return;
    r = fm_fav_toggle(g_file_manager_action_source);
    strcpy(g_file_manager_status, r > 0 ? "Added to Favorites" :
                                  r == 0 ? "Removed from Favorites" :
                                           "Favorites are full");
}

static void fm_undo(void)
{
    int k, ok = 0, bad = 0;

    if (!g_undo_n) {
        strcpy(g_file_manager_status, "Nothing to undo");
        return;
    }
    for (k = g_undo_n - 1; k >= 0; --k) {
        fs_stat_t st;
        if (g_undo_kind == 2) {
            if (file_manager_remove_tree(g_undo_a[k]) == 0) ++ok; else ++bad;
        } else if (fs_stat(g_undo_a[k], &st) == 0 ||
                   fs_rename(g_undo_b[k], g_undo_a[k]) < 0) {
            ++bad;
        } else {
            ++ok;
        }
    }
    g_undo_n = 0;
    file_manager_refresh();
    if (!ok)
        strcpy(g_file_manager_status, "Cannot undo");
    else if (bad)
        fm_status_count((uint32_t)ok, " undone, some failed");
    else
        fm_status_count((uint32_t)ok, ok == 1 ? " item undone" : " items undone");
}

static void fm_begin_rename(void)
{
    fs_dirent_t *entry;

    if (g_zip_mode) {
        strcpy(g_file_manager_status, "Archive is read only");
        return;
    }
    if (g_file_manager_selected < 0 ||
        g_file_manager_selected >= g_file_manager_visible_count)
        return;
    entry = &g_file_manager_entries[
        g_file_manager_visible[g_file_manager_selected]];
    if (file_manager_is_dots(entry->name))
        return;
    if (fm_base(entry->name) != entry->name) {
        strcpy(g_file_manager_status, "Open the folder first");
        return;
    }
    if (file_manager_make_child_path(g_file_manager_path, entry->name,
            g_file_manager_action_source,
            sizeof(g_file_manager_action_source)) < 0)
        return;
    g_file_manager_context_target = *entry;
    strcpy(g_file_manager_create_name, entry->name);
    g_file_manager_create_length = (uint32_t)strlen(entry->name);
    g_file_manager_create_error[0] = '\0';
    g_file_manager_create_kind = 3;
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

    if (kind == 8) {
        g_file_manager_create_kind = 0;
        return 0;
    }

    if (kind == 7) {
        if (fm_empty_trash() < 0) {
            strcpy(g_file_manager_create_error, "Could not empty Trash");
            return -1;
        }
        file_manager_refresh();
        strcpy(g_file_manager_status, "Trash emptied");
        desktop_notify("files", "Trash", "Trash emptied");
        g_file_manager_create_kind = 0;
        g_file_manager_create_error[0] = '\0';
        file_manager_set_storage_status();
        return 0;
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
        fm_undo_begin(1);
        fm_undo_add(g_file_manager_action_source, destination);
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
        fm_undo_begin(1);
        fm_undo_add(g_file_manager_action_source, destination);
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

/* a picture thumbnail with rounded corners; only the rows inside the strip
 * being drawn are touched */
static void gui_thumb(uint32_t x, uint32_t y, const uint32_t *px)
{
    uint32_t tx, ty, tw, th, j0 = 0u, j1 = THUMB_H, i, j;

    if (framebuffer_target_rect(&tx, &ty, &tw, &th)) {
        if (y >= ty + th || y + THUMB_H <= ty)
            return;
        if (ty > y)
            j0 = ty - y;
        if (y + THUMB_H > ty + th)
            j1 = ty + th - y;
    }
    for (j = j0; j < j1; ++j) {
        uint32_t cy = j < THUMB_H - 1u - j ? j : THUMB_H - 1u - j;
        for (i = 0u; i < THUMB_W; ++i) {
            uint32_t cx = i < THUMB_W - 1u - i ? i : THUMB_W - 1u - i;
            if (cx + cy < 2u)
                continue;
            if (px[j * THUMB_W + i] & THUMB_CLEAR)
                continue;
            gui_fill(x + i, y + j, 1u, 1u, px[j * THUMB_W + i]);
        }
    }
}

static const uint32_t *file_manager_try_icon(const char *name, uint32_t len)
{
    static const char dir[] = "/system/icons/";
    char path[48];
    uint32_t n = (uint32_t)sizeof(dir) - 1u, i;

    if (!len || len > 12u)
        return NULL;
    memcpy(path, dir, n);
    for (i = 0u; i < len; ++i)
        path[n++] = name[i];
    strcpy(path + n, ".png");
    return thumbnail_lookup_icon(path);
}

/* extension -> icon file name when they differ (python.png for .py ...) */
static const char *file_manager_icon_alias(const char *ext)
{
    static const char *const table[][2] = {
        { "py", "python" }, { "pyw", "python" }, { "kt", "kotlin" },
        { "kts", "kotlin" }, { "mjs", "js" }, { "cjs", "js" },
        { "tsx", "ts" }, { "htm", "html" }, { "scss", "css" },
        { "sass", "css" }, { "less", "css" }, { "cc", "cpp" },
        { "cxx", "cpp" }, { "hh", "hpp" }, { "hxx", "hpp" },
        { "jsonc", "json" }, { "json5", "json" },
        { "rs", "rust" }, { "rb", "ruby" }, { "cs", "csharp" },
        { "yml", "yaml" }, { "jpeg", "jpg" }, { "doc", "docx" },
        { "xls", "xlsx" }, { "ppt", "pptx" }, { "markdown", "md" },
        { "bash", "sh" }, { "zsh", "sh" }, { "tgz", "tar" },
        { "conf", "cfg" }
    };
    uint32_t i;
    for (i = 0u; i < sizeof(table) / sizeof(table[0]); ++i)
        if (strcmp(table[i][0], ext) == 0)
            return table[i][1];
    return NULL;
}

/* /system/icons/<extension>.png (or its alias, else file.png) replaces the
 * drawn document icon when the file exists; NULL means "draw it with code" */
static const uint32_t *file_manager_type_icon(const char *name)
{
    char ext[10];
    const char *dot = NULL, *alias;
    uint32_t i, n = 0u;
    const uint32_t *px;

    for (i = 1u; name[0] && name[i]; ++i)
        if (name[i] == '.')
            dot = name + i + 1u;
    if (dot && dot[0]) {
        for (i = 0u; dot[i] && i < 9u; ++i)
            ext[n++] = dot[i] >= 'A' && dot[i] <= 'Z'
                           ? (char)(dot[i] - 'A' + 'a') : dot[i];
        ext[n] = '\0';
        px = file_manager_try_icon(ext, n);
        if (px)
            return px;
        alias = file_manager_icon_alias(ext);
        if (alias) {
            px = file_manager_try_icon(alias, (uint32_t)strlen(alias));
            if (px)
                return px;
        }
    }
    return thumbnail_lookup_icon("/system/icons/file.png");
}

/* An image with a ready thumbnail is drawn as a picture, any other file as a
 * document icon. `xc` is the horizontal centre of the cell. */
static void file_manager_item_icon(uint32_t xc, uint32_t y, uint32_t behind,
                                   const fs_dirent_t *entry)
{
    const uint32_t *px = NULL;

    if (!g_zip_mode && entry->size && image_is_name(entry->name)) {
        char path[256];
        if (file_manager_make_child_path(g_file_manager_path, entry->name,
                                         path, sizeof(path)) == 0)
            px = thumbnail_lookup(path, entry->size);
    }
    if (px) {
        gui_box(xc - 29u, y - 1u, 58u, 46u, 4u, gui_color(94u, 66u, 158u),
                gui_color(18u, 13u, 30u));
        gui_thumb(xc - 28u, y, px);
    } else {
        const uint32_t *icon = file_manager_type_icon(entry->name);
        if (icon)
            gui_thumb(xc - 28u, y, icon);
        else
            gui_file_icon(xc - 18u, y, behind, entry->name);
    }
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
        file_manager_item_icon(x + w / 2u, line_y, C_SIDEBAR, entry);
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

/* undo is a log of small differences (what was removed, how much came in) */
#define FM_EDU_MAX 2048u
#define FM_EDU_ARENA (512u * 1024u)
typedef struct {
    uint32_t pos, rem_len, ins_len, off, cur;
    uint8_t kind, chain;
} fm_edu_t;
static fm_edu_t g_edu[FM_EDU_MAX];
static char g_edu_arena[FM_EDU_ARENA];
static uint32_t g_edu_n, g_edu_used;
static int g_ed_chain;
/* render caches: text version, highlighter position, big-file window */
static uint32_t g_ed_ver, g_lines_w, g_lines_total, g_len, g_len_ver = 0xFFFFFFFFu;
static int g_lines_valid;
static int g_hl_lang, g_hl_ls = 1;
static uint32_t g_hl_i, g_hl_len;
#define FM_HL_CP_STEP 4096u
static uint32_t g_hl_cp[512], g_hl_cp_n;
static int g_stream;
static uint32_t g_stream_size, g_stream_off, g_stream_len, g_stream_vis;
#define FM_ED_CLIP_MAX (256u * 1024u)

static uint32_t fm_ed_len(void)
{
    if (g_len_ver != g_ed_ver) {
        g_len = (uint32_t)strlen(g_viewer_text);
        g_len_ver = g_ed_ver;
    }
    return g_len;
}

/* the text changed at `pos`: the highlighter goes back to the last line start
 * before it (line starts every few KB are remembered) */
static void fm_ed_changed(uint32_t pos)
{
    ++g_ed_ver;
    if (pos <= g_hl_i) {
        uint32_t k = g_hl_cp_n;
        while (k && g_hl_cp[k - 1u] > pos)
            --k;
        g_hl_cp_n = k;
        g_hl_i = k ? g_hl_cp[k - 1u] : 0u;
        g_hl_ls = 1;
    }
}
static int g_ed_find_on, g_ed_find_miss;
static char g_ed_find[32];
static uint32_t g_ed_find_len;
static int g_ed_bar_mode, g_ed_bar_field;      /* 0 find, 1 replace, 2 go to line */
static char g_ed_rep[32];
static uint32_t g_ed_rep_len, g_ed_goto_max;

extern int kbd_shift_down(void) __attribute__((weak));
#define FM_ED_NONE 0xFFFFFFFFu
static uint32_t g_ed_anchor = FM_ED_NONE;
static int g_ed_mdrag;
static char g_ed_clip[FM_ED_CLIP_MAX];
static uint32_t g_ed_clip_len;
static int g_ed_menu_open;
static uint32_t g_ed_menu_x, g_ed_menu_y;
static const char *const g_ed_menu_label[4] = {"Cut", "Copy", "Paste", "Select all"};
static const char *const g_ed_menu_hint[4] = {"Ctrl+X", "Ctrl+C", "Ctrl+V", "Ctrl+L"};
static const char g_ed_menu_key[4] = {0x18, 0x03, 0x16, 0x0C};

static int fm_shift(void)
{
    return kbd_shift_down && kbd_shift_down();
}

/* the selected range [s, e), or 0 when nothing is selected */
static int fm_ed_sel(uint32_t *s, uint32_t *e)
{
    uint32_t length = (uint32_t)fm_ed_len();
    uint32_t a = g_ed_anchor, c = g_viewer_cursor;
    if (a == FM_ED_NONE || a == c || a > length)
        return 0;
    *s = a < c ? a : c;
    *e = a < c ? c : a;
    return 1;
}

/* pixel width of the characters [from, to) as drawn */
static uint32_t fm_ed_span(uint32_t from, uint32_t to)
{
    uint32_t i, used = 0u;
    for (i = from; i < to && g_viewer_text[i]; ++i) {
        char ch = g_viewer_text[i];
        if (ch == '\r' || ch == '\n')
            continue;
        if (ch == '\t')
            ch = ' ';
        if (ch < 32 || ch > 126)
            ch = '?';
        used += ui_regular_width[gui_glyph_index(ch)];
    }
    return used;
}

static int fm_ed_menu_enabled(int i)
{
    uint32_t s, e;
    int has = fm_ed_sel(&s, &e);
    if (i == 0) return g_viewer_editing && has;
    if (i == 1) return has;
    if (i == 2) return g_viewer_editing && g_ed_clip_len;
    return 1;
}

static void fm_ed_reset(void)
{
    g_ed_anchor = FM_ED_NONE;
    g_ed_mdrag = 0;
    g_ed_menu_open = 0;
    g_edu_n = g_edu_used = 0u;
    g_ed_chain = 0;
    g_lines_valid = 0;
    g_ed_find_on = 0;
    g_ed_bar_mode = g_ed_bar_field = 0;
    g_ed_find_miss = 0;
    g_ed_find_len = 0u;
    g_ed_find[0] = '\0';
    fm_ed_changed(0u);
}

/* walks the text once; returns the index on target_row whose column is
 * closest to target_x, or 0xFFFFFFFF when the text has no such row */
static uint32_t fm_ed_scan(uint32_t max_width, uint32_t target_row,
                           uint32_t target_x)
{
    uint32_t i, row = 0u, used = 0u, best = 0xFFFFFFFFu, bd = 0xFFFFFFFFu;
    for (i = 0u;; ++i) {
        char ch = g_viewer_text[i];
        uint32_t advance, d;
        if (row == target_row) {
            d = used > target_x ? used - target_x : target_x - used;
            if (d < bd) {
                bd = d;
                best = i;
            }
        } else if (row > target_row) {
            break;
        }
        if (!ch)
            break;
        if (ch == '\r')
            continue;
        if (ch == '\n') {
            ++row;
            used = 0u;
            continue;
        }
        if (ch == '\t')
            ch = ' ';
        if (ch < 32 || ch > 126)
            ch = '?';
        advance = ui_regular_width[gui_glyph_index(ch)];
        if (used && used + advance > max_width) {
            ++row;
            used = 0u;
        }
        used += advance;
    }
    return best;
}

static uint32_t file_manager_viewer_hit_test(uint32_t px, uint32_t py,
                                             uint32_t x, uint32_t y, uint32_t w)
{
    uint32_t target_row, target_x, r;
    if (py < y + 50u)
        target_row = g_viewer_scroll;
    else
        target_row = (py - (y + 50u)) / 18u + g_viewer_scroll;
    target_x = px > x + 52u ? px - (x + 52u) : 0u;
    r = fm_ed_scan(w - 70u, target_row, target_x);
    return r == 0xFFFFFFFFu ? (uint32_t)fm_ed_len() : r;
}

/* ---- files bigger than the editor buffer: a read-only window that
 * slides over the file on disk ---- */
#define FM_STREAM_WIN (FILE_MANAGER_CONTENT_MAX / 2u)

/* load the window that starts at the first line start at or after `off` */
static int fm_stream_load(uint32_t off)
{
    int fd, n;
    uint32_t got, skip = 0u, len, i;

    if (off >= g_stream_size)
        off = g_stream_size > FM_STREAM_WIN ? g_stream_size - FM_STREAM_WIN : 0u;
    fd = fs_open(g_viewer_path);
    if (fd < 1)
        return -1;
    if (off && fs_seek(fd, off) < 0) {
        (void)fs_close(fd);
        return -1;
    }
    n = fs_read(fd, g_viewer_text, (int)FM_STREAM_WIN);
    (void)fs_close(fd);
    if (n <= 0)
        return -1;
    got = (uint32_t)n;
    if (off) {
        for (i = 0u; i < got && i < 65536u && g_viewer_text[i] != '\n'; ++i)
            ;
        if (i < got && g_viewer_text[i] == '\n')
            skip = i + 1u;
    }
    len = got - skip;
    if (skip)
        memmove(g_viewer_text, g_viewer_text + skip, len);
    if (off + got < g_stream_size) {
        uint32_t k = len;
        while (k && g_viewer_text[k - 1u] != '\n')
            --k;
        if (k)
            len = k;
    }
    for (i = 0u; i < len; ++i)
        if (g_viewer_text[i] == '\0')
            g_viewer_text[i] = '?';
    g_viewer_text[len] = '\0';
    g_stream_off = off + skip;
    g_stream_len = len;
    g_ed_anchor = FM_ED_NONE;
    g_lines_valid = 0;
    fm_ed_changed(0u);
    return 0;
}

/* put the window around absolute file offset `abs` and show that line first */
static void fm_stream_center(uint32_t abs)
{
    uint32_t x, y, w, h, idx, row, col;
    uint32_t start = abs > FM_STREAM_WIN / 4u ? abs - FM_STREAM_WIN / 4u : 0u;

    if (fm_stream_load(start) < 0)
        return;
    idx = abs >= g_stream_off ? abs - g_stream_off : 0u;
    if (idx > g_stream_len)
        idx = g_stream_len;
    while (idx && g_viewer_text[idx - 1u] != '\n')
        --idx;
    file_manager_viewer_layout(&x, &y, &w, &h);
    file_manager_viewer_cursor_position(idx, w - 70u, &row, &col);
    g_viewer_cursor = idx;
    g_viewer_scroll = row;
}

/* slide the window when the view gets close to either end of it */
static void fm_stream_check(void)
{
    uint32_t x, y, w, h, rows, idx;
    if (!g_stream)
        return;
    file_manager_viewer_layout(&x, &y, &w, &h);
    rows = (h - 80u) / 18u;
    idx = g_stream_vis;
    if (idx > g_stream_len)
        idx = g_stream_len;
    while (idx && g_viewer_text[idx - 1u] != '\n')
        --idx;
    if (g_viewer_lines > rows && g_viewer_scroll + rows + 6u >= g_viewer_lines &&
        g_stream_off + g_stream_len < g_stream_size)
        fm_stream_center(g_stream_off + idx);
    else if (g_viewer_scroll < 4u && g_stream_off > 0u)
        fm_stream_center(g_stream_off + idx);
}

/* Ctrl+G inside a big file: look through the file on disk, wrap around once */
static void fm_stream_find(int skip)
{
    static char chunk[65536];
    uint32_t start = g_stream_off + g_viewer_cursor + (skip ? 1u : 0u);
    uint32_t pos = start, step = 65536u - g_ed_find_len, limit = g_stream_size;
    int fd, wrapped = 0;

    g_ed_find_miss = 0;
    if (!g_ed_find_len)
        return;
    fd = fs_open(g_viewer_path);
    if (fd < 1)
        return;
    if (pos >= limit) {
        pos = 0u;
        wrapped = 1;
    }
    for (;;) {
        int n;
        uint32_t k, j;
        if (wrapped && pos >= start + g_ed_find_len)
            break;
        if (fs_seek(fd, pos) < 0)
            break;
        n = fs_read(fd, chunk, (int)sizeof(chunk));
        if (n <= 0)
            break;
        for (k = 0u; k + g_ed_find_len <= (uint32_t)n; ++k) {
            for (j = 0u; j < g_ed_find_len; ++j)
                if (file_manager_lower_ascii(chunk[k + j]) !=
                    file_manager_lower_ascii(g_ed_find[j]))
                    break;
            if (j == g_ed_find_len) {
                uint32_t hit = pos + k;
                (void)fs_close(fd);
                if (hit >= g_stream_off && hit + g_ed_find_len <= g_stream_off + g_stream_len) {
                    g_viewer_cursor = hit - g_stream_off;
                } else {
                    fm_stream_center(hit);
                    g_viewer_cursor = hit >= g_stream_off ? hit - g_stream_off : 0u;
                }
                g_ed_anchor = FM_ED_NONE;
                return;
            }
        }
        pos += step;
        if (pos >= limit) {
            if (wrapped)
                break;
            wrapped = 1;
            pos = 0u;
        }
    }
    (void)fs_close(fd);
    g_ed_find_miss = 1;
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
    fm_stream_check();
}

/* ---- small syntax highlighter: one pass, one class byte per character ---- */
enum { HC_TEXT, HC_KEY, HC_STR, HC_NUM, HC_COM, HC_PRE };
static uint8_t g_ed_cls[FILE_MANAGER_CONTENT_MAX];

static const char *const g_hl_clike[] = {
    "auto", "break", "case", "char", "class", "const", "continue", "default",
    "do", "double", "else", "enum", "extern", "false", "float", "for", "goto",
    "if", "inline", "int", "long", "namespace", "new", "null", "nullptr",
    "private", "protected", "public", "register", "return", "short", "signed",
    "sizeof", "static", "struct", "switch", "this", "template", "true",
    "typedef", "union", "unsigned", "using", "var", "let", "void", "volatile",
    "while", "import", "export", "from", "function", "async", "await",
    "interface", "type", "package", "fun", "val", "fn", "impl", "pub", "mut",
    "use", "mod", "match", "yield", "throw", "try", "catch", "finally",
    "final", "abstract", "override", "extends", "implements", "bool", "string",
    "uint8_t", "uint16_t", "uint32_t", "size_t", "NULL", "undefined", "func",
    "defer", "go", "range", "map", "chan", "select", "package", "init", 0
};
static const char *const g_hl_hash[] = {
    "def", "class", "import", "from", "as", "if", "elif", "else", "for",
    "while", "in", "not", "and", "or", "is", "return", "pass", "break",
    "continue", "try", "except", "finally", "with", "lambda", "None", "True",
    "False", "yield", "raise", "global", "del", "assert", "then", "fi", "do",
    "done", "esac", "case", "function", "echo", "export", "local", "end",
    "begin", "unless", "puts", "require", 0
};
static const char *const g_hl_json[] = {"true", "false", "null", 0};

/* 0 none, 1 c-like, 2 hash comments, 3 json, 4 css, 5 c with # directives,
 * 6 html/xml, 7 markdown */
static int fm_ed_lang(const char *name)
{
    static const struct { const char *ext; int lang; } map[] = {
        {"c", 5}, {"h", 5}, {"cpp", 5}, {"hpp", 5}, {"cc", 5}, {"cxx", 5},
        {"hh", 5}, {"java", 1}, {"js", 1}, {"mjs", 1}, {"cjs", 1}, {"ts", 1},
        {"jsx", 1}, {"tsx", 1}, {"kt", 1}, {"dart", 1}, {"swift", 1},
        {"go", 1}, {"rs", 1}, {"cs", 1}, {"php", 1}, {"vue", 1},
        {"py", 2}, {"sh", 2}, {"rb", 2}, {"yml", 2}, {"yaml", 2},
        {"toml", 2}, {"cfg", 2}, {"conf", 2}, {"mk", 2},
        {"json", 3}, {"jsonc", 3}, {"json5", 3},
        {"css", 4}, {"scss", 4}, {"less", 4},
        {"html", 6}, {"htm", 6}, {"xhtml", 6}, {"xml", 6}, {"svg", 6},
        {"xaml", 6}, {"plist", 6}, {"md", 7}, {"markdown", 7}, {"mdx", 7},
        {0, 0}
    };
    const char *ext = fm_ext_of(name);
    int i;
    for (i = 0; map[i].ext; ++i) {
        const char *a = map[i].ext, *b = ext;
        while (*a && *b && file_manager_lower_ascii(*b) == *a)
            ++a, ++b;
        if (!*a && !*b)
            return map[i].lang;
    }
    return 0;
}

static int fm_hl_ident(char c, int first)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
           (!first && c >= '0' && c <= '9');
}

static int fm_hl_keyword(const char *const *list, const char *word, uint32_t n)
{
    uint32_t i, k;
    if (n < 2u || n > 10u)
        return 0;
    for (i = 0u; list[i]; ++i) {
        for (k = 0u; k < n && list[i][k] == word[k]; ++k)
            ;
        if (k == n && !list[i][n])
            return 1;
    }
    return 0;
}


static int fm_hl_tagch(char c)
{
    return fm_hl_ident(c, 0) || c == '-' || c == ':' || c == '.';
}

/* html: one construct starting at t[i] ('<' or '&'); returns where it ends */
static uint32_t fm_hl_html(const char *t, uint32_t i, uint32_t len)
{
    uint32_t j;
    if (t[i] == '&') {
        for (j = i + 1u; j < len && j < i + 10u && (fm_hl_ident(t[j], 0) || t[j] == '#'); ++j)
            ;
        if (j < len && t[j] == ';' && j > i + 1u) {
            ++j;
            memset(g_ed_cls + i, HC_PRE, j - i);
            return j;
        }
        return i + 1u;
    }
    if (t[i + 1u] == '!' && t[i + 2u] == '-' && t[i + 3u] == '-') {
        j = i + 4u;
        while (j < len && !(t[j] == '-' && t[j + 1u] == '-' && t[j + 2u] == '>'))
            ++j;
        j = j < len ? j + 3u : len;
        memset(g_ed_cls + i, HC_COM, j - i);
        return j;
    }
    if (t[i + 1u] == '!' || t[i + 1u] == '?') {
        for (j = i; j < len && t[j] != '>'; ++j)
            ;
        if (j < len)
            ++j;
        memset(g_ed_cls + i, HC_PRE, j - i);
        return j;
    }
    if (fm_hl_ident(t[i + 1u], 1) || (t[i + 1u] == '/' && fm_hl_ident(t[i + 2u], 1))) {
        j = i + 1u;
        if (t[j] == '/')
            ++j;
        while (j < len && fm_hl_tagch(t[j]))
            ++j;
        memset(g_ed_cls + i, HC_KEY, j - i);
        while (j < len && t[j] != '>') {
            if (t[j] == '"' || t[j] == '\'') {
                uint32_t k = j + 1u;
                while (k < len && t[k] != t[j])
                    ++k;
                if (k < len)
                    ++k;
                memset(g_ed_cls + j, HC_STR, k - j);
                j = k;
            } else if (fm_hl_tagch(t[j])) {
                uint32_t k = j;
                while (k < len && fm_hl_tagch(t[k]))
                    ++k;
                memset(g_ed_cls + j, HC_NUM, k - j);
                j = k;
            } else {
                ++j;
            }
        }
        if (j < len) {
            g_ed_cls[j] = HC_KEY;
            if (j > i && t[j - 1u] == '/')
                g_ed_cls[j - 1u] = HC_KEY;
            ++j;
        }
        return j;
    }
    return i + 1u;
}

/* markdown: one construct starting at t[i]; returns where it ends, or i when
 * nothing special starts here */
static uint32_t fm_hl_md(const char *t, uint32_t i, uint32_t len, int line_start)
{
    uint32_t j, k;
    char c = t[i];
    if (line_start && c == '`' && t[i + 1u] == '`' && t[i + 2u] == '`') {
        j = i;
        for (;;) {                      /* to the closing fence, or the end */
            while (j < len && t[j] != '\n')
                ++j;
            if (j >= len)
                break;
            ++j;
            if (t[j] == '`' && t[j + 1u] == '`' && t[j + 2u] == '`') {
                while (j < len && t[j] != '\n')
                    ++j;
                break;
            }
        }
        memset(g_ed_cls + i, HC_STR, j - i);
        return j;
    }
    if (line_start && c == '#') {
        for (j = i; j < len && t[j] != '\n'; ++j)
            g_ed_cls[j] = HC_KEY;
        return j;
    }
    if (line_start && c == '>') {
        for (j = i; j < len && t[j] != '\n'; ++j)
            g_ed_cls[j] = HC_COM;
        return j;
    }
    if (line_start && (c == '-' || c == '*' || c == '+') && t[i + 1u] == ' ') {
        g_ed_cls[i] = HC_NUM;
        return i + 1u;
    }
    if (line_start && c >= '0' && c <= '9') {
        for (j = i; j < len && t[j] >= '0' && t[j] <= '9'; ++j)
            ;
        if (t[j] == '.' && t[j + 1u] == ' ') {
            memset(g_ed_cls + i, HC_NUM, j + 1u - i);
            return j + 1u;
        }
        return i + 1u;
    }
    if (c == '`') {
        for (j = i + 1u; j < len && t[j] != '`' && t[j] != '\n'; ++j)
            ;
        if (j < len && t[j] == '`') {
            ++j;
            memset(g_ed_cls + i, HC_STR, j - i);
            return j;
        }
        return i + 1u;
    }
    if (c == '*' && t[i + 1u] == '*') {
        for (j = i + 2u; j < len && t[j] != '\n' && !(t[j] == '*' && t[j + 1u] == '*'); ++j)
            ;
        if (j < len && t[j] == '*') {
            j += 2u;
            memset(g_ed_cls + i, HC_NUM, j - i);
            return j;
        }
        return i + 2u;
    }
    if (c == '[') {
        for (j = i + 1u; j < len && t[j] != ']' && t[j] != '\n'; ++j)
            ;
        if (j < len && t[j] == ']') {
            memset(g_ed_cls + i, HC_PRE, j + 1u - i);
            j++;
            if (t[j] == '(') {
                for (k = j; k < len && t[k] != ')' && t[k] != '\n'; ++k)
                    ;
                if (k < len && t[k] == ')') {
                    ++k;
                    memset(g_ed_cls + j, HC_COM, k - j);
                    return k;
                }
            }
            return j;
        }
        return i + 1u;
    }
    return i + 1u;
}

/* tokenises forward from where it stopped last time, up to `limit`; edits
 * only rewind it when they land before that point */
static void fm_ed_highlight_to(uint32_t limit)
{
    const char *t = g_viewer_text;
    int lang = g_hl_lang;
    const char *const *keys = lang == 2 ? g_hl_hash : lang == 3 ? g_hl_json :
                              lang == 4 ? (const char *const *)0 : g_hl_clike;
    uint32_t i = g_hl_i, j, len = g_hl_len, zend;
    int line_start = g_hl_ls;

    if (!lang || i >= len || i >= limit)
        return;
    zend = limit + 4096u;
    if (zend > len + 1u)
        zend = len + 1u;
    memset(g_ed_cls + i, 0, zend - i);
    while (i < len && i < limit) {
        char c = t[i];
        if (c == '\n') {
            line_start = 1;
            ++i;
            if (g_hl_cp_n < 512u &&
                i - (g_hl_cp_n ? g_hl_cp[g_hl_cp_n - 1u] : 0u) >= FM_HL_CP_STEP)
                g_hl_cp[g_hl_cp_n++] = i;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') {
            ++i;
            continue;
        }
        if (lang == 6) {
            i = (c == '<' || c == '&') ? fm_hl_html(t, i, len) : i + 1u;
        } else if (lang == 7) {
            i = fm_hl_md(t, i, len, line_start);
        } else if ((lang == 1 || lang == 5 || lang == 4) && c == '/' && t[i + 1u] == '*') {
            j = i + 2u;
            while (j < len && !(t[j] == '*' && t[j + 1u] == '/'))
                ++j;
            j = j < len ? j + 2u : len;
            memset(g_ed_cls + i, HC_COM, j - i);
            i = j;
        } else if ((lang == 1 || lang == 5) && c == '/' && t[i + 1u] == '/') {
            for (j = i; j < len && t[j] != '\n'; ++j)
                g_ed_cls[j] = HC_COM;
            i = j;
        } else if (lang == 2 && c == '#') {
            for (j = i; j < len && t[j] != '\n'; ++j)
                g_ed_cls[j] = HC_COM;
            i = j;
        } else if (lang == 5 && c == '#' && line_start) {
            for (j = i; j < len && t[j] != '\n'; ++j)
                g_ed_cls[j] = HC_PRE;
            i = j;
        } else if (c == '"' || c == '\'' || (c == '`' && lang == 1)) {
            j = i + 1u;
            while (j < len && t[j] != c && (t[j] != '\n' || c == '`')) {
                if (t[j] == '\\' && j + 1u < len && t[j + 1u] != '\n')
                    ++j;
                ++j;
            }
            if (j < len && t[j] == c)
                ++j;
            memset(g_ed_cls + i, HC_STR, j - i);
            i = j;
        } else if (c >= '0' && c <= '9') {
            for (j = i; j < len && (fm_hl_ident(t[j], 0) || t[j] == '.'); ++j)
                g_ed_cls[j] = HC_NUM;
            i = j;
        } else if (fm_hl_ident(c, 1)) {
            for (j = i; j < len && fm_hl_ident(t[j], 0); ++j)
                ;
            if (keys && fm_hl_keyword(keys, t + i, j - i))
                memset(g_ed_cls + i, HC_KEY, j - i);
            i = j;
        } else {
            ++i;
        }
        line_start = 0;
    }
    g_hl_i = i;
    g_hl_ls = line_start;
}

static uint32_t fm_hl_color(uint8_t cls)
{
    switch (cls) {
    case HC_KEY: return gui_color(199u, 146u, 234u);
    case HC_STR: return gui_color(166u, 209u, 137u);
    case HC_NUM: return gui_color(247u, 170u, 105u);
    case HC_COM: return gui_color(98u, 104u, 128u);
    case HC_PRE: return gui_color(130u, 170u, 255u);
    default: return C_TEXT;
    }
}

/* draws one wrapped row as coloured runs; idx maps buffer chars to the text */
static void fm_ed_draw_runs(uint32_t x, uint32_t y, const char *buf,
                            const uint32_t *idx, uint32_t max_w)
{
    uint32_t k = 0u, px = 0u, len = (uint32_t)strlen(buf);
    char tmp[256];
    if (!len)
        return;
    if (!g_hl_lang) {
        gui_text(x, y, buf, max_w, 0, C_TEXT);
        return;
    }
    fm_ed_highlight_to(idx[len - 1u] + 1u);
    while (k < len && px < max_w) {
        uint8_t cls = g_ed_cls[idx[k]];
        uint32_t j = k, m = 0u;
        while (j < len && g_ed_cls[idx[j]] == cls && m < sizeof(tmp) - 1u)
            tmp[m++] = buf[j++];
        tmp[m] = '\0';
        {
            uint32_t q = 0u;
            while (tmp[q] == ' ')
                ++q;
            if (tmp[q])
                gui_text(x + px, y, tmp, max_w - px, 0, fm_hl_color(cls));
        }
        px += gui_text_width(tmp, 0);
        k = j;
    }
}

static uint32_t fm_ed_line_rows(uint32_t start, uint32_t width, uint32_t *end);
/* where wrapped row `target` starts: text index, logical line, row reached */
static void fm_ed_row_start(uint32_t target, uint32_t width, uint32_t *idx_out,
                            uint32_t *logical_out, uint32_t *row_out)
{
    uint32_t p = 0u, row = 0u, logical = 1u, end, r, i, used = 0u, n = 0u;
    uint32_t start;
    for (;;) {
        r = fm_ed_line_rows(p, width, &end);
        if (row + r > target || !g_viewer_text[end])
            break;
        row += r;
        ++logical;
        p = end + 1u;
    }
    start = p;
    for (i = p;; ++i) {
        char ch = g_viewer_text[i];
        uint32_t adv;
        if (row >= target || !ch || ch == '\n')
            break;
        if (ch == '\r')
            continue;
        if (ch == '\t')
            ch = ' ';
        if (ch < 32 || ch > 126)
            ch = '?';
        adv = ui_regular_width[gui_glyph_index(ch)];
        if ((used && used + adv > width) || n + 1u >= 256u) {
            ++row;
            used = 0u;
            n = 0u;
            start = i;
        }
        used += adv;
        ++n;
    }
    *idx_out = start;
    *logical_out = logical;
    *row_out = row;
}

/* header button geometry, shared by drawing and clicking */
static void fm_ed_btn(uint32_t x, uint32_t w, int which, uint32_t *bx, uint32_t *bw)
{
    uint32_t prim = x + w - 112u, rev = x + w - 182u;
    if (which == 0) { *bx = prim; *bw = 64u; }                       /* Edit / Save */
    else if (which == 1) { *bx = rev; *bw = 64u; }                   /* Revert */
    else { *bw = 58u; *bx = (g_viewer_editing ? rev : prim) - 64u; } /* Find */
}

static void fm_ed_button(uint32_t x, uint32_t y, uint32_t w, int which,
                         const char *label, int primary, int active)
{
    uint32_t bx, bw;
    fm_ed_btn(x, w, which, &bx, &bw);
    if (primary)
        gui_box(bx, y + 7u, bw, 26u, 6u, C_ACCENT, C_ACCENT);
    else
        gui_box(bx, y + 7u, bw, 26u, 6u, active ? C_ACCENT : C_LINE,
                active ? C_SELECT : C_HOVER);
    gui_text_centered(bx, y + 13u, bw, label, 0,
                      primary || active ? C_TEXT : C_MUTED);
}

static void file_manager_draw_viewer(void)
{
    uint32_t x, y, w, h, rows, line = 0u, used = 0u, n = 0u, i;
    uint32_t logical_line = 1u, cursor_line = 1u, cursor_row = 0u, cursor_x = 0u;
    uint32_t track_y, track_h, name_w, text_len = (uint32_t)fm_ed_len();
    int draw_line_number = 1, has_sel;
    uint32_t row_start = 0u, sel_s = 0u, sel_e = 0u;
    int cache_ok, early = 0;
    static char buffer[256];
    static char number[16];
    static uint32_t bidx[256];
    const char *ext;

    file_manager_viewer_layout(&x, &y, &w, &h);
    rows = (h - 80u) / 18u;
    g_hl_lang = fm_ed_lang(g_viewer_name);
    g_hl_len = (uint32_t)fm_ed_len();
    gui_round_rect(x + 4u, y + 8u, w, h, 8u, C_SHADOW);
    gui_box(x, y, w, h, 8u, C_LINE, C_FIELD);

    /* ---- header ---- */
    gui_round_rect(x + 1u, y + 1u, w - 2u, 38u, 7u, C_TITLE);
    gui_fill(x + 1u, y + 24u, w - 2u, 16u, C_TITLE);
    gui_fill(x + 1u, y + 40u, w - 2u, 1u, C_LINE);
    gui_round_rect(x + 16u, y + 15u, 9u, 9u, 4u,
                   g_viewer_dirty ? C_ACCENT :
                   (g_viewer_editing ? gui_color(86u, 170u, 214u) : C_LINE));
    name_w = gui_text_width(g_viewer_name, 1);
    if (name_w > w - 380u)
        name_w = w - 380u;
    gui_text(x + 34u, y + 11u, g_viewer_name, name_w, 1, C_TEXT);
    ext = fm_ext_of(g_viewer_name);
    if (ext[0]) {
        char tag[8];
        uint32_t k, tw;
        for (k = 0u; ext[k] && k < 5u; ++k)
            tag[k] = (ext[k] >= 'a' && ext[k] <= 'z') ? (char)(ext[k] - 32) : ext[k];
        tag[k] = '\0';
        tw = gui_text_width(tag, 0) + 14u;
        gui_round_rect(x + 34u + name_w + 10u, y + 10u, tw, 20u, 5u, C_HOVER);
        gui_text(x + 34u + name_w + 17u, y + 12u, tag, tw, 0, C_MUTED);
    }
    fm_ed_button(x, y, w, 2, "Find", 0, g_ed_find_on);
    if (g_viewer_editing) {
        fm_ed_button(x, y, w, 1, "Revert", 0, 0);
        fm_ed_button(x, y, w, 0, "Save", g_viewer_dirty, 0);
    } else {
        fm_ed_button(x, y, w, 0, "Edit", 0, 0);
    }
    gui_cross(x + w - 28u, y + 15u, C_DANGER);

    /* ---- gutter ---- */
    gui_fill(x + 1u, y + 41u, 44u, h - 71u, C_SIDEBAR);
    gui_fill(x + 45u, y + 41u, 1u, h - 71u, C_LINE);

    /* ---- status bar ---- */
    gui_fill(x + 1u, y + h - 30u, w - 2u, 29u, C_TITLE);
    gui_fill(x + 1u, y + h - 30u, w - 2u, 1u, C_LINE);
    {
        char status[24];
        uint32_t k, ln = 1u, col = 1u, bar;
        static uint32_t lc_ver = 0xFFFFFFFFu, lc_cur, lc_ln, lc_col;
        if (lc_ver == g_ed_ver && lc_cur == g_viewer_cursor) {
            ln = lc_ln;
            col = lc_col;
        } else {
            for (k = 0u; k < g_viewer_cursor && g_viewer_text[k]; ++k) {
                if (g_viewer_text[k] == '\n') {
                    ++ln;
                    col = 1u;
                } else if (g_viewer_text[k] != '\r') {
                    ++col;
                }
            }
            lc_ver = g_ed_ver;
            lc_cur = g_viewer_cursor;
            lc_ln = ln;
            lc_col = col;
        }
        cursor_line = ln;
        gui_round_rect(x + 14u, y + h - 24u, 46u, 18u, 5u,
                       g_viewer_editing ? C_ACCENT : C_HOVER);
        gui_text_centered(x + 14u, y + h - 23u, 46u,
                          g_viewer_editing ? "EDIT" : "VIEW", 0,
                          g_viewer_editing ? C_TEXT : C_MUTED);
        if (!g_stream) {
        gui_text(x + 74u, y + h - 22u, "Ln", 18u, 0, C_MUTED);
        gui_format_uint(ln, "", status);
        gui_text(x + 94u, y + h - 22u, status, 40u, 0, C_TEXT);
        gui_text(x + 138u, y + h - 22u, "Col", 24u, 0, C_MUTED);
        gui_format_uint(col, "", status);
        gui_text(x + 164u, y + h - 22u, status, 40u, 0, C_TEXT);
        }
        {
            char selt[24];
            uint32_t ss, se;
            int hs = fm_ed_sel(&ss, &se);
            if (hs)
                gui_format_uint(se - ss, se - ss == 1u ? " char selected" : " chars selected", selt);
            char big[40], pct[16];
            if (g_stream) {
                uint32_t at = g_stream_off + g_stream_vis;
                gui_format_uint((at >> 8) * 100u / ((g_stream_size >> 8) | 1u),
                                "%", pct);
                strcpy(big, "Large file, read only  ");
                strcat(big, pct);
            }
            gui_text(x + (g_stream ? 74u : 214u), y + h - 22u,
                     hs ? selt : (g_stream ? big : (g_viewer_dirty ? "Unsaved changes" :
                     (g_viewer_truncated ? "Read only" : "Saved"))),
                     w > 520u ? w - 480u : 60u, 0,
                     hs || g_viewer_dirty ? C_ACCENT : C_MUTED);
        }
        if (g_stream)
            text_len = g_stream_size;
        fm_fmt_size(text_len, status);
        gui_text(x + w - 80u, y + h - 22u, status, 70u, 0, C_MUTED);
        bar = (text_len >> 10) * 56u / (FILE_MANAGER_CONTENT_MAX >> 10);
        if (bar > 56u)
            bar = 56u;
        gui_round_rect(x + w - 146u, y + h - 17u, 56u, 5u, 2u, C_FIELD);
        if (bar)
            gui_round_rect(x + w - 146u, y + h - 17u, bar, 5u, 2u,
                           bar > 50u ? C_DANGER : C_ACCENT);
    }

    {
        static uint32_t cp_ver = 0xFFFFFFFFu, cp_cur, cp_w, cp_row, cp_x;
        if (cp_ver == g_ed_ver && cp_cur == g_viewer_cursor && cp_w == w) {
            cursor_row = cp_row;
            cursor_x = cp_x;
        } else {
            file_manager_viewer_cursor_position(g_viewer_cursor, w - 70u,
                                                &cursor_row, &cursor_x);
            cp_ver = g_ed_ver;
            cp_cur = g_viewer_cursor;
            cp_w = w;
            cp_row = cursor_row;
            cp_x = cursor_x;
        }
    }
    has_sel = fm_ed_sel(&sel_s, &sel_e);

    if (!g_viewer_text[0])
        gui_text_centered(x, y + h / 2u, w, "Empty file", 0, C_MUTED);

    /* wrap into lines; draw the ones that are on screen */
    cache_ok = g_lines_valid && g_lines_w == w;
    if (cache_ok)
        g_viewer_lines = g_lines_total;
    i = 0u;
    if (cache_ok && g_viewer_scroll) {
        static uint32_t rs_ver = 0xFFFFFFFFu, rs_w, rs_scroll, rs_idx, rs_lg, rs_row;
        if (!(rs_ver == g_ed_ver && rs_w == w && rs_scroll == g_viewer_scroll)) {
            fm_ed_row_start(g_viewer_scroll, w - 70u, &rs_idx, &rs_lg, &rs_row);
            rs_ver = g_ed_ver;
            rs_w = w;
            rs_scroll = g_viewer_scroll;
        }
        i = rs_idx;
        line = rs_row;
        logical_line = rs_lg;
        row_start = rs_idx;
        draw_line_number = rs_idx == 0u || g_viewer_text[rs_idx - 1u] == '\n';
    }
    for (; ; ++i) {
        char ch = g_viewer_text[i];
        if (cache_ok && line >= g_viewer_scroll + rows) {
            early = 1;
            break;
        }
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
                if (line == cursor_row) {
                    gui_fill(x + 46u, text_y - 2u, w - 62u, 18u, C_HOVER);
                    gui_fill(x + 43u, text_y - 2u, 2u, 18u, C_ACCENT);
                }
                if (has_sel) {
                    uint32_t sa = sel_s > row_start ? sel_s : row_start;
                    uint32_t sb = sel_e < i ? sel_e : i;
                    int nl = ch == '\n' && sel_s <= i && sel_e > i;
                    if (sa >= sb)
                        sa = sb = i;
                    if (sa < sb || nl) {
                        uint32_t p0 = fm_ed_span(row_start, sa);
                        uint32_t p1 = fm_ed_span(row_start, sb) + (nl ? 6u : 0u);
                        if (p1 > p0)
                            gui_fill(x + 52u + p0, text_y - 1u, p1 - p0, 16u,
                                     gui_color(58u, 40u, 108u));
                    }
                }
                if (line == g_viewer_scroll)
                    g_stream_vis = row_start;
                if (draw_line_number && !g_stream) {
                    uint32_t nw;
                    gui_format_uint(logical_line, "", number);
                    nw = gui_text_width(number, 0);
                    gui_text(x + 38u - (nw < 30u ? nw : 30u), text_y, number,
                             32u, 0,
                             logical_line == cursor_line ? C_ACCENT : C_MUTED);
                }
                fm_ed_draw_runs(x + 52u, text_y, buffer, bidx, w - 70u);
            }
            ++line;
            n = 0u;
            used = 0u;
            if (!g_viewer_text[i])
                break;
            if (ch == '\n') {
                ++logical_line;
                draw_line_number = 1;
                row_start = i + 1u;
                continue;
            }
            draw_line_number = 0;
            row_start = i;
        }
        bidx[n] = i;
        buffer[n++] = ch;
        used += advance;
    }
    if (!early) {
        g_viewer_lines = line;
        g_lines_total = line;
        g_lines_valid = 1;
        g_lines_w = w;
    }

    /* ---- scrollbar ---- */
    track_y = y + 46u;
    track_h = h - 82u;
    if (g_viewer_lines > rows || g_stream) {
        uint32_t th = g_stream ? 24u : track_h * rows / g_viewer_lines, span, ty;
        if (th < 24u)
            th = 24u;
        span = track_h - th;
        if (g_stream)
            ty = span * ((g_stream_off + g_stream_vis) >> 8) /
                 ((g_stream_size >> 8) | 1u);
        else
            ty = span * g_viewer_scroll / (g_viewer_lines - rows);
        gui_round_rect(x + w - 11u, track_y, 5u, track_h, 2u, C_TITLE);
        gui_round_rect(x + w - 11u, track_y + (ty > span ? span : ty), 5u, th,
                       2u, C_MUTED);
    }

    if (g_viewer_editing || g_ed_find_on) {
        if (cursor_row >= g_viewer_scroll && cursor_row < g_viewer_scroll + rows)
            gui_fill(x + 52u + cursor_x,
                y + 49u + (cursor_row - g_viewer_scroll) * 18u,
                2u, 15u, C_ACCENT);
    }

    /* ---- find / replace / go to bar, floats over the top right ---- */
    if (g_ed_find_on) {
        uint32_t pw = g_ed_bar_mode == 1 ? 330u : 290u;
        uint32_t ph = g_ed_bar_mode == 1 ? 66u : 34u;
        uint32_t fx = x + w - pw - 22u, fy = y + 48u, row;
        char fb[40], hint[24];
        gui_round_rect(fx + 2u, fy + 3u, pw, ph, 8u, C_SHADOW);
        gui_box(fx, fy, pw, ph, 8u, g_ed_find_miss ? C_DANGER : C_ACCENT, C_TITLE);
        for (row = 0u; row < (g_ed_bar_mode == 1 ? 2u : 1u); ++row) {
            const char *lab = g_ed_bar_mode == 2 ? "Go to" : (row ? "Replace" : "Find");
            const char *buf = row ? g_ed_rep : g_ed_find;
            uint32_t len = row ? g_ed_rep_len : g_ed_find_len, k;
            int active = g_ed_bar_mode != 1 || (int)row == g_ed_bar_field;
            for (k = 0u; k < len && k < 30u; ++k)
                fb[k] = buf[k];
            if (active)
                fb[k++] = '_';
            fb[k] = '\0';
            gui_text(fx + 12u, fy + 9u + row * 28u, lab, 50u, 1,
                     active ? C_ACCENT : C_MUTED);
            gui_text(fx + 66u, fy + 9u + row * 28u, fb, 140u, 0, C_TEXT);
        }
        if (g_ed_bar_mode == 2) {
            gui_format_uint(g_ed_goto_max, " lines", hint);
            gui_text(fx + 206u, fy + 9u, g_ed_find_miss ? "no such line" : hint,
                     76u, 0, g_ed_find_miss ? C_DANGER : C_MUTED);
        } else {
            gui_text(fx + pw - 84u, fy + 9u,
                     g_ed_find_miss ? "no match" : "Enter: next", 76u, 0,
                     g_ed_find_miss ? C_DANGER : C_MUTED);
            if (g_ed_bar_mode == 1)
                gui_text(fx + pw - 84u, fy + 37u, "Enter: swap", 76u, 0, C_MUTED);
        }
    }

    if (g_ed_menu_open) {
        uint32_t mx = g_ed_menu_x, my = g_ed_menu_y;
        int k;
        gui_round_rect(mx + 3u, my + 4u, 156u, 112u, 8u, C_SHADOW);
        gui_box(mx, my, 156u, 112u, 8u, C_LINE, C_TITLE);
        for (k = 0; k < 4; ++k) {
            int on = fm_ed_menu_enabled(k);
            uint32_t iy = my + 4u + (uint32_t)k * 26u;
            gui_text(mx + 14u, iy + 5u, g_ed_menu_label[k], 80u, 0,
                     on ? C_TEXT : C_MUTED);
            gui_text(mx + 156u - 12u - gui_text_width(g_ed_menu_hint[k], 0),
                     iy + 5u, g_ed_menu_hint[k], 60u, 0, C_MUTED);
        }
    }
}

/* ================= ZIP: strip, extract, open from archive ================= */
static const char *fm_zip_paste_out(const char *zf, const char *zi,
                                    const char *name)
{
    char dest[256];
    int kind;

    if (fm_zip_open(zf, 0) < 0)
        return "Cannot open archive";
    kind = fm_zip_kind(zi);
    if (!kind)
        return "Item no longer exists";
    if (file_manager_free_name(name, kind == 2, dest, sizeof(dest)) < 0)
        return "Could not choose a name";
    (void)fm_zip_extract_to(zi, g_file_manager_path, fm_base(dest), 0);
    if (g_zip_bad) {
        (void)file_manager_remove_tree(dest);
        return g_zip_err[0] ? g_zip_err : "Extract failed";
    }
    fm_undo_add(dest, NULL);
    return NULL;
}

static void fm_zip_btn(uint32_t cx, uint32_t cw, int which, uint32_t *bx,
                       uint32_t *bw)
{
    uint32_t w0 = 92u, w1 = 132u, right = cx + cw - 22u;
    if (which == 0) {
        *bw = w0;
        *bx = right - w0;
    } else {
        *bw = w1;
        *bx = right - w0 - 8u - w1;
    }
}

static void fm_zip_strip_draw(uint32_t cx, uint32_t y, uint32_t cw)
{
    uint32_t bx, bw, bx1, bw1;
    char info[96], a[24];

    fm_zip_btn(cx, cw, 0, &bx, &bw);
    fm_zip_btn(cx, cw, 1, &bx1, &bw1);
    gui_round_rect(cx + 6u, y + 1u, cw - 28u, 26u, 6u, C_FIELD);
    gui_round_rect(cx + 14u, y + 6u, 34u, 16u, 4u, C_ACCENT);
    gui_text_centered(cx + 14u, y + 7u, 34u, "ZIP", 1, gui_color(255u, 255u, 255u));
    strcpy(info, fm_base(g_zip_file));
    strcat(info, "   ");
    gui_format_uint(g_zip_total, " items", a);
    strcat(info, a);
    strcat(info, "   ");
    gui_format_uint(g_zip_size / 1024u, " KB", a);
    strcat(info, a);
    gui_text(cx + 56u, y + 7u, info, bx1 > cx + 64u ? bx1 - cx - 64u : 40u, 0,
             C_TEXT);
    gui_box(bx1, y + 3u, bw1, 22u, 5u, C_ACCENT, C_SELECT);
    gui_text_centered(bx1, y + 7u, bw1, "Extract selected", 0, C_TEXT);
    gui_box(bx, y + 3u, bw, 22u, 5u, C_ACCENT, C_SELECT);
    gui_text_centered(bx, y + 7u, bw, "Extract all", 0, C_TEXT);
}

static void fm_zip_report(const char *verb)
{
    char a[24], b[24];
    if (g_zip_bad) {
        gui_format_uint((uint32_t)g_zip_ok, " ok, ", a);
        gui_format_uint((uint32_t)g_zip_bad, " failed", b);
        strcpy(g_file_manager_status, a);
        strcat(g_file_manager_status, b);
    } else if (g_zip_skip) {
        gui_format_uint((uint32_t)g_zip_ok, " done, ", a);
        gui_format_uint((uint32_t)g_zip_skip, " skipped", b);
        strcpy(g_file_manager_status, a);
        strcat(g_file_manager_status, b);
    } else {
        gui_format_uint((uint32_t)g_zip_ok, verb, a);
        strcpy(g_file_manager_status, a);
    }
}

/* zip's folder and its name without ".zip" */
static void fm_zip_split(char *dir, char *stem)
{
    const char *leaf = fm_base(g_zip_file);
    uint32_t n = (uint32_t)(leaf - g_zip_file), l = (uint32_t)strlen(leaf);
    memcpy(dir, g_zip_file, n);
    dir[n] = '\0';
    if (n > 1u)
        dir[n - 1u] = '\0';
    if (l > 4u)
        l -= 4u;
    if (l >= FS_NAME_MAX)
        l = FS_NAME_MAX - 1u;
    memcpy(stem, leaf, l);
    stem[l] = '\0';
}

/* ---- background extraction: a job that advances a little per idle tick ---- */
#define FM_JOB_SEL 256u
static struct {
    int active;
    int all, merge;
    char zip[256], root[256], inner[256], parent[256];
    char sel[FM_JOB_SEL][FS_NAME_MAX];
    uint32_t nsel, pos, idx, strip;
    uint32_t total_bytes, done_bytes, pct;
    int ok, skip, bad;
    char cur[FS_NAME_MAX];
} g_job;

static int fm_job_match(const char *name)
{
    const char *rest = name;
    uint32_t il = (uint32_t)strlen(g_job.inner), c, k;

    if (il) {
        if (strncmp(name, g_job.inner, il) != 0 || name[il] != '/')
            return 0;
        rest = name + il + 1u;
    }
    if (!*rest)
        return 0;
    if (g_job.all)
        return 1;
    for (c = 0; rest[c] && rest[c] != '/'; ++c)
        ;
    for (k = 0; k < g_job.nsel; ++k)
        if (strlen(g_job.sel[k]) == c && memcmp(g_job.sel[k], rest, c) == 0)
            return 1;
    return 0;
}

static uint32_t fm_job_percent(void)
{
    if (g_job.total_bytes) {
        uint32_t d = g_job.done_bytes, t = g_job.total_bytes;
        while (t > 0x00FFFFFFu) {       /* keep d * 100 inside 32 bits */
            t >>= 8;
            d >>= 8;
        }
        return t ? d * 100u / t : 100u;
    }
    return g_zip_total ? g_job.idx * 100u / g_zip_total : 100u;
}

static void fm_job_finish(const char *msg)
{
    g_job.active = 0;
    g_zip_ok = g_job.ok;
    g_zip_skip = g_job.skip;
    g_zip_bad = g_job.bad;
    if (msg)
        strcpy(g_file_manager_status, msg);
    else
        fm_zip_report(" files extracted");
    desktop_notify("files", "Archive", g_file_manager_status);
    /* the folder next to the archive is on screen: show the new files */
    if (!g_zip_mode && strcmp(g_file_manager_path, g_job.parent) == 0)
        file_manager_refresh();
}

static void fm_job_start(int all)
{
    char dir[256], stem[FS_NAME_MAX];
    fs_stat_t st;
    uint32_t pos, idx;
    int k;

    if (g_job.active) {
        strcpy(g_file_manager_status, "Extraction already running");
        return;
    }
    memset(&g_job.ok, 0, 3 * sizeof(int));
    g_job.nsel = 0;
    g_job.all = all;
    if (!all) {
        fm_collect(NULL);
        if (!g_ops_n) {
            strcpy(g_file_manager_status, "Select items first");
            return;
        }
        if ((uint32_t)g_ops_n > FM_JOB_SEL) {
            strcpy(g_file_manager_status, "Select at most 256 items");
            return;
        }
        for (k = 0; k < g_ops_n; ++k)
            strcpy(g_job.sel[g_job.nsel++], g_ops_name[k]);
    }
    strcpy(g_job.zip, g_zip_file);
    strcpy(g_job.inner, all ? "" : g_zip_inner);
    if (fm_zip_open(g_job.zip, 0) < 0) {
        strcpy(g_file_manager_status, g_zip_err);
        return;
    }
    fm_zip_split(dir, stem);
    strcpy(g_job.parent, dir);
    if (all) {
        if (file_manager_free_name_in(dir, stem, 1, g_job.root,
                                      sizeof(g_job.root)) < 0) {
            strcpy(g_file_manager_status, "Could not choose a name");
            return;
        }
        if (fs_mkdir(g_job.root) < 0) {
            strcpy(g_file_manager_status, "Cannot create folder");
            return;
        }
    } else {
        if (file_manager_make_child_path(dir, stem, g_job.root,
                                         sizeof(g_job.root)) < 0)
            return;
        if (fs_stat(g_job.root, &st) < 0 && fs_mkdir(g_job.root) < 0) {
            strcpy(g_file_manager_status, "Cannot create folder");
            return;
        }
    }
    g_job.merge = !all;
    g_job.strip = g_job.inner[0] ? (uint32_t)strlen(g_job.inner) + 1u : 0u;
    /* size of the work, for the progress bar */
    g_job.total_bytes = g_job.done_bytes = 0;
    pos = g_zip_cd_off;
    for (idx = 0; idx < g_zip_total; ++idx) {
        if (fm_zip_ent(&pos, &g_ze) < 0)
            break;
        if (g_ze.name[0] && fm_job_match(g_ze.name) &&
            g_ze.name[strlen(g_ze.name) - 1u] != '/' &&
            g_job.total_bytes + g_ze.usize >= g_job.total_bytes)
            g_job.total_bytes += g_ze.usize;
    }
    g_job.pos = g_zip_cd_off;
    g_job.idx = 0;
    g_job.pct = 0;
    g_job.cur[0] = '\0';
    g_job.active = 1;
    strcpy(g_file_manager_status, "Extracting...");
}

static void fm_zip_extract_all(void)
{
    fm_job_start(1);
}

static void fm_zip_extract_selected(void)
{
    fm_job_start(0);
}

static void fm_job_cancel(void)
{
    if (g_job.active)
        fm_job_finish("Extraction cancelled");
}

/* one slice of work (about 256 KB of output); 1 when the screen needs a
 * redraw (percentage changed or finished) */
static int fm_job_step(void)
{
    uint32_t budget = 256u * 1024u, rl, bl, before;
    char dest[256];
    fs_stat_t st;

    if (!g_job.active)
        return 0;
    before = g_job.pct;
    if (fm_zip_open(g_job.zip, 1) < 0) {
        fm_job_finish(g_zip_err[0] ? g_zip_err : "Cannot read archive");
        return 1;
    }
    rl = (uint32_t)strlen(g_job.root);
    bl = rl > 1u ? rl + 1u : 1u;
    while (g_job.idx < g_zip_total && budget) {
        const char *name, *tail;
        uint32_t tl;
        int isdir;
        if (fm_zip_ent(&g_job.pos, &g_ze) < 0) {
            g_job.idx = g_zip_total;
            break;
        }
        ++g_job.idx;
        name = g_ze.name;
        if (!name[0] || !fm_job_match(name))
            continue;
        if (fm_zip_unsafe(name)) {
            ++g_job.bad;
            continue;
        }
        tail = name + g_job.strip;
        tl = (uint32_t)strlen(tail);
        if (bl + tl >= sizeof(dest)) {
            ++g_job.bad;
            continue;
        }
        strcpy(dest, g_job.root);
        if (rl > 1u)
            strcat(dest, "/");
        strcat(dest, tail);
        isdir = dest[strlen(dest) - 1u] == '/';
        fm_zip_mkparents(dest, bl);
        if (isdir) {
            dest[strlen(dest) - 1u] = '\0';
            if (fs_stat(dest, &st) < 0)
                (void)fs_mkdir(dest);
            continue;
        }
        {
            const char *leaf = fm_base(dest);
            strncpy(g_job.cur, leaf, FS_NAME_MAX - 1u);
            g_job.cur[FS_NAME_MAX - 1u] = '\0';
        }
        if (g_job.merge && fs_stat(dest, &st) == 0) {
            ++g_job.skip;
        } else if (fm_zip_extract_ent(&g_ze, dest) == 0) {
            ++g_job.ok;
        } else {
            ++g_job.bad;
        }
        g_job.done_bytes += g_ze.usize;
        budget = g_ze.usize + 512u >= budget ? 0u : budget - g_ze.usize - 512u;
    }
    g_job.pct = fm_job_percent();
    if (g_job.idx >= g_zip_total) {
        g_job.pct = 100u;
        fm_job_finish(g_job.bad && g_zip_err[0] ? g_zip_err : NULL);
        return 1;
    }
    return g_job.pct != before;
}

/* progress bar in the status bar, with a Cancel button */
static void fm_job_cancel_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                               uint32_t *bx, uint32_t *by)
{
    *bx = x + w - 18u - 120u - 80u;
    *by = y + h - 34u;
}

static void fm_job_draw(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t bx, by, bar_w = 150u, fill;
    char pct[16];

    gui_text(x + 18u, y + h - 30u, "Extracting", 80u, 0, C_TEXT);
    gui_round_rect(x + 98u, y + h - 27u, bar_w, 10u, 5u, C_FIELD);
    fill = bar_w * g_job.pct / 100u;
    if (fill > 0u)
        gui_round_rect(x + 98u, y + h - 27u, fill < 10u ? 10u : fill, 10u, 5u,
                       C_ACCENT);
    gui_format_uint(g_job.pct, "%", pct);
    gui_text(x + 98u + bar_w + 8u, y + h - 30u, pct, 50u, 0, C_TEXT);
    {
        uint32_t nx = x + 98u + bar_w + 56u;
        fm_job_cancel_rect(x, y, w, h, &bx, &by);
        if (bx > nx + 20u)
            gui_text(nx, y + h - 30u, g_job.cur, bx - nx - 10u, 0, C_MUTED);
    }
    gui_box(bx, by, 70u, 24u, 5u, C_DANGER, C_SELECT);
    gui_text_centered(bx, by + 4u, 70u, "Cancel", 0, C_TEXT);
}

static int fm_job_click(int mx, int my, uint32_t x, uint32_t y, uint32_t w,
                        uint32_t h)
{
    uint32_t bx, by;
    if (!g_job.active)
        return 0;
    fm_job_cancel_rect(x, y, w, h, &bx, &by);
    if (mx >= (int)bx && mx < (int)(bx + 70u) && my >= (int)by &&
        my < (int)(by + 24u)) {
        fm_job_cancel();
        return 1;
    }
    return 0;
}

static int fm_zip_strip_click(int mx, int my, uint32_t cx, uint32_t y,
                              uint32_t cw)
{
    uint32_t bx, bw;
    if (!g_zip_mode || my < (int)y || my >= (int)(y + 28u))
        return 0;
    fm_zip_btn(cx, cw, 0, &bx, &bw);
    if (mx >= (int)bx && mx < (int)(bx + bw)) {
        fm_zip_extract_all();
        return 1;
    }
    fm_zip_btn(cx, cw, 1, &bx, &bw);
    if (mx >= (int)bx && mx < (int)(bx + bw))
        fm_zip_extract_selected();
    return 1;
}

static void file_manager_open_viewer(const fs_dirent_t *entry)
{
    char path[256];
    uint32_t length = 0;
    int rc;

    if (file_manager_make_child_path(g_file_manager_path, entry->name,
                                     path, sizeof(path)) < 0)
        return;
    if (g_zip_mode) {
        char full[256], tmp[256];
        strcpy(full, g_zip_inner);
        if (full[0])
            strcat(full, "/");
        strcat(full, entry->name);
        if (fm_zip_open(g_zip_file, 0) < 0 ||
            fm_zip_to_temp(full, entry->name, tmp, sizeof(tmp)) < 0) {
            strcpy(g_file_manager_status, g_zip_err[0] ? g_zip_err : "Cannot extract");
            return;
        }
        if (fm_is_zip_name(entry->name)) {
            (void)file_manager_navigate(tmp, 1);
            return;
        }
        strcpy(path, tmp);
    } else if (fm_is_zip_name(entry->name)) {
        if (file_manager_navigate(path, 1) == 0)
            return;
    }
    if (wallpaper_is_image_name(entry->name)) {
        if (image_viewer_open(path) == 0)
            return;
        strncpy(g_file_manager_status,
                image_viewer_error()[0] ? image_viewer_error() : "Cannot open image",
                sizeof(g_file_manager_status) - 1u);
        g_file_manager_status[sizeof(g_file_manager_status) - 1u] = '\0';
        return;
    }
    strcpy(g_viewer_name, entry->name);
    strcpy(g_viewer_path, path);
    g_stream = 0;
    if (entry->size >= FILE_MANAGER_CONTENT_MAX) {
        g_stream = 1;
        g_stream_size = entry->size;
        if (fm_stream_load(0u) < 0) {
            g_stream = 0;
            strcpy(g_file_manager_status, "Cannot open file");
            return;
        }
        g_viewer_truncated = 1;
        length = 0;
        rc = 0;
    } else {
        rc = app_file_load_text(path, g_viewer_text, sizeof(g_viewer_text), &length);
        if (rc < 0) {
            strcpy(g_file_manager_status, "Cannot open file");
            return;
        }
        g_viewer_truncated = rc > 0 || entry->size > length;
    }
    g_viewer_editing = 0;
    g_viewer_dirty = 0;
    g_viewer_cursor = g_stream ? 0u : length;
    g_viewer_scroll = 0u;
    g_viewer_lines = 0u;
    g_viewer_open = 1;
    fm_ed_reset();
}

static void file_manager_viewer_save(void)
{
    if (app_file_save_text(g_viewer_path, g_viewer_text) == 0) {
        g_viewer_dirty = 0;
        g_viewer_editing = 0;
        strcpy(g_file_manager_status, "File saved");
    } else {
        strcpy(g_file_manager_status, "Could not save file");
    }
}

/* rows (after wrapping) of the logical line that starts at `start` */
static uint32_t fm_ed_line_rows(uint32_t start, uint32_t width, uint32_t *end)
{
    uint32_t i = start, used = 0u, rows = 1u, n = 0u;
    for (;; ++i) {
        char ch = g_viewer_text[i];
        uint32_t adv;
        if (!ch || ch == '\n')
            break;
        if (ch == '\r')
            continue;
        if (ch == '\t')
            ch = ' ';
        if (ch < 32 || ch > 126)
            ch = '?';
        adv = ui_regular_width[gui_glyph_index(ch)];
        if ((used && used + adv > width) || n + 1u >= 256u) {
            ++rows;
            used = 0u;
            n = 0u;
        }
        used += adv;
        ++n;
    }
    *end = i;
    return rows;
}

/* swap `del` bytes at `pos` for `n` new ones and keep the row count right by
 * re-counting only the lines the change touches */
static void fm_ed_splice(uint32_t pos, uint32_t del, const char *ins,
                         uint32_t n, uint32_t length)
{
    uint32_t width = g_lines_w > 70u ? g_lines_w - 70u : 1u;
    uint32_t ls = pos, le = pos + del, p, end, before = 0u, after = 0u;
    int track = g_lines_valid;

    if (track) {
        while (ls && g_viewer_text[ls - 1u] != '\n')
            --ls;
        while (le < length && g_viewer_text[le] != '\n')
            ++le;
        for (p = ls;;) {
            before += fm_ed_line_rows(p, width, &end);
            if (end >= le)
                break;
            p = end + 1u;
        }
    }
    memmove(g_viewer_text + pos + n, g_viewer_text + pos + del,
            length - pos - del + 1u);
    memcpy(g_viewer_text + pos, ins, n);
    if (track) {
        le = le + n - del;
        for (p = ls;;) {
            after += fm_ed_line_rows(p, width, &end);
            if (end >= le)
                break;
            p = end + 1u;
        }
        g_lines_total = g_lines_total - before + after;
    }
}

/* drop the older half of the undo log to make room */
static void fm_edu_trim(void)
{
    uint32_t k = g_edu_n / 2u, shift, i;
    if (!k)
        k = 1u;
    if (k >= g_edu_n) {
        g_edu_n = g_edu_used = 0u;
        return;
    }
    shift = g_edu[k].off;
    memmove(g_edu_arena, g_edu_arena + shift, g_edu_used - shift);
    for (i = k; i < g_edu_n; ++i) {
        g_edu[i - k] = g_edu[i];
        g_edu[i - k].off -= shift;
    }
    g_edu_n -= k;
    g_edu_used -= shift;
}

/* the one place the text changes: swap `del` bytes at `pos` for `n` new ones
 * and remember how to undo it; consecutive typing / deleting joins one step */
static int fm_ed_replace(uint32_t pos, uint32_t del, const char *ins,
                         uint32_t n, int kind)
{
    uint32_t length = (uint32_t)fm_ed_len();
    int merged = 0, chain = g_ed_chain;
    fm_edu_t *u;

    g_ed_chain = 0;
    if (pos > length)
        return -1;
    if (del > length - pos)
        del = length - pos;
    if (length - del + n >= FILE_MANAGER_CONTENT_MAX) {
        strcpy(g_file_manager_status, "File is full (2 MB)");
        return -1;
    }
    if (g_edu_n && !chain) {
        u = &g_edu[g_edu_n - 1u];
        if (kind < 4 && kind == u->kind) {
            if (!del && n && !u->rem_len && pos == u->pos + u->ins_len) {
                u->ins_len += n;
                merged = 1;
            } else if (kind == 2 && !n && !u->ins_len && pos + del == u->pos &&
                       u->off + u->rem_len == g_edu_used &&
                       g_edu_used + del <= FM_EDU_ARENA) {
                memmove(g_edu_arena + u->off + del, g_edu_arena + u->off, u->rem_len);
                memcpy(g_edu_arena + u->off, g_viewer_text + pos, del);
                u->rem_len += del;
                g_edu_used += del;
                u->pos = pos;
                merged = 1;
            } else if (kind == 3 && !n && !u->ins_len && pos == u->pos &&
                       u->off + u->rem_len == g_edu_used &&
                       g_edu_used + del <= FM_EDU_ARENA) {
                memcpy(g_edu_arena + g_edu_used, g_viewer_text + pos, del);
                u->rem_len += del;
                g_edu_used += del;
                merged = 1;
            }
        }
    }
    if (!merged) {
        if (del > FM_EDU_ARENA / 2u) {
            g_edu_n = g_edu_used = 0u;          /* too big to undo: forget history */
        } else {
            while (g_edu_n >= FM_EDU_MAX || g_edu_used + del > FM_EDU_ARENA)
                fm_edu_trim();
            u = &g_edu[g_edu_n++];
            u->pos = pos;
            u->rem_len = del;
            u->ins_len = n;
            u->off = g_edu_used;
            u->cur = g_viewer_cursor;
            u->kind = (uint8_t)kind;
            u->chain = (uint8_t)chain;
            memcpy(g_edu_arena + g_edu_used, g_viewer_text + pos, del);
            g_edu_used += del;
        }
    }
    fm_ed_splice(pos, del, ins, n, length);
    g_viewer_dirty = 1;
    fm_ed_changed(pos);
    g_len = length - del + n;
    g_len_ver = g_ed_ver;
    return 0;
}

static void fm_ed_undo(void)
{
    int more;
    g_ed_anchor = FM_ED_NONE;
    if (!g_edu_n) {
        strcpy(g_file_manager_status, "Nothing to undo");
        return;
    }
    do {
        fm_edu_t *u = &g_edu[--g_edu_n];
        uint32_t length = (uint32_t)fm_ed_len();
        fm_ed_splice(u->pos, u->ins_len, g_edu_arena + u->off, u->rem_len, length);
        g_viewer_cursor = u->cur;
        g_edu_used = u->off;
        more = u->chain && g_edu_n;
        fm_ed_changed(u->pos);
    } while (more);
    g_viewer_dirty = 1;
    strcpy(g_file_manager_status, "Undo");
}

static void fm_ed_insert(const char *text, uint32_t n, int kind)
{
    if (fm_ed_replace(g_viewer_cursor, 0u, text, n, kind) == 0)
        g_viewer_cursor += n;
}

static void fm_ed_find(int skip_current)
{
    uint32_t length = (uint32_t)fm_ed_len(), k, j;
    if (g_stream) {
        fm_stream_find(skip_current);
        if (!g_ed_find_miss)
            file_manager_viewer_keep_cursor_visible();
        return;
    }
    g_ed_find_miss = 0;
    if (!g_ed_find_len || !length)
        return;
    for (k = 0u; k < length; ++k) {
        uint32_t pos = (g_viewer_cursor + (skip_current ? 1u : 0u) + k) % length;
        if (pos + g_ed_find_len > length)
            continue;
        for (j = 0u; j < g_ed_find_len; ++j)
            if (file_manager_lower_ascii(g_viewer_text[pos + j]) !=
                file_manager_lower_ascii(g_ed_find[j]))
                break;
        if (j == g_ed_find_len) {
            g_viewer_cursor = pos;
            g_ed_anchor = pos + g_ed_find_len;      /* the match shows selected */
            file_manager_viewer_keep_cursor_visible();
            return;
        }
    }
    g_ed_find_miss = 1;
}

static int fm_ed_match_at(uint32_t pos)
{
    uint32_t j;
    if (pos + g_ed_find_len > (uint32_t)fm_ed_len())
        return 0;
    for (j = 0u; j < g_ed_find_len; ++j)
        if (file_manager_lower_ascii(g_viewer_text[pos + j]) !=
            file_manager_lower_ascii(g_ed_find[j]))
            return 0;
    return 1;
}

/* swap the selected match, then jump to the next one */
static void fm_ed_replace_one(void)
{
    uint32_t s0, e0;
    if (!g_viewer_editing || g_stream || !g_ed_find_len)
        return;
    if (fm_ed_sel(&s0, &e0) && e0 - s0 == g_ed_find_len && fm_ed_match_at(s0)) {
        if (fm_ed_replace(s0, g_ed_find_len, g_ed_rep, g_ed_rep_len, 7) == 0) {
            g_viewer_cursor = s0 + g_ed_rep_len;
            g_ed_anchor = FM_ED_NONE;
        }
    }
    fm_ed_find(0);
}

/* every match from the top, as one undo step */
static void fm_ed_replace_all(void)
{
    uint32_t pos = 0u, count = 0u;
    if (!g_viewer_editing || g_stream || !g_ed_find_len)
        return;
    for (;;) {
        while (pos + g_ed_find_len <= (uint32_t)fm_ed_len() && !fm_ed_match_at(pos))
            ++pos;
        if (pos + g_ed_find_len > (uint32_t)fm_ed_len())
            break;
        g_ed_chain = count ? 1 : 0;
        if (fm_ed_replace(pos, g_ed_find_len, g_ed_rep, g_ed_rep_len, 7) != 0)
            break;
        pos += g_ed_rep_len;
        ++count;
    }
    g_ed_anchor = FM_ED_NONE;
    if (count) {
        g_viewer_cursor = pos > (uint32_t)fm_ed_len() ? (uint32_t)fm_ed_len() : pos;
        gui_format_uint(count, " replaced", g_file_manager_status);
        g_ed_find_miss = 0;
    } else {
        g_ed_find_miss = 1;
    }
}

/* Ctrl+G find, Ctrl+R replace, Ctrl+K go to line; same key again closes */
static void fm_ed_open_bar(int mode)
{
    if (g_stream && mode != 0) {
        strcpy(g_file_manager_status, mode == 1 ? "Large file is read only" : "Go to line needs an editable file");
        return;
    }
    if (mode == 1 && !g_viewer_editing) {
        strcpy(g_file_manager_status, "Press Edit first to replace");
        return;
    }
    if (g_ed_find_on && g_ed_bar_mode == mode) {
        g_ed_find_on = 0;
        return;
    }
    if (!g_ed_find_on || mode == 2 || g_ed_bar_mode == 2) {
        g_ed_find_len = 0u;
        g_ed_find[0] = '\0';
    }
    if (mode == 2) {
        uint32_t k, n = 1u, len = (uint32_t)fm_ed_len();
        for (k = 0u; k < len; ++k)
            if (g_viewer_text[k] == '\n')
                ++n;
        g_ed_goto_max = n;
    }
    g_ed_find_on = 1;
    g_ed_bar_mode = mode;
    g_ed_bar_field = 0;
    g_ed_find_miss = 0;
}

static void fm_ed_goto_line(void)
{
    uint32_t want = 0u, k, line = 1u, len = (uint32_t)fm_ed_len();
    for (k = 0u; k < g_ed_find_len; ++k)
        want = want * 10u + (uint32_t)(g_ed_find[k] - '0');
    if (!want || want > g_ed_goto_max) {
        g_ed_find_miss = 1;
        return;
    }
    for (k = 0u; k < len && line < want; ++k)
        if (g_viewer_text[k] == '\n')
            ++line;
    g_viewer_cursor = k;
    g_ed_anchor = FM_ED_NONE;
    g_ed_find_on = 0;
    file_manager_viewer_keep_cursor_visible();
}

/* keys while the find bar is open; returns 1 if consumed */
static int fm_ed_find_key(char key)
{
    char *buf;
    uint32_t *len, cap;
    if (!g_ed_find_on)
        return 0;
    if (key == 0x1B) {
        g_ed_find_on = 0;
        return 1;
    }
    if (key == 0x07) {
        if (g_ed_bar_mode != 0)
            fm_ed_open_bar(0);
        return 1;
    }
    if (key == 0x12) {
        if (g_ed_bar_mode == 1)
            fm_ed_replace_all();
        else
            fm_ed_open_bar(1);
        return 1;
    }
    if (key == 0x0B) {
        fm_ed_open_bar(2);
        return 1;
    }
    if (key == '\t') {
        if (g_ed_bar_mode == 1)
            g_ed_bar_field = !g_ed_bar_field;
        return 1;
    }
    if (g_ed_bar_mode == 1 && g_ed_bar_field) {
        buf = g_ed_rep; len = &g_ed_rep_len; cap = sizeof(g_ed_rep) - 1u;
    } else {
        buf = g_ed_find; len = &g_ed_find_len; cap = sizeof(g_ed_find) - 1u;
    }
    if (key == '\n' || key == '\r') {
        if (g_ed_bar_mode == 2)
            fm_ed_goto_line();
        else if (g_ed_bar_mode == 1 && g_ed_bar_field)
            fm_ed_replace_one();
        else
            fm_ed_find(1);
    } else if ((key == '\b' || key == 0x7F) && *len) {
        buf[--*len] = '\0';
        g_ed_find_miss = 0;
        if (g_ed_bar_mode != 2 && buf == g_ed_find)
            fm_ed_find(0);
    } else if (key >= 0x20 && key <= 0x7E && *len < cap) {
        if (g_ed_bar_mode == 2 && (key < '0' || key > '9' || *len >= 9u))
            return 1;
        buf[(*len)++] = key;
        buf[*len] = '\0';
        g_ed_find_miss = 0;
        if (g_ed_bar_mode != 2 && buf == g_ed_find)
            fm_ed_find(0);
    }
    return 1;
}

static void fm_ed_delete_sel(int kind)
{
    uint32_t s, e;
    if (!fm_ed_sel(&s, &e))
        return;
    if (fm_ed_replace(s, e - s, "", 0u, kind) == 0) {
        g_viewer_cursor = s;
        g_ed_anchor = FM_ED_NONE;
    }
}

static void fm_ed_copy(int cut)
{
    uint32_t s, e;
    if (!fm_ed_sel(&s, &e)) {
        strcpy(g_file_manager_status, "Nothing selected");
        return;
    }
    if (e - s > FM_ED_CLIP_MAX) {
        strcpy(g_file_manager_status, "Selection too big to copy (256 KB max)");
        return;
    }
    memcpy(g_ed_clip, g_viewer_text + s, e - s);
    g_ed_clip_len = e - s;
    strcpy(g_file_manager_status, cut ? "Cut" : "Copied");
    if (cut)
        fm_ed_delete_sel(7);
}

static void fm_ed_key(char key)
{
    uint32_t x, y, w, h, length = (uint32_t)fm_ed_len();
    uint32_t s, e;
    int has_sel = fm_ed_sel(&s, &e);
    int nav = key == 0x02 || key == 0x06 || key == 0x10 || key == 0x0E ||
              key == 0x01 || key == 0x05;
    file_manager_viewer_layout(&x, &y, &w, &h);
    if (!g_viewer_editing && !nav && key != 0x03 && key != 0x0C)
        return;
    if (key == 0x0C) {
        g_ed_anchor = 0u;
        g_viewer_cursor = length;
        return;
    }
    if (key == 0x03) {
        fm_ed_copy(0);
        return;
    }
    if (key == 0x18) {
        fm_ed_copy(1);
        return;
    }
    if (key == 0x16) {
        if (!g_ed_clip_len) {
            strcpy(g_file_manager_status, "Clipboard is empty");
            return;
        }
        if (has_sel) {
            fm_ed_delete_sel(7);
            g_ed_chain = 1;
        }
        fm_ed_insert(g_ed_clip, g_ed_clip_len, 7);
        return;
    }
    if (key == 0x13) {
        file_manager_viewer_save();
        return;
    }
    if (key == 0x1A) {
        fm_ed_undo();
        return;
    }
    if (nav) {
        uint32_t row, col, r;
        int sh = fm_shift();
        if (!sh && has_sel && (key == 0x02 || key == 0x06)) {
            g_viewer_cursor = key == 0x02 ? s : e;
            g_ed_anchor = FM_ED_NONE;
            return;
        }
        if (sh && g_ed_anchor == FM_ED_NONE)
            g_ed_anchor = g_viewer_cursor;
        if (key == 0x02) {
            if (g_viewer_cursor)
                --g_viewer_cursor;
        } else if (key == 0x06) {
            if (g_viewer_cursor < length)
                ++g_viewer_cursor;
        } else if (key == 0x01) {
            while (g_viewer_cursor && g_viewer_text[g_viewer_cursor - 1u] != '\n')
                --g_viewer_cursor;
        } else if (key == 0x05) {
            while (g_viewer_cursor < length &&
                   g_viewer_text[g_viewer_cursor] != '\n')
                ++g_viewer_cursor;
        } else {
            file_manager_viewer_cursor_position(g_viewer_cursor, w - 70u,
                                                &row, &col);
            if (key == 0x10) {
                if (!row) {
                    g_viewer_cursor = 0u;
                } else {
                    r = fm_ed_scan(w - 70u, row - 1u, col);
                    if (r != 0xFFFFFFFFu)
                        g_viewer_cursor = r;
                }
            } else {
                r = fm_ed_scan(w - 70u, row + 1u, col);
                g_viewer_cursor = r == 0xFFFFFFFFu ? length : r;
            }
        }
        if (!sh)
            g_ed_anchor = FM_ED_NONE;
        return;
    }
    if (key == '\b' || key == 0x7F) {
        if (has_sel) {
            fm_ed_delete_sel(7);
            return;
        }
    }
    if (key == '\b') {
        if (!g_viewer_cursor)
            return;
        if (fm_ed_replace(g_viewer_cursor - 1u, 1u, "", 0u, 2) == 0)
            --g_viewer_cursor;
    } else if (key == 0x7F) {
        if (g_viewer_cursor >= length)
            return;
        (void)fm_ed_replace(g_viewer_cursor, 1u, "", 0u, 3);
    } else if (key == '\n' || key == '\r' || key == '\t' ||
               (key >= 0x20 && key <= 0x7E)) {
        if (has_sel) {
            fm_ed_delete_sel(7);
            g_ed_chain = 1;
        }
        if (key == '\n' || key == '\r') {
            char ins[40];
            uint32_t n = 0u, ls = g_viewer_cursor;
            while (ls && g_viewer_text[ls - 1u] != '\n')
                --ls;
            ins[n++] = '\n';
            while (n < 30u && ls + n - 1u < g_viewer_cursor &&
                   (g_viewer_text[ls + n - 1u] == ' ' ||
                    g_viewer_text[ls + n - 1u] == '\t'))
                ins[n] = g_viewer_text[ls + n - 1u], ++n;
            if (g_viewer_cursor && g_viewer_text[g_viewer_cursor - 1u] == '{' &&
                n < 30u) {
                ins[n++] = ' '; ins[n++] = ' '; ins[n++] = ' '; ins[n++] = ' ';
            }
            fm_ed_insert(ins, n, 4);
        } else if (key == '\t') {
            fm_ed_insert("    ", 4u, 5);
        } else {
            fm_ed_insert(&key, 1u, key == ' ' ? 6 : 1);
        }
    }
}

static void fm_ed_open_find(void)
{
    fm_ed_open_bar(0);
}

static void file_manager_viewer_click(uint32_t px, uint32_t py)
{
    uint32_t x, y, w, h, rows, bx, bw;
    file_manager_viewer_layout(&x, &y, &w, &h);
    rows = (h - 80u) / 18u;
    if (g_ed_menu_open) {
        uint32_t mx = g_ed_menu_x, my = g_ed_menu_y;
        g_ed_menu_open = 0;
        if (px >= mx && px < mx + 156u && py >= my + 4u && py < my + 108u) {
            int item = (int)((py - my - 4u) / 26u);
            if (fm_ed_menu_enabled(item)) {
                fm_ed_key(g_ed_menu_key[item]);
                file_manager_viewer_keep_cursor_visible();
            }
        }
        return;
    }
    if (py < y || py >= y + h - 30u || px >= x + w)
        return;
    if (py < y + 40u) {
        if (px >= x + w - 40u) {
            if (g_viewer_dirty)
                strcpy(g_file_manager_status, "Save changes before closing");
            else
                g_viewer_open = 0;
            return;
        }
        fm_ed_btn(x, w, 0, &bx, &bw);
        if (px >= bx && px < bx + bw) {
            if (g_viewer_editing) {
                file_manager_viewer_save();
            } else if (strncmp(g_viewer_path, "/system/tmp/", 12) == 0) {
                strcpy(g_file_manager_status, "Opened from archive: read only");
            } else if (g_viewer_truncated) {
                strcpy(g_file_manager_status, "File too large to edit (over 2 MB)");
            } else {
                g_viewer_editing = 1;
                g_viewer_cursor = fm_ed_len();
                fm_ed_reset();
                strcpy(g_file_manager_status,
                       "Ctrl+S save, Ctrl+Z undo, Ctrl+G find");
            }
            return;
        }
        fm_ed_btn(x, w, 2, &bx, &bw);
        if (px >= bx && px < bx + bw) {
            fm_ed_open_find();
            return;
        }
        fm_ed_btn(x, w, 1, &bx, &bw);
        if (g_viewer_editing && px >= bx && px < bx + bw) {
            uint32_t length = 0;
            int rc = app_file_load_text(g_viewer_path, g_viewer_text,
                                        sizeof(g_viewer_text), &length);
            if (rc >= 0) {
                g_viewer_cursor = length;
                g_viewer_dirty = 0;
                g_viewer_editing = 0;
                fm_ed_reset();
                strcpy(g_file_manager_status, "Changes discarded");
            } else {
                strcpy(g_file_manager_status, "Could not reload file");
            }
        }
        return;
    }
    if (px >= x + w - 18u && (g_viewer_lines > rows || g_stream)) {
        uint32_t track_h = h - 82u, rel = py > y + 46u ? py - (y + 46u) : 0u;
        if (rel > track_h)
            rel = track_h;
        if (g_stream) {
            fm_stream_center(((g_stream_size >> 8) * rel / track_h) << 8);
            return;
        }
        g_viewer_scroll = rel * (g_viewer_lines - rows) / track_h;
        return;
    }
    if (px >= x + 46u) {
        uint32_t prev = g_viewer_cursor;
        g_viewer_cursor = file_manager_viewer_hit_test(px, py, x, y, w);
        if (fm_shift()) {
            if (g_ed_anchor == FM_ED_NONE)
                g_ed_anchor = prev;
            g_ed_mdrag = 0;
        } else {
            g_ed_anchor = g_viewer_cursor;
            g_ed_mdrag = 1;
        }
        file_manager_viewer_keep_cursor_visible();
    }
}

static void fm_ed_right_click(uint32_t px, uint32_t py)
{
    uint32_t x, y, w, h, s, e;
    file_manager_viewer_layout(&x, &y, &w, &h);
    if (px < x + 46u || px >= x + w || py < y + 41u || py >= y + h - 30u) {
        g_ed_menu_open = 0;
        return;
    }
    if (!fm_ed_sel(&s, &e)) {
        g_viewer_cursor = file_manager_viewer_hit_test(px, py, x, y, w);
        g_ed_anchor = FM_ED_NONE;
    }
    g_ed_menu_x = px + 156u > x + w ? x + w - 156u : px;
    g_ed_menu_y = py + 112u > y + h ? y + h - 112u : py;
    g_ed_menu_open = 1;
}

/* ---- clickable path (breadcrumb) in the toolbar ---- */
#define FM_CRUMB_MAX 32
static char g_crumb_target[256];
typedef struct {
    uint32_t x, w;      /* where it is drawn / can be clicked */
    uint16_t end;       /* the folder it leads to: first `end` chars of the path */
    char name[48];
} fm_crumb_t;

/* lays the path out from x0 over `avail` pixels; when it does not fit the
 * first folders are dropped and a "..." takes their place. Returns the count;
 * *dots is the x of the "..." (0 when nothing was dropped) */
static int fm_crumb_layout(uint32_t x0, uint32_t avail, fm_crumb_t *c,
                           uint32_t *dots)
{
    static fm_crumb_t all[FM_CRUMB_MAX];
    const char *p = g_file_manager_path;
    uint32_t sep = gui_text_width("/", 0), total = 0u, x, dw = gui_text_width("...", 0);
    int n = 0, first = 0, k, out = 0;
    uint32_t pos = 0u;

    all[n].x = 0u; all[n].end = 1u; strcpy(all[n].name, "/");
    all[n].w = gui_text_width("/", 1) + 10u;
    ++n;
    while (p[pos] && n < FM_CRUMB_MAX) {
        uint32_t start, len;
        while (p[pos] == '/')
            ++pos;
        if (!p[pos])
            break;
        start = pos;
        while (p[pos] && p[pos] != '/')
            ++pos;
        len = pos - start;
        if (len > sizeof(all[0].name) - 1u)
            len = sizeof(all[0].name) - 1u;
        memcpy(all[n].name, p + start, len);
        all[n].name[len] = '\0';
        all[n].end = (uint16_t)pos;
        all[n].w = gui_text_width(all[n].name, 0) + 10u;
        ++n;
    }
    for (k = 0; k < n; ++k)
        total += all[k].w + (k ? sep : 0u);
    /* drop from the left (never the root and the last one) until it fits */
    *dots = 0u;
    while (total > avail && first + 1 < n - 1) {
        ++first;
        total -= all[first].w + sep;
    }
    x = x0;
    c[out] = all[0];
    c[out].x = x;
    x += c[out].w;
    ++out;
    if (first > 0) {
        *dots = x;
        x += dw + sep;
    }
    for (k = first ? first + 1 : 1; k < n; ++k) {
        x += sep;
        c[out] = all[k];
        c[out].x = x;
        x += c[out].w;
        ++out;
    }
    return out;
}

static void fm_crumb_draw(uint32_t x0, uint32_t y, uint32_t avail)
{
    fm_crumb_t c[FM_CRUMB_MAX];
    uint32_t dots, sep = gui_text_width("/", 0);
    int n = fm_crumb_layout(x0, avail, c, &dots), k;
    for (k = 0; k < n; ++k) {
        int last = k == n - 1;
        if (k >= 2)
            gui_text(c[k].x - sep, y, "/", sep + 2u, 0, C_MUTED);
        if (k == 1 && dots) {
            gui_text(dots, y, "...", 40u, 0, C_MUTED);
            gui_text(c[k].x - sep, y, "/", sep + 2u, 0, C_MUTED);
        }
        if (k == 0 && icon_draw_named("folder", c[k].x + 2u, y - 2u,
                                      16u, 16u))
            continue;
        gui_text(c[k].x + 5u, y, c[k].name, c[k].w, last ? 1 : 0,
                 last ? C_TEXT : C_MUTED);
    }
}

/* the folder under a click on the path, or NULL */
static int fm_crumb_hit(uint32_t x0, uint32_t avail, uint32_t px, char *out)
{
    fm_crumb_t c[FM_CRUMB_MAX];
    uint32_t dots;
    int n = fm_crumb_layout(x0, avail, c, &dots), k;
    for (k = 0; k < n; ++k)
        if (px >= c[k].x && px < c[k].x + c[k].w) {
            memcpy(out, g_file_manager_path, c[k].end);
            out[c[k].end] = '\0';
            return 1;
        }
    return 0;
}

/* ghost of the dragged item(s) at the pointer; hidden once the pointer leaves
 * the window (a drop there cancels) */
static void fm_drag_ghost(uint32_t wx, uint32_t wy, uint32_t ww, uint32_t wh)
{
    char label[FS_NAME_MAX + 4], count[24];
    uint32_t gx, gy, gw, tx, ty, tw, th, r0 = 0u, r1, row, col;
    const uint32_t gh = 24u;

    if (g_drag_px < (int)wx || g_drag_py < (int)wy ||
        g_drag_px >= (int)(wx + ww) || g_drag_py >= (int)(wy + wh))
        return;
    label[0] = '\0';
    if (g_drag_copy_now)
        strcpy(label, "+ ");
    if (g_drag_multi) {
        gui_format_uint((uint32_t)g_sel_count, " items", count);
        strcat(label, count);
    } else {
        strcat(label, g_drag_name);
    }
    gw = gui_text_width(label, 0) + 20u;
    if (gw > 220u)
        gw = 220u;
    gx = (uint32_t)g_drag_px + 14u;
    gy = (uint32_t)g_drag_py + 14u;
    if (gx + gw > wx + ww)
        gx = wx + ww > gw ? wx + ww - gw : wx;
    if (gy + gh > wy + wh)
        gy = wy + wh > gh ? wy + wh - gh : wy;
    r1 = gh;
    if (framebuffer_target_rect(&tx, &ty, &tw, &th)) {
        if (gy >= ty + th || gy + gh <= ty)
            return;
        if (ty > gy)
            r0 = ty - gy;
        if (gy + gh > ty + th)
            r1 = ty + th - gy;
    }
    for (row = r0; row < r1; ++row)
        for (col = 0u; col < gw; ++col)
            gui_blend_pixel(gx + col, gy + row, C_ACCENT, 90u);
    gui_fill(gx, gy, gw, 1u, C_ACCENT);
    gui_fill(gx, gy + gh - 1u, gw, 1u, C_ACCENT);
    gui_fill(gx, gy, 1u, gh, C_ACCENT);
    gui_fill(gx + gw - 1u, gy, 1u, gh, C_ACCENT);
    gui_text(gx + 10u, gy + 4u, label, gw - 20u, 0, C_TEXT);
}

static void file_manager_render(void)
{
    uint32_t x, y, w, h;
    uint32_t sidebar_x, sidebar_y, sidebar_w, content_x, content_y, content_w;
    uint32_t details_x;
    int show_details;
    uint32_t rows, columns, cell_w, cell_h, capacity, scroll_max;
    uint32_t content_h, grid_top, grid_h, i;
    uint32_t anim_now, anim_age, border_alpha;
    int animate;
    char count_text[24];
    if (!framebuffer_is_available() || framebuffer_get_width() < 420u ||
        framebuffer_get_height() < 360u)
        return;

    file_manager_layout(&x, &y, &w, &h);
    anim_now = pit_get_ticks();
    anim_age = anim_now - g_file_manager_animation_start;
    animate = g_file_manager_animation_active && anim_age < 90u;
    border_alpha = animate ? 90u : 190u;
    if (g_file_manager_animation_active && !animate)
        g_file_manager_animation_active = 0;

    /* Translucent window body: blend directly with the desktop beneath it. */
    gui_blend_rect(x + 5u, y + 8u, w, h, C_SHADOW, 72u);
    gui_blend_rect(x + 1u, y + 1u, w - 2u, h - 2u,
                   gui_color(15u, 9u, 28u), 112u);
    gui_blend_rect(x + 2u, y + 2u, w - 4u, 40u, C_TITLE, 70u);
    gui_blend_rect(x, y, w, 1u, C_ACCENT, border_alpha);
    gui_blend_rect(x, y + h - 1u, w, 1u, C_ACCENT, border_alpha);
    gui_blend_rect(x, y + 1u, 1u, h - 2u, C_ACCENT, border_alpha);
    gui_blend_rect(x + w - 1u, y + 1u, 1u, h - 2u, C_ACCENT, border_alpha);
    if (animate) {
        uint32_t cycle = w + 116u;
        uint32_t head = (anim_age * 24u) % cycle;
        int32_t shine_x = (int32_t)x + (int32_t)head - 116;
        uint32_t shine_w = 116u;
        if (shine_x < (int32_t)x) {
            shine_w -= (uint32_t)((int32_t)x - shine_x);
            shine_x = (int32_t)x;
        }
        if ((uint32_t)shine_x + shine_w > x + w)
            shine_w = x + w - (uint32_t)shine_x;
        if (shine_w)
            gui_blend_rect((uint32_t)shine_x, y, shine_w, 2u,
                           gui_color(226u, 201u, 255u), 230u);
    }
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
    gui_text(x + 48u, y + 14u, "NebulaOS", 100u, 1, C_TEXT);
    gui_text_centered(x, y + 13u, w, "N E B U L A    /    F I L E S", 1,
                      window_manager_focused_id() == g_file_manager_window_id
                          ? C_TEXT : C_MUTED);

    /* Minimize control (left of the close control) */
    gui_box(x + w - 68u, y + 8u, 24u, 24u, 4u, C_LINE, C_TITLE);
    gui_fill(x + w - 62u, y + 21u, 12u, 2u, C_MUTED);

    /* Close control */
    gui_box(x + w - 36u, y + 8u, 24u, 24u, 4u, C_DANGER, C_TITLE);
    gui_cross(x + w - 29u, y + 16u, C_DANGER);

    /* Toolbar: back, forward, path, search */
    gui_round_rect(x + 18u, y + 56u, 28u, 26u, 6u,
                   g_file_manager_history_index > 0 ? C_HOVER : C_WINDOW);
    gui_chevron(x + 27u, y + 64u, 0,
                g_file_manager_history_index > 0 ? C_TEXT : C_LINE);
    gui_round_rect(x + 70u, y + 56u, 28u, 26u, 6u,
                   g_file_manager_history_index + 1 <
                           g_file_manager_history_count ? C_HOVER : C_WINDOW);
    gui_chevron(x + 79u, y + 64u, 1,
                g_file_manager_history_index + 1 <
                        g_file_manager_history_count ? C_TEXT : C_LINE);
    gui_fill(x + 113u, y + 61u, 1u, 14u, C_LINE);
    gui_box(x + 128u, y + 55u,
            w - (g_file_picker_active ? 440u : 388u), 28u, 7u,
            C_LINE, C_FIELD);
    fm_crumb_draw(x + 134u, y + 60u,
                  w - (g_file_picker_active ? 452u : 400u));
    if (g_file_picker_active) {
        gui_box(x + w - 314u, y + 55u, 44u, 28u, 7u,
                C_ACCENT, C_FIELD);
        gui_text_centered(x + w - 314u, y + 61u, 44u, "OPEN", 1, C_TEXT);
    }
    {
        uint32_t search_x = x + w - 260u;
        gui_box(search_x, y + 55u, 240u, 28u, 7u,
                g_file_manager_search_active ? C_ACCENT : C_LINE, C_FIELD);
        gui_round_rect(search_x + 9u, y + 63u, 10u, 10u, 5u, C_MUTED);
        gui_round_rect(search_x + 11u, y + 65u, 6u, 6u, 3u, C_FIELD);
        gui_fill(search_x + 17u, y + 71u, 3u, 3u, C_MUTED);
        gui_fill(search_x + 19u, y + 73u, 3u, 3u, C_MUTED);
        if (g_file_manager_search_length) {
            gui_text(search_x + 28u, y + 60u, g_file_manager_search,
                     182u, 0, C_TEXT);
            gui_cross(search_x + 219u, y + 65u, C_MUTED);
        } else {
            gui_text(search_x + 28u, y + 60u, "Search...", 182u, 0, C_MUTED);
        }
    }

    file_manager_content_layout(x, y, w, h, &sidebar_w, &content_x,
                                &content_y, &content_w, &details_x,
                                &show_details);
    content_h = h - 162u;

    /* Sidebar */
    sidebar_x = x + 16u;
    sidebar_y = y + 116u;
    gui_blend_rect(sidebar_x, sidebar_y, sidebar_w, content_h,
                   gui_color(29u, 14u, 48u), 54u);
    gui_blend_rect(sidebar_x, sidebar_y, sidebar_w, 1u, C_LINE, 190u);
    gui_blend_rect(sidebar_x, sidebar_y + content_h - 1u, sidebar_w, 1u,
                   C_LINE, 190u);
    gui_blend_rect(sidebar_x, sidebar_y, 1u, content_h, C_LINE, 190u);
    gui_blend_rect(sidebar_x + sidebar_w - 1u, sidebar_y, 1u, content_h,
                   C_LINE, 190u);
    gui_text(sidebar_x + 14u, sidebar_y + 11u, "PLACES", sidebar_w - 28u,
             1, C_MUTED);
    {
        for (i = 0; i < file_manager_place_fit(h); ++i) {
            uint32_t py = sidebar_y + 38u + i * 36u;
            int active = strcmp(g_file_manager_path,
                                fm_place_path(i)) == 0;
            int drop = g_drag_state == 2 && g_drag_hover_kind == 2 &&
                       g_drag_hover_id == (int)i;
            if (drop) {
                gui_fill(sidebar_x + 6u, py - 5u, sidebar_w - 12u, 30u,
                         C_SELECT);
                gui_brackets(sidebar_x + 6u, py - 5u, sidebar_w - 12u, 30u,
                             C_ACCENT);
            }
            if (active) {
                gui_fill(sidebar_x + 6u, py - 5u,
                                      sidebar_w - 12u, 30u, C_SELECT);
                gui_fill(sidebar_x + 6u, py - 5u, 2u, 30u,
                                      C_ACCENT);
            }
            if (!icon_draw_named(file_manager_place_icon(i), sidebar_x + 14u,
                                 py - 3u, 24u, 24u))
                gui_round_rect(sidebar_x + 19u, py + 6u, 8u, 8u, 4u,
                               active ? C_ACCENT : C_LINE);
            gui_text(sidebar_x + 44u, py + 2u, fm_place_name(i),
                     sidebar_w - 48u, 0, C_TEXT);
        }
    }

    thumbnail_new_frame();
    /* File grid */
    gui_blend_rect(content_x, content_y, content_w, content_h,
                   gui_color(23u, 10u, 40u), 42u);
    gui_blend_rect(content_x, content_y, content_w, 1u, C_LINE, 170u);
    gui_blend_rect(content_x, content_y + content_h - 1u, content_w, 1u,
                   C_LINE, 170u);
    gui_blend_rect(content_x, content_y, 1u, content_h, C_LINE, 170u);
    gui_blend_rect(content_x + content_w - 1u, content_y, 1u, content_h,
                   C_LINE, 170u);
    gui_stars(content_x + 4u, content_y + 74u, content_w - 24u, content_h - 78u);
    fm_draw_tabs(content_x, content_y, content_w);
    if (g_zip_mode)
        fm_zip_strip_draw(content_x, content_y + 78u, content_w);
    gui_fill(content_x + 10u, content_y + 50u, content_w - 20u,
                          1u, C_LINE);

    file_manager_grid_metrics(content_w, content_h - 78u - fm_zip_strip_h(), &columns, &rows,
                              &cell_w, &cell_h, &capacity);
    if (capacity > (uint32_t)g_file_manager_visible_count)
        capacity = (uint32_t)g_file_manager_visible_count;
    file_manager_clamp_scroll(capacity);
    g_fm_columns = columns;
    g_fm_capacity = capacity ? capacity : 1u;
    scroll_max = file_manager_scroll_max(capacity);
    grid_top = content_y + 78u + fm_zip_strip_h();
    grid_h = content_h - 78u - fm_zip_strip_h();

    for (i = 0; i < capacity; ++i) {
        uint32_t item_index = g_file_manager_scroll_offset + i;
        uint32_t card_x = content_x + 4u + (i % columns) * cell_w;
        uint32_t card_y = grid_top + 2u + (i / columns) * cell_h;
        uint32_t card_w = cell_w > 8u ? cell_w - 8u : cell_w;
        fs_dirent_t *entry =
            &g_file_manager_entries[g_file_manager_visible[item_index]];
        int selected = item_index == (uint32_t)g_file_manager_selected ||
                       g_sel[g_file_manager_visible[item_index]] ||
                       (g_drag_state == 2 && g_drag_hover_kind == 1 &&
                        g_drag_hover_id == (int)item_index);
        uint32_t behind = selected ? C_SELECT : C_SURFACE;
        if (selected)
            {
            gui_fill(card_x, card_y, card_w, cell_h - 8u,
                                  C_SELECT);
            gui_brackets(card_x, card_y, card_w, cell_h - 8u, C_ACCENT);
        }
        if (g_fm_list) {
            char size_text[24];
            uint32_t ry = card_y + 2u;
            if (entry->type == FS_TYPE_DIR) {
                gui_fill(card_x + 12u, ry + 1u, 8u, 4u, C_ACCENT);
                gui_round_rect(card_x + 12u, ry + 3u, 20u, 14u, 3u, C_ACCENT);
                strcpy(size_text, "Folder");
            } else {
                gui_round_rect(card_x + 14u, ry, 14u, 18u, 3u,
                               gui_color(66u, 62u, 82u));
                gui_round_rect(card_x + 15u, ry + 1u, 12u, 16u, 2u,
                               gui_color(15u, 15u, 21u));
                gui_fill(card_x + 18u, ry + 7u, 6u, 1u, C_MUTED);
                gui_fill(card_x + 18u, ry + 11u, 6u, 1u, C_MUTED);
                if (entry->size >= 1024u * 1024u)
                    gui_format_uint(entry->size / (1024u * 1024u), " MB", size_text);
                else if (entry->size >= 1024u)
                    gui_format_uint(entry->size / 1024u, " KB", size_text);
                else
                    gui_format_uint(entry->size, " B", size_text);
            }
            gui_text(card_x + 44u, card_y + 2u, entry->name,
                     card_w > 230u ? card_w - 210u : 60u, 0, C_TEXT);
            gui_text(card_x + (card_w > 170u ? card_w - 130u : 4u), card_y + 2u,
                     size_text, 120u, 0, C_MUTED);
        } else {
            if (entry->type == FS_TYPE_DIR) {
                const char *icon_name = file_manager_directory_icon(entry->name);
                uint32_t icon_x = card_x + (card_w - 72u) / 2u;
                if (!icon_draw_named(icon_name, icon_x, card_y + 4u, 72u, 72u))
                    gui_folder_icon(card_x + (card_w - 56u) / 2u, card_y + 16u,
                                    entry->name);
            }
            else
                file_manager_item_icon(card_x + card_w / 2u, card_y + 15u,
                                       behind, entry);
            gui_text_centered(card_x + 6u, card_y + 80u, card_w - 12u,
                              entry->name, 0, C_TEXT);
        }
    }

    if (g_drag_state == 4) {
        int bx0 = g_band_x0 < g_band_x1 ? g_band_x0 : g_band_x1;
        int bx1 = g_band_x0 < g_band_x1 ? g_band_x1 : g_band_x0;
        int by0 = g_band_y0 < g_band_y1 ? g_band_y0 : g_band_y1;
        int by1 = g_band_y0 < g_band_y1 ? g_band_y1 : g_band_y0;
        int gx0 = (int)content_x + 4, gx1 = (int)(content_x + content_w) - 16;
        int gy0 = (int)grid_top, gy1 = (int)(grid_top + grid_h);
        if (bx0 < gx0) bx0 = gx0;
        if (bx1 > gx1) bx1 = gx1;
        if (by0 < gy0) by0 = gy0;
        if (by1 > gy1) by1 = gy1;
        if (bx1 > bx0 + 1 && by1 > by0 + 1) {
            gui_fill((uint32_t)bx0, (uint32_t)by0, (uint32_t)(bx1 - bx0), 1u, C_ACCENT);
            gui_fill((uint32_t)bx0, (uint32_t)(by1 - 1), (uint32_t)(bx1 - bx0), 1u, C_ACCENT);
            gui_fill((uint32_t)bx0, (uint32_t)by0, 1u, (uint32_t)(by1 - by0), C_ACCENT);
            gui_fill((uint32_t)(bx1 - 1), (uint32_t)by0, 1u, (uint32_t)(by1 - by0), C_ACCENT);
        }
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

    gui_format_uint((uint32_t)g_file_manager_visible_count,
                    g_file_manager_visible_count == 1 ? " item" : " items",
                    count_text);
    /* Compact status strip, matching the reference window footer. */
    gui_fill(x + 1u, y + h - 42u, w - 2u, 1u, C_LINE);
    if (g_job.active)
        fm_job_draw(x, y, w, h);
    else {
        gui_round_rect(x + 18u, y + h - 29u, 10u, 10u, 5u, C_ACCENT);
        gui_text(x + 36u, y + h - 30u, count_text, 82u, 0, C_TEXT);
        gui_fill(x + 112u, y + h - 31u, 1u, 13u, C_LINE);
        gui_text(x + 124u, y + h - 30u,
                 g_file_picker_active ? "Choose a file, then press OPEN"
                                      : g_file_manager_status,
                 w - 330u, 0, C_MUTED);
        gui_round_rect(x + w - 177u, y + h - 29u, 13u, 13u, 6u, C_ACCENT);
        gui_round_rect(x + w - 174u, y + h - 27u, 10u, 9u, 4u, C_WINDOW);
        gui_text(x + w - 154u, y + h - 30u,
                 "NebulaOS File Manager", 140u, 0, C_TEXT);
    }

    if (g_drag_state == 2)
        fm_drag_ghost(x, y, w, h);
    if (g_file_manager_context_open)
        file_manager_draw_context_menu();
    if (g_file_manager_create_kind)
        file_manager_draw_create_dialog();
    if (g_viewer_open)
        file_manager_draw_viewer();
}

/*
 * Compositor
 *
 * Any part of the screen is redrawn the same way: the area is cut into strips,
 * each strip is composed in RAM (wallpaper, top bar, dock, taskbar, then every
 * visible window from the bottom one up) and then copied to the screen in one
 * go. Nothing is ever drawn to the screen piece by piece, so there is no
 * flicker, and windows always overlap in the order of their z value.
 */
#define COMP_W 1280u
#define COMP_H 24u

static uint32_t g_comp[COMP_W * COMP_H];

#if defined(__i386__)
#define DESKTOP_IRQ_SAVE(flags) \
    __asm__ volatile("pushf; pop %0; cli" : "=r"(flags) : : "memory")
#define DESKTOP_IRQ_RESTORE(flags) \
    __asm__ volatile("push %0; popf" : : "r"(flags) : "memory", "cc")
#else
#define DESKTOP_IRQ_SAVE(flags) ((void)((flags) = 0u))
#define DESKTOP_IRQ_RESTORE(flags) ((void)(flags))
#endif

/* ---------- desktop icons ---------- */

#define DI_X      16u
#define DI_W      76u
#define DI_H      86u
#define DI_ICON   48u

/* To add an icon: one line here, and its BMP in assets/Desktop/icon/.
 * A null path opens the terminal, otherwise Files opens at that folder. */
static const struct {
    const char *label, *icon, *path;
} desktop_icons[] = {
    { "Home",     "home",     "/home" },
    { "Terminal", "terminal", NULL },
    { "Trash",    "trash",    FM_TRASH },
};
#define DI_COUNT ((uint32_t)(sizeof(desktop_icons) / sizeof(desktop_icons[0])))

static uint32_t di_top(uint32_t i)
{
    return framebuffer_top_bar_height() + 14u + i * DI_H;
}

static void desktop_draw_icons(void)
{
    if (!g_settings.show_icons)
        return;
    uint32_t i, shadow = gui_color(4u, 2u, 12u), white = gui_color(240u, 236u, 255u);

    for (i = 0u; i < DI_COUNT; ++i) {
        uint32_t y = di_top(i), ix = DI_X + (DI_W - DI_ICON) / 2u;
        if (!icon_draw_named(desktop_icons[i].icon, ix, y, DI_ICON, DI_ICON))
            gui_box(ix, y, DI_ICON, DI_ICON, 12u, C_ACCENT, C_SELECT);
        /* a shadow keeps the label readable on a bright wallpaper */
        gui_text_centered(DI_X + 1u, y + DI_ICON + 7u, DI_W,
                          desktop_icons[i].label, 0, shadow);
        gui_text_centered(DI_X, y + DI_ICON + 6u, DI_W,
                          desktop_icons[i].label, 0, white);
    }
}

/* the icon under the pointer, or -1 */
static int desktop_icon_at(uint32_t px, uint32_t py)
{
    uint32_t i;
    if (!g_settings.show_icons)
        return -1;
    for (i = 0u; i < DI_COUNT; ++i)
        if (px >= DI_X && px < DI_X + DI_W &&
            py >= di_top(i) && py < di_top(i) + DI_H - 6u)
            return (int)i;
    return -1;
}

static void desktop_draw_backdrop(void)
{
    if (!wallpaper_draw())
        framebuffer_draw_background();
    framebuffer_draw_desktop_shell();
    window_manager_draw_taskbar();
    framebuffer_draw_notify_card();
    /* the logo sits over the planet of the built-in wallpaper */
    if (g_settings.show_logo && wallpaper_active() &&
        framebuffer_get_width() >= 800u)
        (void)icon_draw_named("brand",
                              framebuffer_get_width() * 53u / 100u - 120u,
                              framebuffer_get_height() * 22u / 100u,
                              240u, 170u);
    desktop_draw_icons();
}

/* three small dots in the bottom-right corner: the resize handle */
static void desktop_draw_grip(uint32_t id)
{
    wm_rect_t r;
    uint32_t color, i;
    if (window_manager_is_maximized(id) || window_manager_get_rect(id, &r) != 0 ||
        r.w < 60u || r.h < 60u)
        return;
    color = framebuffer_rgb(118u, 136u, 172u);
    for (i = 0u; i < 3u; ++i) {
        framebuffer_fill_rect(r.x + r.w - 6u - i * 4u, r.y + r.h - 6u, 2u, 2u, color);
        if (i >= 1u)
            framebuffer_fill_rect(r.x + r.w - 6u, r.y + r.h - 6u - i * 4u, 2u, 2u, color);
        if (i >= 2u)
            framebuffer_fill_rect(r.x + r.w - 10u, r.y + r.h - 10u, 2u, 2u, color);
    }
}

/* While a window is dragged to a screen edge: a tinted outline of where it
 * will land when the button is released. */
static wm_snap_t g_snap_zone;

static void desktop_draw_snap_preview(void)
{
    wm_rect_t r;
    uint32_t tx, ty, tw, th, x0, y0, x1, y1, x, y, edge_color;
    if (g_snap_zone == WM_SNAP_NONE ||
        window_manager_snap_rect(g_snap_zone, &r) != 0)
        return;
    if (framebuffer_target_rect(&tx, &ty, &tw, &th)) {
        x0 = r.x > tx ? r.x : tx;
        y0 = r.y > ty ? r.y : ty;
        x1 = r.x + r.w < tx + tw ? r.x + r.w : tx + tw;
        y1 = r.y + r.h < ty + th ? r.y + r.h : ty + th;
    } else {
        x0 = r.x; y0 = r.y; x1 = r.x + r.w; y1 = r.y + r.h;
    }
    edge_color = framebuffer_rgb(45u, 218u, 255u);
    for (y = y0; y < y1; ++y)
        for (x = x0; x < x1; ++x) {
            int on_edge = x < r.x + 3u || x + 3u >= r.x + r.w ||
                          y < r.y + 3u || y + 3u >= r.y + r.h;
            gui_blend_pixel(x, y, edge_color, on_edge ? 200u : 46u);
        }
}

/* ---- Alt+Tab switcher -----------------------------------------------------
 * While Alt is held, a strip in the middle of the screen lists the windows,
 * most recently used first. Each Tab moves the selection (Shift+Tab goes the
 * other way); letting go of Alt switches to the selected window, Esc or a
 * click cancels. */
/* commint: the open windows as live previews, while Alt is held */
#define SWITCH_PAD    14u
#define SWITCH_GAP    10u
#define SWITCH_HEAD   28u
#define SWITCH_CARD_W 184u
#define SWITCH_CARD_H 150u
#define SWITCH_THUMB_H 105u
#define SWITCH_RISE   24u                /* how far the panel slides up */
#define SWITCH_OPEN_TICKS  16u           /* 160 ms */
#define SWITCH_SLIDE_TICKS 12u
static int g_switch_active;
static uint32_t g_switch_ids[WINDOW_MANAGER_MAX_WINDOWS];
static uint32_t g_switch_count, g_switch_sel;
static uint32_t *g_switch_thumb[WINDOW_MANAGER_MAX_WINDOWS];
static uint32_t g_switch_thumb_w[WINDOW_MANAGER_MAX_WINDOWS];
static uint32_t g_switch_thumb_h[WINDOW_MANAGER_MAX_WINDOWS];
static uint32_t g_switch_opened, g_switch_moved;    /* PIT ticks */
static uint32_t g_switch_from_x, g_switch_frame;
static uint32_t *g_switch_under;    /* the desktop behind the panel, kept so a
                                     * frame does not redraw every window */
static wm_rect_t g_switch_area;
static int g_switch_moving;

/* the strip's rectangle and the width of one card */
static void desktop_draw_one(const wm_window_t *w);
static void desktop_draw_switcher(void);

static void desktop_switch_layout(wm_rect_t *panel, uint32_t *card_w)
{
    uint32_t sw = framebuffer_get_width(), sh = framebuffer_get_height();
    uint32_t n = g_switch_count ? g_switch_count : 1u;
    uint32_t cw = SWITCH_CARD_W;
    uint32_t avail = sw > 40u ? sw - 40u : sw;
    uint32_t fixed = 2u * SWITCH_PAD + (n - 1u) * SWITCH_GAP;
    uint32_t total = fixed + n * cw;
    if (total > avail) {                    /* many windows on a small screen */
        cw = avail > fixed ? (avail - fixed) / n : 60u;
        if (cw < 60u) cw = 60u;
        total = fixed + n * cw;
    }
    panel->w = total;
    panel->h = SWITCH_CARD_H + 2u * SWITCH_PAD + SWITCH_HEAD;
    panel->x = sw > total ? (sw - total) / 2u : 0u;
    panel->y = sh > panel->h ? (sh - panel->h) / 2u : 0u;
    *card_w = cw;
}

static int desktop_switch_info(uint32_t id, wm_window_t *out)
{
    uint32_t i;
    for (i = 0u; i < window_manager_count(); ++i)
        if (window_manager_get_at(i, out) == 0 && out->id == id)
            return 1;
    return 0;
}

/* fast at first, settling at the end: 0..256 */
static uint32_t switch_ease(uint32_t since, uint32_t length)
{
    uint32_t age = pit_get_ticks() - since, left;
    if (age >= length)
        return 256u;
    left = (length - age) * 256u / length;
    return 256u - left * left / 256u;
}

static uint32_t switch_card_x(const wm_rect_t *p, uint32_t cw, uint32_t i)
{
    return p->x + SWITCH_PAD + i * (cw + SWITCH_GAP);
}

/* where the highlight is now, on its way to the selected card */
static uint32_t switch_highlight_x(const wm_rect_t *p, uint32_t cw)
{
    int32_t to = (int32_t)switch_card_x(p, cw, g_switch_sel);
    int32_t from = (int32_t)g_switch_from_x;
    return (uint32_t)(from + (to - from) *
           (int32_t)switch_ease(g_switch_moved, SWITCH_SLIDE_TICKS) / 256);
}

static void desktop_draw_switcher(void)
{
    wm_rect_t p;
    uint32_t cw, i, rise, hx;
    if (!g_switch_active || !g_switch_count)
        return;
    desktop_switch_layout(&p, &cw);
    rise = SWITCH_RISE * (256u - switch_ease(g_switch_opened,
                                             SWITCH_OPEN_TICKS)) / 256u;
    p.y += rise;
    gui_box(p.x, p.y, p.w, p.h, 12u, C_LINE, gui_color(9u, 11u, 18u));
    gui_text(p.x + SWITCH_PAD, p.y + 10u, "commint", p.w - 2u * SWITCH_PAD,
             1, C_ACCENT);
    hx = switch_highlight_x(&p, cw);
    for (i = 0u; i < g_switch_count; ++i) {
        uint32_t x = switch_card_x(&p, cw, i);
        uint32_t y = p.y + SWITCH_HEAD + SWITCH_PAD;
        gui_box(x, y, cw, SWITCH_CARD_H, 9u, C_LINE, C_FIELD);
    }
    gui_box(hx - 3u, p.y + SWITCH_HEAD + SWITCH_PAD - 3u, cw + 6u,
            SWITCH_CARD_H + 6u, 11u, C_ACCENT, C_SELECT);
    for (i = 0u; i < g_switch_count; ++i) {
        wm_window_t win;
        uint32_t x = switch_card_x(&p, cw, i);
        uint32_t y = p.y + SWITCH_HEAD + SWITCH_PAD;
        int selected = i == g_switch_sel;
        const char *icon;
        if (!desktop_switch_info(g_switch_ids[i], &win))
            continue;
        icon = win.type == WM_WINDOW_FILES ? "files" :
               win.type == WM_WINDOW_CALCULATOR ? "calculator" :
               win.type == WM_WINDOW_DOCS ? "docs" :
               win.type == WM_WINDOW_CLOCK ? "clock" :
               win.type == WM_WINDOW_SETTINGS ? "settings" :
               (uint32_t)win.type >= API_WINDOW_BASE ? "window" : "terminal";
        if (g_switch_thumb[i]) {
            uint32_t tw = g_switch_thumb_w[i], th = g_switch_thumb_h[i];
            uint32_t tx = x + (cw - tw) / 2u;
            uint32_t ty = y + 8u + (SWITCH_THUMB_H - th) / 2u, px, py;
            if (framebuffer_visible(tx, ty, tw, th))
                for (py = 0u; py < th; ++py)
                    for (px = 0u; px < tw; ++px)
                        framebuffer_put_pixel(tx + px, ty + py,
                                              g_switch_thumb[i][py * tw + px]);
            if (win.minimized) {
                gui_blend_rect(tx, ty, tw, th, C_FIELD, 140u);
                gui_text_centered(tx, ty + th / 2u - 8u, tw, "minimized", 1,
                                  C_TEXT);
            }
        } else {
            (void)icon_draw_named(icon, x + (cw - 36u) / 2u, y + 40u, 36u, 36u);
        }
        (void)icon_draw_named(icon, x + 8u, y + SWITCH_CARD_H - 28u, 18u, 18u);
        gui_text(x + 32u, y + SWITCH_CARD_H - 27u, win.title, cw - 40u,
                 selected, selected ? C_TEXT : C_MUTED);
    }
}

/* A small picture of one window, drawn alone into the compositor strip and
 * averaged down. NULL (no memory) leaves the card with its icon. */
static uint32_t *switch_preview(const wm_window_t *win, uint32_t max_w,
                                uint32_t *out_w, uint32_t *out_h)
{
    uint32_t sw = framebuffer_get_width(), sh = framebuffer_get_height();
    uint32_t ww, wh, tw, th, *thumb, *sum, *c, bx, by, x, y, i;

    if (win->x >= sw || win->y >= sh || !win->w || !win->h)
        return NULL;
    ww = win->w < sw - win->x ? win->w : sw - win->x;
    wh = win->h < sh - win->y ? win->h : sh - win->y;
    tw = max_w;
    th = wh * tw / ww;
    if (th > SWITCH_THUMB_H) {
        th = SWITCH_THUMB_H;
        tw = ww * th / wh;
    }
    if (!tw || !th || tw > ww || th > wh)
        return NULL;
    thumb = (uint32_t *)kmalloc(tw * th * 4u);
    sum = (uint32_t *)kmalloc(tw * th * 16u);   /* r, g, b, count */
    if (!thumb || !sum) {
        if (thumb) kfree(thumb);
        if (sum) kfree(sum);
        return NULL;
    }
    for (i = 0u; i < tw * th * 4u; ++i)
        sum[i] = 0u;
    for (by = 0u; by < wh; by += COMP_H) {
        uint32_t bh = wh - by < COMP_H ? wh - by : COMP_H;
        for (bx = 0u; bx < ww; bx += COMP_W) {
            uint32_t bw = ww - bx < COMP_W ? ww - bx : COMP_W;
            framebuffer_target_begin(g_comp, win->x + bx, win->y + by, bw, bh);
            gui_fill(win->x + bx, win->y + by, bw, bh, C_WINDOW);
            desktop_draw_one(win);
            framebuffer_target_end();
            for (y = 0u; y < bh; ++y)
                for (x = 0u; x < bw; ++x) {
                    uint32_t v = g_comp[y * bw + x];
                    c = sum + ((by + y) * th / wh * tw + (bx + x) * tw / ww) * 4u;
                    c[0] += (v >> 16) & 0xFFu;
                    c[1] += (v >> 8) & 0xFFu;
                    c[2] += v & 0xFFu;
                    ++c[3];
                }
        }
    }
    for (i = 0u; i < tw * th; ++i) {
        c = sum + i * 4u;
        thumb[i] = c[3] ? ((c[0] / c[3]) << 16) | ((c[1] / c[3]) << 8) |
                          (c[2] / c[3]) : 0u;
    }
    kfree(sum);
    *out_w = tw;
    *out_h = th;
    return thumb;
}

/* ---------- start menu ---------- */

#define SM_W        460u
#define SM_H        410u
#define SM_X        16u
#define SM_HEAD     78u
#define SM_SIDE     150u
#define SM_ITEM_H   42u
#define SM_COLS     3u
#define SM_CELL_W   100u
#define SM_CELL_H   86u
#define SM_GRID_X   (SM_SIDE + 5u)
#define SM_GRID_Y   (SM_HEAD + 10u)
#define SM_BUILTIN  7u              /* the system apps listed below */
#define SM_MAX      (SM_BUILTIN + UI_APP_MAX)
#define SM_APPS     g_sm_count      /* grows with ui_app_register() */
#define SM_MORE     SM_MAX          /* grid cell that turns the page */
#define SM_PER_PAGE 9u
#define SM_QUERY    20u

enum { SM_ALL, SM_FAVORITES, SM_RECENT, SM_SETTINGS, SM_POWER, SM_PAGES };

/* same order as the dock */
static uint32_t g_sm_count = SM_BUILTIN;
static uint32_t g_sm_first;        /* apps before the page shown */
static const char *sm_names[SM_MAX] = {
    "Files", "Terminal", "Notes", "Images", "Calculator", "Docs", "Clock"
};
static const char *sm_icons[SM_MAX] = {
    "files", "terminal", "notes", "images", "calculator", "docs", "clock"
};
static const char *const sm_pages[SM_PAGES] = {
    "All Apps", "Favorites", "Recent", "Settings", "Power"
};
static int g_menu_open;
static uint32_t g_menu_page;
static char g_menu_query[SM_QUERY];
static uint32_t g_menu_query_len;
/* favorites are kept on disk, the recent list lasts until reboot */
static uint8_t g_menu_favorite[SM_MAX] = { 1u, 1u };
static uint32_t g_menu_recent[SM_MAX], g_menu_recent_n;

/* append the apps registered through the SDK */
static void sm_apps_init(void)
{
    static int done;
    int i;
    if (done)
        return;
    done = 1;
    for (i = 0; i < ui_app_count() && g_sm_count < SM_MAX; ++i) {
        sm_names[g_sm_count] = ui_app_get(i)->name;
        sm_icons[g_sm_count] = "window";
        ++g_sm_count;
    }
}

static int sm_visible(uint32_t app, int searching)
{
    const ui_app_t *a;
    if (app < SM_BUILTIN)
        return 1;
    a = ui_app_get((int)(app - SM_BUILTIN));
    return a && (searching ? a->in_search : a->in_menu);
}

/* favorites file key: registered apps share an icon, so use their name */
static const char *sm_key(uint32_t app)
{
    return app < SM_BUILTIN ? sm_icons[app] : sm_names[app];
}

static uint32_t sm_top(void)
{
    uint32_t dock = framebuffer_dock_top();
    return dock > SM_H + 10u ? dock - SM_H - 10u : 0u;
}

static int sm_name_matches(const char *name)
{
    for (; *name; ++name) {
        uint32_t k = 0u;
        while (k < g_menu_query_len && name[k] &&
               file_manager_lower_ascii(name[k]) ==
               file_manager_lower_ascii(g_menu_query[k]))
            ++k;
        if (k == g_menu_query_len)
            return 1;
    }
    return 0;
}

/* the apps shown in the grid: search results, or those of the current page */
static uint32_t sm_matches(uint32_t *out)
{
    uint32_t i, n = 0u;
    sm_apps_init();
    if (g_menu_query_len) {
        for (i = 0u; i < SM_APPS; ++i)
            if (sm_visible(i, 1) && sm_name_matches(sm_names[i]))
                out[n++] = i;
    } else if (g_menu_page == SM_ALL || g_menu_page == SM_FAVORITES) {
        for (i = 0u; i < SM_APPS; ++i)
            if (sm_visible(i, 0) && (g_menu_page == SM_ALL || g_menu_favorite[i]))
                out[n++] = i;
    } else if (g_menu_page == SM_RECENT) {
        for (i = 0u; i < g_menu_recent_n; ++i)
            out[n++] = g_menu_recent[i];
    }
    if (n > SM_PER_PAGE) {          /* 8 apps and a "More" cell */
        uint32_t k;
        if (g_sm_first >= n)
            g_sm_first = 0u;
        for (k = 0u; k < SM_PER_PAGE - 1u && g_sm_first + k < n; ++k)
            out[k] = out[g_sm_first + k];
        out[k] = SM_MORE;
        return k + 1u;
    }
    return n;
}

static void sm_remember(uint32_t app)
{
    uint32_t i, j;
    for (i = 0u; i < g_menu_recent_n && g_menu_recent[i] != app; ++i)
        ;
    if (i == g_menu_recent_n && g_menu_recent_n < SM_APPS)
        ++g_menu_recent_n;
    for (j = i; j > 0u; --j)
        g_menu_recent[j] = g_menu_recent[j - 1u];
    g_menu_recent[0] = app;
}

/* The system wallpaper under a rounded panel, darkened. The sidebar gets
 * lighter towards the bottom so the landscape shows through. */
static void sm_background(uint32_t top)
{
    uint32_t bw = 0u, bh = 0u, factor = 1u, px, py, r = 18u;
    const uint32_t *wall = wallpaper_buffer(&bw, &bh, &factor);
    uint32_t tint = gui_color(12u, 6u, 34u), edge = gui_color(104u, 70u, 190u);

    if (!wallpaper_active() || !factor)
        wall = NULL;
    for (py = 0u; py < SM_H; ++py) {
        if (!framebuffer_visible(SM_X, top + py, SM_W, 1u))
            continue;
        for (px = 0u; px < SM_W; ++px) {
            uint32_t cx = px < r ? r - px : px >= SM_W - r ? px - (SM_W - r - 1u) : 0u;
            uint32_t cy = py < r ? r - py : py >= SM_H - r ? py - (SM_H - r - 1u) : 0u;
            uint32_t sx = SM_X + px, sy = top + py, under = tint, alpha;
            if (cx * cx + cy * cy > r * r)
                continue;
            if (wall && sx / factor < bw && sy / factor < bh)
                under = wall[(sy / factor) * bw + sx / factor];
            if (px < SM_SIDE && py > SM_HEAD)
                alpha = 215u - (py - SM_HEAD) * 180u / (SM_H - SM_HEAD);
            else
                alpha = 220u;
            framebuffer_put_pixel(sx, sy, under);
            gui_blend_pixel(sx, sy, tint, alpha);
            if (px == 0u || py == 0u || px == SM_W - 1u || py == SM_H - 1u ||
                (cx && cy && cx * cx + cy * cy > (r - 1u) * (r - 1u)))
                gui_blend_pixel(sx, sy, edge, 230u);
        }
    }
}

/* Is the point inside sidebar glyph `kind`? Units are quarter pixels around
 * the centre of an 18 x 18 icon. */
static int sm_inside(uint32_t kind, int x, int y)
{
    int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, d = x * x + y * y;

    if (kind == SM_ALL)
        return ax >= 5 && ax <= 32 && ay >= 5 && ay <= 32;
    if (kind == SM_FAVORITES) {
        static const int sx[10] = { 0, 9, 36, 14, 23, 0, -23, -14, -36, -9 };
        static const int sy[10] = { -36, -12, -11, 5, 31, 15, 31, 5, -11, -12 };
        int i, j, in = 0;
        for (i = 0, j = 9; i < 10; j = i++)
            if ((sy[i] > y) != (sy[j] > y) &&
                x < (sx[j] - sx[i]) * (y - sy[i]) / (sy[j] - sy[i]) + sx[i])
                in = !in;
        return in;
    }
    if (kind == SM_RECENT)
        return d <= 34 * 34 &&
               !((ax <= 4 && y <= 3 && y >= -22) || (x >= 0 && x <= 18 && ay <= 4));
    if (kind == SM_SETTINGS) {
        int diag = ax > ay ? ax - ay : ay - ax;
        if (d < 11 * 11)
            return 0;
        return d <= 26 * 26 || (d <= 36 * 36 && (ax <= 6 || ay <= 6 || diag <= 8));
    }
    if (ax <= 4 && y <= -2 && y >= -36)
        return 1;
    return d >= 22 * 22 && d <= 31 * 31 && !(y < 0 && ax < 13);
}

static void sm_glyph(uint32_t kind, uint32_t cx, uint32_t cy, uint32_t color)
{
    int x, y, i, j;
    for (y = -10; y < 10; ++y)
        for (x = -10; x < 10; ++x) {
            uint32_t hits = 0u;
            for (i = 0; i < 4; ++i)
                for (j = 0; j < 4; ++j)
                    hits += (uint32_t)sm_inside(kind, x * 4 + i, y * 4 + j);
            if (hits)
                gui_blend_pixel(cx + (uint32_t)x, cy + (uint32_t)y, color,
                                hits * 255u / 16u);
        }
}

#define SM_FAV_FILE "/etc/nebula/menu.cfg"

/* one favorite per line, by icon key, so reordering the apps keeps them */
static void sm_fav_save(void)
{
    char buf[SM_MAX * 16u];
    uint32_t n = 0u, i, len;

    for (i = 0u; i < SM_APPS; ++i) {
        if (!g_menu_favorite[i])
            continue;
        len = (uint32_t)strlen(sm_key(i));
        memcpy(buf + n, sm_key(i), len);
        n += len;
        buf[n++] = '\n';
    }
    (void)fs_mkdir("/etc");
    (void)fs_mkdir("/etc/nebula");
    (void)fs_write_data(SM_FAV_FILE, buf, (int)n);
}

/* without the file the defaults stay; an empty file means no favorites */
static void sm_fav_load(void)
{
    char buf[SM_MAX * 16u + 1u];
    int fd, n, i, start = 0;
    uint32_t a;

    sm_apps_init();
    fd = fs_open(SM_FAV_FILE);
    if (fd < 1)
        return;
    n = fs_read(fd, buf, (int)sizeof(buf) - 1);
    (void)fs_close(fd);
    if (n < 0)
        return;
    for (a = 0u; a < SM_APPS; ++a)
        g_menu_favorite[a] = 0u;
    for (i = 0; i < n; ++i) {
        if (buf[i] != '\n')
            continue;
        buf[i] = '\0';
        for (a = 0u; a < SM_APPS; ++a)
            if (strcmp(buf + start, sm_key(a)) == 0)
                g_menu_favorite[a] = 1u;
        start = i + 1;
    }
}

static void desktop_draw_start_menu(void)
{
    uint32_t list[SM_MAX], n, i, y, violet, white;

    if (!g_menu_open || !framebuffer_visible(SM_X, sm_top(), SM_W, SM_H))
        return;
    y = sm_top();
    violet = gui_color(96u, 44u, 214u);
    white = gui_color(240u, 236u, 255u);
    sm_background(y);

    /* header */
    gui_box(SM_X + 18u, y + 12u, 54u, 54u, 27u, gui_color(84u, 52u, 170u),
            gui_color(16u, 8u, 42u));
    (void)icon_draw_named("launcher", SM_X + 23u, y + 17u, 44u, 44u);
    gui_text(SM_X + 88u, y + 22u, "Raslen", 200u, 1, white);
    gui_text(SM_X + 88u, y + 43u, "Welcome back!", 200u, 0, C_MUTED);
    sm_glyph(SM_POWER, SM_X + SM_W - 66u, y + 39u, white);
    sm_glyph(SM_SETTINGS, SM_X + SM_W - 28u, y + 39u, white);
    gui_blend_rect(SM_X + 16u, y + SM_HEAD, SM_W - 32u, 1u, white, 40u);
    gui_blend_rect(SM_X + SM_SIDE, y + SM_HEAD + 12u, 1u,
                   SM_H - SM_HEAD - 24u, white, 40u);

    /* sidebar */
    for (i = 0u; i < SM_PAGES; ++i) {
        uint32_t iy = y + SM_GRID_Y + i * SM_ITEM_H;
        if (i == g_menu_page && !g_menu_query_len)
            gui_box(SM_X + 10u, iy, SM_SIDE - 20u, SM_ITEM_H - 4u, 10u,
                    violet, violet);
        sm_glyph(i, SM_X + 30u, iy + 19u, white);
        gui_text(SM_X + 50u, iy + 11u, sm_pages[i], SM_SIDE - 58u,
                 i == g_menu_page, white);
    }

    /* content */
    n = sm_matches(list);
    for (i = 0u; i < n; ++i) {
        uint32_t cx = SM_X + SM_GRID_X + (i % SM_COLS) * SM_CELL_W;
        uint32_t cy = y + SM_GRID_Y + (i / SM_COLS) * SM_CELL_H;
        /* Enter opens the first match while searching */
        if (i == 0u && g_menu_query_len)
            gui_blend_rect(cx + 6u, cy, SM_CELL_W - 12u, SM_CELL_H - 4u,
                           violet, 150u);
        if (list[i] == SM_MORE) {
            gui_box(cx + (SM_CELL_W - 44u) / 2u, cy + 10u, 44u, 44u, 10u,
                    violet, gui_color(38u, 18u, 90u));
            gui_text_centered(cx, cy + 24u, SM_CELL_W, "...", 1, white);
            gui_text_centered(cx, cy + 61u, SM_CELL_W, "More", 0, white);
            continue;
        }
        if (!icon_draw_named(sm_icons[list[i]], cx + (SM_CELL_W - 44u) / 2u,
                             cy + 10u, 44u, 44u))
            gui_box(cx + (SM_CELL_W - 44u) / 2u, cy + 10u, 44u, 44u, 10u,
                    C_ACCENT, C_SELECT);
        gui_text_centered(cx, cy + 61u, SM_CELL_W, sm_names[list[i]], 0, white);
        if (g_menu_page == SM_ALL && g_menu_favorite[list[i]])
            sm_glyph(SM_FAVORITES, cx + SM_CELL_W - 18u, cy + 12u,
                     gui_color(190u, 140u, 255u));
    }
    {
        uint32_t x0 = SM_X + SM_SIDE, w = SM_W - SM_SIDE, mid = y + SM_GRID_Y + 110u;
        if (g_menu_query_len) {
            if (!n)
                gui_text_centered(x0, mid, w, "No app found", 0, C_MUTED);
        } else if (g_menu_page == SM_FAVORITES && !n) {
            gui_text_centered(x0, mid, w, "Right-click an app to add it", 0, C_MUTED);
        } else if (g_menu_page == SM_RECENT && !n) {
            gui_text_centered(x0, mid, w, "Nothing opened yet", 0, C_MUTED);
        } else if (g_menu_page == SM_SETTINGS) {
            sm_glyph(SM_SETTINGS, x0 + w / 2u, mid - 28u, C_ACCENT);
            gui_text_centered(x0, mid, w, "Settings are coming soon", 0, C_MUTED);
        } else if (g_menu_page == SM_POWER) {
            for (i = 0u; i < 2u; ++i) {
                uint32_t by = y + SM_GRID_Y + 40u + i * 62u;
                gui_box(x0 + 40u, by, w - 80u, 48u, 12u, violet,
                        gui_color(38u, 18u, 90u));
                gui_text_centered(x0 + 40u, by + 16u, w - 80u,
                                  i ? "Shut down" : "Restart", 1, white);
            }
        }
    }

    /* search field */
    gui_box(SM_X + SM_GRID_X + 8u, y + SM_H - 48u, 3u * SM_CELL_W - 16u, 34u, 17u,
            g_menu_query_len ? C_ACCENT : gui_color(84u, 52u, 170u),
            gui_color(16u, 8u, 42u));
    gui_text(SM_X + SM_GRID_X + 26u, y + SM_H - 39u,
             g_menu_query_len ? g_menu_query : "Search applications...",
             3u * SM_CELL_W - 52u, 0, g_menu_query_len ? white : C_MUTED);
}

/* ---------- clock / calendar ---------- */

static void desktop_refresh_rects(const wm_rect_t *a, const wm_rect_t *b);

static void clock_fill_cb(int x, int y, int w, int h, unsigned c, int alpha)
{
    uint32_t col = gui_color((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c);
    if (alpha >= 255)
        gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h, col);
    else
        gui_blend_rect((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h,
                       col, (uint32_t)alpha);
}

static void clock_text_cb(int x, int y, const char *s, unsigned c, int bold)
{
    gui_text((uint32_t)x, (uint32_t)y, s, 300u, bold,
             gui_color((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c));
}

static int clock_width_cb(const char *s, int bold)
{
    return (int)gui_text_width(s, bold);
}

static void desktop_clock_now(clock_time_t *out)
{
    rtc_time_t t;
    rtc_read(&t);
    out->year = t.year; out->month = t.month; out->day = t.day;
    out->hour = t.hour; out->min = t.minute; out->sec = t.second;
}

static void desktop_clock_draw(const wm_window_t *win)
{
    const clock_gfx_t gfx = { clock_fill_cb, clock_text_cb, clock_width_cb };
    clock_time_t now;
    desktop_clock_now(&now);
    clock_draw(&g_clock, &now, &gfx, (int)win->x, (int)win->y);
    (void)icon_draw_named("clock", win->x + 12u, win->y + 6u, 28u, 28u);
}

static int desktop_clock_focused(void)
{
    return g_clock_window_id &&
           window_manager_focused_id() == g_clock_window_id &&
           !window_manager_is_minimized(g_clock_window_id);
}

static void desktop_clock_redraw(void)
{
    wm_rect_t r;
    if (window_manager_get_rect(g_clock_window_id, &r) == 0)
        desktop_refresh_rects(&r, NULL);
}

static void desktop_clock_month(int delta)
{
    clock_change_month(&g_clock, delta);
    desktop_clock_redraw();
}

static void desktop_open_clock_window(void)
{
    clock_time_t now;
    wm_rect_t r;
    if (!g_window_manager_initialized) {
        window_manager_init();
        g_window_manager_initialized = 1;
    }
    desktop_clock_now(&now);
    clock_init(&g_clock, &now);
    g_clock_window_id = window_manager_open(WM_WINDOW_CLOCK, "Clock");
    if (g_clock_window_id &&
        window_manager_get_rect(g_clock_window_id, &r) == 0 && !r.w) {
        (void)window_manager_set_rect(g_clock_window_id, 80u, 60u,
                                      (uint32_t)CLOCK_W, (uint32_t)CLOCK_H);
        (void)window_manager_set_min_size(g_clock_window_id,
                                          (uint32_t)CLOCK_W, (uint32_t)CLOCK_H);
    }
}

/* ---------- Browser ---------- */
/* like clock_text_cb, without its 300 px limit (the address bar is wider) */
static void browser_text_cb(int x, int y, const char *s, unsigned c, int bold)
{
    gui_text((uint32_t)x, (uint32_t)y, s, 4000u, bold,
             gui_color((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c));
}

static void browser_image_cb(int x, int y, int w, int h,
                             const unsigned char *rgba, int iw, int ih,
                             int top, int bottom)
{
    int px, py;
    for (py = 0; py < h; ++py) {
        const unsigned char *row;
        if (y + py < top || y + py >= bottom)
            continue;
        row = rgba + (uint32_t)(py * ih / h) * (uint32_t)iw * 4u;
        for (px = 0; px < w; ++px) {
            const unsigned char *p = row + (px * iw / w) * 4;
            uint32_t a = p[3];                  /* blend on the page colour */
            framebuffer_put_pixel((uint32_t)(x + px), (uint32_t)(y + py),
                gui_color((uint8_t)((p[0] * a + 0xf7u * (255u - a)) / 255u),
                          (uint8_t)((p[1] * a + 0xf6u * (255u - a)) / 255u),
                          (uint8_t)((p[2] * a + 0xfbu * (255u - a)) / 255u)));
        }
    }
}

static void desktop_browser_draw(const wm_window_t *win)
{
    const browser_gfx_t gfx = { clock_fill_cb, browser_text_cb, clock_width_cb,
                                browser_image_cb };
    browser_draw(&gfx, (int)win->x, (int)win->y, (int)win->w, (int)win->h);
}

static void desktop_browser_redraw(void)
{
    wm_rect_t r;
    if (window_manager_get_rect(g_browser_window_id, &r) == 0)
        desktop_refresh_rects(&r, NULL);
}

static void desktop_open_browser_window(void)
{
    wm_rect_t r;
    if (!g_window_manager_initialized) {
        window_manager_init();
        g_window_manager_initialized = 1;
    }
    if (!g_browser_window_id)
        browser_open();
    g_browser_window_id = window_manager_open(WM_WINDOW_BROWSER, "Browser");
    if (g_browser_window_id &&
        window_manager_get_rect(g_browser_window_id, &r) == 0 && !r.w) {
        uint32_t sw = framebuffer_get_width(), sh = framebuffer_get_height();
        uint32_t w = sw * 4u / 5u, h = sh * 4u / 5u;
        if (w < BROWSER_W) w = BROWSER_W;
        if (h < BROWSER_H) h = BROWSER_H;
        (void)window_manager_set_rect(g_browser_window_id,
                                      sw > w ? (sw - w) / 2u : 0u,
                                      sh > h ? (sh - h) / 3u : 0u, w, h);
        (void)window_manager_set_min_size(g_browser_window_id, 560u, 360u);
    }
}

/* lists "Browser" in the start menu and search, like the SDK apps */
static void browser_register(void)
{
    ui_app_register("Browser", desktop_open_browser_window, NEBULA_TRUE, NEBULA_TRUE);
}
NB_APP(browser_register);

/* ---------- Nebula Search (Ctrl+K) ---------- */

#define NS_W   460u
#define NS_H   320u
#define NS_MAX 6

static void desktop_compose(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
static void desktop_redraw_windows(void);
static void desktop_launch_app(uint32_t app);
static void desktop_animate_open(uint32_t id);
static void desktop_wallpaper_picked(const char *path, void *context);

enum { NS_APP, NS_FILE, NS_DIR, NS_CALC, NS_TIMER };
typedef struct { int kind, value; char text[200]; } ns_item_t;
static ns_item_t ns_item[NS_MAX];
static char ns_query[32];
static int ns_open, ns_len, ns_count, ns_sel;

static uint32_t ns_x(void) { return (framebuffer_get_width() - NS_W) / 2u; }

static void ns_repaint(void)
{
    mouse_clear_cursor();
    desktop_compose(ns_x(), 80u, NS_W, NS_H);
    mouse_draw_cursor();
}

static int ns_match(const char *name)
{
    for (; *name; ++name) {
        int k = 0;
        while (k < ns_len && name[k] && file_manager_lower_ascii(name[k]) ==
               file_manager_lower_ascii(ns_query[k]))
            ++k;
        if (k == ns_len)
            return 1;
    }
    return 0;
}

static void ns_add(int kind, int value, const char *text)
{
    if (ns_count >= NS_MAX || strlen(text) >= sizeof(ns_item[0].text))
        return;
    ns_item[ns_count].kind = kind;
    ns_item[ns_count].value = value;
    strcpy(ns_item[ns_count++].text, text);
}

/* integer calculator: + - * / with precedence */
static int ns_number(const char **p, int *out)
{
    int n = 0, digits = 0;
    while (**p == ' ') ++*p;
    while (**p >= '0' && **p <= '9' && digits < 9) {
        n = n * 10 + (*(*p)++ - '0');
        ++digits;
    }
    while (**p == ' ') ++*p;
    *out = n;
    return digits > 0;
}

static int ns_calc(const char *p, int *out)
{
    int sum = 0, term, n, sign = 1, ops = 0;
    if (!ns_number(&p, &term))
        return 0;
    while (*p) {
        char op = *p++;
        if (!ns_number(&p, &n))
            return 0;
        ++ops;
        if (op == '*') {
            if (__builtin_mul_overflow(term, n, &term)) return 0;
        } else if (op == '/') {
            if (!n) return 0;
            term /= n;
        } else if (op == '+' || op == '-') {
            if (__builtin_add_overflow(sum, sign * term, &sum)) return 0;
            sign = op == '+' ? 1 : -1;
            term = n;
        } else {
            return 0;
        }
    }
    if (__builtin_add_overflow(sum, sign * term, out))
        return 0;
    return ops > 0;
}

/* walk the disk from "/", two folders deep */
static void ns_files(void)
{
    int head = 0, tail = 1, j;
    strcpy(g_deep_dir[0], "/");
    g_deep_depth[0] = 0;
    while (head < tail && ns_count < NS_MAX) {
        const char *dir = g_deep_dir[head];
        uint32_t depth = g_deep_depth[head++];
        int count = fs_readdir(dir, g_deep_ent, FS_DIRENT_MAX);
        for (j = 0; j < count; ++j) {
            fs_dirent_t *e = &g_deep_ent[j];
            char path[sizeof(g_deep_dir[0])];
            if (e->name[0] == '.' ||
                file_manager_make_child_path(dir, e->name, path, sizeof(path)) != 0)
                continue;
            if (ns_match(e->name))
                ns_add(e->type == FS_TYPE_DIR ? NS_DIR : NS_FILE, 0, path);
            if (e->type == FS_TYPE_DIR && depth < 2u && tail < 40) {
                strcpy(g_deep_dir[tail], path);
                g_deep_depth[tail++] = (uint8_t)(depth + 1u);
            }
        }
    }
}

static void ns_update(void)
{
    uint32_t i;
    int v;
    ns_count = ns_sel = 0;
    sm_apps_init();
    if (!ns_len)
        return;
    if (strncmp(ns_query, "timer ", 6) == 0) {
        const char *p = ns_query + 6;
        if (ns_number(&p, &v) && !*p && v >= 1 && v <= 99)
            ns_add(NS_TIMER, v, "Start timer (minutes)");
        return;
    }
    if (ns_calc(ns_query, &v)) {
        char out[16], tmp[12];
        unsigned u = v < 0 ? 0u - (unsigned)v : (unsigned)v;
        int n = 0, k = 0;
        do { tmp[n++] = (char)('0' + u % 10u); u /= 10u; } while (u);
        out[k++] = '=';
        out[k++] = ' ';
        if (v < 0) out[k++] = '-';
        while (n) out[k++] = tmp[--n];
        out[k] = '\0';
        ns_add(NS_CALC, v, out);
        return;
    }
    for (i = 0u; i < SM_APPS; ++i)
        if (sm_visible(i, 1) && ns_match(sm_names[i]))
            ns_add(NS_APP, (int)i, sm_names[i]);
    if (ns_len >= 2)
        ns_files();
}

static void ns_run(void)
{
    ns_item_t it;
    if (ns_sel >= ns_count || ns_item[ns_sel].kind == NS_CALC)
        return;
    it = ns_item[ns_sel];
    ns_open = 0;
    ns_repaint();
    mouse_clear_cursor();
    if (it.kind == NS_APP) {
        desktop_launch_app((uint32_t)it.value);
    } else if (it.kind == NS_TIMER) {
        if (!g_clock.timer_set)
            g_clock.al_hour = 7;
        g_clock.timer_set = g_clock.timer_left = (unsigned)it.value * 6000u;
        g_clock.timer_run = 1;
        g_clock.last = pit_get_ticks();
        desktop_open_clock_window();
        g_clock.tab = 3;
        desktop_redraw_windows();
    } else {
        /* a file opens the folder that holds it */
        if (it.kind == NS_FILE) {
            char *slash = it.text, *p;
            for (p = it.text; *p; ++p)
                if (*p == '/')
                    slash = p;
            slash[slash == it.text ? 1 : 0] = '\0';
        }
        desktop_launch_app(0u);
        (void)file_manager_navigate(it.text, 1);
        desktop_redraw_windows();
    }
    mouse_draw_cursor();
}

static void ns_key(char key)
{
    if (key == 0x1B || key == 0x0B) {
        ns_open = 0;
    } else if (key == '\n' || key == '\r') {
        ns_run();
        return;
    } else if (key == '\t' || key == 0x0E) {       /* Tab or Down */
        if (ns_count)
            ns_sel = (ns_sel + 1) % ns_count;
    } else if (key == 0x10) {                        /* Up */
        if (ns_count)
            ns_sel = (ns_sel + ns_count - 1) % ns_count;
    } else if ((key == '\b' || key == 0x7F) && ns_len) {
        ns_query[--ns_len] = '\0';
        ns_update();
    } else if (key >= ' ' && key < 0x7F && ns_len < (int)sizeof(ns_query) - 1) {
        ns_query[ns_len++] = key;
        ns_query[ns_len] = '\0';
        ns_update();
    }
    ns_repaint();
}

static void ns_draw(void)
{
    uint32_t x = ns_x(), y = 80u;
    int i;
    if (!ns_open)
        return;
    gui_blend_rect(x, y, NS_W, NS_H, C_TITLE, 225u);
    gui_fill(x, y, NS_W, 2u, C_ACCENT);
    gui_fill(x + 12u, y + 14u, NS_W - 24u, 34u, C_FIELD);
    gui_text(x + 22u, y + 23u, ns_len ? ns_query : "Search apps, files, 12*8, timer 5",
             NS_W - 44u, 0, ns_len ? C_TEXT : C_MUTED);
    for (i = 0; i < ns_count; ++i) {
        uint32_t ry = y + 58u + (uint32_t)i * 38u;
        if (i == ns_sel)
            gui_fill(x + 12u, ry, NS_W - 24u, 34u, C_SELECT);
        gui_text(x + 22u, ry + 9u, ns_item[i].text, NS_W - 120u, 0, C_TEXT);
        gui_text(x + NS_W - 70u, ry + 9u,
                 ns_item[i].kind == NS_APP ? "App" : ns_item[i].kind == NS_FILE ? "File" :
                 ns_item[i].kind == NS_DIR ? "Folder" : ns_item[i].kind == NS_CALC ? "Calc" : "Clock",
                 60u, 0, C_MUTED);
    }
    if (ns_len && !ns_count)
        gui_text(x + 22u, y + 68u, "No results", 200u, 0, C_MUTED);
    gui_text(x + 22u, y + NS_H - 24u, "Up/Down: select   Enter: open   Esc: close",
             NS_W - 44u, 0, C_MUTED);
}

/* left out of the composite while its opening animation gets the background */
static uint32_t g_anim_hidden_id;

/* ---------- SDK windows ---------- */

void desktop_sdk_text(unsigned x, unsigned y, const char *text, int bold, unsigned color)
{
    gui_text(x, y, text, 1000u, bold, color);
}

unsigned desktop_sdk_text_width(const char *text, int bold)
{
    return gui_text_width(text, bold);
}

static int desktop_api_id(uint32_t id)
{
    wm_window_t w;
    uint32_t i;
    for (i = 0u; i < window_manager_count(); ++i)
        if (window_manager_get_at(i, &w) == 0 && w.id == id)
            return (uint32_t)w.type >= API_WINDOW_BASE;
    return 0;
}

static int desktop_fixed(uint32_t id)
{
    return id == g_settings_window_id || desktop_api_id(id);
}

/* the SDK window that got the press, until the button is released */
static uint32_t g_api_drag_type;
static int g_api_drag_x, g_api_drag_y;

static int desktop_api_focused(void)
{
    uint32_t id = window_manager_focused_id();
    return id && desktop_api_id(id) && !window_manager_is_minimized(id);
}

static void desktop_draw_api_window(const wm_window_t *w)
{
    const char *title;
    nebula_window_draw_t draw;
    nebula_window_click_t click;
    nebula_window_key_t key;
    if (!window_lookup_type((nebula_u32)w->type, &title, &draw, &click, &key))
        return;
    gui_fill(w->x, w->y, w->w, w->h, C_FIELD);
    gui_fill(w->x, w->y, w->w, WM_TITLE_H, C_TITLE);
    gui_text(w->x + 14u, w->y + 12u, title, w->w - 100u, 1, C_TEXT);
    gui_text(w->x + w->w - WM_CLOSE_W - 24u, w->y + 12u, "_", 12u, 1, C_MUTED);
    gui_cross(w->x + w->w - 24u, w->y + 16u, C_TEXT);
    if (draw)
        draw((int)w->x, (int)(w->y + WM_TITLE_H), w->w, w->h - WM_TITLE_H);
    window_draw_widgets((nebula_u32)w->type);
}

/* the pop-up for the newest notification */
#define TOAST_TICKS ((uint32_t)g_settings.popup_secs * 100u)
#define TOAST_SLIDE 20u
static uint32_t g_toast_start, g_toast_slide, g_notify_seen;
static int g_toast_on;

/* ---------- the Settings window ---------- */

static void settings_fill_cb(int x, int y, int w, int h, int radius,
                             unsigned c, int alpha)
{
    uint32_t col = gui_color((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c);
    if (radius > 0)
        gui_round_rect((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h,
                       (uint32_t)radius, col);
    else if (alpha >= 255)
        gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h, col);
    else
        gui_blend_rect((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h,
                       col, (uint32_t)alpha);
}

static void settings_text_cb(int x, int y, int max, const char *s, unsigned c,
                             int bold)
{
    gui_text((uint32_t)x, (uint32_t)y, s, (uint32_t)max, bold,
             gui_color((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c));
}

static void settings_icon_cb(const char *name, int x, int y, int w, int h)
{
    (void)icon_draw_named(name, (uint32_t)x, (uint32_t)y, (uint32_t)w,
                          (uint32_t)h);
}

static char *settings_two(char *p, int v)
{
    *p++ = (char)('0' + v / 10 % 10);
    *p++ = (char)('0' + v % 10);
    return p;
}

/* the Network page's four lines */
static void desktop_network_info(settings_info_t *info, char *mac, char *cable)
{
    static const char hex[] = "0123456789ABCDEF";
    const nic_info_t *nic = nic_get();
    int speed = nic_link_speed();
    uint32_t i;

    info->net_card = nic->found ? nic->name : "Not found";
    info->wifi = !nic->wifi ? "Not found" : "Found, no driver";
    for (i = 0u; i < 6u; ++i) {
        mac[i * 3u] = hex[nic->mac[i] >> 4];
        mac[i * 3u + 1u] = hex[nic->mac[i] & 15u];
        mac[i * 3u + 2u] = i < 5u ? ':' : '\0';
    }
    info->net_mac = nic->mac_ok ? mac : "--";
    cable[0] = '\0';
    if (speed > 0) {
        strcpy(cable, speed == 1000 ? "Connected, 1000 Mb/s" :
                      speed == 100 ? "Connected, 100 Mb/s" :
                                     "Connected, 10 Mb/s");
        info->net_cable = cable;
    } else {
        info->net_cable = speed == 0 ? "Not connected" : "--";
    }
}

static void desktop_settings_draw(const wm_window_t *win)
{
    const settings_gfx_t gfx = { settings_fill_cb, settings_text_cb,
                                 clock_width_cb, settings_icon_cb };
    const sysstat_t *stat = sysstat_get();
    settings_info_t info;
    rtc_time_t t;
    char time[12], date[12], mac[18], cable[24], *p;

    rtc_read(&t);
    p = settings_two(time, settings_hour(t.hour));
    *p++ = ':';
    p = settings_two(p, t.minute);
    if (g_settings.hour12) {
        *p++ = ' ';
        *p++ = t.hour < 12 ? 'A' : 'P';
        *p++ = 'M';
    }
    *p = '\0';
    p = settings_two(date, t.day);
    *p++ = '/';
    p = settings_two(p, t.month);
    *p++ = '/';
    p = settings_two(p, t.year / 100);
    p = settings_two(p, t.year % 100);
    *p = '\0';

    info.user = "Raslen";
    info.time = time;
    info.date = date;
    info.cpu = stat->cpu;
    info.ram = stat->ram;
    info.disk = stat->disk;
    info.disk_in_ram = stat->disk_in_ram;
    info.screen_w = (int)framebuffer_get_width();
    info.screen_h = (int)framebuffer_get_height();
    info.notifications = (int)notify_count();
    desktop_network_info(&info, mac, cable);
    info.sound_card = hda_ready();
    settings_app_draw(g_settings_page, &info, &gfx, (int)win->x, (int)win->y);
    gui_text(win->x + win->w - WM_CLOSE_W - 24u, win->y + 12u, "_", 12u, 1,
             C_MUTED);
    gui_cross(win->x + win->w - 24u, win->y + 16u, C_TEXT);
}

static int desktop_settings_focused(void)
{
    return g_settings_window_id &&
           window_manager_focused_id() == g_settings_window_id &&
           !window_manager_is_minimized(g_settings_window_id);
}

/* hover and animation: repaint the window only when something moved */
static int desktop_settings_step(const wm_rect_t *r)
{
    int mx, my, cx = -1, cy = -1;
    uint32_t id;

    mouse_get_position(&mx, &my);
    if (mx >= 0 && my >= 0 &&
        window_manager_hit_test((uint32_t)mx, (uint32_t)my, &id) !=
            WM_HIT_NONE && id == g_settings_window_id) {
        cx = mx - (int)r->x;
        cy = my - (int)r->y;
    }
    return settings_app_tick(g_settings_page, cx, cy, pit_get_ticks(),
                             g_settings.animations);
}

static void desktop_settings_tick(void)
{
    static uint32_t last;
    wm_rect_t r;
    uint32_t now = pit_get_ticks();

    if (now - last < 2u || !desktop_settings_focused() || mouse_left_down() ||
        notes_is_open() || image_viewer_is_open() || g_switch_active ||
        window_manager_get_rect(g_settings_window_id, &r) != 0)
        return;
    last = now;
    if (desktop_settings_step(&r)) {
        mouse_clear_cursor();
        desktop_compose(r.x, r.y, r.w, r.h);
        mouse_draw_cursor();
    }
}

static void desktop_open_settings_window(void)
{
    uint32_t before = window_manager_count();
    wm_rect_t r;

    if (!g_window_manager_initialized) {
        window_manager_init();
        g_window_manager_initialized = 1;
    }
    g_settings_window_id = window_manager_open(WM_WINDOW_SETTINGS, "Settings");
    if (!g_settings_window_id)
        return;
    if (window_manager_get_rect(g_settings_window_id, &r) == 0 && !r.w) {
        g_settings_page = SETTINGS_HOME;
        (void)window_manager_set_rect(g_settings_window_id,
            (framebuffer_get_width() - SETTINGS_W) / 2u, 78u,
            SETTINGS_W, SETTINGS_H);
        (void)window_manager_set_min_size(g_settings_window_id,
                                          SETTINGS_W, SETTINGS_H);
    }
    if (window_manager_count() > before) {
        settings_app_reset(g_settings_page, pit_get_ticks());
        desktop_animate_open(g_settings_window_id);
    }
    desktop_redraw_windows();
}

static void desktop_settings_click(uint32_t x, uint32_t y)
{
    wm_rect_t r;
    settings_action_t action;

    if (window_manager_get_rect(g_settings_window_id, &r) != 0)
        return;
    action = settings_app_click(&g_settings_page, (int)(x - r.x),
                                (int)(y - r.y));
    (void)desktop_settings_step(&r);    /* start the animation first */
    if (action == SETTINGS_REDRAW) {
        desktop_refresh_rects(&r, NULL);
    } else if (action == SETTINGS_CHANGED) {
        settings_save();
        desktop_redraw_windows();
    } else if (action == SETTINGS_RESET) {
        settings_reset();
        settings_save();
        hda_set_volume(settings_volume());
        desktop_redraw_windows();
    } else if (action == SETTINGS_VOLUME) {
        hda_set_volume(settings_volume());
        settings_save();
        desktop_refresh_rects(&r, NULL);
    } else if (action == SETTINGS_TEST_SOUND) {
        hda_set_volume(settings_volume());
        (void)hda_test_tone();
    } else if (action == SETTINGS_CLEAR_NOTIFY) {
        notify_clear();
        desktop_redraw_windows();
    } else if (action == SETTINGS_OPEN_CLOCK) {
        desktop_launch_app(6u);
    } else if (action == SETTINGS_DEFAULT_WALLPAPER) {
        wallpaper_clear();
        (void)wallpaper_save_config();
        desktop_redraw_windows();
    } else if (action == SETTINGS_PICK_WALLPAPER) {
        if (desktop_file_picker_open("/home/Pictures",
                                     desktop_wallpaper_picked, NULL) < 0)
            desktop_redraw_windows();
    }
}

/* darkens what is behind a window, as much as the user asked for */
static void desktop_window_shade(const wm_window_t *w)
{
    static const uint32_t level[3] = { 0u, 150u, 228u };
    const uint32_t r = 10u;
    if (!level[g_settings.clarity] || w->w < 2u * r || w->h < 2u * r ||
        w->type == WM_WINDOW_SETTINGS || !framebuffer_visible(w->x, w->y, w->w, w->h))
        return;
    gui_blend_rect(w->x + r, w->y, w->w - 2u * r, r,
                   gui_color(10u, 6u, 26u), level[g_settings.clarity]);
    gui_blend_rect(w->x, w->y + r, w->w, w->h - 2u * r,
                   gui_color(10u, 6u, 26u), level[g_settings.clarity]);
    gui_blend_rect(w->x + r, w->y + w->h - r, w->w - 2u * r, r,
                   gui_color(10u, 6u, 26u), level[g_settings.clarity]);
}

/* ---------- notification center (the bell on the top bar) ---------- */

#define NC_W        360u
#define NC_ROW      46u
#define NC_ROWS_MAX 8u

static int g_nc_open;
static uint32_t g_nc_first;
static uint32_t g_nc_painted_h;         /* what is on the screen now */

static void nc_rect(wm_rect_t *r, uint32_t *rows)
{
    uint32_t bar = framebuffer_top_bar_height(), count = notify_count();
    uint32_t n = (framebuffer_dock_top() - bar - 70u) / NC_ROW;

    if (n > NC_ROWS_MAX) n = NC_ROWS_MAX;
    if (n > count) n = count;
    r->w = NC_W;
    r->x = framebuffer_get_width() - NC_W - 8u;
    r->y = bar + 6u;
    r->h = 40u + (n ? n : 1u) * NC_ROW + (count > n ? 24u : 0u);
    if (g_nc_first + n > count)
        g_nc_first = count - n;
    if (rows) *rows = n;
}

static void nc_draw(void)
{
    wm_rect_t r;
    uint32_t rows;
    if (!g_nc_open)
        return;
    nc_rect(&r, &rows);
    framebuffer_draw_notify_center(r.x, r.y, r.w, r.h, g_nc_first, rows);
}

static void desktop_draw_one(const wm_window_t *w)
{
    desktop_window_shade(w);
    if (w->type == WM_WINDOW_SETTINGS && g_settings_window_id) {
        desktop_settings_draw(w);
    } else if (w->type == WM_WINDOW_FILES && g_file_manager_open) {
        file_manager_render();
        desktop_draw_grip(w->id);
    } else if (w->type == WM_WINDOW_TERMINAL && terminal_app_is_open()) {
        terminal_app_set_focused(w->id == window_manager_focused_id());
        terminal_app_draw();
        desktop_draw_grip(w->id);
    } else if (w->type == WM_WINDOW_CALCULATOR && calculator_is_open()) {
        calculator_set_pos(w->x, w->y);
        calculator_draw();
    } else if (w->type == WM_WINDOW_DOCS && docs_is_open()) {
        docs_set_pos(w->x, w->y);
        docs_draw();
    } else if ((uint32_t)w->type >= API_WINDOW_BASE) {
        desktop_draw_api_window(w);
    } else if (w->type == WM_WINDOW_CLOCK && g_clock_window_id) {
        desktop_clock_draw(w);
    } else if (w->type == WM_WINDOW_BROWSER && g_browser_window_id) {
        desktop_browser_draw(w);
    }
}

static void desktop_draw_windows(void)
{
    uint32_t i;
    wm_window_t window;
    for (i = 0; i < window_manager_count(); ++i) {
        if (window_manager_get_at(i, &window) < 0 || window.minimized ||
            (g_anim_hidden_id && window.id == g_anim_hidden_id))
            continue;
        desktop_draw_one(&window);
    }
    if (g_toast_on)
        framebuffer_draw_notify_toast(g_toast_slide);
    desktop_draw_start_menu();
    desktop_draw_snap_preview();
    desktop_draw_switcher();
    ns_draw();
    nc_draw();
}

static void desktop_compose(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t screen_w = framebuffer_get_width();
    uint32_t screen_h = framebuffer_get_height();
    uint32_t by, bx;

    if (!framebuffer_is_available() || x >= screen_w || y >= screen_h ||
        !w || !h)
        return;
    if (x + w > screen_w) w = screen_w - x;
    if (y + h > screen_h) h = screen_h - y;

    for (by = y; by < y + h; by += COMP_H) {
        uint32_t bh = y + h - by < COMP_H ? y + h - by : COMP_H;
        for (bx = x; bx < x + w; bx += COMP_W) {
            uint32_t bw = x + w - bx < COMP_W ? x + w - bx : COMP_W;
            uint32_t flags;
            framebuffer_target_begin(g_comp, bx, by, bw, bh);
            desktop_draw_backdrop();
            desktop_draw_windows();
            /* the cursor sits on the screen: lift it while the strip lands */
            DESKTOP_IRQ_SAVE(flags);
            mouse_clear_cursor();
            framebuffer_target_present();
            mouse_draw_cursor();
            DESKTOP_IRQ_RESTORE(flags);
            framebuffer_target_end();
        }
    }
}

static void desktop_compose_toast(void)
{
    uint32_t x, y, w, h;
    if (framebuffer_notify_toast_rect(&x, &y, &w, &h)) {
        mouse_clear_cursor();
        desktop_compose(x, y, w, h);
        mouse_draw_cursor();
    }
}

static void desktop_compose_notify_card(void)
{
    uint32_t x, y, w, h;
    /* full-screen apps cover the desktop: leave them alone */
    if (!notes_is_open() && !image_viewer_is_open() &&
        framebuffer_notify_card_rect(&x, &y, &w, &h)) {
        mouse_clear_cursor();
        desktop_compose(x, y, w, h);
        mouse_draw_cursor();
    }
}

/* paints the list again; a shorter one must also wipe the old bottom */
static void nc_repaint(void)
{
    wm_rect_t r;
    uint32_t h;
    nc_rect(&r, NULL);
    h = r.h > g_nc_painted_h ? r.h : g_nc_painted_h;
    g_nc_painted_h = g_nc_open ? r.h : 0u;
    mouse_clear_cursor();
    desktop_compose(r.x, r.y, r.w, h);
    mouse_draw_cursor();
}

static void nc_show(int show)
{
    g_nc_open = show;
    g_nc_first = 0u;
    if (show) {
        notify_mark_read();
        g_toast_on = 0;                 /* it is in the list anyway */
        desktop_compose_toast();
    }
    nc_repaint();
    mouse_clear_cursor();
    desktop_compose(0u, 0u, framebuffer_get_width(),
                    framebuffer_top_bar_height());  /* the dot on the bell */
    mouse_draw_cursor();
}

static void nc_scroll(int step)
{
    if (step < 0 && g_nc_first)
        --g_nc_first;
    else if (step > 0)
        ++g_nc_first;                   /* nc_rect() stops it at the end */
    nc_repaint();
}

static void nc_click(uint32_t x, uint32_t y)
{
    wm_rect_t r;
    nc_rect(&r, NULL);
    if (notify_count() && x >= r.x + r.w - 90u && y < r.y + 34u) {
        notify_clear();
        nc_repaint();
    }
}

static void desktop_notify(const char *icon, const char *title,
                           const char *body)
{
    clock_time_t now;
    desktop_clock_now(&now);
    notify_push(icon, title, body, now.hour, now.min);
}

/* called from the main loop: show, slide in, and take away the pop-up */
static void desktop_notify_tick(void)
{
    static uint32_t drawn;
    uint32_t tick = pit_get_ticks(), age, slide;

    if (notes_is_open() || image_viewer_is_open())
        return;                         /* shown when the app is closed */
    if (notify_serial() != g_notify_seen) {
        g_notify_seen = notify_serial();
        if (g_nc_open)
            notify_mark_read();
        g_toast_on = !g_nc_open && g_settings.popups && notify_count() != 0u;
        g_toast_start = tick;
        g_toast_slide = 280u;
        drawn = tick - 100u;
        desktop_compose_notify_card();
        if (!g_toast_on)
            desktop_compose_toast();
        mouse_clear_cursor();
        desktop_compose(0u, 0u, framebuffer_get_width(),
                        framebuffer_top_bar_height());
        mouse_draw_cursor();
        if (g_nc_open)
            nc_repaint();
    }
    if (g_nc_open) {                    /* repair what an app drew over it */
        static uint32_t repaired;
        if (tick - repaired >= 25u) {
            repaired = tick;
            nc_repaint();
        }
    }
    if (!g_toast_on)
        return;
    age = tick - g_toast_start;
    if (age >= TOAST_TICKS) {
        g_toast_on = 0;
        desktop_compose_toast();
        return;
    }
    slide = 0u;
    if (age < TOAST_SLIDE)
        slide = 280u * (TOAST_SLIDE - age) * (TOAST_SLIDE - age) /
                (TOAST_SLIDE * TOAST_SLIDE);
    /* while sliding, every few ticks; afterwards only often enough to repair
     * what an app drew straight over it */
    if (tick - drawn >= (slide || g_toast_slide ? 2u : 25u)) {
        drawn = tick;
        g_toast_slide = slide;
        desktop_compose_toast();
    }
}


static void desktop_focus_window(uint32_t id);
static void desktop_open_calculator_window(void);
static void desktop_draw_calculator(void);
static int desktop_calculator_focused(void);
static void desktop_open_docs_window(void);
static void desktop_draw_docs(void);
static int desktop_docs_focused(void);

static void desktop_switch_repaint(void)
{
    wm_rect_t p;
    uint32_t cw, by, bx, x, y, flags;
    const wm_rect_t *a = &g_switch_area;

    desktop_switch_layout(&p, &cw);
    mouse_clear_cursor();
    if (!g_switch_active || !g_switch_under) {
        desktop_compose(p.x, p.y, p.w, p.h + SWITCH_RISE);
        mouse_draw_cursor();
        return;
    }
    for (by = 0u; by < a->h; by += COMP_H) {
        uint32_t bh = a->h - by < COMP_H ? a->h - by : COMP_H;
        for (bx = 0u; bx < a->w; bx += COMP_W) {
            uint32_t bw = a->w - bx < COMP_W ? a->w - bx : COMP_W;
            for (y = 0u; y < bh; ++y)
                for (x = 0u; x < bw; ++x)
                    g_comp[y * bw + x] =
                        g_switch_under[(by + y) * a->w + bx + x];
            framebuffer_target_begin(g_comp, a->x + bx, a->y + by, bw, bh);
            desktop_draw_switcher();
            DESKTOP_IRQ_SAVE(flags);
            mouse_clear_cursor();
            framebuffer_target_present();
            mouse_draw_cursor();
            DESKTOP_IRQ_RESTORE(flags);
            framebuffer_target_end();
        }
    }
    mouse_draw_cursor();
}

/* draws everything behind the panel once, before it opens */
static void switch_keep_under(void)
{
    wm_rect_t p;
    uint32_t cw, by, bx, x, y;
    wm_rect_t *a = &g_switch_area;

    desktop_switch_layout(&p, &cw);
    a->x = p.x;
    a->y = p.y;
    a->w = p.x + p.w <= framebuffer_get_width()
           ? p.w : framebuffer_get_width() - p.x;
    a->h = p.y + p.h + SWITCH_RISE <= framebuffer_get_height()
           ? p.h + SWITCH_RISE : framebuffer_get_height() - p.y;
    g_switch_under = (uint32_t *)kmalloc(a->w * a->h * 4u);
    if (!g_switch_under)
        return;                         /* slower frames, same picture */
    for (by = 0u; by < a->h; by += COMP_H) {
        uint32_t bh = a->h - by < COMP_H ? a->h - by : COMP_H;
        for (bx = 0u; bx < a->w; bx += COMP_W) {
            uint32_t bw = a->w - bx < COMP_W ? a->w - bx : COMP_W;
            framebuffer_target_begin(g_comp, a->x + bx, a->y + by, bw, bh);
            desktop_draw_backdrop();
            desktop_draw_windows();
            framebuffer_target_end();
            for (y = 0u; y < bh; ++y)
                for (x = 0u; x < bw; ++x)
                    g_switch_under[(by + y) * a->w + bx + x] =
                        g_comp[y * bw + x];
        }
    }
}

static void switch_select(uint32_t index)
{
    wm_rect_t p;
    uint32_t cw;
    if (index == g_switch_sel)
        return;
    desktop_switch_layout(&p, &cw);
    g_switch_from_x = switch_highlight_x(&p, cw);
    g_switch_sel = index;
    g_switch_moved = pit_get_ticks();
    g_switch_moving = 1;
}

/* the card under the point, or -1 */
static int switch_card_at(uint32_t px, uint32_t py)
{
    wm_rect_t p;
    uint32_t cw, i;
    desktop_switch_layout(&p, &cw);
    if (py - (p.y + SWITCH_HEAD + SWITCH_PAD) >= SWITCH_CARD_H)
        return -1;
    for (i = 0u; i < g_switch_count; ++i)
        if (px - switch_card_x(&p, cw, i) < cw)
            return (int)i;
    return -1;
}

/* from the main loop while commint is up: the pointer selects, and the two
 * animations get their frames */
static void switch_tick(void)
{
    static int last_x, last_y;
    uint32_t now = pit_get_ticks();
    int x, y, card;

    mouse_get_position(&x, &y);
    if (x != last_x || y != last_y) {       /* a resting pointer is ignored */
        last_x = x;
        last_y = y;
        card = switch_card_at((uint32_t)x, (uint32_t)y);
        if (card >= 0)
            switch_select((uint32_t)card);
    }
    if (g_switch_moving && now - g_switch_frame >= 2u) {
        g_switch_frame = now;
        if (now - g_switch_opened >= SWITCH_OPEN_TICKS &&
            now - g_switch_moved >= SWITCH_SLIDE_TICKS)
            g_switch_moving = 0;            /* this is the last frame */
        desktop_switch_repaint();
    }
}

/* Tab pressed while Alt is held: open the strip, or move the selection. */
static void desktop_switch_step(int dir)
{
    if (!g_switch_active) {
        uint32_t n = window_manager_count(), i, k;
        uint32_t focused = window_manager_focused_id();
        wm_window_t win;
        g_switch_count = 0u;
        /* the focused window first, then the others, most recently used first
         * (a minimized window can still sit high in the stacking order) */
        if (focused && window_manager_get_rect(focused, &(wm_rect_t){0}) == 0)
            g_switch_ids[g_switch_count++] = focused;
        for (i = n; i > 0u && g_switch_count < WINDOW_MANAGER_MAX_WINDOWS; --i) {
            if (window_manager_get_at(i - 1u, &win) != 0)
                continue;
            for (k = 0u; k < g_switch_count && g_switch_ids[k] != win.id; ++k)
                ;
            if (k == g_switch_count)
                g_switch_ids[g_switch_count++] = win.id;
        }
        if (g_switch_count < 2u)
            return;
        if (g_switch_ids[0] == focused)     /* start on the previous window */
            g_switch_sel = dir > 0 ? 1u : g_switch_count - 1u;
        else                                /* nothing focused: start at the top */
            g_switch_sel = 0u;
        {
            wm_rect_t p;
            uint32_t cw;
            desktop_switch_layout(&p, &cw);
            for (i = 0u; i < g_switch_count; ++i)
                g_switch_thumb[i] =
                    desktop_switch_info(g_switch_ids[i], &win)
                    ? switch_preview(&win, cw - 16u, &g_switch_thumb_w[i],
                                     &g_switch_thumb_h[i])
                    : NULL;
            g_switch_from_x = switch_card_x(&p, cw, g_switch_sel);
        }
        switch_keep_under();            /* g_switch_active is still 0 */
        g_switch_opened = g_switch_moved = pit_get_ticks();
        g_switch_moving = 1;
        g_switch_active = 1;
    } else if (dir > 0) {
        switch_select((g_switch_sel + 1u) % g_switch_count);
    } else {
        switch_select((g_switch_sel + g_switch_count - 1u) % g_switch_count);
    }
    desktop_switch_repaint();
}

/* Alt was released (commit) or the switch was cancelled. */
static void desktop_switch_end(int commit)
{
    uint32_t id = 0u;
    wm_rect_t unused;
    if (!g_switch_active)
        return;
    if (commit && g_switch_sel < g_switch_count)
        id = g_switch_ids[g_switch_sel];
    g_switch_active = 0;
    if (g_switch_under) {
        kfree(g_switch_under);
        g_switch_under = NULL;
    }
    desktop_switch_repaint();               /* the strip disappears first */
    {
        uint32_t i;
        for (i = 0u; i < g_switch_count; ++i)
            if (g_switch_thumb[i]) {
                kfree(g_switch_thumb[i]);
                g_switch_thumb[i] = NULL;
            }
    }
    if (id && window_manager_get_rect(id, &unused) == 0 &&
        (id != window_manager_focused_id() || window_manager_is_minimized(id)))
        desktop_focus_window(id);
}

/* the rectangle of a window plus its drop shadow */
static void desktop_rect_with_shadow(const wm_rect_t *r, uint32_t *x0,
                                     uint32_t *y0, uint32_t *x1, uint32_t *y1)
{
    *x0 = r->x;
    *y0 = r->y;
    *x1 = r->x + r->w + WM_SHADOW_W;
    *y1 = r->y + r->h + WM_SHADOW_H;
}

/* redraw everything that touches rectangle a (and b, if given) */
static void desktop_refresh_rects(const wm_rect_t *a, const wm_rect_t *b)
{
    uint32_t x0, y0, x1, y1, bx0, by0, bx1, by1;
    if (!a || !a->w)
        return;
    desktop_rect_with_shadow(a, &x0, &y0, &x1, &y1);
    if (b && b->w) {
        desktop_rect_with_shadow(b, &bx0, &by0, &bx1, &by1);
        if (bx0 < x0) x0 = bx0;
        if (by0 < y0) y0 = by0;
        if (bx1 > x1) x1 = bx1;
        if (by1 > y1) y1 = by1;
    }
    desktop_compose(x0, y0, x1 - x0, y1 - y0);
}

/* the tabs in the top bar show which window is focused or minimized */
static void desktop_refresh_taskbar(void)
{
    desktop_compose(0u, 0u, framebuffer_get_width(),
                    framebuffer_top_bar_height());
}

static void desktop_redraw_windows(void)
{
    if (image_viewer_is_open()) {
        /* full-screen app: it repaints the whole screen itself */
        mouse_clear_cursor();
        image_viewer_draw();
        mouse_draw_cursor();
        return;
    }
    if (notes_is_open()) {
        /* full-screen app: it repaints the whole screen itself */
        mouse_clear_cursor();
        notes_draw();
        mouse_draw_cursor();
        return;
    }
    desktop_compose(0u, 0u, framebuffer_get_width(), framebuffer_get_height());
}

static void file_manager_draw(void)
{
    uint32_t x, y, w, h;
    wm_rect_t rect;

    if (!framebuffer_is_available() || framebuffer_get_width() < 420u ||
        framebuffer_get_height() < 360u)
        return;
    file_manager_layout(&x, &y, &w, &h);
    rect.x = x; rect.y = y; rect.w = w; rect.h = h;
    desktop_refresh_rects(&rect, NULL);
}

static void desktop_draw_terminal(void)
{
    wm_rect_t rect;
    if (!framebuffer_is_available() || !terminal_app_is_open())
        return;
    terminal_app_get_rect(&rect.x, &rect.y, &rect.w, &rect.h);
    desktop_refresh_rects(&rect, NULL);
}

/* after a key press: repaint only what the terminal says changed (usually the input line) */
extern int terminal_app_take_dirty(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h);
static void desktop_draw_terminal_dirty(void)
{
    wm_rect_t rect;
    if (!framebuffer_is_available() || !terminal_app_is_open())
        return;
    if (!terminal_app_take_dirty(&rect.x, &rect.y, &rect.w, &rect.h))
        return;
    desktop_refresh_rects(&rect, NULL);
}

static void file_manager_restore_desktop(void)
{
    desktop_redraw_windows();
}

/* the window under the pointer or any window's own rectangle */
static int desktop_window_rect(uint32_t id, wm_rect_t *rect)
{
    return window_manager_get_rect(id, rect);
}

/* the file manager has a dialog or editor open that owns its clicks */
static int desktop_file_manager_modal(void)
{
    return g_viewer_open || g_file_manager_create_kind ||
           g_file_manager_context_open;
}

static void desktop_animate_restore(uint32_t id);

static void desktop_focus_window(uint32_t id)
{
    int was_minimized = window_manager_is_minimized(id);
    wm_rect_t now, before;
    uint32_t previous = window_manager_focused_id();
    int have_before = previous && previous != id &&
                      desktop_window_rect(previous, &before) == 0;
    if (window_manager_focus(id) != 0)
        return;
    if (id != g_file_manager_window_id) {
        g_file_manager_context_open = 0;      /* a menu belongs to a focused window */
        g_file_manager_search_active = 0;
    }
    if (was_minimized)
        desktop_animate_restore(id);
    if (desktop_window_rect(id, &now) == 0)
        desktop_refresh_rects(&now, have_before ? &before : NULL);
    desktop_refresh_taskbar();
}

static uint32_t *desktop_grab(wm_rect_t *r);
static void desktop_animate_close(uint32_t *image, const wm_rect_t *r);
static void desktop_animate_tab(uint32_t id, uint32_t *image,
                                const wm_rect_t *r, int restoring);

static void desktop_close_terminal_gone(void)
{
    wm_rect_t r;
    uint32_t *image = NULL;
    if (desktop_window_rect(g_terminal_window_id, &r) == 0)
        image = desktop_grab(&r);
    window_manager_close(g_terminal_window_id);
    desktop_animate_close(image, &r);
}

static void desktop_minimize_window(uint32_t id)
{
    wm_rect_t gone, next;
    uint32_t focus;
    if (id == g_file_manager_window_id && desktop_file_manager_modal())
        return;
    wm_rect_t shot;
    uint32_t *image = NULL;
    if (desktop_window_rect(id, &gone) != 0)
        return;
    shot = gone;
    if (id == window_manager_focused_id())      /* nothing covers it */
        image = desktop_grab(&shot);
    if (window_manager_minimize(id) != 0) {
        if (image)
            kfree(image);
        return;
    }
    desktop_animate_tab(id, image, &shot, 0);
    if (id == g_file_manager_window_id) {
        g_file_manager_context_open = 0;
        g_file_manager_search_active = 0;
    }
    focus = window_manager_focused_id();
    desktop_refresh_rects(&gone, focus && desktop_window_rect(focus, &next) == 0
                                     ? &next : NULL);
    desktop_refresh_taskbar();
}

static void desktop_close_window(uint32_t id)
{
    wm_rect_t gone, next;
    uint32_t focus;
    wm_rect_t shot;
    uint32_t *image = NULL;
    if (desktop_window_rect(id, &gone) != 0)
        return;
    shot = gone;
    if (id == window_manager_focused_id())
        image = desktop_grab(&shot);
    if (id == g_file_manager_window_id && g_file_picker_active)
        file_picker_finish(NULL);
    if (id == g_file_manager_window_id) {
        g_file_manager_open = 0;
        g_file_manager_context_open = 0;
        g_file_manager_search_active = 0;
        g_file_manager_window_id = 0;
    } else if (id == g_terminal_window_id) {
        terminal_app_close();
        g_terminal_window_id = 0;
    } else if (id == g_calc_window_id) {
        calculator_close();
        g_calc_window_id = 0;
    } else if (id == g_docs_window_id) {
        docs_close();
        g_docs_window_id = 0;
    } else if (id == g_clock_window_id) {
        g_clock_window_id = 0;
    } else if (id == g_browser_window_id) {
        g_browser_window_id = 0;
    } else if (id == g_settings_window_id) {
        g_settings_window_id = 0;
    }
    window_manager_close(id);
    desktop_animate_close(image, &shot);
    focus = window_manager_focused_id();
    desktop_refresh_rects(&gone, focus && desktop_window_rect(focus, &next) == 0
                                     ? &next : NULL);
    desktop_refresh_taskbar();
}

/* the terminal draws itself from its own copy of the rectangle */
static void desktop_sync_app_rect(uint32_t id, const wm_rect_t *rect)
{
    if (id == g_terminal_window_id)
        terminal_app_set_rect(rect->x, rect->y, rect->w, rect->h);
}

static uint32_t g_last_title_id, g_last_title_tick, g_last_title_x, g_last_title_y;

/* Left click on a window: returns 1 if the window manager used it. A click
 * on a window that is not focused only raises it. */
static int desktop_handle_window_click(uint32_t x, uint32_t y)
{
    uint32_t id;
    wm_hit_t hit = window_manager_hit_test(x, y, &id);
    if (hit == WM_HIT_NONE)
        return 0;
    if (id != window_manager_focused_id()) {
        desktop_focus_window(id);
        return 1;
    }
    if (id == g_file_manager_window_id && desktop_file_manager_modal())
        return 0;
    if (hit == WM_HIT_CLOSE) {
        desktop_close_window(id);
        return 1;
    }
    if (hit == WM_HIT_MINIMIZE) {
        desktop_minimize_window(id);
        return 1;
    }
    if (hit == WM_HIT_TITLE) {
        uint32_t now = pit_get_ticks();
        /* two clicks on the title bar within 400 ms (the timer runs at
         * 100 Hz) maximize the window, or bring it back */
        if (id != g_calc_window_id && id != g_docs_window_id && id != g_clock_window_id && !desktop_fixed(id) && id == g_last_title_id && now - g_last_title_tick <= 40u &&
            (x > g_last_title_x ? x - g_last_title_x : g_last_title_x - x) <= 6u &&
            (y > g_last_title_y ? y - g_last_title_y : g_last_title_y - y) <= 6u) {
            wm_rect_t before, after;
            g_last_title_id = 0;
            window_manager_end_drag();
            if (window_manager_toggle_maximize(id, &before, &after)) {
                desktop_sync_app_rect(id, &after);
                desktop_refresh_rects(&before, &after);
            }
            return 1;
        }
        g_last_title_id = id;
        g_last_title_tick = now;
        g_last_title_x = x;
        g_last_title_y = y;
        (void)window_manager_begin_drag(id, x, y);
        return 1;
    }
    if (id != g_calc_window_id && id != g_docs_window_id && id != g_clock_window_id && !desktop_fixed(id) && window_manager_hit_is_resize(hit)) {
        (void)window_manager_begin_resize(id, hit, x, y);
        return 1;
    }
    return 0;
}

/* One step of a title bar drag: move the window to follow the pointer and
 * redraw the area it left and the area it covers now. */
/* The pointer turns into a resize cursor over the edges of the focused
 * window, and stays one while a resize drag runs. */
static void desktop_update_cursor_shape(void)
{
    int mx, my, shape = FRAMEBUFFER_CURSOR_ARROW;
    wm_hit_t hit = window_manager_drag_edge();
    uint32_t id, flags;

    if (hit == WM_HIT_NONE && !window_manager_dragging() &&
        !notes_is_open() && !image_viewer_is_open()) {
        mouse_get_position(&mx, &my);
        if (mx >= 0 && my >= 0) {
            hit = window_manager_hit_test((uint32_t)mx, (uint32_t)my, &id);
            if (!window_manager_hit_is_resize(hit))
                hit = WM_HIT_NONE;
            else if (id == g_calc_window_id || id == g_docs_window_id || id == g_clock_window_id || desktop_fixed(id) ||
                     id != window_manager_focused_id() ||
                     (id == g_file_manager_window_id &&
                      desktop_file_manager_modal()))
                hit = WM_HIT_NONE;       /* a click there would not resize */
        }
    }
    if (hit == WM_HIT_RESIZE_L || hit == WM_HIT_RESIZE_R)
        shape = FRAMEBUFFER_CURSOR_RESIZE_H;
    else if (hit == WM_HIT_RESIZE_T || hit == WM_HIT_RESIZE_B)
        shape = FRAMEBUFFER_CURSOR_RESIZE_V;
    else if (hit == WM_HIT_RESIZE_TL || hit == WM_HIT_RESIZE_BR)
        shape = FRAMEBUFFER_CURSOR_RESIZE_DIAG;
    else if (hit == WM_HIT_RESIZE_TR || hit == WM_HIT_RESIZE_BL)
        shape = FRAMEBUFFER_CURSOR_RESIZE_DIAG2;
    if (shape == framebuffer_get_cursor_shape())
        return;
    DESKTOP_IRQ_SAVE(flags);     /* the mouse interrupt draws the cursor too */
    framebuffer_set_cursor_shape(shape);
    DESKTOP_IRQ_RESTORE(flags);
}

/* show or hide the snap preview when the pointer enters/leaves an edge zone */
static void desktop_update_snap_preview(uint32_t id, uint32_t mx, uint32_t my)
{
    wm_snap_t zone = id == g_calc_window_id || id == g_docs_window_id || id == g_clock_window_id || desktop_fixed(id) ?
        WM_SNAP_NONE : window_manager_snap_zone(id, mx, my);
    wm_rect_t old_rect, new_rect;
    int had_old = g_snap_zone != WM_SNAP_NONE &&
                  window_manager_snap_rect(g_snap_zone, &old_rect) == 0;
    if (zone == g_snap_zone)
        return;
    g_snap_zone = zone;
    if (had_old) {                      /* repaint what the old preview covered */
        desktop_compose(old_rect.x, old_rect.y, old_rect.w, old_rect.h);
    }
    if (zone != WM_SNAP_NONE && window_manager_snap_rect(zone, &new_rect) == 0)
        desktop_compose(new_rect.x, new_rect.y, new_rect.w, new_rect.h);
}

/* the button went up: snap if the preview was showing */
static void desktop_finish_drag(void)
{
    uint32_t id = window_manager_drag_id();
    wm_snap_t zone = g_snap_zone;
    wm_rect_t before, after, preview;
    int showing = zone != WM_SNAP_NONE &&
                  window_manager_snap_rect(zone, &preview) == 0;
    g_snap_zone = WM_SNAP_NONE;
    if (id && showing && window_manager_drag_edge() == WM_HIT_NONE) {
        window_manager_end_drag();
        if (window_manager_snap(id, zone, &before, &after)) {
            desktop_sync_app_rect(id, &after);
            desktop_refresh_rects(&before, &after);
        }
        /* the preview is gone either way */
        desktop_compose(preview.x, preview.y, preview.w, preview.h);
        return;
    }
    window_manager_end_drag();
}

static void desktop_drag_step(void)
{
    int mx, my;
    wm_rect_t before, after;
    uint32_t id = window_manager_drag_id();
    mouse_get_position(&mx, &my);
    if (mx < 0) mx = 0;
    if (my < 0) my = 0;
    if (window_manager_drag_update((uint32_t)mx, (uint32_t)my, &before, &after)) {
        desktop_sync_app_rect(id, &after);
        desktop_refresh_rects(&before, &after);
    }
    /* also when the window itself did not move: the pointer may be at the edge */
    desktop_update_snap_preview(id, (uint32_t)mx, (uint32_t)my);
}

static void desktop_open_terminal_window(void)
{
    if (!g_window_manager_initialized) {
        window_manager_init();
        g_window_manager_initialized = 1;
    }
    terminal_app_open();
    g_terminal_window_id = window_manager_open(WM_WINDOW_TERMINAL, "Terminal");
    {
        wm_rect_t rect;
        if (window_manager_get_rect(g_terminal_window_id, &rect) == 0 &&
            !rect.w) {
            terminal_app_get_rect(&rect.x, &rect.y, &rect.w, &rect.h);
            (void)window_manager_set_rect(g_terminal_window_id, rect.x, rect.y,
                                          rect.w, rect.h);
            (void)window_manager_set_min_size(g_terminal_window_id, 480u, 300u);
        }
    }
}

static void desktop_open_calculator_window(void)
{
    wm_rect_t r;
    if (!g_window_manager_initialized) {
        window_manager_init();
        g_window_manager_initialized = 1;
    }
    if (calculator_open() != 0)
        return;
    g_calc_window_id = window_manager_open(WM_WINDOW_CALCULATOR, "Calculator");
    if (!g_calc_window_id) {
        calculator_close();
        return;
    }
    if (window_manager_get_rect(g_calc_window_id, &r) == 0 && !r.w) {
        calculator_get_rect(&r.x, &r.y, &r.w, &r.h);
        (void)window_manager_set_rect(g_calc_window_id, r.x, r.y, r.w, r.h);
        (void)window_manager_set_min_size(g_calc_window_id, r.w, r.h);
    }
}

static void desktop_draw_calculator(void)
{
    wm_rect_t r;
    if (desktop_window_rect(g_calc_window_id, &r) == 0)
        desktop_refresh_rects(&r, NULL);
}

static int desktop_calculator_focused(void)
{
    return calculator_is_open() &&
           window_manager_focused_type() == WM_WINDOW_CALCULATOR &&
           !window_manager_is_minimized(g_calc_window_id);
}

static void desktop_open_docs_window(void)
{
    wm_rect_t r;
    if (!g_window_manager_initialized) {
        window_manager_init();
        g_window_manager_initialized = 1;
    }
    if (docs_open() != 0)
        return;
    g_docs_window_id = window_manager_open(WM_WINDOW_DOCS, "Docs");
    if (!g_docs_window_id) {
        docs_close();
        return;
    }
    if (window_manager_get_rect(g_docs_window_id, &r) == 0 && !r.w) {
        docs_get_rect(&r.x, &r.y, &r.w, &r.h);
        (void)window_manager_set_rect(g_docs_window_id, r.x, r.y, r.w, r.h);
        (void)window_manager_set_min_size(g_docs_window_id, r.w, r.h);
    }
}

static void desktop_draw_docs(void)
{
    wm_rect_t r;
    if (desktop_window_rect(g_docs_window_id, &r) == 0)
        desktop_refresh_rects(&r, NULL);
}

static int desktop_docs_focused(void)
{
    return docs_is_open() &&
           window_manager_focused_type() == WM_WINDOW_DOCS &&
           !window_manager_is_minimized(g_docs_window_id);
}

static void desktop_open_file_manager_window(void)
{
    if (!g_window_manager_initialized) {
        window_manager_init();
        g_window_manager_initialized = 1;
    }
    g_file_manager_open = 1;
    g_file_manager_animation_active = g_settings.animations;
    g_file_manager_animation_start = pit_get_ticks();
    g_file_manager_animation_last_frame = g_file_manager_animation_start;
    g_file_manager_window_id = window_manager_open(WM_WINDOW_FILES, "Files");
    {
        wm_rect_t rect;
        if (window_manager_get_rect(g_file_manager_window_id, &rect) == 0 &&
            !rect.w) {
            file_manager_default_layout(&rect.x, &rect.y, &rect.w, &rect.h);
            (void)window_manager_set_rect(g_file_manager_window_id, rect.x,
                                          rect.y, rect.w, rect.h);
            (void)window_manager_set_min_size(g_file_manager_window_id, 640u, 420u);
        }
    }
}

static void desktop_image_picker_finish(const char *path, void *context)
{
    (void)context;
    if (!path || image_viewer_open(path) < 0)
        (void)image_viewer_open_empty();
    desktop_redraw_windows();
}

/* the wallpaper changed while the file manager is on screen */
static void file_manager_redraw_background(void)
{
    file_manager_restore_desktop();
}

static void file_manager_set_wallpaper(const char *path)
{
    int rc = wallpaper_set(path);
    if (rc == WALLPAPER_OK) {
        (void)wallpaper_save_config();
        strcpy(g_file_manager_status, "Wallpaper set");
        file_manager_redraw_background();
        return;
    }
    strcpy(g_file_manager_status,
           rc == WALLPAPER_ERR_UNSUPP ? "Image type not supported (interlaced?)" :
           rc == WALLPAPER_ERR_SIZE ? "Image is too large" :
           rc == WALLPAPER_ERR_OPEN ? "Cannot read the image" :
                                      "Not a valid image");
    if (wallpaper_active() == 0)
        file_manager_redraw_background();   /* the failed decode cleared it */
}

static void desktop_wallpaper_picked(const char *path, void *context)
{
    (void)context;
    if (path)
        file_manager_set_wallpaper(path);
    desktop_redraw_windows();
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
    desktop_open_file_manager_window();
    g_file_manager_context_open = 0;
    return 0;
}

int desktop_file_picker_open(const char *start_path,
                             desktop_file_picker_callback_t callback,
                             void *context)
{
    fs_stat_t stat;
    const char *directory = start_path ? start_path : "/home";
    if (!callback || g_file_picker_active || g_viewer_open ||
        g_file_manager_create_kind || g_file_manager_context_open ||
        notes_is_open() || image_viewer_is_open())
        return -1;
    file_manager_create_defaults();
    if (fs_stat(directory, &stat) < 0 ||
        (stat.st_mode & S_IFMT) != S_IFDIR)
        return -1;
    if (!g_file_manager_history_count)
        file_manager_history_reset();
    if (file_manager_navigate(directory, 1) < 0)
        return -1;
    desktop_open_file_manager_window();
    g_file_manager_context_open = 0;
    g_file_picker_callback = callback;
    g_file_picker_context = context;
    g_file_picker_active = 1;
    g_file_manager_selected = -1;
    g_file_manager_search_active = 0;
    strcpy(g_file_manager_status, "Select a file to continue");
    desktop_redraw_windows();
    return 0;
}

/* Reports on the serial port how deep the boot stack has been used so far
 * (boot.S paints it with 0xDEADBEEF). Prints again each time it grows by
 * 2 KB, and only looks every 1024 polls to stay cheap. */
extern uint8_t boot_stack_bottom[], boot_stack_top[];

static void desktop_stack_watch(void)
{
    static uint32_t polls, reported;
    const volatile uint32_t *p = (const volatile uint32_t *)boot_stack_bottom;
    const volatile uint32_t *end = (const volatile uint32_t *)boot_stack_top;
    uint32_t used;

    if ((++polls & 0x3FFu) != 0u)
        return;
    while (p < end && *p == 0xDEADBEEFu)
        ++p;
    used = (uint32_t)((const uint8_t *)end - (const uint8_t *)p);
    if (used >= reported + 2048u) {
        reported = used;
        serial_write("[stack] peak bytes used: ");
        serial_write_hex(used);
        serial_write_line("");
    }
}


/* click on a grid item (runs on release so a press can become a drag) */
static void file_manager_item_activate(uint32_t visible_index)
{
    fs_dirent_t *entry;

    if (visible_index >= (uint32_t)g_file_manager_visible_count)
        return;
    fm_clear_marks();
    entry = &g_file_manager_entries[g_file_manager_visible[visible_index]];
    if (entry->type == FS_TYPE_DIR) {
        file_manager_enter(entry);
        file_manager_draw();
    } else {
        if (g_file_picker_active) {
            char info[48];
            g_file_manager_selected = (int)visible_index;
            gui_format_uint(entry->size, " B selected - press Open", info);
            strcpy(g_file_manager_status, info);
        } else if (g_file_manager_selected == (int)visible_index) {
            file_manager_open_viewer(entry);
        } else {
            char info[48];
            g_file_manager_selected = (int)visible_index;
            gui_format_uint(entry->size, " B - click again to open", info);
            strcpy(g_file_manager_status, info);
        }
        file_manager_draw();
    }
}

static void file_picker_finish(const char *path)
{
    desktop_file_picker_callback_t callback = g_file_picker_callback;
    void *context = g_file_picker_context;
    g_file_picker_active = 0;
    g_file_picker_callback = NULL;
    g_file_picker_context = NULL;
    if (callback)
        callback(path, context);
}

static void file_picker_choose_selected(void)
{
    char path[256];
    fs_dirent_t *entry;
    if (!g_file_picker_active || g_file_manager_selected < 0 ||
        g_file_manager_selected >= g_file_manager_visible_count) {
        strcpy(g_file_manager_status, "Select a file first");
        file_manager_draw();
        return;
    }
    entry = &g_file_manager_entries[
        g_file_manager_visible[g_file_manager_selected]];
    if (entry->type == FS_TYPE_DIR ||
        app_file_join(g_file_manager_path, entry->name, path, sizeof(path)) < 0) {
        strcpy(g_file_manager_status, "Choose a file, not a folder");
        file_manager_draw();
        return;
    }
    file_picker_finish(path);
    file_manager_draw();
}

struct device;
int mouse_dev_read(struct device *dev, void *buffer, unsigned int size);
void mouse_get_position(int *x, int *y);

static int file_manager_left_down(void)
{
    struct { int x; int y; int buttons; } pkt;
    if (mouse_dev_read((struct device *)0, &pkt, sizeof(pkt)) <= 0)
        return 0;
    return (pkt.buttons & 1) != 0;
}

static void file_manager_parent_of(const char *path, char *out)
{
    int length = (int)strlen(path);
    int index;

    strcpy(out, path);
    while (length > 1 && out[length - 1] == '/')
        out[--length] = '\0';
    for (index = length - 1; index >= 0 && out[index] != '/'; --index)
        ;
    if (index <= 0)
        out[1] = '\0';
    else
        out[index] = '\0';
}

static void file_manager_drag_cancel(void)
{
    g_drag_state = 0;
    g_drag_hover_kind = 0;
    g_drag_hover_id = -1;
}

/* 1 when `dest` cannot take the dragged item: inside a ZIP (read only), or the
 * item is a folder and `dest` is that folder or below it */
static int fm_drop_blocked(const char *dest)
{
    char zf[256], zi[256];
    uint32_t n = (uint32_t)strlen(g_drag_src);

    if (fm_zip_resolve(dest, zf, zi))
        return 1;
    return g_drag_is_dir && n && strncmp(dest, g_drag_src, n) == 0 &&
           (dest[n] == '/' || dest[n] == '\0');
}

/* what is under (px,py) that can accept the dragged item */
static void file_manager_drag_target(int px, int py, int *kind, int *id)
{
    uint32_t x, y, w, h;
    uint32_t ux = (uint32_t)(px < 0 ? 0 : px), uy = (uint32_t)(py < 0 ? 0 : py);

    *kind = 0;
    *id = -1;
    file_manager_layout(&x, &y, &w, &h);
    if (ux < x || ux >= x + w || uy < y || uy >= y + h)
        return;

    if (uy >= y + 149u && uy < y + h - 46u && ux >= x + 16u &&
        ux < x + 16u + (w < 680u ? 132u : 198u)) {
        uint32_t place = (uy - (y + 149u)) / 36u;
        if (place < file_manager_place_fit(h) &&
            strcmp(fm_place_path(place), g_file_manager_path) != 0 &&
            !fm_drop_blocked(fm_place_path(place))) {
            strcpy(g_drag_dest, fm_place_path(place));
            *kind = 2;
            *id = (int)place;
        }
        return;
    }

    {
        uint32_t sidebar_w, content_x, content_y, content_w, details_x;
        uint32_t columns, rows, cell_w, cell_h, capacity, content_h;
        uint32_t grid_top, grid_h, visible_index;
        int show_details;

        file_manager_content_layout(x, y, w, h, &sidebar_w, &content_x,
            &content_y, &content_w, &details_x, &show_details);
        content_h = h - 162u;
        file_manager_grid_metrics(content_w, content_h - 78u - fm_zip_strip_h(), &columns, &rows,
                                  &cell_w, &cell_h, &capacity);
        if (capacity > (uint32_t)g_file_manager_visible_count)
            capacity = (uint32_t)g_file_manager_visible_count;
        file_manager_clamp_scroll(capacity);
        {
            int close = 0;
            int t = fm_tab_at(ux, uy, content_x, content_y, content_w, &close);
            if (t >= 0) {
                if (g_tab_n > 1 && t != g_tab_cur &&
                    !fm_drop_blocked(g_tab_path[t])) {
                    strcpy(g_drag_dest, g_tab_path[t]);
                    *kind = 3;
                    *id = t;
                }
                return;
            }
        }
        grid_top = content_y + 78u + fm_zip_strip_h();
        grid_h = content_h - 78u - fm_zip_strip_h();
        if (file_manager_grid_hit(ux, uy, content_x, grid_top, content_w,
                grid_h, columns, rows, cell_w, cell_h, capacity,
                &visible_index)) {
            fs_dirent_t *entry =
                &g_file_manager_entries[g_file_manager_visible[visible_index]];
            if (entry->type != FS_TYPE_DIR || strcmp(entry->name, ".") == 0 ||
                strcmp(entry->name, g_drag_name) == 0 ||
                (g_drag_multi &&
                 g_sel[g_file_manager_visible[visible_index]]))
                return;
            if (strcmp(entry->name, "..") == 0) {
                if (strlen(g_file_manager_path) <= 1u)
                    return;
                file_manager_parent_of(g_file_manager_path, g_drag_dest);
            } else if (file_manager_make_child_path(g_file_manager_path,
                           entry->name, g_drag_dest, sizeof(g_drag_dest)) < 0) {
                return;
            }
            if (fm_drop_blocked(g_drag_dest))
                return;
            *kind = 1;
            *id = (int)visible_index;
        }
    }
}

static void file_manager_drag_status(const char *prefix, const char *name)
{
    uint32_t n = 0, i;
    char *out = g_file_manager_status;

    for (i = 0; prefix[i] && n < sizeof(g_file_manager_status) - 1u; ++i)
        out[n++] = prefix[i];
    for (i = 0; name[i] && n < sizeof(g_file_manager_status) - 1u; ++i)
        out[n++] = name[i];
    out[n] = '\0';
}

int kbd_alt_down(void);
static int g_drop_copy;
static int g_drop_fb;               /* moves that fell back to a copy */

/* drag out of a ZIP: extract the item into the drop folder */
static const char *fm_drop_zip_out(const char *src, const char *name)
{
    char zf[256], zi[256], dest[256];
    int kind;

    if (!fm_zip_resolve(src, zf, zi) || !zi[0])
        return "Item no longer exists";
    if (fm_zip_open(zf, 0) < 0)
        return "Cannot open archive";
    kind = fm_zip_kind(zi);
    if (!kind)
        return "Item no longer exists";
    if (file_manager_free_name_in(g_drag_dest, name, kind == 2, dest,
                                  sizeof(dest)) < 0)
        return "Could not choose a name";
    (void)fm_zip_extract_to(zi, g_drag_dest, fm_base(dest), 0);
    if (g_zip_bad) {
        (void)file_manager_remove_tree(dest);
        return g_zip_err[0] ? g_zip_err : "Extract failed";
    }
    fm_undo_add(dest, NULL);
    return NULL;
}

static const char *fm_drop_one(const char *name)
{
    int copy = g_drop_copy;
    if (fm_base(name) != name)
        return "Open the folder first";
    char source[256], destination[256];
    fs_stat_t st;
    uint32_t n;

    if (file_manager_make_child_path(g_file_manager_path, name, source,
                                     sizeof(source)) < 0 ||
        file_manager_make_child_path(g_drag_dest, name, destination,
                                     sizeof(destination)) < 0)
        return "Path too long";
    if (g_zip_mode)
        return fm_drop_zip_out(source, name);
    n = (uint32_t)strlen(source);
    if (!copy && file_manager_is_protected(source))
        return "System folder is protected";
    if (strlen(g_drag_dest) >= n && memcmp(g_drag_dest, source, n) == 0 &&
        (g_drag_dest[n] == '/' || g_drag_dest[n] == '\0'))
        return "Cannot move a folder into itself";
    if (fs_stat(destination, &st) >= 0)
        return "Name already exists there";
    if (copy) {
        if (file_manager_copy_tree(source, destination, 0) < 0) {
            (void)file_manager_remove_tree(destination);
            return "Copy failed: no space left";
        }
        fm_undo_add(destination, NULL);
        return NULL;
    }
    if (fs_rename(source, destination) < 0) {
        /* rename refused: copy instead, the source stays. No undo entry:
         * undo only renames back, it would not remove this copy. */
        if (file_manager_copy_tree(source, destination, 0) < 0) {
            (void)file_manager_remove_tree(destination);
            return "Move not allowed";
        }
        ++g_drop_fb;
        return NULL;
    }
    fm_undo_add(source, destination);
    return NULL;
}

static void file_manager_drop_move(void)
{
    const char *message = NULL;
    int k, ok = 0;

    g_drop_copy = kbd_alt_down() || g_zip_mode;   /* out of a ZIP: always a copy */
    g_drop_fb = 0;
    fm_undo_begin(g_drop_copy ? 2 : 1);

    fm_collect(g_drag_multi ? NULL : g_drag_name);
    for (k = 0; k < g_ops_n; ++k) {
        const char *one = fm_drop_one(g_ops_name[k]);
        if (one)
            message = one;
        else
            ++ok;
    }
    file_manager_refresh();
    if (message && !ok)
        strcpy(g_file_manager_status, message);
    else if (message)
        fm_status_count((uint32_t)ok, " moved, some failed");
    else if (g_drop_fb)
        fm_status_count((uint32_t)g_drop_fb, " copied instead of moved");
    else if (ok > 1)
        fm_status_count((uint32_t)ok, g_drop_copy ? " items copied" : " items moved");
    else
        strcpy(g_file_manager_status,
               g_drop_copy ? "Copied" : !disk_fs_is_ready() ? "Moved (RAM only)" :
               fs_disk_save_ok() ? "Moved" : "Disk save failed");
}

/* marks every item whose card touches the rubber band; returns 1 if the set
 * changed */
static int fm_band_apply(void)
{
    uint32_t x, y, w, h, sidebar_w, content_x, content_y, content_w, details_x;
    uint32_t columns, rows, cell_w, cell_h, capacity, content_h, grid_top, i;
    int show_details, changed = 0;
    int bx0 = g_band_x0 < g_band_x1 ? g_band_x0 : g_band_x1;
    int bx1 = g_band_x0 < g_band_x1 ? g_band_x1 : g_band_x0;
    int by0 = g_band_y0 < g_band_y1 ? g_band_y0 : g_band_y1;
    int by1 = g_band_y0 < g_band_y1 ? g_band_y1 : g_band_y0;

    file_manager_layout(&x, &y, &w, &h);
    file_manager_content_layout(x, y, w, h, &sidebar_w, &content_x, &content_y,
                                &content_w, &details_x, &show_details);
    content_h = h - 162u;
    file_manager_grid_metrics(content_w, content_h - 78u - fm_zip_strip_h(), &columns, &rows, &cell_w,
                              &cell_h, &capacity);
    if (capacity > (uint32_t)g_file_manager_visible_count)
        capacity = (uint32_t)g_file_manager_visible_count;
    grid_top = content_y + 78u + fm_zip_strip_h();
    for (i = 0; i < capacity; ++i) {
        uint32_t item = g_file_manager_scroll_offset + i;
        int e = g_file_manager_visible[item];
        int cx = (int)(content_x + 4u + (i % columns) * cell_w);
        int cy = (int)(grid_top + 2u + (i / columns) * cell_h);
        int hit = bx0 < cx + (int)cell_w - 8 && bx1 > cx &&
                  by0 < cy + (int)cell_h - 8 && by1 > cy &&
                  !file_manager_is_dots(g_file_manager_entries[e].name);
        if (hit != (g_sel[e] != 0)) {
            g_sel[e] = (uint8_t)hit;
            g_sel_count += hit ? 1 : -1;
            changed = 1;
        }
    }
    g_file_manager_selected = -1;
    return changed;
}

/* called every poll while a drag may be in progress */
static void fm_ed_mouse_drag(void)
{
    int px, py;
    uint32_t x, y, w, h, rows, np, tick = pit_get_ticks(), cy;
    static uint32_t last_scroll;
    int changed = 0;

    if (!file_manager_left_down()) {
        g_ed_mdrag = 0;
        if (g_ed_anchor == g_viewer_cursor)
            g_ed_anchor = FM_ED_NONE;
        return;
    }
    mouse_get_position(&px, &py);
    file_manager_viewer_layout(&x, &y, &w, &h);
    rows = (h - 80u) / 18u;
    cy = py < (int)(y + 50u) ? y + 50u :
         (py > (int)(y + h - 36u) ? y + h - 36u : (uint32_t)py);
    if (tick - last_scroll >= 3u) {
        if (py < (int)(y + 46u) && g_viewer_scroll) {
            --g_viewer_scroll;
            last_scroll = tick;
            changed = 1;
        } else if (py > (int)(y + h - 34u) &&
                   g_viewer_scroll + rows < g_viewer_lines) {
            ++g_viewer_scroll;
            last_scroll = tick;
            changed = 1;
        }
    }
    if (changed)
        fm_stream_check();
    np = file_manager_viewer_hit_test(px < (int)(x + 52u) ? x + 52u : (uint32_t)px,
                                      cy, x, y, w);
    if (np != g_viewer_cursor) {
        g_viewer_cursor = np;
        changed = 1;
    }
    if (changed) {
        mouse_clear_cursor();
        file_manager_draw();
        mouse_draw_cursor();
    }
}

static void file_manager_drag_update(void)
{
    int px, py, kind, id, down, copy, mx, my;

    if (!g_file_manager_open || g_viewer_open || g_file_manager_create_kind ||
        g_file_manager_context_open) {
        file_manager_drag_cancel();
        return;
    }
    mouse_get_position(&px, &py);
    down = file_manager_left_down();

    if (!down) {
        int had_drop = 0;
        uint32_t item = g_drag_visible;
        int was = g_drag_state;
        if (was == 2) {
            /* look again at the release point: outside the window = cancel */
            file_manager_drag_target(px, py, &kind, &id);
            had_drop = kind != 0;
        }
        file_manager_drag_cancel();
        mouse_clear_cursor();
        if (was == 3) {
            fm_clear_marks();
            g_file_manager_selected = -1;
            file_manager_set_storage_status();
            file_manager_draw();
        } else if (was == 4) {
            if (g_sel_count)
                fm_status_count((uint32_t)g_sel_count,
                                g_sel_count == 1 ? " item selected" : " items selected");
            else
                file_manager_set_storage_status();
            file_manager_draw();
        } else if (was == 1) {
            file_manager_item_activate(item);
        } else if (had_drop) {
            file_manager_drop_move();
            file_manager_draw();
        } else {
            g_file_manager_status[0] = '\0';
            file_manager_set_storage_status();
            file_manager_draw();
        }
        mouse_draw_cursor();
        return;
    }

    if (g_drag_state == 3 || g_drag_state == 4) {
        int dx = px - g_drag_x0, dy = py - g_drag_y0;
        if (g_drag_state == 3) {
            if (dx * dx + dy * dy < 36)
                return;
            g_drag_state = 4;
            g_band_x0 = g_drag_x0;
            g_band_y0 = g_drag_y0;
            g_band_lx = px;
            g_band_ly = py;
            fm_clear_marks();
        } else {
            int mx = px - g_band_lx, my = py - g_band_ly;
            if (mx * mx + my * my < 100)
                return;
            g_band_lx = px;
            g_band_ly = py;
        }
        g_band_x1 = px;
        g_band_y1 = py;
        (void)fm_band_apply();
        mouse_clear_cursor();
        file_manager_draw();
        mouse_draw_cursor();
        return;
    }

    if (g_drag_state == 1) {
        int dx = px - g_drag_x0, dy = py - g_drag_y0;
        if (dx * dx + dy * dy < 36)
            return;
        g_drag_state = 2;
        g_drag_hover_kind = 0;
        g_drag_hover_id = -1;
        g_drag_px = px;
        g_drag_py = py;
        g_drag_copy_now = kbd_alt_down() || g_zip_mode;
        g_file_manager_selected = (int)g_drag_visible;
        if (g_drag_multi)
            fm_status_count((uint32_t)g_sel_count, " items - drop on a folder");
        else
            file_manager_drag_status(g_drag_copy_now ? "Copying " : "Moving ",
                                     g_drag_name);
        mouse_clear_cursor();
        file_manager_draw();
        mouse_draw_cursor();
        return;
    }

    file_manager_drag_target(px, py, &kind, &id);
    copy = kbd_alt_down() || g_zip_mode;
    mx = px - g_drag_px;
    my = py - g_drag_py;
    if (kind != g_drag_hover_kind || id != g_drag_hover_id ||
        copy != g_drag_copy_now || mx * mx + my * my >= 36) {
        g_drag_hover_kind = kind;
        g_drag_hover_id = id;
        g_drag_copy_now = copy;
        g_drag_px = px;
        g_drag_py = py;
        if (kind) {
            const char *target = g_drag_dest;
            const char *p;
            for (p = g_drag_dest; *p; ++p)
                if (*p == '/' && p[1])
                    target = p + 1;
            file_manager_drag_status(copy ? "Copy to " : "Move to ", target);
        } else if (g_drag_multi) {
            fm_status_count((uint32_t)g_sel_count, " items - drop on a folder");
        } else {
            file_manager_drag_status(copy ? "Copying " : "Moving ", g_drag_name);
        }
        mouse_clear_cursor();
        file_manager_draw();
        mouse_draw_cursor();
    }
}

static void desktop_menu_show(int show)
{
    g_menu_open = show;
    g_menu_page = SM_ALL;
    g_menu_query_len = 0u;
    g_menu_query[0] = '\0';
    desktop_compose(SM_X, sm_top(), SM_W, SM_H);
}

static void desktop_menu_repaint(void)
{
    desktop_compose(SM_X, sm_top(), SM_W, SM_H);
}

/* ---------- window animations: open, close, minimize, restore ---------- */

#define ANIM_TICKS 18u                  /* 180 ms */

/* Draws one part of the desktop into `buffer` instead of the screen. */
static void desktop_snapshot(uint32_t *buffer, const wm_rect_t *r)
{
    framebuffer_target_begin(buffer, r->x, r->y, r->w, r->h);
    desktop_draw_backdrop();
    desktop_draw_windows();
    framebuffer_target_end();
}

static int desktop_clip_rect(wm_rect_t *r)
{
    uint32_t sw = framebuffer_get_width(), sh = framebuffer_get_height();
    if (r->x >= sw || r->y >= sh)
        return 0;
    if (r->x + r->w > sw) r->w = sw - r->x;
    if (r->y + r->h > sh) r->h = sh - r->y;
    return r->w >= 100u && r->h >= 100u && r->w <= COMP_W;
}

/* A copy of what the screen shows there now: the window that is about to go.
 * NULL (no memory, odd size) just means no animation. */
static uint32_t *desktop_grab(wm_rect_t *r)
{
    uint32_t *image, x, y;

    if (!desktop_clip_rect(r))
        return NULL;
    image = (uint32_t *)kmalloc(r->w * r->h * 4u);
    if (!image)
        return NULL;
    mouse_clear_cursor();
    for (y = 0u; y < r->h; ++y)
        for (x = 0u; x < r->w; ++x)
            image[y * r->w + x] = framebuffer_get_pixel(r->x + x, r->y + y);
    mouse_draw_cursor();
    return image;
}

/* a * t + b * (256 - t), for each colour channel */
static uint32_t anim_mix(uint32_t a, uint32_t b, uint32_t t)
{
    uint32_t rb = (a & 0xFF00FFu) * t + (b & 0xFF00FFu) * (256u - t);
    uint32_t g = (a & 0x00FF00u) * t + (b & 0x00FF00u) * (256u - t);
    return ((rb >> 8) & 0xFF00FFu) | ((g >> 8) & 0x00FF00u);
}

/* Moves the picture of a window between its place and a smaller, fainter
 * copy centred on (tx, ty): towards the window when `appearing`, away from it
 * otherwise. `scale0` and `alpha0` (of 256) describe that far end. Both
 * pictures are taken once; progress follows the clock, so a slow machine just
 * shows fewer frames. Frees `image`. */
static void desktop_animate(uint32_t *image, const wm_rect_t *win,
                            int32_t tx, int32_t ty, uint32_t scale0,
                            uint32_t alpha0, int appearing)
{
    int32_t cx = (int32_t)(win->x + win->w / 2u);
    int32_t cy = (int32_t)(win->y + win->h / 2u);
    int32_t x0, y0, x1, y1;
    uint32_t *below, start, frames = 0u;
    wm_rect_t area;

    if (!g_settings.animations) {
        kfree(image);
        return;
    }

    /* everything the picture can cross */
    x0 = tx - (int32_t)(win->w * scale0 / 512u) - 1;
    y0 = ty - (int32_t)(win->h * scale0 / 512u) - 1;
    x1 = tx + (int32_t)(win->w * scale0 / 512u) + 1;
    y1 = ty + (int32_t)(win->h * scale0 / 512u) + 1;
    if ((int32_t)win->x < x0) x0 = (int32_t)win->x;
    if ((int32_t)win->y < y0) y0 = (int32_t)win->y;
    if ((int32_t)(win->x + win->w) > x1) x1 = (int32_t)(win->x + win->w);
    if ((int32_t)(win->y + win->h) > y1) y1 = (int32_t)(win->y + win->h);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    area.x = (uint32_t)x0;
    area.y = (uint32_t)y0;
    area.w = (uint32_t)(x1 - x0);
    area.h = (uint32_t)(y1 - y0);

    below = desktop_clip_rect(&area)
            ? (uint32_t *)kmalloc(area.w * area.h * 4u) : NULL;
    if (below) {
        desktop_snapshot(below, &area);
        start = pit_get_ticks();
        for (;;) {
            uint32_t elapsed = pit_get_ticks() - start, t, p, scale, alpha;
            uint32_t sw, sh, by, flags;
            int32_t left, top;

            /* the frame limit guards against a clock that stands still */
            if (elapsed >= ANIM_TICKS || ++frames > 40u)
                break;
            t = (elapsed + 2u) * 256u / (ANIM_TICKS + 2u);
            /* p: 256 = the window as it is. Fast at first, then settling. */
            p = 256u - (256u - t) * (256u - t) / 256u;
            if (!appearing)
                p = 256u - p;
            scale = scale0 + (256u - scale0) * p / 256u;
            alpha = alpha0 + (256u - alpha0) * p / 256u;
            sw = win->w * scale / 256u;
            sh = win->h * scale / 256u;
            if (!sw || !sh)
                break;
            left = tx + (cx - tx) * (int32_t)p / 256 - (int32_t)(sw / 2u) - x0;
            top = ty + (cy - ty) * (int32_t)p / 256 - (int32_t)(sh / 2u) - y0;

            for (by = 0u; by < area.h; by += COMP_H) {
                uint32_t bh = area.h - by < COMP_H ? area.h - by : COMP_H;
                uint32_t row, col;
                for (row = 0u; row < bh; ++row) {
                    int32_t y = (int32_t)(by + row);
                    uint32_t *out = g_comp + row * area.w;
                    const uint32_t *bg = below + (uint32_t)y * area.w;

                    for (col = 0u; col < area.w; ++col)
                        out[col] = bg[col];
                    if (y >= top && y < top + (int32_t)sh) {
                        const uint32_t *src = image +
                            (uint32_t)(y - top) * win->h / sh * win->w;
                        uint32_t fx = 0u, step = (win->w << 16) / sw;
                        int32_t at = left;
                        for (col = 0u; col < sw; ++col, fx += step, ++at)
                            if (at >= 0 && at < (int32_t)area.w)
                                out[at] = anim_mix(src[fx >> 16], out[at],
                                                   alpha);
                    }
                }
                framebuffer_target_begin(g_comp, area.x, area.y + by, area.w, bh);
                DESKTOP_IRQ_SAVE(flags);
                mouse_clear_cursor();
                framebuffer_target_present();
                mouse_draw_cursor();
                DESKTOP_IRQ_RESTORE(flags);
                framebuffer_target_end();
            }
        }
        kfree(below);
    }
    kfree(image);
}

/* grow from 90% and fade in, rising a little */
static void desktop_animate_open(uint32_t id)
{
    wm_rect_t r;
    uint32_t *image;

    if (window_manager_get_rect(id, &r) != 0 || !desktop_clip_rect(&r))
        return;
    image = (uint32_t *)kmalloc(r.w * r.h * 4u);
    if (!image)
        return;
    desktop_snapshot(image, &r);
    g_anim_hidden_id = id;
    desktop_animate(image, &r, (int32_t)(r.x + r.w / 2u),
                    (int32_t)(r.y + r.h / 2u) + 12, 230u, 0u, 1);
    g_anim_hidden_id = 0u;
}

/* shrink a little and fade out; `image` was grabbed before the close */
static void desktop_animate_close(uint32_t *image, const wm_rect_t *r)
{
    if (image)
        desktop_animate(image, r, (int32_t)(r->x + r->w / 2u),
                        (int32_t)(r->y + r->h / 2u) + 12, 220u, 0u, 0);
}

/* into its tab on the top bar, or back out of it */
static void desktop_animate_tab(uint32_t id, uint32_t *image,
                                const wm_rect_t *r, int restoring)
{
    uint32_t tx, ty;

    if (!image)
        return;
    if (!window_manager_tab_center(id, &tx, &ty)) {
        kfree(image);
        return;
    }
    desktop_animate(image, r, (int32_t)tx, (int32_t)ty, 20u, 64u, restoring);
}

/* a window coming back from the top bar */
static void desktop_animate_restore(uint32_t id)
{
    wm_rect_t r;
    uint32_t *image;

    if (window_manager_get_rect(id, &r) != 0 || !desktop_clip_rect(&r))
        return;
    image = (uint32_t *)kmalloc(r.w * r.h * 4u);
    if (!image)
        return;
    desktop_snapshot(image, &r);
    g_anim_hidden_id = id;
    desktop_animate_tab(id, image, &r, 1);
    g_anim_hidden_id = 0u;
}

/* The start menu rises into place, and sinks away when dismissed. Launching
 * an app closes it at once, so the window animation is not kept waiting. */
static void desktop_menu_animate(int appearing)
{
    wm_rect_t r;
    uint32_t *image;

    r.x = SM_X;
    r.y = sm_top();
    r.w = SM_W;
    r.h = SM_H;
    if (!desktop_clip_rect(&r))
        return;
    image = (uint32_t *)kmalloc(r.w * r.h * 4u);
    if (!image)
        return;
    g_menu_open = 1;
    desktop_snapshot(image, &r);
    g_menu_open = 0;                    /* what lies underneath */
    desktop_animate(image, &r, (int32_t)(r.x + r.w / 2u),
                    (int32_t)(r.y + r.h / 2u) + 32, 256u, 0u, appearing);
    g_menu_open = appearing;
}

static void desktop_menu_open(uint32_t page)
{
    g_menu_page = page;
    g_menu_query_len = 0u;
    g_menu_query[0] = '\0';
    desktop_menu_animate(1);
    g_menu_open = 1;                    /* also when there was no animation */
    desktop_menu_repaint();
}

static void desktop_menu_dismiss(void)
{
    desktop_menu_animate(0);
    desktop_menu_show(0);
}

/* app: position in the dock and in the start menu */
static void desktop_launch_app(uint32_t app)
{
    uint32_t windows_before = window_manager_count();

    sm_remember(app);
    if (app >= SM_BUILTIN) {
        const ui_app_t *registered = ui_app_get((int)(app - SM_BUILTIN));
        if (registered)
            registered->open();
        desktop_redraw_windows();
    } else if (app == 6u) {
        desktop_open_clock_window();
    } else if (app == 5u) {
        desktop_open_docs_window();
    } else if (app == 4u) {
        desktop_open_calculator_window();
    } else if (app == 2u) {
        (void)notes_open();
    } else if (app == 3u) {
        /* Open an empty viewer canvas; its + tile opens Pictures. */
        (void)image_viewer_open_empty();
    } else if (app == 0u) {
        file_manager_create_defaults();
        if (!g_file_manager_history_count)
            file_manager_history_reset();
        else
            file_manager_refresh();
        desktop_open_file_manager_window();
    } else if (app == 1u) {
        desktop_open_terminal_window();
    }
    /* only for a window that was not there; Files has its own animation */
    if (app != 0u && window_manager_count() > windows_before)
        desktop_animate_open(window_manager_focused_id());
    desktop_redraw_windows();
}

static void desktop_power(int restart)
{
    uint32_t i;
    /* closing saves unsaved text; disk writes themselves are synchronous */
    docs_close();
    notes_close();
    __asm__ volatile("cli");
    if (restart) {
        for (i = 0u; i < 100000u && (inb(0x64) & 2u); ++i)
            ;
        outb(0xFEu, 0x64);                  /* keyboard controller reset line */
        for (i = 0u; i < 1000000u; ++i)
            outb(0u, 0x80);                     /* short delay */
        {   /* still alive: an empty IDT turns the next interrupt into a reset */
            struct { uint16_t limit; uint32_t base; } __attribute__((packed))
                none = { 0u, 0u };
            __asm__ volatile("lidt %0; int3" : : "m"(none));
        }
    } else {
        acpi_poweroff();                    /* ACPI S5: real PCs and QEMU; returns only when it failed */
        outw(0x2000u, 0x604);               /* QEMU */
        outw(0x2000u, 0xB004);              /* Bochs, old QEMU */
        outw(0x3400u, 0x4004);              /* VirtualBox */
        /* none of them worked: leave the screen with a message */
        framebuffer_fill_rect(0u, 0u, framebuffer_get_width(),
                              framebuffer_get_height(), gui_color(5u, 2u, 16u));
        gui_text_centered(0u, framebuffer_get_height() / 2u,
                          framebuffer_get_width(),
                          "It is now safe to turn off your computer", 1,
                          gui_color(240u, 236u, 255u));
    }
    for (;;)
        __asm__ volatile("hlt");
}

/* which grid cell is under the pointer: the app number, or -1 */
static int sm_app_at(uint32_t px, uint32_t py)
{
    uint32_t list[SM_MAX], n, i, y = sm_top();
    n = sm_matches(list);
    for (i = 0u; i < n; ++i) {
        uint32_t cx = SM_X + SM_GRID_X + (i % SM_COLS) * SM_CELL_W;
        uint32_t cy = y + SM_GRID_Y + (i / SM_COLS) * SM_CELL_H;
        if (px >= cx && px < cx + SM_CELL_W && py >= cy && py < cy + SM_CELL_H)
            return (int)list[i];
    }
    return -1;
}

static void desktop_open_settings_window(void);

static void sm_set_page(uint32_t page)
{
    g_sm_first = 0u;
    if (page == SM_SETTINGS) {
        desktop_menu_show(0);
        desktop_open_settings_window();
        return;
    }
    g_menu_page = page;
    g_menu_query_len = 0u;
    g_menu_query[0] = '\0';
    desktop_menu_repaint();
}

/* While the menu is open it owns the mouse. */
static void desktop_menu_click(uint32_t px, uint32_t py)
{
    uint32_t y = sm_top(), dock_item, i;
    int app;

    if (framebuffer_dock_hit_test(px, py, &dock_item)) {
        if (dock_item == FRAMEBUFFER_DOCK_MENU) {
            desktop_menu_dismiss();
        } else {
            desktop_menu_show(0);
            desktop_launch_app(dock_item);
        }
        return;
    }
    if (px < SM_X || px >= SM_X + SM_W || py < y || py >= y + SM_H) {
        desktop_menu_dismiss();
        return;
    }
    if (py >= y + 22u && py < y + 58u && px >= SM_X + SM_W - 84u) {
        sm_set_page(px < SM_X + SM_W - 47u ? SM_POWER : SM_SETTINGS);
        return;
    }
    if (px < SM_X + SM_SIDE) {
        for (i = 0u; i < SM_PAGES; ++i) {
            uint32_t iy = y + SM_GRID_Y + i * SM_ITEM_H;
            if (py >= iy && py < iy + SM_ITEM_H)
                sm_set_page(i);
        }
        return;
    }
    app = sm_app_at(px, py);
    if (app == (int)SM_MORE) {
        g_sm_first += SM_PER_PAGE - 1u;     /* wraps in sm_matches */
        desktop_menu_repaint();
        return;
    }
    if (app >= 0) {
        desktop_menu_show(0);
        desktop_launch_app((uint32_t)app);
        return;
    }
    if (g_menu_page == SM_POWER && !g_menu_query_len &&
        px >= SM_X + SM_SIDE + 40u && px < SM_X + SM_W - 40u) {
        for (i = 0u; i < 2u; ++i) {
            uint32_t by = y + SM_GRID_Y + 40u + i * 62u;
            if (py >= by && py < by + 48u)
                desktop_power(i == 0u);
        }
    }
}

/* right click: add or remove a favorite; outside the menu it closes it */
static void desktop_menu_right_click(uint32_t px, uint32_t py)
{
    uint32_t y = sm_top();
    int app = sm_app_at(px, py);

    if (app == (int)SM_MORE)
        return;
    if (app >= 0) {
        g_menu_favorite[app] ^= 1u;
        sm_fav_save();
        desktop_menu_repaint();
    } else if (px < SM_X || px >= SM_X + SM_W || py < y || py >= y + SM_H) {
        desktop_menu_dismiss();
    }
}

static void desktop_menu_key(char key)
{
    uint32_t list[SM_MAX];

    if (key == 0x1B) {
        desktop_menu_dismiss();
        return;
    }
    if (key == '\n' || key == '\r') {
        if (sm_matches(list)) {
            desktop_menu_show(0);
            desktop_launch_app(list[0]);
        }
        return;
    }
    if (key == '\b' || key == 127) {
        if (g_menu_query_len)
            --g_menu_query_len;
    } else if (key >= ' ' && key < 127 && g_menu_query_len + 1u < SM_QUERY) {
        g_menu_query[g_menu_query_len++] = key;
    } else {
        return;
    }
    g_menu_query[g_menu_query_len] = '\0';
    g_sm_first = 0u;
    desktop_menu_repaint();
}

/* Magnify the dock icon under the pointer, unless something covers the dock. */
static void desktop_update_dock_hover(void)
{
    int mx, my, slot = -1;
    uint32_t id, x, y, w, h;

    /* full-screen apps hide the dock: leave the screen alone */
    if (notes_is_open() || image_viewer_is_open())
        return;
    mouse_get_position(&mx, &my);
    if (g_settings.dock_zoom && mx >= 0 && my >= 0 && !mouse_left_down() &&
        window_manager_hit_test((uint32_t)mx, (uint32_t)my, &id) == WM_HIT_NONE)
        slot = framebuffer_dock_slot_at((uint32_t)mx, (uint32_t)my);
    if (framebuffer_dock_set_hover(slot)) {
        framebuffer_dock_area(&x, &y, &w, &h);
        mouse_clear_cursor();
        desktop_compose(x, y, w, h);
        mouse_draw_cursor();
    }
}

/* ---------- screenshot dialog ---------- */

/* The dialog and the region frame are drawn straight on the screen and the
 * pixels under them are put back afterwards. Nothing else repaints while they
 * are up, so this also works on top of Notes and the image viewer. */

#define SHOT_W      384u
#define SHOT_H      236u
#define SHOT_BTN_W  112u
#define SHOT_EDGE   8192u               /* two widths and two heights */

enum { SHOT_OFF, SHOT_DIALOG, SHOT_SELECT, SHOT_DRAG, SHOT_WAIT };
enum { SHOT_FULL, SHOT_WINDOW, SHOT_REGION };

/* this capture's choices; they start from Settings > Screenshot */
static int g_shot_state, g_shot_mode, g_shot_delay, g_shot_pointer;
static uint32_t *g_shot_under;          /* what the dialog or hint covers */
static wm_rect_t g_shot_box, g_shot_area;
static uint32_t g_shot_x0, g_shot_y0, g_shot_due, g_shot_left;
static uint32_t g_shot_edge[SHOT_EDGE];

static const uint32_t shot_delays[3] = { 0u, 3u, 5u };

static void shot_uncover(void)
{
    uint32_t x, y;
    if (!g_shot_under)
        return;
    mouse_clear_cursor();
    for (y = 0u; y < g_shot_box.h; ++y)
        for (x = 0u; x < g_shot_box.w; ++x)
            framebuffer_put_pixel(g_shot_box.x + x, g_shot_box.y + y,
                                  g_shot_under[y * g_shot_box.w + x]);
    mouse_draw_cursor();
    kfree(g_shot_under);
    g_shot_under = NULL;
}

static void shot_button(uint32_t x, uint32_t y, uint32_t w,
                        const char *label, int on)
{
    gui_box(x, y, w, 30u, 7u, on ? C_ACCENT : C_LINE, on ? C_SELECT : C_FIELD);
    gui_text_centered(x, y + 7u, w, label, on, on ? C_TEXT : C_MUTED);
}

static void shot_draw(void)
{
    static const char *const modes[3] = { "Full screen", "Window", "Region" };
    static const char *const delays[3] = { "No delay", "3 seconds", "5 seconds" };
    uint32_t x = g_shot_box.x, y = g_shot_box.y, i;

    mouse_clear_cursor();
    gui_box(x, y, SHOT_W, SHOT_H, 12u, C_ACCENT, C_WINDOW);
    gui_text(x + 16u, y + 12u, "Screenshot", SHOT_W - 32u, 1, C_TEXT);
    for (i = 0u; i < 3u; ++i) {
        uint32_t bx = x + 16u + i * (SHOT_BTN_W + 8u);
        shot_button(bx, y + 44u, SHOT_BTN_W, modes[i], (int)i == g_shot_mode);
        shot_button(bx, y + 104u, SHOT_BTN_W, delays[i], (int)i == g_shot_delay);
    }
    gui_text(x + 16u, y + 84u, "Delay", 120u, 0, C_MUTED);
    shot_button(x + 16u, y + 144u, SHOT_W - 32u,
                g_shot_pointer ? "Mouse pointer: shown" : "Mouse pointer: hidden",
                g_shot_pointer);
    shot_button(x + 136u, y + 190u, SHOT_BTN_W, "Cancel", 0);
    shot_button(x + 256u, y + 190u, SHOT_BTN_W, "Capture", 1);
    mouse_draw_cursor();
}

static void shot_close(void)
{
    shot_uncover();
    g_shot_state = SHOT_OFF;
}

static void shot_take(void)
{
    char name[32], body[48];
    wm_rect_t r;
    int ok;

    r.x = r.y = 0u;
    r.w = framebuffer_get_width();
    r.h = framebuffer_get_height();
    if (g_shot_mode == SHOT_REGION) {
        r = g_shot_area;
    } else if (g_shot_mode == SHOT_WINDOW && !notes_is_open() &&
               !image_viewer_is_open()) {
        /* no window on the desktop: keep the full screen */
        wm_rect_t win;
        uint32_t id = window_manager_focused_id();
        if (id && !window_manager_is_minimized(id) &&
            desktop_window_rect(id, &win) == 0)
            r = win;
    }
    g_shot_state = SHOT_OFF;

    if (g_toast_on && !notes_is_open() && !image_viewer_is_open()) {
        g_toast_on = 0;                 /* the pop-up is not part of it */
        desktop_compose_toast();
    }
    if (g_shot_pointer)
        mouse_draw_cursor();
    else
        mouse_clear_cursor();
    ok = screenshot_save_rect(r.x, r.y, r.w, r.h, name, sizeof(name)) == 0;
    mouse_draw_cursor();
    if (ok) {
        strcpy(body, "Pictures/");
        strcpy(body + 9, name);
        desktop_notify("pictures", "Screenshot saved", body);
    } else {
        desktop_notify("pictures", "Screenshot", "Could not save the picture");
    }
}

/* the choices are made: take it now or after the delay */
static void shot_start(void)
{
    if (!shot_delays[g_shot_delay]) {
        shot_take();
        return;
    }
    g_shot_state = SHOT_WAIT;
    g_shot_left = shot_delays[g_shot_delay];
    g_shot_due = pit_get_ticks() + 100u;    /* the PIT runs at 100 Hz */
    {
        char body[] = "Taking it in 0 s";
        body[13] = (char)('0' + g_shot_left);
        desktop_notify("pictures", "Screenshot", body);
    }
}

static void shot_capture_pressed(void)
{
    static const char hint[] = "Drag to select an area - Esc to cancel";

    shot_uncover();
    if (g_shot_mode != SHOT_REGION) {
        shot_start();
        return;
    }
    g_shot_box.w = 360u;
    g_shot_box.h = 100u;                    /* desktop_grab's smallest box */
    g_shot_box.x = (framebuffer_get_width() - g_shot_box.w) / 2u;
    g_shot_box.y = framebuffer_top_bar_height() + 8u;
    g_shot_under = desktop_grab(&g_shot_box);
    if (g_shot_under) {
        mouse_clear_cursor();
        gui_box(g_shot_box.x, g_shot_box.y, g_shot_box.w, 34u, 8u,
                C_ACCENT, C_WINDOW);
        gui_text_centered(g_shot_box.x, g_shot_box.y + 9u, g_shot_box.w,
                          hint, 0, C_TEXT);
        mouse_draw_cursor();
    }
    g_shot_state = SHOT_SELECT;
}

static void shot_open(void)
{
    if (g_shot_state != SHOT_OFF && g_shot_state != SHOT_WAIT)
        return;
    if (g_toast_on && !notes_is_open() && !image_viewer_is_open()) {
        g_toast_on = 0;
        desktop_compose_toast();
    }
    g_shot_mode = g_settings.shot_mode;
    g_shot_delay = g_settings.shot_delay;
    g_shot_pointer = g_settings.shot_pointer;
    if (!g_settings.shot_ask) {
        shot_capture_pressed();
        return;
    }
    g_shot_box.w = SHOT_W;
    g_shot_box.h = SHOT_H;
    g_shot_box.x = (framebuffer_get_width() - SHOT_W) / 2u;
    g_shot_box.y = (framebuffer_get_height() - SHOT_H) / 2u;
    framebuffer_set_cursor_shape(FRAMEBUFFER_CURSOR_ARROW);
    g_shot_under = framebuffer_get_width() >= SHOT_W &&
                   framebuffer_get_height() >= SHOT_H
                   ? desktop_grab(&g_shot_box) : NULL;
    if (!g_shot_under) {                /* no room for a dialog: just do it */
        g_shot_mode = SHOT_FULL;
        shot_take();
        return;
    }
    g_shot_state = SHOT_DIALOG;
    shot_draw();
}

/* Walks the one pixel frame around the area: draws it and remembers what was
 * there, or puts that back. */
static void shot_frame(int draw)
{
    const wm_rect_t *a = &g_shot_area;
    uint32_t i, n = 0u, total = 2u * (a->w + a->h);

    if (!a->w || !a->h || total > SHOT_EDGE)
        return;
    for (i = 0u; i < total; ++i) {
        /* backwards when restoring: the corners are visited twice */
        uint32_t k = draw ? i : total - 1u - i, x, y;
        if (k < 2u * a->w) {
            x = a->x + k % a->w;
            y = k < a->w ? a->y : a->y + a->h - 1u;
        } else {
            n = k - 2u * a->w;
            x = n < a->h ? a->x : a->x + a->w - 1u;
            y = a->y + n % a->h;
        }
        if (draw) {
            g_shot_edge[k] = framebuffer_get_pixel(x, y);
            framebuffer_put_pixel(x, y, C_ACCENT);
        } else {
            framebuffer_put_pixel(x, y, g_shot_edge[k]);
        }
    }
}

static void shot_key(char key)
{
    if (key == 0x1B) {
        if (g_shot_state == SHOT_DRAG) {
            mouse_clear_cursor();
            shot_frame(0);
            mouse_draw_cursor();
        }
        shot_close();
        return;
    }
    if (g_shot_state != SHOT_DIALOG)
        return;
    if (key == '\r' || key == '\n' || key == KBD_KEY_SCREENSHOT) {
        shot_capture_pressed();
        return;
    }
    if (key >= '1' && key <= '3')
        g_shot_mode = key - '1';
    else if (key == 0x02)                       /* Left */
        g_shot_mode = (g_shot_mode + 2) % 3;
    else if (key == 0x06 || key == '\t')        /* Right */
        g_shot_mode = (g_shot_mode + 1) % 3;
    else if (key == 'd' || key == 'D')
        g_shot_delay = (g_shot_delay + 1) % 3;
    else if (key == 'p' || key == 'P')
        g_shot_pointer = !g_shot_pointer;
    else
        return;
    shot_draw();
}

static void shot_click(uint32_t px, uint32_t py)
{
    uint32_t x = px - g_shot_box.x, y = py - g_shot_box.y, i;

    if (x >= SHOT_W || y >= SHOT_H) {           /* outside: cancel */
        shot_close();
        return;
    }
    for (i = 0u; i < 3u; ++i) {
        uint32_t bx = 16u + i * (SHOT_BTN_W + 8u);
        if (x < bx || x >= bx + SHOT_BTN_W)
            continue;
        if (y >= 44u && y < 74u)
            g_shot_mode = (int)i;
        else if (y >= 104u && y < 134u)
            g_shot_delay = (int)i;
    }
    if (y >= 144u && y < 174u && x >= 16u && x < SHOT_W - 16u)
        g_shot_pointer = !g_shot_pointer;
    if (y >= 190u && y < 220u) {
        if (x >= 256u && x < 256u + SHOT_BTN_W) {
            shot_capture_pressed();
            return;
        }
        if (x >= 136u && x < 136u + SHOT_BTN_W) {
            shot_close();
            return;
        }
    }
    shot_draw();
}

/* from the main loop. Returns 1 while the dialog or the selection owns the
 * mouse and nothing else may repaint. */
static int shot_poll(void)
{
    int cx, cy, px, py;
    uint32_t flags, mx, my;
    wm_rect_t area;

    if (g_shot_state == SHOT_OFF)
        return 0;
    if (g_shot_state == SHOT_WAIT) {    /* the desktop keeps running */
        if ((int32_t)(pit_get_ticks() - g_shot_due) >= 0) {
            g_shot_due += 100u;
            if (!--g_shot_left)
                shot_take();
        }
        return 0;
    }
    (void)mouse_take_right_click(&cx, &cy);
    if (g_shot_state == SHOT_DIALOG) {
        if (mouse_take_left_click(&cx, &cy))
            shot_click((uint32_t)cx, (uint32_t)cy);
        return 1;
    }
    if (g_shot_state == SHOT_SELECT) {
        if (mouse_take_left_click(&cx, &cy)) {
            shot_uncover();             /* the hint */
            g_shot_x0 = (uint32_t)cx;
            g_shot_y0 = (uint32_t)cy;
            g_shot_area.w = g_shot_area.h = 0u;
            g_shot_state = SHOT_DRAG;
        }
        return 1;
    }

    mouse_get_position(&px, &py);
    mx = px < 0 ? 0u : (uint32_t)px;
    my = py < 0 ? 0u : (uint32_t)py;
    area.x = mx < g_shot_x0 ? mx : g_shot_x0;
    area.y = my < g_shot_y0 ? my : g_shot_y0;
    area.w = (mx < g_shot_x0 ? g_shot_x0 - mx : mx - g_shot_x0) + 1u;
    area.h = (my < g_shot_y0 ? g_shot_y0 - my : my - g_shot_y0) + 1u;

    if (mouse_left_down()) {
        if (area.x != g_shot_area.x || area.y != g_shot_area.y ||
            area.w != g_shot_area.w || area.h != g_shot_area.h) {
            DESKTOP_IRQ_SAVE(flags);
            mouse_clear_cursor();
            shot_frame(0);
            g_shot_area = area;
            shot_frame(1);
            mouse_draw_cursor();
            DESKTOP_IRQ_RESTORE(flags);
        }
        return 1;
    }
    mouse_clear_cursor();
    shot_frame(0);
    mouse_draw_cursor();
    g_shot_area = area;
    if (area.w < 4u || area.h < 4u)     /* a click, not a drag: try again */
        g_shot_state = SHOT_SELECT;
    else
        shot_start();
    return 1;
}

void desktop_gui_poll(void)
{
    int click_x, click_y;
    int had_search_focus;
    uint32_t x, y, w, h;

    desktop_stack_watch();
    net_poll();                         /* answer ARP and pings */
    mouse_poll();
    mouse_apply_usb_packet();

    if (!framebuffer_is_available() || framebuffer_get_width() < 420u ||
        framebuffer_get_height() < 360u)
        return;
    if (shot_poll())
        return;

    /* A short opening sweep across the frame; redraw at 20 fps for 0.9 s. */
    if (g_file_manager_animation_active && g_file_manager_open &&
        !g_viewer_open && !notes_is_open() && !image_viewer_is_open() &&
        !window_manager_dragging() && !g_switch_active &&
        window_manager_top_visible() == g_file_manager_window_id) {
        uint32_t tick = pit_get_ticks();
        if (tick - g_file_manager_animation_last_frame >= 5u) {
            g_file_manager_animation_last_frame = tick;
            if (tick - g_file_manager_animation_start >= 90u)
                g_file_manager_animation_active = 0;
            mouse_clear_cursor();
            file_manager_draw();
            mouse_draw_cursor();
        }
    }

    /* the image viewer fills in its thumbnails one at a time while nothing else is going on */
    if (image_viewer_is_open() && image_viewer_wants_idle()) {
        mouse_clear_cursor();
        image_viewer_idle();
        mouse_draw_cursor();
    }

    /* the image viewer: dragging the picture with the mouse */
    if (image_viewer_is_open()) {
        int vx, vy;
        mouse_get_position(&vx, &vy);
        if (image_viewer_pointer(vx < 0 ? 0u : (uint32_t)vx, vy < 0 ? 0u : (uint32_t)vy,
                                 mouse_left_down())) {
            mouse_clear_cursor();
            image_viewer_redraw();
            mouse_draw_cursor();
        }
    }

    /* letting go of Alt picks the window the strip has selected */
    if (g_switch_active && !kbd_alt_down())
        desktop_switch_end(1);
    if (g_switch_active)
        switch_tick();

    /* أنيميشن الترمنال: pit 100Hz => ticks * 10 = ms */
    /* a drag in progress: follow the pointer, nothing else happens meanwhile */
    if (window_manager_dragging()) {
        if (mouse_left_down()) {
            desktop_drag_step();
            return;
        }
        desktop_finish_drag();
    }
    desktop_update_cursor_shape();
    desktop_update_dock_hover();
    desktop_notify_tick();
    desktop_settings_tick();
    if (g_browser_window_id &&
        !window_manager_is_minimized(g_browser_window_id) && browser_tick()) {
        desktop_browser_redraw();
        mouse_draw_cursor();
    }

    /* the clock: look once a second, repaint the top bar when the minute
     * changes (full-screen apps cover it, so leave them alone) */
    {
        static uint32_t clock_checked;
        static int shown_minute = -1;
        uint32_t now = pit_get_ticks();
        if (now - clock_checked >= 100u && !g_switch_active &&
            !notes_is_open() && !image_viewer_is_open() && !mouse_left_down()) {
            rtc_time_t t;
            clock_checked = now;
            sysstat_sample();
            {
                uint32_t sx, sy, sw, sh;
                if (framebuffer_stats_widget_rect(&sx, &sy, &sw, &sh))
                    desktop_compose(sx, sy, sw, sh);
            }
            rtc_read(&t);
            if ((int)t.minute != shown_minute) {
                shown_minute = (int)t.minute;
                desktop_refresh_taskbar();
                {
                    uint32_t cx, cy, cw, ch;
                    if (framebuffer_clock_widget_rect(&cx, &cy, &cw, &ch))
                        desktop_compose(cx, cy, cw, ch);
                }
            }
        }
    }

    /* the terminal animates straight on the screen, so only when it is the
     * top window (nothing can overlap it) */
    if (terminal_app_is_open() && g_terminal_window_id && !notes_is_open() &&
        !image_viewer_is_open() &&
        !g_switch_active && !g_nc_open &&
        window_manager_top_visible() == g_terminal_window_id) {
        int terminal_state = terminal_app_tick(pit_get_ticks() * 10u);
        if (terminal_state >= 2) {
            /* a program printed something (or finished): repaint the text */
            mouse_clear_cursor();
            desktop_draw_terminal();
            mouse_draw_cursor();
        } else if (terminal_state) {
            mouse_clear_cursor();
            terminal_app_draw_anim();
            mouse_draw_cursor();
        }
    }

    {
        static int system_dirs_checked;
        if (!system_dirs_checked) {
            system_dirs_checked = 1;
            if (!g_window_manager_initialized) {
                window_manager_init();
                g_window_manager_initialized = 1;
            }
            nebula_ensure_system_dirs();
            (void)wallpaper_load_config();
            settings_load();
            hda_set_volume(settings_volume());
            sm_fav_load();
            desktop_notify("launcher", "Welcome, Raslen", "NebulaOS is ready");
            /* the boot screen has no desktop icons yet: compose it once */
            if (!g_file_manager_open)
                desktop_redraw_windows();
        }
    }

    {
        static uint32_t last_background_tick;
        uint32_t tick = pit_get_ticks();
        if (!g_file_manager_open && !g_viewer_open && !notes_is_open() &&
            !image_viewer_is_open() &&
            !terminal_app_is_open() && !calculator_is_open() &&
            !docs_is_open() && !g_clock_window_id && !g_file_manager_create_kind && !g_menu_open && !g_nc_open &&
            !wallpaper_active() &&
            tick - last_background_tick >= 8u) {
            last_background_tick = tick;
            mouse_clear_cursor();
            (void)framebuffer_animate_background(tick);
            mouse_draw_cursor();
        }
    }

    {
        static uint32_t last_frame;
        uint32_t now = pit_get_ticks();
        int redraw = 0, px, py;
        if (now - last_frame >= 2u) {
            last_frame = now;
            {
                uint32_t before = window_manager_count();
                int fired = ui_timers_run(now);
                window_poll_closed();
                redraw = window_animate_widgets() | fired;
                if (window_manager_count() != before)
                    desktop_compose(0u, 0u, framebuffer_get_width(),
                                    framebuffer_get_height());
            }
            if (g_api_drag_type) {
                mouse_get_position(&px, &py);
                if (px != g_api_drag_x || py != g_api_drag_y) {
                    g_api_drag_x = px;
                    g_api_drag_y = py;
                    redraw |= window_mouse_event((nebula_u32)g_api_drag_type,
                                                 NB_MOUSE_DRAG, px, py);
                }
                if (!mouse_left_down()) {
                    redraw |= window_mouse_event((nebula_u32)g_api_drag_type,
                                                 NB_MOUSE_UP, px, py);
                    g_api_drag_type = 0;
                }
            }
            if (mouse_left_down()) {            /* slider dragging */
                mouse_get_position(&px, &py);
                redraw |= window_drag_widgets(px, py);
            } else {
                redraw |= window_release_widgets();
            }
        }
        if (redraw) {
            mouse_clear_cursor();
            desktop_redraw_windows();
            mouse_draw_cursor();
        }
    }
    {
        static uint32_t last_tick;
        uint32_t tick = pit_get_ticks();
        if (tick - last_tick >= 20u) {      /* five checks a second */
            clock_time_t now;
            int fired;
            last_tick = tick;
            desktop_clock_now(&now);
            fired = clock_tick(&g_clock, &now, tick);
            if (fired) {                    /* show it even if it was closed */
                int tab = g_clock.tab;
                desktop_notify("clock",
                               g_clock.ringing == 2 ? "Timer" : "Alarm",
                               g_clock.ringing == 2 ? "Time is up"
                                                    : "Your alarm is ringing");
                desktop_open_clock_window();
                g_clock.tab = tab;
                (void)window_manager_focus(g_clock_window_id);
            }
            if (g_clock_window_id &&
                !window_manager_is_minimized(g_clock_window_id) &&
                (fired || now.sec != g_clock_last_sec)) {
                g_clock_last_sec = now.sec;
                mouse_clear_cursor();
                desktop_clock_redraw();
                mouse_draw_cursor();
            }
        }
    }

    if (g_drag_state)
        file_manager_drag_update();
    if (g_viewer_open && g_ed_mdrag)
        fm_ed_mouse_drag();

    /* background zip extraction: one slice per pass */
    if (g_job.active && !file_manager_left_down() && !g_drag_state &&
        fm_job_step() && g_file_manager_open) {
        mouse_clear_cursor();
        file_manager_draw();
        mouse_draw_cursor();
    }

    /* idle: make one thumbnail for the folder on screen */
    if (g_file_manager_open && !g_viewer_open && !g_drag_state &&
        !file_manager_left_down() && thumbnail_work()) {
        mouse_clear_cursor();
        file_manager_draw();
        mouse_draw_cursor();
    }

    if (mouse_take_right_click(&click_x, &click_y)) {
        mouse_clear_cursor();
        if (g_nc_open) {
            nc_show(0);
            mouse_draw_cursor();
            return;
        }
        if (g_menu_open) {
            desktop_menu_right_click((uint32_t)click_x, (uint32_t)click_y);
            mouse_draw_cursor();
            return;
        }
        if (g_viewer_open) {
            fm_ed_right_click((uint32_t)click_x, (uint32_t)click_y);
            file_manager_draw();
            mouse_draw_cursor();
            return;
        }
        if (g_viewer_open || notes_is_open() || image_viewer_is_open() ||
            desktop_calculator_focused() || desktop_docs_focused() ||
            desktop_clock_focused() || desktop_settings_focused() ||
            (terminal_app_is_open() &&
             window_manager_focused_type() == WM_WINDOW_TERMINAL)) {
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
                content_h = h - 162u;
                file_manager_grid_metrics(content_w, content_h - 78u - fm_zip_strip_h(), &columns,
                    &rows, &cell_w, &cell_h, &capacity);
                if (capacity > (uint32_t)g_file_manager_visible_count)
                    capacity = (uint32_t)g_file_manager_visible_count;
                file_manager_clamp_scroll(capacity);
                grid_top = content_y + 78u + fm_zip_strip_h();
                grid_h = content_h - 78u - fm_zip_strip_h();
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
                            if (!(g_sel_count > 1 && g_sel[entry_index]))
                                fm_clear_marks();
                            g_file_manager_selected = (int)visible_index;
                        }
                    }
                }
                g_file_manager_context_x = (uint32_t)click_x;
                g_file_manager_context_y = (uint32_t)click_y;
                {
                    int acts[12];
                    menu_h = (uint32_t)file_manager_menu_actions(acts) * 36u;
                }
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

    if (g_switch_active) {      /* a click picks a card, elsewhere cancels */
        int card = switch_card_at((uint32_t)click_x, (uint32_t)click_y);
        if (card >= 0)
            g_switch_sel = (uint32_t)card;
        desktop_switch_end(card >= 0);
        return;
    }
    mouse_clear_cursor();
    if (g_menu_open) {
        desktop_menu_click((uint32_t)click_x, (uint32_t)click_y);
        mouse_draw_cursor();
        return;
    }
    if (image_viewer_is_open()) {
        /* full screen: the dock and taskbar underneath must not see this click */
        {
            int action = image_viewer_handle_click((uint32_t)click_x,
                                                   (uint32_t)click_y);
            if (action == 2) {
                image_viewer_close();
                if (desktop_file_picker_open("/home/Pictures",
                                             desktop_image_picker_finish,
                                             NULL) < 0)
                    (void)image_viewer_open_empty();
                desktop_redraw_windows();
            } else if (!image_viewer_is_open()) {
                desktop_redraw_windows();
            } else if (action) {
                image_viewer_draw();
            }
        }
        mouse_draw_cursor();
        return;
    }
    if (notes_is_open()) {
        /* full screen: the dock and taskbar underneath must not see this click */
        notes_handle_click((uint32_t)click_x, (uint32_t)click_y);
        if (notes_is_open())
            notes_draw_update();
        else
            desktop_redraw_windows();
        mouse_draw_cursor();
        return;
    }
    {
        uint32_t window_id, dock_item;
        int on_bell = (uint32_t)click_y < framebuffer_top_bar_height() &&
                      (uint32_t)click_x >= framebuffer_get_width() - 76u &&
                      (uint32_t)click_x < framebuffer_get_width() - 44u;
        if (g_nc_open) {
            wm_rect_t r;
            nc_rect(&r, NULL);
            if ((uint32_t)click_x - r.x < r.w && (uint32_t)click_y - r.y < r.h) {
                nc_click((uint32_t)click_x, (uint32_t)click_y);
                mouse_draw_cursor();
                return;
            }
            nc_show(0);                 /* a click elsewhere closes it */
            if (on_bell) {
                mouse_draw_cursor();
                return;
            }
        } else if (on_bell) {
            nc_show(1);
            mouse_draw_cursor();
            return;
        }
        if ((uint32_t)click_y < framebuffer_top_bar_height() &&
            (uint32_t)click_x >= framebuffer_get_width() - 44u) {
            desktop_menu_open(SM_POWER);
            mouse_draw_cursor();
            return;
        }
        if (window_manager_taskbar_hit_test((uint32_t)click_x,
                (uint32_t)click_y, &window_id)) {
            /* a tab: raise/restore the window, or minimize it if it is the
             * one already on top */
            if (window_id == window_manager_focused_id() &&
                !window_manager_is_minimized(window_id))
                desktop_minimize_window(window_id);
            else
                desktop_focus_window(window_id);
            mouse_draw_cursor();
            return;
        }
        {
            uint32_t tx, ty, tw, th;
            if (g_toast_on &&
                framebuffer_notify_toast_rect(&tx, &ty, &tw, &th) &&
                (uint32_t)click_x - tx < tw && (uint32_t)click_y - ty < th) {
                g_toast_on = 0;         /* a click dismisses the pop-up */
                desktop_compose_toast();
                mouse_draw_cursor();
                return;
            }
        }
        if (desktop_handle_window_click((uint32_t)click_x, (uint32_t)click_y)) {
            mouse_draw_cursor();
            return;
        }
        {
            int icon = desktop_icon_at((uint32_t)click_x, (uint32_t)click_y);
            uint32_t hit_id;
            {
                uint32_t nx, ny, nw, nh;    /* "Clear" on the card */
                if (notify_count() &&
                    framebuffer_notify_card_rect(&nx, &ny, &nw, &nh) &&
                    (uint32_t)click_x - (nx + nw - 70u) < 70u &&
                    (uint32_t)click_y - ny < 34u &&
                    window_manager_hit_test((uint32_t)click_x,
                        (uint32_t)click_y, &hit_id) == WM_HIT_NONE) {
                    notify_clear();
                    mouse_draw_cursor();
                    return;
                }
            }
            if (icon >= 0 &&
                window_manager_hit_test((uint32_t)click_x, (uint32_t)click_y,
                                        &hit_id) == WM_HIT_NONE) {
                if (!desktop_icons[icon].path)
                    desktop_launch_app(1u);
                else if (desktop_open_file_manager_at(desktop_icons[icon].path) == 0)
                    desktop_redraw_windows();
                mouse_draw_cursor();
                return;
            }
        }
        if (framebuffer_dock_hit_test((uint32_t)click_x,
                                      (uint32_t)click_y, &dock_item)) {
            if (dock_item == FRAMEBUFFER_DOCK_MENU)
                desktop_menu_open(SM_ALL);
            else
                desktop_launch_app(dock_item);
            return;
        }
    }
    if (desktop_api_focused()) {
        uint32_t hit_id;
        wm_rect_t r;
        if (window_manager_hit_test((uint32_t)click_x, (uint32_t)click_y,
                                    &hit_id) != WM_HIT_NONE &&
            hit_id == window_manager_focused_id() &&
            window_manager_get_rect(hit_id, &r) == 0) {
            if ((uint32_t)click_y >= r.y + WM_TITLE_H) {
                uint32_t before = window_manager_count();
                uint32_t type = (uint32_t)window_manager_focused_type();
                window_click_widgets((nebula_u32)type, (int)click_x, (int)click_y);
                if (window_mouse_event((nebula_u32)type, NB_MOUSE_DOWN,
                                       (int)click_x, (int)click_y)) {
                    g_api_drag_type = type;
                    g_api_drag_x = (int)click_x;
                    g_api_drag_y = (int)click_y;
                }
                if (window_manager_count() != before)     /* opened or closed */
                    desktop_compose(0u, 0u, framebuffer_get_width(),
                                    framebuffer_get_height());
                else
                    desktop_redraw_windows();
            }
            mouse_draw_cursor();
            return;
        }
    }
    if (desktop_settings_focused()) {
        uint32_t hit_id;
        if (window_manager_hit_test((uint32_t)click_x, (uint32_t)click_y,
                                    &hit_id) != WM_HIT_NONE &&
            hit_id == g_settings_window_id) {
            desktop_settings_click((uint32_t)click_x, (uint32_t)click_y);
            mouse_draw_cursor();
            return;
        }
    }
    if (g_browser_window_id &&
        window_manager_focused_id() == g_browser_window_id) {
        uint32_t hit_id;
        wm_rect_t r;
        if (window_manager_hit_test((uint32_t)click_x, (uint32_t)click_y,
                                    &hit_id) != WM_HIT_NONE &&
            hit_id == g_browser_window_id &&
            window_manager_get_rect(hit_id, &r) == 0) {
            browser_click((int)((uint32_t)click_x - r.x),
                          (int)((uint32_t)click_y - r.y));
            desktop_browser_redraw();
            mouse_draw_cursor();
            return;
        }
    }
    if (desktop_clock_focused()) {
        uint32_t hit_id;
        wm_rect_t r;
        if (window_manager_hit_test((uint32_t)click_x, (uint32_t)click_y,
                                    &hit_id) != WM_HIT_NONE &&
            hit_id == g_clock_window_id &&
            window_manager_get_rect(hit_id, &r) == 0) {
            clock_time_t now;
            desktop_clock_now(&now);
            clock_click(&g_clock, &now, (int)((uint32_t)click_x - r.x),
                        (int)((uint32_t)click_y - r.y));
            desktop_clock_redraw();
            mouse_draw_cursor();
            return;
        }
    }
    if (desktop_docs_focused()) {
        uint32_t hit_id;
        if (window_manager_hit_test((uint32_t)click_x, (uint32_t)click_y,
                                    &hit_id) != WM_HIT_NONE &&
            hit_id == g_docs_window_id) {
            docs_handle_click((uint32_t)click_x, (uint32_t)click_y);
            desktop_draw_docs();
            mouse_draw_cursor();
            return;
        }
    }
    if (desktop_calculator_focused()) {
        uint32_t hit_id;
        if (window_manager_hit_test((uint32_t)click_x, (uint32_t)click_y,
                                    &hit_id) != WM_HIT_NONE &&
            hit_id == g_calc_window_id) {
            calculator_handle_click((uint32_t)click_x, (uint32_t)click_y);
            desktop_draw_calculator();
            mouse_draw_cursor();
            return;
        }
    }
    if (terminal_app_is_open() &&
        window_manager_focused_type() == WM_WINDOW_TERMINAL) {
        terminal_app_handle_click((uint32_t)click_x, (uint32_t)click_y);
        if (terminal_app_is_open()) {
            desktop_draw_terminal();
        } else {
            desktop_close_terminal_gone();
            g_terminal_window_id = 0;
            desktop_redraw_windows();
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
        search_x = x + w - 260u;
        if ((uint32_t)click_x < search_x ||
            (uint32_t)click_x >= search_x + 240u ||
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
            int acts[12];
            uint32_t rows = (uint32_t)file_manager_menu_actions(acts);
            if ((uint32_t)click_x >= cx && (uint32_t)click_x < cx + 180u &&
                (uint32_t)click_y >= cy &&
                (uint32_t)click_y < cy + rows * 36u) {
                uint32_t row = ((uint32_t)click_y - cy) / 36u;
                g_file_manager_create_length = 0;
                g_file_manager_create_name[0] = '\0';
                g_file_manager_create_error[0] = '\0';
                switch (acts[row]) {
                case ACT_OPEN:
                    if (g_file_manager_context_target.type == FS_TYPE_DIR)
                        file_manager_enter(&g_file_manager_context_target);
                    else
                        file_manager_open_viewer(&g_file_manager_context_target);
                    break;
                case ACT_COPY:
                    fm_clip_set(g_file_manager_context_target.name, 0);
                    break;
                case ACT_RESTORE:
                    fm_restore_items(g_file_manager_context_target.name);
                    break;
                case ACT_SELECT_ALL:
                    fm_select_all();
                    break;
                case ACT_SORT:
                    fm_sort_cycle();
                    break;
                case ACT_PROPS:
                    fm_properties();
                    break;
                case ACT_FAV:
                    fm_fav_toggle_target();
                    break;
                case ACT_VIEW:
                    g_fm_list = !g_fm_list;
                    g_file_manager_scroll_offset = 0;
                    break;
                case ACT_EMPTY_TRASH:
                    g_file_manager_create_kind = 7;
                    break;
                case ACT_RENAME:
                    if (fm_base(g_file_manager_context_target.name) !=
                        g_file_manager_context_target.name) {
                        strcpy(g_file_manager_status, "Open the folder first");
                        break;
                    }
                    g_file_manager_create_kind = 3;
                    strcpy(g_file_manager_create_name,
                           g_file_manager_context_target.name);
                    g_file_manager_create_length =
                        (uint32_t)strlen(g_file_manager_create_name);
                    break;
                case ACT_MOVE:
                    g_file_manager_create_kind = 4;
                    break;
                case ACT_DELETE:
                    if (fm_in_trash())
                        g_file_manager_create_kind = 5;
                    else
                        fm_trash_items(g_file_manager_context_target.name);
                    break;
                case ACT_WALLPAPER:
                    file_manager_set_wallpaper(g_file_manager_action_source);
                    break;
                case ACT_DEFAULT_WALL:
                    wallpaper_clear();
                    (void)wallpaper_save_config();
                    file_manager_redraw_background();
                    strcpy(g_file_manager_status, "Default wallpaper");
                    break;
                case ACT_PASTE:
                    file_manager_paste();
                    break;
                case ACT_NEW_FOLDER:
                    g_file_manager_create_kind = 1;
                    break;
                case ACT_NEW_FILE:
                    g_file_manager_create_kind = 2;
                    break;
                case ACT_TERMINAL: {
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
                        desktop_open_terminal_window();
                        desktop_redraw_windows();
                    } else {
                        strcpy(g_file_manager_status, "Cannot open terminal here");
                    }
                    break; }
                }
            }
        }
        if (g_file_manager_open || terminal_app_is_open())
            desktop_redraw_windows();
    } else if (!g_file_manager_open) {
        /* Dock launches are handled before routing clicks to a focused app. */
    } else {
        file_manager_layout(&x, &y, &w, &h);
        if ((uint32_t)click_x >= x + w - 40u && (uint32_t)click_x < x + w &&
            (uint32_t)click_y >= y && (uint32_t)click_y < y + 40u) {
            g_file_manager_open = 0;
            window_manager_close(g_file_manager_window_id);
            g_file_manager_window_id = 0;
            g_file_manager_context_open = 0;
            desktop_redraw_windows();
        } else if ((uint32_t)click_y >= y + 54u &&
                   (uint32_t)click_y < y + 84u &&
                   (uint32_t)click_x >= x + 16u &&
                   (uint32_t)click_x < x + w - 16u) {
            uint32_t search_x = x + w - 260u;
            if ((uint32_t)click_x >= search_x &&
                (uint32_t)click_x < search_x + 240u) {
                g_file_manager_search_active = 1;
                if (g_file_manager_search_length &&
                    (uint32_t)click_x >= search_x + 210u) {
                    g_file_manager_search_length = 0;
                    g_file_manager_search[0] = '\0';
                    file_manager_refresh();
                }
                file_manager_draw();
            } else if ((uint32_t)click_x >= x + 18u && (uint32_t)click_x < x + 50u) {
                (void)file_manager_history_move(-1);
                file_manager_draw();
            } else if ((uint32_t)click_x >= x + 70u &&
                       (uint32_t)click_x < x + 102u) {
                (void)file_manager_history_move(1);
                file_manager_draw();
            } else if (g_file_picker_active &&
                       (uint32_t)click_x >= x + w - 314u &&
                       (uint32_t)click_x < x + w - 270u) {
                file_picker_choose_selected();
            } else if ((uint32_t)click_x >= x + 128u &&
                       (uint32_t)click_x < x + w - 260u &&
                       fm_crumb_hit(x + 134u, w - (g_file_picker_active ? 452u : 400u),
                                    (uint32_t)click_x, g_crumb_target)) {
                if (strcmp(g_crumb_target, g_file_manager_path) != 0) {
                    g_file_manager_search_length = 0;
                    g_file_manager_search[0] = '\0';
                    (void)file_manager_navigate(g_crumb_target, 1);
                }
                file_manager_draw();
            } else if ((uint32_t)click_x >= x + 128u) {
                g_file_manager_create_kind = 6;
                g_file_manager_create_length = 0;
                g_file_manager_create_name[0] = '\0';
                g_file_manager_create_error[0] = '\0';
                file_manager_draw();
            }
        } else if ((uint32_t)click_y >= y + 116u &&
                   (uint32_t)click_y < y + h - 46u &&
                   (uint32_t)click_x >= x + 16u &&
                   (uint32_t)click_x < x + 16u + (w < 680u ? 132u : 198u)) {
            uint32_t place;
            if ((uint32_t)click_y >= y + 149u) {
                place = ((uint32_t)click_y - (y + 149u)) / 36u;
                if (place < file_manager_place_fit(h)) {
                    (void)file_manager_navigate(
                        fm_place_path(place), 1);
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
            content_h = h - 162u;
            file_manager_grid_metrics(content_w, content_h - 78u - fm_zip_strip_h(), &columns, &rows,
                &cell_w, &cell_h, &capacity);
            if (capacity > (uint32_t)g_file_manager_visible_count)
                capacity = (uint32_t)g_file_manager_visible_count;
            file_manager_clamp_scroll(capacity);
            grid_top = content_y + 78u + fm_zip_strip_h();
            grid_h = content_h - 78u - fm_zip_strip_h();
            if (fm_job_click(click_x, click_y, x, y, w, h)) {
                file_manager_draw();
            } else if (fm_tab_click(click_x, click_y, content_x, content_y, content_w)) {
                file_manager_draw();
            } else if (fm_zip_strip_click(click_x, click_y, content_x,
                                          content_y + 78u, content_w)) {
                file_manager_draw();
            } else if (file_manager_scroll_max(capacity) &&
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
                    if (strcmp(entry->name, "..") == 0 ||
                        strcmp(entry->name, ".") == 0 ||
                        file_manager_make_child_path(g_file_manager_path,
                            entry->name, g_drag_src, sizeof(g_drag_src)) < 0) {
                        file_manager_item_activate(visible_index);
                    } else {
                        /* decided on release: click, or drag and drop */
                        strcpy(g_drag_name, entry->name);
                        g_drag_is_dir = entry->type == FS_TYPE_DIR;
                        g_drag_visible = visible_index;
                        g_drag_multi = g_sel_count > 1 && g_sel[entry_index];
                        g_drag_x0 = click_x;
                        g_drag_y0 = click_y;
                        g_drag_hover_kind = 0;
                        g_drag_hover_id = -1;
                        g_drag_state = 1;
                    }
                } else if ((uint32_t)click_x >= content_x + 4u &&
                           (uint32_t)click_x < content_x + content_w - 16u &&
                           (uint32_t)click_y >= grid_top &&
                           (uint32_t)click_y < grid_top + grid_h) {
                    /* empty space: a click clears the selection, a drag
                     * draws a rubber band */
                    g_drag_x0 = click_x;
                    g_drag_y0 = click_y;
                    g_drag_state = 3;
                }
            }
        }
    }

    mouse_draw_cursor();
}

/* اختصار الكيبورد (T): يرجع 1 كان فتح الترمنال */
int desktop_gui_open_terminal(void)
{
    if (!framebuffer_is_available())
        return 0;
    mouse_clear_cursor();
    desktop_open_terminal_window();
    desktop_redraw_windows();
    mouse_draw_cursor();
    return 1;
}

int desktop_gui_wants_keyboard(void)
{
    if (g_shot_state == SHOT_DIALOG || g_shot_state == SHOT_SELECT ||
        g_shot_state == SHOT_DRAG)
        return 1;
    if (g_nc_open || ns_open)
        return 1;
    /* with two or more windows the GUI also takes the keys, for Alt+Tab */
    if (window_manager_count() >= 2u)
        return 1;
    return g_menu_open || (terminal_app_is_open() &&
            !window_manager_is_minimized(g_terminal_window_id)) ||
           (g_file_manager_open && g_file_manager_window_id &&
            window_manager_focused_id() == g_file_manager_window_id &&
            !window_manager_is_minimized(g_file_manager_window_id)) ||
           g_viewer_open || notes_is_open() || image_viewer_is_open() ||
           desktop_calculator_focused() || desktop_docs_focused() ||
            desktop_clock_focused() || desktop_api_focused() ||
            desktop_settings_focused() ||
           (g_browser_window_id &&
            window_manager_focused_id() == g_browser_window_id &&
            !window_manager_is_minimized(g_browser_window_id)) ||
           g_file_manager_search_active ||
           (g_file_manager_create_kind >= 1 && g_file_manager_create_kind <= 4) ||
           g_file_manager_create_kind == 6;
}

void desktop_gui_handle_key(char key)
{
    int accepted = 0;
    uint32_t input_limit;
    /* before anything else reads the key: the picture has to show the screen
     * as it is, menus and all */
    if (g_shot_state == SHOT_DIALOG || g_shot_state == SHOT_SELECT ||
        g_shot_state == SHOT_DRAG) {
        shot_key(key);
        return;
    }
    if (key == KBD_KEY_SCREENSHOT) {
        shot_open();
        return;
    }
    if (g_nc_open) {
        if (key == 0x1B)
            nc_show(0);
        else if (key == 0x10 || key == 0x15)        /* Up, wheel up */
            nc_scroll(-1);
        else if (key == 0x0E || key == 0x04)        /* Down, wheel down */
            nc_scroll(1);
        return;
    }
    if (ns_open) {
        ns_key(key);
        return;
    }
    if (key == 0x0B && !g_switch_active && !g_menu_open && !g_viewer_open &&
        !notes_is_open() && !image_viewer_is_open()) {
        ns_open = 1;
        ns_len = ns_count = ns_sel = 0;
        ns_query[0] = '\0';
        ns_repaint();
        return;
    }
    if (g_switch_active) {
        /* the strip is up: Tab moves the selection, Esc cancels, nothing
         * else reaches the windows */
        if (key == KBD_KEY_ALT_TAB)
            desktop_switch_step(1);
        else if (key == KBD_KEY_ALT_SHIFT_TAB)
            desktop_switch_step(-1);
        else if (key == 0x1B)
            desktop_switch_end(0);
        return;
    }
    if (g_menu_open) {
        mouse_clear_cursor();
        desktop_menu_key(key);
        mouse_draw_cursor();
        return;
    }
    if (key == 0x1B && (g_drag_state == 1 || g_drag_state == 2)) {
        /* Esc during a drag: nothing moves, nothing opens */
        file_manager_drag_cancel();
        g_file_manager_status[0] = '\0';
        mouse_clear_cursor();
        file_manager_set_storage_status();
        file_manager_draw();
        mouse_draw_cursor();
        return;
    }
    if (key == KBD_KEY_ALT_TAB || key == KBD_KEY_ALT_SHIFT_TAB) {
        /* Alt+Tab opens the window strip. A minimized window is restored
         * when it is picked. */
        if (notes_is_open() || image_viewer_is_open() ||
            window_manager_count() < 2u)
            return;
        desktop_switch_step(key == KBD_KEY_ALT_TAB ? 1 : -1);
        return;
    }
    if (image_viewer_is_open()) {
        mouse_clear_cursor();
        image_viewer_handle_key(key);
        if (image_viewer_is_open())
            image_viewer_draw();
        else
            desktop_redraw_windows();
        mouse_draw_cursor();
        return;
    }
    if (notes_is_open()) {
        mouse_clear_cursor();
        notes_handle_key(key);
        if (notes_is_open())
            notes_draw_update();
        else
            desktop_redraw_windows();
        mouse_draw_cursor();
        return;
    }
    if (desktop_api_focused()) {
        mouse_clear_cursor();
        if (key == 27)
            desktop_close_window(window_manager_focused_id());
        else if (window_key_widgets((nebula_u32)window_manager_focused_type(), key))
            desktop_redraw_windows();
        mouse_draw_cursor();
        return;
    }
    if (desktop_settings_focused()) {
        mouse_clear_cursor();
        if (key == 27)
            desktop_close_window(g_settings_window_id);
        mouse_draw_cursor();
        return;
    }
    if (g_browser_window_id &&
        window_manager_focused_id() == g_browser_window_id &&
        !window_manager_is_minimized(g_browser_window_id)) {
        mouse_clear_cursor();
        if (browser_key(key))
            desktop_browser_redraw();
        else if (key == 27)
            desktop_close_window(g_browser_window_id);
        mouse_draw_cursor();
        return;
    }
    if (desktop_clock_focused()) {
        mouse_clear_cursor();
        if (key == 27)
            desktop_close_window(g_clock_window_id);
        else if (key == ',')
            desktop_clock_month(-1);
        else if (key == '.')
            desktop_clock_month(1);
        mouse_draw_cursor();
        return;
    }
    if (desktop_docs_focused()) {
        mouse_clear_cursor();
        if (key == 27)
            desktop_close_window(g_docs_window_id);
        else {
            docs_handle_key(key);
            desktop_draw_docs();
        }
        mouse_draw_cursor();
        return;
    }
    if (desktop_calculator_focused()) {
        mouse_clear_cursor();
        if (key == 27)
            desktop_close_window(g_calc_window_id);
        else {
            calculator_handle_key(key);
            desktop_draw_calculator();
        }
        mouse_draw_cursor();
        return;
    }
    /* "=" on an empty desktop opens the calculator */
    if (key == '=' && window_manager_visible_count() == 0u && !g_viewer_open &&
        !notes_is_open() && !image_viewer_is_open() &&
        !g_file_picker_active && !g_file_manager_create_kind) {
        mouse_clear_cursor();
        desktop_open_calculator_window();
        desktop_redraw_windows();
        mouse_draw_cursor();
        return;
    }
    if (terminal_app_is_open() &&
        window_manager_focused_type() == WM_WINDOW_TERMINAL) {
        mouse_clear_cursor();
        terminal_app_handle_key(key);
        if (terminal_app_is_open() &&
            window_manager_focused_type() == WM_WINDOW_TERMINAL)
            desktop_draw_terminal_dirty();
        else if (terminal_app_is_open())
            desktop_redraw_windows();
        else {
            desktop_close_terminal_gone();
            g_terminal_window_id = 0;
            desktop_redraw_windows();
        }
        mouse_draw_cursor();
        return;
    }
    if (g_viewer_open) {
        if (key == 0x15 || key == 0x04) {
            /* mouse wheel (the drivers send these) and PageUp/PageDown */
            uint32_t vx, vy, vw, vh, rows, maximum;
            file_manager_viewer_layout(&vx, &vy, &vw, &vh);
            rows = (vh - 80u) / 18u;
            maximum = g_viewer_lines > rows ? g_viewer_lines - rows : 0u;
            if (key == 0x15)
                g_viewer_scroll = g_viewer_scroll > 3u ? g_viewer_scroll - 3u : 0u;
            else
                g_viewer_scroll = g_viewer_scroll + 3u < maximum
                                      ? g_viewer_scroll + 3u : maximum;
            fm_stream_check();
            mouse_clear_cursor();
            file_manager_draw();
            mouse_draw_cursor();
            return;
        }
        if (g_ed_menu_open) {
            g_ed_menu_open = 0;
            if (key == 0x1B) {
                mouse_clear_cursor();
                file_manager_draw();
                mouse_draw_cursor();
                return;
            }
        }
        if ((key == 0x07 || key == 0x12 || key == 0x0B) && !g_ed_find_on) {
            fm_ed_open_bar(key == 0x07 ? 0 : key == 0x12 ? 1 : 2);
            mouse_clear_cursor();
            file_manager_draw();
            mouse_draw_cursor();
            return;
        }
        if (g_ed_find_on) {
            mouse_clear_cursor();
            (void)fm_ed_find_key(key);
            file_manager_draw();
            mouse_draw_cursor();
            return;
        }
        if (key == 0x1B) {
            mouse_clear_cursor();
            if (g_viewer_editing) {
                uint32_t length = 0;
                int rc = app_file_load_text(g_viewer_path, g_viewer_text,
                    sizeof(g_viewer_text), &length);
                g_viewer_editing = 0;
                g_viewer_dirty = 0;
                g_viewer_cursor = rc >= 0 ? length : 0u;
                fm_ed_reset();
            } else if (!g_viewer_dirty) {
                g_viewer_open = 0;
            }
            file_manager_draw();
            mouse_draw_cursor();
        } else {
            mouse_clear_cursor();
            fm_ed_key(key);
            file_manager_viewer_keep_cursor_visible();
            file_manager_draw();
            mouse_draw_cursor();
        }
        return;
    }
    if ((key == 0x15 || key == 0x04) && g_file_manager_open &&
        !g_file_manager_create_kind) {
        /* wheel: one row of the grid per notch */
        uint32_t step = g_fm_columns ? g_fm_columns : 1u;
        if (key == 0x15)
            g_file_manager_scroll_offset =
                g_file_manager_scroll_offset > step
                    ? g_file_manager_scroll_offset - step : 0u;
        else
            g_file_manager_scroll_offset += step;
        file_manager_clamp_scroll(g_fm_capacity);
        mouse_clear_cursor();
        file_manager_draw();
        mouse_draw_cursor();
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
    if (!g_file_manager_create_kind) {
        if (!g_file_manager_open ||
            window_manager_focused_type() != WM_WINDOW_FILES)
            return;
        if (key == 0x1B && g_file_picker_active) {
            mouse_clear_cursor();
            file_picker_finish(NULL);
            file_manager_draw();
            mouse_draw_cursor();
            return;
        }
        if (!g_file_picker_active &&
            (key == 0x01 || key == 0x03 || key == 0x18 || key == 0x16 ||
             key == 0x7F || key == 0x1A || key == 0x07 || key == 0x12 ||
             key == 0x1C || key == 0x13 || key == 0x14 || key == 0x17)) {
            mouse_clear_cursor();
            if (key == 0x01) {
                fm_select_all();
            } else if (key == 0x03 || key == 0x18) {
                fm_clip_set(NULL, key == 0x18);
            } else if (key == 0x16) {
                if (g_clip_n)
                    file_manager_paste();
            } else if (key == 0x1A) {
                fm_undo();
            } else if (key == 0x07) {
                g_fm_list = !g_fm_list;
                g_file_manager_scroll_offset = 0;
            } else if (key == 0x13) {
                fm_sort_cycle();
            } else if (key == 0x14) {
                fm_tab_new();
            } else if (key == 0x17) {
                fm_tab_close(g_tab_cur);
            } else if (key == 0x12 || key == 0x1C) {
                fm_begin_rename();
            } else if (fm_in_trash()) {
                if (g_file_manager_selected >= 0 &&
                    g_file_manager_selected < g_file_manager_visible_count) {
                    g_file_manager_context_target = g_file_manager_entries[
                        g_file_manager_visible[g_file_manager_selected]];
                    if (file_manager_make_child_path(g_file_manager_path,
                            g_file_manager_context_target.name,
                            g_file_manager_action_source,
                            sizeof(g_file_manager_action_source)) == 0) {
                        g_file_manager_create_length = 0;
                        g_file_manager_create_name[0] = '\0';
                        g_file_manager_create_error[0] = '\0';
                        g_file_manager_create_kind = 5;
                    }
                }
            } else {
                fm_trash_items(NULL);
            }
            file_manager_draw();
            mouse_draw_cursor();
            return;
        }
        if (key == 0x0C) { /* Ctrl+L: navigate to a typed path */
            g_file_manager_create_kind = 6;
            g_file_manager_create_length = 0;
            g_file_manager_create_name[0] = '\0';
            g_file_manager_create_error[0] = '\0';
            file_manager_draw();
            return;
        }
        if ((key == '\n' || key == '\r') && g_file_picker_active &&
            g_file_manager_selected >= 0 &&
            g_file_manager_selected < g_file_manager_visible_count) {
            fs_dirent_t *selected = &g_file_manager_entries[
                g_file_manager_visible[g_file_manager_selected]];
            if (selected->type == FS_TYPE_DIR)
                file_manager_item_activate((uint32_t)g_file_manager_selected);
            else
                file_picker_choose_selected();
            return;
        }
        if (key == 0x0F && g_file_picker_active) {
            file_picker_choose_selected();
            return;
        }
        if (key == 0x10 || key == 0x0E || key == 0x02 || key == 0x06) {
            int next = g_file_manager_selected;
            int step = key == 0x10 ? -(int)(g_fm_columns ? g_fm_columns : 1u) :
                       key == 0x0E ?  (int)(g_fm_columns ? g_fm_columns : 1u) :
                       key == 0x02 ? -1 : 1;
            if (next < 0) next = 0;
            else next += step;
            if (next < 0) next = 0;
            if (next >= g_file_manager_visible_count)
                next = g_file_manager_visible_count - 1;
            if (next >= 0) {
                fm_clear_marks();
                g_file_manager_selected = next;
                if ((uint32_t)next < g_file_manager_scroll_offset)
                    g_file_manager_scroll_offset = (uint32_t)next;
                else if (g_fm_capacity &&
                         (uint32_t)next >= g_file_manager_scroll_offset + g_fm_capacity)
                    g_file_manager_scroll_offset = (uint32_t)next - g_fm_capacity + 1u;
                mouse_clear_cursor();
                file_manager_draw();
                mouse_draw_cursor();
            }
            return;
        }
        if (key == '\n' || key == '\r') {
            if (g_file_manager_selected >= 0)
                file_manager_item_activate((uint32_t)g_file_manager_selected);
            return;
        }
        return;
    }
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
