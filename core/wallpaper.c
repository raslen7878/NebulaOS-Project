/*
 *  NebulaOS wallpaper (BMP + PNG streamed; JPEG, GIF, TGA, PNM via image.c)
 *
 *  Images are streamed from the filesystem and scaled "cover" style straight
 *  into a screen-sized pixel buffer, so a big photo never has to fit in RAM.
 *  Downscaling averages all source pixels of a screen pixel (box filter).
 *
 *  BMP: 8-bit palette, 24-bit, 32-bit, uncompressed.
 *  PNG: grey / RGB / palette / grey+alpha / RGBA, 1-16 bit, not interlaced.
 */

#include "../include/wallpaper.h"
#include "../include/framebuffer.h"
#include "../include/fatfs.h"
#include "../include/image.h"
#include "../include/fs.h"
#include "../include/nebula_paths.h"
#include "../include/string.h"
#include "../include/default_wallpaper.h"

#define WALL_MAX_PIXELS  (1280u * 800u)
#define IMG_MAX_W        8192u
#define IMG_MAX_H        8192u
#define CONFIG_PATH      NEBULA_SYSCONFIG_DIR "/wallpaper.cfg"

static uint32_t g_wall[WALL_MAX_PIXELS];
static uint32_t g_bw, g_bh, g_factor = 1;
static int      g_active;
static char     g_path[256];

/* ---------- small helpers ---------- */
static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return le16(p) | (le16(p + 2) << 16); }
static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static char lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static int ends_with(const char *s, const char *suffix)
{
    size_t a = strlen(s), b = strlen(suffix), i;
    if (a < b)
        return 0;
    for (i = 0; i < b; ++i)
        if (lc(s[a - b + i]) != suffix[i])
            return 0;
    return 1;
}

int wallpaper_is_image_name(const char *name)
{
    return name && (ends_with(name, ".bmp") || ends_with(name, ".png") ||
                    image_is_name(name));
}

/* ============================================================
   Scaler: rows arrive top to bottom as RGB, the box-filtered result
   goes into a (possibly reduced) copy of the screen.
   ============================================================ */
typedef struct {
    uint32_t sw, sh;                    /* source size */
    uint32_t cx0, cy0, cw, ch;          /* the part of it that is shown */
    uint32_t bw, bh, factor;            /* output buffer */
    uint32_t screen_w, screen_h;
    uint32_t cur;                       /* dest row being built */
    uint32_t rows;                      /* source rows added to it */
    uint32_t last_y;                    /* last source row accepted */
    int flip_y;                          /* input rows arrive bottom-up */
    int up;                              /* source smaller than the buffer: bilinear */
    uint32_t last_arr;                   /* bilinear: arrival index of g_rowc */
    int have_row;
} scaler_t;

static scaler_t g_sc;
static uint32_t g_xs0[1280 + 1], g_xs1[1280 + 1];   /* source columns per dest column */
static uint32_t g_acc[3][1280];

/* bilinear (upscaling): per dest column the two source columns and a weight */
static uint32_t g_lx0[1280], g_lx1[1280];
static uint8_t  g_lfx[1280];
static uint8_t  g_rowc[8192u * 3u], g_rowp[8192u * 3u];   /* newest / previous source row */

/* Source rows (top-down) that dest row `logical` covers: [*l0, *l1).
 * Always at least one row and never past the cropped area, so upscaled
 * images (source smaller than the screen) never get an empty range. */
static void sc_logical_range(uint32_t logical, uint32_t *l0, uint32_t *l1)
{
    uint32_t end = g_sc.cy0 + g_sc.ch;
    uint32_t a = g_sc.cy0 + ((logical * g_sc.factor) * g_sc.ch) / g_sc.screen_h;
    uint32_t b = g_sc.cy0 + (((logical + 1u) * g_sc.factor) * g_sc.ch) / g_sc.screen_h;
    if (a >= end) a = end - 1u;
    if (b <= a) b = a + 1u;
    if (b > end) b = end;
    *l0 = a;
    *l1 = b;
}

/* Rows of the file that dest row `by` needs: [sc_y0, sc_y1). For bottom-up
 * BMPs the file order is the reverse of the picture, so the range is mirrored. */
static uint32_t sc_y0(uint32_t by)
{
    uint32_t l0, l1;
    if (g_sc.flip_y) {
        sc_logical_range(g_sc.bh - 1u - by, &l0, &l1);
        return g_sc.sh - l1;
    }
    sc_logical_range(by, &l0, &l1);
    return l0;
}

static uint32_t sc_y1(uint32_t by)
{
    uint32_t l0, l1;
    if (g_sc.flip_y) {
        sc_logical_range(g_sc.bh - 1u - by, &l0, &l1);
        return g_sc.sh - l0;
    }
    sc_logical_range(by, &l0, &l1);
    return l1;
}

