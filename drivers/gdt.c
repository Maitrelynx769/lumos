#include "gdt.h"
#include "../kernel/libc.h"

struct gdt_entry {
    uint64_t value;
} __attribute__((packed));

struct gdt_descriptor {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static struct gdt_entry entries[3];
static struct gdt_descriptor descriptor;

void gdt_init(void) {
    entries[0].value = 0;
    entries[1].value = 0x00AF9A000000FFFFULL;
    entries[2].value = 0x00CF92000000FFFFULL;
    descriptor.limit = (uint16_t)(sizeof(entries) - 1);
    descriptor.base = (uint64_t)(uintptr_t)&entries;
    gdt_flush(&descriptor);
}
