#ifndef LUMOS_PAGING_H
#define LUMOS_PAGING_H

#include <stdint.h>

#define PAGE_PRESENT (1ULL << 0)
#define PAGE_RW (1ULL << 1)
#define PAGE_USER (1ULL << 2)
#define PAGE_PWT (1ULL << 3)
#define PAGE_PCD (1ULL << 4)
#define PAGE_PS (1ULL << 7)
#define PAGE_GLOBAL (1ULL << 8)
#define PAGE_NX (1ULL << 63)
#define PAGE_ADDRESS_MASK 0x000FFFFFFFFFF000ULL

int paging_init(void);
int paging_map_page(uint64_t virtual_address, uint64_t physical_address, uint64_t flags);
void paging_unmap_page(uint64_t virtual_address);
int paging_self_test(void);
int paging_high_memory_tested(void);

#endif
