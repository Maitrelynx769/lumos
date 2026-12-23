#include "mouse.h"
#include "pic.h"
#include "ports.h"

#define CONTROLLER_DATA 0x60
#define CONTROLLER_STATUS 0x64
#define CONTROLLER_COMMAND 0x64
#define CONTROLLER_INPUT_FULL 0x02
#define CONTROLLER_OUTPUT_FULL 0x01
#define MOUSE_IRQ 12

static uint8_t packet[3];
static uint32_t packet_index;
static int screen_width;
static int screen_height;
static int cursor_x;
static int cursor_y;
static uint8_t buttons;
static int changed;
static int discard_ack;

static int signed_byte(uint8_t value) {
    return value < 128 ? (int)value : (int)value - 256;
}

static void clamp_cursor(void) {
    if (cursor_x < 0) {
        cursor_x = 0;
    } else if (cursor_x >= screen_width) {
        cursor_x = screen_width - 1;
    }
    if (cursor_y < 0) {
        cursor_y = 0;
    } else if (cursor_y >= screen_height) {
        cursor_y = screen_height - 1;
    }
}

static void process_packet(void) {
    if ((packet[0] & 0xC0) == 0) {
        cursor_x += signed_byte(packet[1]);
        cursor_y -= signed_byte(packet[2]);
        clamp_cursor();
    }
    buttons = packet[0] & 0x07;
    changed = 1;
}

static void feed_byte(uint8_t value) {
    if (packet_index == 0 && (value & 0x08) == 0) {
        return;
    }
    packet[packet_index++] = value;
    if (packet_index == 3) {
        process_packet();
        packet_index = 0;
    }
}

static int self_test(void) {
    screen_width = 100;
    screen_height = 100;
    cursor_x = 50;
    cursor_y = 50;
    buttons = 0;
    packet_index = 0;
    changed = 0;
    feed_byte(0x08);
    feed_byte(0xFE);
    feed_byte(0xFE);
    if (cursor_x != 48 || cursor_y != 52 || !changed) {
        return -1;
    }
    feed_byte(0x09);
    feed_byte(0x01);
    feed_byte(0xFE);
    if (cursor_x != 49 || cursor_y != 54 || buttons != 1) {
        return -1;
    }
    feed_byte(0xC8);
    feed_byte(0x0A);
    feed_byte(0x0A);
    if (cursor_x != 49 || cursor_y != 54 || buttons != 0) {
        return -1;
    }
    return 0;
}

static int wait_input_clear(void) {
    for (uint32_t attempt = 0; attempt < 100000; ++attempt) {
        if ((inb(CONTROLLER_STATUS) & CONTROLLER_INPUT_FULL) == 0) {
            return 0;
        }
    }
    return -1;
}

static int wait_output_full(void) {
    for (uint32_t attempt = 0; attempt < 100000; ++attempt) {
        if ((inb(CONTROLLER_STATUS) & CONTROLLER_OUTPUT_FULL) != 0) {
            return 0;
        }
    }
    return -1;
}

static int controller_write(uint8_t value) {
    if (wait_input_clear() != 0) {
        return -1;
    }
    outb(CONTROLLER_COMMAND, value);
    return 0;
}

static int read_data(uint8_t *value) {
    if (wait_output_full() != 0) {
        return -1;
    }
    *value = inb(CONTROLLER_DATA);
    return 0;
}

static int device_write(uint8_t value) {
    uint8_t acknowledgement;
    if (controller_write(0xD4) != 0 || wait_input_clear() != 0) {
        return -1;
    }
    outb(CONTROLLER_DATA, value);
    if (read_data(&acknowledgement) != 0 || acknowledgement != 0xFA) {
        return -1;
    }
    return 0;
}

int mouse_init(int width, int height) {
    if (width <= 0 || height <= 0 || self_test() != 0) {
        return -1;
    }
    screen_width = width;
    screen_height = height;
    cursor_x = width / 2;
    cursor_y = height / 2;
    buttons = 0;
    changed = 0;
    packet_index = 0;
    for (int attempt = 0; attempt < 32 && (inb(CONTROLLER_STATUS) & CONTROLLER_OUTPUT_FULL) != 0; ++attempt) {
        (void)inb(CONTROLLER_DATA);
    }
    if (controller_write(0xA8) != 0 || controller_write(0x20) != 0) {
        return -1;
    }
    uint8_t command;
    if (read_data(&command) != 0) {
        return -1;
    }
    command |= 0x02;
    command &= (uint8_t)~0x20;
    if (controller_write(0x60) != 0 || wait_input_clear() != 0) {
        return -1;
    }
    outb(CONTROLLER_DATA, command);
    if (device_write(0xF6) != 0 || device_write(0xF4) != 0) {
        return -1;
    }
    packet_index = 0;
    discard_ack = 1;
    pic_enable_irq(MOUSE_IRQ);
    return 0;
}

void mouse_handle_interrupt(void) {
    uint8_t value = inb(CONTROLLER_DATA);
    if (discard_ack) {
        discard_ack = 0;
        if (value == 0xFA) {
            return;
        }
    }
    feed_byte(value);
}

void mouse_handle_usb_report(const uint8_t *report, size_t length) {
    if (report == 0 || length < 3) {
        return;
    }
    cursor_x += signed_byte(report[1]);
    cursor_y += signed_byte(report[2]);
    clamp_cursor();
    buttons = report[0] & 0x07;
    changed = 1;
}

int mouse_usb_self_test(void) {
    uint8_t move[3] = {0, 0xFE, 0x02};
    uint8_t click[3] = {1, 0x01, 0x02};
    uint8_t release[3] = {0, 0, 0};

    screen_width = 100;
    screen_height = 100;
    cursor_x = 50;
    cursor_y = 50;
    buttons = 0;
    changed = 0;
    mouse_handle_usb_report(move, sizeof(move));
    if (cursor_x != 48 || cursor_y != 52 || !changed) {
        return -1;
    }
    mouse_handle_usb_report(click, sizeof(click));
    if (cursor_x != 49 || cursor_y != 54 || buttons != 1) {
        return -1;
    }
    mouse_handle_usb_report(release, sizeof(release));
    if (buttons != 0) {
        return -1;
    }
    return 0;
}

void mouse_get_state(struct mouse_state *state) {
    if (state == 0) {
        return;
    }
    state->x = cursor_x;
    state->y = cursor_y;
    state->buttons = buttons;
    state->changed = changed;
    changed = 0;
}
