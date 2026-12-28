#include "../include/notify.h"

static notification_t g_list[NOTIFY_MAX];       /* newest first */
static uint32_t g_count, g_serial, g_unread;

static void copy_text(char *out, const char *in, uint32_t size)
{
    uint32_t i = 0u;
    for (; in && in[i] && i + 1u < size; ++i)
        out[i] = in[i];
    out[i] = '\0';
}

void notify_push(const char *icon, const char *title, const char *body,
                 int hour, int minute)
{
    uint32_t i;
    for (i = NOTIFY_MAX - 1u; i > 0u; --i)
        g_list[i] = g_list[i - 1u];
    copy_text(g_list[0].title, title, sizeof(g_list[0].title));
    copy_text(g_list[0].body, body, sizeof(g_list[0].body));
    g_list[0].icon = icon;
    g_list[0].hour = (uint8_t)hour;
    g_list[0].minute = (uint8_t)minute;
    if (g_count < NOTIFY_MAX)
        ++g_count;
    if (g_unread < NOTIFY_MAX)
        ++g_unread;
    ++g_serial;
}

uint32_t notify_count(void) { return g_count; }

const notification_t *notify_get(uint32_t index)
{
    return index < g_count ? &g_list[index] : NULL;
}

void notify_clear(void)
{
    g_count = 0u;
    g_unread = 0u;
    ++g_serial;
}

uint32_t notify_serial(void) { return g_serial; }
uint32_t notify_unread(void) { return g_unread; }
void notify_mark_read(void) { g_unread = 0u; }
