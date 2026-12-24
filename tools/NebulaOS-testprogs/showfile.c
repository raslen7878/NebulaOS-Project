#include "ulib.h"
PROG({
    u32 argc = sp[0]; char **argv = (char **)(sp + 1); char b[128]; int fd, n;
    if (argc < 2) { puts_("usage: showfile /absolute/path\n"); exit_(1); }
    fd = open_(argv[1], 0);
    if (fd < 0) { puts_("cannot open "); puts_(argv[1]); puts_("\n"); exit_(2); }
    while ((n = read_(fd, b, sizeof(b))) > 0) write_(b, n);
    close_(fd);
})
