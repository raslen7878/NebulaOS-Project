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
OBJS    = $(addprefix $(OUT)/,boot.o isr.o kmain64.o serial.o interrupts.o \
                         pmm.o paging.o kheap.o memtest.o \
                         sched.o threadtest.o \
                         process.o processtest.o userimage.o)
QEMU    = timeout 8 qemu-system-x86_64 -display none -no-reboot

all: $(OUT)/kernel64.bin

$(OUT):
	mkdir -p $(OUT)
$(OUT)/%.o: %.S | $(OUT)
	$(CC) -m64 -c $< -o $@
$(OUT)/%.o: %.c k64.h mem.h sched.h process.h syscall.h ../../include/types.h ../../include/multiboot.h | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@
# the ring 3 test program, then the object that embeds it
UCFLAGS = -m64 -O2 -Wall -Wextra -ffreestanding -fno-builtin -fpie \
          -fno-stack-protector -fno-asynchronous-unwind-tables \
          -mno-red-zone -mgeneral-regs-only
$(OUT)/utest.elf: user/crt.S user/utest.c user/user.ld syscall.h | $(OUT)
	$(CC) $(UCFLAGS) -nostdlib -static -no-pie -T user/user.ld \
	      -Wl,--build-id=none -Wl,-z,max-page-size=0x1000 user/crt.S user/utest.c -o $@
$(OUT)/userimage.o: userimage.S $(OUT)/utest.elf
	$(CC) -m64 -Wa,-I$(OUT) -c $< -o $@
$(OUT)/kernel64.elf: $(OBJS) linker.ld
	$(CC) $(LDFLAGS) $(OBJS) -o $@
# Multiboot 1 loaders want a 32-bit ELF container around the code
$(OUT)/kernel64.bin: $(OUT)/kernel64.elf
	objcopy -O elf32-i386 $< $@

# $(call run,log name,kernel command line); the kernel halts, so timeout ends it
run = -$(QEMU) -kernel $< -append "$(2)" -serial file:$(OUT)/$(1).log

test: $(OUT)/kernel64.bin
	$(call run,boot,)
	$(call run,pf,crash=pf)
	$(call run,de,crash=de)
	$(call run,df,crash=df)
	$(call run,nl,crash=nl)
	$(call run,so,crash=so)
	cat $(OUT)/boot.log $(OUT)/pf.log
	grep -q "stage 4c OK" $(OUT)/boot.log
	! grep -q PANIC $(OUT)/boot.log
	grep -q "PANIC: page fault" $(OUT)/pf.log
	grep -q "cr2 0x0000000100000000" $(OUT)/pf.log
	grep -q "PANIC: divide error" $(OUT)/de.log
	grep -q "PANIC: double fault" $(OUT)/df.log
	grep -q "PANIC: page fault" $(OUT)/nl.log
	grep -q "cr2 0x0000000000000000" $(OUT)/nl.log
	grep -q "PANIC: double fault" $(OUT)/so.log
	@echo "x86_64: all tests passed"

clean:
	rm -rf $(OUT)
.PHONY: all test clean
