#include "app_registry.h"

/* New app: write apps/registry/<name>.c, then add it in the two places below. */
extern const desktop_app_t hello_app;

const desktop_app_t *const g_desktop_apps[] = {
    &hello_app,
};

const unsigned g_desktop_app_count =
    sizeof(g_desktop_apps) / sizeof(g_desktop_apps[0]);
