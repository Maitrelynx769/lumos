#ifndef LUMOS_USB_H
#define LUMOS_USB_H

#include <stddef.h>
#include <stdint.h>

struct usb_host_operations {
    void *context;
    int (*control)(void *context, uint8_t address, uint8_t endpoint,
                   uint8_t request_type, uint8_t request, uint16_t value,
                   uint16_t index, void *data, uint16_t length, uint16_t max_packet,
                   uint8_t low_speed);
    int (*interrupt_in)(void *context, uint8_t address, uint8_t endpoint,
                        void *data, uint16_t length, uint16_t max_packet,
                        uint8_t low_speed);
};

struct usb_device_info {
    struct usb_host_operations host;
    uint8_t address;
    uint8_t endpoint;
    uint8_t interface;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t protocol;
    uint8_t low_speed;
    uint8_t max_packet;
    uint8_t control_max_packet;
    uint16_t vendor_id;
    uint16_t device_id;
};

int usb_init(void);
int usb_enumerate_device(const struct usb_host_operations *host, int port, uint8_t low_speed);
int usb_interrupt_in(struct usb_device_info *device, void *data, uint16_t length);

#endif
