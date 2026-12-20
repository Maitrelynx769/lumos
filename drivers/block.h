#ifndef LUMOS_BLOCK_H
#define LUMOS_BLOCK_H

#include <stdint.h>

#define BLOCK_SECTOR_SIZE 512

int block_init(void);
int block_init_nvme(void);
int block_read_sector(uint32_t lba, void *buffer);
int block_write_sector(uint32_t lba, const void *buffer);
uint32_t block_sector_count(void);
const char *block_backend_name(void);

#endif
