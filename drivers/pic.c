#include "pic.h"
#include "ports.h"

#define PIC1_COMMAND 0x20
#define PIC1_DATA 0x21
#define PIC2_COMMAND 0xA0
#define PIC2_DATA 0xA1

void pic_init(void) {
    outb(PIC1_COMMAND, 0x11);
    io_wait();
    outb(PIC2_COMMAND, 0x11);
    io_wait();
    outb(PIC1_DATA, 0x20);
    io_wait();
    outb(PIC2_DATA, 0x28);
    io_wait();
    outb(PIC1_DATA, 0x04);
    io_wait();
    outb(PIC2_DATA, 0x02);
    io_wait();
    outb(PIC1_DATA, 0x01);
    io_wait();
    outb(PIC2_DATA, 0x01);
    io_wait();
    outb(PIC1_DATA, 0xFF);
    outb(PIC2_DATA, 0xFF);
}

static void set_irq_mask(uint8_t irq, int masked) {
    uint16_t port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    uint8_t bit = (uint8_t)(irq % 8);
    uint8_t value = inb(port);
    if (masked) {
        value |= (uint8_t)(1U << bit);
    } else {
        value &= (uint8_t)~(1U << bit);
    }
    outb(port, value);
}

void pic_enable_irq(uint8_t irq) {
    if (irq >= 8) {
        set_irq_mask(2, 0);
    }
    set_irq_mask(irq, 0);
}

void pic_disable_irq(uint8_t irq) {
    set_irq_mask(irq, 1);
}

void pic_send_eoi(uint8_t irq) {
    if (irq >= 8) {
        outb(PIC2_COMMAND, 0x20);
    }
    outb(PIC1_COMMAND, 0x20);
}
