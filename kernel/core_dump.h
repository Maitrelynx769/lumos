#ifndef LUMOS_CORE_DUMP_H
#define LUMOS_CORE_DUMP_H

#include <stddef.h>
#include <stdint.h>
#include "../drivers/idt.h"

struct core_dump_entry {
    uint64_t vector;
    uint64_t error_code;
    uint64_t cr2;
    uint64_t rip;
    uint64_t rsp;
    uint64_t cs;
    uint64_t rflags;
    size_t process_id;
    uint32_t restart_count;
};

void core_dump_record(const struct interrupt_frame *frame, uint64_t cr2, size_t process_id, uint32_t restart_count);
int core_dump_last(struct core_dump_entry *entry);
uint64_t core_dump_count(void);

#endif
