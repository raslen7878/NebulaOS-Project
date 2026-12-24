/*
 *  NebulaOS Image Viewer (rewritten from scratch)
 *
 *  Opens a picture in a framed desktop viewer and lets you zoom, move around
 *  and step to the other pictures in the same folder.
 *
 *  - Own buffer. It never touches the wallpaper or its decoder buffers.
 *  - BMP (8/24/32 bit) is decoded here, row by row, straight from the file.
 *    Every other format goes through the image library (image_load).
 *  - A picture too big for the 4 MB buffer is shrunk while it is read
 *    (whole-number box filter), so memory use is bounded.
 *  - No big stack arrays, no 64-bit division, no direct framebuffer writes.
 *
 *  Keys: + / - zoom   0 fit   1 actual size   w a s d move   i info
 *        n / ] next   p / [ previous   Esc close   mouse wheel zooms
 *  Mouse: click the picture to centre it there; the arrows on both sides and
 *  the toolbar do the rest. The percentage button toggles Fit / actual size.
 */

#include "image_viewer.h"
#include "../../include/framebuffer.h"
#include "../../include/fs.h"
#include "../../include/string.h"
#include "../../include/image.h"
#include "../../include/wallpaper.h"
#include "../../include/serial.h"
#include "../../include/ui_font.h"

/* The last "[iv] ..." line on the serial port tells where a crash happened.
 * Set to 0 once everything runs fine. */
#define IV_TRACE 0

#define CAP_PX     1048576u        /* decoded picture: 1024 x 1024 pixels = 4 MB */
#define MAX_DIM    2048u           /* widest / tallest decoded picture */
#define MAX_SRC    16384u          /* widest / tallest picture we accept */
#define NAMES_MAX  64u
#define THUMB_W    120u            /* strip of small pictures under the big one */
#define THUMB_H    78u
#define THUMB_GAP  14u
#define GRID_TILE  56u
#define STRIP_H    104u
#define THUMB_CACHE 7u
#define TMP_W      240u            /* decode size for a neighbour, then cropped */
#define TMP_H      156u
#define THUMB_MAX_BYTES (6u * 1024u * 1024u)   /* do not read bigger files for a thumbnail */
#define TITLE_H    56u
#define TOOL_H     78u
#define TOP_H      (TITLE_H + TOOL_H)
#define BOT_H      40u
#define FH         ((uint32_t)UI_FONT_HEIGHT)

#define C_VIEW    framebuffer_rgb(5u, 3u, 12u)
#define C_WIN     framebuffer_rgb(12u, 5u, 27u)
#define C_BAR     framebuffer_rgb(14u, 7u, 32u)
#define C_LINE    framebuffer_rgb(66u, 32u, 112u)
#define C_BORDER  framebuffer_rgb(139u, 54u, 255u)
#define C_BTN     framebuffer_rgb(28u, 12u, 55u)
#define C_ACCENTD framebuffer_rgb(96u, 28u, 190u)
#define C_TEXT    framebuffer_rgb(232u, 238u, 250u)
#define C_MUTED   framebuffer_rgb(138u, 150u, 176u)
#define C_ACCENT  framebuffer_rgb(168u, 65u, 255u)
#define C_DANGER  framebuffer_rgb(205u, 62u, 86u)
#define C_WARN    framebuffer_rgb(255u, 196u, 61u)

#if IV_TRACE
static void trace(const char *m)
{
    serial_write("[iv] ");
    serial_write_line(m);
}
static void trace_hex(const char *m, uint32_t v)
{
    serial_write("[iv] ");
    serial_write(m);
    serial_write_hex(v);
    serial_write_line("");
}
#else
#define trace(m)         ((void)0)
#define trace_hex(m, v)  ((void)0)
#endif

/* ---- state ---------------------------------------------------------- */
enum { TH_READY = 1, TH_FAILED = 2, TH_BIG = 3 };
static int      g_open, g_loaded, g_truncated, g_native_ident;
static char     g_err[64];
static char     g_path[256], g_dir[256];
static char     g_fmt[8];

static uint32_t g_pix[CAP_PX];             /* decoded picture, 0x00RRGGBB */
static uint32_t g_tmp[TMP_W * TMP_H];      /* scratch while making a thumbnail */
static uint32_t g_th_px[THUMB_CACHE][THUMB_W * THUMB_H];
static int32_t  g_th_idx[THUMB_CACHE];     /* which picture, -1 = free */
static uint8_t  g_th_state[THUMB_CACHE];   /* TH_READY / TH_FAILED / TH_BIG */
static int      g_thumb_mode;              /* the scaler is working for a thumbnail */
static uint32_t *g_out;                    /* where the scaler writes */
static uint32_t g_src_w, g_src_h;          /* size of the file's picture */
static uint32_t g_f;                       /* shrink factor used while reading */
static uint32_t g_bw, g_bh;                /* size of the decoded buffer */

static uint8_t  g_row[MAX_SRC * 4u + 8u];  /* one file row */
static uint8_t  g_rgb[MAX_SRC * 3u];       /* one row as r,g,b */
static uint8_t  g_pal[1024];
static uint32_t g_acc[3u * MAX_DIM];       /* box-filter sums for one output row */
static uint32_t g_cur_oy, g_cnt;

static char     g_names[NAMES_MAX][FS_NAME_MAX];
static uint32_t g_sizes[NAMES_MAX];
static uint32_t g_nnames, g_idx, g_fsize;
static int      g_info;
static int      g_smooth = 1;

/* view: scale is screen pixels per buffer pixel, 16.16; centre is in buffer
 * pixels, 16.16 */
static uint32_t g_scale, g_cx, g_cy;

/* dragging the picture with the mouse */
static int      g_ptr_down, g_drag_ok, g_moved, g_dragging;
static uint32_t g_press_x, g_press_y, g_cx0, g_cy0;
static uint32_t g_sw, g_sh;

/* ---- tiny helpers --------------------------------------------------- */
static void set_err(const char *text)
{
    strncpy(g_err, text, sizeof(g_err) - 1u);
    g_err[sizeof(g_err) - 1u] = '\0';
}

static void append(char *out, uint32_t cap, const char *text)
{
    uint32_t i = (uint32_t)strlen(out), j = 0u;
    while (text[j] && i + 1u < cap)
        out[i++] = text[j++];
    out[i] = '\0';
}

static void utoa10(uint32_t value, char *out)
{
    char d[12];
    uint32_t n = 0u, i;
    do {
        d[n++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value && n < sizeof(d));
    for (i = 0u; i < n; ++i)
        out[i] = d[n - i - 1u];
    out[n] = '\0';
}

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int cmp_ci(const char *a, const char *b)
{
    while (*a && *b && lower((unsigned char)*a) == lower((unsigned char)*b)) {
        ++a;
        ++b;
    }
    return lower((unsigned char)*a) - lower((unsigned char)*b);
}

static uint32_t clampu(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* ---- text and shapes (same look as the Notes app) ------------------- */
static uint32_t glyph_of(unsigned char ch)
{
    return (ch >= 32u && ch <= 126u) ? (uint32_t)(ch - 32u) : (uint32_t)('?' - 32);
}

static uint32_t cwb(unsigned char ch, int bold)
{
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

static void blend_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                       uint32_t color, uint32_t alpha)
{
    uint32_t px, py;
    if (x >= g_sw || y >= g_sh)
        return;
    if (w > g_sw - x) w = g_sw - x;
    if (h > g_sh - y) h = g_sh - y;
    for (py = 0u; py < h; ++py)
        for (px = 0u; px < w; ++px)
            blend(x + px, y + py, color, alpha);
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

static uint32_t draw_str(uint32_t x, uint32_t y, const char *s, uint32_t max_w,
                         uint32_t color, int bold)
{
    uint32_t used = 0u;
    while (*s) {
        unsigned char ch = (unsigned char)*s;
        if (used + cwb(ch, bold) > max_w)
            break;
        used += draw_glyph(x + used, y, ch, color, bold);
        ++s;
    }
    return used;
}

static void draw_center(uint32_t x, uint32_t y, uint32_t w, const char *s,
                        uint32_t color, int bold)
{
    uint32_t tw = str_w(s, bold);
    draw_str(tw < w ? x + (w - tw) / 2u : x, y, s, w, color, bold);
}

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
            int32_t dx = (int32_t)(4u * r) - 4 * (int32_t)i - 2;
            int32_t dy = (int32_t)(4u * r) - 4 * (int32_t)j - 2;
            int32_t a = (int32_t)(4u * r) + 2 - (int32_t)isqrt32((uint32_t)(dx * dx + dy * dy));
            uint32_t alpha;
            if (a <= 0)
                continue;
            alpha = a >= 4 ? 255u : (uint32_t)a * 255u / 4u;
            blend(x + i, y + j, color, alpha);
            blend(x + w - 1u - i, y + j, color, alpha);
            blend(x + i, y + h - 1u - j, color, alpha);
            blend(x + w - 1u - i, y + h - 1u - j, color, alpha);
        }
    }
}

/* ---- shrinking while reading ---------------------------------------- */
static uint32_t pick_factor(uint32_t w, uint32_t h, uint32_t maxw, uint32_t maxh,
                            uint32_t cap)
{
    uint32_t f = 1u;
    for (;;) {
        uint32_t bw = (w + f - 1u) / f, bh = (h + f - 1u) / f;
        if (bw <= maxw && bh <= maxh && bw * bh <= cap)
            return f;
        ++f;
    }
}

static void scaler_begin(uint32_t w, uint32_t h)
{
    g_src_w = w;
    g_src_h = h;
    if (g_thumb_mode) {
        g_out = g_tmp;
        g_f = pick_factor(w, h, TMP_W, TMP_H, TMP_W * TMP_H);
    } else {
        g_out = g_pix;
        g_f = pick_factor(w, h, MAX_DIM, MAX_DIM, CAP_PX);
    }
    g_bw = (w + g_f - 1u) / g_f;
    g_bh = (h + g_f - 1u) / g_f;
    memset(g_out, 0, g_bw * g_bh * 4u);
    memset(g_acc, 0, g_bw * 12u);
    g_cur_oy = 0xFFFFFFFFu;
    g_cnt = 0u;
}

