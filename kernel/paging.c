#include "paging.h"
#include "physical_memory.h"
#include "libc.h"

#define LOW_MEMORY_LIMIT 0x100000000ULL
#define LARGE_PAGE_SIZE 0x200000ULL

extern uint64_t pml4[];

static int high_memory_tested;

static uint64_t *next_table(uint64_t *table, size_t index, int create) {
    uint64_t entry = table[index];
    if ((entry & PAGE_PRESENT) == 0) {
        if (!create) {
            return 0;
        }
        uint64_t page = physical_alloc_page_below(LOW_MEMORY_LIMIT);
        if (page == 0) {
            return 0;
        }
        memset((void *)(uintptr_t)page, 0, PHYSICAL_PAGE_SIZE);
        entry = page | PAGE_PRESENT | PAGE_RW;
        table[index] = entry;
    }
    if ((entry & PAGE_PS) != 0) {
        return 0;
    }
    return (uint64_t *)(uintptr_t)(entry & PAGE_ADDRESS_MASK);
}

static void flush_page(uint64_t virtual_address) {
    __asm__ volatile("invlpg (%0)" : : "r"(virtual_address) : "memory");
}

static int map_large_page(uint64_t address) {
    if ((address & (LARGE_PAGE_SIZE - 1)) != 0 || address >= PHYSICAL_ADDRESS_SPACE) {
        return -1;
    }
    size_t pml4_index = (address >> 39) & 0x1FF;
    size_t pdpt_index = (address >> 30) & 0x1FF;
    size_t pd_index = (address >> 21) & 0x1FF;
    uint64_t *pdpt = next_table(pml4, pml4_index, 1);
    if (pdpt == 0) {
        return -1;
    }
    uint64_t *pd = next_table(pdpt, pdpt_index, 1);
    if (pd == 0) {
        return -1;
    }
    pd[pd_index] = address | PAGE_PRESENT | PAGE_RW | PAGE_PS;
    flush_page(address);
    return 0;
}

static int map_small_range(uint64_t start, uint64_t end) {
    for (uint64_t address = start; address < end; address += PHYSICAL_PAGE_SIZE) {
        if (paging_map_page(address, address, PAGE_RW) != 0) {
            return -1;
        }
    }
    return 0;
}

static int map_high_entry(uint64_t base, uint64_t length) {
    uint64_t end = base + length;
    if (end <= LOW_MEMORY_LIMIT) {
        return 0;
    }
    if (base < LOW_MEMORY_LIMIT) {
        base = LOW_MEMORY_LIMIT;
    }
    uint64_t large_start = (base + LARGE_PAGE_SIZE - 1) & ~((uint64_t)LARGE_PAGE_SIZE - 1);
    uint64_t large_end = end & ~((uint64_t)LARGE_PAGE_SIZE - 1);
    if (large_start >= large_end) {
        return map_small_range(base, end);
    }
    if (map_small_range(base, large_start) != 0) {
        return -1;
    }
    for (uint64_t address = large_start; address < large_end; address += LARGE_PAGE_SIZE) {
        if (map_large_page(address) != 0) {
            return -1;
        }
    }
    return map_small_range(large_end, end);
}

int paging_init(void) {
    size_t count = physical_memory_available_count();
    for (size_t index = 0; index < count; ++index) {
        uint64_t base;
        uint64_t length;
        if (physical_memory_available_entry(index, &base, &length) != 0 ||
            map_high_entry(base, length) != 0) {
            return -1;
        }
    }
    return 0;
}

int paging_map_page(uint64_t virtual_address, uint64_t physical_address, uint64_t flags) {
    if ((virtual_address & (PHYSICAL_PAGE_SIZE - 1)) != 0 ||
        (physical_address & (PHYSICAL_PAGE_SIZE - 1)) != 0 ||
        physical_address >= PHYSICAL_ADDRESS_SPACE) {
        return -1;
    }
    size_t pml4_index = (virtual_address >> 39) & 0x1FF;
    size_t pdpt_index = (virtual_address >> 30) & 0x1FF;
    size_t pd_index = (virtual_address >> 21) & 0x1FF;
    size_t pt_index = (virtual_address >> 12) & 0x1FF;
    uint64_t *pdpt = next_table(pml4, pml4_index, 1);
    if (pdpt == 0) {
        return -1;
    }
    uint64_t *pd = next_table(pdpt, pdpt_index, 1);
    if (pd == 0) {
        return -1;
    }
    uint64_t *pt = next_table(pd, pd_index, 1);
    if (pt == 0) {
        return -1;
    }
    pt[pt_index] = (physical_address & PAGE_ADDRESS_MASK) | flags | PAGE_PRESENT;
    flush_page(virtual_address);
    return 0;
}

void paging_unmap_page(uint64_t virtual_address) {
    size_t pml4_index = (virtual_address >> 39) & 0x1FF;
    size_t pdpt_index = (virtual_address >> 30) & 0x1FF;
    size_t pd_index = (virtual_address >> 21) & 0x1FF;
    size_t pt_index = (virtual_address >> 12) & 0x1FF;
    uint64_t *pdpt = next_table(pml4, pml4_index, 0);
    if (pdpt == 0) {
        return;
    }
    uint64_t *pd = next_table(pdpt, pdpt_index, 0);
    if (pd == 0) {
        return;
    }
    uint64_t *pt = next_table(pd, pd_index, 0);
    if (pt == 0) {
        return;
    }
    pt[pt_index] = 0;
    flush_page(virtual_address);
}

int paging_self_test(void) {
    high_memory_tested = 0;
    const uint64_t virtual_address = 0x0000010000000000ULL;
    uint64_t page = physical_alloc_page();
    if (page == 0) {
        return -1;
    }
    if (paging_map_page(virtual_address, page, PAGE_RW) != 0) {
        physical_free_page(page);
        return -1;
    }
    *(volatile uint32_t *)(uintptr_t)virtual_address = 0xCAFEBABE;
    int valid = *(volatile uint32_t *)(uintptr_t)virtual_address == 0xCAFEBABE &&
                *(volatile uint32_t *)(uintptr_t)page == 0xCAFEBABE;
    paging_unmap_page(virtual_address);
    physical_free_page(page);
    if (!valid) {
        return -1;
    }
    uint64_t high_page = physical_alloc_page_above(LOW_MEMORY_LIMIT);
    if (high_page != 0) {
        *(volatile uint32_t *)(uintptr_t)high_page = 0x48474800;
        valid = *(volatile uint32_t *)(uintptr_t)high_page == 0x48474800;
        physical_free_page(high_page);
        if (!valid) {
            return -1;
        }
        high_memory_tested = 1;
    }
    return 0;
}

int paging_high_memory_tested(void) {
    return high_memory_tested;
}
