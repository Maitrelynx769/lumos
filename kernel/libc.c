#include "libc.h"

void *memset(void *destination, int value, size_t count) {
    uint8_t *bytes = destination;
    for (size_t index = 0; index < count; ++index) {
        bytes[index] = (uint8_t)value;
    }
    return destination;
}

void *memcpy(void *destination, const void *source, size_t count) {
    uint8_t *output = destination;
    const uint8_t *input = source;
    for (size_t index = 0; index < count; ++index) {
        output[index] = input[index];
    }
    return destination;
}

void *memmove(void *destination, const void *source, size_t count) {
    uint8_t *output = destination;
    const uint8_t *input = source;
    if (output < input) {
        for (size_t index = 0; index < count; ++index) {
            output[index] = input[index];
        }
    } else if (output > input) {
        for (size_t index = count; index > 0; --index) {
            output[index - 1] = input[index - 1];
        }
    }
    return destination;
}

size_t strlen(const char *string) {
    size_t length = 0;
    while (string[length] != '\0') {
        ++length;
    }
    return length;
}

int strcmp(const char *left, const char *right) {
    while (*left != '\0' && *left == *right) {
        ++left;
        ++right;
    }
    return (uint8_t)*left - (uint8_t)*right;
}

void print_decimal(char *buffer, uint64_t value) {
    char reversed[20];
    size_t length = 0;
    do {
        reversed[length++] = (char)('0' + value % 10);
        value /= 10;
    } while (value != 0);
    for (size_t index = 0; index < length; ++index) {
        buffer[index] = reversed[length - index - 1];
    }
    buffer[length] = '\0';
}

void print_hexadecimal(char *buffer, uint64_t value) {
    static const char digits[] = "0123456789ABCDEF";
    for (size_t index = 0; index < 16; ++index) {
        unsigned shift = (unsigned)(15 - index) * 4;
        buffer[index] = digits[(value >> shift) & 0xF];
    }
    buffer[16] = '\0';
}
