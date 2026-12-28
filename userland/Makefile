# Nebula user space:  make   ->  out/<name>.elf  for every programs/<name>.c
CC     = gcc
CFLAGS = -m32 -Os -Wall -Wextra -ffreestanding -fno-builtin -fno-pie \
         -fno-stack-protector -fno-asynchronous-unwind-tables \
         -fno-tree-loop-distribute-patterns -mgeneral-regs-only \
         -nostdinc -isystem $(shell $(CC) -print-file-name=include) -Iinclude
LDFLAGS = -m32 -nostdlib -static -no-pie -T user.ld -Wl,--build-id=none

LIB   = out/crt0.o out/syscall.o out/string.o out/stdio.o out/stdlib.o
PROGS = $(patsubst programs/%.c,out/%.elf,$(wildcard programs/*.c))

all: $(PROGS)

out:
	mkdir -p out
out/%.o: libc/%.c | out
	$(CC) $(CFLAGS) -c $< -o $@
out/crt0.o: libc/crt0.S | out
	$(CC) -m32 -c $< -o $@
out/%.elf: programs/%.c $(LIB) user.ld
	$(CC) $(CFLAGS) $(LDFLAGS) $(LIB) $< -o $@

clean:
	rm -rf out
.PHONY: all clean
