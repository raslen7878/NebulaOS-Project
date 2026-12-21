# NebulaOS SDK snapshot

This directory is an isolated copy of the current application-facing headers
and the file-service adapter. The project root and its build files are not
changed by this SDK snapshot.

New code can include the single entry header:

```c
#include "NebulaAPI.h"
```

The API groups are:

- **Application descriptor:** `nebula_application_t` and
  `NEBULA_APPLICATION(...)` describe start, event, draw, and stop callbacks.
- **Files:** `app_file_open/read/save/create/list/stat/join` and the asynchronous
  `app_file_choose` picker.
- **Drawing:** framebuffer dimensions, colors, pixels, rectangles, text, and
  cursor functions.
- **Input:** nonblocking keyboard reads and mouse state/click functions.
- **Windows:** current window manager operations for focus, geometry, minimize,
  maximize, drag, resize, and taskbar navigation.
- **Built-in app manager:** query and launch the apps already registered in the
  OS image.

## Example

`examples/hello.c` shows the app descriptor and drawing calls. Compile an app
with `-I NebulaSDK -I NebulaSDK/include` so the copied declarations are found.

## Current integration boundary

The app descriptor is an ABI shape for a host, not a dynamic plugin loader.
NebulaOS currently links applications into its kernel image at build time.
The existing desktop renderer and keyboard dispatcher know the built-in Files,
Terminal, Notes, and Image Viewer paths; they do not yet create and dispatch a
custom window from `nebula_application_t`. A new app can use the current low
level file, framebuffer, input, and window manager symbols when it is linked
into the OS. Adding a general app host will require a later change to the core
build and desktop event/render dispatch.

The copied headers and `src/app_files.c` are snapshots. Update this SDK copy
when the corresponding OS interfaces change; the current task intentionally
leaves all original project files untouched.

## Try the hello ISO

The copied build tree is under `os-copy/`. Build an isolated ISO with:

```sh
make -C NebulaSDK/os-copy iso
```

The output is `NebulaSDK/NebulaOS-hello.iso`. Run it in QEMU with:

```sh
qemu-system-i386 -cdrom NebulaSDK/NebulaOS-hello.iso -boot order=d -m 512M -vga std
```

This test image boots the copied OS, calls the hello app's start and draw
callbacks, then halts with the sample visible. It demonstrates the app's
framebuffer API in a real boot image; it does not yet exercise generic desktop
window creation or event dispatch.
