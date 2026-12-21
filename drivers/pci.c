#include "pci.h"
#include "driver.h"
#include "ports.h"
#include "../kernel/libc.h"

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA 0xCFC

static size_t pci_bus_index;

static uint32_t config_address(uint32_t bus, uint32_t slot, uint32_t function, uint32_t reg) {
    return 0x80000000U | (bus << 16) | (slot << 11) | (function << 8) | (reg & 0xFC);
}

int pci_read32(uint32_t bus, uint32_t slot, uint32_t function, uint32_t reg, uint32_t *value) {
    if (bus > 255 || slot > 31 || function > 7 || reg > 0xFC || (reg & 3) != 0 || value == 0) {
        return -1;
    }
    outl(PCI_CONFIG_ADDRESS, config_address(bus, slot, function, reg));
    *value = inl(PCI_CONFIG_DATA);
    return 0;
}

int pci_read16(uint32_t bus, uint32_t slot, uint32_t function, uint32_t reg, uint16_t *value) {
    if (value == 0 || reg > 0xFE || (reg & 1) != 0) {
        return -1;
    }
    uint32_t aligned;
    if (pci_read32(bus, slot, function, reg & ~3U, &aligned) != 0) {
        return -1;
    }
    *value = (uint16_t)(aligned >> ((reg & 2) * 8));
    return 0;
}

int pci_write16(uint32_t bus, uint32_t slot, uint32_t function, uint32_t reg, uint16_t value) {
    if (reg > 0xFE || (reg & 1) != 0) {
        return -1;
    }
    uint32_t aligned_reg = reg & ~3U;
    uint32_t aligned;
    if (pci_read32(bus, slot, function, aligned_reg, &aligned) != 0) {
        return -1;
    }
    unsigned shift = (reg & 2) * 8;
    aligned = (aligned & ~(0xFFFFU << shift)) | ((uint32_t)value << shift);
    outl(PCI_CONFIG_ADDRESS, config_address(bus, slot, function, aligned_reg));
    outl(PCI_CONFIG_DATA, aligned);
    return 0;
}

static int pci_rescan(void) {
    int result = 0;
    for (uint32_t slot = 0; slot < 32; ++slot) {
        for (uint32_t function = 0; function < 8; ++function) {
            uint32_t identity;
            if (pci_read32(0, slot, function, 0, &identity) != 0) {
                return -1;
            }
            uint16_t vendor = (uint16_t)identity;
            uint16_t device_id = (uint16_t)(identity >> 16);
            if (vendor == 0xFFFF || vendor == 0) {
                continue;
            }
            uint32_t class_reg;
            if (pci_read32(0, slot, function, 8, &class_reg) != 0) {
                return -1;
            }
            struct driver_device driver_device;
            memset(&driver_device, 0, sizeof(driver_device));
            driver_device.bus_index = pci_bus_index;
            driver_device.vendor_id = vendor;
            driver_device.device_id = device_id;
            driver_device.class_code = (uint8_t)(class_reg >> 24);
            driver_device.subclass = (uint8_t)(class_reg >> 16);
            driver_device.prog_if = (uint8_t)(class_reg >> 8);
            driver_device.bus_number = 0;
            driver_device.slot = (uint8_t)slot;
            driver_device.function = (uint8_t)function;
            if (driver_register_device(&driver_device) != 0) {
                result = -1;
            }
        }
    }
    return result;
}

int pci_init(void) {
    struct driver_bus bus = {
        .name = "pci",
        .rescan = pci_rescan
    };
    int index = driver_register_bus(&bus);
    if (index < 0) {
        return -1;
    }
    pci_bus_index = (size_t)index;
    return 0;
}
