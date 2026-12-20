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

static uint64_t read_cr3(void) {
    uint64_t value;
    __asm__ volatile("mov %%cr3, %0" : "=r"(value));
    return value;
}

static void write_cr3(uint64_t value) {
    __asm__ volatile("mov %0, %%cr3" : : "r"(value) : "memory");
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

uint64_t paging_kernel_cr3(void) {
    return (uint64_t)(uintptr_t)pml4;
}

uint64_t paging_create_process_table(void) {
    uint64_t pages[4] = {0, 0, 0, 0};
    for (size_t index = 0; index < 4; ++index) {
        pages[index] = physical_alloc_page_below(LOW_MEMORY_LIMIT);
        if (pages[index] == 0) {
            while (index > 0) {
                --index;
                physical_free_page(pages[index]);
            }
            return 0;
        }
        memset((void *)(uintptr_t)pages[index], 0, PHYSICAL_PAGE_SIZE);
    }
    uint64_t *new_pml4 = (uint64_t *)(uintptr_t)pages[0];
    uint64_t *pdpt = (uint64_t *)(uintptr_t)pages[1];
    uint64_t *pd = (uint64_t *)(uintptr_t)pages[2];
    memcpy(new_pml4, pml4, PHYSICAL_PAGE_SIZE);
    new_pml4[1] = pages[1] | PAGE_PRESENT | PAGE_RW | PAGE_USER;
    pdpt[0] = pages[2] | PAGE_PRESENT | PAGE_RW | PAGE_USER;
    pd[0] = pages[3] | PAGE_PRESENT | PAGE_RW | PAGE_USER;
    return pages[0];
}

void paging_destroy_process_table(uint64_t cr3) {
    if (cr3 == 0 || cr3 == paging_kernel_cr3()) {
        return;
    }
    uint64_t *table = (uint64_t *)(uintptr_t)cr3;
    uint64_t pdpt_address = table[1] & PAGE_ADDRESS_MASK;
    uint64_t pd_address = 0;
    uint64_t pt_address = 0;
    if (pdpt_address != 0) {
        uint64_t *pdpt = (uint64_t *)(uintptr_t)pdpt_address;
        pd_address = pdpt[0] & PAGE_ADDRESS_MASK;
        if (pd_address != 0) {
            uint64_t *pd = (uint64_t *)(uintptr_t)pd_address;
            pt_address = pd[0] & PAGE_ADDRESS_MASK;
        }
    }
    if (pt_address != 0) {
        physical_free_page(pt_address);
    }
    if (pd_address != 0) {
        physical_free_page(pd_address);
    }
    if (pdpt_address != 0) {
        physical_free_page(pdpt_address);
    }
    physical_free_page(cr3);
}

int paging_map_user_page(uint64_t cr3, uint64_t virtual_address, uint64_t physical_address, uint64_t flags) {
    if (cr3 == 0 || cr3 == paging_kernel_cr3() || (cr3 & (PHYSICAL_PAGE_SIZE - 1)) != 0 ||
        virtual_address < PAGING_USER_REGION_BASE ||
        virtual_address >= PAGING_USER_REGION_BASE + PAGING_USER_REGION_SIZE ||
        (virtual_address & (PHYSICAL_PAGE_SIZE - 1)) != 0 ||
        (physical_address & (PHYSICAL_PAGE_SIZE - 1)) != 0 ||
        physical_address >= PHYSICAL_ADDRESS_SPACE || (flags & PAGE_PS) != 0) {
        return -1;
    }
    uint64_t *table = (uint64_t *)(uintptr_t)cr3;
    size_t pml4_index = (virtual_address >> 39) & 0x1FF;
    size_t pdpt_index = (virtual_address >> 30) & 0x1FF;
    size_t pd_index = (virtual_address >> 21) & 0x1FF;
    size_t pt_index = (virtual_address >> 12) & 0x1FF;
    uint64_t *pdpt = next_table(table, pml4_index, 1);
    if (pdpt == 0) {
        return -1;
    }
    table[pml4_index] |= PAGE_USER;
    uint64_t *pd = next_table(pdpt, pdpt_index, 1);
    if (pd == 0) {
        return -1;
    }
    pdpt[pdpt_index] |= PAGE_USER;
    uint64_t *pt = next_table(pd, pd_index, 1);
    if (pt == 0) {
        return -1;
    }
    pd[pd_index] |= PAGE_USER;
    pt[pt_index] = (physical_address & PAGE_ADDRESS_MASK) | flags | PAGE_PRESENT | PAGE_USER;
    if (read_cr3() == cr3) {
        flush_page(virtual_address);
    }
    return 0;
}

int paging_process_self_test(void) {
    uint64_t kernel_cr3 = paging_kernel_cr3();
    uint64_t first_table = 0;
    uint64_t second_table = 0;
    uint64_t first_page = 0;
    uint64_t second_page = 0;
    uint64_t first_value = 0;
    uint64_t second_value = 0;
    int result = -1;
    first_table = paging_create_process_table();
    second_table = paging_create_process_table();
    first_page = physical_alloc_page();
    second_page = physical_alloc_page();
    if (first_table == 0 || second_table == 0 || first_page == 0 || second_page == 0) {
        goto cleanup;
    }
    *(volatile uint64_t *)(uintptr_t)first_page = 0x1111111111111111ULL;
    *(volatile uint64_t *)(uintptr_t)second_page = 0x2222222222222222ULL;
    if (paging_map_user_page(first_table, PAGING_USER_REGION_BASE, first_page, PAGE_RW) != 0 ||
        paging_map_user_page(second_table, PAGING_USER_REGION_BASE, second_page, PAGE_RW) != 0) {
        goto cleanup;
    }
    write_cr3(first_table);
    first_value = *(volatile uint64_t *)(uintptr_t)PAGING_USER_REGION_BASE;
    write_cr3(second_table);
    second_value = *(volatile uint64_t *)(uintptr_t)PAGING_USER_REGION_BASE;
    write_cr3(kernel_cr3);
    if (first_value != 0x1111111111111111ULL || second_value != 0x2222222222222222ULL) {
        goto cleanup;
    }
    result = 0;
cleanup:
    write_cr3(kernel_cr3);
    if (first_table != 0) {
        paging_destroy_process_table(first_table);
    }
    if (second_table != 0) {
        paging_destroy_process_table(second_table);
    }
    if (first_page != 0) {
        physical_free_page(first_page);
    }
    if (second_page != 0) {
        physical_free_page(second_page);
    }
    return result;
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
