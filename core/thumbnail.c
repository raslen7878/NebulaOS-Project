/*
 *  NebulaOS thumbnails, see include/thumbnail.h
 */
#include "../include/thumbnail.h"
#include "../include/image.h"
#include "../include/framebuffer.h"

#define THUMB_SLOTS       48u
#define THUMB_MAX_PIXELS  (4u * 1000u * 1000u)      /* bigger pictures keep the plain icon */

enum { S_FREE = 0, S_PENDING, S_READY, S_FAILED };

typedef struct {
    char     path[256];
    uint32_t size;
    uint32_t used;          /* last lookup (for eviction) */
    uint32_t seq;           /* order of the request */
    uint8_t  state;
    uint8_t  wanted;
    uint8_t  icon;          /* 1: file-type icon (fit, keeps transparency) */
    uint32_t px[THUMB_W * THUMB_H];
} slot_t;

static slot_t   g_slot[THUMB_SLOTS];
static uint32_t g_tick, g_seq;

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static void copy_path(char *dst, const char *src)
{
    uint32_t i;
    for (i = 0; i + 1 < sizeof(g_slot[0].path) && src[i]; ++i)
        dst[i] = src[i];
    dst[i] = '\0';
}

void thumbnail_clear(void)
{
    uint32_t i;
    for (i = 0; i < THUMB_SLOTS; ++i)
        g_slot[i].state = S_FREE;
}

/* icons that were missing are looked for again (a folder was opened) */
void thumbnail_retry_icons(void)
{
    uint32_t i;
    for (i = 0; i < THUMB_SLOTS; ++i)
        if (g_slot[i].state == S_FAILED && g_slot[i].icon)
            g_slot[i].state = S_FREE;
}

void thumbnail_new_frame(void)
{
    uint32_t i;
    for (i = 0; i < THUMB_SLOTS; ++i)
        g_slot[i].wanted = 0;
}

static const uint32_t *lookup(const char *path, uint32_t size, uint8_t icon)
{
    uint32_t i, victim = 0;
    slot_t *s;

    if (!path)
        return 0;
    for (i = 0; i < THUMB_SLOTS; ++i) {
        s = &g_slot[i];
        if (s->state == S_FREE || !same(s->path, path))
            continue;
        s->used = ++g_tick;
        if (s->size != size) {              /* the file changed: start again */
            s->size = size;
            s->state = S_PENDING;
            s->seq = ++g_seq;
        }
        if (s->state == S_PENDING)
            s->wanted = 1;
        return s->state == S_READY ? s->px : 0;
    }
    /* new request: take a free slot, else the least recently used one */
    for (i = 0; i < THUMB_SLOTS; ++i) {
        if (g_slot[i].state == S_FREE) {
            victim = i;
            break;
        }
        if (g_slot[i].used < g_slot[victim].used)
            victim = i;
    }
    s = &g_slot[victim];
    copy_path(s->path, path);
    s->size = size;
    s->icon = icon;
    s->state = S_PENDING;
    s->wanted = 1;
    s->used = ++g_tick;
    s->seq = ++g_seq;
    return 0;
}

const uint32_t *thumbnail_lookup(const char *path, uint32_t size)
{
    return lookup(path, size, 0);
}

const uint32_t *thumbnail_lookup_icon(const char *path)
{
    return lookup(path, 1u, 1);
}

/* Fit the icon inside THUMB_W x THUMB_H keeping its shape; pixels that are
 * not covered stay transparent (THUMB_CLEAR). */
