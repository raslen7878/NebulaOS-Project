#include "doc_viewer.h"
#include "../../include/framebuffer.h"
#include "../../include/fs.h"
#include "../../include/ui_font.h"

#define DOC_MAX  16384
#define LINE_H   (UI_FONT_HEIGHT + 7u)
#define MARGIN   40u
#define TOP      56u

static char g_text[DOC_MAX + 1];
static int g_open;
static uint32_t g_scroll, g_total;

static const char g_help[] =
    "NebulaOS Document Viewer\n\n"
    "j / k        line down / up\n"
    "space        next page\n"
    "mouse wheel  scroll\n"
    "q or Esc     close\n";

static void load(const char *path)
{
    int fd, n, len = 0;
    const char *msg = "Cannot open file.";
    if (!path) {
        msg = g_help;
    } else if ((fd = fs_open(path)) >= 0) {
        while (len < DOC_MAX && (n = fs_read(fd, g_text + len, DOC_MAX - len)) > 0)
            len += n;
        fs_close(fd);
        g_text[len] = '\0';
        return;
    }
    while (msg[len] && len < DOC_MAX) {
        g_text[len] = msg[len];
        ++len;
    }
    g_text[len] = '\0';
}

static uint32_t draw_char(uint32_t x, uint32_t y, uint32_t g, int visible)
{
    uint32_t gx, gy, w = ui_regular_width[g];
    if (visible)
        for (gy = 0; gy < UI_FONT_HEIGHT; ++gy)
            for (gx = 0; gx < w; ++gx)
                if (ui_regular_alpha[ui_regular_offset[g] + gy * w + gx] > 110)
                    framebuffer_put_pixel(x + gx, y + gy, framebuffer_rgb(30, 30, 35));
    return w;
}

/* wraps the text; draws the visible rows and counts all of them */
static void layout(uint32_t rows)
{
    uint32_t x = MARGIN, row = 0, right = framebuffer_get_width() - MARGIN;
    const char *p;
    for (p = g_text; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        uint32_t g;
        if (c == '\r')
            continue;
        if (c == '\n') {
            x = MARGIN;
            ++row;
            continue;
        }
        if (c == '\t')
            c = ' ';
        g = (c >= 32 && c <= 126) ? (uint32_t)(c - 32) : (uint32_t)('?' - 32);
        if (x + ui_regular_width[g] > right) {
            x = MARGIN;
            ++row;
        }
        x += draw_char(x, TOP + (row - g_scroll) * LINE_H, g,
                       row >= g_scroll && row < g_scroll + rows);
    }
    g_total = row + 1;
}

static uint32_t page_rows(void)
{
    return (framebuffer_get_height() - TOP - 16u) / LINE_H;
}

void doc_viewer_draw(void)
{
    uint32_t w = framebuffer_get_width(), h = framebuffer_get_height();
    if (!g_open)
        return;
    framebuffer_fill_rect(0, 0, w, h, framebuffer_rgb(248, 248, 245));
    framebuffer_fill_rect(0, 0, w, 40, framebuffer_rgb(45, 55, 80));
    framebuffer_draw_text(16, 14, "Document Viewer", 1, framebuffer_rgb(255, 255, 255));
    framebuffer_fill_rect(w - 40, 8, 24, 24, framebuffer_rgb(200, 60, 60));
    framebuffer_draw_text(w - 32, 16, "X", 1, framebuffer_rgb(255, 255, 255));
    layout(page_rows());
}

int doc_viewer_open(const char *path)
{
    if (!framebuffer_is_available())
        return -1;
    load(path);
    g_scroll = 0;
    g_total = 0;
    g_open = 1;
    return 0;
}

int doc_viewer_is_open(void)
{
    return g_open;
}

static void scroll_by(int delta)
{
    uint32_t rows = page_rows();
    int max = g_total > rows ? (int)(g_total - rows) : 0;
    int pos = (int)g_scroll + delta;
    g_scroll = (uint32_t)(pos < 0 ? 0 : pos > max ? max : pos);
}

void doc_viewer_handle_key(char key)
{
    if (key == 'q' || key == 0x1B)
        g_open = 0;
    else if (key == 'j')
        scroll_by(1);
    else if (key == 'k')
        scroll_by(-1);
    else if (key == ' ')
        scroll_by((int)page_rows());
    else if (key == 0x15)
        scroll_by(-3);
    else if (key == 0x04)
        scroll_by(3);
}

void doc_viewer_handle_click(uint32_t x, uint32_t y)
{
    if (x >= framebuffer_get_width() - 40 && y < 40)
        g_open = 0;
}
