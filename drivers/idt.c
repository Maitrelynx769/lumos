#include "idt.h"
#include "gdt.h"
#include "pic.h"
#include "serial.h"
#include "timer.h"
#include "keyboard.h"
#include "mouse.h"
#include "vga.h"
#include "../kernel/scheduler.h"
#include "../kernel/libc.h"

struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t type_attributes;
    uint16_t offset_middle;
    uint32_t offset_high;
    uint32_t reserved;
} __attribute__((packed));

struct idt_descriptor {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

extern void (*isr_stub_table[256])(void);

static struct idt_entry entries[256] __attribute__((aligned(16)));
static struct idt_descriptor descriptor;

static void set_gate(size_t vector, void (*handler)(void)) {
    uint64_t address = (uint64_t)(uintptr_t)handler;
    entries[vector].offset_low = (uint16_t)(address & 0xFFFF);
    entries[vector].selector = GDT_KERNEL_CODE_SELECTOR;
    entries[vector].ist = 0;
    entries[vector].type_attributes = 0x8E;
    entries[vector].offset_middle = (uint16_t)((address >> 16) & 0xFFFF);
    entries[vector].offset_high = (uint32_t)(address >> 32);
    entries[vector].reserved = 0;
}

void idt_init(void) {
    memset(entries, 0, sizeof(entries));
    for (size_t vector = 0; vector < 256; ++vector) {
        set_gate(vector, isr_stub_table[vector]);
    }
    descriptor.limit = (uint16_t)(sizeof(entries) - 1);
    descriptor.base = (uint64_t)(uintptr_t)&entries;
    __asm__ volatile("lidt %0" : : "m"(descriptor) : "memory");
}

static void exception_puts(const char *string) {
    serial_puts(string);
    vga_puts(string);
}

static void exception_print_decimal(uint64_t value) {
    char buffer[21];
    print_decimal(buffer, value);
    exception_puts(buffer);
}

static void exception_print_hexadecimal(uint64_t value) {
    char buffer[17];
    print_hexadecimal(buffer, value);
    exception_puts(buffer);
}

void isr_handler(struct interrupt_frame *frame) {
    if (frame->vector == 3) {
        serial_puts("IDT: breakpoint int3 handled\n");
        return;
    }
    if (frame->vector == 32) {
        timer_tick();
        pic_send_eoi(0);
        scheduler_handle_interrupt(frame);
        return;
    }
    if (frame->vector == 33) {
        keyboard_handle_interrupt();
        pic_send_eoi(1);
        return;
    }
    if (frame->vector == 44) {
        mouse_handle_interrupt();
        pic_send_eoi(12);
        return;
    }
    if (frame->vector >= 32 && frame->vector < 48) {
        pic_send_eoi((uint8_t)(frame->vector - 32));
        return;
    }
    uint64_t cr2 = 0;
    if (frame->vector == 14) {
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    }
    int recovery = scheduler_handle_user_fault(frame, cr2);
    if (recovery != 0) {
        exception_puts("\nPROCESS FAULT HANDLED\n");
        if (recovery == 2) {
            exception_puts("watchdog stopped faulty process\n");
        } else {
            exception_puts("process restarted\n");
        }
        return;
    }
    exception_puts("\nKERNEL EXCEPTION\n");
    exception_puts("vector=");
    exception_print_decimal(frame->vector);
    exception_puts(" error=0x");
    exception_print_hexadecimal(frame->error_code);
    if (frame->vector == 14) {
        exception_puts(" CR2=0x");
        exception_print_hexadecimal(cr2);
    }
    exception_puts(" RIP=0x");
    exception_print_hexadecimal(frame->rip);
    exception_puts("\nSystem halted; recovery requires a process context.\n");
    for (;;) {
        __asm__ volatile("cli; hlt");
    }
}