static int sc_begin(uint32_t sw, uint32_t sh, int flip_y)
{
    uint32_t W = framebuffer_get_width(), H = framebuffer_get_height();
    uint32_t f = 1, x;

    if (!framebuffer_is_available() || !W || !H)
        return WALLPAPER_ERR_SCREEN;
    if (!sw || !sh || sw > IMG_MAX_W || sh > IMG_MAX_H)
        return WALLPAPER_ERR_SIZE;
    while (((W + f - 1u) / f) * ((H + f - 1u) / f) > WALL_MAX_PIXELS ||
           (W + f - 1u) / f > 1280u)
        ++f;
    g_sc.sw = sw; g_sc.sh = sh;
    g_sc.screen_w = W; g_sc.screen_h = H;
    g_sc.factor = f;
    g_sc.flip_y = flip_y;
    g_sc.bw = (W + f - 1u) / f;
    g_sc.bh = (H + f - 1u) / f;
    /* "cover": fill the screen, cut what sticks out, centred */
    if (sw * H > sh * W) {
        g_sc.ch = sh;
        g_sc.cw = (sh * W) / H;
        if (!g_sc.cw) g_sc.cw = 1;
    } else {
        g_sc.cw = sw;
        g_sc.ch = (sw * H) / W;
        if (!g_sc.ch) g_sc.ch = 1;
    }
    g_sc.cx0 = (sw - g_sc.cw) / 2u;
    g_sc.cy0 = (sh - g_sc.ch) / 2u;
    for (x = 0; x < g_sc.bw; ++x) {
        uint32_t a = g_sc.cx0 + ((x * f) * g_sc.cw) / W;
        uint32_t b = g_sc.cx0 + (((x + 1u) * f) * g_sc.cw) / W;
        if (b <= a) b = a + 1u;
        if (b > g_sc.cx0 + g_sc.cw) b = g_sc.cx0 + g_sc.cw;
        if (b <= a) { a = g_sc.cx0 + g_sc.cw - 1u; b = a + 1u; }
        g_xs0[x] = a; g_xs1[x] = b;
    }
    /* A source smaller than the screen is stretched smoothly (bilinear)
       instead of showing blocks. Pixel centres are mapped like Pillow/GL. */
    g_sc.up = g_sc.cw < g_sc.bw && g_sc.ch < g_sc.bh;
    g_sc.have_row = 0;
    g_sc.last_arr = 0;
    if (g_sc.up) {
        for (x = 0; x < g_sc.bw; ++x) {
            uint32_t v = ((2u * x + 1u) * g_sc.cw * 128u) / g_sc.bw;
            uint32_t pos = v > 128u ? v - 128u : 0u;
            uint32_t i0 = pos >> 8;
            if (i0 >= g_sc.cw - 1u) {
                i0 = g_sc.cw - 1u;
                g_lx0[x] = g_lx1[x] = g_sc.cx0 + i0;
                g_lfx[x] = 0;
            } else {
                g_lx0[x] = g_sc.cx0 + i0;
                g_lx1[x] = g_sc.cx0 + i0 + 1u;
                g_lfx[x] = (uint8_t)(pos & 255u);
            }
        }
    }
    /* cur tracks incoming row order; bottom-up BMP rows map to output rows
       in reverse order. */
    g_sc.cur = 0u;
    g_sc.rows = 0; g_sc.last_y = 0;
    memset(g_acc, 0, sizeof(g_acc));
    return WALLPAPER_OK;
}

static void sc_finish_row(void)
{
    uint32_t x;
    uint32_t out_row = g_sc.flip_y ? g_sc.bh - 1u - g_sc.cur : g_sc.cur;
    uint32_t *dst = g_wall + out_row * g_sc.bw;
    for (x = 0; x < g_sc.bw; ++x) {
        uint32_t n = (g_xs1[x] - g_xs0[x]) * g_sc.rows;
        if (!n) n = 1;
        dst[x] = framebuffer_rgb((uint8_t)(g_acc[0][x] / n),
                                 (uint8_t)(g_acc[1][x] / n),
                                 (uint8_t)(g_acc[2][x] / n));
    }
    memset(g_acc, 0, sizeof(g_acc[0]) * 3);
    g_sc.rows = 0;
    ++g_sc.cur;
}

/* Bilinear: which source rows dest row `d` (in arrival order) is made of.
 * *need = arrival index of the later of the two, *wc = weight (0..256) of
 * that later row, *single = both rows are the same one. */
static void sc_lin_rows(uint32_t d, uint32_t *need, uint32_t *wc, int *single)
{
    uint32_t ly = g_sc.flip_y ? g_sc.bh - 1u - d : d;
    uint32_t v = ((2u * ly + 1u) * g_sc.ch * 128u) / g_sc.bh;
    uint32_t pos = v > 128u ? v - 128u : 0u;
    uint32_t i0 = pos >> 8, fy = pos & 255u, r0, r1, a0, a1;

    if (i0 >= g_sc.ch - 1u) {
        i0 = g_sc.ch - 1u;
        fy = 0;
    }
    r0 = g_sc.cy0 + i0;
    r1 = (i0 + 1u < g_sc.ch) ? r0 + 1u : r0;
    a0 = g_sc.flip_y ? g_sc.sh - 1u - r0 : r0;
    a1 = g_sc.flip_y ? g_sc.sh - 1u - r1 : r1;
    *single = r0 == r1;
    *need = a0 > a1 ? a0 : a1;
    /* the later arrival is r1 normally, r0 when the file is bottom-up */
    *wc = g_sc.flip_y ? 256u - fy : fy;
}