static void scaler_flush(void)
{
    uint32_t ox;
    if (g_cur_oy >= g_bh || !g_cnt)
        return;
    for (ox = 0u; ox < g_bw; ++ox) {
        uint32_t cols = g_src_w - ox * g_f, n, r, g, b;
        if (cols > g_f)
            cols = g_f;
        n = cols * g_cnt;
        r = g_acc[3u * ox] / n;
        g = g_acc[3u * ox + 1u] / n;
        b = g_acc[3u * ox + 2u] / n;
        g_out[g_cur_oy * g_bw + ox] = (r << 16) | (g << 8) | b;
    }
    memset(g_acc, 0, g_bw * 12u);
    g_cnt = 0u;
}

/* y is the row number counted from the top of the picture */
static void scaler_push(uint32_t y, const uint8_t *rgb)
{
    uint32_t oy = y / g_f, x, ox = 0u, inx = 0u;
    if (y >= g_src_h)
        return;
    if (oy != g_cur_oy) {
        scaler_flush();
        g_cur_oy = oy;
    }
    for (x = 0u; x < g_src_w; ++x) {
        g_acc[3u * ox]      += rgb[3u * x];
        g_acc[3u * ox + 1u] += rgb[3u * x + 1u];
        g_acc[3u * ox + 2u] += rgb[3u * x + 2u];
        if (++inx == g_f) {
            inx = 0u;
            ++ox;
        }
    }
    ++g_cnt;
}

static void scaler_end(void)
{
    scaler_flush();
}

/* ---- file reading --------------------------------------------------- */
static int read_full(int fd, void *buf, uint32_t n)
{
    uint32_t got = 0u;
    while (got < n) {
        int r = fs_read(fd, (char *)buf + got, (int)(n - got));
        if (r <= 0)
            return -1;
        got += (uint32_t)r;
    }
    return 0;
}

static int skip_bytes(int fd, uint32_t n)
{
    while (n) {
        uint32_t c = n > sizeof(g_row) ? (uint32_t)sizeof(g_row) : n;
        if (read_full(fd, g_row, c) < 0)
            return -1;
        n -= c;
    }
    return 0;
}

/* returns 0 = decoded, 1 = a BMP we do not decode (try the library),
 * -1 = cannot read the file */
static int load_bmp(const char *path)
{
    uint8_t fh[14], dib[124];
    uint32_t off, dsize, w, h, bpp, comp, used = 0u, consumed, row_bytes, i;
    int32_t sh;
    int bottom_up, fd;

    fd = fs_open(path);
    if (fd < 0)
        return -1;
    if (read_full(fd, fh, 14u) < 0) {
        (void)fs_close(fd);
        return -1;
    }
    if (fh[0] != 'B' || fh[1] != 'M') {            /* not a BMP: let the library try */
        (void)fs_close(fd);
        return 1;
    }
    off = le32(fh + 10);
    if (read_full(fd, dib, 4u) < 0) {
        (void)fs_close(fd);
        return -1;
    }
    dsize = le32(dib);
    if (dsize < 40u || dsize > sizeof(dib) || read_full(fd, dib + 4, dsize - 4u) < 0) {
        (void)fs_close(fd);
        return dsize < 40u || dsize > sizeof(dib) ? 1 : -1;
    }
    w = le32(dib + 4);
    sh = (int32_t)le32(dib + 8);
    bottom_up = sh > 0;
    h = (uint32_t)(sh < 0 ? -sh : sh);
    bpp = le16(dib + 14);
    comp = le32(dib + 16);
    if (dsize >= 36u)
        used = le32(dib + 32);
    if (!w || !h || w > MAX_SRC || h > MAX_SRC || le16(dib + 12) != 1u ||
        (bpp != 8u && bpp != 24u && bpp != 32u) ||
        !(comp == 0u || (comp == 3u && bpp == 32u))) {
        (void)fs_close(fd);
        return 1;
    }
    consumed = 14u + dsize;
    if (bpp == 8u) {                                /* colour table */
        uint32_t count = used ? used : 256u;
        if (count > 256u || read_full(fd, g_pal, count * 4u) < 0) {
            (void)fs_close(fd);
            return count > 256u ? 1 : -1;
        }
        memset(g_pal + count * 4u, 0, (256u - count) * 4u);
        consumed += count * 4u;
    } else {
        memset(g_pal, 0, sizeof(g_pal));
    }
    row_bytes = ((w * bpp + 31u) / 32u) * 4u;
    if (consumed > off || row_bytes > sizeof(g_row) ||
        skip_bytes(fd, off - consumed) < 0) {
        (void)fs_close(fd);
        return consumed > off || row_bytes > sizeof(g_row) ? 1 : -1;
    }

    scaler_begin(w, h);
    trace_hex("bmp width=", w);
    trace_hex("bmp height=", h);
    trace_hex("bmp shrink factor=", g_f);
    for (i = 0u; i < h; ++i) {
        uint32_t x, y = bottom_up ? h - 1u - i : i;
        if (read_full(fd, g_row, row_bytes) < 0) {
            g_truncated = 1;
            break;
        }
        if (bpp == 24u) {
            for (x = 0u; x < w; ++x) {
                g_rgb[3u * x]      = g_row[3u * x + 2u];
                g_rgb[3u * x + 1u] = g_row[3u * x + 1u];
                g_rgb[3u * x + 2u] = g_row[3u * x];
            }
        } else if (bpp == 32u) {
            for (x = 0u; x < w; ++x) {
                g_rgb[3u * x]      = g_row[4u * x + 2u];
                g_rgb[3u * x + 1u] = g_row[4u * x + 1u];
                g_rgb[3u * x + 2u] = g_row[4u * x];
            }
        } else {
            for (x = 0u; x < w; ++x) {
                const uint8_t *p = g_pal + 4u * g_row[x];
                g_rgb[3u * x]      = p[2];
                g_rgb[3u * x + 1u] = p[1];
                g_rgb[3u * x + 2u] = p[0];
            }
        }
        scaler_push(y, g_rgb);
    }
    (void)fs_close(fd);
    scaler_end();
    return 0;
}

static int load_library(const char *path)
{
    image_t im;
    uint32_t x, y;
    if (image_load(path, &im) != 0)
        return -1;
    if (!im.w || !im.h || im.w > MAX_SRC || im.h > MAX_SRC || !im.rgba) {
        image_free(&im);
        return -1;
    }
    scaler_begin(im.w, im.h);
    trace_hex("lib width=", im.w);
    trace_hex("lib height=", im.h);
    trace_hex("lib shrink factor=", g_f);
    for (y = 0u; y < im.h; ++y) {
        const uint8_t *s = im.rgba + (size_t)y * im.w * 4u;
        for (x = 0u; x < im.w; ++x) {            /* transparency over dark blue */
            uint32_t a = s[4u * x + 3u];
            g_rgb[3u * x]      = (uint8_t)((s[4u * x]      * a + 14u * (255u - a)) / 255u);
            g_rgb[3u * x + 1u] = (uint8_t)((s[4u * x + 1u] * a + 18u * (255u - a)) / 255u);
            g_rgb[3u * x + 2u] = (uint8_t)((s[4u * x + 2u] * a + 30u * (255u - a)) / 255u);
        }
        scaler_push(y, g_rgb);
    }
    scaler_end();
    image_free(&im);
    return 0;
}

static void detect_format(const char *path)
{
    uint8_t m[4] = { 0, 0, 0, 0 };
    int fd = fs_open(path);
    g_fmt[0] = '\0';
    if (fd >= 0) {
        (void)read_full(fd, m, 4u);
        (void)fs_close(fd);
    }
    if (m[0] == 'B' && m[1] == 'M')                 strcpy(g_fmt, "BMP");
    else if (m[0] == 0x89 && m[1] == 'P')           strcpy(g_fmt, "PNG");
    else if (m[0] == 0xFF && m[1] == 0xD8)          strcpy(g_fmt, "JPEG");
    else if (m[0] == 'G' && m[1] == 'I')            strcpy(g_fmt, "GIF");
    else {
        const char *dot = path, *p;
        uint32_t n = 0u;
        for (p = path; *p; ++p)
            if (*p == '.')
                dot = p + 1;
        if (dot == path)
            return;
        while (dot[n] && n < 4u) {
            g_fmt[n] = (char)(dot[n] >= 'a' && dot[n] <= 'z' ? dot[n] - 32 : dot[n]);
            ++n;
        }
        g_fmt[n] = '\0';
    }
}

/* ---- more shapes ---------------------------------------------------- */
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
    int32_t err = dx - dy, half = (int32_t)t / 2;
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

static const int8_t P_CHEV_L[] = { 66, 10, 76, 22, 44, 50, 76, 78, 66, 90, 24, 50 };
static const int8_t P_CHEV_R[] = { 34, 10, 24, 22, 56, 50, 24, 78, 34, 90, 76, 50 };

/* ---- geometry ------------------------------------------------------- */
typedef struct {
    uint32_t px, py, pw, ph;        /* the rounded window */
    uint32_t ax, ay, aw, ah;        /* where the picture is shown */
    uint32_t strip;                 /* height of the thumbnail strip below it, 0 = none */
    uint32_t r;
} geo_t;
static geo_t G;

