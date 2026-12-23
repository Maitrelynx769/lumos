#ifndef LUMOS_LIBC_H
#define LUMOS_LIBC_H

#include <stddef.h>
#include <stdint.h>

void *memset(void *destination, int value, size_t count);
void *memcpy(void *destination, const void *source, size_t count);
void *memmove(void *destination, const void *source, size_t count);
size_t strlen(const char *string);
int strcmp(const char *left, const char *right);
void print_decimal(char *buffer, uint64_t value);
void print_hexadecimal(char *buffer, uint64_t value);

#endif
