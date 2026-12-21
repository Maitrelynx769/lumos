#ifndef LUMOS_DRIVER_H
#define LUMOS_DRIVER_H

#include <stddef.h>
#include <stdint.h>

struct driver_bus {
    const char *name;
    int (*rescan)(void);
};

struct driver_device {
    size_t bus_index;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t prog_if;
    uint8_t bus_number;
    uint8_t slot;
    uint8_t function;
    void *private;
    int bound;
    size_t driver_index;
};

struct driver {
    const char *name;
    int (*match)(const struct driver_device *device);
    int (*probe)(struct driver_device *device);
};

void driver_framework_init(void);
int driver_register_bus(const struct driver_bus *bus);
int driver_register_device(const struct driver_device *device);
int driver_register_driver(const struct driver *driver);
int driver_rescan(void);
size_t driver_device_count(void);
struct driver_device *driver_get_device(size_t index);
size_t driver_bus_count(void);
struct driver_bus *driver_get_bus(size_t index);

#endif
