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
#define PAGING_USER_REGION_BASE 0x0000008000000000ULL
#define PAGING_USER_REGION_SIZE 0x200000ULL

int paging_init(void);
int paging_map_page(uint64_t virtual_address, uint64_t physical_address, uint64_t flags);
void paging_unmap_page(uint64_t virtual_address);
int paging_self_test(void);
int paging_high_memory_tested(void);
uint64_t paging_kernel_cr3(void);
uint64_t paging_create_process_table(void);
void paging_destroy_process_table(uint64_t cr3);
int paging_map_user_page(uint64_t cr3, uint64_t virtual_address, uint64_t physical_address, uint64_t flags);
int paging_process_self_test(void);

#endif
