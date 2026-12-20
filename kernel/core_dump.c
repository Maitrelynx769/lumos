#include "core_dump.h"
#include "libc.h"

static struct core_dump_entry last_entry;
static uint64_t total;

void core_dump_record(const struct interrupt_frame *frame, uint64_t cr2, size_t process_id, uint32_t restart_count) {
    if (frame == 0) {
        return;
    }
    last_entry.vector = frame->vector;
    last_entry.error_code = frame->error_code;
    last_entry.cr2 = cr2;
    last_entry.rip = frame->rip;
    last_entry.rsp = frame->rsp;
    last_entry.cs = frame->cs;
    last_entry.rflags = frame->rflags;
    last_entry.process_id = process_id;
    last_entry.restart_count = restart_count;
    ++total;
}

int core_dump_last(struct core_dump_entry *entry) {
    if (entry == 0 || total == 0) {
        return -1;
    }
    *entry = last_entry;
    return 0;
}

uint64_t core_dump_count(void) {
    return total;
}
