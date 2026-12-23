#ifndef LUMOS_MOUSE_H
#define LUMOS_MOUSE_H

#include <stdint.h>
#include <stddef.h>

struct mouse_state {
    int x;
    int y;
    uint8_t buttons;
    int changed;
};

int mouse_init(int width, int height);
void mouse_handle_interrupt(void);
void mouse_handle_usb_report(const uint8_t *report, size_t length);
int mouse_usb_self_test(void);
void mouse_get_state(struct mouse_state *state);

#endif
