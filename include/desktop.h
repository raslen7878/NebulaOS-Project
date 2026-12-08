/*
 * NebulaOS Desktop UI
 *
 * Simple text-mode desktop shell for early testing and UI validation.
 */

#ifndef NEBULA_DESKTOP_H
#define NEBULA_DESKTOP_H

#include "types.h"

void desktop_draw_background(void);
void desktop_draw_status_bar(const char *message);
void desktop_draw_center_banner(const char *message);
void desktop_draw_window(int top, int left, int bottom, int right, const char *title);
void desktop_draw_calculator_window(void);
void desktop_draw_file_explorer_window(void);
void desktop_draw_system_window(void);
void desktop_draw_usb_mouse_window(void);
void desktop_render(const char *message);
void desktop_gui_poll(void);
int desktop_gui_wants_keyboard(void);
void desktop_gui_handle_key(char key);
int desktop_open_file_manager_at(const char *path);

#endif /* NEBULA_DESKTOP_H */
