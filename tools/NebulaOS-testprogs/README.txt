Demo programs for NebulaOS (ring 3 ELF programs)

build:   bash build.sh          -> out/*.elf   (needs gcc -m32 and binutils)
put them in the disk image (FAT32) as /bin/<name> (without ".elf", the shell looks in /bin), with mtools:
         mmd -i disk.img ::/bin
         for f in out/*.elf; do mcopy -i disk.img "$f" "::/bin/$(basename "$f" .elf)"; done
         If disk.img has a partition table, use  -i disk.img@@1M  (the offset of the partition).
         (Or type the full name from any folder: run /bin/hello.elf if you keep the extension.)

then in the Nebula terminal:
  hello                  prints a message and its pid
  args a b c             shows argc, argv, environment
  count                  counts 1..5 slowly (watch the output appear live)
  forever                prints tick N every moment: press Ctrl+C to stop it
  crash                  writes to address 0 -> killed, "[killed by exception 14]", system keeps running
  spy                    tries to read kernel memory -> killed the same way
  showfile /some/file    prints a file (open/read/close)
