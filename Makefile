SHELL := /bin/sh
CC = gcc
QEMU ?= qemu-system-x86_64
OVMF ?= $(firstword $(wildcard /usr/share/ovmf/OVMF.fd /usr/share/OVMF/OVMF.fd))
OVMF_CODE ?= $(firstword $(wildcard /usr/share/ovmf/OVMF_CODE_4M.fd /usr/share/OVMF/OVMF_CODE_4M.fd))
OVMF_VARS ?= $(firstword $(wildcard /usr/share/ovmf/OVMF_VARS_4M.fd /usr/share/OVMF/OVMF_VARS_4M.fd))
SECURE_BOOT_CODE ?= $(firstword $(wildcard /usr/share/OVMF/OVMF_CODE_4M.secboot.fd /usr/share/ovmf/OVMF_CODE_4M.secboot.fd))
SECURE_BOOT_VARS ?= $(firstword $(wildcard /usr/share/OVMF/OVMF_VARS_4M.fd /usr/share/ovmf/OVMF_VARS_4M.fd))
UEFI_FIRMWARE = $(if $(OVMF),$(OVMF),$(OVMF_CODE))
UEFI_FIRMWARE_VARS = $(if $(OVMF),,$(OVMF_VARS))
UEFI_QEMU_ARGS = $(if $(OVMF),-bios $(OVMF),-drive if=pflash,format=raw,unit=0,file=$(OVMF_CODE),readonly=on -drive if=pflash,format=raw,unit=1,file=$(OVMF_VARS))
BUILD_DIR := build

C_SOURCES := \
	kernel/main.c \
	kernel/libc.c \
	kernel/multiboot2.c \
	kernel/physical_memory.c \
	kernel/paging.c \
	kernel/heap.c \
	kernel/scheduler.c \
	kernel/core_dump.c \
	kernel/accounts.c \
	kernel/sha256.c \
	kernel/console.c \
	kernel/shell.c \
	kernel/setup.c \
	fs/ramfs.c \
	fs/diskfs.c \
	fs/diskfs_v3.c \
	drivers/ata.c \
	drivers/ahci.c \
	drivers/nvme.c \
	drivers/block.c \
	drivers/serial.c \
	drivers/vga.c \
	drivers/gdt.c \
	drivers/idt.c \
	drivers/pic.c \
	drivers/timer.c \
	drivers/keyboard.c \
	drivers/mouse.c \
	drivers/driver.c \
	drivers/pci.c \
	drivers/usb.c \
	drivers/uhci.c \
	drivers/usb_hid.c \
	drivers/framebuffer.c \
	ui/terminal.c \
	ui/server.c
ASM_SOURCES := kernel/entry.S drivers/gdt.S drivers/idt.S
C_OBJECTS := $(patsubst %.c,$(BUILD_DIR)/%.o,$(C_SOURCES))
ASM_OBJECTS := $(patsubst %.S,$(BUILD_DIR)/asm/%.o,$(ASM_SOURCES))
OBJECTS := $(C_OBJECTS) $(ASM_OBJECTS)
COMMON_OBJECTS := $(filter-out $(BUILD_DIR)/kernel/main.o $(BUILD_DIR)/asm/kernel/entry.o,$(OBJECTS))
TEXT_OBJECTS := $(COMMON_OBJECTS) $(BUILD_DIR)/kernel/main-text.o $(BUILD_DIR)/asm/kernel/entry-text.o
EXCEPTION_OBJECTS := $(COMMON_OBJECTS) $(BUILD_DIR)/kernel/main-exception.o $(BUILD_DIR)/asm/kernel/entry-exception.o
PROCESS_OBJECTS := $(COMMON_OBJECTS) $(BUILD_DIR)/kernel/main-process.o $(BUILD_DIR)/asm/kernel/entry-process.o
RECOVERY_OBJECTS := $(COMMON_OBJECTS) $(BUILD_DIR)/kernel/main-recovery.o $(BUILD_DIR)/asm/kernel/entry-process.o

BASE_CFLAGS := -std=c11 -O2 -g -ffreestanding -fno-builtin -fno-stack-protector \
	-fno-pie -fno-pic -fno-asynchronous-unwind-tables -fno-unwind-tables \
	-m64 -mcmodel=small -mno-red-zone -mno-mmx -mno-sse -mno-sse2 \
	-Wall -Wextra -Werror
KERNEL_CFLAGS = $(BASE_CFLAGS) $(CFLAGS) -I.

