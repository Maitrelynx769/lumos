#include "usb_hid.h"
#include "driver.h"
#include "keyboard.h"
#include "mouse.h"
#include "serial.h"
#include "timer.h"
#include "usb.h"

#define USB_HID_MAX_DEVICES 4
#define USB_HID_POLL_INTERVAL 1

static struct usb_device_info *hid_devices[USB_HID_MAX_DEVICES];
static size_t hid_device_count;
static uint64_t last_poll;

static int usb_hid_match(const struct driver_device *device) {
    return device->class_code == 3 && device->subclass == 1 &&
           (device->prog_if == 1 || device->prog_if == 2);
}

static int usb_hid_probe(struct driver_device *device) {
    if (device->private == 0 || hid_device_count >= USB_HID_MAX_DEVICES) {
        return -1;
    }
    hid_devices[hid_device_count++] = device->private;
    serial_puts(device->prog_if == 1 ? "USB HID: keyboard bound\n" : "USB HID: mouse bound\n");
    return 0;
}

int usb_hid_init(void) {
    struct driver driver = {
        .name = "usb-hid",
        .match = usb_hid_match,
        .probe = usb_hid_probe
    };
    hid_device_count = 0;
    last_poll = 0;
    return driver_register_driver(&driver);
}

void usb_hid_poll(void) {
    uint64_t now = timer_ticks();
    if (now - last_poll < USB_HID_POLL_INTERVAL) {
        return;
    }
    last_poll = now;
    for (size_t index = 0; index < hid_device_count; ++index) {
        struct usb_device_info *device = hid_devices[index];
        uint8_t report[8] = {0};
        uint16_t length = device->max_packet;
        if (length > sizeof(report)) {
            length = sizeof(report);
        }
        int result = usb_interrupt_in(device, report, length);
        if (result <= 0) {
            continue;
        }
        if (device->protocol == 1) {
            keyboard_handle_usb_report(report, (size_t)result);
        } else {
            mouse_handle_usb_report(report, (size_t)result);
        }
    }
}

size_t usb_hid_bound_count(void) {
    return hid_device_count;
}

int usb_hid_self_test(void) {
    if (keyboard_usb_self_test() != 0) {
        return -1;
    }
    return mouse_usb_self_test();
}
