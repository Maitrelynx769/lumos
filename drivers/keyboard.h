#ifndef LUMOS_KEYBOARD_H
#define LUMOS_KEYBOARD_H

enum keyboard_layout {
    KEYBOARD_LAYOUT_QWERTY = 0,
    KEYBOARD_LAYOUT_AZERTY = 1
};

void keyboard_init(void);
void keyboard_handle_interrupt(void);
int keyboard_getchar(void);
void keyboard_set_layout(int layout);
int keyboard_get_layout(void);
const char *keyboard_layout_name(void);

#endif
