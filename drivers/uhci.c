#include "uhci.h"
#include "driver.h"
#include "pci.h"
#include "usb.h"
#include "ports.h"
#include "../kernel/libc.h"

#define USBCMD 0x00
#define USBSTS 0x02
#define USBINTR 0x04
#define USBFLBASEADD 0x08
#define USBSOF 0x0C
#define USBPORTSC1 0x10
#define USBCMD_RS 0x0001
#define USBCMD_HCRESET 0x0002
#define USBCMD_CF 0x0040
#define USBCMD_MAXP 0x0080
#define USBPORTSC_CCS 0x0001
#define USBPORTSC_PE 0x0004
#define USBPORTSC_LSDA 0x0100
#define USBPORTSC_PR 0x0200
#define TD_CTRL_SPD (1U << 29)
#define TD_CTRL_LS (1U << 26)
#define TD_CTRL_ACTIVE (1U << 23)
#define TD_CTRL_STALLED (1U << 22)
#define TD_CTRL_DBUFERR (1U << 21)
#define TD_CTRL_BABBLE (1U << 20)
#define TD_CTRL_NAK (1U << 19)
#define TD_CTRL_CRCTIMEO (1U << 18)
#define TD_CTRL_BITSTUFF (1U << 17)
#define TD_ERROR_MASK 0xF60000U
#define TD_ACTLEN_MASK 0x7FFU
#define USB_PID_OUT 0xE1
#define USB_PID_IN 0x69
#define USB_PID_SETUP 0x2D
#define UHCI_PTR_TERM 0x0001U
#define UHCI_PTR_QH 0x0002U
#define UHCI_MAX_DESCRIPTORS 40
#define UHCI_TIMEOUT 1000000U

struct uhci_qh {
    uint32_t link;
    volatile uint32_t element;
} __attribute__((packed, aligned(16)));

struct uhci_td {
    uint32_t link;
    volatile uint32_t status;
    uint32_t token;
    uint32_t buffer;
} __attribute__((packed, aligned(16)));

_Static_assert(sizeof(struct uhci_td) == 16, "invalid UHCI TD layout");

struct uhci_port {
    uint16_t base;
    uint8_t low_speed;
    uint8_t toggles[128][16];
};

static uint16_t controller_base;
static uint32_t frame_list[1024] __attribute__((aligned(4096)));
static struct uhci_qh queue_header __attribute__((aligned(16)));
static struct uhci_td descriptors[UHCI_MAX_DESCRIPTORS] __attribute__((aligned(16)));
static uint8_t setup_buffer[8] __attribute__((aligned(16)));
static uint8_t data_buffer[256] __attribute__((aligned(16)));
static struct uhci_port ports[2];
static size_t descriptor_count;

static uint32_t make_token(uint8_t pid, uint8_t address, uint8_t endpoint,
                           uint8_t toggle, uint16_t length) {
    uint32_t token = (uint32_t)pid | ((uint32_t)address << 8) | ((uint32_t)endpoint << 15) |
           ((uint32_t)toggle << 19);
    if (length != 0) {
        token |= (((uint32_t)length - 1U) & 0x7FFU) << 21;
    }
    return token;
}

static void fill_descriptor(size_t index, uint32_t status, uint32_t token, const void *buffer) {
    descriptors[index].link = 0;
    descriptors[index].status = status;
    descriptors[index].token = token;
    descriptors[index].buffer = (uint32_t)(uintptr_t)buffer;
}

static void start_descriptors(void) {
    for (size_t index = 0; index + 1 < descriptor_count; ++index) {
        descriptors[index].link = (uint32_t)(uintptr_t)&descriptors[index + 1];
    }
    descriptors[descriptor_count - 1].link = UHCI_PTR_TERM;
    queue_header.link = UHCI_PTR_TERM;
    queue_header.element = (uint32_t)(uintptr_t)&descriptors[0];
    __asm__ volatile("" : : : "memory");
}

static int wait_descriptors(void) {
    for (size_t index = 0; index < descriptor_count; ++index) {
        uint32_t status = descriptors[index].status;
        int completed = 0;
        for (uint32_t attempt = 0; attempt < UHCI_TIMEOUT; ++attempt) {
            status = descriptors[index].status;
            if ((status & TD_CTRL_ACTIVE) == 0 || (status & TD_CTRL_NAK) != 0) {
                completed = 1;
                break;
            }
            io_wait();
        }
        if (!completed || (status & TD_ERROR_MASK) != 0) {
            queue_header.element = UHCI_PTR_TERM;
            return -1;
        }
    }
    queue_header.element = UHCI_PTR_TERM;
    return 0;
}

