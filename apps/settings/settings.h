#ifndef SETTINGS_APP_H
#define SETTINGS_APP_H

#include "../../include/types.h"

#define SETTINGS_W 760
#define SETTINGS_H 520

typedef struct {
    void (*fill)(int x, int y, int w, int h, int radius, unsigned rgb, int alpha);
    void (*text)(int x, int y, int max_w, const char *s, unsigned rgb, int bold);
    int  (*width)(const char *s, int bold);
    void (*icon)(const char *name, int x, int y, int w, int h);
} settings_gfx_t;

/* what the pages show but the app does not own */
typedef struct {
    const char *user, *time, *date;
    int cpu, ram, disk;                 /* percent, -1 = not known yet */
    int disk_in_ram;
    int screen_w, screen_h;
    int notifications;                  /* how many are listed */
    /* network page */
    const char *net_card, *net_mac, *net_cable, *wifi;
    int sound_card;                     /* one was found */
} settings_info_t;

enum { SETTINGS_HOME, SETTINGS_LOOK, SETTINGS_DESK, SETTINGS_NOTIFY,
       SETTINGS_TIME, SETTINGS_SOUND, SETTINGS_NETWORK, SETTINGS_SHOT,
       SETTINGS_SYSTEM, SETTINGS_PAGES };

/* what a click asks the desktop to do */
typedef enum {
    SETTINGS_NONE = 0,          /* nothing there */
    SETTINGS_REDRAW,            /* another page */
    SETTINGS_CHANGED,           /* g_settings changed: save and repaint all */
    SETTINGS_PICK_WALLPAPER,
    SETTINGS_DEFAULT_WALLPAPER,
    SETTINGS_CLEAR_NOTIFY,
    SETTINGS_OPEN_CLOCK,
    SETTINGS_VOLUME,            /* volume or mute changed */
    SETTINGS_TEST_SOUND,
    SETTINGS_RESET
} settings_action_t;

/* The window was just opened: nothing is animating. */
void settings_app_reset(int page, uint32_t now);
/* Moves the animations on and notes what is under the pointer (cx, cy are
 * relative to the window, -1 when it is elsewhere).  Non-zero: repaint. */
int settings_app_tick(int page, int cx, int cy, uint32_t now, int animate);

void settings_app_draw(int page, const settings_info_t *info,
                       const settings_gfx_t *g, int x, int y);
/* cx, cy are relative to the window */
settings_action_t settings_app_click(int *page, int cx, int cy);

#endif
