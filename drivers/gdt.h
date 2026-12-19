#ifndef LUMOS_GDT_H
#define LUMOS_GDT_H

#include <stdint.h>

#define GDT_KERNEL_CODE_SELECTOR 0x08
#define GDT_KERNEL_DATA_SELECTOR 0x10

void gdt_init(void);
void gdt_flush(const void *descriptor);

#endif
