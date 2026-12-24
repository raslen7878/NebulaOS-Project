#include "ulib.h"
PROG({
    int i;
    for (i = 1; i <= 5; i++) { puts_("count "); putnum(i); puts_("\n"); delay(); }
    puts_("done\n");
})
