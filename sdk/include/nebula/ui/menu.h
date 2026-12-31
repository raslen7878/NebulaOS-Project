#ifndef SDK_NEBULA_UI_MENU_H
#define SDK_NEBULA_UI_MENU_H

#include "../window.h"

#define UI_MENU_ITEMS   10          /* items of 15 characters or so */
#define UI_MENUBAR_MENUS 5
#define UI_MENUBAR_H    26          /* the bar sits at y = 40 .. 66 */

/* In any menu the item "-" is a separator line. Menus stay inside their
 * window. Keyboard: Up/Down, Enter, Esc, and Left/Right between bar menus.
 * Item arrays must stay valid while used (string literals). */

typedef struct {
    const char *title;              /* shown in the bar */
    const char *const *items;
    int count;
} ui_menu_t;

/* Popup menu; x, y from the window's top left (a mouse event position works).
 * One popup is open at a time. */
void ui_menu_popup(nebula_window_t *window, int x, int y,
                   const char *const *items, int count,
                   void (*selected)(int index, void *userdata), void *userdata);

/* A File / Edit / Help bar under the title bar; one per window. Put your own
 * widgets at y >= 70. Returns false if no bar is free. */
nebula_bool ui_menubar_create(nebula_window_t *window, const ui_menu_t *menus,
                              int count,
                              void (*selected)(int menu, int item, void *userdata),
                              void *userdata);

/* for the window code; click and key return 1 if the menu took the event */
void ui_menu_draw_window(nebula_window_t *window);
int  ui_menu_click_window(nebula_window_t *window, int x, int y);
int  ui_menu_key_window(nebula_window_t *window, char key);
void ui_menu_release_window(nebula_window_t *window);

#endif
