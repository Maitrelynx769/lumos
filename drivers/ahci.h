#ifndef LUMOS_AHCI_H
#define LUMOS_AHCI_H

#include <stdint.h>

int ahci_init(void);
int ahci_read_sector(uint32_t lba, void *buffer);
int ahci_write_sector(uint32_t lba, const void *buffer);
uint32_t ahci_sector_count(void);

#endif
