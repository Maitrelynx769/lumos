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
static int shift;
static int layout;

static const char keymap_qwerty[128] = {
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

static const char keymap_qwerty_shift[128] = {
    [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$',
    [0x06] = '%', [0x07] = '^', [0x08] = '&', [0x09] = '*',
    [0x0A] = '(', [0x0B] = ')', [0x0C] = '_', [0x0D] = '+',
    [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R',
    [0x14] = 'T', [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I',
    [0x18] = 'O', [0x19] = 'P', [0x1A] = '{', [0x1B] = '}',
    [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F',
    [0x22] = 'G', [0x23] = 'H', [0x24] = 'J', [0x25] = 'K',
    [0x26] = 'L', [0x27] = ':', [0x28] = '"', [0x29] = '~',
    [0x2B] = '|', [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C',
    [0x2F] = 'V', [0x30] = 'B', [0x31] = 'N', [0x32] = 'M',
    [0x33] = '<', [0x34] = '>', [0x35] = '?'
};

static const char keymap_azerty[128] = {
    [0x02] = '&', [0x04] = '"', [0x05] = '\'', [0x06] = '(',
    [0x07] = '-', [0x09] = '!', [0x0C] = ')', [0x0D] = '=',
    [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'a', [0x11] = 'z', [0x12] = 'e', [0x13] = 'r',
    [0x14] = 't', [0x15] = 'y', [0x16] = 'u', [0x17] = 'i',
    [0x18] = 'o', [0x19] = 'p', [0x1A] = '^', [0x1B] = '$',
    [0x1C] = '\n', [0x1E] = 'q', [0x1F] = 's', [0x20] = 'd',
    [0x21] = 'f', [0x22] = 'g', [0x23] = 'h', [0x24] = 'j',
    [0x25] = 'k', [0x26] = 'l', [0x27] = 'm', [0x2B] = '*',
    [0x2C] = 'w', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v',
    [0x30] = 'b', [0x31] = 'n', [0x32] = ',', [0x33] = '?',
    [0x34] = '.', [0x35] = '/', [0x39] = ' '
};

static const char keymap_azerty_shift[128] = {
    [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4',
    [0x06] = '5', [0x07] = '6', [0x08] = '7', [0x09] = '8',
    [0x0A] = '9', [0x0B] = '0', [0x0D] = '+',
    [0x10] = 'A', [0x11] = 'Z', [0x12] = 'E', [0x13] = 'R',
    [0x14] = 'T', [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I',
    [0x18] = 'O', [0x19] = 'P', [0x1E] = 'Q', [0x1F] = 'S',
    [0x20] = 'D', [0x21] = 'F', [0x22] = 'G', [0x23] = 'H',
    [0x24] = 'J', [0x25] = 'K', [0x26] = 'L', [0x27] = 'M',
    [0x2C] = 'W', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V',
    [0x30] = 'B', [0x31] = 'N'
};

void keyboard_init(void) {
    while ((inb(KEYBOARD_STATUS) & 1) != 0) {
        (void)inb(KEYBOARD_DATA);
    }
    head = 0;
    tail = 0;
    extended = 0;
    shift = 0;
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

void keyboard_set_layout(int new_layout) {
    if (new_layout != KEYBOARD_LAYOUT_QWERTY && new_layout != KEYBOARD_LAYOUT_AZERTY) {
        return;
    }
    layout = new_layout;
    shift = 0;
    head = 0;
    tail = 0;
}

int keyboard_get_layout(void) {
    return layout;
}

const char *keyboard_layout_name(void) {
    return layout == KEYBOARD_LAYOUT_AZERTY ? "AZERTY" : "QWERTY";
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
    if (scancode == 0x2A || scancode == 0x36) {
        shift = 1;
        return;
    }
    if (scancode == 0xAA || scancode == 0xB6) {
        shift = 0;
        return;
    }
    if (scancode >= 0x3B && scancode <= 0x3E) {
        push_character((char)(scancode - 0x3A));
        return;
    }
    if ((scancode & 0x80) != 0 || scancode >= 128) {
        return;
    }
    const char *normal_map = layout == KEYBOARD_LAYOUT_AZERTY ? keymap_azerty : keymap_qwerty;
    const char *shift_map = layout == KEYBOARD_LAYOUT_AZERTY ? keymap_azerty_shift : keymap_qwerty_shift;
    char character = shift && shift_map[scancode] != 0 ? shift_map[scancode] : normal_map[scancode];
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
