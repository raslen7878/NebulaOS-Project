#ifndef SDK_NEBULA_NOTIFY_H
#define SDK_NEBULA_NOTIFY_H

/* Desktop notification. The text is copied: title up to 23 characters,
 * message up to 47; longer text is cut. */
void ui_notify(const char *title, const char *message);

#endif
