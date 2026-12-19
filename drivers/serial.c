#include "serial.h"
#include "ports.h"
#include "../kernel/libc.h"

#define COM1_PORT 0x3F8

void serial_init(void) {
    outb(COM1_PORT + 1, 0x00);
    outb(COM1_PORT + 3, 0x80);
    outb(COM1_PORT + 0, 0x03);
    outb(COM1_PORT + 1, 0x00);
    outb(COM1_PORT + 3, 0x03);
    outb(COM1_PORT + 2, 0xC7);
    outb(COM1_PORT + 4, 0x0B);
}

void serial_putc(char character) {
    while ((inb(COM1_PORT + 5) & 0x20) == 0) {
    }
    outb(COM1_PORT, (uint8_t)character);
}

void serial_puts(const char *string) {
    while (*string != '\0') {
        if (*string == '\n') {
            serial_putc('\r');
        }
        serial_putc(*string);
        ++string;
    }
}

void serial_print_decimal(uint64_t value) {
    char buffer[21];
    print_decimal(buffer, value);
    serial_puts(buffer);
}

void serial_print_hexadecimal(uint64_t value) {
    char buffer[17];
    print_hexadecimal(buffer, value);
    serial_puts(buffer);
}
