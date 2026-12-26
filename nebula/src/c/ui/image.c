#include "../../../include/nebula/ui/image.h"
#include "../../../include/nebula/screen.h"
#include "../../../backend/project/include/image.h"
#include "image_internal.h"

#define UI_IMAGE_MAX 8u
#define UI_IMAGE_SOURCE_MAX 256u

struct nebula_image {
    nebula_window_t *window;
    nebula_i32 x, y;
    nebula_u32 width, height;
    int active;
    nebula_bool visible;
    nebula_image_scale_t scale_mode;
    char source[UI_IMAGE_SOURCE_MAX];
    image_t decoded;
};

static struct nebula_image g_images[UI_IMAGE_MAX];

static nebula_bool valid_image(const nebula_image_t *image)
{
    nebula_u32 i;
    if (!image) return NEBULA_FALSE;
    for (i = 0u; i < UI_IMAGE_MAX; ++i)
        if (&g_images[i] == image && g_images[i].active)
            return NEBULA_TRUE;
    return NEBULA_FALSE;
}

static nebula_bool copy_path(char *out, const char *path)
{
    nebula_u32 i = 0u;
    if (!path || !path[0]) return NEBULA_FALSE;
    while (path[i] && i + 1u < UI_IMAGE_SOURCE_MAX) {
        out[i] = path[i];
        ++i;
    }
    if (path[i]) return NEBULA_FALSE;
    out[i] = '\0';
    return NEBULA_TRUE;
}

nebula_image_t *ui_image_create(nebula_window_t *window, const char *source,
                                nebula_i32 x, nebula_i32 y,
                                nebula_u32 width, nebula_u32 height)
{
    window_info_t info;
    nebula_u32 i;
    image_t decoded = {0u, 0u, 0};
    char path[UI_IMAGE_SOURCE_MAX];
    if (!window || !width || !height || !copy_path(path, source) ||
        !window_get_info(window, &info) || width > info.width ||
        height > info.height || image_load(path, &decoded) != IMAGE_OK)
        return 0;
    for (i = 0u; i < UI_IMAGE_MAX; ++i)
        if (!g_images[i].active) break;
    if (i == UI_IMAGE_MAX) {
        image_free(&decoded);
        return 0;
    }
    g_images[i].window = window;
    g_images[i].x = x; g_images[i].y = y;
    g_images[i].width = width; g_images[i].height = height;
    g_images[i].active = 1;
    g_images[i].visible = NEBULA_TRUE;
    g_images[i].scale_mode = NEBULA_IMAGE_STRETCH;
    g_images[i].decoded = decoded;
    copy_path(g_images[i].source, path);
    return &g_images[i];
}

void ui_image_destroy(nebula_image_t *image)
{
    if (!valid_image(image)) return;
    image_free(&image->decoded);
    image->active = 0;
    image->window = 0;
    image->source[0] = '\0';
}

nebula_bool ui_image_set_source(nebula_image_t *image, const char *source)
{
    image_t decoded = {0u, 0u, 0};
    char path[UI_IMAGE_SOURCE_MAX];
    if (!valid_image(image) || !copy_path(path, source) ||
        image_load(path, &decoded) != IMAGE_OK)
        return NEBULA_FALSE;
    image_free(&image->decoded);
    image->decoded = decoded;
    copy_path(image->source, path);
    return NEBULA_TRUE;
}

nebula_bool ui_image_set_position(nebula_image_t *image,
                                  nebula_i32 x, nebula_i32 y)
{
    if (!valid_image(image)) return NEBULA_FALSE;
    image->x = x; image->y = y;
    return NEBULA_TRUE;
}

nebula_bool ui_image_set_size(nebula_image_t *image,
                              nebula_u32 width, nebula_u32 height)
{
    if (!valid_image(image) || !width || !height) return NEBULA_FALSE;
    image->width = width; image->height = height;
    return NEBULA_TRUE;
}

nebula_bool ui_image_set_scale_mode(nebula_image_t *image,
                                    nebula_image_scale_t mode)
{
    if (!valid_image(image) || mode < NEBULA_IMAGE_STRETCH ||
        mode > NEBULA_IMAGE_FILL) return NEBULA_FALSE;
    image->scale_mode = mode;
    return NEBULA_TRUE;
}