.PHONY: all kernel text-kernel iso uefi uefi-usb usb install-image install-uefi-media run run-headless run-text run-uefi test test-keyboard test-usb-hid test-usb-hub test-exceptions test-process test-process-recovery test-accounts test-persistence test-ahci test-nvme test-nvme-4k test-recovery test-nvme-recovery test-nvme-4k-recovery test-atomic test-journal test-fsck test-v3 test-v3-journal test-nvme-namespaces test-nvme-4k-namespaces test-uefi test-uefi-usb test-secure-boot test-install-uefi-media test-install test-usb test-high-memory clean

all: $(BUILD_DIR)/lumos.iso

kernel: $(BUILD_DIR)/lumos.elf

text-kernel: $(BUILD_DIR)/lumos-text.elf

iso: $(BUILD_DIR)/lumos.iso $(BUILD_DIR)/lumos-text.iso

uefi: $(BUILD_DIR)/lumos-uefi.iso

uefi-usb: $(BUILD_DIR)/lumos-uefi-usb.img

usb: $(BUILD_DIR)/lumos-usb.img

install-image: $(BUILD_DIR)/lumos-install.img

install-uefi-media: $(BUILD_DIR)/lumos-uefi-installed.img

$(BUILD_DIR)/lumos-usb.img: $(BUILD_DIR)/lumos.iso
	./scripts/install-bios.sh $< $@

$(BUILD_DIR)/lumos-install.img: $(BUILD_DIR)/lumos.iso
	./scripts/install-bios.sh $< $@

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -MMD -MP -c $< -o $@

$(BUILD_DIR)/asm/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -MMD -MP -c $< -o $@

$(BUILD_DIR)/kernel/main-text.o: kernel/main.c
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DLUMOS_TEXT_MODE -MMD -MP -c $< -o $@

$(BUILD_DIR)/asm/kernel/entry-text.o: kernel/entry.S
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DLUMOS_TEXT_MODE -MMD -MP -c $< -o $@

$(BUILD_DIR)/kernel/main-exception.o: kernel/main.c
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DLUMOS_TEXT_MODE -DLUMOS_EXCEPTION_TEST -MMD -MP -c $< -o $@

$(BUILD_DIR)/asm/kernel/entry-exception.o: kernel/entry.S
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DLUMOS_TEXT_MODE -DLUMOS_EXCEPTION_TEST -MMD -MP -c $< -o $@

$(BUILD_DIR)/kernel/main-process.o: kernel/main.c
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DLUMOS_TEXT_MODE -DLUMOS_PROCESS_TEST -MMD -MP -c $< -o $@

$(BUILD_DIR)/asm/kernel/entry-process.o: kernel/entry.S
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DLUMOS_TEXT_MODE -DLUMOS_PROCESS_TEST -MMD -MP -c $< -o $@

$(BUILD_DIR)/kernel/main-recovery.o: kernel/main.c
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DLUMOS_TEXT_MODE -DLUMOS_PROCESS_TEST -DLUMOS_RECOVERY_TEST -MMD -MP -c $< -o $@

$(BUILD_DIR)/lumos.elf: $(OBJECTS) kernel/linker.ld
	$(CC) -nostdlib -static -no-pie -Wl,--build-id=none -T kernel/linker.ld $(OBJECTS) -o $@

$(BUILD_DIR)/lumos-text.elf: $(TEXT_OBJECTS) kernel/linker.ld
	$(CC) -nostdlib -static -no-pie -Wl,--build-id=none -T kernel/linker.ld $(TEXT_OBJECTS) -o $@

$(BUILD_DIR)/lumos.iso: $(BUILD_DIR)/lumos.elf boot/grub.cfg
	grub-file --is-x86-multiboot2 $(BUILD_DIR)/lumos.elf
	./scripts/make-iso.sh $(BUILD_DIR)/lumos.elf boot/grub.cfg $@

$(BUILD_DIR)/lumos-text.iso: $(BUILD_DIR)/lumos-text.elf boot/grub-text.cfg
	grub-file --is-x86-multiboot2 $(BUILD_DIR)/lumos-text.elf
	./scripts/make-iso.sh $(BUILD_DIR)/lumos-text.elf boot/grub-text.cfg $@

$(BUILD_DIR)/lumos-exception.elf: $(EXCEPTION_OBJECTS) kernel/linker.ld
	$(CC) -nostdlib -static -no-pie -Wl,--build-id=none -T kernel/linker.ld $(EXCEPTION_OBJECTS) -o $@

$(BUILD_DIR)/lumos-exception.iso: $(BUILD_DIR)/lumos-exception.elf boot/grub-exception.cfg
	grub-file --is-x86-multiboot2 $(BUILD_DIR)/lumos-exception.elf
	./scripts/make-iso.sh $(BUILD_DIR)/lumos-exception.elf boot/grub-exception.cfg $@

$(BUILD_DIR)/lumos-process.elf: $(PROCESS_OBJECTS) kernel/linker.ld
	$(CC) -nostdlib -static -no-pie -Wl,--build-id=none -T kernel/linker.ld $(PROCESS_OBJECTS) -o $@

