#ifndef LUMOS_NVME_H
#define LUMOS_NVME_H

#include <stdint.h>

#define NVME_ACTIVE_CONTROLLER (-2)

int nvme_init(void);
int nvme_reset_confirm(void);
int nvme_select_namespace(uint32_t nsid);
uint32_t nvme_namespace_count(void);
uint32_t nvme_namespace_id(uint32_t index);
uint64_t nvme_namespace_sectors(uint32_t index);
uint32_t nvme_namespace_sector_size(uint32_t index);
uint32_t nvme_current_namespace(void);
int nvme_read_sector(uint32_t lba, void *buffer);
int nvme_write_sector(uint32_t lba, const void *buffer);
uint32_t nvme_sector_count(void);

#endif
