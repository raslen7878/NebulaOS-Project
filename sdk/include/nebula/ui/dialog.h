#ifndef SDK_NEBULA_UI_DIALOG_H
#define SDK_NEBULA_UI_DIALOG_H

/* Dialogs do not block: the answer arrives in the callback.
 * Closing the dialog with X or Esc calls nothing. One line of text. */
int ui_dialog_message(const char *title, const char *text);
int ui_dialog_confirm(const char *title, const char *text,
                      void (*answer)(int yes, void *userdata), void *userdata);

#endif
