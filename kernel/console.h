#ifndef LUMOS_CONSOLE_H
#define LUMOS_CONSOLE_H

#include <stddef.h>
#include <stdint.h>

void console_putc(char character);
void console_puts(const char *string);
void console_write(const void *data, size_t length);
void console_print_decimal(uint64_t value);
void console_clear(void);
void console_set_display_enabled(int enabled);
int console_display_enabled(void);

#endif
