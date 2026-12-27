#include <stddef.h>
#include "../include/settings.h"
#include "../include/fs.h"

#define SETTINGS_FILE "/etc/nebula/settings.cfg"

settings_t g_settings = { 0, 1, 1, 5, 0, 70, 0 };

/* one digit group per setting, in the order of the struct: "0 1 1 5 0 70 0".
 * The sound ones came later: a file without them keeps their defaults. */
void settings_load(void)
{
    char buf[40];
    int v[7], fd, n, i = 0, k;

    fd = fs_open(SETTINGS_FILE);
    if (fd < 1)
        return;
    n = fs_read(fd, buf, (int)sizeof(buf) - 1);
    (void)fs_close(fd);
    if (n <= 0)
        return;
    buf[n] = '\0';
    for (k = 0; k < 7; ++k) {
        while (buf[i] == ' ')
            ++i;
        if (k == 5 && (buf[i] < '0' || buf[i] > '9')) {
            v[5] = 70;                  /* an older file */
            v[6] = 0;
            break;
        }
        if (buf[i] < '0' || buf[i] > '9')
            return;                     /* damaged: keep the defaults */
        for (v[k] = 0; buf[i] >= '0' && buf[i] <= '9' && v[k] <= 100; ++i)
            v[k] = v[k] * 10 + (buf[i] - '0');
    }
    g_settings.clarity = v[0] <= 2 ? v[0] : 0;
    g_settings.animations = v[1] != 0;
    g_settings.popups = v[2] != 0;
    g_settings.popup_secs = v[3] == 3 || v[3] == 10 ? v[3] : 5;
    g_settings.hour12 = v[4] != 0;
    g_settings.volume = v[5] <= 100 ? v[5] : 70;
    g_settings.muted = v[6] != 0;
}

void settings_save(void)
{
    const int v[7] = { g_settings.clarity, g_settings.animations,
                       g_settings.popups, g_settings.popup_secs,
                       g_settings.hour12,
                       g_settings.volume, g_settings.muted };
    char buf[40];
    int n = 0, k;

    for (k = 0; k < 7; ++k) {
        if (v[k] >= 100)
            buf[n++] = (char)('0' + v[k] / 100);
        if (v[k] >= 10)
            buf[n++] = (char)('0' + v[k] / 10 % 10);
        buf[n++] = (char)('0' + v[k] % 10);
        buf[n++] = k < 6 ? ' ' : '\n';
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
