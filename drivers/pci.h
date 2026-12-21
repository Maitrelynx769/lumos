#ifndef LUMOS_PCI_H
#define LUMOS_PCI_H

#include <stdint.h>

int pci_read16(uint32_t bus, uint32_t slot, uint32_t function, uint32_t reg, uint16_t *value);
int pci_read32(uint32_t bus, uint32_t slot, uint32_t function, uint32_t reg, uint32_t *value);
int pci_write16(uint32_t bus, uint32_t slot, uint32_t function, uint32_t reg, uint16_t value);
int pci_init(void);

#endif
