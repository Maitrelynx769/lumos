#include "heap.h"
#include "physical_memory.h"
#include "libc.h"

#define SLAB_CLASS_COUNT 8
#define SLAB_MAGIC 0x4C554D53UL

static const uint16_t class_sizes[SLAB_CLASS_COUNT] = {16, 32, 64, 128, 256, 512, 1024, 2048};

struct slab_page {
    uint32_t magic;
    uint32_t class_index;
    uint32_t object_start;
    uint32_t total_objects;
    uint32_t free_objects;
    struct slab_page *next;
};

static struct slab_page *slab_pages[SLAB_CLASS_COUNT];
static void *slab_free[SLAB_CLASS_COUNT];
static uint64_t allocated_pages;

static int size_to_class(size_t size) {
    for (int index = 0; index < SLAB_CLASS_COUNT; ++index) {
        if (size <= class_sizes[index]) {
            return index;
        }
    }
    return -1;
}

static struct slab_page *slab_from_pointer(void *pointer) {
    return (struct slab_page *)((uintptr_t)pointer & ~((uintptr_t)PHYSICAL_PAGE_SIZE - 1));
}

void heap_init(void) {
    memset(slab_pages, 0, sizeof(slab_pages));
    memset(slab_free, 0, sizeof(slab_free));
    allocated_pages = 0;
}

static int create_slab(int class_index) {
    uint64_t page = physical_alloc_page();
    if (page == 0) {
        return -1;
    }
    struct slab_page *slab = (struct slab_page *)(uintptr_t)page;
    memset(slab, 0, sizeof(*slab));
    slab->magic = SLAB_MAGIC;
    slab->class_index = (uint32_t)class_index;
    uint32_t object_size = class_sizes[class_index];
    slab->object_start = (uint32_t)((sizeof(*slab) + object_size - 1) & ~((uint32_t)object_size - 1));
    slab->next = slab_pages[class_index];
    slab_pages[class_index] = slab;

    void *free_list = 0;
    uint32_t total = 0;
    for (uint32_t offset = slab->object_start; offset + object_size <= PHYSICAL_PAGE_SIZE; offset += object_size) {
        void *object = (void *)(uintptr_t)(page + offset);
        *(void **)object = free_list;
        free_list = object;
        ++total;
    }
    slab->total_objects = total;
    slab->free_objects = total;
    slab_free[class_index] = free_list;
    ++allocated_pages;
    return total == 0 ? -1 : 0;
}

void *kmalloc(size_t size) {
    if (size == 0 || size > 2048) {
        return 0;
    }
    int class_index = size_to_class(size);
    if (class_index < 0) {
        return 0;
    }
    if (slab_free[class_index] == 0 && create_slab(class_index) != 0) {
        return 0;
    }
    void *result = slab_free[class_index];
    slab_free[class_index] = *(void **)result;
    struct slab_page *slab = slab_from_pointer(result);
    if (slab->magic == SLAB_MAGIC && slab->class_index == (uint32_t)class_index && slab->free_objects > 0) {
        --slab->free_objects;
    }
    return result;
}

void kfree(void *pointer) {
    if (pointer == 0) {
        return;
    }
    struct slab_page *slab = slab_from_pointer(pointer);
    if (slab->magic != SLAB_MAGIC || slab->class_index >= SLAB_CLASS_COUNT ||
        slab->free_objects >= slab->total_objects) {
        return;
    }
    uint32_t class_index = slab->class_index;
    uint32_t object_size = class_sizes[class_index];
    uintptr_t address = (uintptr_t)pointer;
    uintptr_t start = (uintptr_t)slab + slab->object_start;
    if (address < start || address + object_size > (uintptr_t)slab + PHYSICAL_PAGE_SIZE ||
        (address - start) % object_size != 0) {
        return;
    }
    *(void **)pointer = slab_free[class_index];
    slab_free[class_index] = pointer;
    ++slab->free_objects;
}

uint64_t heap_allocated_page_count(void) {
    return allocated_pages;
}

int heap_self_test(void) {
    void *small = kmalloc(24);
    void *medium = kmalloc(100);
    void *large = kmalloc(1000);
    if (small == 0 || medium == 0 || large == 0) {
        return -1;
    }
    memset(small, 0xA5, 24);
    memset(medium, 0x5A, 100);
    memset(large, 0x3C, 1000);
    int valid = *(uint8_t *)small == 0xA5 && *(uint8_t *)medium == 0x5A && *(uint8_t *)large == 0x3C;
    kfree(small);
    kfree(medium);
    kfree(large);
    void *reused = kmalloc(24);
    if (reused == 0) {
        return -1;
    }
    *(uint8_t *)reused = 0x7E;
    valid = valid && *(uint8_t *)reused == 0x7E;
    kfree(reused);
    return valid ? 0 : -1;
}