static int control_transfer(struct uhci_port *port, uint8_t address, uint8_t endpoint,
                            uint8_t request_type, uint8_t request, uint16_t value,
                            uint16_t index, void *data, uint16_t length, uint16_t max_packet,
                            uint8_t low_speed) {
    if (port == 0 || address > 127 || length > sizeof(data_buffer) || max_packet == 0 || max_packet > 64) {
        return -1;
    }
    setup_buffer[0] = request_type;
    setup_buffer[1] = request;
    setup_buffer[2] = (uint8_t)value;
    setup_buffer[3] = (uint8_t)(value >> 8);
    setup_buffer[4] = (uint8_t)index;
    setup_buffer[5] = (uint8_t)(index >> 8);
    setup_buffer[6] = (uint8_t)length;
    setup_buffer[7] = (uint8_t)(length >> 8);
    uint32_t status = TD_CTRL_ACTIVE | (3U << 27) | (low_speed ? TD_CTRL_LS : 0);
    descriptor_count = 0;
    fill_descriptor(descriptor_count++, status,
                    make_token(USB_PID_SETUP, address, 0, 0, 8), setup_buffer);
    if (length != 0) {
        if ((request_type & 0x80) == 0) {
            memcpy(data_buffer, data, length);
        } else {
            memset(data_buffer, 0, length);
        }
        size_t offset = 0;
        uint8_t toggle = 1;
        while (offset < length) {
            uint16_t chunk = (uint16_t)(length - offset);
            if (chunk > max_packet) {
                chunk = max_packet;
            }
            uint8_t pid = (request_type & 0x80) != 0 ? USB_PID_IN : USB_PID_OUT;
            uint32_t td_status = status | (pid == USB_PID_IN ? TD_CTRL_SPD : 0);
            fill_descriptor(descriptor_count++, td_status,
                            make_token(pid, address, endpoint, toggle, chunk),
                            data_buffer + offset);
            offset += chunk;
            toggle ^= 1;
        }
    }
    uint8_t status_pid = (request_type & 0x80) != 0 ? USB_PID_OUT : USB_PID_IN;
    fill_descriptor(descriptor_count++, status,
                    make_token(status_pid, address, endpoint, 1, 0), data_buffer);
    if (descriptor_count > UHCI_MAX_DESCRIPTORS) {
        return -1;
    }
    start_descriptors();
    int result = wait_descriptors();
    __asm__ volatile("" : : : "memory");
    if (result == 0 && length != 0 && (request_type & 0x80) != 0) {
        memcpy(data, data_buffer, length);
    }
    return result;
}

static int interrupt_in(struct uhci_port *port, uint8_t address, uint8_t endpoint,
                        void *data, uint16_t length, uint16_t max_packet,
                        uint8_t low_speed) {
    if (port == 0 || address > 127 || endpoint >= 16 || length == 0 || length > sizeof(data_buffer) ||
        max_packet == 0 || max_packet > 64) {
        return -1;
    }
    uint8_t toggle = port->toggles[address][endpoint];
    uint32_t status = TD_CTRL_ACTIVE | (3U << 27) | TD_CTRL_SPD |
                      (low_speed ? TD_CTRL_LS : 0);
    descriptor_count = 1;
    fill_descriptor(0, status, make_token(USB_PID_IN, address, endpoint, toggle, length), data_buffer);
    start_descriptors();
    uint32_t result = descriptors[0].status;
    int completed = 0;
    for (uint32_t attempt = 0; attempt < UHCI_TIMEOUT; ++attempt) {
        result = descriptors[0].status;
        if ((result & TD_CTRL_ACTIVE) == 0 || (result & TD_CTRL_NAK) != 0) {
            completed = 1;
            break;
        }
        io_wait();
    }
    queue_header.element = UHCI_PTR_TERM;
    if (!completed) {
        return -1;
    }
    if ((result & TD_CTRL_NAK) != 0) {
        return 0;
    }
    if ((result & (TD_CTRL_STALLED | TD_CTRL_DBUFERR | TD_CTRL_BABBLE |
                   TD_CTRL_CRCTIMEO | TD_CTRL_BITSTUFF)) != 0) {
        return -1;
    }
    __asm__ volatile("" : : : "memory");
    uint16_t actual = (uint16_t)((result & TD_ACTLEN_MASK) + 1);
    if (actual > length) {
        actual = length;
    }
    memcpy(data, data_buffer, actual);
    port->toggles[address][endpoint] = toggle ^ 1;
    return actual;
}

