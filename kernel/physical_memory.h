#ifndef LUMOS_PHYSICAL_MEMORY_H
#define LUMOS_PHYSICAL_MEMORY_H

#include <stddef.h>
#include <stdint.h>

#define PHYSICAL_PAGE_SIZE 4096
#define PHYSICAL_ADDRESS_SPACE 0x1000000000ULL

int physical_memory_init(uint32_t information);
uint64_t physical_alloc_page(void);
uint64_t physical_alloc_page_below(uint64_t limit);
uint64_t physical_alloc_page_above(uint64_t address);
void physical_free_page(uint64_t page);
uint64_t physical_free_page_count(void);
size_t physical_memory_available_count(void);
int physical_memory_available_entry(size_t index, uint64_t *base, uint64_t *length);
int physical_memory_self_test(void);

#endif
