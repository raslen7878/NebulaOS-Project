#ifndef NEBULA_API_H
#define NEBULA_API_H

/* NebulaOS application API snapshot. Include this file from new applications.
 * The declarations mirror the OS interfaces copied into NebulaSDK/include. */
#include "include/types.h"
#include "include/fs.h"
#include "include/app_files.h"
#include "include/framebuffer.h"
#include "include/window_manager.h"
#include "include/keyboard.h"
#include "include/mouse.h"
#include "include/app_manager.h"

#define NEBULA_API_VERSION 1u
#define NEBULA_APP_NAME_MAX 32u
#define NEBULA_APP_VERSION_MAX 16u

typedef enum {
    NEBULA_EVENT_NONE = 0,
    NEBULA_EVENT_KEY,
    NEBULA_EVENT_MOUSE_MOVE,
    NEBULA_EVENT_MOUSE_LEFT,
    NEBULA_EVENT_MOUSE_RIGHT,
    NEBULA_EVENT_TICK,
    NEBULA_EVENT_CLOSE
} nebula_event_type_t;

typedef struct {
    nebula_event_type_t type;
    uint32_t tick;
    int x;
    int y;
    char key;
} nebula_event_t;

/* A descriptor that a future app host can register and dispatch. Existing OS
 * builds still require the app object to be linked into the kernel image. */
typedef struct {
    uint32_t api_version;
    const char *name;
    const char *version;
    const char *description;
    int (*start)(void);
    void (*event)(const nebula_event_t *event);
    void (*draw)(void);
    void (*stop)(void);
} nebula_application_t;

#define NEBULA_APPLICATION(symbol, app_name, app_version, app_description, \
                           start_fn, event_fn, draw_fn, stop_fn) \
    const nebula_application_t symbol = { \
        NEBULA_API_VERSION, app_name, app_version, app_description, \
        start_fn, event_fn, draw_fn, stop_fn \
    }

#endif