$(BUILD_DIR)/lumos-process.iso: $(BUILD_DIR)/lumos-process.elf boot/grub-process.cfg
	grub-file --is-x86-multiboot2 $(BUILD_DIR)/lumos-process.elf
	./scripts/make-iso.sh $(BUILD_DIR)/lumos-process.elf boot/grub-process.cfg $@

$(BUILD_DIR)/lumos-recovery.elf: $(RECOVERY_OBJECTS) kernel/linker.ld
	$(CC) -nostdlib -static -no-pie -Wl,--build-id=none -T kernel/linker.ld $(RECOVERY_OBJECTS) -o $@

$(BUILD_DIR)/lumos-recovery.iso: $(BUILD_DIR)/lumos-recovery.elf boot/grub-recovery.cfg
	grub-file --is-x86-multiboot2 $(BUILD_DIR)/lumos-recovery.elf
	./scripts/make-iso.sh $(BUILD_DIR)/lumos-recovery.elf boot/grub-recovery.cfg $@

$(BUILD_DIR)/lumos-uefi.iso: $(BUILD_DIR)/lumos.elf boot/grub-uefi.cfg
	grub-file --is-x86-multiboot2 $(BUILD_DIR)/lumos.elf
	./scripts/make-iso.sh $(BUILD_DIR)/lumos.elf boot/grub-uefi.cfg $@ /usr/lib/grub/x86_64-efi

$(BUILD_DIR)/lumos-uefi-usb.img: $(BUILD_DIR)/lumos.elf boot/grub-uefi.cfg scripts/make-uefi-usb.sh
	./scripts/make-uefi-usb.sh $< boot/grub-uefi.cfg $@

$(BUILD_DIR)/lumos-uefi-installed.img: $(BUILD_DIR)/lumos-uefi-usb.img
	./scripts/install-uefi-usb.sh $< $@

run: $(BUILD_DIR)/lumos.iso
	$(QEMU) -cdrom $(BUILD_DIR)/lumos.iso -m 128M -serial stdio -no-reboot

run-headless: $(BUILD_DIR)/lumos.iso
	$(QEMU) -cdrom $(BUILD_DIR)/lumos.iso -m 128M -display none -serial stdio -no-reboot

run-text: $(BUILD_DIR)/lumos-text.iso
	$(QEMU) -cdrom $(BUILD_DIR)/lumos-text.iso -m 128M -serial stdio -no-reboot

run-uefi: $(BUILD_DIR)/lumos-uefi.iso
	@test -n "$(UEFI_FIRMWARE)" || { echo "OVMF firmware not found; set OVMF=/path/to/OVMF.fd" >&2; exit 1; }
	$(QEMU) $(UEFI_QEMU_ARGS) -cdrom $(BUILD_DIR)/lumos-uefi.iso -m 128M -serial stdio -no-reboot

test: $(BUILD_DIR)/lumos.iso $(BUILD_DIR)/lumos-text.iso test-keyboard test-usb-hid test-usb-hub test-exceptions test-process test-process-recovery test-accounts test-persistence test-ahci test-nvme test-nvme-4k test-recovery test-nvme-recovery test-nvme-4k-recovery test-atomic test-journal test-fsck test-v3 test-v3-journal test-nvme-namespaces test-nvme-4k-namespaces test-uefi test-uefi-usb test-secure-boot test-install-uefi-media test-install test-usb
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos.iso $(BUILD_DIR)/test-graphical.log 'GUI: OK'
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-text.log 'VGA text mode: OK'

test-keyboard: $(BUILD_DIR)/lumos.iso
	QEMU='$(QEMU)' python3 scripts/test-keyboard.py $(BUILD_DIR)/lumos.iso $(BUILD_DIR)/test-keyboard.log

test-usb-hid: $(BUILD_DIR)/lumos.iso
	QEMU='$(QEMU)' LUMOS_USB_HID_TEST=1 python3 scripts/test-keyboard.py $(BUILD_DIR)/lumos.iso $(BUILD_DIR)/test-usb-hid.log

test-usb-hub: $(BUILD_DIR)/lumos.iso
	QEMU='$(QEMU)' LUMOS_USB_HUB_TEST=1 python3 scripts/test-keyboard.py $(BUILD_DIR)/lumos.iso $(BUILD_DIR)/test-usb-hub.log

test-exceptions: $(BUILD_DIR)/lumos-exception.iso
	QEMU='$(QEMU)' ./scripts/test-exception.sh $(BUILD_DIR)/lumos-exception.iso $(BUILD_DIR)/test-exception.log

