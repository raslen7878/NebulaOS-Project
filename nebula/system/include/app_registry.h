#ifndef NEBULA_APP_REGISTRY_H
#define NEBULA_APP_REGISTRY_H

#include "../../include/nebula/types.h"
#include "../../include/nebula/screen.h"
#include "../../include/nebula/color.h"
#include "../../include/nebula/window.h"

/* Window types of registry apps: APP_WINDOW_BASE + index in the table.
 * High enough not to collide with window_create(), which counts from 3. */
#define APP_WINDOW_BASE 0x1000u

typedef struct {
    const char *title;
    const char *icon;                 /* assets/icons/apps/<icon>.bmp */
    unsigned width, height;           /* initial window size */
    /* x, y, w, h: the area under the title bar, in screen coordinates */
    void (*draw)(int x, int y, unsigned w, unsigned h);
    void (*click)(int x, int y);      /* relative to that area; may be NULL */
    void (*key)(char key);            /* may be NULL */
} desktop_app_t;

extern const desktop_app_t *const g_desktop_apps[];
extern const unsigned g_desktop_app_count;

#endif
