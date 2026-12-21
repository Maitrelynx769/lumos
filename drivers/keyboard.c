#include "keyboard.h"
#include "../kernel/libc.h"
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
static uint8_t previous_keys[6];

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
    memset(previous_keys, 0, sizeof(previous_keys));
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
    memset(previous_keys, 0, sizeof(previous_keys));
}

int keyboard_get_layout(void) {
    return layout;
}

const char *keyboard_layout_name(void) {
    return layout == KEYBOARD_LAYOUT_AZERTY ? "AZERTY" : "QWERTY";
}

static void handle_scancode(uint8_t scancode) {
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

void keyboard_handle_interrupt(void) {
    handle_scancode(inb(KEYBOARD_DATA));
}

static int hid_to_scancode(uint8_t usage) {
    switch (usage) {
        case 0x04: return 0x1E;
        case 0x05: return 0x30;
        case 0x06: return 0x2E;
        case 0x07: return 0x20;
        case 0x08: return 0x12;
        case 0x09: return 0x21;
        case 0x0A: return 0x22;
        case 0x0B: return 0x23;
        case 0x0C: return 0x17;
        case 0x0D: return 0x24;
        case 0x0E: return 0x25;
        case 0x0F: return 0x26;
        case 0x10: return 0x32;
        case 0x11: return 0x31;
        case 0x12: return 0x18;
        case 0x13: return 0x19;
        case 0x14: return 0x10;
        case 0x15: return 0x13;
        case 0x16: return 0x1F;
        case 0x17: return 0x14;
        case 0x18: return 0x16;
        case 0x19: return 0x2F;
        case 0x1A: return 0x11;
        case 0x1B: return 0x2D;
        case 0x1C: return 0x15;
        case 0x1D: return 0x2C;
        case 0x1E: return 0x02;
        case 0x1F: return 0x03;
        case 0x20: return 0x04;
        case 0x21: return 0x05;
        case 0x22: return 0x06;
        case 0x23: return 0x07;
        case 0x24: return 0x08;
        case 0x25: return 0x09;
        case 0x26: return 0x0A;
        case 0x27: return 0x0B;
        case 0x28: return 0x1C;
        case 0x29: return 0x01;
        case 0x2A: return 0x0E;
        case 0x2B: return 0x0F;
        case 0x2C: return 0x39;
        case 0x2D: return 0x0C;
        case 0x2E: return 0x0D;
        case 0x2F: return 0x1A;
        case 0x30: return 0x1B;
        case 0x31: return 0x2B;
        case 0x32: return 0x2B;
        case 0x33: return 0x27;
        case 0x34: return 0x28;
        case 0x35: return 0x29;
        case 0x36: return 0x33;
        case 0x37: return 0x34;
        case 0x38: return 0x35;
        case 0x39: return 0x3A;
        case 0x3A: return 0x3B;
        case 0x3B: return 0x3C;
        case 0x3C: return 0x3D;
        case 0x3D: return 0x3E;
        case 0x3E: return 0x3F;
        case 0x3F: return 0x40;
        case 0x40: return 0x41;
        case 0x41: return 0x42;
        case 0x42: return 0x43;
        case 0x43: return 0x44;
        case 0x44: return 0x57;
        case 0x45: return 0x58;
        case 0x49: return 0x45;
        case 0x4A: return 0x35;
        case 0x4B: return 0x37;
        case 0x4C: return 0x4A;
        case 0x4D: return 0x4E;
        case 0x4E: return 0x1C;
        case 0x4F: return 0x4F;
        case 0x50: return 0x50;
        case 0x51: return 0x51;
        case 0x52: return 0x4B;
        case 0x53: return 0x4C;
        case 0x54: return 0x4D;
        case 0x55: return 0x47;
        case 0x56: return 0x48;
        case 0x57: return 0x49;
        case 0x58: return 0x52;
        case 0x59: return 0x53;
        default: return -1;
    }
}

static int key_in_report(uint8_t key, const uint8_t *keys, size_t count) {
    size_t index;
    for (index = 0; index < count; ++index) {
        if (keys[index] == key) {
            return 1;
        }
    }
    return 0;
}

void keyboard_handle_usb_report(const uint8_t *report, size_t length) {
    uint8_t current[6] = {0};
    size_t count;
    size_t index;

    if (report == 0 || length < 3) {
        return;
    }
    shift = (report[0] & 0x22) != 0;
    count = length - 2;
    if (count > 6) {
        count = 6;
    }
    for (index = 0; index < count; ++index) {
        current[index] = report[index + 2];
    }
    for (index = 0; index < 6; ++index) {
        uint8_t old_key = previous_keys[index];
        if (old_key != 0 && !key_in_report(old_key, current, count)) {
            int scancode = hid_to_scancode(old_key);
            if (scancode >= 0) {
                handle_scancode((uint8_t)(scancode | 0x80));
            }
        }
    }
    for (index = 0; index < count; ++index) {
        uint8_t usage = current[index];
        int scancode;
        if (usage == 0 || key_in_report(usage, previous_keys, 6)) {
            continue;
        }
        scancode = hid_to_scancode(usage);
        if (scancode >= 0) {
            handle_scancode((uint8_t)scancode);
        }
    }
    for (index = 0; index < 6; ++index) {
        previous_keys[index] = current[index];
    }
}

int keyboard_usb_self_test(void) {
    uint8_t press[8] = {0};
    uint8_t release[8] = {0};
    uint8_t shifted[8] = {0};
    int character;

    head = 0;
    tail = 0;
    extended = 0;
    shift = 0;
    memset(previous_keys, 0, sizeof(previous_keys));
    press[2] = 0x04;
    keyboard_handle_usb_report(press, sizeof(press));
    character = keyboard_getchar();
    if (character != 'a') {
        return -1;
    }
    keyboard_handle_usb_report(release, sizeof(release));
    shifted[0] = 0x02;
    shifted[2] = 0x04;
    keyboard_handle_usb_report(shifted, sizeof(shifted));
    character = keyboard_getchar();
    if (character != 'A') {
        return -1;
    }
    keyboard_handle_usb_report(release, sizeof(release));
    head = 0;
    tail = 0;
    shift = 0;
    memset(previous_keys, 0, sizeof(previous_keys));
    return 0;
}

int keyboard_getchar(void) {
    if (head == tail) {
        return -1;
    }
    uint8_t character = buffer[tail];
    tail = (tail + 1) % KEYBOARD_BUFFER_SIZE;
    return character;
}
