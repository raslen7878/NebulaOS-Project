# NebulaOS - Bare Metal Operating System Makefile

# Toolchain
CROSS_COMPILE ?=
CC      = $(CROSS_COMPILE)gcc
AS      = $(CROSS_COMPILE)as
LD      = $(CROSS_COMPILE)ld
OBJCOPY = $(CROSS_COMPILE)objcopy

# Flags
CFLAGS  = -Wall -Wextra -m32 -ffreestanding -fstack-protector-strong -mstack-protector-guard=global
CFLAGS += -MMD -MP
CFLAGS += -fno-builtin -nostdlib -Os
CFLAGS += -fno-pie -no-pie
CFLAGS += -fno-omit-frame-pointer
CFLAGS += -Iinclude

ASFLAGS = --32

LDFLAGS = -T linker.ld -nostdlib -no-pie

# Directories
BUILD_DIR = build
ICON_DIRS = assets/icons/apps assets/Desktop/icon
ICON_ASSETS = $(wildcard $(addsuffix /*.bmp,$(ICON_DIRS)))

# Source files
KERNEL_SRCS = kernel/kernel.c kernel/vt.c
KERNEL_SRCS += kernel/sched/scheduler.c kernel/sched/scheduler_test.c
DRIVER_SRCS = drivers/vgacon.c drivers/keyboard.c
DRIVER_SRCS += drivers/serial.c drivers/framebuffer.c drivers/rtc.c
DRIVER_SRCS += drivers/driver_manager.c drivers/driver_stub.c
DRIVER_SRCS += drivers/network_driver.c
DRIVER_SRCS += drivers/cpu.c
DRIVER_SRCS += drivers/disk/ata.c drivers/disk/fat32.c drivers/disk/ahci.c
DRIVER_SRCS += drivers/network.c drivers/rtl8169.c
DRIVER_SRCS += drivers/ar9485.c
DRIVER_SRCS += drivers/pit.c
DRIVER_SRCS += drivers/motherboard.c
DRIVER_SRCS += drivers/bios.c
DRIVER_SRCS += drivers/mouse.c
DRIVER_SRCS += drivers/usb_mouse.c
LIB_SRCS = lib/fs.c lib/file_explorer.c fs/ext2.c lib/stdio.c lib/compiler_helpers.c
CORE_SRCS = core/crashlog.c core/system_integration.c core/ai_core.c core/hw_detect.c
CORE_SRCS += core/device_manager.c
CORE_SRCS += core/logging.c core/timer.c core/shell.c core/user.c core/desktop.c core/disk_fs.c core/app_files.c
CORE_SRCS += core/smart_power_manager.c core/power_monitor.c core/ai_math_coprocessor.c core/ultra_fast_data_bridge.c core/app_manager.c core/system_info.c
CORE_SRCS += core/dynamic_memory_manager.c core/multicore_ai_scheduler.c
CORE_SRCS += core/data_bridge.c core/cpu_ram_bridge.c
CORE_SRCS += core/ram_monitor.c core/access_predictor.c core/ai_model_bridge.c core/smart_memory_system.c
CORE_SRCS += core/process_energy_tracker.c core/hibernation_manager.c core/acpi_driver.c
CORE_SRCS += core/power_predictor_lstm.c core/thermal_monitor.c core/security_attestation.c
CORE_SRCS += core/user_space.c core/memory_protection.c
CORE_SRCS += core/user_files.c core/user_exec.c core/user_gui.c
CORE_SRCS += core/stack_protect.c
CORE_SRCS += core/user_console.c
ARCH_SRCS = arch/gdt.c arch/idt.c arch/pic.c arch/irq.c arch/panic.c
ARCH_ASM = arch/gdt_idt.asm
BOOT_ASM = boot/boot.S
MM_SRCS = mm/memory.c mm/paging.c
SYS_SRCS = sys/syscall.c
LOADER_SRCS = loader/elf.c

# Object files
KERNEL_OBJS = $(BUILD_DIR)/kernel.o $(BUILD_DIR)/vt.o $(BUILD_DIR)/page_fault.o $(BUILD_DIR)/process.o
KERNEL_OBJS += $(BUILD_DIR)/scheduler.o $(BUILD_DIR)/scheduler_test.o
DRIVER_OBJS = $(BUILD_DIR)/vgacon.o $(BUILD_DIR)/keyboard.o
DRIVER_OBJS += $(BUILD_DIR)/serial.o $(BUILD_DIR)/framebuffer.o $(BUILD_DIR)/rtc.o
DRIVER_OBJS += $(BUILD_DIR)/driver_manager.o $(BUILD_DIR)/driver_stub.o
DRIVER_OBJS += $(BUILD_DIR)/network_driver.o $(BUILD_DIR)/nvidia_fb.o $(BUILD_DIR)/cpu.o
DRIVER_OBJS += $(BUILD_DIR)/ata.o $(BUILD_DIR)/fat32.o $(BUILD_DIR)/ahci.o
DRIVER_OBJS += $(BUILD_DIR)/xhci.o $(BUILD_DIR)/hda.o $(BUILD_DIR)/wav.o $(BUILD_DIR)/player.o
DRIVER_OBJS += $(BUILD_DIR)/rtl8169.o $(BUILD_DIR)/network.o $(BUILD_DIR)/ar9485.o $(BUILD_DIR)/pit.o $(BUILD_DIR)/motherboard.o $(BUILD_DIR)/bios.o $(BUILD_DIR)/mouse.o $(BUILD_DIR)/usb_mouse.o
DRIVER_OBJS += $(BUILD_DIR)/pci.o $(BUILD_DIR)/nvme.o
LIB_OBJS = $(BUILD_DIR)/fs.o $(BUILD_DIR)/file_explorer.o $(BUILD_DIR)/ext2.o $(BUILD_DIR)/stdio.o $(BUILD_DIR)/compiler_helpers.o
CORE_OBJS = $(BUILD_DIR)/system_integration.o $(BUILD_DIR)/ai_core.o $(BUILD_DIR)/hw_detect.o
CORE_OBJS += $(BUILD_DIR)/device_manager.o $(BUILD_DIR)/crashlog.o
CORE_OBJS += $(BUILD_DIR)/logging.o $(BUILD_DIR)/timer.o $(BUILD_DIR)/shell.o $(BUILD_DIR)/user.o $(BUILD_DIR)/desktop.o $(BUILD_DIR)/disk_fs.o
CORE_OBJS += $(BUILD_DIR)/icon_loader.o
CORE_OBJS += $(BUILD_DIR)/terminal_app.o
CORE_OBJS += $(BUILD_DIR)/notes.o
CORE_OBJS += $(BUILD_DIR)/calculator.o
CORE_OBJS += $(BUILD_DIR)/clock.o
CORE_OBJS += $(BUILD_DIR)/docs.o
CORE_OBJS += $(BUILD_DIR)/sysstat.o
CORE_OBJS += $(BUILD_DIR)/notify.o
CORE_OBJS += $(BUILD_DIR)/settings.o
CORE_OBJS += $(BUILD_DIR)/nic.o
CORE_OBJS += $(BUILD_DIR)/screenshot.o
CORE_OBJS += $(BUILD_DIR)/settings_app.o
CORE_OBJS += $(BUILD_DIR)/thumbnail.o
CORE_OBJS += $(BUILD_DIR)/image_viewer.o
CORE_OBJS += $(BUILD_DIR)/window_manager.o
SDK_SRCS := $(wildcard sdk/src/c/*.c sdk/src/c/ui/*.c sdk/examples/*.c)
SDK_OBJS := $(patsubst %.c,$(BUILD_DIR)/%.o,$(SDK_SRCS))
CORE_OBJS += $(SDK_OBJS)
CORE_OBJS += $(BUILD_DIR)/stack_protect.o
ICON_OBJS = $(BUILD_DIR)/icon_assets.o
CORE_OBJS += $(BUILD_DIR)/smart_power_manager.o $(BUILD_DIR)/power_monitor.o $(BUILD_DIR)/ai_math_coprocessor.o $(BUILD_DIR)/ultra_fast_data_bridge.o $(BUILD_DIR)/app_manager.o $(BUILD_DIR)/system_info.o
CORE_OBJS += $(BUILD_DIR)/wallpaper.o
CORE_OBJS += $(BUILD_DIR)/app_files.o
CORE_OBJS += $(BUILD_DIR)/dynamic_memory_manager.o $(BUILD_DIR)/multicore_ai_scheduler.o
CORE_OBJS += $(BUILD_DIR)/data_bridge.o $(BUILD_DIR)/cpu_ram_bridge.o
CORE_OBJS += $(BUILD_DIR)/ram_monitor.o $(BUILD_DIR)/access_predictor.o $(BUILD_DIR)/ai_model_bridge.o $(BUILD_DIR)/smart_memory_system.o $(BUILD_DIR)/formal_verification.o $(BUILD_DIR)/smart_memory_optimizations.o $(BUILD_DIR)/storage.o $(BUILD_DIR)/spinlock.o $(BUILD_DIR)/ramdisk.o $(BUILD_DIR)/vmm.o
CORE_OBJS += $(BUILD_DIR)/process_energy_tracker.o $(BUILD_DIR)/hibernation_manager.o $(BUILD_DIR)/acpi_driver.o
CORE_OBJS += $(BUILD_DIR)/power_predictor_lstm.o $(BUILD_DIR)/thermal_monitor.o $(BUILD_DIR)/security_attestation.o
CORE_OBJS += $(BUILD_DIR)/user_space.o $(BUILD_DIR)/memory_protection.o
CORE_OBJS += $(BUILD_DIR)/user_files.o $(BUILD_DIR)/user_exec.o $(BUILD_DIR)/user_gui.o
CORE_OBJS += $(BUILD_DIR)/user_console.o
ARCH_OBJS = $(BUILD_DIR)/gdt.o $(BUILD_DIR)/idt.o $(BUILD_DIR)/pic.o $(BUILD_DIR)/irq.o $(BUILD_DIR)/panic.o $(BUILD_DIR)/timer.o
ARCH_ASM_OBJS = $(BUILD_DIR)/gdt_idt.o $(BUILD_DIR)/context_switch.o
BOOT_ASM_OBJS = $(BUILD_DIR)/boot.o
BOOT_C_OBJS = $(BUILD_DIR)/multiboot.o
MM_OBJS = $(BUILD_DIR)/memory.o $(BUILD_DIR)/paging.o
SYS_OBJS = $(BUILD_DIR)/syscall.o $(BUILD_DIR)/ipc.o
SECURITY_OBJS = $(BUILD_DIR)/security_stubs.o $(BUILD_DIR)/aes.o
TEST_OBJS = $(BUILD_DIR)/unit_tests.o
LOADER_OBJS = $(BUILD_DIR)/elf.o
DRIVER_OBJS += $(BUILD_DIR)/ata.o $(BUILD_DIR)/fat32.o $(BUILD_DIR)/ahci.o $(BUILD_DIR)/fatfs.o
CORE_OBJS += $(BUILD_DIR)/image.o
CORE_OBJS += $(BUILD_DIR)/doc_viewer.o
CORE_OBJS += $(BUILD_DIR)/web.o
CORE_OBJS += $(BUILD_DIR)/js.o $(BUILD_DIR)/jsmath.o $(BUILD_DIR)/setjmp.o $(BUILD_DIR)/jslibc.o
# QuickJS: run scripts/get_quickjs.sh once before building
CORE_OBJS += $(BUILD_DIR)/qjslibc.o $(addprefix $(BUILD_DIR)/qjs/,quickjs.o dtoa.o libregexp.o libunicode.o cutils.o)
ALL_OBJS = $(BOOT_ASM_OBJS) $(BOOT_C_OBJS) $(KERNEL_OBJS) $(DRIVER_OBJS) $(LIB_OBJS) $(CORE_OBJS) $(ICON_OBJS) $(SECURITY_OBJS) $(TEST_OBJS) $(ARCH_OBJS) $(ARCH_ASM_OBJS) $(MM_OBJS) $(SYS_OBJS) $(LOADER_OBJS)

# Targets
ELF_TARGET = $(BUILD_DIR)/nebula.elf
BIN_TARGET = $(BUILD_DIR)/nebula.bin

# Default target
all: $(BIN_TARGET)

# Build directory
$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)
	mkdir -p $(BUILD_DIR)/kernel
	mkdir -p $(BUILD_DIR)/drivers

# Compile kernel
$(BUILD_DIR)/stack_protect.o: core/stack_protect.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -fno-stack-protector -c $< -o $@

$(BUILD_DIR)/kernel.o: kernel/kernel.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/vt.o: kernel/vt.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/page_fault.o: kernel/page_fault.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile drivers
$(BUILD_DIR)/vgacon.o: drivers/vgacon.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/keyboard.o: drivers/keyboard.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/serial.o: drivers/serial.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/framebuffer.o: drivers/framebuffer.c include/ui_font.h include/rtc.h include/framebuffer.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/rtc.o: drivers/rtc.c include/rtc.h include/io.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/driver_manager.o: drivers/driver_manager.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/driver_stub.o: drivers/driver_stub.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/network_driver.o: drivers/network_driver.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/nvidia_fb.o: drivers/nvidia_fb.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/cpu.o: drivers/cpu.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile disk drivers
$(BUILD_DIR)/ata.o: drivers/disk/ata.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/fat32.o: drivers/disk/fat32.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/ahci.o: drivers/disk/ahci.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/rtl8169.o: drivers/rtl8169.c include/rtl8169.h include/nic.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/network.o: drivers/network.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/ar9485.o: drivers/ar9485.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/pit.o: drivers/pit.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/motherboard.o: drivers/motherboard.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/bios.o: drivers/bios.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/mouse.o: drivers/mouse.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/usb_mouse.o: drivers/usb_mouse.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/nvme.o: drivers/nvme.c include/nvme.h include/pci.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/pci.o: drivers/pci.c include/pci.h include/io.h include/serial.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/hda.o: drivers/hda.c include/hda.h include/io.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/wav.o: core/wav.c include/hda.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/player.o: core/player.c include/hda.h include/settings.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/xhci.o: drivers/usb/xhci.c include/xhci.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile lib
$(BUILD_DIR)/fs.o: lib/fs.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/file_explorer.o: lib/file_explorer.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/ext2.o: fs/ext2.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/stdio.o: lib/stdio.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/compiler_helpers.o: lib/compiler_helpers.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile core
$(BUILD_DIR)/system_integration.o: core/system_integration.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/crashlog.o: core/crashlog.c include/crashlog.h include/fatfs.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/device_manager.o: core/device_manager.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/ai_core.o: core/ai_core.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/hw_detect.o: core/hw_detect.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/logging.o: core/logging.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/timer.o: core/timer.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/shell.o: core/shell.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/user.o: core/user.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/desktop.o: core/desktop.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/terminal_app.o: apps/terminal/terminal.c apps/terminal/terminal.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# JavaScript and HTTPS: built against our own tiny libc headers, not the host's
JS_CFLAGS = $(filter-out -Iinclude,$(CFLAGS)) -nostdinc \
  -isystem $(shell $(CC) -print-file-name=include) -Iapps/web/jslibc \
  -U__linux__ -U__linux -Ulinux -U__unix__ -U__unix -Uunix -U__gnu_linux__

# HTTPS (BearSSL): run scripts/get_bearssl.sh once before building
BR_SRC := $(wildcard third_party/bearssl/src/*.c third_party/bearssl/src/*/*.c)
BR_OBJS := $(patsubst third_party/bearssl/src/%.c,$(BUILD_DIR)/bearssl/%.o,$(BR_SRC))
CORE_OBJS += $(BUILD_DIR)/tls.o $(BR_OBJS)
BR_CFLAGS = $(JS_CFLAGS) -Ithird_party/bearssl/inc -Ithird_party/bearssl/src \
  -DBR_USE_URANDOM=0 -DBR_USE_WIN32_RAND=0 -DBR_USE_UNIX_TIME=0 \
  -DBR_USE_WIN32_TIME=0 -DBR_RDRAND=0 -DBR_SSE2=0 -DBR_AES_X86NI=0 -w

$(BUILD_DIR)/bearssl/%.o: third_party/bearssl/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(BR_CFLAGS) -c $< -o $@

$(BUILD_DIR)/tls.o: apps/web/tls.c apps/web/tls.h apps/web/trust.inc | $(BUILD_DIR)
	$(CC) $(BR_CFLAGS) -c $< -o $@

$(BUILD_DIR)/jslibc.o: apps/web/jslibc.c | $(BUILD_DIR)
	$(CC) $(JS_CFLAGS) -fno-tree-loop-distribute-patterns -c $< -o $@
$(BUILD_DIR)/jsmath.o: apps/web/jsmath.c | $(BUILD_DIR)
	$(CC) $(JS_CFLAGS) -c $< -o $@
# DOM (Lexbor): run scripts/get_lexbor.sh once before building
LX_SRC := $(foreach m,core dom html tag ns css selectors,$(shell find third_party/lexbor/source/lexbor/$(m) -name '*.c' 2>/dev/null))
LX_OBJS := $(patsubst third_party/lexbor/source/%.c,$(BUILD_DIR)/lx/%.o,$(LX_SRC))
LX_CFLAGS = $(JS_CFLAGS) -Iapps/web/lxlibc -Ithird_party/lexbor/source -DLEXBOR_STATIC -w
CORE_OBJS += $(BUILD_DIR)/dom.o $(LX_OBJS)

$(BUILD_DIR)/lx/%.o: third_party/lexbor/source/%.c
	@mkdir -p $(dir $@)
	$(CC) $(LX_CFLAGS) -c $< -o $@

$(BUILD_DIR)/dom.o: apps/web/dom.c apps/web/dom.h | $(BUILD_DIR)
	$(CC) $(LX_CFLAGS) -c $< -o $@

QJS_CFLAGS = $(filter-out -Iinclude,$(CFLAGS)) -nostdinc \
  -isystem $(shell $(CC) -print-file-name=include) -Iapps/web/qjslibc \
  -U__linux__ -U__linux -Ulinux -U__unix__ -U__unix -Uunix -U__gnu_linux__ \
  -DNEBULAOS -DCONFIG_VERSION='"$(shell cat third_party/quickjs/VERSION 2>/dev/null)"'

third_party/quickjs/%.c:
	@echo "QuickJS is missing: run scripts/get_quickjs.sh first"; false

$(BUILD_DIR)/qjs/%.o: third_party/quickjs/%.c
	@mkdir -p $(dir $@)
	$(CC) $(QJS_CFLAGS) -w -c $< -o $@
$(BUILD_DIR)/js.o: apps/web/js.c apps/web/js.h | $(BUILD_DIR)
	@test -f third_party/quickjs/quickjs.h || { echo "QuickJS is missing: run scripts/get_quickjs.sh first"; false; }
	$(CC) $(QJS_CFLAGS) -Wno-unused-parameter -c $< -o $@
$(BUILD_DIR)/qjslibc.o: apps/web/qjslibc.c | $(BUILD_DIR)
	$(CC) $(QJS_CFLAGS) -fno-builtin -c $< -o $@

$(BUILD_DIR)/setjmp.o: apps/web/setjmp.S | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/web.o: apps/web/web.c apps/web/web.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/image_viewer.o: apps/image_viewer/image_viewer.c apps/image_viewer/image_viewer.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/notes.o: apps/notes/notes.c apps/notes/notes.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/calculator.o: apps/calculator/calculator.c apps/calculator/calculator.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/clock.o: apps/clock/clock.c apps/clock/clock.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/sysstat.o: core/sysstat.c include/sysstat.h include/fatfs.h include/vmm.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/notify.o: core/notify.c include/notify.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/settings.o: core/settings.c include/settings.h include/fs.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/settings_app.o: apps/settings/settings_app.c apps/settings/settings.h include/settings.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/nic.o: drivers/nic.c include/nic.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/screenshot.o: core/screenshot.c include/screenshot.h include/fatfs.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/docs.o: apps/docs/docs.c apps/docs/docs.h include/ui_font.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/icon_loader.o: core/icon_loader.c include/icon_loader.h include/framebuffer.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/icon_assets.c: tools/embed_app_icons.py $(ICON_ASSETS) | $(BUILD_DIR)
	python3 tools/embed_app_icons.py $(ICON_DIRS) $@

$(BUILD_DIR)/icon_assets.o: $(BUILD_DIR)/icon_assets.c include/icon_loader.h
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    embedded app icons -> $@"

$(BUILD_DIR)/disk_fs.o: core/disk_fs.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/smart_power_manager.o: core/smart_power_manager.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/power_monitor.o: core/power_monitor.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/ai_math_coprocessor.o: core/ai_math_coprocessor.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/ultra_fast_data_bridge.o: core/ultra_fast_data_bridge.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/app_manager.o: core/app_manager.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/app_files.o: core/app_files.c include/app_files.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/system_info.o: core/system_info.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/dynamic_memory_manager.o: core/dynamic_memory_manager.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/multicore_ai_scheduler.o: core/multicore_ai_scheduler.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/data_bridge.o: core/data_bridge.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/cpu_ram_bridge.o: core/cpu_ram_bridge.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile Smart Memory System
$(BUILD_DIR)/ram_monitor.o: core/ram_monitor.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/access_predictor.o: core/access_predictor.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/ai_model_bridge.o: core/ai_model_bridge.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/smart_memory_system.o: core/smart_memory_system.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/smart_memory_optimizations.o: core/smart_memory_optimizations.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/formal_verification.o: core/formal_verification.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/storage.o: core/storage.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/ramdisk.o: core/ramdisk.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/process.o: core/process.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/ipc.o: core/ipc.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/vmm.o: core/vmm.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/user_space.o: core/user_space.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/memory_protection.o: core/memory_protection.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/user_files.o: core/user_files.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/user_gui.o: core/user_gui.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/user_exec.o: core/user_exec.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/user_console.o: core/user_console.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/thumbnail.o: core/thumbnail.c include/thumbnail.h include/image.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/spinlock.o: core/spinlock.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile network
$(BUILD_DIR)/net_stack.o: network/net_stack.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/ethernet.o: network/ethernet.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/ip.o: network/ip.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/tcp.o: network/tcp.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile AI
$(BUILD_DIR)/neural_net.o: ai/neural_net.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile security
$(BUILD_DIR)/security_stubs.o: security/security_stubs.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/aes.o: security/aes.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile tests
$(BUILD_DIR)/unit_tests.o: tests/unit_tests.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile arch
$(BUILD_DIR)/gdt.o: arch/gdt.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/idt.o: arch/idt.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/pic.o: arch/pic.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/irq.o: arch/irq.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/panic.o: arch/panic.c include/panic.h include/trapframe.h include/gdt.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/gdt_idt.o: arch/gdt_idt.asm | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@
	@echo "  [ASM]   $< -> $@"

# Compile memory management
$(BUILD_DIR)/paging.o: mm/paging.c include/paging.h include/vmm.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/memory.o: mm/memory.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile syscalls
$(BUILD_DIR)/syscall.o: sys/syscall.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile scheduler
$(BUILD_DIR)/scheduler.o: kernel/sched/scheduler.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/scheduler_test.o: kernel/sched/scheduler_test.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/context_switch.o: kernel/sched/context_switch.asm | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@
	@echo "  [ASM]   $< -> $@"

$(BUILD_DIR)/boot.o: boot/boot.S | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/multiboot.o: boot/multiboot.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile ELF loader
$(BUILD_DIR)/elf.o: loader/elf.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Compile Null Loader
$(BUILD_DIR)/null_loader.o: loader/null_loader.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/null_decrypt.o: loader/null_decrypt.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/null_net_thread.o: loader/null_net_thread.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/null_cache.o: loader/null_cache.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/null_error.o: loader/null_error.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"
$(BUILD_DIR)/fatfs.o: drivers/disk/fatfs.c include/fatfs.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/image.o: core/image.c include/image.h include/third_party/stb_image.h | $(BUILD_DIR)
	$(CC) -Iinclude/third_party/shim $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/wallpaper.o: core/wallpaper.c include/wallpaper.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/window_manager.o: core/window_manager.c include/window_manager.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/doc_viewer.o: apps/doc_viewer/doc_viewer.c apps/doc_viewer/doc_viewer.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

# Link
$(ELF_TARGET): $(ALL_OBJS)
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "  [LD]    Linked -> $@"

# Convert to raw binary
$(BIN_TARGET): $(ELF_TARGET)
	$(OBJCOPY) -O binary $< $@
	@echo "  [BIN]   Created -> $@"
	@echo ""
	@echo "✓ NebulaOS build complete!"
	@echo "  ELF: $(ELF_TARGET)"
	@echo "  BIN: $(BIN_TARGET)"
	@echo ""
	@echo "File size: $$(wc -c < $(BIN_TARGET)) bytes"

# New advanced power management compilation rules
$(BUILD_DIR)/process_energy_tracker.o: core/process_energy_tracker.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/hibernation_manager.o: core/hibernation_manager.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/acpi_driver.o: core/acpi_driver.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/power_predictor_lstm.o: core/power_predictor_lstm.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/thermal_monitor.o: core/thermal_monitor.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

$(BUILD_DIR)/security_attestation.o: core/security_attestation.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
	@echo "  [CC]    $< -> $@"

# Clean
clean:
	rm -rf $(BUILD_DIR)
	@echo "Cleaned."

# Test with QEMU
DISK_IMAGE ?= disk.img

qemu: $(ELF_TARGET)
	@echo "Running NebulaOS in QEMU..."
	qemu-system-i386 -snapshot -kernel $< -drive file=$(DISK_IMAGE),format=raw,if=ide,index=0

qemu-graphic: $(ELF_TARGET)
	@echo "Running NebulaOS in QEMU graphic mode..."
	qemu-system-i386 -snapshot -kernel $< -drive file=$(DISK_IMAGE),format=raw,if=ide,index=0

# Help
help:
	@echo "NebulaOS Makefile"
	@echo ""
	@echo "Targets:"
	@echo "  all          - Build nebula.bin (default)"
	@echo "  clean        - Remove build artifacts"
	@echo "  qemu         - Test with QEMU"
	@echo "  qemu-graphic - Test with QEMU in graphic mode"
	@echo "  help         - Show this help"

.PHONY: all clean qemu qemu-graphic help

iso: $(ELF_TARGET)
	cp $(ELF_TARGET) iso/boot/nebula.elf
	-bash tools/make_boot_disk.sh || rm -f iso/boot/nebula-disk.img.gz
	-bash tools/make_boot_disk.sh || rm -f iso/boot/nebula-disk.img.gz
	grub-mkrescue -o nebula.iso iso/
	-bash tools/make_boot_disk.sh || rm -f iso/boot/nebula-disk.img.gz

.PHONY: iso

$(BUILD_DIR)/sdk/%.o: sdk/%.c | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	gcc -Wall -Wextra -m32 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Os -fno-pie -no-pie -fno-omit-frame-pointer -Iinclude -Isdk/include -MMD -MP -c $< -o $@

# Boot the OS in QEMU and check it
test: $(ELF_TARGET)
	bash tools/make_boot_disk.sh
	python3 tools/test.py

.PHONY: test

# rebuild objects when a header they include changes
-include $(shell find $(BUILD_DIR) -name "*.d" 2>/dev/null)
