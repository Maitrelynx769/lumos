#ifndef LUMOS_FRAMEBUFFER_H
#define LUMOS_FRAMEBUFFER_H

#include <stdint.h>

#define FRAMEBUFFER_RGB 1

struct framebuffer_info {
    uint64_t address;
    uint64_t width;
    uint64_t height;
    uint64_t pitch;
    uint16_t bpp;
    uint8_t memory_model;
    uint8_t red_mask_shift;
    uint8_t red_mask_size;
    uint8_t green_mask_shift;
    uint8_t green_mask_size;
    uint8_t blue_mask_shift;
    uint8_t blue_mask_size;
};

int framebuffer_init(const struct framebuffer_info *framebuffer);
void framebuffer_fill(uint32_t rgb);
void framebuffer_fill_rect(uint64_t x, uint64_t y, uint64_t width, uint64_t height, uint32_t rgb);
void framebuffer_draw_text(uint64_t x, uint64_t y, const char *text, uint32_t rgb, uint32_t scale);
void framebuffer_demo(void);

#endif
