# The 64-bit kernel of the port, separate from the 32-bit build.
#   make -C arch/x86_64          build
#   make -C arch/x86_64 test     boot it in QEMU and check the serial output
CC      = gcc
CFLAGS  = -m64 -O2 -Wall -Wextra -ffreestanding -fno-builtin -fno-pie \
          -fno-stack-protector -fno-asynchronous-unwind-tables \
          -mno-red-zone -mgeneral-regs-only -mcmodel=small -I../../include
LDFLAGS = -m64 -nostdlib -static -no-pie -T linker.ld \
          -Wl,--build-id=none -Wl,-z,max-page-size=0x1000
OUT     = ../../build/x86_64

all: $(OUT)/kernel64.bin

$(OUT):
	mkdir -p $(OUT)
$(OUT)/boot.o: boot.S | $(OUT)
	$(CC) -m64 -c $< -o $@
$(OUT)/kmain64.o: kmain64.c | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@
$(OUT)/kernel64.elf: $(OUT)/boot.o $(OUT)/kmain64.o linker.ld
	$(CC) $(LDFLAGS) $(OUT)/boot.o $(OUT)/kmain64.o -o $@
# Multiboot 1 loaders want a 32-bit ELF container around the code
$(OUT)/kernel64.bin: $(OUT)/kernel64.elf
	objcopy -O elf32-i386 $< $@

test: $(OUT)/kernel64.bin
	-timeout 10 qemu-system-x86_64 -kernel $< -display none -no-reboot \
	    -serial file:$(OUT)/serial.log
	cat $(OUT)/serial.log
	grep -q "stage 2 OK" $(OUT)/serial.log

clean:
	rm -rf $(OUT)
.PHONY: all test clean
