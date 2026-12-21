#include "usb.h"
#include "driver.h"
#include "ports.h"
#include "../kernel/libc.h"

#define USB_MAX_DEVICES 8
#define USB_CONFIG_MAX 256
#define USB_HID_CLASS 3
#define USB_HUB_CLASS 9
#define USB_HUB_MAX_PORTS 8
#define USB_HUB_MAX_DEPTH 2
#define USB_DT_HUB 0x29
#define USB_REQ_GET_STATUS 0
#define USB_REQ_CLEAR_FEATURE 1
#define USB_REQ_SET_FEATURE 3
#define USB_PORT_FEAT_RESET 4
#define USB_PORT_FEAT_POWER 8
#define USB_PORT_FEAT_C_CONNECTION 16
#define USB_PORT_FEAT_C_ENABLE 17
#define USB_PORT_FEAT_C_RESET 20
#define USB_PORT_STAT_CONNECTION 0x0001
#define USB_PORT_STAT_ENABLE 0x0002
#define USB_PORT_STAT_RESET 0x0010
#define USB_PORT_STAT_LOW_SPEED 0x0200
#define USB_RT_PORT 0x23
#define USB_RT_PORT_IN 0xA3
#define USB_RT_HUB_IN 0xA0

static struct usb_device_info devices[USB_MAX_DEVICES];
static size_t device_count;
static size_t usb_bus_index;
static uint8_t next_address;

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
    next_address = 1;
    return 0;
}

static uint8_t allocate_address(void) {
    if (next_address == 0 || next_address > 127) {
        return 0;
    }
    return next_address++;
}

static int control(struct usb_device_info *device, uint8_t request_type, uint8_t request,
                   uint16_t value, uint16_t index, void *data, uint16_t length) {
    return device->host.control(device->host.context, device->address, 0, request_type,
                                request, value, index, data, length, device->control_max_packet,
                                device->low_speed);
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
        } else if (type == 5 && length >= 7 && interface_class != 0 &&
                   (interface_class == USB_HID_CLASS || interface_class == USB_HUB_CLASS) &&
                   (configuration[offset + 2] & 0x80) != 0 &&
                   (configuration[offset + 3] & 3) == 3) {
            uint16_t max_packet = (uint16_t)configuration[offset + 4] |
                                  (uint16_t)(configuration[offset + 5] & 0x7F) << 8;
            if (max_packet == 0 || max_packet > 64) {
                return -1;
            }
            device->class_code = interface_class;
            device->endpoint = configuration[offset + 2] & 0x0F;
            device->max_packet = (uint8_t)max_packet;
            return 0;
        }
        offset += length;
    }
    return -1;
}

static void hub_delay(void) {
    for (volatile uint32_t attempt = 0; attempt < 100000; ++attempt) {
        io_wait();
    }
}

static int hub_get_port_status(struct usb_device_info *hub, uint8_t port,
                               uint16_t *status, uint16_t *change) {
    uint8_t data[4] = {0};
    if (control(hub, USB_RT_PORT_IN, USB_REQ_GET_STATUS, 0, port, data, sizeof(data)) != 0) {
        return -1;
    }
    *status = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
    *change = (uint16_t)data[2] | ((uint16_t)data[3] << 8);
    return 0;
}

static int hub_set_port_feature(struct usb_device_info *hub, uint8_t port, uint16_t feature) {
    return control(hub, USB_RT_PORT, USB_REQ_SET_FEATURE, feature, port, 0, 0);
}

static int hub_clear_port_feature(struct usb_device_info *hub, uint8_t port, uint16_t feature) {
    return control(hub, USB_RT_PORT, USB_REQ_CLEAR_FEATURE, feature, port, 0, 0);
}

