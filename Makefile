SHELL := /bin/sh
CC = gcc
QEMU ?= qemu-system-x86_64
BUILD_DIR := build

C_SOURCES := \
	kernel/main.c \
	kernel/libc.c \
	kernel/multiboot2.c \
	kernel/physical_memory.c \
	kernel/paging.c \
	kernel/heap.c \
	kernel/scheduler.c \
	kernel/console.c \
	kernel/shell.c \
	fs/ramfs.c \
	fs/diskfs.c \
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
	drivers/framebuffer.c \
	ui/terminal.c \
	ui/server.c
ASM_SOURCES := kernel/entry.S drivers/gdt.S drivers/idt.S
C_OBJECTS := $(patsubst %.c,$(BUILD_DIR)/%.o,$(C_SOURCES))
ASM_OBJECTS := $(patsubst %.S,$(BUILD_DIR)/asm/%.o,$(ASM_SOURCES))
OBJECTS := $(C_OBJECTS) $(ASM_OBJECTS)
COMMON_OBJECTS := $(filter-out $(BUILD_DIR)/kernel/main.o $(BUILD_DIR)/asm/kernel/entry.o,$(OBJECTS))
TEXT_OBJECTS := $(COMMON_OBJECTS) $(BUILD_DIR)/kernel/main-text.o $(BUILD_DIR)/asm/kernel/entry-text.o

BASE_CFLAGS := -std=c11 -O2 -g -ffreestanding -fno-builtin -fno-stack-protector \
	-fno-pie -fno-pic -fno-asynchronous-unwind-tables -fno-unwind-tables \
	-m64 -mcmodel=small -mno-red-zone -mno-mmx -mno-sse -mno-sse2 \
	-Wall -Wextra -Werror
KERNEL_CFLAGS = $(BASE_CFLAGS) $(CFLAGS) -I.

.PHONY: all kernel text-kernel iso usb install-image run run-headless run-text test test-keyboard test-persistence test-ahci test-nvme test-nvme-4k test-recovery test-nvme-recovery test-nvme-4k-recovery test-atomic test-nvme-namespaces test-nvme-4k-namespaces test-install test-usb test-high-memory clean

all: $(BUILD_DIR)/lumos.iso

kernel: $(BUILD_DIR)/lumos.elf

text-kernel: $(BUILD_DIR)/lumos-text.elf

iso: $(BUILD_DIR)/lumos.iso $(BUILD_DIR)/lumos-text.iso

usb: $(BUILD_DIR)/lumos-usb.img

install-image: $(BUILD_DIR)/lumos-install.img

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

run: $(BUILD_DIR)/lumos.iso
	$(QEMU) -cdrom $(BUILD_DIR)/lumos.iso -m 128M -serial stdio -no-reboot

run-headless: $(BUILD_DIR)/lumos.iso
	$(QEMU) -cdrom $(BUILD_DIR)/lumos.iso -m 128M -display none -serial stdio -no-reboot

run-text: $(BUILD_DIR)/lumos-text.iso
	$(QEMU) -cdrom $(BUILD_DIR)/lumos-text.iso -m 128M -serial stdio -no-reboot

test: $(BUILD_DIR)/lumos.iso $(BUILD_DIR)/lumos-text.iso test-keyboard test-persistence test-ahci test-nvme test-nvme-4k test-recovery test-nvme-recovery test-nvme-4k-recovery test-atomic test-nvme-namespaces test-nvme-4k-namespaces test-install test-usb
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos.iso $(BUILD_DIR)/test-graphical.log 'GUI: OK'
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-text.log 'VGA text mode: OK'

test-keyboard: $(BUILD_DIR)/lumos.iso
	QEMU='$(QEMU)' python3 scripts/test-keyboard.py $(BUILD_DIR)/lumos.iso $(BUILD_DIR)/test-keyboard.log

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

test-nvme-namespaces: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-nvme-namespaces nvme2 namespaces

test-nvme-4k-namespaces: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' python3 scripts/test-persistence.py $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-nvme-4k-namespaces nvme4k2 namespaces

test-install: $(BUILD_DIR)/lumos-install.img
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos-install.img $(BUILD_DIR)/test-install.log 'GUI: OK' disk

test-usb: $(BUILD_DIR)/lumos-usb.img
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos-usb.img $(BUILD_DIR)/test-usb.log 'GUI: OK' disk

test-high-memory: $(BUILD_DIR)/lumos-text.iso
	QEMU='$(QEMU)' ./scripts/test-qemu.sh $(BUILD_DIR)/lumos-text.iso $(BUILD_DIR)/test-high-memory.log 'VGA text mode: OK' cdrom 4608M
	grep -F 'Paging: high memory access=1' $(BUILD_DIR)/test-high-memory.log

clean:
	rm -rf $(BUILD_DIR)

-include $(OBJECTS:.o=.d) $(BUILD_DIR)/kernel/main-text.d $(BUILD_DIR)/asm/kernel/entry-text.d
