#include "scheduler.h"
#include "core_dump.h"
#include "physical_memory.h"
#include "paging.h"
#include "libc.h"
#include "../drivers/gdt.h"

_Static_assert(sizeof(struct interrupt_frame) == 176, "unexpected interrupt frame layout");

#define MAX_TASKS 4
#define MAX_PROCESS_RESTARTS 3

enum task_state {
    TASK_READY,
    TASK_RUNNING,
    TASK_ZOMBIE
};

struct task {
    struct interrupt_frame context;
    uint64_t stack_pointer;
    uint64_t cr3;
    uint64_t user_code_physical;
    uint64_t user_stack_physical;
    void (*entry)(void);
    volatile uint64_t runs;
    enum task_state state;
    int user_mode;
    uint32_t restart_count;
};

static struct task tasks[MAX_TASKS];
static struct task *current;
static size_t task_count;
static int running;
static uint64_t current_cr3;
static volatile uint64_t switch_count;
volatile uint64_t scheduler_resume_frame;

void scheduler_init(void) {
    memset(tasks, 0, sizeof(tasks));
    current_cr3 = paging_kernel_cr3();
    tasks[0].state = TASK_RUNNING;
    tasks[0].cr3 = current_cr3;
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
    task->cr3 = paging_kernel_cr3();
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

int scheduler_create_user_task(const void *code, size_t code_size) {
    uint64_t address_space = 0;
    uint64_t code_page = 0;
    uint64_t stack_page = 0;
    uint64_t kernel_stack = 0;
    if (!running || code == 0 || code_size == 0 || code_size > PHYSICAL_PAGE_SIZE ||
        task_count >= MAX_TASKS) {
        return -1;
    }
    address_space = paging_create_process_table();
    code_page = physical_alloc_page();
    stack_page = physical_alloc_page();
    kernel_stack = physical_alloc_page();
    if (address_space == 0 || code_page == 0 || stack_page == 0 || kernel_stack == 0) {
        goto fail;
    }
    memcpy((void *)(uintptr_t)code_page, code, code_size);
    memset((void *)(uintptr_t)stack_page, 0, PHYSICAL_PAGE_SIZE);
    memset((void *)(uintptr_t)kernel_stack, 0, PHYSICAL_PAGE_SIZE);
    if (paging_map_user_page(address_space, PAGING_USER_REGION_BASE, code_page, 0) != 0 ||
        paging_map_user_page(address_space, PAGING_USER_REGION_BASE + PHYSICAL_PAGE_SIZE,
                             stack_page, PAGE_RW) != 0) {
        goto fail;
    }
    struct task *task = &tasks[task_count];
    memset(task, 0, sizeof(*task));
    task->stack_pointer = kernel_stack + PHYSICAL_PAGE_SIZE;
    task->cr3 = address_space;
    task->user_code_physical = code_page;
    task->user_stack_physical = stack_page;
    task->state = TASK_READY;
    task->user_mode = 1;
    struct interrupt_frame *frame = (struct interrupt_frame *)(uintptr_t)(task->stack_pointer - sizeof(task->context));
    memset(frame, 0, sizeof(*frame));
    frame->rip = PAGING_USER_REGION_BASE;
    frame->cs = GDT_USER_CODE_SELECTOR;
    frame->rflags = 0x202;
    frame->rsp = PAGING_USER_REGION_BASE + PHYSICAL_PAGE_SIZE;
    frame->ss = GDT_USER_DATA_SELECTOR;
    task->context = *frame;
    ++task_count;
    return (int)(task_count - 1);
fail:
    if (address_space != 0) {
        paging_destroy_process_table(address_space);
    }
    if (code_page != 0) {
        physical_free_page(code_page);
    }
    if (stack_page != 0) {
        physical_free_page(stack_page);
    }
    if (kernel_stack != 0) {
        physical_free_page(kernel_stack);
    }
    return -1;
}

void scheduler_handle_interrupt(struct interrupt_frame *frame) {
    if (!running || task_count < 2 || frame == 0) {
        return;
    }
    struct task *previous = current;
    previous->context = *frame;
    previous->stack_pointer = (uint64_t)(uintptr_t)(frame + 1);
    if (previous->state != TASK_ZOMBIE) {
        previous->state = TASK_READY;
    }

    size_t previous_index = (size_t)(previous - tasks);
    size_t next_index = previous_index;
    do {
        next_index = (next_index + 1) % task_count;
    } while (tasks[next_index].state == TASK_ZOMBIE && next_index != previous_index);
    struct task *next = &tasks[next_index];
    if (next->state == TASK_ZOMBIE) {
        next = &tasks[0];
    }
    next->state = TASK_RUNNING;
    gdt_set_kernel_stack(next->stack_pointer);
    if (next->cr3 != current_cr3) {
        __asm__ volatile("mov %0, %%cr3" : : "r"(next->cr3) : "memory");
        current_cr3 = next->cr3;
    }
    uint64_t resume = next->stack_pointer - sizeof(next->context);
    memcpy((void *)(uintptr_t)resume, &next->context, sizeof(next->context));
    scheduler_resume_frame = resume;
    current = next;
    ++next->runs;
    ++switch_count;
    __asm__ volatile("" : : : "memory");
}

int scheduler_handle_user_fault(struct interrupt_frame *frame, uint64_t cr2) {
    if (!running || current == 0 || !current->user_mode || frame == 0 || (frame->cs & 3) != 3) {
        return 0;
    }
    size_t process_id = (size_t)(current - tasks);
    core_dump_record(frame, cr2, process_id, current->restart_count);
    if (current->restart_count < MAX_PROCESS_RESTARTS) {
        memset((void *)(uintptr_t)current->user_stack_physical, 0, PHYSICAL_PAGE_SIZE);
        ++current->restart_count;
        current->stack_pointer = (uint64_t)(uintptr_t)(frame + 1);
        struct interrupt_frame *restart_frame =
            (struct interrupt_frame *)(uintptr_t)(current->stack_pointer - sizeof(current->context));
        memset(restart_frame, 0, sizeof(*restart_frame));
        restart_frame->rip = PAGING_USER_REGION_BASE;
        restart_frame->cs = GDT_USER_CODE_SELECTOR;
        restart_frame->rflags = 0x202;
        restart_frame->rsp = PAGING_USER_REGION_BASE + PHYSICAL_PAGE_SIZE;
        restart_frame->ss = GDT_USER_DATA_SELECTOR;
        current->context = *restart_frame;
        current->state = TASK_RUNNING;
        scheduler_resume_frame = (uint64_t)(uintptr_t)restart_frame;
        return 1;
    }
    current->state = TASK_ZOMBIE;
    scheduler_handle_interrupt(frame);
    return 2;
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

int scheduler_task_is_zombie(size_t index) {
    if (index >= task_count) {
        return 0;
    }
    return tasks[index].state == TASK_ZOMBIE;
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
