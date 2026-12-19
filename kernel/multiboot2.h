#ifndef LUMOS_MULTIBOOT2_H
#define LUMOS_MULTIBOOT2_H

#include <stdint.h>
#include "../drivers/framebuffer.h"

#define MULTIBOOT2_BOOTLOADER_MAGIC 0x36D76289
#define MULTIBOOT2_TAG_FRAMEBUFFER 8
#define MULTIBOOT2_FRAMEBUFFER_RGB 1
#define MULTIBOOT2_FRAMEBUFFER_EGA_TEXT 2

int multiboot2_find_framebuffer(uint32_t information, struct framebuffer_info *output);

#endif
