#ifndef LUMOS_SERIAL_H
#define LUMOS_SERIAL_H

#include <stdint.h>

void serial_init(void);
void serial_putc(char character);
void serial_puts(const char *string);
void serial_print_decimal(uint64_t value);
void serial_print_hexadecimal(uint64_t value);

#endif
