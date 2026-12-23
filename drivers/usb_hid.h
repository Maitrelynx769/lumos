#ifndef LUMOS_USB_HID_H
#define LUMOS_USB_HID_H

#include <stddef.h>

int usb_hid_init(void);
void usb_hid_poll(void);
size_t usb_hid_bound_count(void);
int usb_hid_self_test(void);

#endif
