# NebulaOS SDK (phase 1)

Include `nebula.h`. Apps are built into the OS and are event driven:
create a window and widgets, then react in callbacks. Do not loop on
`event_wait()` from an app: it would freeze the desktop.
Widget positions are measured from the top left of the window (title bar is 40 px).

See `examples/hello.c`. Open it from the start menu or search: "SDK Demo".
