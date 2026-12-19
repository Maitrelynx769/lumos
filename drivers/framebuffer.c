#include "framebuffer.h"
#include "../kernel/libc.h"

struct glyph {
    char character;
    uint8_t rows[7];
};

static const struct glyph glyphs[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}},
    {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}},
    {'D', {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
    {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}},
    {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'J', {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C}},
    {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}},
    {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
    {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
    {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}},
    {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}},
    {'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
    {'Y', {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}},
    {'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
    {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
    {'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {'/', {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10}},
    {':', {0x00, 0x00, 0x04, 0x00, 0x04, 0x00, 0x00}},
    {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}},
    {'!', {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04}},
    {'?', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04}}
};

static uint8_t *pixels;
static uint64_t screen_width;
static uint64_t screen_height;
static uint64_t screen_pitch;
static uint8_t red_shift;
static uint8_t green_shift;
static uint8_t blue_shift;

static uint32_t color_from_rgb(uint32_t rgb) {
    return (((rgb >> 16) & 0xFF) << red_shift) |
           (((rgb >> 8) & 0xFF) << green_shift) |
           ((rgb & 0xFF) << blue_shift);
}

static void draw_pixel(uint64_t x, uint64_t y, uint32_t color) {
    if (x >= screen_width || y >= screen_height) {
        return;
    }
    uint32_t *pixel = (uint32_t *)(uintptr_t)(pixels + y * screen_pitch + x * 4);
    *pixel = color;
}

static const struct glyph *find_glyph(char character) {
    if (character >= 'a' && character <= 'z') {
        character = (char)(character - 'a' + 'A');
    }
    for (size_t index = 0; index < sizeof(glyphs) / sizeof(glyphs[0]); ++index) {
        if (glyphs[index].character == character) {
            return &glyphs[index];
        }
    }
    return &glyphs[0];
}

int framebuffer_init(const struct framebuffer_info *framebuffer) {
    if (framebuffer == 0 || framebuffer->address == 0 || framebuffer->address >= 0x100000000ULL ||
        framebuffer->bpp != 32 || framebuffer->memory_model != FRAMEBUFFER_RGB ||
        framebuffer->red_mask_size != 8 || framebuffer->green_mask_size != 8 ||
        framebuffer->blue_mask_size != 8 || framebuffer->red_mask_shift > 24 ||
        framebuffer->green_mask_shift > 24 || framebuffer->blue_mask_shift > 24) {
        return -1;
    }
    pixels = (uint8_t *)(uintptr_t)framebuffer->address;
    screen_width = framebuffer->width;
    screen_height = framebuffer->height;
    screen_pitch = framebuffer->pitch;
    red_shift = framebuffer->red_mask_shift;
    green_shift = framebuffer->green_mask_shift;
    blue_shift = framebuffer->blue_mask_shift;
    return 0;
}

void framebuffer_fill_rect(uint64_t x, uint64_t y, uint64_t width, uint64_t height, uint32_t rgb) {
    if (x >= screen_width || y >= screen_height) {
        return;
    }
    if (width > screen_width - x) {
        width = screen_width - x;
    }
    if (height > screen_height - y) {
        height = screen_height - y;
    }
    uint32_t color = color_from_rgb(rgb);
    for (uint64_t row = y; row < y + height; ++row) {
        for (uint64_t column = x; column < x + width; ++column) {
            draw_pixel(column, row, color);
        }
    }
}

void framebuffer_fill(uint32_t rgb) {
    framebuffer_fill_rect(0, 0, screen_width, screen_height, rgb);
}

void framebuffer_draw_text(uint64_t x, uint64_t y, const char *text, uint32_t rgb, uint32_t scale) {
    if (scale == 0) {
        return;
    }
    uint64_t pen = x;
    while (*text != '\0') {
        const struct glyph *glyph = find_glyph(*text);
        for (uint32_t row = 0; row < 7; ++row) {
            for (uint32_t column = 0; column < 5; ++column) {
                if ((glyph->rows[row] & (1U << (4 - column))) != 0) {
                    framebuffer_fill_rect(pen + column * scale, y + row * scale, scale, scale, rgb);
                }
            }
        }
        pen += 6 * scale;
        ++text;
    }
}

void framebuffer_demo(void) {
    if (pixels == 0) {
        return;
    }
    framebuffer_fill(0x101828);
    framebuffer_fill_rect(0, 0, screen_width, 72, 0x175CD3);
    framebuffer_fill_rect(48, 112, screen_width - 96, 2, 0x84ADFF);
    framebuffer_draw_text(64, 24, "LUMOS", 0xFFFFFF, 3);
    framebuffer_draw_text(64, 152, "STEP 1: LONG MODE", 0xF2F4F7, 2);
    framebuffer_draw_text(64, 202, "GDT + IDT + INTERRUPTS", 0x84ADFF, 2);
    framebuffer_draw_text(64, 252, "FRAMEBUFFER RGB 32 OK", 0x32D583, 2);
    framebuffer_fill_rect(64, 320, 240, 8, 0x32D583);
    framebuffer_fill_rect(64, 344, 160, 8, 0xF79009);
}
