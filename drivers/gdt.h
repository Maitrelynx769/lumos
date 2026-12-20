#ifndef LUMOS_GDT_H
#define LUMOS_GDT_H

#include <stdint.h>

#define GDT_KERNEL_CODE_SELECTOR 0x08
#define GDT_KERNEL_DATA_SELECTOR 0x10
#define GDT_USER_DATA_SELECTOR 0x1B
#define GDT_USER_CODE_SELECTOR 0x23
#define GDT_TSS_SELECTOR 0x28

void gdt_init(void);
void gdt_flush(const void *descriptor);
void gdt_load_tss(uint16_t selector);
void gdt_set_kernel_stack(uint64_t rsp0);

#endif