static int build_icon(const char *path, uint32_t *out)
{
    uint32_t w = 0, h = 0, fw, fh, ox, oy, dx, dy;
    image_t im;
    const uint32_t bg_r = 13, bg_g = 13, bg_b = 19;

    if (image_info(path, &w, &h) != IMAGE_OK || !w || !h ||
        w > 1000000u / h)
        return -1;
    if (image_load(path, &im) != IMAGE_OK)
        return -1;
    if (im.w * THUMB_H > im.h * THUMB_W) {
        fw = THUMB_W;
        fh = (im.h * THUMB_W) / im.w;
    } else {
        fh = THUMB_H;
        fw = (im.w * THUMB_H) / im.h;
    }
    if (!fw) fw = 1;
    if (!fh) fh = 1;
    ox = (THUMB_W - fw) / 2u;
    oy = (THUMB_H - fh) / 2u;
    for (dy = 0; dy < THUMB_H * THUMB_W; ++dy)
        out[dy] = THUMB_CLEAR;
    for (dy = 0; dy < fh; ++dy) {
        uint32_t y0 = (dy * im.h) / fh, y1 = ((dy + 1u) * im.h) / fh;
        if (y1 <= y0) y1 = y0 + 1u;
        if (y1 > im.h) y1 = im.h;
        if (y0 >= y1) y0 = y1 - 1u;
        for (dx = 0; dx < fw; ++dx) {
            uint32_t x0 = (dx * im.w) / fw, x1 = ((dx + 1u) * im.w) / fw;
            uint32_t sr = 0, sg = 0, sb = 0, sa = 0, n, x, y, cov;
            if (x1 <= x0) x1 = x0 + 1u;
            if (x1 > im.w) x1 = im.w;
            if (x0 >= x1) x0 = x1 - 1u;
            for (y = y0; y < y1; ++y) {
                const uint8_t *p = im.rgba + ((size_t)y * im.w + x0) * 4u;
                for (x = x0; x < x1; ++x, p += 4) {
                    sr += p[0] * p[3];
                    sg += p[1] * p[3];
                    sb += p[2] * p[3];
                    sa += p[3];
                }
            }
            n = (x1 - x0) * (y1 - y0);
            cov = sa / n;                       /* 0..255 coverage */
            if (cov < 40u || !sa)
                continue;
            out[(oy + dy) * THUMB_W + ox + dx] = framebuffer_rgb(
                (uint8_t)((sr / sa * cov + bg_r * (255u - cov)) / 255u),
                (uint8_t)((sg / sa * cov + bg_g * (255u - cov)) / 255u),
                (uint8_t)((sb / sa * cov + bg_b * (255u - cov)) / 255u));
        }
    }
    image_free(&im);
    return 0;
}

/* Cover-crop the picture into THUMB_W x THUMB_H, averaging the source
 * pixels under each thumbnail pixel (alpha over a dark background). */
static int build(const char *path, uint32_t *out)
{
    uint32_t w = 0, h = 0, cw, ch, cx0, cy0, dx, dy;
    image_t im;
    const uint32_t bg_r = 12, bg_g = 9, bg_b = 22;

    if (image_info(path, &w, &h) != IMAGE_OK || !w || !h ||
        w > THUMB_MAX_PIXELS / h)
        return -1;
    if (image_load(path, &im) != IMAGE_OK)
        return -1;
    if (w * THUMB_H > h * THUMB_W) {
        ch = im.h;
        cw = (im.h * THUMB_W) / THUMB_H;
    } else {
        cw = im.w;
        ch = (im.w * THUMB_H) / THUMB_W;
    }
    if (!cw) cw = 1;
    if (!ch) ch = 1;
    cx0 = (im.w - cw) / 2u;
    cy0 = (im.h - ch) / 2u;
    for (dy = 0; dy < THUMB_H; ++dy) {
        uint32_t y0 = cy0 + (dy * ch) / THUMB_H;
        uint32_t y1 = cy0 + ((dy + 1u) * ch) / THUMB_H;
        if (y1 <= y0) y1 = y0 + 1u;
        if (y1 > im.h) y1 = im.h;
        if (y0 >= y1) y0 = y1 - 1u;
        for (dx = 0; dx < THUMB_W; ++dx) {
            uint32_t x0 = cx0 + (dx * cw) / THUMB_W;
            uint32_t x1 = cx0 + ((dx + 1u) * cw) / THUMB_W;
            uint32_t sr = 0, sg = 0, sb = 0, n, x, y;
            if (x1 <= x0) x1 = x0 + 1u;
            if (x1 > im.w) x1 = im.w;
            if (x0 >= x1) x0 = x1 - 1u;
            for (y = y0; y < y1; ++y) {
                const uint8_t *p = im.rgba + ((size_t)y * im.w + x0) * 4u;
                for (x = x0; x < x1; ++x, p += 4) {
                    uint32_t a = p[3];
                    sr += p[0] * a + bg_r * (255u - a);
                    sg += p[1] * a + bg_g * (255u - a);
                    sb += p[2] * a + bg_b * (255u - a);
                }
            }
            n = (x1 - x0) * (y1 - y0) * 255u;
            out[dy * THUMB_W + dx] = framebuffer_rgb((uint8_t)(sr / n),
                                                    (uint8_t)(sg / n),
                                                    (uint8_t)(sb / n));
        }
    }
    image_free(&im);
    return 0;
}

int thumbnail_work(void)
{
    slot_t *best = 0;
    uint32_t i;

    for (i = 0; i < THUMB_SLOTS; ++i) {
        slot_t *s = &g_slot[i];
        if (s->state == S_PENDING && s->wanted && (!best || s->seq < best->seq))
            best = s;
    }
    if (!best)
        return 0;
    best->state = (best->icon ? build_icon(best->path, best->px)
                                : build(best->path, best->px)) == 0 ? S_READY : S_FAILED;
    return best->state == S_READY;
}
