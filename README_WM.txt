NebulaOS window manager v7: resize from every edge + Alt+Tab switcher strip.
Merged onto the files you sent on 16 Dec (desktop.c with thumbnails/emblems,
framebuffer.c, window_manager.c). Replace these 7 files, nothing else:

  core/desktop.c         your desktop.c + all-edge resize + Alt+Tab strip
  core/window_manager.c
  include/window_manager.h
  drivers/framebuffer.c  your framebuffer.c + the new "/" resize cursor
  include/framebuffer.h  (one new line: FRAMEBUFFER_CURSOR_RESIZE_DIAG2)
  drivers/keyboard.c     your keyboard.c + kbd_alt_down() / kbd_set_usb_alt()
  include/keyboard.h

ONE MANUAL EDIT in drivers/xhci.c (needed for the strip with a USB keyboard;
without it the strip opens and closes at once, like the old instant switch):

  1. next to the existing prototype   void kbd_inject_char(char c);
     add:                             void kbd_set_usb_alt(int down);

  2. in keyboard_report(), right after the local declarations
     (static int caps; uint32_t i, j;) and before the  for (i = 2u; ...)  loop:

         kbd_set_usb_alt((r[0] & 0x44u) != 0u);   /* LAlt 0x04, RAlt 0x40 */

tests/ is a host-side test (not part of the kernel build).