/* how many thumbnails fit under the picture (0 = no strip) */
static uint32_t strip_slots(void)
{
    uint32_t m = g_nnames < 5u ? g_nnames : 5u;
    if (m == 1u)
        return GRID_TILE + 2u * THUMB_GAP + 2u * THUMB_W + 24u <= G.aw
                   ? 1u : 0u;
    while (m >= 2u && m * THUMB_W + (m - 1u) * THUMB_GAP +
           GRID_TILE + 2u * THUMB_GAP + THUMB_W + 24u > G.aw)
        --m;
    if (m == 1u && g_nnames > 1u)
        return 0u;
    if (m > 2u && (m & 1u) == 0u)
        --m;                            /* odd, so the current one sits in the middle */
    if (m == 2u && g_nnames > 2u)
        return 0u;                      /* two slots cannot centre it: no strip */
    return m >= 2u ? m : 0u;
}

static void update_geometry(void)
{
    uint32_t mx, my;
    g_sw = framebuffer_get_width();
    g_sh = framebuffer_get_height();
    mx = g_sw / 20u;
    my = g_sh / 25u;
    if (mx < 16u) mx = 16u;
    if (my < 12u) my = 12u;
    G.r = 16u;
    G.px = mx; G.py = my; G.pw = g_sw - 2u * mx; G.ph = g_sh - 2u * my;
    G.aw = G.pw * 78u / 100u;
    G.ax = G.px + (G.pw - G.aw) / 2u;
    G.ay = G.py + TOP_H + 9u;
    G.ah = G.ph > TOP_H + BOT_H + 18u
               ? G.ph - TOP_H - BOT_H - 18u : 1u;
    G.strip = 0u;
    if ((G.ah >= 350u && strip_slots() >= 2u) ||
        (G.ah >= 150u && g_nnames <= 1u)) {
        G.strip = STRIP_H;
        G.ah -= STRIP_H;
    }
}

/* ---- view ----------------------------------------------------------- */
static uint32_t scale_min(void) { return 0x0800u * g_f; }          /* 1/32 of actual size */
static uint32_t scale_max(void) { return (16u << 16) * g_f; }      /* 16 times */

static uint32_t inv_scale(void)
{
    return 0xFFFFFFFFu / g_scale;       /* 1 / scale in 16.16, 32-bit division */
}

/* distance of `px` screen pixels expressed in buffer pixels, 16.16 */
static uint32_t span_buf(uint32_t px)
{
    uint64_t v = (uint64_t)px * inv_scale();
    return v > 0x7FFFFFFFull ? 0x7FFFFFFFu : (uint32_t)v;
}

static void clamp_center(void)
{
    uint32_t full_w = g_bw << 16, full_h = g_bh << 16;
    uint32_t hw = span_buf(G.aw / 2u), hh = span_buf(G.ah / 2u);
    uint32_t pic_w = (uint32_t)(((uint64_t)g_bw * g_scale) >> 16);
    uint32_t pic_h = (uint32_t)(((uint64_t)g_bh * g_scale) >> 16);
    /* the picture is not larger than the window along an axis (give or take a
     * pixel of rounding): keep it centred, there is nothing to move */
    g_cx = (pic_w <= G.aw + 1u || hw >= full_w / 2u) ? full_w / 2u
                                                      : clampu(g_cx, hw, full_w - hw);
    g_cy = (pic_h <= G.ah + 1u || hh >= full_h / 2u) ? full_h / 2u
                                                      : clampu(g_cy, hh, full_h - hh);
}

static void set_scale(uint32_t s)
{
    g_scale = clampu(s, scale_min(), scale_max());
    clamp_center();
}

static uint32_t fit_scale(void)
{
    uint32_t sx = (G.aw << 16) / g_bw, sy = (G.ah << 16) / g_bh;
    uint32_t s = sx < sy ? sx : sy;
    if (s > g_f << 16)                  /* never blow a small picture up */
        s = g_f << 16;
    return clampu(s, scale_min(), scale_max());
}

static void fit_view(void)
{
    g_cx = (g_bw << 16) / 2u;
    g_cy = (g_bh << 16) / 2u;
    set_scale(fit_scale());
}

static void actual_size(void)
{
    set_scale(g_f << 16);
}

static void zoom_by(int dir)
{
    uint32_t s = g_scale;
    s = dir > 0 ? s + s / 4u + 1u : s - s / 5u - 1u;
    set_scale(s);
}

static void pan(int dx, int dy)
{
    uint32_t step_x = span_buf(G.aw / 8u), step_y = span_buf(G.ah / 8u);
    if (dx) g_cx = dx > 0 ? g_cx + step_x : (g_cx > step_x ? g_cx - step_x : 0u);
    if (dy) g_cy = dy > 0 ? g_cy + step_y : (g_cy > step_y ? g_cy - step_y : 0u);
    clamp_center();
}

/* ---- the picture ---------------------------------------------------- */
static uint32_t lerp_px(uint32_t a, uint32_t b, uint32_t t)     /* t: 0..256 */
{
    uint32_t rb = (((a & 0x00FF00FFu) * (256u - t) + (b & 0x00FF00FFu) * t) >> 8) & 0x00FF00FFu;
    uint32_t g  = (((a & 0x0000FF00u) * (256u - t) + (b & 0x0000FF00u) * t) >> 8) & 0x0000FF00u;
    return rb | g;
}

