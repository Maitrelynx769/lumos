#ifndef LUMOS_KEYBOARD_H
#define LUMOS_KEYBOARD_H

void keyboard_init(void);
void keyboard_handle_interrupt(void);
int keyboard_getchar(void);

#endif
