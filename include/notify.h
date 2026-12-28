/* Desktop notifications: the history since boot, and the pop-up for the latest. */
#ifndef NEBULA_NOTIFY_H
#define NEBULA_NOTIFY_H

#include <stddef.h>
#include "types.h"

#define NOTIFY_MAX  50u                 /* kept in the history */
#define NOTIFY_CARD 3u                  /* shown on the desktop card */

typedef struct {
    char title[24];
    char body[48];
    const char *icon;                   /* an icon_draw_named() name */
    uint8_t hour, minute;
} notification_t;

/* `icon` must be a string that stays valid (a literal). */
void notify_push(const char *icon, const char *title, const char *body,
                 int hour, int minute);
uint32_t notify_count(void);
/* 0 is the newest. NULL past the end. */
const notification_t *notify_get(uint32_t index);
void notify_clear(void);
/* Bumped by every push, so the desktop knows when to repaint. */
uint32_t notify_serial(void);
/* Pushed since the list was last looked at. */
uint32_t notify_unread(void);
void notify_mark_read(void);

#endif