nebula_bool ui_image_set_visible(nebula_image_t *image, nebula_bool visible)
{
    if (!valid_image(image)) return NEBULA_FALSE;
    image->visible = visible ? NEBULA_TRUE : NEBULA_FALSE;
    return NEBULA_TRUE;
}

static nebula_u32 blend_black(nebula_u8 channel, nebula_u8 alpha)
{
    return ((nebula_u32)channel * alpha + 127u) / 255u;
}

void ui_image_draw(nebula_image_t *image)
{
    window_info_t info;
    nebula_u32 out_w, out_h, offset_x = 0u, offset_y = 0u;
    nebula_u32 crop_x = 0u, crop_y = 0u, crop_w, crop_h, dx, dy;
    nebula_i32 left, top;
    if (!valid_image(image) || !image->visible || !image->decoded.rgba ||
        !window_get_info(image->window, &info)) return;
    out_w = image->width; out_h = image->height;
    crop_w = image->decoded.w; crop_h = image->decoded.h;
    if (image->scale_mode == NEBULA_IMAGE_FIT) {
        if ((unsigned long long)out_w * crop_h <=
            (unsigned long long)out_h * crop_w) {
            out_h = (nebula_u32)((unsigned long long)crop_h * out_w / crop_w);
            offset_y = (image->height - out_h) / 2u;
        } else {
            out_w = (nebula_u32)((unsigned long long)crop_w * out_h / crop_h);
            offset_x = (image->width - out_w) / 2u;
        }
        if (!out_w) out_w = 1u;
        if (!out_h) out_h = 1u;
    } else if (image->scale_mode == NEBULA_IMAGE_FILL) {
        if ((unsigned long long)image->decoded.w * image->height >
            (unsigned long long)image->decoded.h * image->width) {
            crop_w = (nebula_u32)((unsigned long long)image->decoded.h * image->width /
                                  image->height);
            crop_x = (image->decoded.w - crop_w) / 2u;
        } else {
            crop_h = (nebula_u32)((unsigned long long)image->decoded.w * image->height /
                                  image->width);
            crop_y = (image->decoded.h - crop_h) / 2u;
        }
    }
    left = (nebula_i32)info.x + image->x;
    top = (nebula_i32)info.y + image->y;
    for (dy = 0u; dy < out_h; ++dy) {
        nebula_u32 sy = crop_y + (nebula_u32)((unsigned long long)dy * crop_h / out_h);
        for (dx = 0u; dx < out_w; ++dx) {
            nebula_u32 sx = crop_x + (nebula_u32)((unsigned long long)dx * crop_w / out_w);
            const nebula_u8 *pixel = image->decoded.rgba +
                ((unsigned long long)sy * image->decoded.w + sx) * 4u;
            nebula_color_t color = {
                (nebula_u8)blend_black(pixel[0], pixel[3]),
                (nebula_u8)blend_black(pixel[1], pixel[3]),
                (nebula_u8)blend_black(pixel[2], pixel[3]), 255u
            };
            screen_draw_pixel(left + (nebula_i32)offset_x + (nebula_i32)dx,
                              top + (nebula_i32)offset_y + (nebula_i32)dy,
                              color);
        }
    }
}

int ui_image_internal_info(void *element, nebula_window_t **window,
                           nebula_i32 *x, nebula_i32 *y)
{
    struct nebula_image *image = (struct nebula_image *)element;
    if (!valid_image(image)) return 0;
    if (window) *window = image->window;
    if (x) *x = image->x;
    if (y) *y = image->y;
    return 1;
}

void ui_image_internal_move(void *element, nebula_i32 x, nebula_i32 y)
{
    struct nebula_image *image = (struct nebula_image *)element;
    if (valid_image(image)) { image->x = x; image->y = y; }
}

void ui_image_draw_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_IMAGE_MAX; ++i)
        if (g_images[i].active && g_images[i].window == window)
            ui_image_draw(&g_images[i]);
}

void ui_image_release_window(nebula_window_t *window)
{
    nebula_u32 i;
    for (i = 0u; i < UI_IMAGE_MAX; ++i)
        if (g_images[i].active && g_images[i].window == window)
            ui_image_destroy(&g_images[i]);
}
