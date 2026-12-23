#include "ulib.h"
PROG({
    puts_("trying to read kernel memory at 0x100000 ...\n");
    puts_("first byte: "); putnum(*(volatile unsigned char *)0x100000); puts_("\n");
    puts_("not reached\n");
})
