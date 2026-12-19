#include "multiboot2.h"

static uint32_t read_u32(const uint8_t *bytes) {
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
           (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

static uint64_t read_u64(const uint8_t *bytes) {
    return (uint64_t)read_u32(bytes) | (uint64_t)read_u32(bytes + 4) << 32;
}

int multiboot2_find_framebuffer(uint32_t information, struct framebuffer_info *output) {
    if (information == 0 || output == 0) {
        return -1;
    }
    const uint8_t *base = (const uint8_t *)(uintptr_t)information;
    uint32_t total_size = read_u32(base);
    if (total_size < 8) {
        return -1;
    }
    const uint8_t *cursor = base + 8;
    const uint8_t *end = base + total_size;
    while (cursor + 8 <= end) {
        uint32_t type = read_u32(cursor);
        uint32_t size = read_u32(cursor + 4);
        if (type == 0) {
            break;
        }
        if (size < 8 || cursor + size > end) {
            return -1;
        }
        if (type == MULTIBOOT2_TAG_FRAMEBUFFER && size >= 32) {
            output->address = read_u64(cursor + 8);
            output->pitch = read_u32(cursor + 16);
            output->width = read_u32(cursor + 20);
            output->height = read_u32(cursor + 24);
            output->bpp = cursor[28];
            output->memory_model = cursor[29];
            output->red_mask_shift = 0;
            output->red_mask_size = 0;
            output->green_mask_shift = 0;
            output->green_mask_size = 0;
            output->blue_mask_shift = 0;
            output->blue_mask_size = 0;
            if (output->memory_model == MULTIBOOT2_FRAMEBUFFER_RGB) {
                if (size < 38) {
                    return -1;
                }
                output->red_mask_shift = cursor[32];
                output->red_mask_size = cursor[33];
                output->green_mask_shift = cursor[34];
                output->green_mask_size = cursor[35];
                output->blue_mask_shift = cursor[36];
                output->blue_mask_size = cursor[37];
            }
            return 1;
        }
        cursor += (size + 7) & ~7U;
    }
    return 0;
}

int multiboot2_read_memory_map(uint32_t information, struct multiboot2_mmap_entry *entries, uint32_t max_entries) {
    if (information == 0 || entries == 0 || max_entries == 0) {
        return -1;
    }
    const uint8_t *base = (const uint8_t *)(uintptr_t)information;
    uint32_t total_size = read_u32(base);
    if (total_size < 8) {
        return -1;
    }
    const uint8_t *cursor = base + 8;
    const uint8_t *end = base + total_size;
    uint32_t total = 0;
    while (cursor + 8 <= end) {
        uint32_t type = read_u32(cursor);
        uint32_t size = read_u32(cursor + 4);
        if (type == 0) {
            break;
        }
        if (size < 8 || cursor + size > end) {
            return -1;
        }
        if (type == MULTIBOOT2_TAG_MMAP) {
            if (size < 16) {
                return -1;
            }
            uint32_t entry_size = read_u32(cursor + 8);
            if (entry_size < 24) {
                return -1;
            }
            for (uint32_t offset = 16; offset + 24 <= size; offset += entry_size) {
                if (total >= max_entries) {
                    return -1;
                }
                entries[total].base = read_u64(cursor + offset);
                entries[total].length = read_u64(cursor + offset + 8);
                entries[total].type = read_u32(cursor + offset + 16);
                ++total;
            }
        }
        cursor += (size + 7) & ~7U;
    }
    return (int)total;
}
