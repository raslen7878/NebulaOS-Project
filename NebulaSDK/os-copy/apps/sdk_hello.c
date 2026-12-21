#include "../NebulaAPI.h"

static uint32_t g_ticks;

static int hello_start(void)
{
    g_ticks = 0;
    mouse_set_visible(false);
    return 0;
}

static void hello_event(const nebula_event_t *event)
{
    if (event && event->type == NEBULA_EVENT_TICK)
        ++g_ticks;
}

static void hello_draw(void)
{
    uint32_t sw = framebuffer_get_width();
    uint32_t sh = framebuffer_get_height();
    uint32_t x = sw > 440u ? (sw - 440u) / 2u : 8u;
    uint32_t y = sh > 170u ? (sh - 170u) / 2u : 8u;
    uint32_t fg = framebuffer_rgb(220, 210, 255);
    uint32_t accent = framebuffer_rgb(32, 205, 240);

    framebuffer_clear(framebuffer_rgb(8, 8, 16));
    framebuffer_fill_rect(x, y, 440u, 170u, accent);
    framebuffer_fill_rect(x + 2u, y + 2u, 436u, 166u,
                          framebuffer_rgb(21, 14, 38));
    framebuffer_draw_text(x + 85u, y + 52u, "HELLO NEBULA OS", 3u, fg);
    framebuffer_draw_text(x + 160u, y + 111u, "API DEMO", 2u,
                          framebuffer_rgb(65, 220, 245));
}

static void hello_stop(void)
{
    g_ticks = 0;
}

NEBULA_APPLICATION(nebula_hello_app,
                   "hello", "0.1", "Minimal NebulaOS SDK example",
                   hello_start, hello_event, hello_draw, hello_stop);

#ifdef NEBULA_SDK_DEMO_BOOT
/* Test ISO entry: run this SDK sample after desktop initialization. */
void nebula_sdk_demo_run(void)
{
    if (hello_start() == 0)
        hello_draw();
    for (;;)
        __asm__ volatile("hlt");
}
#endif
