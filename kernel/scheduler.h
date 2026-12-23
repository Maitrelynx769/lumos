#ifndef LUMOS_SCHEDULER_H
#define LUMOS_SCHEDULER_H

#include <stddef.h>
#include <stdint.h>
#include "../drivers/idt.h"

extern volatile uint64_t scheduler_resume_frame;

void scheduler_init(void);
int scheduler_create_task(void (*entry)(void));
int scheduler_create_user_task(const void *code, size_t code_size);
int scheduler_handle_user_fault(struct interrupt_frame *frame, uint64_t cr2);
void scheduler_handle_interrupt(struct interrupt_frame *frame);
size_t scheduler_task_count(void);
int scheduler_task_is_running(size_t index);
int scheduler_task_is_zombie(size_t index);
uint64_t scheduler_task_runs(size_t index);
uint64_t scheduler_switches(void);

#endif
