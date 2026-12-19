#include "paging.h"
#include "physical_memory.h"
#include "libc.h"

extern uint64_t pml4[];

static uint64_t *next_table(uint64_t *table, size_t index, int create) {
    uint64_t entry = table[index];
    if ((entry & PAGE_PRESENT) == 0) {
        if (!create) {
            return 0;
        }
        uint64_t page = physical_alloc_page();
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

void paging_init(void) {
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
    return valid ? 0 : -1;
}
