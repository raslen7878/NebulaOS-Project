#ifndef SDK_NEBULA_APP_H
#define SDK_NEBULA_APP_H

#include "types.h"

#define UI_APP_MAX 16
#define UI_APP_NAME_MAX 15          /* characters */

/* Add an app to the desktop. open() is called each time it is launched.
 *   in_menu   show it in the start menu (All Apps, Favorites)
 *   in_search show it in search (Ctrl+K and the start menu's search box)
 * Returns false for a missing, too long or duplicate name, or a full list. */
nebula_bool ui_app_register(const char *name, void (*open)(void),
                            nebula_bool in_menu, nebula_bool in_search);

/* Put this in the app's file; fn() runs once, before the menu is first used:
 *   static void my_register(void) { ui_app_register("Mine", my_open, ...); }
 *   NB_APP(my_register);                                                   */
#define NB_APP(fn) \
    static void (*const nb_app_entry_##fn)(void) \
        __attribute__((used, section("nebula_apps"))) = fn

/* for the desktop */
typedef struct {
    const char *name;
    void (*open)(void);
    nebula_bool in_menu, in_search;
} ui_app_t;
int ui_app_count(void);
const ui_app_t *ui_app_get(int index);

#endif
