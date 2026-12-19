#ifndef LUMOS_HEAP_H
#define LUMOS_HEAP_H

#include <stddef.h>
#include <stdint.h>

void heap_init(void);
void *kmalloc(size_t size);
void kfree(void *pointer);
uint64_t heap_allocated_page_count(void);
int heap_self_test(void);

#endif
