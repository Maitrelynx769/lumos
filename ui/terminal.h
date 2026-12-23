#ifndef LUMOS_TERMINAL_H
#define LUMOS_TERMINAL_H

#include <stddef.h>

#define TERMINAL_COLS 48
#define TERMINAL_ROWS 12

void terminal_init(void);
void terminal_clear(void);
void terminal_putc(char character);
void terminal_write(const void *data, size_t length);
char terminal_get_cell(size_t row, size_t column);
int terminal_is_dirty(void);
void terminal_clear_dirty(void);

#endif
