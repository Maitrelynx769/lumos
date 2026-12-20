#include "console.h"
#include "libc.h"
#include "../drivers/serial.h"
#include "../drivers/vga.h"
#include "../ui/terminal.h"

void console_putc(char character) {
    vga_putc(character);
    terminal_putc(character);
    if (character == '\n') {
        serial_putc('\r');
    }
    serial_putc(character);
}

void console_write(const void *data, size_t length) {
    if (data == 0) {
        return;
    }
    const char *bytes = data;
    for (size_t index = 0; index < length; ++index) {
        console_putc(bytes[index]);
    }
}

void console_puts(const char *string) {
    if (string != 0) {
        console_write(string, strlen(string));
    }
}

void console_print_decimal(uint64_t value) {
    char buffer[21];
    print_decimal(buffer, value);
    console_puts(buffer);
}

void console_clear(void) {
    vga_clear();
    terminal_clear();
    serial_puts("\033[2J\033[H");
}
