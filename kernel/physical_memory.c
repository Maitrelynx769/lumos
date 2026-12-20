#include "physical_memory.h"
#include "multiboot2.h"
#include "libc.h"

#define PAGE_COUNT (PHYSICAL_ADDRESS_SPACE / PHYSICAL_PAGE_SIZE)
#define BITMAP_SIZE (PAGE_COUNT / 8)
#define MAX_MAP_ENTRIES 64
#define LOW_MEMORY_LIMIT 0x100000000ULL

extern uint8_t kernel_start[];
extern uint8_t kernel_end[];

static uint8_t bitmap[BITMAP_SIZE];
static struct multiboot2_mmap_entry available_entries[MAX_MAP_ENTRIES];
static size_t available_entry_count;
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

static int normalize_entry(struct multiboot2_mmap_entry *entry) {
    if (entry->type != MULTIBOOT2_MEMORY_AVAILABLE || entry->base >= PHYSICAL_ADDRESS_SPACE ||
        entry->length == 0) {
        return 0;
    }
    if (entry->length > PHYSICAL_ADDRESS_SPACE - entry->base) {
        entry->length = PHYSICAL_ADDRESS_SPACE - entry->base;
    }
    uint64_t start = (entry->base + PHYSICAL_PAGE_SIZE - 1) & ~((uint64_t)PHYSICAL_PAGE_SIZE - 1);
    uint64_t end = (entry->base + entry->length) & ~((uint64_t)PHYSICAL_PAGE_SIZE - 1);
    if (end <= start) {
        return 0;
    }
    entry->base = start;
    entry->length = end - start;
    return 1;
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
    available_entry_count = 0;

    memset(bitmap, 0xFF, sizeof(bitmap));
    free_pages = 0;
    for (int entry_index = 0; entry_index < count; ++entry_index) {
        struct multiboot2_mmap_entry entry = entries[entry_index];
        if (!normalize_entry(&entry)) {
            continue;
        }
        if (available_entry_count < MAX_MAP_ENTRIES) {
            available_entries[available_entry_count++] = entry;
        }
        for (uint64_t page = entry.base; page + PHYSICAL_PAGE_SIZE <= entry.base + entry.length;
             page += PHYSICAL_PAGE_SIZE) {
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

static uint64_t alloc_page_in_range(uint64_t start, uint64_t limit) {
    if (!initialized || start >= limit || start >= PHYSICAL_ADDRESS_SPACE) {
        return 0;
    }
    if (limit > PHYSICAL_ADDRESS_SPACE) {
        limit = PHYSICAL_ADDRESS_SPACE;
    }
    start = (start + PHYSICAL_PAGE_SIZE - 1) & ~((uint64_t)PHYSICAL_PAGE_SIZE - 1);
    if (start >= limit) {
        return 0;
    }
    uint64_t first_index = start / PHYSICAL_PAGE_SIZE;
    uint64_t last_index = (limit - 1) / PHYSICAL_PAGE_SIZE;
    if (last_index >= PAGE_COUNT) {
        last_index = PAGE_COUNT - 1;
    }
    for (uint64_t index = first_index; index <= last_index; ++index) {
        uint8_t mask = (uint8_t)(1U << (index % 8));
        if ((bitmap[index / 8] & mask) == 0) {
            bitmap[index / 8] |= mask;
            --free_pages;
            return index * PHYSICAL_PAGE_SIZE;
        }
    }
    return 0;
}

uint64_t physical_alloc_page(void) {
    return alloc_page_in_range(0, PHYSICAL_ADDRESS_SPACE);
}

uint64_t physical_alloc_page_below(uint64_t limit) {
    return alloc_page_in_range(0, limit);
}

uint64_t physical_alloc_page_above(uint64_t address) {
    return alloc_page_in_range(address, PHYSICAL_ADDRESS_SPACE);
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

size_t physical_memory_available_count(void) {
    return available_entry_count;
}

int physical_memory_available_entry(size_t index, uint64_t *base, uint64_t *length) {
    if (index >= available_entry_count || base == 0 || length == 0) {
        return -1;
    }
    *base = available_entries[index].base;
    *length = available_entries[index].length;
    return 0;
}

int physical_memory_self_test(void) {
    uint64_t first = physical_alloc_page_below(LOW_MEMORY_LIMIT);
    uint64_t second = physical_alloc_page_below(LOW_MEMORY_LIMIT);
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
