#include "keyboard.h"
#include "pic.h"
#include "ports.h"

#define KEYBOARD_DATA 0x60
#define KEYBOARD_STATUS 0x64
#define KEYBOARD_BUFFER_SIZE 128

static volatile uint8_t buffer[KEYBOARD_BUFFER_SIZE];
static volatile uint32_t head;
static volatile uint32_t tail;
static int extended;

static const char keymap[128] = {
    [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4',
    [0x06] = '5', [0x07] = '6', [0x08] = '7', [0x09] = '8',
    [0x0A] = '9', [0x0B] = '0', [0x0C] = '-', [0x0D] = '=',
    [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r',
    [0x14] = 't', [0x15] = 'y', [0x16] = 'u', [0x17] = 'i',
    [0x18] = 'o', [0x19] = 'p', [0x1A] = '[', [0x1B] = ']',
    [0x1C] = '\n', [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd',
    [0x21] = 'f', [0x22] = 'g', [0x23] = 'h', [0x24] = 'j',
    [0x25] = 'k', [0x26] = 'l', [0x27] = ';', [0x28] = '\'',
    [0x29] = '`', [0x2B] = '\\', [0x2C] = 'z', [0x2D] = 'x',
    [0x2E] = 'c', [0x2F] = 'v', [0x30] = 'b', [0x31] = 'n',
    [0x32] = 'm', [0x33] = ',', [0x34] = '.', [0x35] = '/',
    [0x39] = ' '
};

void keyboard_init(void) {
    while ((inb(KEYBOARD_STATUS) & 1) != 0) {
        (void)inb(KEYBOARD_DATA);
    }
    head = 0;
    tail = 0;
    extended = 0;
    pic_enable_irq(1);
}

static void push_character(char character) {
    uint32_t next = (head + 1) % KEYBOARD_BUFFER_SIZE;
    if (next == tail) {
        return;
    }
    buffer[head] = (uint8_t)character;
    head = next;
}

void keyboard_handle_interrupt(void) {
    uint8_t scancode = inb(KEYBOARD_DATA);
    if (scancode == 0xE0) {
        extended = 1;
        return;
    }
    if (extended) {
        extended = 0;
        return;
    }
    if ((scancode & 0x80) != 0 || scancode >= 128) {
        return;
    }
    char character = keymap[scancode];
    if (character != 0) {
        push_character(character);
    }
}

int keyboard_getchar(void) {
    if (head == tail) {
        return -1;
    }
    uint8_t character = buffer[tail];
    tail = (tail + 1) % KEYBOARD_BUFFER_SIZE;
    return character;
}
