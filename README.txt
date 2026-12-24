Terminal: repaint only the input line when you type (2 strips instead of 26)

From the NebulaOS folder:
    cp NebulaOS-termdirty/apps/terminal/terminal.c apps/terminal/terminal.c
    patch -p1 < NebulaOS-termdirty/desktop-dirty.patch
    make

Needs the earlier desktop-redraw.patch (NebulaOS-redraw) already applied - it is.
terminal.c here contains the NebulaOS-termfast changes too, so it replaces that one.
