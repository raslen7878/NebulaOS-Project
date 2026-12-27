/* The user's choices, kept in /etc/nebula/settings.cfg. */
#ifndef NEBULA_SETTINGS_H
#define NEBULA_SETTINGS_H

#include "types.h"

typedef struct {
    int clarity;        /* windows: 0 glass, 1 dimmed, 2 solid */
    int animations;     /* window and menu animations */
    int popups;         /* show a pop-up for a new notification */
    int popup_secs;     /* 3, 5 or 10 */
    int hour12;         /* 12-hour clock */
    int volume;         /* 0..100 */
    int muted;
    int show_clock, show_stats, show_card;      /* desktop widgets */
    int show_icons, show_logo;
    int dock_zoom;
} settings_t;

extern settings_t g_settings;

void settings_load(void);
void settings_reset(void);
void settings_save(void);
/* 1..12 in 12-hour mode, the hour as it is otherwise */
int settings_hour(int hour);
/* what the sound card should play at: 0 when muted */
int settings_volume(void);

#endif
