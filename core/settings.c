#include <stddef.h>
#include "../include/settings.h"
#include "../include/fs.h"

#define SETTINGS_FILE "/etc/nebula/settings.cfg"
#define SETTINGS_FIELDS 17

#define DEFAULTS { 0, 1, 1, 5, 0, 70, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0 }

settings_t g_settings = DEFAULTS;

/* The file is one number per field, in this order.  New fields go at the end:
 * an older, shorter file leaves them at their defaults. */
static int *field(int i)
{
    int *const list[SETTINGS_FIELDS] = {
        &g_settings.clarity, &g_settings.animations, &g_settings.popups,
        &g_settings.popup_secs, &g_settings.hour12, &g_settings.volume,
        &g_settings.muted, &g_settings.show_clock, &g_settings.show_stats,
        &g_settings.show_card, &g_settings.show_icons, &g_settings.show_logo,
        &g_settings.dock_zoom, &g_settings.shot_ask, &g_settings.shot_mode,
        &g_settings.shot_delay, &g_settings.shot_pointer
    };
    return list[i];
}

void settings_reset(void)
{
    const settings_t defaults = DEFAULTS;
    g_settings = defaults;
}

void settings_load(void)
{
    char buf[64];
    int fd, n, i = 0, k, v;

    fd = fs_open(SETTINGS_FILE);
    if (fd < 1)
        return;
    n = fs_read(fd, buf, (int)sizeof(buf) - 1);
    (void)fs_close(fd);
    if (n <= 0)
        return;
    buf[n] = '\0';
    for (k = 0; k < SETTINGS_FIELDS; ++k) {
        while (buf[i] == ' ')
            ++i;
        if (buf[i] < '0' || buf[i] > '9')
            break;
        for (v = 0; buf[i] >= '0' && buf[i] <= '9' && v <= 100; ++i)
            v = v * 10 + (buf[i] - '0');
        *field(k) = v;
    }
    if (g_settings.clarity > 2)
        g_settings.clarity = 0;
    if (g_settings.popup_secs != 3 && g_settings.popup_secs != 10)
        g_settings.popup_secs = 5;
    if (g_settings.volume > 100)
        g_settings.volume = 70;
    if (g_settings.shot_mode > 2)
        g_settings.shot_mode = 0;
    if (g_settings.shot_delay > 2)
        g_settings.shot_delay = 0;
}

void settings_save(void)
{
    char buf[64];
    int n = 0, k;

    for (k = 0; k < SETTINGS_FIELDS; ++k) {
        int v = *field(k);
        if (v >= 100)
            buf[n++] = (char)('0' + v / 100);
        if (v >= 10)
            buf[n++] = (char)('0' + v / 10 % 10);
        buf[n++] = (char)('0' + v % 10);
        buf[n++] = k < SETTINGS_FIELDS - 1 ? ' ' : '\n';
    }
    (void)fs_mkdir("/etc");
    (void)fs_mkdir("/etc/nebula");
    (void)fs_write_data(SETTINGS_FILE, buf, n);
}

int settings_volume(void)
{
    return g_settings.muted ? 0 : g_settings.volume;
}

int settings_hour(int hour)
{
    if (!g_settings.hour12)
        return hour;
    return hour % 12 ? hour % 12 : 12;
}
