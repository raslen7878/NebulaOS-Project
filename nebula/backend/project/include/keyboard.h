/*
 *  NebulaOS Keyboard Header
 */

#ifndef NEBULA_BACKEND_BACKEND_KEYBOARD_H
#define NEBULA_BACKEND_BACKEND_KEYBOARD_H

#include "types.h"

/* Codes the keyboard sends for window switching (not used by any other key:
 * Ctrl+letters are 0x01..0x1A, Esc is 0x1B). */
#define KBD_KEY_ALT_TAB        0x1C
#define KBD_KEY_ALT_SHIFT_TAB  0x1D

/* 1 while an Alt key is held (PS/2 here, USB through kbd_set_usb_alt) */
int kbd_alt_down(void);
/* the USB keyboard driver reports its Alt state with every report */
void kbd_set_usb_alt(int down);

/* تهيئة لوحة المفاتيح */
int kbd_init(void);

/* معالجة scan code */
int kbd_handle_scancode(uint8_t scancode);

/* IRQ1 Handler */
void keyboard_irq_handler(void *ignored);

/* قراءة حرف مترجم من buffer */
int kbd_getchar_nonblock(char *out_char);
int kbd_key_is_pressed(uint8_t scancode, int is_extended);

#endif /* NEBULA_BACKEND_BACKEND_KEYBOARD_H */
