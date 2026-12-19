#ifndef LUMOS_PHYSICAL_MEMORY_H
#define LUMOS_PHYSICAL_MEMORY_H

#include <stdint.h>

#define PHYSICAL_PAGE_SIZE 4096
#define PHYSICAL_ADDRESS_SPACE 0x100000000ULL

int physical_memory_init(uint32_t information);
uint64_t physical_alloc_page(void);
void physical_free_page(uint64_t page);
uint64_t physical_free_page_count(void);
int physical_memory_self_test(void);

#endif
