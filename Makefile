# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
# YeeYeeOS 0.3.0 Developer Preview -- reproducible UEFI build
SHELL := /bin/bash

VERSION := 0.3.0
CODENAME := DownSouth
# Reproducible image metadata: fixed default epoch (2026-01-01T00:00:00Z).
# Override SOURCE_DATE_EPOCH in the environment for a different fixed epoch.
SOURCE_DATE_EPOCH ?= 1767225600
export SOURCE_DATE_EPOCH
export TZ := UTC
ISO_DATE := $(shell date -u -d "@$(SOURCE_DATE_EPOCH)" +%Y%m%d%H%M%S00 2>/dev/null || echo 2026010100000000)
BUILD := build
ISO := $(BUILD)/YeeYeeOS-$(VERSION)-devpreview-x86_64.iso
ISO_ROOT := $(BUILD)/iso_root
EFI_IMG := $(BUILD)/efiboot.img

CC ?= gcc
LD ?= ld
OBJCOPY ?= objcopy
XORRISO ?= $(shell command -v xorriso 2>/dev/null || echo "$(HOME)/toolchain/root/usr/bin/xorriso")
MKFS_FAT ?= $(shell command -v mkfs.fat 2>/dev/null || command -v mkfs.vfat 2>/dev/null || echo "$(HOME)/toolchain/root/usr/sbin/mkfs.fat")
MCOPY ?= $(shell command -v mcopy 2>/dev/null || echo "$(HOME)/toolchain/root/usr/bin/mcopy")
MMD ?= $(shell command -v mmd 2>/dev/null || echo "$(HOME)/toolchain/root/usr/bin/mmd")
MINGW_CC ?= $(shell command -v x86_64-w64-mingw32-gcc-posix 2>/dev/null || command -v x86_64-w64-mingw32-gcc 2>/dev/null || command -v x86_64-w64-mingw32-gcc-win32 2>/dev/null || echo "$(HOME)/toolchain/root/usr/bin/x86_64-w64-mingw32-gcc-posix")

COMMON_WARN := -Wall -Wextra -Werror
BOOT_CFLAGS := -std=c17 -ffreestanding -fno-stack-protector -fno-stack-check \
	-mno-red-zone -fshort-wchar -O2 $(COMMON_WARN)
BOOT_LDFLAGS := -nostdlib -Wl,--subsystem,10 -Wl,-e,efi_main -Wl,--no-insert-timestamp

KERNEL_CFLAGS := -std=c17 -ffreestanding -fstack-protector-strong \
	-mstack-protector-guard=global -fno-pic -fno-pie \
	-fno-builtin -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -mcmodel=small -O2 \
	$(COMMON_WARN) -Ikernel/include
KERNEL_LDFLAGS := -T kernel/linker.ld -nostdlib -z max-page-size=0x1000 -z noexecstack

USER_CFLAGS := -std=c17 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic \
	-fno-pie -mno-red-zone -mno-mmx -mno-sse -mno-sse2 \
	-fno-asynchronous-unwind-tables -fno-unwind-tables -mcmodel=large -O2 $(COMMON_WARN) -Ishared -Iuser/sdk
USER_DEMO_ELF := $(BUILD)/user/demo.elf
USER_DEMO_BIN := $(BUILD)/user/demo.bin
USER_CHILD_ELF := $(BUILD)/user/child.elf

KERNEL_C_SRCS := \
	kernel/arch/x86_64/gdt.c \
	kernel/arch/x86_64/cpu.c \
	kernel/arch/x86_64/uaccess.c \
	kernel/arch/x86_64/smp.c \
	kernel/core/kmain.c \
	kernel/core/canary.c \
	kernel/core/spinlock.c \
	kernel/core/stress.c \
	kernel/core/callipi.c \
	kernel/core/desktop.c \
	kernel/core/percpu.c \
	kernel/core/hardening.c \
	kernel/core/log.c \
	kernel/core/panic.c \
	kernel/core/string.c \
	kernel/core/ui.c \
	kernel/core/shell.c \
	kernel/core/hw.c \
	kernel/memory/pmm.c \
	kernel/memory/kheap.c \
	kernel/memory/vmm.c \
	kernel/memory/elf.c \
	kernel/ipc/ipc.c \
	kernel/scheduler/sched.c \
	kernel/syscalls/syscall.c \
	kernel/interrupts/idt.c \
	kernel/drivers/pit.c \
	kernel/drivers/acpi.c \
	kernel/drivers/apic.c \
	kernel/drivers/keyboard.c \
	kernel/drivers/mouse.c \
	kernel/drivers/serial.c \
	kernel/drivers/framebuffer.c \
	kernel/drivers/pci.c
KERNEL_S_SRCS := \
	kernel/arch/x86_64/arch.S \
	kernel/arch/x86_64/isr.S \
	kernel/scheduler/switch.S \
	kernel/syscalls/syscall_entry.S