static void sc_push_linear(uint32_t y, const uint8_t *rgb)
{
    uint32_t sw3 = g_sc.sw * 3u;

    if (g_sc.have_row && y <= g_sc.last_arr)
        return;                         /* each row is used once */
    if (g_sc.have_row)
        memcpy(g_rowp, g_rowc, sw3);
    memcpy(g_rowc, rgb, sw3);
    if (!g_sc.have_row)
        memcpy(g_rowp, rgb, sw3);
    g_sc.have_row = 1;
    g_sc.last_arr = y;

    while (g_sc.cur < g_sc.bh) {
        uint32_t need, wc, x, out_row, *dst;
        int single;
        const uint8_t *P, *C;

        sc_lin_rows(g_sc.cur, &need, &wc, &single);
        if (need > y)
            break;                      /* its rows have not arrived yet */
        P = single || need != y ? g_rowc : g_rowp;
        C = g_rowc;
        out_row = g_sc.flip_y ? g_sc.bh - 1u - g_sc.cur : g_sc.cur;
        dst = g_wall + out_row * g_sc.bw;
        for (x = 0; x < g_sc.bw; ++x) {
            uint32_t a = g_lx0[x] * 3u, b = g_lx1[x] * 3u, fx = g_lfx[x], k;
            uint8_t o[3];
            for (k = 0; k < 3u; ++k) {
                uint32_t tp = (P[a + k] * (256u - fx) + P[b + k] * fx) >> 8;
                uint32_t tc = (C[a + k] * (256u - fx) + C[b + k] * fx) >> 8;
                o[k] = (uint8_t)((tp * (256u - wc) + tc * wc) >> 8);
            }
            dst[x] = framebuffer_rgb(o[0], o[1], o[2]);
        }
        ++g_sc.cur;
    }
}

/* rgb: sw * 3 bytes, rows must come in order (a row may be repeated) */
static void sc_push(uint32_t y, const uint8_t *rgb)
{
    if (g_sc.up) {
        sc_push_linear(y, rgb);
        return;
    }
    while (g_sc.cur < g_sc.bh) {
        uint32_t y0 = sc_y0(g_sc.cur), y1 = sc_y1(g_sc.cur), x, k;
        if (y < y0)
            break;
        if (y >= y1) {                  /* a gap in the source: close the row */
            if (g_sc.rows)
                sc_finish_row();
            else
                break;
            continue;
        }
        for (x = 0; x < g_sc.bw; ++x)
            for (k = g_xs0[x]; k < g_xs1[x]; ++k) {
                g_acc[0][x] += rgb[k * 3u];
                g_acc[1][x] += rgb[k * 3u + 1u];
                g_acc[2][x] += rgb[k * 3u + 2u];
            }
        ++g_sc.rows;
        if (y + 1u == y1) {
            sc_finish_row();
            continue;                   /* the next dest row may want this row too */
        }
        break;
    }
}

/* the source ended early: repeat what we have, black if nothing */
static void sc_end(void)
{
    if (g_sc.cur < g_sc.bh && g_sc.rows)
        sc_finish_row();
    while (g_sc.cur < g_sc.bh) {
        uint32_t x;
        uint32_t out_row = g_sc.flip_y ? g_sc.bh - 1u - g_sc.cur : g_sc.cur;
        uint32_t *dst = g_wall + out_row * g_sc.bw;
        const uint32_t *src = g_sc.flip_y ?
            (out_row + 1u < g_sc.bh ? dst + g_sc.bw : 0) :
            (out_row ? dst - g_sc.bw : 0);
        for (x = 0; x < g_sc.bw; ++x)
            dst[x] = src ? src[x] : framebuffer_rgb(0, 0, 0);
        ++g_sc.cur;
    }
}

/* ============================================================
   BMP
   ============================================================ */
typedef struct {
    uint32_t width, height, bpp, offset, row_bytes, colors;
    int top_down;
    uint8_t palette[256][3];
} bmp_t;

static int bmp_header(fatfs_file_t *f, bmp_t *b)
{
    uint8_t h[54];
    uint32_t dib, compression;
    int32_t height;

    if (fatfs_read(f, 0, h, 54) != 54 || h[0] != 'B' || h[1] != 'M')
        return WALLPAPER_ERR_FORMAT;
    dib = le32(h + 14);
    if (dib < 40)
        return WALLPAPER_ERR_UNSUPP;
    b->offset = le32(h + 10);
    b->width = le32(h + 18);
    height = (int32_t)le32(h + 22);
    b->bpp = le16(h + 28);
    compression = le32(h + 30);
    b->colors = le32(h + 46);
    b->top_down = height < 0;
    b->height = (uint32_t)(height < 0 ? -height : height);
    if (le16(h + 26) != 1 || !b->width || !b->height)
        return WALLPAPER_ERR_FORMAT;
    if (b->width > IMG_MAX_W || b->height > IMG_MAX_H)
        return WALLPAPER_ERR_SIZE;
    if (!(compression == 0 || (compression == 3 && b->bpp == 32)) ||
        !(b->bpp == 8 || b->bpp == 24 || b->bpp == 32))
        return WALLPAPER_ERR_UNSUPP;
    b->row_bytes = ((b->width * b->bpp + 31u) / 32u) * 4u;
    if (b->bpp == 8) {
        uint8_t pal[1024];
        uint32_t i, n = b->colors ? b->colors : 256u;
        if (n > 256u) n = 256u;
        if (fatfs_read(f, 14u + dib, pal, (int)(n * 4u)) != (int)(n * 4u))
            return WALLPAPER_ERR_FORMAT;
        memset(b->palette, 0, sizeof(b->palette));
        for (i = 0; i < n; ++i) {
            b->palette[i][0] = pal[i * 4u + 2u];
            b->palette[i][1] = pal[i * 4u + 1u];
            b->palette[i][2] = pal[i * 4u];
        }
    }
    return WALLPAPER_OK;
}

