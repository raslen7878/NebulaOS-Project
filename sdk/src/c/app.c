#include "../../include/nebula/app.h"

static ui_app_t g_apps[UI_APP_MAX];
static int g_count, g_started;

/* set by the linker around the "nebula_apps" section */
extern void (*const __start_nebula_apps[])(void) __attribute__((weak));
extern void (*const __stop_nebula_apps[])(void) __attribute__((weak));

nebula_bool ui_app_register(const char *name, void (*open)(void),
                            nebula_bool in_menu, nebula_bool in_search)
{
    int length = 0, i, k;

    if (!name || !open || g_count >= UI_APP_MAX)
        return NEBULA_FALSE;
    while (name[length] && length <= UI_APP_NAME_MAX)
        ++length;
    if (!length || length > UI_APP_NAME_MAX)
        return NEBULA_FALSE;
    for (i = 0; i < g_count; ++i) {
        for (k = 0; name[k] && g_apps[i].name[k] == name[k]; ++k)
            ;
        if (!name[k] && !g_apps[i].name[k])
            return NEBULA_FALSE;
    }
    g_apps[g_count].name = name;          /* use a string literal */
    g_apps[g_count].open = open;
    g_apps[g_count].in_menu = in_menu;
    g_apps[g_count].in_search = in_search;
    ++g_count;
    return NEBULA_TRUE;
}

static void start(void)
{
    void (*const *entry)(void);
    if (g_started)
        return;
    g_started = 1;
    for (entry = __start_nebula_apps; entry < __stop_nebula_apps; ++entry)
        (*entry)();
}

int ui_app_count(void)
{
    start();
    return g_count;
}

const ui_app_t *ui_app_get(int index)
{
    start();
    return index >= 0 && index < g_count ? &g_apps[index] : 0;
}