AP_TRAMPOLINE_BIN := $(BUILD)/ap_trampoline.bin
KERNEL_OBJS := $(patsubst %.c,$(BUILD)/obj/%.o,$(KERNEL_C_SRCS)) \
	$(patsubst %.S,$(BUILD)/obj/%.o,$(KERNEL_S_SRCS)) \
	$(BUILD)/obj/user_demo_blob.o \
	$(BUILD)/obj/user_child_elf_blob.o \
	$(BUILD)/obj/ap_trampoline_blob.o

.PHONY: all image kernel bootloader yef run test test-apic test-percpu test-smp test-apirq test-ipi test-smp-sched test-stress test-ktask test-callipi test-desktop test-hardening test-yef test-all clean check-tools

all: image

$(BUILD)/obj/%.o: %.c kernel/include/kernel.h
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -c $< -o $@

# The canary runtime itself must not use stack-protector instrumentation.
$(BUILD)/obj/kernel/core/canary.o: kernel/core/canary.c kernel/include/kernel.h
	@mkdir -p $(dir $@)
	$(CC) $(filter-out -fstack-protector-strong -mstack-protector-guard=global,$(KERNEL_CFLAGS)) \
		-fno-stack-protector -c $< -o $@

$(BUILD)/obj/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -c $< -o $@

$(BUILD)/BOOTX64.EFI: boot/uefi/boot.c boot/uefi/efi.h shared/bootinfo.h shared/yeedraw.h shared/yee_format.h shared/font8x8_basic.h
	@mkdir -p $(BUILD)
	@test -n "$(MINGW_CC)" || (echo "Missing PE compiler: install gcc-mingw-w64-x86-64"; exit 1)
	$(MINGW_CC) $(BOOT_CFLAGS) $(BOOT_LDFLAGS) -o $@ boot/uefi/boot.c

bootloader: $(BUILD)/BOOTX64.EFI

# Native ring-3 test program: flat binary embedded in the kernel image.
$(BUILD)/user/demo.o: user/demo.c shared/yee_syscall.h
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@

$(USER_DEMO_ELF): $(BUILD)/user/demo.o user/linker.ld
	$(LD) -T user/linker.ld -nostdlib --build-id=none -z max-page-size=0x1000 -o $@ $<

$(USER_DEMO_BIN): $(USER_DEMO_ELF)
	$(OBJCOPY) -O binary $< $@

$(BUILD)/obj/user_demo_blob.o: $(USER_DEMO_BIN)
	@mkdir -p $(dir $@)
	$(OBJCOPY) -I binary -O elf64-x86-64 -B i386:x86-64 \
		--redefine-sym _binary_build_user_demo_bin_start=yee_user_app_start \
		--redefine-sym _binary_build_user_demo_bin_end=yee_user_app_end \
		--redefine-sym _binary_build_user_demo_bin_size=yee_user_app_size $< $@

# Static ELF64 child program: embedded byte-for-byte and loaded by exec(1).
$(BUILD)/user/child.o: user/child.c shared/yee_syscall.h user/sdk/yee_user.h user/linker.ld
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@

$(USER_CHILD_ELF): $(BUILD)/user/child.o user/linker.ld
	$(LD) -T user/linker.ld -nostdlib --build-id=none -z max-page-size=0x1000 -o $@ $<

$(BUILD)/obj/user_child_elf_blob.o: $(USER_CHILD_ELF)
	@mkdir -p $(dir $@)
	$(OBJCOPY) -I binary -O elf64-x86-64 -B i386:x86-64 \
		--redefine-sym _binary_build_user_child_elf_start=yee_child_elf_start \
		--redefine-sym _binary_build_user_child_elf_end=yee_child_elf_end \
		--redefine-sym _binary_build_user_child_elf_size=yee_child_elf_size $< $@

# Low-memory AP startup trampoline: standalone link at physical 0x8000,
# then embedded byte-for-byte in the kernel image for smp.c to copy.
$(BUILD)/obj/ap_trampoline.o: kernel/arch/x86_64/ap_trampoline.S
	@mkdir -p $(dir $@)
	$(CC) -c $< -o $@

$(BUILD)/obj/ap_trampoline.elf: $(BUILD)/obj/ap_trampoline.o kernel/ap_trampoline.ld
	$(LD) -T kernel/ap_trampoline.ld -nostdlib --build-id=none -o $@ $<

$(AP_TRAMPOLINE_BIN): $(BUILD)/obj/ap_trampoline.elf
	$(OBJCOPY) -O binary -j .text $< $@

