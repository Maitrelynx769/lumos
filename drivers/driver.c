#include "driver.h"
#include "../kernel/libc.h"

#define DRIVER_MAX_BUSES 4
#define DRIVER_MAX_DEVICES 16
#define DRIVER_MAX_DRIVERS 8

static struct driver_bus buses[DRIVER_MAX_BUSES];
static struct driver_device devices[DRIVER_MAX_DEVICES];
static struct driver drivers[DRIVER_MAX_DRIVERS];
static size_t bus_count;
static size_t device_count;
static size_t driver_count;

void driver_framework_init(void) {
    memset(buses, 0, sizeof(buses));
    memset(devices, 0, sizeof(devices));
    memset(drivers, 0, sizeof(drivers));
    bus_count = 0;
    device_count = 0;
    driver_count = 0;
}

int driver_register_bus(const struct driver_bus *bus) {
    if (bus == 0 || bus->name == 0 || bus->rescan == 0 || bus_count >= DRIVER_MAX_BUSES) {
        return -1;
    }
    buses[bus_count] = *bus;
    return (int)bus_count++;
}

static void bind_device(size_t index) {
    if (devices[index].bound) {
        return;
    }
    for (size_t driver = 0; driver < driver_count; ++driver) {
        if (drivers[driver].match(&devices[index]) == 0) {
            continue;
        }
        if (drivers[driver].probe(&devices[index]) == 0) {
            devices[index].bound = 1;
            devices[index].driver_index = driver;
            return;
        }
    }
}

int driver_register_device(const struct driver_device *device) {
    if (device == 0 || device_count >= DRIVER_MAX_DEVICES) {
        return -1;
    }
    for (size_t index = 0; index < device_count; ++index) {
        if (devices[index].bus_index == device->bus_index &&
            devices[index].vendor_id == device->vendor_id &&
            devices[index].device_id == device->device_id &&
            devices[index].bus_number == device->bus_number &&
            devices[index].slot == device->slot &&
            devices[index].function == device->function) {
            return 0;
        }
    }
    devices[device_count] = *device;
    devices[device_count].bound = 0;
    size_t index = device_count++;
    bind_device(index);
    return 0;
}

int driver_register_driver(const struct driver *driver) {
    if (driver == 0 || driver->name == 0 || driver->match == 0 || driver->probe == 0 ||
        driver_count >= DRIVER_MAX_DRIVERS) {
        return -1;
    }
    drivers[driver_count] = *driver;
    size_t index = driver_count++;
    for (size_t device = 0; device < device_count; ++device) {
        if (!devices[device].bound && drivers[index].match(&devices[device]) != 0 &&
            drivers[index].probe(&devices[device]) == 0) {
            devices[device].bound = 1;
            devices[device].driver_index = index;
        }
    }
    return 0;
}

int driver_rescan(void) {
    int result = 0;
    for (size_t index = 0; index < bus_count; ++index) {
        if (buses[index].rescan() != 0) {
            result = -1;
        }
    }
    return result;
}

size_t driver_device_count(void) {
    return device_count;
}

struct driver_device *driver_get_device(size_t index) {
    return index < device_count ? &devices[index] : 0;
}

size_t driver_bus_count(void) {
    return bus_count;
}

struct driver_bus *driver_get_bus(size_t index) {
    return index < bus_count ? &buses[index] : 0;
}
