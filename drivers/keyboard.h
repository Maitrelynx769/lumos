#ifndef LUMOS_KEYBOARD_H
#define LUMOS_KEYBOARD_H

#include <stddef.h>
#include <stdint.h>

enum keyboard_layout {
    KEYBOARD_LAYOUT_QWERTY = 0,
    KEYBOARD_LAYOUT_AZERTY = 1
};

void keyboard_init(void);
void keyboard_handle_interrupt(void);
int keyboard_getchar(void);
void keyboard_set_layout(int layout);
int keyboard_get_layout(void);
void keyboard_handle_usb_report(const uint8_t *report, size_t length);
int keyboard_usb_self_test(void);
const char *keyboard_layout_name(void);

#endif
