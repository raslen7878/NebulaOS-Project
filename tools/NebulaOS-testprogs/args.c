#include "ulib.h"
PROG({
    u32 argc = sp[0]; char **argv = (char **)(sp + 1); char **envp = argv + argc + 1; u32 i;
    puts_("argc = "); putnum((int)argc); puts_("\n");
    for (i = 0; i < argc; i++) { puts_("argv["); putnum((int)i); puts_("] = "); puts_(argv[i]); puts_("\n"); }
    for (i = 0; envp[i]; i++) { puts_("env: "); puts_(envp[i]); puts_("\n"); }
})
