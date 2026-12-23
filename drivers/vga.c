#include "vga.h"
#include "../kernel/libc.h"

#define VGA_WIDTH 80
#define VGA_HEIGHT 25
#define VGA_MEMORY 0xB8000

static volatile uint16_t *vga_memory = (volatile uint16_t *)(uintptr_t)VGA_MEMORY;
static size_t cursor;
static uint8_t color = 0x07;

static void scroll(void) {
    for (size_t row = 1; row < VGA_HEIGHT; ++row) {
        for (size_t column = 0; column < VGA_WIDTH; ++column) {
            vga_memory[(row - 1) * VGA_WIDTH + column] =
                vga_memory[row * VGA_WIDTH + column];
        }
    }
    for (size_t column = 0; column < VGA_WIDTH; ++column) {
        vga_memory[(VGA_HEIGHT - 1) * VGA_WIDTH + column] = (uint16_t)' ' | ((uint16_t)color << 8);
    }
    cursor = (VGA_HEIGHT - 1) * VGA_WIDTH;
}

void vga_init(void) {
    cursor = 0;
    vga_clear();
}

void vga_clear(void) {
    for (size_t index = 0; index < VGA_WIDTH * VGA_HEIGHT; ++index) {
        vga_memory[index] = (uint16_t)' ' | ((uint16_t)color << 8);
    }
    cursor = 0;
}

void vga_set_color(uint8_t foreground, uint8_t background) {
    color = (uint8_t)(foreground | (background << 4));
}

void vga_putc(char character) {
    if (character == '\n') {
        cursor = ((cursor / VGA_WIDTH) + 1) * VGA_WIDTH;
    } else if (character == '\r') {
        cursor = (cursor / VGA_WIDTH) * VGA_WIDTH;
    } else if (character == '\b') {
        if (cursor > 0) {
            --cursor;
            vga_memory[cursor] = (uint16_t)' ' | ((uint16_t)color << 8);
        }
    } else {
        vga_memory[cursor] = (uint8_t)character | ((uint16_t)color << 8);
        ++cursor;
    }
    if (cursor >= VGA_WIDTH * VGA_HEIGHT) {
        scroll();
    }
}

void vga_puts(const char *string) {
    while (*string != '\0') {
        vga_putc(*string);
        ++string;
    }
}