static uint8_t g_row_in[IMG_MAX_W * 4u + 4u];
static uint8_t g_row_rgb[IMG_MAX_W * 3u];

static int bmp_decode(fatfs_file_t *f, const bmp_t *b)
{
    uint32_t y, x;
    for (y = 0; y < b->height; ++y) {
        uint32_t file_row = y;
        if (fatfs_read(f, b->offset + file_row * b->row_bytes, g_row_in,
                       (int)b->row_bytes) != (int)b->row_bytes)
            return WALLPAPER_ERR_FORMAT;
        for (x = 0; x < b->width; ++x) {
            uint8_t *o = g_row_rgb + x * 3u;
            if (b->bpp == 8) {
                const uint8_t *c = b->palette[g_row_in[x]];
                o[0] = c[0]; o[1] = c[1]; o[2] = c[2];
            } else {
                const uint8_t *p = g_row_in + x * (b->bpp / 8u);
                o[0] = p[2]; o[1] = p[1]; o[2] = p[0];
            }
        }
        sc_push(y, g_row_rgb);
    }
    return WALLPAPER_OK;
}

/* ============================================================
   Inflate (RFC 1951), streaming. Based on the canonical-Huffman
   method of Mark Adler's "puff". Output goes through a callback.
   ============================================================ */
#define MAXBITS 15
#define MAXLCODES 286
#define MAXDCODES 30
#define FIXLCODES 288

typedef struct {
    short count[MAXBITS + 1];
    short symbol[MAXLCODES + 2];
} huffman_t;

typedef struct {
    int (*refill)(void *ctx, uint8_t *buf, int cap);   /* bytes, 0 = end */
    void *ctx;
    uint8_t in[2048];
    int in_len, in_pos;
    uint32_t bitbuf; int bitcnt;
    int error;
    void (*emit)(void *ctx, uint8_t byte);
    uint8_t window[32768];
    uint32_t wpos;
} inflate_t;

static inflate_t g_inf;

static int inf_byte(inflate_t *s)
{
    if (s->in_pos >= s->in_len) {
        s->in_len = s->refill(s->ctx, s->in, (int)sizeof(s->in));
        s->in_pos = 0;
        if (s->in_len <= 0) {
            s->in_len = 0;
            s->error = 1;
            return 0;
        }
    }
    return s->in[s->in_pos++];
}

static int inf_bits(inflate_t *s, int need)
{
    uint32_t val = s->bitbuf;
    while (s->bitcnt < need) {
        val |= (uint32_t)inf_byte(s) << s->bitcnt;
        s->bitcnt += 8;
        if (s->error)
            return 0;
    }
    s->bitbuf = val >> need;
    s->bitcnt -= need;
    return (int)(val & ((1u << need) - 1u));
}

static void inf_out(inflate_t *s, uint8_t b)
{
    s->window[s->wpos++ & 32767u] = b;
    s->emit(s->ctx, b);
}

static int inf_decode(inflate_t *s, const huffman_t *h)
{
    int code = 0, first = 0, index = 0, len;
    for (len = 1; len <= MAXBITS; ++len) {
        int count;
        code |= inf_bits(s, 1);
        if (s->error)
            return -1;
        count = h->count[len];
        if (code - count < first)
            return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static int inf_construct(huffman_t *h, const short *length, int n)
{
    int symbol, len, left;
    short offs[MAXBITS + 1];

    for (len = 0; len <= MAXBITS; ++len)
        h->count[len] = 0;
    for (symbol = 0; symbol < n; ++symbol)
        ++h->count[length[symbol]];
    if (h->count[0] == n)
        return 0;
    left = 1;
    for (len = 1; len <= MAXBITS; ++len) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0)
            return left;
    }
    offs[1] = 0;
    for (len = 1; len < MAXBITS; ++len)
        offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (symbol = 0; symbol < n; ++symbol)
        if (length[symbol] != 0)
            h->symbol[offs[length[symbol]]++] = (short)symbol;
    return left;
}

static const short g_lens[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
    35,43,51,59,67,83,99,115,131,163,195,227,258};
static const short g_lext[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
    3,3,3,3,4,4,4,4,5,5,5,5,0};
