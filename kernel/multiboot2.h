#ifndef LUMOS_MULTIBOOT2_H
#define LUMOS_MULTIBOOT2_H

#include <stdint.h>
#include "../drivers/framebuffer.h"

#define MULTIBOOT2_BOOTLOADER_MAGIC 0x36D76289
#define MULTIBOOT2_TAG_MMAP 6
#define MULTIBOOT2_TAG_FRAMEBUFFER 8
#define MULTIBOOT2_MEMORY_AVAILABLE 1
#define MULTIBOOT2_FRAMEBUFFER_RGB 1
#define MULTIBOOT2_FRAMEBUFFER_EGA_TEXT 2

struct multiboot2_mmap_entry {
    uint64_t base;
    uint64_t length;
    uint32_t type;
};

int multiboot2_find_framebuffer(uint32_t information, struct framebuffer_info *output);
int multiboot2_read_memory_map(uint32_t information, struct multiboot2_mmap_entry *entries, uint32_t max_entries);

#endif
