#include "ulib.h"
PROG({
    int i;
    for (i = 1; ; i++) { puts_("tick "); putnum(i); puts_("  (Ctrl+C to stop)\n"); delay(); }
})
