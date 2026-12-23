#include "ulib.h"
PROG({
    puts_("about to write to address 0 ...\n");
    *(volatile int *)0 = 1;
    puts_("not reached\n");
})
