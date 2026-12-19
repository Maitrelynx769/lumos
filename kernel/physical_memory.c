#include "physical_memory.h"
#include "multiboot2.h"
#include "libc.h"

#define PAGE_COUNT (PHYSICAL_ADDRESS_SPACE / PHYSICAL_PAGE_SIZE)
#define BITMAP_SIZE (PAGE_COUNT / 8)
#define MAX_MAP_ENTRIES 64

extern uint8_t kernel_start[];
extern uint8_t kernel_end[];

static uint8_t bitmap[BITMAP_SIZE];
static uint64_t free_pages;
static uint64_t boot_information_start;
static uint64_t boot_information_end;
static int initialized;

static int page_is_reserved(uint64_t page) {
    if (page < 0x100000) {
        return 1;
    }
    uint64_t kernel_begin = (uint64_t)(uintptr_t)kernel_start;
    uint64_t kernel_finish = ((uint64_t)(uintptr_t)kernel_end + PHYSICAL_PAGE_SIZE - 1) &
                             ~((uint64_t)PHYSICAL_PAGE_SIZE - 1);
    if (page + PHYSICAL_PAGE_SIZE > kernel_begin && page < kernel_finish) {
        return 1;
    }
    return page + PHYSICAL_PAGE_SIZE > boot_information_start && page < boot_information_end;
}

static int page_is_free(uint64_t page) {
    uint64_t index = page / PHYSICAL_PAGE_SIZE;
    return (bitmap[index / 8] & (uint8_t)(1U << (index % 8))) == 0;
}

static void set_page_used(uint64_t page, int used) {
    uint64_t index = page / PHYSICAL_PAGE_SIZE;
    uint8_t mask = (uint8_t)(1U << (index % 8));
    if (used) {
        bitmap[index / 8] |= mask;
    } else {
        bitmap[index / 8] &= (uint8_t)~mask;
    }
}

int physical_memory_init(uint32_t information) {
    struct multiboot2_mmap_entry entries[MAX_MAP_ENTRIES];
    int count = multiboot2_read_memory_map(information, entries, MAX_MAP_ENTRIES);
    if (count <= 0) {
        return -1;
    }
    const uint8_t *information_bytes = (const uint8_t *)(uintptr_t)information;
    uint32_t information_size = (uint32_t)information_bytes[0] |
                                (uint32_t)information_bytes[1] << 8 |
                                (uint32_t)information_bytes[2] << 16 |
                                (uint32_t)information_bytes[3] << 24;
    if (information_size < 8 ||
        (uint64_t)information + information_size > PHYSICAL_ADDRESS_SPACE) {
        return -1;
    }
    boot_information_start = information;
    boot_information_end = (uint64_t)information + information_size;

    memset(bitmap, 0xFF, sizeof(bitmap));
    free_pages = 0;
    for (int entry_index = 0; entry_index < count; ++entry_index) {
        if (entries[entry_index].type != MULTIBOOT2_MEMORY_AVAILABLE) {
            continue;
        }
        uint64_t base = entries[entry_index].base;
        uint64_t length = entries[entry_index].length;
        if (base >= PHYSICAL_ADDRESS_SPACE || length == 0) {
            continue;
        }
        if (length > PHYSICAL_ADDRESS_SPACE - base) {
            length = PHYSICAL_ADDRESS_SPACE - base;
        }
        uint64_t start = (base + PHYSICAL_PAGE_SIZE - 1) & ~((uint64_t)PHYSICAL_PAGE_SIZE - 1);
        uint64_t end = (base + length) & ~((uint64_t)PHYSICAL_PAGE_SIZE - 1);
        for (uint64_t page = start; page + PHYSICAL_PAGE_SIZE <= end; page += PHYSICAL_PAGE_SIZE) {
            if (page_is_reserved(page) || page_is_free(page)) {
                continue;
            }
            set_page_used(page, 0);
            ++free_pages;
        }
    }
    initialized = 1;
    return free_pages == 0 ? -1 : 0;
}

uint64_t physical_alloc_page(void) {
    if (!initialized) {
        return 0;
    }
    for (uint64_t index = 0; index < PAGE_COUNT; ++index) {
        uint8_t mask = (uint8_t)(1U << (index % 8));
        if ((bitmap[index / 8] & mask) == 0) {
            bitmap[index / 8] |= mask;
            --free_pages;
            return index * PHYSICAL_PAGE_SIZE;
        }
    }
    return 0;
}

void physical_free_page(uint64_t page) {
    if (!initialized || page == 0 || page >= PHYSICAL_ADDRESS_SPACE ||
        page % PHYSICAL_PAGE_SIZE != 0 || page_is_reserved(page) || page_is_free(page)) {
        return;
    }
    set_page_used(page, 0);
    ++free_pages;
}

uint64_t physical_free_page_count(void) {
    return free_pages;
}

int physical_memory_self_test(void) {
    uint64_t first = physical_alloc_page();
    uint64_t second = physical_alloc_page();
    if (first == 0 || second == 0 || first == second) {
        return -1;
    }
    *(volatile uint32_t *)(uintptr_t)first = 0x12345678;
    *(volatile uint32_t *)(uintptr_t)second = 0x87654321;
    int valid = *(volatile uint32_t *)(uintptr_t)first == 0x12345678 &&
                *(volatile uint32_t *)(uintptr_t)second == 0x87654321;
    physical_free_page(first);
    physical_free_page(second);
    return valid ? 0 : -1;
}