static const short g_dists[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
    257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const short g_dext[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,
    7,7,8,8,9,9,10,10,11,11,12,12,13,13};

static int inf_codes(inflate_t *s, const huffman_t *lencode,
                     const huffman_t *distcode)
{
    int symbol;
    do {
        symbol = inf_decode(s, lencode);
        if (symbol < 0)
            return -1;
        if (symbol < 256) {
            inf_out(s, (uint8_t)symbol);
        } else if (symbol > 256) {
            int len, dist;
            symbol -= 257;
            if (symbol >= 29)
                return -1;
            len = g_lens[symbol] + inf_bits(s, g_lext[symbol]);
            symbol = inf_decode(s, distcode);
            if (symbol < 0 || symbol >= 30)
                return -1;
            dist = g_dists[symbol] + inf_bits(s, g_dext[symbol]);
            if (s->error || (uint32_t)dist > s->wpos || dist > 32768)
                return -1;
            while (len--)
                inf_out(s, s->window[(s->wpos - (uint32_t)dist) & 32767u]);
        }
        if (s->error)
            return -1;
    } while (symbol != 256);
    return 0;
}

static huffman_t g_lencode, g_distcode;

static int inf_fixed(inflate_t *s)
{
    short lengths[FIXLCODES];
    int symbol;
    for (symbol = 0; symbol < 144; ++symbol) lengths[symbol] = 8;
    for (; symbol < 256; ++symbol) lengths[symbol] = 9;
    for (; symbol < 280; ++symbol) lengths[symbol] = 7;
    for (; symbol < FIXLCODES; ++symbol) lengths[symbol] = 8;
    inf_construct(&g_lencode, lengths, FIXLCODES);
    for (symbol = 0; symbol < MAXDCODES; ++symbol) lengths[symbol] = 5;
    inf_construct(&g_distcode, lengths, MAXDCODES);
    return inf_codes(s, &g_lencode, &g_distcode);
}

static int inf_dynamic(inflate_t *s)
{
    static const short order[19] =
        {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    short lengths[MAXLCODES + MAXDCODES];
    int nlen, ndist, ncode, index, err;

    nlen = inf_bits(s, 5) + 257;
    ndist = inf_bits(s, 5) + 1;
    ncode = inf_bits(s, 4) + 4;
    if (s->error || nlen > MAXLCODES || ndist > MAXDCODES)
        return -1;
    for (index = 0; index < ncode; ++index)
        lengths[order[index]] = (short)inf_bits(s, 3);
    for (; index < 19; ++index)
        lengths[order[index]] = 0;
    err = inf_construct(&g_lencode, lengths, 19);
    if (err != 0)
        return -1;
    index = 0;
    while (index < nlen + ndist) {
        int symbol = inf_decode(s, &g_lencode), len, rep;
        if (symbol < 0)
            return -1;
        if (symbol < 16) {
            lengths[index++] = (short)symbol;
        } else {
            len = 0;
            if (symbol == 16) {
                if (index == 0)
                    return -1;
                len = lengths[index - 1];
                rep = 3 + inf_bits(s, 2);
            } else if (symbol == 17) {
                rep = 3 + inf_bits(s, 3);
            } else {
                rep = 11 + inf_bits(s, 7);
            }
            if (index + rep > nlen + ndist)
                return -1;
            while (rep--)
                lengths[index++] = (short)len;
        }
        if (s->error)
            return -1;
    }
    if (lengths[256] == 0)
        return -1;
    err = inf_construct(&g_lencode, lengths, nlen);
    if (err < 0 || (err > 0 && nlen - g_lencode.count[0] != 1))
        return -1;
    err = inf_construct(&g_distcode, lengths + nlen, ndist);
    if (err < 0 || (err > 0 && ndist - g_distcode.count[0] != 1))
        return -1;
    return inf_codes(s, &g_lencode, &g_distcode);
}

/* a whole zlib stream (2 header bytes, deflate blocks, checksum ignored) */
static int inflate_zlib(void)
{
    inflate_t *s = &g_inf;
    int last, type;

    s->in_len = s->in_pos = 0;
    s->bitbuf = 0; s->bitcnt = 0; s->error = 0; s->wpos = 0;
    (void)inf_byte(s);
    (void)inf_byte(s);
    if (s->error)
        return -1;
    do {
        last = inf_bits(s, 1);
        type = inf_bits(s, 2);
        if (s->error)
            return -1;
        if (type == 0) {
            int len, nlen;
            s->bitbuf = 0; s->bitcnt = 0;
            len = inf_byte(s); len |= inf_byte(s) << 8;
            nlen = inf_byte(s); nlen |= inf_byte(s) << 8;
            if (s->error || len != (~nlen & 0xFFFF))
                return -1;
            while (len--) {
                uint8_t b = (uint8_t)inf_byte(s);
                if (s->error)
                    return -1;
                inf_out(s, b);
            }
        } else if (type == 1) {
            if (inf_fixed(s) != 0)
                return -1;
        } else if (type == 2) {
            if (inf_dynamic(s) != 0)
                return -1;
        } else {
            return -1;
        }
    } while (!last);
    return 0;
}

/* ============================================================
   PNG
   ============================================================ */
typedef struct {
    uint32_t width, height;
    uint8_t depth, ctype;
    uint8_t palette[256][3];
    uint8_t alpha[256];
    int has_palette;
    uint32_t bpp_bytes;             /* filter distance: bytes per pixel, min 1 */
    uint32_t row_bytes;
} png_t;

typedef struct {
    fatfs_file_t *file;
    uint32_t pos;                   /* next chunk header */
    uint32_t chunk_left;            /* bytes of the current IDAT still to read */
    int in_idat, done;
    /* scanline assembly */
    png_t *png;
    uint32_t fill;                  /* bytes in `cur` so far (incl. filter byte) */
    uint32_t y;
    int bad;
} pngstate_t;

static pngstate_t g_ps;
static uint8_t g_cur[IMG_MAX_W * 8u + 1u], g_prev[IMG_MAX_W * 8u + 1u];

static int png_refill(void *vctx, uint8_t *buf, int cap)
{
    pngstate_t *p = (pngstate_t *)vctx;
    for (;;) {
        if (p->chunk_left) {
            int n = cap < (int)p->chunk_left ? cap : (int)p->chunk_left;
            n = fatfs_read(p->file, p->pos, buf, n);
            if (n <= 0)
                return 0;
            p->pos += (uint32_t)n;
            p->chunk_left -= (uint32_t)n;
            if (!p->chunk_left)
                p->pos += 4u;               /* CRC */
            return n;
        }
        {
            uint8_t h[8];
            if (p->done || fatfs_read(p->file, p->pos, h, 8) != 8)
                return 0;
            p->pos += 8u;
            if (memcmp(h + 4, "IDAT", 4) == 0) {
                p->chunk_left = be32(h);
                if (!p->chunk_left)
                    p->pos += 4u;
            } else if (memcmp(h + 4, "IEND", 4) == 0) {
                p->done = 1;
            } else {
                p->pos += be32(h) + 4u;     /* skip chunk + CRC */
            }
        }
    }
}

static uint8_t paeth(int a, int b, int c)
{
    int p = a + b - c;
    int pa = p > a ? p - a : a - p;
    int pb = p > b ? p - b : b - p;
    int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc)
        return (uint8_t)a;
    return pb <= pc ? (uint8_t)b : (uint8_t)c;
}

/* sample i of a row (1-16 bit), scaled to 0..255 for grey/colour */
static uint32_t png_sample(const png_t *p, const uint8_t *row, uint32_t i)
{
    if (p->depth == 8)
        return row[i];
    if (p->depth == 16)
        return row[i * 2u];                 /* high byte */
    {
        uint32_t per = 8u / p->depth, shift = 8u - p->depth * (1u + i % per);
        return (row[i / per] >> shift) & ((1u << p->depth) - 1u);
    }
}

static void png_row_done(png_t *p, uint8_t *row /* filtered-out */, uint32_t y)
{
    uint32_t x;
    for (x = 0; x < p->width; ++x) {
        uint8_t *o = g_row_rgb + x * 3u;
        uint32_t r, g, b, a = 255;
        switch (p->ctype) {
        case 0: {                           /* grey */
            uint32_t v = png_sample(p, row, x);
            if (p->depth < 8)
                v = v * 255u / ((1u << p->depth) - 1u);
            r = g = b = v;
            break; }
        case 2:
            r = png_sample(p, row, x * 3u);
            g = png_sample(p, row, x * 3u + 1u);
            b = png_sample(p, row, x * 3u + 2u);
            break;
        case 3: {
            uint32_t idx = png_sample(p, row, x);
            r = p->palette[idx][0]; g = p->palette[idx][1];
            b = p->palette[idx][2]; a = p->alpha[idx];
            break; }
        case 4:
            r = g = b = png_sample(p, row, x * 2u);
            a = png_sample(p, row, x * 2u + 1u);
            break;
        default:
            r = png_sample(p, row, x * 4u);
            g = png_sample(p, row, x * 4u + 1u);
            b = png_sample(p, row, x * 4u + 2u);
            a = png_sample(p, row, x * 4u + 3u);
            break;
        }
        if (a != 255) {                     /* over black */
            r = r * a / 255u; g = g * a / 255u; b = b * a / 255u;
        }
        o[0] = (uint8_t)r; o[1] = (uint8_t)g; o[2] = (uint8_t)b;
    }
    sc_push(y, g_row_rgb);
}

static void png_emit(void *vctx, uint8_t byte)
{
    pngstate_t *s = (pngstate_t *)vctx;
    png_t *p = s->png;

    if (s->bad || s->y >= p->height)
        return;
    g_cur[s->fill++] = byte;
    if (s->fill == p->row_bytes + 1u) {
        uint8_t filter = g_cur[0], *row = g_cur + 1;
        uint32_t i, bpp = p->bpp_bytes;
        const uint8_t *up = g_prev + 1;
        for (i = 0; i < p->row_bytes; ++i) {
            int a = i >= bpp ? row[i - bpp] : 0;
            int b = up[i];
            int c = i >= bpp ? up[i - bpp] : 0;
            switch (filter) {
            case 0: break;
            case 1: row[i] = (uint8_t)(row[i] + a); break;
            case 2: row[i] = (uint8_t)(row[i] + b); break;
            case 3: row[i] = (uint8_t)(row[i] + ((a + b) >> 1)); break;
            case 4: row[i] = (uint8_t)(row[i] + paeth(a, b, c)); break;
            default: s->bad = 1; return;
            }
        }
        png_row_done(p, row, s->y);
        memcpy(g_prev + 1, row, p->row_bytes);
        ++s->y;
        s->fill = 0;
    }
}

static int png_header(fatfs_file_t *f, png_t *p, uint32_t *pos_after_ihdr)
{
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    uint8_t h[33];
    uint32_t channels;

    if (fatfs_read(f, 0, h, 33) != 33 || memcmp(h, sig, 8) != 0 ||
        memcmp(h + 12, "IHDR", 4) != 0 || be32(h + 8) != 13u)
        return WALLPAPER_ERR_FORMAT;
    p->width = be32(h + 16);
    p->height = be32(h + 20);
    p->depth = h[24];
    p->ctype = h[25];
    if (!p->width || !p->height)
        return WALLPAPER_ERR_FORMAT;
    if (p->width > IMG_MAX_W || p->height > IMG_MAX_H)
        return WALLPAPER_ERR_SIZE;
    if (h[26] != 0 || h[27] != 0 || h[28] != 0)
        return WALLPAPER_ERR_UNSUPP;        /* not deflate/adaptive, or interlaced */
    {
        int d = p->depth, low = (d == 1 || d == 2 || d == 4), hi = (d == 8 || d == 16);
        switch (p->ctype) {
        case 0: channels = 1; if (!(low || hi)) return WALLPAPER_ERR_UNSUPP; break;
        case 2: channels = 3; if (!hi) return WALLPAPER_ERR_UNSUPP; break;
        case 3: channels = 1; if (!(low || d == 8)) return WALLPAPER_ERR_UNSUPP; break;
        case 4: channels = 2; if (!hi) return WALLPAPER_ERR_UNSUPP; break;
        case 6: channels = 4; if (!hi) return WALLPAPER_ERR_UNSUPP; break;
        default: return WALLPAPER_ERR_FORMAT;
        }
    }
    p->row_bytes = (p->width * channels * p->depth + 7u) / 8u;
    p->bpp_bytes = (channels * p->depth + 7u) / 8u;
    if (p->bpp_bytes < 1) p->bpp_bytes = 1;
    if (p->row_bytes > IMG_MAX_W * 8u)
        return WALLPAPER_ERR_SIZE;
    *pos_after_ihdr = 33;
    return WALLPAPER_OK;
}

/* read PLTE / tRNS (they come before IDAT); returns where IDAT chunks start */
static void png_palette(fatfs_file_t *f, png_t *p, uint32_t pos)
{
    uint8_t h[8];
    memset(p->alpha, 255, sizeof(p->alpha));
    p->has_palette = 0;
    while (fatfs_read(f, pos, h, 8) == 8) {
        uint32_t len = be32(h);
        if (memcmp(h + 4, "IDAT", 4) == 0 || memcmp(h + 4, "IEND", 4) == 0)
            break;
        if (memcmp(h + 4, "PLTE", 4) == 0 && len <= 768u) {
            uint8_t pal[768];
            uint32_t i;
            if (fatfs_read(f, pos + 8u, pal, (int)len) == (int)len) {
                for (i = 0; i < len / 3u; ++i) {
                    p->palette[i][0] = pal[i * 3u];
                    p->palette[i][1] = pal[i * 3u + 1u];
                    p->palette[i][2] = pal[i * 3u + 2u];
                }
                p->has_palette = 1;
            }
        } else if (memcmp(h + 4, "tRNS", 4) == 0 && p->ctype == 3 && len <= 256u) {
            uint8_t t[256];
            if (fatfs_read(f, pos + 8u, t, (int)len) == (int)len)
                memcpy(p->alpha, t, len);
        }
        pos += 8u + len + 4u;
    }
}

static uint32_t png_idat_start(fatfs_file_t *f, uint32_t pos)
{
    uint8_t h[8];
    while (fatfs_read(f, pos, h, 8) == 8) {
        if (memcmp(h + 4, "IDAT", 4) == 0)
            return pos;
        pos += 8u + be32(h) + 4u;
    }
    return pos;
}

static png_t g_png;

static int png_decode(fatfs_file_t *f, png_t *p, uint32_t after_ihdr)
{
    pngstate_t *s = &g_ps;

    png_palette(f, p, after_ihdr);
    if (p->ctype == 3 && !p->has_palette)
        return WALLPAPER_ERR_FORMAT;
    memset(s, 0, sizeof(*s));
    s->file = f;
    s->pos = png_idat_start(f, after_ihdr);
    s->png = p;
    memset(g_prev, 0, sizeof(g_prev));
    g_inf.refill = png_refill;
    g_inf.ctx = s;
    g_inf.emit = png_emit;
    (void)inflate_zlib();
    if (s->bad)
        return WALLPAPER_ERR_FORMAT;
    return s->y > 0 ? WALLPAPER_OK : WALLPAPER_ERR_FORMAT;
}

/* ============================================================
   Public
   ============================================================ */
int wallpaper_image_info(const char *path, uint32_t *width, uint32_t *height)
{
    fatfs_file_t f;
    uint8_t h[32];
    if (!path || fatfs_open(path, &f) < 0 || fatfs_read(&f, 0, h, 32) != 32)
        return WALLPAPER_ERR_OPEN;
    if (h[0] == 'B' && h[1] == 'M') {
        int32_t hh = (int32_t)le32(h + 22);
        *width = le32(h + 18);
        *height = (uint32_t)(hh < 0 ? -hh : hh);
        return 0;
    }
    if (h[0] == 0x89 && h[1] == 'P') {
        *width = be32(h + 16);
        *height = be32(h + 20);
        return 0;
    }
    return image_info(path, width, height);   /* JPEG, GIF, TGA, PNM ... */
}

/* Formats the streaming decoders above do not know: decode the whole file
 * with the image library, then feed it to the scaler row by row. */
static int decode_with_library(const char *path)
{
    image_t im;
    uint32_t x, y;
    int rc = image_load(path, &im);

    if (rc != 0)
        return rc;
    rc = sc_begin(im.w, im.h, 0);
    for (y = 0; rc == 0 && y < im.h; ++y) {
        const uint8_t *s = im.rgba + (size_t)y * im.w * 4u;
        for (x = 0; x < im.w; ++x) {            /* alpha over black */
            uint32_t a = s[x * 4u + 3u];
            g_row_rgb[x * 3u]      = (uint8_t)((s[x * 4u]      * a + 127u) / 255u);
            g_row_rgb[x * 3u + 1u] = (uint8_t)((s[x * 4u + 1u] * a + 127u) / 255u);
            g_row_rgb[x * 3u + 2u] = (uint8_t)((s[x * 4u + 2u] * a + 127u) / 255u);
        }
        sc_push(y, g_row_rgb);
    }
    image_free(&im);
    return rc;
}

int wallpaper_set(const char *path)
{
    fatfs_file_t f;
    uint8_t magic[2];
    int rc;

    if (!path || fatfs_open(path, &f) < 0 || fatfs_read(&f, 0, magic, 2) != 2)
        return WALLPAPER_ERR_OPEN;
    g_active = 0;                       /* the buffer is rewritten while decoding */
    if (magic[0] == 'B' && magic[1] == 'M') {
        static bmp_t bmp;
        rc = bmp_header(&f, &bmp);
        if (rc == 0)
            rc = sc_begin(bmp.width, bmp.height, !bmp.top_down);
        if (rc == 0)
            rc = bmp_decode(&f, &bmp);
    } else if (magic[0] == 0x89 && magic[1] == 'P') {
        uint32_t after = 0;
        rc = png_header(&f, &g_png, &after);
        if (rc == 0)
            rc = sc_begin(g_png.width, g_png.height, 0);
        if (rc == 0)
            rc = png_decode(&f, &g_png, after);
    } else {
        rc = decode_with_library(path);
    }
    if (rc != 0)
        return rc;
    sc_end();
    g_bw = g_sc.bw; g_bh = g_sc.bh; g_factor = g_sc.factor;
    {
        size_t i;
        for (i = 0; i + 1 < sizeof(g_path) && path[i]; ++i)
            g_path[i] = path[i];
        g_path[i] = '\0';
    }
    g_active = 1;
    return WALLPAPER_OK;
}

void wallpaper_clear(void)
{
    g_active = 0;
    g_path[0] = '\0';
}

int wallpaper_active(void) { return g_active; }
const char *wallpaper_path(void) { return g_path; }

const uint32_t *wallpaper_buffer(uint32_t *w, uint32_t *h, uint32_t *factor)
{
    if (w) *w = g_bw;
    if (h) *h = g_bh;
    if (factor) *factor = g_factor;
    return g_wall;
}

/* The wallpaper built into the kernel: shown whenever the user has not
 * picked a file (no disk, no config, or "default wallpaper"). */
static void load_builtin(void)
{
    static int broken;
    image_t im;
    uint32_t x, y;
    int rc;

    if (broken || !framebuffer_is_available())
        return;
    rc = image_load_memory(default_wallpaper_jpg,
                           sizeof(default_wallpaper_jpg), &im);
    if (rc == 0) {
        rc = sc_begin(im.w, im.h, 0);
        for (y = 0; rc == 0 && y < im.h; ++y) {
            const uint8_t *s = im.rgba + (size_t)y * im.w * 4u;
            for (x = 0; x < im.w; ++x) {
                g_row_rgb[x * 3u]      = s[x * 4u];
                g_row_rgb[x * 3u + 1u] = s[x * 4u + 1u];
                g_row_rgb[x * 3u + 2u] = s[x * 4u + 2u];
            }
            sc_push(y, g_row_rgb);
        }
        image_free(&im);
    }
    if (rc != 0) {
        broken = 1;                     /* fall back to the drawn background */
        return;
    }
    sc_end();
    g_bw = g_sc.bw; g_bh = g_sc.bh; g_factor = g_sc.factor;
    g_path[0] = '\0';
    g_active = 1;
}

int wallpaper_draw(void)
{
    uint32_t W, H, x, y, pitch;
    uint8_t *base;

    if (!g_active)
        load_builtin();
    if (!g_active || !framebuffer_is_available())
        return 0;
    W = framebuffer_get_width();
    H = framebuffer_get_height();
    pitch = framebuffer_get_pitch();
    base = (uint8_t *)framebuffer_get_address();
    {
        /* Drawing into a render target (a strip of the desktop in RAM):
         * paint only that rectangle. */
        uint32_t tx, ty, tw, th;
        if (framebuffer_target_rect(&tx, &ty, &tw, &th)) {
            uint32_t x1 = tx + tw < W ? tx + tw : W;
            uint32_t y1 = ty + th < H ? ty + th : H;
            for (y = ty; y < y1; ++y)
                for (x = tx; x < x1; ++x)
                    framebuffer_put_pixel(x, y,
                        g_wall[(y / g_factor) * g_bw + x / g_factor]);
            return 1;
        }
    }
    if (framebuffer_get_bpp() != 32 || !base) {
        for (y = 0; y < H; ++y)
            for (x = 0; x < W; ++x)
                framebuffer_put_pixel(x, y, g_wall[(y / g_factor) * g_bw + x / g_factor]);
        return 1;
    }
    for (y = 0; y < H; ++y) {
        uint32_t *line = (uint32_t *)(base + y * pitch);
        const uint32_t *src = g_wall + (y / g_factor) * g_bw;
        if (g_factor == 1) {
            for (x = 0; x < W; ++x)
                line[x] = src[x];
        } else {
            for (x = 0; x < W; ++x)
                line[x] = src[x / g_factor];
        }
    }
    return 1;
}

/* ---------- remember the choice ---------- */
int wallpaper_save_config(void)
{
    (void)fs_mkdir(NEBULA_ETC_DIR);
    (void)fs_mkdir(NEBULA_SYSCONFIG_DIR);     /* fine if they exist already */
    if (!g_active)
        return fs_write_data(CONFIG_PATH, "", 0);
    return fs_write_data(CONFIG_PATH, g_path, (int)strlen(g_path));
}

int wallpaper_load_config(void)
{
    char path[256];
    int fd, n;

    fd = fs_open(CONFIG_PATH);
    if (fd < 0)
        return -1;
    n = fs_read(fd, path, (int)sizeof(path) - 1);
    fs_close(fd);
    if (n <= 0)
        return -1;
    path[n] = '\0';
    return wallpaper_set(path);
}