test-process: $(BUILD_DIR)/lumos-process.iso
	QEMU='$(QEMU)' python3 scripts/test-process.py $(BUILD_DIR)/lumos-process.iso $(BUILD_DIR)/test-process.log

test-process-recovery: $(BUILD_DIR)/lumos-recovery.iso
	QEMU='$(QEMU)' python3 scripts/test-process-recovery.py $(BUILD_DIR)/lumos-recovery.iso $(BUILD_DIR)/test-process-recovery.log

test-accounts: $(BUILD_DIR)/lumos.iso
	QEMU='$(QEMU)' python3 scripts/test-accounts.py $(BUILD_DIR)/lumos.iso $(BUILD_DIR)/test-accounts.log

test-persistence: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-persistence

test-ahci: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-ahci ahci

test-nvme: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-nvme nvme

test-nvme-4k: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-nvme-4k nvme4k

test-recovery: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-recovery ahci recover

test-nvme-recovery: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-nvme-recovery nvme recover

test-nvme-4k-recovery: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-nvme-4k-recovery nvme4k recover

test-atomic: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-atomic ata atomic

test-journal: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-journal-ata ata journal
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-journal-ahci ahci journal
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-journal-nvme nvme journal
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-journal-nvme4k nvme4k journal

test-fsck: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-fsck-ata ata fsck
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-fsck-ahci ahci fsck
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-fsck-nvme nvme fsck
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-fsck-nvme4k nvme4k fsck

test-v3: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-v3-ata ata v3
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-v3-ahci ahci v3
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-v3-nvme nvme v3
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-v3-nvme4k nvme4k v3

test-v3-journal: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-v3-journal-ata ata v3journal
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-v3-journal-nvme4k nvme4k v3journal

test-nvme-namespaces: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-nvme-namespaces nvme2 namespaces

test-nvme-4k-namespaces: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-nvme-4k-namespaces nvme4k2 namespaces

test-uefi: $(BUILD_DIR)/lumos-uefi.iso
	@test -n "$(UEFI_FIRMWARE)" || { echo "OVMF firmware not found; set OVMF=/path/to/OVMF.fd" >&2; exit 1; }
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos-uefi.iso $(BUILD_DIR)/test-uefi.log 'GUI: OK' cdrom 128M "$(UEFI_FIRMWARE)" "$(UEFI_FIRMWARE_VARS)"

test-uefi-usb: $(BUILD_DIR)/lumos-uefi-usb.img
	@test -n "$(UEFI_FIRMWARE)" || { echo "OVMF firmware not found; set OVMF=/path/to/OVMF.fd" >&2; exit 1; }
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos-uefi-usb.img $(BUILD_DIR)/test-uefi-usb.log 'GUI: OK' disk 128M "$(UEFI_FIRMWARE)" "$(UEFI_FIRMWARE_VARS)"

test-secure-boot: $(BUILD_DIR)/lumos-uefi-usb.img
	@test -n "$(SECURE_BOOT_CODE)" && test -n "$(SECURE_BOOT_VARS)" || { echo "OVMF Secure Boot files not found" >&2; exit 1; }
	QEMU='$(QEMU)' python3 scripts/test-secure-boot.py $(BUILD_DIR)/lumos-uefi-usb.img $(BUILD_DIR)/test-secure-boot "$(SECURE_BOOT_CODE)" "$(SECURE_BOOT_VARS)"

test-install-uefi-media: $(BUILD_DIR)/lumos-uefi-installed.img
	@test -n "$(UEFI_FIRMWARE)" || { echo "OVMF firmware not found; set OVMF=/path/to/OVMF.fd" >&2; exit 1; }
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos-uefi-installed.img $(BUILD_DIR)/test-install-uefi-media.log 'GUI: OK' disk 128M "$(UEFI_FIRMWARE)" "$(UEFI_FIRMWARE_VARS)"

test-install: $(BUILD_DIR)/lumos-install.img
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos-install.img $(BUILD_DIR)/test-install.log 'GUI: OK' disk

test-usb: $(BUILD_DIR)/lumos-usb.img
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos-usb.img $(BUILD_DIR)/test-usb.log 'GUI: OK' disk

test-high-memory: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-high-memory.log 'VGA text mode: OK' cdrom 4608M
	grep -F 'Paging: high memory access=1' $(BUILD_DIR)/test-high-memory.log

clean:
	rm -rf $(BUILD_DIR)

-include $(OBJECTS:.o=.d) $(BUILD_DIR)/kernel/main-text.d $(BUILD_DIR)/asm/kernel/entry-text.d $(BUILD_DIR)/kernel/main-exception.d $(BUILD_DIR)/asm/kernel/entry-exception.d $(BUILD_DIR)/kernel/main-process.d $(BUILD_DIR)/asm/kernel/entry-process.d $(BUILD_DIR)/kernel/main-recovery.d