$(BUILD)/obj/ap_trampoline_blob.o: $(AP_TRAMPOLINE_BIN)
	@mkdir -p $(dir $@)
	$(OBJCOPY) -I binary -O elf64-x86-64 -B i386:x86-64 \
		--redefine-sym _binary_build_ap_trampoline_bin_start=ap_trampoline_blob_start \
		--redefine-sym _binary_build_ap_trampoline_bin_end=ap_trampoline_blob_end \
		--redefine-sym _binary_build_ap_trampoline_bin_size=ap_trampoline_blob_size $< $@

$(BUILD)/kernel.elf: $(KERNEL_OBJS) kernel/linker.ld
	$(LD) $(KERNEL_LDFLAGS) -o $@ $(KERNEL_OBJS)

kernel: $(BUILD)/kernel.elf

# UEFI firmware mounts the El Torito boot image as a FAT volume. The bootloader
# and kernel live inside this image so OVMF can read them through SimpleFileSystem.
$(EFI_IMG): $(BUILD)/BOOTX64.EFI $(BUILD)/kernel.elf boot/boot.cfg
	@test -n "$(MKFS_FAT)" -a -x "$(MKFS_FAT)" || (echo "Missing mkfs.fat: install dosfstools"; exit 1)
	@test -n "$(MCOPY)" -a -x "$(MCOPY)" || (echo "Missing mcopy: install mtools"; exit 1)
	@test -n "$(MMD)" -a -x "$(MMD)" || (echo "Missing mmd: install mtools"; exit 1)
	truncate -s 4M $@
	$(MKFS_FAT) --invariant -F 12 -n YEEYEEEFI $@ >/dev/null
	$(MMD) -i $@ ::EFI ::EFI/BOOT ::EFI/YEEYEE
	$(MCOPY) -i $@ $(BUILD)/BOOTX64.EFI ::EFI/BOOT/BOOTX64.EFI
	$(MCOPY) -i $@ $(BUILD)/kernel.elf ::EFI/YEEYEE/kernel.elf
	$(MCOPY) -i $@ boot/boot.cfg ::EFI/YEEYEE/boot.cfg

$(ISO): $(EFI_IMG)
	@mkdir -p $(ISO_ROOT)
	@test -n "$(XORRISO)" -a -x "$(XORRISO)" || (echo "Missing xorriso: install xorriso"; exit 1)
	cp $(EFI_IMG) $(ISO_ROOT)/efiboot.img
	$(XORRISO) -as mkisofs -quiet -R -J -V "YEEYEEOS" \
		--modification-date=$(ISO_DATE) --set_all_file_dates $(ISO_DATE) \
		-eltorito-platform efi -eltorito-boot efiboot.img -no-emul-boot \
		-o $@ $(ISO_ROOT)

image: $(ISO)

yef: $(BUILD)/yef

$(BUILD)/yef: yef/tools/yef.c
	@mkdir -p $(BUILD)
	$(CC) -std=c17 -O2 $(COMMON_WARN) -o $@ yef/tools/yef.c

run: image
	./scripts/run-qemu.sh "$(ISO)"

test: image
	python3 tests/boot_test.py --iso "$(ISO)"
	python3 tests/apic_test.py --iso "$(ISO)"
	python3 tests/percpu_test.py --iso "$(ISO)"
	python3 tests/smp_test.py --iso "$(ISO)"
	python3 tests/apirq_test.py --iso "$(ISO)"
	python3 tests/ipi_test.py --iso "$(ISO)"
	python3 tests/smp_sched_test.py --iso "$(ISO)"
	python3 tests/stress_test.py --iso "$(ISO)"
	python3 tests/ktask_test.py --iso "$(ISO)"
	python3 tests/callipi_test.py --iso "$(ISO)"
	python3 tests/desktop_test.py --iso "$(ISO)"
	python3 tests/hardening_test.py --iso "$(ISO)"

test-apic: image
	python3 tests/apic_test.py --iso "$(ISO)"

test-percpu: image
	python3 tests/percpu_test.py --iso "$(ISO)"

test-smp: image
	python3 tests/smp_test.py --iso "$(ISO)"

test-apirq: image
	python3 tests/apirq_test.py --iso "$(ISO)"

test-ipi: image
	python3 tests/ipi_test.py --iso "$(ISO)"

test-smp-sched: image
	python3 tests/smp_sched_test.py --iso "$(ISO)"

test-stress: image
	python3 tests/stress_test.py --iso "$(ISO)"

test-ktask: image
	python3 tests/ktask_test.py --iso "$(ISO)"

test-callipi: image
	python3 tests/callipi_test.py --iso "$(ISO)"

test-desktop: image
	python3 tests/desktop_test.py --iso "$(ISO)"

test-hardening: image
	python3 tests/hardening_test.py --iso "$(ISO)"

test-yef: yef
	python3 tests/yef_test.py

test-all: test test-yef

check-tools:
	./scripts/check-tools.sh

clean:
	rm -rf $(BUILD) iso_root
