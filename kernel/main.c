#include <stdint.h>
#include "multiboot2.h"
#include "physical_memory.h"
#include "paging.h"
#include "heap.h"
#include "scheduler.h"
#include "accounts.h"
#include "shell.h"
#include "../fs/ramfs.h"
#include "../fs/diskfs.h"
#include "../drivers/framebuffer.h"
#include "../drivers/block.h"
#include "../ui/server.h"
#include "../drivers/gdt.h"
#include "../drivers/idt.h"
#include "../drivers/pic.h"
#include "../drivers/timer.h"
#include "../drivers/keyboard.h"
#include "../drivers/driver.h"
#include "../drivers/pci.h"
#include "../drivers/usb.h"
#include "../drivers/uhci.h"
#include "../drivers/usb_hid.h"
#include "../drivers/serial.h"
#include "../drivers/vga.h"

static void halt_cpu(void) {
    for (;;) {
        __asm__ volatile("cli; hlt");
    }
}

static void idle_task(void) {
    for (;;) {
        __asm__ volatile("pause");
    }
}

static int wait_for_scheduler(void) {
    uint64_t start = timer_ticks();
    while (timer_ticks() - start < 300) {
        if (scheduler_task_runs(1) > 0 && scheduler_task_runs(2) > 0 && scheduler_switches() > 2) {
            return 0;
        }
        __asm__ volatile("hlt");
    }
    return -1;
}

