#include <stddef.h>
#include "../include/screenshot.h"
#include "../include/fatfs.h"
#include "../include/fs.h"
#include "../include/framebuffer.h"

#define FOLDER "/home/Pictures/"
#define CHUNK  32768u

static uint8_t g_chunk[CHUNK];

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* "screenshot-N.bmp" */
static void make_path(char *out, uint32_t n)
{
    const char *a = FOLDER "screenshot-", *b = ".bmp";
    char digits[10];
    int d = 0;

    while (*a)
        *out++ = *a++;
    do { digits[d++] = (char)('0' + n % 10u); n /= 10u; } while (n);
    while (d)
        *out++ = digits[--d];
    while (*b)
        *out++ = *b++;
    *out = '\0';
}

int screenshot_save(char *name, uint32_t size)
{
    return screenshot_save_rect(0u, 0u, framebuffer_get_width(),
                                framebuffer_get_height(), name, size);
}

int screenshot_save_rect(uint32_t left, uint32_t top, uint32_t w, uint32_t h,
                         char *name, uint32_t size)
{
    uint32_t screen_w = framebuffer_get_width();
    uint32_t screen_h = framebuffer_get_height();
    uint32_t stride = (w * 3u + 3u) & ~3u;
    uint32_t used = 54u, offset = 0u, row, x, n, i;
    char path[64];
    fatfs_info_t info;
    fatfs_file_t file;

    if (left >= screen_w || top >= screen_h || !w || !h)
        return -1;
    if (w > screen_w - left)            /* a window can hang off the screen */
        w = screen_w - left;
    if (h > screen_h - top)
        h = screen_h - top;
    stride = (w * 3u + 3u) & ~3u;
    if (stride + 54u > CHUNK)
        return -1;
    (void)fs_mkdir("/home");
    (void)fs_mkdir("/home/Pictures");
    for (n = 1u; n <= 999u; ++n) {
        make_path(path, n);
        if (fatfs_stat(path, &info) < 0)
            break;
    }
    if (n > 999u || fatfs_create(path, &file) < 0)
        return -1;

    for (i = 0u; i < 54u; ++i)
        g_chunk[i] = 0u;
    g_chunk[0] = 'B';
    g_chunk[1] = 'M';
    put32(g_chunk + 2, 54u + stride * h);
    put32(g_chunk + 10, 54u);
    put32(g_chunk + 14, 40u);
    put32(g_chunk + 18, w);
    put32(g_chunk + 22, h);
    g_chunk[26] = 1u;
    g_chunk[28] = 24u;
    put32(g_chunk + 34, stride * h);

    /* a BMP starts with the bottom row */
    for (row = 0u; row < h; ++row) {
        uint8_t *p;
        if (used + stride > CHUNK) {
            if (fatfs_write(&file, offset, g_chunk, (int)used) != (int)used)
                goto fail;
            offset += used;
            used = 0u;
        }
        p = g_chunk + used;
        for (x = 0u; x < w; ++x) {
            uint32_t c = framebuffer_get_pixel(left + x, top + h - 1u - row);
            *p++ = (uint8_t)c;
            *p++ = (uint8_t)(c >> 8);
            *p++ = (uint8_t)(c >> 16);
        }
        while (p < g_chunk + used + stride)
            *p++ = 0u;
        used += stride;
    }
    if (fatfs_write(&file, offset, g_chunk, (int)used) != (int)used)
        goto fail;

    for (i = 0u; path[sizeof(FOLDER) - 1u + i] && i + 1u < size; ++i)
        name[i] = path[sizeof(FOLDER) - 1u + i];
    name[i] = '\0';
    return 0;
fail:
    (void)fatfs_remove(path);           /* no half pictures */
    return -1;
}
