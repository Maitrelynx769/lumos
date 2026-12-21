#include "usb.h"
#include "driver.h"
#include "../kernel/libc.h"

#define USB_MAX_DEVICES 4
#define USB_CONFIG_MAX 256

static struct usb_device_info devices[USB_MAX_DEVICES];
static size_t device_count;
static size_t usb_bus_index;

static int usb_no_rescan(void) {
    return 0;
}

int usb_init(void) {
    struct driver_bus bus = {
        .name = "usb",
        .rescan = usb_no_rescan
    };
    int index = driver_register_bus(&bus);
    if (index < 0) {
        return -1;
    }
    usb_bus_index = (size_t)index;
    device_count = 0;
    return 0;
}

static int control(struct usb_device_info *device, uint8_t request_type, uint8_t request,
                   uint16_t value, uint16_t index, void *data, uint16_t length) {
    return device->host.control(device->host.context, device->address, 0, request_type,
                                request, value, index, data, length, device->control_max_packet);
}

static int parse_configuration(struct usb_device_info *device, const uint8_t *configuration,
                               size_t total) {
    size_t offset = 0;
    uint8_t interface_class = 0;
    uint8_t interface = 0;
    while (offset + 2 <= total) {
        uint8_t length = configuration[offset];
        uint8_t type = configuration[offset + 1];
        if (length < 2 || offset + length > total) {
            return -1;
        }
        if (type == 4 && length >= 9) {
            interface = configuration[offset + 2];
            interface_class = configuration[offset + 5];
            device->interface = interface;
            device->subclass = configuration[offset + 6];
            device->protocol = configuration[offset + 7];
        } else if (type == 5 && length >= 7 && interface_class == 3 &&
                   (configuration[offset + 2] & 0x80) != 0 &&
                   (configuration[offset + 3] & 3) == 3) {
            device->endpoint = configuration[offset + 2] & 0x0F;
            uint16_t max_packet = (uint16_t)configuration[offset + 4] |
                                  (uint16_t)(configuration[offset + 5] & 0x7F) << 8;
            if (max_packet == 0 || max_packet > 64) {
                return -1;
            }
            device->max_packet = (uint8_t)max_packet;
            return 0;
        }
        offset += length;
    }
    return -1;
}

int usb_enumerate_device(const struct usb_host_operations *host, int port, uint8_t address) {
    if (host == 0 || host->control == 0 || host->interrupt_in == 0 ||
        address == 0 || device_count >= USB_MAX_DEVICES) {
        return -1;
    }
    struct usb_device_info device;
    memset(&device, 0, sizeof(device));
    device.host = *host;
    device.address = 0;
    device.max_packet = 8;
    device.control_max_packet = 8;
    uint8_t descriptor[18];
    if (control(&device, 0x80, 6, 0x0100, 0, descriptor, 8) != 0) {
        return -1;
    }
    uint8_t max_packet = descriptor[7];
    if (max_packet != 8 && max_packet != 16 && max_packet != 32 && max_packet != 64) {
        return -1;
    }
    device.max_packet = max_packet;
    device.control_max_packet = max_packet;
    if (control(&device, 0x80, 6, 0x0100, 0, descriptor, sizeof(descriptor)) != 0) {
        return -1;
    }
    device.vendor_id = (uint16_t)descriptor[8] | ((uint16_t)descriptor[9] << 8);
    device.device_id = (uint16_t)descriptor[10] | ((uint16_t)descriptor[11] << 8);
    if (control(&device, 0x00, 5, address, 0, 0, 0) != 0) {
        return -1;
    }
    device.address = address;
    uint8_t configuration[USB_CONFIG_MAX];
    if (control(&device, 0x80, 6, 0x0200, 0, configuration, 9) != 0) {
        return -1;
    }
    size_t total = (size_t)configuration[2] | ((size_t)configuration[3] << 8);
    if (total < 9 || total > sizeof(configuration)) {
        return -1;
    }
    if (control(&device, 0x80, 6, 0x0200, 0, configuration, (uint16_t)total) != 0) {
        return -1;
    }
    if (parse_configuration(&device, configuration, total) != 0) {
        return -1;
    }
    if (control(&device, 0x00, 9, configuration[5], 0, 0, 0) != 0) {
        return -1;
    }
    if (control(&device, 0x21, 0x0B, 0, device.interface, 0, 0) != 0) {
        return -1;
    }
    devices[device_count] = device;
    struct driver_device driver_device;
    memset(&driver_device, 0, sizeof(driver_device));
    driver_device.bus_index = usb_bus_index;
    driver_device.vendor_id = device.vendor_id;
    driver_device.device_id = device.device_id;
    driver_device.class_code = 3;
    driver_device.subclass = device.subclass;
    driver_device.prog_if = device.protocol;
    driver_device.bus_number = (uint8_t)port;
    driver_device.slot = address;
    driver_device.function = device.interface;
    driver_device.private = &devices[device_count];
    if (driver_register_device(&driver_device) != 0) {
        return -1;
    }
    ++device_count;
    return 0;
}

int usb_interrupt_in(struct usb_device_info *device, void *data, uint16_t length) {
    if (device == 0 || data == 0 || length == 0) {
        return -1;
    }
    return device->host.interrupt_in(device->host.context, device->address,
                                     device->endpoint, data, length, device->max_packet);
}
