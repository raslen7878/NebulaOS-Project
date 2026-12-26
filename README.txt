sec3 = ONE file: core/shell.c

It is the clean shell.c (no temporary [perf] output) but it KEEPS your own changes from the repo:
  #include "../include/sysstat.h"   and   sysstat_idle() instead of hlt in the shell loop.
(The shell.c inside NebulaOS-sec2.zip dropped them by mistake: replace it with this one.)

  cp NebulaOS-sec3/core/shell.c core/shell.c  &&  make
