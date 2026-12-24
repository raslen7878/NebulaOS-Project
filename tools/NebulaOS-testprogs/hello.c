#include "ulib.h"
PROG({
    puts_("Hello from NebulaOS user mode!\n");
    puts_("I am process "); putnum(getpid_()); puts_(", running in ring 3.\n");
})
