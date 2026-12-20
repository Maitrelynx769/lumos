#include "gdt.h"
#include "../kernel/libc.h"

struct gdt_entry {
    uint64_t value;
} __attribute__((packed));

struct gdt_descriptor {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

struct tss {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist1;
    uint64_t ist2;
    uint64_t ist3;
    uint64_t ist4;
    uint64_t ist5;
    uint64_t ist6;
    uint64_t ist7;
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
} __attribute__((packed));

_Static_assert(sizeof(struct tss) == 104, "unexpected TSS layout");

static struct gdt_entry entries[7];
static struct gdt_descriptor descriptor;
static struct tss tss;

static void set_tss_descriptor(void) {
    uint64_t base = (uint64_t)(uintptr_t)&tss;
    uint64_t limit = sizeof(tss) - 1;
    entries[5].value = (limit & 0xFFFF) |
                       ((base & 0xFFFF) << 16) |
                       (((base >> 16) & 0xFF) << 32) |
                       (0x89ULL << 40) |
                       (((limit >> 16) & 0xF) << 48) |
                       (((base >> 24) & 0xFF) << 56);
    entries[6].value = (base >> 32) & 0xFFFFFFFF;
}

void gdt_init(void) {
    memset(entries, 0, sizeof(entries));
    memset(&tss, 0, sizeof(tss));
    entries[0].value = 0;
    entries[1].value = 0x00AF9A000000FFFFULL;
    entries[2].value = 0x00CF92000000FFFFULL;
    entries[3].value = 0x00CFF2000000FFFFULL;
    entries[4].value = 0x00AFFA000000FFFFULL;
    tss.iomap_base = sizeof(tss);
    set_tss_descriptor();
    descriptor.limit = (uint16_t)(sizeof(entries) - 1);
    descriptor.base = (uint64_t)(uintptr_t)&entries;
    gdt_flush(&descriptor);
    gdt_load_tss(GDT_TSS_SELECTOR);
}

void gdt_set_kernel_stack(uint64_t rsp0) {
    tss.rsp0 = rsp0;
}