static int hub_reset_port(struct usb_device_info *hub, uint8_t port, uint8_t *low_speed) {
    uint16_t status;
    uint16_t change;
    (void)hub_set_port_feature(hub, port, USB_PORT_FEAT_POWER);
    if (hub_get_port_status(hub, port, &status, &change) != 0) {
        return -1;
    }
    if ((status & USB_PORT_STAT_CONNECTION) == 0) {
        return 1;
    }
    if (hub_set_port_feature(hub, port, USB_PORT_FEAT_RESET) != 0) {
        return -1;
    }
    hub_delay();
    int ready = 0;
    for (int attempt = 0; attempt < 32; ++attempt) {
        if (hub_get_port_status(hub, port, &status, &change) != 0) {
            return -1;
        }
        if ((status & USB_PORT_STAT_CONNECTION) != 0 &&
            (status & USB_PORT_STAT_ENABLE) != 0 && (status & USB_PORT_STAT_RESET) == 0) {
            ready = 1;
            break;
        }
        hub_delay();
    }
    if (!ready) {
        return -1;
    }
    *low_speed = (status & USB_PORT_STAT_LOW_SPEED) != 0;
    (void)hub_clear_port_feature(hub, port, USB_PORT_FEAT_C_RESET);
    (void)hub_clear_port_feature(hub, port, USB_PORT_FEAT_C_CONNECTION);
    (void)hub_clear_port_feature(hub, port, USB_PORT_FEAT_C_ENABLE);
    return 0;
}

static int enumerate_device(const struct usb_host_operations *host, int port,
                            uint8_t low_speed, unsigned depth);

static int enumerate_hub(struct usb_device_info *hub, int root_port, unsigned depth) {
    uint8_t descriptor[7] = {0};
    if (control(hub, USB_RT_HUB_IN, 6, (uint16_t)USB_DT_HUB << 8, 0,
                descriptor, sizeof(descriptor)) != 0 ||
        descriptor[0] < 3 || descriptor[1] != USB_DT_HUB || descriptor[2] == 0 ||
        descriptor[2] > USB_HUB_MAX_PORTS) {
        return -1;
    }
    int result = 0;
    for (uint8_t port = 1; port <= descriptor[2]; ++port) {
        uint8_t child_low_speed = 0;
        int reset = hub_reset_port(hub, port, &child_low_speed);
        if (reset < 0) {
            result = -1;
            continue;
        }
        if (reset == 1) {
            continue;
        }
        if (enumerate_device(&hub->host, root_port, child_low_speed, depth + 1) != 0) {
            result = -1;
        }
    }
    return result;
}

static int enumerate_device(const struct usb_host_operations *host, int port,
                            uint8_t low_speed, unsigned depth) {
    if (host == 0 || host->control == 0 || host->interrupt_in == 0 || port < 0 ||
        low_speed > 1 || depth > USB_HUB_MAX_DEPTH || device_count >= USB_MAX_DEVICES) {
        return -1;
    }
    uint8_t address = allocate_address();
    if (address == 0) {
        return -1;
    }
    struct usb_device_info device;
    memset(&device, 0, sizeof(device));
    device.host = *host;
    device.address = 0;
    device.max_packet = 8;
    device.control_max_packet = 8;
    device.low_speed = low_speed;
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
    if (device.class_code == 0) {
        device.class_code = descriptor[4];
    }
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
    if (device.class_code == USB_HID_CLASS &&
        control(&device, 0x21, 0x0B, 0, device.interface, 0, 0) != 0) {
        return -1;
    }
    if (device.class_code != USB_HID_CLASS && device.class_code != USB_HUB_CLASS) {
        return -1;
    }
    devices[device_count] = device;
    struct driver_device driver_device;
    memset(&driver_device, 0, sizeof(driver_device));
    driver_device.bus_index = usb_bus_index;
    driver_device.vendor_id = device.vendor_id;
    driver_device.device_id = device.device_id;
    driver_device.class_code = device.class_code;
    driver_device.subclass = device.subclass;
    driver_device.prog_if = device.protocol;
    driver_device.bus_number = (uint8_t)port;
    driver_device.slot = address;
    driver_device.function = device.interface;
    driver_device.private = &devices[device_count];
    if (driver_register_device(&driver_device) != 0) {
        return -1;
    }
    struct usb_device_info *stored = &devices[device_count];
    ++device_count;
    if (stored->class_code == USB_HUB_CLASS) {
        return enumerate_hub(stored, port, depth);
    }
    return 0;
}

int usb_enumerate_device(const struct usb_host_operations *host, int port, uint8_t low_speed) {
    return enumerate_device(host, port, low_speed, 0);
}

int usb_interrupt_in(struct usb_device_info *device, void *data, uint16_t length) {
    if (device == 0 || data == 0 || length == 0) {
        return -1;
    }
    return device->host.interrupt_in(device->host.context, device->address,
                                     device->endpoint, data, length, device->max_packet,
                                     device->low_speed);
}