static int host_control(void *context, uint8_t address, uint8_t endpoint,
                        uint8_t request_type, uint8_t request, uint16_t value,
                        uint16_t index, void *data, uint16_t length, uint16_t max_packet,
                        uint8_t low_speed) {
    return control_transfer(context, address, endpoint, request_type, request, value,
                            index, data, length, max_packet, low_speed);
}

static int host_interrupt_in(void *context, uint8_t address, uint8_t endpoint,
                             void *data, uint16_t length, uint16_t max_packet,
                             uint8_t low_speed) {
    return interrupt_in(context, address, endpoint, data, length, max_packet, low_speed);
}

static void delay(void) {
    for (volatile uint32_t attempt = 0; attempt < 100000; ++attempt) {
        io_wait();
    }
}

static int reset_port(struct uhci_port *port, int index) {
    uint16_t reg = port->base + USBPORTSC1 + index * 2;
    uint16_t status = inw(reg);
    if ((status & USBPORTSC_CCS) == 0) {
        return -1;
    }
    outw(reg, USBPORTSC_PR);
    delay();
    outw(reg, 0);
    delay();
    outw(reg, USBPORTSC_PE);
    for (uint32_t attempt = 0; attempt < UHCI_TIMEOUT; ++attempt) {
        status = inw(reg);
        if ((status & (USBPORTSC_CCS | USBPORTSC_PE)) == (USBPORTSC_CCS | USBPORTSC_PE)) {
            port->low_speed = (status & USBPORTSC_LSDA) != 0;
            return 0;
        }
        io_wait();
    }
    return -1;
}

static int hardware_init(uint16_t base) {
    controller_base = base;
    outw(base + USBCMD, 0);
    outw(base + USBCMD, USBCMD_HCRESET);
    int reset = 0;
    for (uint32_t attempt = 0; attempt < UHCI_TIMEOUT; ++attempt) {
        if ((inw(base + USBCMD) & USBCMD_HCRESET) == 0) {
            reset = 1;
            break;
        }
        io_wait();
    }
    if (!reset) {
        return -1;
    }
    for (size_t index = 0; index < 1024; ++index) {
        frame_list[index] = (uint32_t)(uintptr_t)&queue_header | UHCI_PTR_QH;
    }
    queue_header.link = UHCI_PTR_TERM;
    queue_header.element = UHCI_PTR_TERM;
    outl(base + USBFLBASEADD, (uint32_t)(uintptr_t)frame_list);
    outw(base + USBSOF, 64);
    outw(base + USBSTS, 0x3F);
    outw(base + USBINTR, 0);
    outw(base + USBCMD, USBCMD_RS | USBCMD_CF | USBCMD_MAXP);
    return 0;
}

static void enumerate_ports(void) {
    for (int index = 0; index < 2; ++index) {
        if (reset_port(&ports[index], index) != 0) {
            continue;
        }
        struct usb_host_operations host = {
            .context = &ports[index],
            .control = host_control,
            .interrupt_in = host_interrupt_in
        };
        (void)usb_enumerate_device(&host, index, ports[index].low_speed);
    }
}

static int uhci_match(const struct driver_device *device) {
    return device->class_code == 0x0C && device->subclass == 0x03 && device->prog_if == 0;
}

static int uhci_probe(struct driver_device *device) {
    if (controller_base != 0) {
        return -1;
    }
    uint32_t bar;
    if (pci_read32(device->bus_number, device->slot, device->function, 0x20, &bar) != 0) {
        return -1;
    }
    uint16_t base = (uint16_t)(bar & 0xFFF0U);
    if (base == 0) {
        return -1;
    }
    uint16_t command;
    if (pci_read16(device->bus_number, device->slot, device->function, 0x04, &command) != 0) {
        return -1;
    }
    command |= 0x0005;
    if (pci_write16(device->bus_number, device->slot, device->function, 0x04, command) != 0) {
        return -1;
    }
    for (int index = 0; index < 2; ++index) {
        memset(&ports[index], 0, sizeof(ports[index]));
        ports[index].base = base;
    }
    if (hardware_init(base) != 0) {
        controller_base = 0;
        return -1;
    }
    enumerate_ports();
    return 0;
}

int uhci_init(void) {
    struct driver driver = {
        .name = "uhci",
        .match = uhci_match,
        .probe = uhci_probe
    };
    return driver_register_driver(&driver);
}