void kmain(uint32_t magic, uint32_t information) {
    serial_init();
    vga_init();
    serial_puts("LUMOS boot: stable QEMU profile\n");
    vga_set_color(0x0F, 0x01);
    vga_puts("LUMOS / STABLE QEMU\n");
    vga_puts("Long mode 64 bits / Multiboot2\n");

    if (magic != MULTIBOOT2_BOOTLOADER_MAGIC) {
        serial_puts("Invalid Multiboot2 boot magic\n");
        halt_cpu();
    }
    serial_puts("Multiboot2: boot information received\n");
    vga_puts("Initialisation VGA texte...\n");

    gdt_init();
    serial_puts("GDT: kernel code/data selectors installed\n");
    pic_init();
    idt_init();
    serial_puts("IDT: 256 gates installed\n");
#ifdef LUMOS_EXCEPTION_TEST
    __asm__ volatile(
        "movabs $0x0000010000000000, %%rax\n\t"
        "movq (%%rax), %%rax"
        :
        :
        : "rax", "memory");
#endif
    serial_puts("Paging: 4-level identity map, first 4 GiB\n");

    int memory_status = physical_memory_init(information);
    serial_puts("Physical memory: init status=");
    serial_print_decimal((uint64_t)memory_status);
    serial_puts(", free pages=");
    serial_print_decimal(physical_free_page_count());
    serial_putc('\n');
    if (memory_status != 0) {
        serial_puts("Physical memory: initialization failed\n");
        halt_cpu();
    }
    if (physical_memory_self_test() != 0) {
        serial_puts("Physical memory: self-test failed\n");
        halt_cpu();
    }
    serial_puts("Physical memory: self-test OK\n");

    if (paging_init() != 0) {
        serial_puts("Paging: high memory mapping failed\n");
        halt_cpu();
    }
    if (paging_self_test() != 0) {
        serial_puts("Paging: self-test failed\n");
        halt_cpu();
    }
    serial_puts("Paging: self-test OK\n");
    serial_puts("Paging: high memory access=");
    serial_print_decimal(paging_high_memory_tested() ? 1 : 0);
    serial_putc('\n');
#ifdef LUMOS_PROCESS_TEST
    if (paging_process_self_test() != 0) {
        serial_puts("Paging: process isolation self-test failed\n");
        halt_cpu();
    }
    serial_puts("Paging: process isolation self-test OK\n");
#endif

    heap_init();
    if (heap_self_test() != 0) {
        serial_puts("Heap: self-test failed\n");
        halt_cpu();
    }
    serial_puts("Heap: self-test OK, slab pages=");
    serial_print_decimal(heap_allocated_page_count());
    serial_putc('\n');

    if (accounts_init() != 0 || accounts_self_test() != 0) {
        serial_puts("Accounts: initialization or self-test failed\n");
        halt_cpu();
    }
    serial_puts("Accounts: self-test OK\n");

    driver_framework_init();
    if (pci_init() != 0 || usb_init() != 0 || uhci_init() != 0 || usb_hid_init() != 0) {
        serial_puts("Drivers: framework initialization failed\n");
        halt_cpu();
    }
    if (driver_rescan() != 0) {
        serial_puts("Drivers: rescan reported errors\n");
    }
    serial_puts("USB HID: bound=");
    serial_print_decimal(usb_hid_bound_count());
    serial_putc('\n');

    if (ramfs_init() != 0) {
        serial_puts("RAMFS: initialization failed\n");
        halt_cpu();
    }
    if (ramfs_self_test() != 0) {
        serial_puts("RAMFS: self-test failed\n");
        halt_cpu();
    }
    serial_puts("RAMFS: self-test OK\n");

    int diskfs_status = diskfs_init();
    serial_puts("Block backend: ");
    serial_puts(block_backend_name());
    serial_putc('\n');
    vga_puts("Block backend: ");
    vga_puts(block_backend_name());
    vga_putc('\n');
    serial_puts("DiskFS: ");
    if (diskfs_status == 1) {
        serial_puts("mounted, persistent files loaded\n");
    } else if (diskfs_status == 0) {
        serial_puts("no formatted data disk; RAMFS only\n");
    } else {
        serial_puts("error; use 'format confirm' to initialize a data disk\n");
    }

    scheduler_init();
    if (scheduler_create_task(idle_task) < 0 || scheduler_create_task(idle_task) < 0) {
        serial_puts("Scheduler: task creation failed\n");
        halt_cpu();
    }
#ifdef LUMOS_PROCESS_TEST
#ifdef LUMOS_RECOVERY_TEST
    static const uint8_t user_code[] = {
        0x48, 0xB8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00,
        0x48, 0x8B, 0x00, 0xF3, 0x90, 0xEB, 0xFC
    };
#else
    static const uint8_t user_code[] = {0xF3, 0x90, 0xEB, 0xFC};
#endif
    if (scheduler_create_user_task(user_code, sizeof(user_code)) < 0) {
        serial_puts("Process: user task creation failed\n");
        halt_cpu();
    }
    serial_puts("Process: user task created\n");
#endif
    keyboard_init();
    if (usb_hid_self_test() != 0) {
        serial_puts("USB HID: synthetic self-test failed\n");
        halt_cpu();
    }
    serial_puts("USB HID: synthetic self-test OK\n");
    if (timer_init(100) != 0) {
        serial_puts("Timer: initialization failed\n");
        halt_cpu();
    }
    serial_puts("Scheduler: two tasks created, PIT at 100 Hz\n");

    __asm__ volatile("sti");
    __asm__ volatile("int3");
    serial_puts("Interrupts: enabled, PIC masked, int3 returned\n");

    if (wait_for_scheduler() != 0) {
        serial_puts("Scheduler: preemptive switch failed\n");
        halt_cpu();
    }
    serial_puts("Scheduler: preemptive switch OK, switches=");
    serial_print_decimal(scheduler_switches());
    serial_putc('\n');

#ifndef LUMOS_TEXT_MODE
    struct framebuffer_info framebuffer;
    int framebuffer_status = multiboot2_find_framebuffer(information, &framebuffer);
    if (framebuffer_status == 1 && framebuffer.memory_model == MULTIBOOT2_FRAMEBUFFER_EGA_TEXT) {
        serial_puts("Video: EGA text fallback\n");
        serial_puts("VGA text mode: OK\n");
        vga_puts("VGA text mode: OK\n");
    } else if (framebuffer_status == 1) {
        serial_puts("Framebuffer: ");
        serial_print_decimal(framebuffer.width);
        serial_putc('x');
        serial_print_decimal(framebuffer.height);
        serial_putc('x');
        serial_print_decimal(framebuffer.bpp);
        serial_putc('\n');
        if (framebuffer_init(&framebuffer) == 0) {
            __asm__ volatile("cli");
            int gui_status = ui_server_init((int)framebuffer.width, (int)framebuffer.height);
            __asm__ volatile("sti");
            if (gui_status == 0) {
                serial_puts("GUI: OK\n");
                vga_puts("GUI: OK\n");
            } else {
                serial_puts("GUI: initialization failed\n");
                vga_puts("GUI: initialization failed\n");
            }
        } else {
            serial_puts("Framebuffer format unsupported\n");
            vga_puts("Framebuffer format unsupported\n");
        }
    } else {
        serial_puts("Framebuffer response missing\n");
        vga_puts("Framebuffer response missing\n");
    }
#else
    struct framebuffer_info framebuffer;
    int framebuffer_status = multiboot2_find_framebuffer(information, &framebuffer);
    if (framebuffer_status != 1 || framebuffer.memory_model != MULTIBOOT2_FRAMEBUFFER_EGA_TEXT) {
        serial_puts("Expected an EGA text video tag\n");
        halt_cpu();
    }
    serial_puts("Video: EGA text at 0xB8000\n");
    serial_puts("VGA text mode: OK\n");
    vga_puts("VGA text mode: OK\n");
#endif

    vga_puts("Lumos stable QEMU profile is running.\n");
    serial_puts("Lumos stable QEMU profile is running.\n");
    serial_puts("Keyboard: ready\n");
    shell_run();
}
