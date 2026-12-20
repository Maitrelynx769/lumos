#ifndef LUMOS_NVME_H
#define LUMOS_NVME_H

#include <stdint.h>

int nvme_init(void);
int nvme_read_sector(uint32_t lba, void *buffer);
int nvme_write_sector(uint32_t lba, const void *buffer);
uint32_t nvme_sector_count(void);

#endif
