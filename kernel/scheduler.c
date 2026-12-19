#include "scheduler.h"
#include "physical_memory.h"
#include "libc.h"
#include "../drivers/gdt.h"

_Static_assert(sizeof(struct interrupt_frame) == 176, "unexpected interrupt frame layout");

#define MAX_TASKS 4

enum task_state {
    TASK_READY,
    TASK_RUNNING
};

struct task {
    struct interrupt_frame context;
    uint64_t stack_pointer;
    void (*entry)(void);
    volatile uint64_t runs;
    enum task_state state;
};

static struct task tasks[MAX_TASKS];
static struct task *current;
static size_t task_count;
static int running;
static volatile uint64_t switch_count;
volatile uint64_t scheduler_resume_frame;

void scheduler_init(void) {
    memset(tasks, 0, sizeof(tasks));
    tasks[0].state = TASK_RUNNING;
    current = &tasks[0];
    task_count = 1;
    running = 1;
    switch_count = 0;
    scheduler_resume_frame = 0;
}

int scheduler_create_task(void (*entry)(void)) {
    if (!running || entry == 0 || task_count >= MAX_TASKS) {
        return -1;
    }
    uint64_t stack = physical_alloc_page();
    if (stack == 0) {
        return -1;
    }
    memset((void *)(uintptr_t)stack, 0, PHYSICAL_PAGE_SIZE);
    struct task *task = &tasks[task_count];
    memset(task, 0, sizeof(*task));
    task->stack_pointer = ((stack + PHYSICAL_PAGE_SIZE) & ~0xFULL) - 8;
    task->entry = entry;
    task->state = TASK_READY;
    struct interrupt_frame *frame = (struct interrupt_frame *)(uintptr_t)(task->stack_pointer - sizeof(task->context));
    frame->rip = (uint64_t)(uintptr_t)entry;
    frame->cs = GDT_KERNEL_CODE_SELECTOR;
    frame->rflags = 0x202;
    frame->rsp = task->stack_pointer;
    frame->ss = GDT_KERNEL_DATA_SELECTOR;
    task->context = *frame;
    ++task_count;
    return (int)(task_count - 1);
}

void scheduler_handle_interrupt(struct interrupt_frame *frame) {
    if (!running || task_count < 2 || frame == 0) {
        return;
    }
    struct task *previous = current;
    previous->context = *frame;
    previous->stack_pointer = (uint64_t)(uintptr_t)(frame + 1);
    previous->state = TASK_READY;

    size_t previous_index = (size_t)(previous - tasks);
    struct task *next = &tasks[(previous_index + 1) % task_count];
    next->state = TASK_RUNNING;
    uint64_t resume = next->stack_pointer - sizeof(next->context);
    memcpy((void *)(uintptr_t)resume, &next->context, sizeof(next->context));
    scheduler_resume_frame = resume;
    current = next;
    ++next->runs;
    ++switch_count;
    __asm__ volatile("" : : : "memory");
}

size_t scheduler_task_count(void) {
    return task_count;
}

int scheduler_task_is_running(size_t index) {
    if (index >= task_count) {
        return 0;
    }
    return tasks[index].state == TASK_RUNNING;
}

uint64_t scheduler_task_runs(size_t index) {
    if (index >= task_count) {
        return 0;
    }
    return tasks[index].runs;
}

uint64_t scheduler_switches(void) {
    return switch_count;
}
