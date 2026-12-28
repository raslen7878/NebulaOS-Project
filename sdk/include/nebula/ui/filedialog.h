#ifndef SDK_NEBULA_UI_FILEDIALOG_H
#define SDK_NEBULA_UI_FILEDIALOG_H

/* Open / save file dialogs. They do not block: done(path, userdata) is called
 * with the chosen full path. Closing with X or Esc calls nothing. One file
 * dialog at a time (a new one replaces the callback of the old one).
 * Both return 0 if the window could not be created. */
typedef void (*ui_file_callback_t)(const char *path, void *userdata);

int ui_dialog_open_file(const char *folder, ui_file_callback_t done,
                        void *userdata);
int ui_dialog_save_file(const char *folder, const char *name,
                        ui_file_callback_t done, void *userdata);

#endif
