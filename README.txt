NebulaOS step 6b: programs started from the GUI terminal run in the background

Needs step 6 (NebulaOS-step6.zip) and NebulaOS-shell-run.zip / NebulaOS-terminal-fix.zip
installed; this zip contains newer versions of shell.c and terminal.c that include them.

Install (from the NebulaOS folder, without sudo):
  cp -r <zip>/core <zip>/sys <zip>/include <zip>/apps .
  bash <zip>/apply_step6b_makefile.sh
  make clean && make          (headers changed)

How it works:
  - A program started from the GUI terminal writes fd 1/2 into a 4 KB ring (include/user_console.h).
  - terminal_app_tick() drains the ring every frame and watches the process, so the desktop keeps running.
  - Ctrl+C stops the program; closing the terminal (Esc / exit) stops it too.
  - Serial console and `cmd > file` still wait for the program (blocking, like before).