static uint32_t native(uint32_t c)
{
    if (g_native_ident)
        return c;
    return framebuffer_rgb((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c);
}

/* soft shadow and a thin edge around the picture, kept inside the area */
static void picture_shadow(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    int32_t k, X, Y;
    int32_t ax0 = (int32_t)G.ax, ay0 = (int32_t)G.ay;
    int32_t ax1 = (int32_t)(G.ax + G.aw), ay1 = (int32_t)(G.ay + G.ah);
    for (k = 0; k <= 7; ++k) {
        uint32_t alpha = k == 0 ? 255u : (uint32_t)(86 - k * 11);
        uint32_t color = k == 0 ? C_BORDER : framebuffer_rgb(0u, 0u, 4u);
        int32_t ox = k, oy = k, shift = k == 0 ? 0 : 3;
        int32_t rx0 = x0 - ox, rx1 = x1 + ox, ry0 = y0 - oy + shift, ry1 = y1 + oy + shift;
        int32_t cx0 = rx0 < ax0 ? ax0 : rx0, cx1 = rx1 > ax1 ? ax1 : rx1;
        int32_t cy0 = ry0 < ay0 ? ay0 : ry0, cy1 = ry1 > ay1 ? ay1 : ry1;
        for (X = cx0; X < cx1; ++X) {                       /* top and bottom rows */
            if (ry0 >= ay0 && ry0 < ay1 && !(X >= x0 && X < x1 && ry0 >= y0 && ry0 < y1))
                blend((uint32_t)X, (uint32_t)ry0, color, alpha);
            if (ry1 - 1 >= ay0 && ry1 - 1 < ay1 &&
                !(X >= x0 && X < x1 && ry1 - 1 >= y0 && ry1 - 1 < y1))
                blend((uint32_t)X, (uint32_t)(ry1 - 1), color, alpha);
        }
        for (Y = cy0; Y < cy1; ++Y) {                       /* left and right columns */
            if (rx0 >= ax0 && rx0 < ax1 && !(rx0 >= x0 && rx0 < x1 && Y >= y0 && Y < y1))
                blend((uint32_t)rx0, (uint32_t)Y, color, alpha);
            if (rx1 - 1 >= ax0 && rx1 - 1 < ax1 &&
                !(rx1 - 1 >= x0 && rx1 - 1 < x1 && Y >= y0 && Y < y1))
                blend((uint32_t)(rx1 - 1), (uint32_t)Y, color, alpha);
        }
    }
}

/* fast = while dragging: the margins and the shadow are already on screen and
 * do not change, so only the picture pixels are painted (no flicker) */
static void draw_picture(int fast)
{
    uint32_t inv = inv_scale(), acx = G.ax + G.aw / 2u, acy = G.ay + G.ah / 2u;
    int32_t xl, xr, yt, yb, x0, x1, y0, y1, X, Y;

    if (!fast && g_loaded)
        framebuffer_fill_rect(G.ax, G.ay, G.aw, G.ah, C_VIEW);
    if (!g_loaded)
        return;
    xl = (int32_t)acx - (int32_t)(((uint64_t)g_cx * g_scale) >> 32);
    xr = xl + (int32_t)(((uint64_t)g_bw * g_scale) >> 16);
    yt = (int32_t)acy - (int32_t)(((uint64_t)g_cy * g_scale) >> 32);
    yb = yt + (int32_t)(((uint64_t)g_bh * g_scale) >> 16);
    x0 = xl > (int32_t)G.ax ? xl : (int32_t)G.ax;
    x1 = xr < (int32_t)(G.ax + G.aw) ? xr : (int32_t)(G.ax + G.aw);
    y0 = yt > (int32_t)G.ay ? yt : (int32_t)G.ay;
    y1 = yb < (int32_t)(G.ay + G.ah) ? yb : (int32_t)(G.ay + G.ah);
    if (x0 >= x1 || y0 >= y1)
        return;
    if (!fast)
        picture_shadow(x0, y0, x1, y1);

    for (Y = y0; Y < y1; ++Y) {
        uint32_t v = (uint32_t)(((uint64_t)(uint32_t)(Y - yt) * inv) + (inv >> 1));
        uint32_t u = (uint32_t)(((uint64_t)(uint32_t)(x0 - xl) * inv) + (inv >> 1));
        uint32_t iy, fy = 0u, iy2;
        int smooth = g_smooth && g_scale < 0x10000u && !fast;
        if (smooth) {
            uint32_t vv = v > 0x8000u ? v - 0x8000u : 0u;
            iy = vv >> 16;
            fy = (vv >> 8) & 255u;
        } else {
            iy = v >> 16;
        }
        if (iy >= g_bh) iy = g_bh - 1u;
        iy2 = iy + 1u < g_bh ? iy + 1u : iy;
        for (X = x0; X < x1; ++X, u += inv) {
            uint32_t ix, ix2, c;
            if (smooth) {
                uint32_t uu = u > 0x8000u ? u - 0x8000u : 0u, fx = (uu >> 8) & 255u;
                ix = uu >> 16;
                if (ix >= g_bw) ix = g_bw - 1u;
                ix2 = ix + 1u < g_bw ? ix + 1u : ix;
                c = lerp_px(lerp_px(g_pix[iy * g_bw + ix], g_pix[iy * g_bw + ix2], fx),
                            lerp_px(g_pix[iy2 * g_bw + ix], g_pix[iy2 * g_bw + ix2], fx),
                            fy);
            } else {
                ix = u >> 16;
                if (ix >= g_bw) ix = g_bw - 1u;
                c = g_pix[iy * g_bw + ix];
            }
            framebuffer_put_pixel((uint32_t)X, (uint32_t)Y, native(c));
        }
    }
}

/* ---- the window around it ------------------------------------------- */
static uint32_t bg_color(uint32_t y)
{
    uint32_t t = g_sh > 1u ? y * 255u / (g_sh - 1u) : 0u;
    return framebuffer_rgb((uint8_t)(3u + 14u * t / 255u),
                           (uint8_t)(6u + 6u * t / 255u),
                           (uint8_t)(18u + 26u * t / 255u));
}

static void draw_backdrop(void)
{
    uint32_t left = G.ax - (G.px + 1u);
    uint32_t right = G.px + G.pw - 1u - (G.ax + G.aw);
    uint32_t lower_y = G.ay + G.ah;
    uint32_t footer_y = G.py + G.ph - BOT_H;
    uint32_t k;

    /* Leave the area where a picture belongs untouched when none is loaded. */
    blend_rect(G.px + 5u, G.py + G.ph - 2u, G.pw - 5u, 7u,
               framebuffer_rgb(1u, 0u, 7u), 72u);
    blend_rect(G.px + G.pw - 2u, G.py + 5u, 7u, G.ph - 5u,
               framebuffer_rgb(1u, 0u, 7u), 72u);
    blend_rect(G.px + 1u, G.py + 1u, G.pw - 2u, TOP_H + 8u,
               C_BAR, 202u);
    blend_rect(G.px + 1u, G.ay, left, G.ah, C_WIN, 184u);
    blend_rect(G.ax + G.aw, G.ay, right, G.ah, C_WIN, 184u);
    if (G.strip && footer_y > lower_y)
        blend_rect(G.px + 1u, lower_y, G.pw - 2u, footer_y - lower_y,
                   C_BAR, 194u);
    blend_rect(G.px + 1u, footer_y, G.pw - 2u, BOT_H - 1u,
               C_BAR, 206u);
    for (k = 1u; k <= 5u; ++k) {
        uint32_t alpha = 46u - k * 7u;
        blend_rect(G.px + G.r, G.py - k, G.pw - 2u * G.r, 1u,
                   C_BORDER, alpha);
        blend_rect(G.px + G.r, G.py + G.ph - 1u + k,
                   G.pw - 2u * G.r, 1u, C_BORDER, alpha);
        blend_rect(G.px - k, G.py + G.r, 1u, G.ph - 2u * G.r,
                   C_BORDER, alpha);
        blend_rect(G.px + G.pw - 1u + k, G.py + G.r,
                   1u, G.ph - 2u * G.r, C_BORDER, alpha);
    }
}

static void draw_edges(void)
{
    uint32_t r = G.r, i, j;
    framebuffer_fill_rect(G.px + r, G.py, G.pw - 2u * r, 2u, C_BORDER);
    framebuffer_fill_rect(G.px + r, G.py + G.ph - 2u, G.pw - 2u * r, 2u, C_BORDER);
    framebuffer_fill_rect(G.px, G.py + r, 2u, G.ph - 2u * r, C_BORDER);
    framebuffer_fill_rect(G.px + G.pw - 2u, G.py + r, 2u, G.ph - 2u * r, C_BORDER);
    for (j = 0u; j < r; ++j) {                      /* round the four corners */
        for (i = 0u; i < r; ++i) {
            int32_t dx4 = (int32_t)(4u * r) - 4 * (int32_t)i - 2;
            int32_t dy4 = (int32_t)(4u * r) - 4 * (int32_t)j - 2;
            uint32_t a = cov_corner(dx4, dy4, 4u * r), out;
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

static void fmt_size(uint32_t bytes, char *out, uint32_t cap)
{
    char num[12];
    out[0] = '\0';
    if (bytes < 1024u) {
        utoa10(bytes, num);
        append(out, cap, num);
        append(out, cap, " B");
    } else if (bytes < 1024u * 1024u) {
        utoa10(bytes / 1024u, num);
        append(out, cap, num);
        append(out, cap, ".");
        utoa10((bytes % 1024u) * 10u / 1024u, num);
        append(out, cap, num);
        append(out, cap, " KB");
    } else {
        utoa10(bytes / (1024u * 1024u), num);
        append(out, cap, num);
        append(out, cap, ".");
        utoa10((bytes % (1024u * 1024u)) / (1024u * 1024u / 10u), num);
        append(out, cap, num);
        append(out, cap, " MB");
    }
}

enum { B_PREV, B_NEXT, B_OUT, B_PCT, B_IN, B_FIT, B_ONE, B_INFO, B_SETTINGS, B_COUNT };
typedef struct { uint32_t x, w; } btn_t;

static void layout_buttons(btn_t *b)
{
    static const uint32_t w[B_COUNT]   = { 52u, 52u, 40u, 112u, 40u, 68u, 68u, 50u, 50u };
    /* gap between button i and the one to its right */
    static const uint32_t gap[B_COUNT] = { 8u, 16u, 0u, 0u, 16u, 6u, 12u, 10u, 0u };
    uint32_t x = G.px + G.pw - 18u;
    int i;
    for (i = B_COUNT - 1; i >= 0; --i) {
        b[i].w = w[i];
        b[i].x = x >= w[i] ? x - w[i] : 0u;
        x = b[i].x >= (i > 0 ? gap[i - 1] : 0u) ? b[i].x - (i > 0 ? gap[i - 1] : 0u) : 0u;
    }
}

static int btn_usable(const btn_t *b, uint32_t i)
{
    if (b[i].x < G.px + 400u)
        return 0;                                    /* no room: hide */
    if ((i == B_PREV || i == B_NEXT) && g_nnames < 2u)
        return 0;
    return 1;
}

static void draw_top(void)
{
    btn_t b[B_COUNT];
    char sub[64], num[12];
    uint32_t by = G.py + TITLE_H + (TOOL_H - 40u) / 2u, name_w;
    const char *leaf = g_path, *p;

    layout_buttons(b);
    blend_rect(G.px + 1u, G.py + TITLE_H - 1u, G.pw - 2u, 1u, C_LINE, 190u);
    blend_rect(G.px + 1u, G.py + TOP_H - 1u, G.pw - 2u, 1u, C_LINE, 190u);
    {
        uint32_t cx = G.px + 35u, cy = G.py + 28u;
        disc(cx - 8u, cy - 8u, 16u, C_ACCENT);
        disc(cx - 5u, cy - 5u, 10u, C_BAR);
        line((int32_t)cx - 17, (int32_t)cy + 7,
             (int32_t)cx + 17, (int32_t)cy - 7, 3u, C_ACCENT);
        line((int32_t)cx - 15, (int32_t)cy + 8,
             (int32_t)cx + 15, (int32_t)cy - 6, 1u, C_TEXT);
    }
    draw_str(G.px + 60u, G.py + 17u, "NebulaOS Image Viewer",
             G.pw - 180u, C_TEXT, 1);

    /* window controls at the title bar's right edge */
    {
        uint32_t cy = G.py + TITLE_H / 2u, cx = G.px + G.pw - 82u;
        framebuffer_fill_rect(cx - 51u, cy, 16u, 2u, C_TEXT);
        framebuffer_fill_rect(cx - 20u, cy - 8u, 16u, 16u, C_TEXT);
        framebuffer_fill_rect(cx - 18u, cy - 6u, 12u, 12u, C_BAR);
        line((int32_t)cx + 18, (int32_t)cy - 7, (int32_t)cx + 32,
             (int32_t)cy + 7, 2u, C_TEXT);
        line((int32_t)cx + 32, (int32_t)cy - 7, (int32_t)cx + 18,
             (int32_t)cy + 7, 2u, C_TEXT);
    }

    /* file identity and metadata sit in their own toolbar row */
    {
        uint32_t iy = G.py + TITLE_H + (TOOL_H - 48u) / 2u;
        rrect(G.px + 22u, iy, 48u, 48u, 10u, C_ACCENTD);
        rrect(G.px + 31u, iy + 10u, 30u, 27u, 5u, C_TEXT);
        rrect(G.px + 34u, iy + 13u, 24u, 21u, 4u, C_ACCENTD);
        disc(G.px + 38u, iy + 16u, 5u, C_TEXT);
        line((int32_t)G.px + 36, (int32_t)iy + 31,
             (int32_t)G.px + 45, (int32_t)iy + 23, 2u, C_TEXT);
        line((int32_t)G.px + 44, (int32_t)iy + 25,
             (int32_t)G.px + 55, (int32_t)iy + 33, 2u, C_TEXT);
    }
    for (p = g_path; *p; ++p)
        if (*p == '/' && p[1])
            leaf = p + 1;
    name_w = b[B_PREV].x > G.px + 108u ? b[B_PREV].x - G.px - 122u : 160u;
    if (g_loaded)
        draw_str(G.px + 92u, G.py + TITLE_H + 17u, leaf, name_w, C_TEXT, 1);
    else
        draw_str(G.px + 92u, G.py + TITLE_H + 17u, "Choose an image",
                 name_w, C_TEXT, 1);
    sub[0] = '\0';
    if (g_loaded) {
        utoa10(g_src_w, num);
        append(sub, sizeof(sub), num);
        append(sub, sizeof(sub), " x ");
        utoa10(g_src_h, num);
        append(sub, sizeof(sub), num);
        if (g_fmt[0]) {
            append(sub, sizeof(sub), "  |  ");
            append(sub, sizeof(sub), g_fmt);
        }
        if (g_fsize) {
            char sz[24];
            fmt_size(g_fsize, sz, sizeof(sz));
            append(sub, sizeof(sub), "  |  ");
            append(sub, sizeof(sub), sz);
        }
    } else {
        append(sub, sizeof(sub), g_err[0] ? "Cannot be shown" : "Select an image to preview");
    }
    draw_str(G.px + 92u, G.py + TITLE_H + 17u + FH + 4u, sub, name_w, C_MUTED, 0);

    if (btn_usable(b, B_PREV)) {                                 /* < > pair */
        rrect(b[B_PREV].x, by, b[B_NEXT].x + b[B_NEXT].w - b[B_PREV].x, 40u, 12u, C_BTN);
        framebuffer_fill_rect(b[B_NEXT].x - 2u, by + 10u, 1u, 20u, C_LINE);
        poly(b[B_PREV].x + 17u, by + 11u, 18u, P_CHEV_L, 6u, C_TEXT);
        poly(b[B_NEXT].x + 17u, by + 11u, 18u, P_CHEV_R, 6u, C_TEXT);
    }
    if (btn_usable(b, B_OUT)) {                                  /* - 100% + */
        uint32_t zw = b[B_IN].x + b[B_IN].w - b[B_OUT].x, cy = by + 20u;
        char pct[12];
        rrect(b[B_OUT].x, by, zw, 40u, 12u, C_BTN);
        framebuffer_fill_rect(b[B_PCT].x, by + 10u, 1u, 20u, C_LINE);
        framebuffer_fill_rect(b[B_IN].x, by + 10u, 1u, 20u, C_LINE);
        framebuffer_fill_rect(b[B_OUT].x + 14u, cy - 1u, 12u, 2u, C_TEXT);
        framebuffer_fill_rect(b[B_IN].x + 14u, cy - 1u, 12u, 2u, C_TEXT);
        framebuffer_fill_rect(b[B_IN].x + 19u, cy - 6u, 2u, 12u, C_TEXT);
        if (g_loaded) {
            utoa10((g_scale * 100u >> 16) / g_f, pct);
            append(pct, sizeof(pct), "%");
            draw_center(b[B_PCT].x, by + (40u - FH) / 2u, b[B_PCT].w, pct, C_TEXT, 1);
        }
    }
    if (btn_usable(b, B_FIT)) {                                  /* Fit | 1:1 */
        int at_fit = g_loaded && g_scale == fit_scale();
        int at_one = g_loaded && g_scale == (g_f << 16);
        rrect(b[B_FIT].x, by, b[B_ONE].x + b[B_ONE].w - b[B_FIT].x, 40u, 12u, C_BTN);
        if (at_fit)
            rrect(b[B_FIT].x + 3u, by + 3u, b[B_FIT].w - 4u, 34u, 10u, C_ACCENTD);
        else if (at_one)
            rrect(b[B_ONE].x + 1u, by + 3u, b[B_ONE].w - 4u, 34u, 10u, C_ACCENTD);
        draw_center(b[B_FIT].x, by + (40u - FH) / 2u, b[B_FIT].w, "Fit", C_TEXT, at_fit);
        draw_center(b[B_ONE].x, by + (40u - FH) / 2u, b[B_ONE].w, "1:1", C_TEXT, at_one);
    }
    if (btn_usable(b, B_INFO)) {
        rrect(b[B_INFO].x, by, 50u, 40u, 12u, g_info ? C_ACCENTD : C_BTN);
        draw_center(b[B_INFO].x, by + (40u - FH) / 2u, 50u, "i", C_TEXT, 1);
    }
    if (btn_usable(b, B_SETTINGS)) {
        uint32_t cx = b[B_SETTINGS].x + 25u, cy = by + 20u;
        rrect(b[B_SETTINGS].x, by, 50u, 40u, 12u, C_BTN);
        framebuffer_fill_rect(cx - 2u, cy - 13u, 4u, 5u, C_TEXT);
        framebuffer_fill_rect(cx - 2u, cy + 8u, 4u, 5u, C_TEXT);
        framebuffer_fill_rect(cx - 13u, cy - 2u, 5u, 4u, C_TEXT);
        framebuffer_fill_rect(cx + 8u, cy - 2u, 5u, 4u, C_TEXT);
        disc(cx - 8u, cy - 8u, 16u, C_TEXT);
        disc(cx - 4u, cy - 4u, 8u, C_BTN);
        disc(cx - 2u, cy - 2u, 4u, C_TEXT);
    }
}

static void draw_bottom(void)
{
    char info[64], num[12];
    uint32_t y = G.py + G.ph - BOT_H, ty = y + (BOT_H - FH) / 2u, x = G.px + 20u;

    blend_rect(G.px + 1u, y, G.pw - 2u, BOT_H - 1u, C_BAR, 210u);
    blend_rect(G.px + 1u, y - 1u, G.pw - 2u, 1u, C_LINE, 190u);
    if (g_nnames > 1u) {
        uint32_t dots = g_nnames < 12u ? g_nnames : 12u, i, active;
        info[0] = '\0';
        utoa10(g_idx + 1u, num);
        append(info, sizeof(info), num);
        append(info, sizeof(info), " / ");
        utoa10(g_nnames, num);
        append(info, sizeof(info), num);
        x += draw_str(x, ty, info, 90u, C_TEXT, 1) + 14u;
        active = g_nnames > 12u ? g_idx * 12u / g_nnames : g_idx;
        for (i = 0u; i < dots && !G.strip; ++i) {
            if (x + 8u > G.px + G.pw / 3u)
                break;
            disc(x, ty + (FH - 8u) / 2u, 8u, i == active ? C_ACCENT : C_BORDER);
            x += 14u;
        }
        x += 8u;
    }
    if (g_f > 1u || g_truncated) {
        info[0] = '\0';
        if (g_f > 1u) {
            append(info, sizeof(info), "Shown at 1/");
            utoa10(g_f, num);
            append(info, sizeof(info), num);
            append(info, sizeof(info), " size");
        }
        if (g_truncated)
            append(info, sizeof(info), g_f > 1u ? "  |  File is cut short" : "File is cut short");
        x += draw_str(x, ty, info, 240u, C_WARN, 0);
    }
    if (!g_loaded)
        draw_str(x, ty, g_err[0] ? "Picture could not be opened" : "No image selected",
                 220u, C_MUTED, 0);
    if (g_loaded && G.pw > 700u) {
        char details[64], sz[24];
        details[0] = '\0';
        utoa10((g_scale * 100u >> 16) / g_f, num);
        append(details, sizeof(details), num);
        append(details, sizeof(details), "%  |  ");
        utoa10(g_src_w, num); append(details, sizeof(details), num);
        append(details, sizeof(details), " x ");
        utoa10(g_src_h, num); append(details, sizeof(details), num);
        append(details, sizeof(details), "  |  ");
        fmt_size(g_fsize, sz, sizeof(sz));
        append(details, sizeof(details), sz);
        {
            uint32_t dw = str_w(details, 0);
            draw_str(G.px + G.pw - 20u - dw, ty, details, dw + 1u, C_TEXT, 0);
        }
    }
}

static int nav_visible(void)
{
    return g_loaded && g_nnames > 1u && G.aw > 360u;
}

static void nav_circle(uint32_t *cx, uint32_t *cy, int right)
{
    *cx = right ? G.ax + G.aw - 40u : G.ax + 40u;
    *cy = G.ay + G.ah / 2u;
}

static void draw_nav(void)
{
    uint32_t cx, cy, side;
    if (!nav_visible())
        return;
    for (side = 0u; side < 2u; ++side) {
        nav_circle(&cx, &cy, (int)side);
        disc(cx - 23u, cy - 23u, 46u, C_BORDER);
        disc(cx - 22u, cy - 22u, 44u, C_BAR);
        poly(cx - 10u, cy - 10u, 20u, side ? P_CHEV_R : P_CHEV_L, 6u, C_TEXT);
    }
}

static int info_card_rect(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h)
{
    *w = 300u;
    *h = 22u + 6u * (FH + 6u);
    if (!g_loaded || !g_info || G.aw < *w + 40u || G.ah < *h + 40u)
        return 0;
    *x = G.ax + 16u;
    *y = G.ay + G.ah - *h - 16u;
    return 1;
}

static void draw_info_card(void)
{
    char text[64], sz[24], num[12];
    uint32_t w = 300u, lines = 6u, h = 22u + lines * (FH + 6u), x, y, ty, lh = FH + 6u;
    const char *leaf = g_path, *p;
    if (!info_card_rect(&x, &y, &w, &h))
        return;
    rrect(x, y, w, h, 12u, C_BORDER);
    rrect(x + 1u, y + 1u, w - 2u, h - 2u, 11u, C_BAR);
    for (p = g_path; *p; ++p)
        if (*p == '/' && p[1])
            leaf = p + 1;
    ty = y + 12u;
    draw_str(x + 16u, ty, leaf, w - 32u, C_TEXT, 1);
    ty += lh;
    text[0] = '\0';
    utoa10(g_src_w, num); append(text, sizeof(text), num);
    append(text, sizeof(text), " x ");
    utoa10(g_src_h, num); append(text, sizeof(text), num);
    append(text, sizeof(text), " pixels");
    draw_str(x + 16u, ty, text, w - 32u, C_MUTED, 0);
    ty += lh;
    text[0] = '\0';
    append(text, sizeof(text), g_fmt[0] ? g_fmt : "Unknown format");
    if (g_fsize) {
        fmt_size(g_fsize, sz, sizeof(sz));
        append(text, sizeof(text), "  |  ");
        append(text, sizeof(text), sz);
    }
    draw_str(x + 16u, ty, text, w - 32u, C_MUTED, 0);
    ty += lh;
    text[0] = '\0';
    append(text, sizeof(text), "Zoom ");
    utoa10((g_scale * 100u >> 16) / g_f, num); append(text, sizeof(text), num);
    append(text, sizeof(text), "%");
    if (g_f > 1u) {
        append(text, sizeof(text), "  |  decoded at 1/");
        utoa10(g_f, num); append(text, sizeof(text), num);
    }
    draw_str(x + 16u, ty, text, w - 32u, C_MUTED, 0);
    ty += lh;
    text[0] = '\0';
    if (g_nnames > 1u) {
        append(text, sizeof(text), "Picture ");
        utoa10(g_idx + 1u, num); append(text, sizeof(text), num);
        append(text, sizeof(text), " of ");
        utoa10(g_nnames, num); append(text, sizeof(text), num);
    } else {
        append(text, sizeof(text), "Only picture in this folder");
    }
    draw_str(x + 16u, ty, text, w - 32u, C_MUTED, 0);
    ty += lh;
    draw_str(x + 16u, ty, g_smooth ? "smooth scaling: on" : "smooth scaling: off",
             w - 32u, C_ACCENT, 0);
}

static void draw_error(void)
{
    uint32_t w = 380u, h = 130u, x, y;
    if (G.aw < w + 20u || G.ah < h + 20u) {
        draw_center(G.ax, G.ay + G.ah / 2u - FH, G.aw, "Cannot show this picture", C_TEXT, 1);
        draw_center(G.ax, G.ay + G.ah / 2u + 6u, G.aw, g_err, C_MUTED, 0);
        return;
    }
    x = G.ax + (G.aw - w) / 2u;
    y = G.ay + (G.ah - h) / 2u;
    rrect(x, y, w, h, 14u, C_BORDER);
    rrect(x + 1u, y + 1u, w - 2u, h - 2u, 13u, C_BAR);
    disc(x + 24u, y + 26u, 36u, C_DANGER);
    draw_center(x + 24u, y + 26u + (36u - FH) / 2u, 36u, "!", C_TEXT, 1);
    draw_str(x + 74u, y + 26u, "Cannot show this picture", w - 90u, C_TEXT, 1);
    draw_str(x + 74u, y + 26u + FH + 6u, g_err, w - 90u, C_MUTED, 0);
    draw_str(x + 74u, y + 26u + 2u * (FH + 6u), g_nnames > 1u ? "Use the arrows to see the others." : "Press Esc to go back.",
             w - 90u, C_MUTED, 0);
}

/* ---- thumbnails ----------------------------------------------------- */
static void build_path(uint32_t j, char *out, uint32_t cap)
{
    out[0] = '\0';
    append(out, cap, g_dir);
    if (g_dir[1])
        append(out, cap, "/");
    append(out, cap, g_names[j]);
}

static int32_t thumb_find(uint32_t j)
{
    uint32_t i;
    for (i = 0u; i < THUMB_CACHE; ++i)
        if (g_th_idx[i] == (int32_t)j)
            return (int32_t)i;
    return -1;
}

/* distance between two pictures going round the folder list */
static uint32_t ring_dist(uint32_t a, uint32_t b)
{
    uint32_t d = a > b ? a - b : b - a;
    return g_nnames > d && g_nnames - d < d ? g_nnames - d : d;
}

/* the cache entry for picture j; reuses the one farthest from the current picture */
static uint32_t thumb_slot_for(uint32_t j)
{
    uint32_t i, best = 0u, best_d = 0u;
    int32_t found = thumb_find(j);
    if (found >= 0)
        return (uint32_t)found;
    for (i = 0u; i < THUMB_CACHE; ++i) {
        uint32_t d = g_th_idx[i] < 0 ? 0xFFFFFFFFu : ring_dist((uint32_t)g_th_idx[i], g_idx);
        if (d >= best_d) {
            best_d = d;
            best = i;
        }
    }
    g_th_idx[best] = (int32_t)j;
    g_th_state[best] = 0u;
    return best;
}

/* shrink a decoded picture to the thumbnail box, cropping so it fills the box */
static void make_thumb(const uint32_t *src, uint32_t sw, uint32_t sh, uint32_t *dst)
{
    uint32_t cw, ch, x0, y0, tx, ty;
    if (!sw || !sh)
        return;
    if (sw * THUMB_H > sh * THUMB_W) {
        ch = sh;
        cw = sh * THUMB_W / THUMB_H;
    } else {
        cw = sw;
        ch = sw * THUMB_H / THUMB_W;
    }
    if (!cw) cw = 1u;
    if (!ch) ch = 1u;
    x0 = (sw - cw) / 2u;
    y0 = (sh - ch) / 2u;
    for (ty = 0u; ty < THUMB_H; ++ty) {
        uint32_t ya = y0 + ty * ch / THUMB_H, yb = y0 + (ty + 1u) * ch / THUMB_H;
        uint32_t ystep;
        if (yb <= ya) yb = ya + 1u;
        ystep = (yb - ya + 3u) / 4u;                /* at most about 4 samples */
        for (tx = 0u; tx < THUMB_W; ++tx) {
            uint32_t xa = x0 + tx * cw / THUMB_W, xb = x0 + (tx + 1u) * cw / THUMB_W;
            uint32_t xstep, x, y, n = 0u, r = 0u, g = 0u, b = 0u, c;
            if (xb <= xa) xb = xa + 1u;
            xstep = (xb - xa + 3u) / 4u;
            for (y = ya; y < yb; y += ystep) {
                for (x = xa; x < xb; x += xstep) {
                    c = src[y * sw + x];
                    r += (c >> 16) & 255u;
                    g += (c >> 8) & 255u;
                    b += c & 255u;
                    ++n;
                }
            }
            dst[ty * THUMB_W + tx] = ((r / n) << 16) | ((g / n) << 8) | (b / n);
        }
    }
}

/* the picture on screen is already decoded: its thumbnail costs almost nothing */
static void thumb_store_current(void)
{
    uint32_t slot;
    if (g_nnames < 2u || g_idx >= g_nnames)
        return;
    slot = thumb_slot_for(g_idx);
    if (g_loaded) {
        make_thumb(g_pix, g_bw, g_bh, g_th_px[slot]);
        g_th_state[slot] = TH_READY;
    } else {
        g_th_state[slot] = TH_FAILED;
    }
}

/* decode a neighbour into the scratch buffer; the picture on screen is untouched */
static void thumb_load(uint32_t j)
{
    char path[256];
    uint32_t slot = thumb_slot_for(j);
    uint32_t sw = g_src_w, sh = g_src_h, f = g_f, bw = g_bw, bh = g_bh;
    int trunc = g_truncated, rc;

    if (g_sizes[j] > THUMB_MAX_BYTES) {
        g_th_state[slot] = TH_BIG;
        return;
    }
    build_path(j, path, sizeof(path));
    g_thumb_mode = 1;
    rc = load_bmp(path);
    if (rc == 1)
        rc = load_library(path) == 0 ? 0 : 1;
    g_thumb_mode = 0;
    if (rc == 0) {
        make_thumb(g_tmp, g_bw, g_bh, g_th_px[slot]);
        g_th_state[slot] = TH_READY;
    } else {
        g_th_state[slot] = TH_FAILED;
    }
    g_src_w = sw; g_src_h = sh; g_f = f; g_bw = bw; g_bh = bh; g_truncated = trunc;
}

/* which pictures the strip shows: the current one in the middle */
static uint32_t strip_layout(uint32_t *vis)
{
    uint32_t m = strip_slots(), i;
    if (!m)
        return 0u;
    if (m == 2u) {                      /* exactly two pictures in the folder */
        vis[0] = 0u;
        vis[1] = 1u;
        return 2u;
    }
    for (i = 0u; i < m; ++i)            /* round the list: the current one is in the middle */
        vis[i] = (g_idx + g_nnames + i - m / 2u) % g_nnames;
    return m;
}

static void strip_slot_rect(uint32_t i, uint32_t m, uint32_t *x, uint32_t *y)
{
    uint32_t thumbs = m ? m * THUMB_W + (m - 1u) * THUMB_GAP : 0u;
    uint32_t total = GRID_TILE + THUMB_GAP + thumbs + THUMB_GAP + THUMB_W;
    *x = G.ax + (G.aw - total) / 2u + GRID_TILE + THUMB_GAP +
         i * (THUMB_W + THUMB_GAP);
    *y = G.ay + G.ah + (STRIP_H - THUMB_H) / 2u;
}

static void strip_plus_rect(uint32_t m, uint32_t *x, uint32_t *y)
{
    uint32_t thumbs = m ? m * THUMB_W + (m - 1u) * THUMB_GAP : 0u;
    uint32_t total = GRID_TILE + THUMB_GAP + thumbs + THUMB_GAP + THUMB_W;
    *x = G.ax + (G.aw - total) / 2u + GRID_TILE + THUMB_GAP + thumbs + THUMB_GAP;
    *y = G.ay + G.ah + (STRIP_H - THUMB_H) / 2u;
}

static void strip_grid_rect(uint32_t m, uint32_t *x, uint32_t *y)
{
    uint32_t thumbs = m ? m * THUMB_W + (m - 1u) * THUMB_GAP : 0u;
    uint32_t total = GRID_TILE + THUMB_GAP + thumbs + THUMB_GAP + THUMB_W;
    *x = G.ax + (G.aw - total) / 2u;
    *y = G.ay + G.ah + (STRIP_H - GRID_TILE) / 2u;
}

static int32_t thumb_next_missing(void)
{
    uint32_t vis[5], m, i, best_d = 0xFFFFFFFFu;
    int32_t best = -1;
    if (!G.strip)
        return -1;
    m = strip_layout(vis);
    for (i = 0u; i < m; ++i) {
        uint32_t d;
        if (thumb_find(vis[i]) >= 0)
            continue;
        d = ring_dist(vis[i], g_idx);
        if (d < best_d) {
            best_d = d;
            best = (int32_t)vis[i];
        }
    }
    return best;
}

static void blit_thumb(uint32_t x, uint32_t y, const uint32_t *px, int dim)
{
    uint32_t i, j, r = 8u;
    for (j = 0u; j < THUMB_H; ++j) {
        for (i = 0u; i < THUMB_W; ++i) {
            uint32_t c = px[j * THUMB_W + i], a = 255u;
            if ((i < r || i >= THUMB_W - r) && (j < r || j >= THUMB_H - r)) {
                uint32_t ci = i < r ? i : THUMB_W - 1u - i;
                uint32_t cj = j < r ? j : THUMB_H - 1u - j;
                int32_t dx = (int32_t)(4u * r) - 4 * (int32_t)ci - 2;
                int32_t dy = (int32_t)(4u * r) - 4 * (int32_t)cj - 2;
                a = cov_corner(dx, dy, 4u * r);
            }
            if (dim)
                c = (c >> 1) & 0x007F7F7Fu;
            if (a >= 255u)
                framebuffer_put_pixel(x + i, y + j, native(c));
            else if (a)
                blend(x + i, y + j, native(c), a);
        }
    }
}

static void draw_strip(void)
{
    uint32_t vis[5], m, i, x0, y0, total, plus_x, plus_y, grid_x, grid_y;
    if (!G.strip)
        return;
    m = strip_layout(vis);
    strip_plus_rect(m, &plus_x, &plus_y);
    strip_grid_rect(m, &grid_x, &grid_y);
    if (m) {
        strip_slot_rect(0u, m, &x0, &y0);
        total = GRID_TILE + THUMB_GAP + m * THUMB_W +
                (m - 1u) * THUMB_GAP + THUMB_GAP + THUMB_W;
        rrect(grid_x - 18u, y0 - 12u, total + 36u, THUMB_H + 24u, 14u, C_BORDER);
        rrect(grid_x - 17u, y0 - 11u, total + 34u, THUMB_H + 22u, 13u, C_BAR);
    } else {
        y0 = plus_y;
        rrect(grid_x - 18u, plus_y - 12u, GRID_TILE + THUMB_GAP + THUMB_W + 36u,
              THUMB_H + 24u, 14u, C_BORDER);
        rrect(grid_x - 17u, plus_y - 11u, GRID_TILE + THUMB_GAP + THUMB_W + 34u,
              THUMB_H + 22u, 13u, C_BAR);
    }
    for (i = 0u; i < m; ++i) {
        uint32_t x, y;
        int active = g_loaded && vis[i] == g_idx;
        int32_t e = thumb_find(vis[i]);
        strip_slot_rect(i, m, &x, &y);
        if (active)
            rrect(x - 3u, y - 3u, THUMB_W + 6u, THUMB_H + 6u, 11u, C_ACCENT);
        else
            rrect(x - 1u, y - 1u, THUMB_W + 2u, THUMB_H + 2u, 9u, C_LINE);
        if (e >= 0 && g_th_state[e] == TH_READY) {
            blit_thumb(x, y, g_th_px[e], !active);
        } else {
            const char *label = e < 0 ? "..." : (g_th_state[e] == TH_BIG ? "large" : "!");
            rrect(x, y, THUMB_W, THUMB_H, 8u, C_BTN);
            draw_center(x, y + (THUMB_H - FH) / 2u, THUMB_W, label, e >= 0 && g_th_state[e] != TH_BIG ? C_DANGER : C_MUTED, 0);
        }
    }
    rrect(grid_x - 1u, grid_y - 1u, GRID_TILE + 2u, GRID_TILE + 2u, 10u, C_LINE);
    rrect(grid_x, grid_y, GRID_TILE, GRID_TILE, 9u, C_BTN);
    rrect(grid_x + 12u, grid_y + 12u, 13u, 13u, 3u, C_ACCENT);
    rrect(grid_x + 31u, grid_y + 12u, 13u, 13u, 3u, C_ACCENT);
    rrect(grid_x + 12u, grid_y + 31u, 13u, 13u, 3u, C_ACCENT);
    rrect(grid_x + 31u, grid_y + 31u, 13u, 13u, 3u, C_ACCENT);
    rrect(plus_x - 1u, plus_y - 1u, THUMB_W + 2u, THUMB_H + 2u, 10u, C_LINE);
    rrect(plus_x, plus_y, THUMB_W, THUMB_H, 9u, C_BTN);
    framebuffer_fill_rect(plus_x + THUMB_W / 2u - 18u,
                          plus_y + THUMB_H / 2u - 2u, 36u, 4u, C_ACCENT);
    framebuffer_fill_rect(plus_x + THUMB_W / 2u - 2u,
                          plus_y + THUMB_H / 2u - 18u, 4u, 36u, C_ACCENT);
}

int image_viewer_wants_idle(void)
{
    if (!g_open)
        return 0;
    update_geometry();
    return thumb_next_missing() >= 0;
}

void image_viewer_idle(void)
{
    int32_t j;
    if (!g_open)
        return;
    update_geometry();
    j = thumb_next_missing();
    if (j < 0)
        return;
    thumb_load((uint32_t)j);
    draw_strip();
}

void image_viewer_draw(void)
{
    if (!g_open || !framebuffer_is_available())
        return;
    update_geometry();
    draw_backdrop();
    draw_picture(0);
    if (!g_loaded && g_err[0])
        draw_error();
    draw_strip();
    draw_nav();
    draw_info_card();
    draw_top();
    draw_bottom();
    draw_edges();
}

/* ---- loading and the folder ----------------------------------------- */
static int load_picture(const char *path)
{
    int rc;
    g_loaded = 0;
    g_truncated = 0;
    g_err[0] = '\0';
    strncpy(g_path, path, sizeof(g_path) - 1u);
    g_path[sizeof(g_path) - 1u] = '\0';
    detect_format(path);
    trace("loading");
    rc = load_bmp(path);
    if (rc == 1)
        rc = load_library(path) == 0 ? 0 : 1;
    if (rc != 0) {
        set_err(rc < 0 ? "The file is damaged or cannot be read" : "Unsupported or damaged picture");
        trace("load failed");
        thumb_store_current();
        return -1;
    }
    g_loaded = 1;
    fit_view();
    thumb_store_current();
    trace("loaded");
    return 0;
}

static void scan_folder(const char *path)
{
    static fs_dirent_t ents[FS_DIRENT_MAX];
    const char *leaf = path, *p;
    uint32_t dir_len, a, b;
    int n, i;

    for (p = path; *p; ++p)
        if (*p == '/')
            leaf = p + 1;
    dir_len = (uint32_t)(leaf - path);
    if (dir_len > 1u)
        --dir_len;                                  /* drop the trailing slash */
    if (dir_len >= sizeof(g_dir))
        dir_len = sizeof(g_dir) - 1u;
    memmove(g_dir, path, dir_len);
    g_dir[dir_len] = '\0';
    if (!g_dir[0])
        strcpy(g_dir, "/");

    g_nnames = 0u;
    g_idx = 0u;
    n = fs_readdir(g_dir, ents, FS_DIRENT_MAX);
    for (i = 0; i < n && g_nnames < NAMES_MAX; ++i) {
        if (ents[i].type == FS_TYPE_DIR || !wallpaper_is_image_name(ents[i].name))
            continue;
        strncpy(g_names[g_nnames], ents[i].name, FS_NAME_MAX - 1u);
        g_names[g_nnames][FS_NAME_MAX - 1u] = '\0';
        g_sizes[g_nnames] = ents[i].size;
        ++g_nnames;
    }
    for (a = 1u; a < g_nnames; ++a) {               /* insertion sort */
        char tmp[FS_NAME_MAX];
        uint32_t sz = g_sizes[a];
        strcpy(tmp, g_names[a]);
        for (b = a; b > 0u && cmp_ci(g_names[b - 1u], tmp) > 0; --b) {
            strcpy(g_names[b], g_names[b - 1u]);
            g_sizes[b] = g_sizes[b - 1u];
        }
        strcpy(g_names[b], tmp);
        g_sizes[b] = sz;
    }
    for (a = 0u; a < g_nnames; ++a)
        if (strcmp(g_names[a], leaf) == 0) {
            g_idx = a;
            g_fsize = g_sizes[a];
        }
}

static void goto_index(uint32_t j)
{
    char path[256];
    if (j >= g_nnames)
        return;
    g_idx = j;
    g_fsize = g_sizes[j];
    build_path(j, path, sizeof(path));
    (void)load_picture(path);
}

static void step_picture(int dir)
{
    if (g_nnames < 2u)
        return;
    goto_index(dir > 0 ? (g_idx + 1u) % g_nnames : (g_idx + g_nnames - 1u) % g_nnames);
}

/* ---- public --------------------------------------------------------- */
int image_viewer_open(const char *path)
{
    uint32_t probe_a, probe_b;
    if (!path) {
        set_err("No file");
        return -1;
    }
    if (g_open)
        return 0;
    g_err[0] = '\0';
    update_geometry();
    if (g_sw < 400u || g_sh < 300u) {
        set_err("The screen is too small");
        return -1;
    }
    trace("open");
    probe_a = framebuffer_rgb(1u, 2u, 3u);
    probe_b = framebuffer_rgb(250u, 128u, 7u);
    g_native_ident = probe_a == 0x010203u && probe_b == 0xFA8007u;
    g_fsize = 0u;
    g_info = 0;
    g_ptr_down = g_drag_ok = g_moved = g_dragging = 0;
    {
        uint32_t i;
        for (i = 0u; i < THUMB_CACHE; ++i) {
            g_th_idx[i] = -1;
            g_th_state[i] = 0u;
        }
    }
    scan_folder(path);
    update_geometry();                 /* now we know whether there is a strip */
    if (load_picture(path) < 0)
        return -1;
    g_open = 1;
    trace("open done");
    return 0;
}

int image_viewer_open_empty(void)
{
    uint32_t i;
    g_err[0] = '\0';
    g_path[0] = '\0';
    g_fsize = 0u;
    g_loaded = 0;
    g_truncated = 0;
    g_info = 0;
    g_f = 1u;
    g_bw = g_bh = 0u;
    g_scale = 0x10000u;
    g_ptr_down = g_drag_ok = g_moved = g_dragging = 0;
    for (i = 0u; i < THUMB_CACHE; ++i) {
        g_th_idx[i] = -1;
        g_th_state[i] = 0u;
    }
    g_open = 1;
    strcpy(g_dir, "/home/Pictures");
    scan_folder("/home/Pictures/");
    update_geometry();
    return 0;
}

const char *image_viewer_error(void)
{
    return g_err;
}

int image_viewer_is_open(void)
{
    return g_open;
}

void image_viewer_close(void)
{
    if (!g_open)
        return;
    g_open = 0;
    g_loaded = 0;
    g_ptr_down = g_drag_ok = g_moved = g_dragging = 0;
    trace("closed");
}

void image_viewer_handle_key(char key)
{
    if (!g_open)
        return;
    update_geometry();
    if (key == 0x1B) {
        image_viewer_close();
        return;
    }
    if (key == 'n' || key == ']') {
        step_picture(1);
    } else if (key == 'p' || key == '[') {
        step_picture(-1);
    } else if (key == 'i') {
        g_info = !g_info;
    } else if (!g_loaded) {
        return;
    } else if (key == '+' || key == '=' || key == 0x15) {
        zoom_by(1);
    } else if (key == '-' || key == 0x04) {
        zoom_by(-1);
    } else if (key == '0') {
        fit_view();
    } else if (key == '1') {
        actual_size();
    } else if (key == 'a') {
        pan(-1, 0);
    } else if (key == 'd') {
        pan(1, 0);
    } else if (key == 'w') {
        pan(0, -1);
    } else if (key == 's') {
        pan(0, 1);
    }
}

static int hit_btn(const btn_t *b, uint32_t i, uint32_t x)
{
    return btn_usable(b, i) && x >= b[i].x && x < b[i].x + b[i].w;
}

/* Returns 1 when something on screen changed, so the caller must redraw. */
int image_viewer_handle_click(uint32_t x, uint32_t y)
{
    btn_t b[B_COUNT];
    uint32_t cx, cy, side;
    if (!g_open)
        return 0;
    update_geometry();

    if (y >= G.py && y < G.py + TITLE_H) {
        if (x >= G.px + G.pw - 64u) {
            image_viewer_close();
            return 1;
        }
        return 0;
    }
    if (y >= G.py + TITLE_H && y < G.py + TOP_H) {          /* tool row */
        uint32_t by = G.py + TITLE_H + (TOOL_H - 40u) / 2u;
        layout_buttons(b);
        if (!g_loaded && x >= G.px + 18u && x < G.px + 78u)
            return 2;
        if (y < by || y >= by + 40u)
            return 0;
        if (hit_btn(b, B_INFO, x) && g_loaded)
            g_info = !g_info;
        else if (hit_btn(b, B_PREV, x))
            step_picture(-1);
        else if (hit_btn(b, B_NEXT, x))
            step_picture(1);
        else if (hit_btn(b, B_SETTINGS, x))
            g_smooth = !g_smooth;
        else if (!g_loaded)
            return 0;
        else if (hit_btn(b, B_OUT, x))
            zoom_by(-1);
        else if (hit_btn(b, B_IN, x))
            zoom_by(1);
        else if (hit_btn(b, B_PCT, x))                       /* toggle fit / actual */
            { if (g_scale == fit_scale()) actual_size(); else fit_view(); }
        else if (hit_btn(b, B_FIT, x))
            fit_view();
        else if (hit_btn(b, B_ONE, x))
            actual_size();
        else
            return 0;
        return 1;
    }
    if (G.strip && y >= G.ay + G.ah && y < G.ay + G.ah + G.strip) {   /* thumbnails */
        uint32_t vis[5], m = strip_layout(vis), i;
        uint32_t px, py, gx, gy;
        strip_plus_rect(m, &px, &py);
        strip_grid_rect(m, &gx, &gy);
        if (x >= gx && x < gx + GRID_TILE && y >= gy && y < gy + GRID_TILE)
            return 2;
        if (x >= px && x < px + THUMB_W && y >= py && y < py + THUMB_H)
            return 2;                    /* ask the desktop to browse for a picture */
        for (i = 0u; i < m; ++i) {
            uint32_t tx, ty;
            strip_slot_rect(i, m, &tx, &ty);
            if (x >= tx && x < tx + THUMB_W && y >= ty && y < ty + THUMB_H) {
                if (g_loaded && vis[i] == g_idx)
                    return 0;
                goto_index(vis[i]);
                return 1;
            }
        }
        return 0;
    }
    if (y < G.ay || y >= G.ay + G.ah || x < G.ax || x >= G.ax + G.aw)
        return 0;
    for (side = 0u; side < 2u && nav_visible(); ++side) {       /* arrows on the picture */
        int32_t dx, dy;
        nav_circle(&cx, &cy, (int)side);
        dx = (int32_t)x - (int32_t)cx;
        dy = (int32_t)y - (int32_t)cy;
        if (dx * dx + dy * dy <= 26 * 26) {
            step_picture(side ? 1 : -1);
            return 1;
        }
    }
    /* a click on the bare picture does nothing here: image_viewer_pointer()
     * turns it into "centre on that point" or into a drag */
    return 0;
}

/* ---- dragging the picture ------------------------------------------- */
static void centre_on(uint32_t x, uint32_t y)
{
    int64_t dx = (int64_t)x - (int64_t)(G.ax + G.aw / 2u);
    int64_t dy = (int64_t)y - (int64_t)(G.ay + G.ah / 2u);
    int64_t nx = (int64_t)g_cx + dx * (int64_t)inv_scale();
    int64_t ny = (int64_t)g_cy + dy * (int64_t)inv_scale();
    g_cx = nx < 0 ? 0u : (nx > 0x7FFFFFFF ? 0x7FFFFFFFu : (uint32_t)nx);
    g_cy = ny < 0 ? 0u : (ny > 0x7FFFFFFF ? 0x7FFFFFFFu : (uint32_t)ny);
    clamp_center();
}

/* a press that may start a drag: on the picture, but not on its arrows or the
 * info card */
static int free_picture_spot(uint32_t x, uint32_t y)
{
    uint32_t cx, cy, side, ix, iy, iw, ih;
    if (!g_loaded || x < G.ax || x >= G.ax + G.aw || y < G.ay || y >= G.ay + G.ah)
        return 0;
    for (side = 0u; side < 2u && nav_visible(); ++side) {
        int32_t dx, dy;
        nav_circle(&cx, &cy, (int)side);
        dx = (int32_t)x - (int32_t)cx;
        dy = (int32_t)y - (int32_t)cy;
        if (dx * dx + dy * dy <= 30 * 30)
            return 0;
    }
    if (info_card_rect(&ix, &iy, &iw, &ih) && x >= ix && x < ix + iw && y >= iy && y < iy + ih)
        return 0;
    return 1;
}

/* Call every pass of the desktop loop with the pointer position and whether the
 * left button is down. A press and drag moves the picture; a press and release
 * without moving centres the picture on that point. Returns 1 when the picture
 * has to be repainted with image_viewer_redraw(). */
int image_viewer_pointer(uint32_t x, uint32_t y, int down)
{
    if (!g_open) {
        g_ptr_down = g_drag_ok = g_moved = g_dragging = 0;
        return 0;
    }
    update_geometry();
    if (down && !g_ptr_down) {                               /* pressed */
        g_ptr_down = 1;
        g_moved = 0;
        g_dragging = 0;
        g_press_x = x;
        g_press_y = y;
        g_cx0 = g_cx;
        g_cy0 = g_cy;
        g_drag_ok = free_picture_spot(x, y);
        return 0;
    }
    if (down) {                                              /* held */
        int32_t dx, dy;
        int64_t nx, ny;
        uint32_t ocx = g_cx, ocy = g_cy;
        if (!g_drag_ok)
            return 0;
        dx = (int32_t)x - (int32_t)g_press_x;
        dy = (int32_t)y - (int32_t)g_press_y;
        if (!g_moved) {
            if ((dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy) < 4)
                return 0;                                    /* a shaky click, not a drag */
            g_moved = 1;
            g_dragging = 1;
        }
        nx = (int64_t)g_cx0 - (int64_t)dx * (int64_t)inv_scale();
        ny = (int64_t)g_cy0 - (int64_t)dy * (int64_t)inv_scale();
        g_cx = nx < 0 ? 0u : (nx > 0x7FFFFFFF ? 0x7FFFFFFFu : (uint32_t)nx);
        g_cy = ny < 0 ? 0u : (ny > 0x7FFFFFFF ? 0x7FFFFFFFu : (uint32_t)ny);
        clamp_center();
        return g_cx != ocx || g_cy != ocy;
    }
    if (g_ptr_down) {                                        /* released */
        int was_drag = g_moved, ok = g_drag_ok;
        g_ptr_down = g_drag_ok = g_moved = g_dragging = 0;
        if (ok && !was_drag) {
            centre_on(g_press_x, g_press_y);
            return 1;
        }
        return was_drag;                                     /* repaint in full quality */
    }
    return 0;
}

/* repaint just the picture area (what a drag or a click on the picture changes) */
void image_viewer_redraw(void)
{
    if (!g_open || !framebuffer_is_available())
        return;
    update_geometry();
    draw_picture(g_dragging);
    draw_nav();
    draw_info_card();
}
