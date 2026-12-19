#ifndef LUMOS_VGA_H
#define LUMOS_VGA_H

#include <stdint.h>

void vga_init(void);
void vga_clear(void);
void vga_putc(char character);
void vga_puts(const char *string);
void vga_set_color(uint8_t foreground, uint8_t background);

#endif
