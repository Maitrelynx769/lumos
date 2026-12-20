#ifndef LUMOS_MOUSE_H
#define LUMOS_MOUSE_H

#include <stdint.h>

struct mouse_state {
    int x;
    int y;
    uint8_t buttons;
    int changed;
};

int mouse_init(int width, int height);
void mouse_handle_interrupt(void);
void mouse_get_state(struct mouse_state *state);

#endif
