#include "timer.h"
#include "pic.h"
#include "ports.h"

#define PIT_COMMAND 0x43
#define PIT_CHANNEL0 0x40
#define PIT_INPUT_FREQUENCY 1193182U

static volatile uint64_t ticks;

int timer_init(uint32_t frequency) {
    if (frequency == 0) {
        return -1;
    }
    uint32_t divisor = PIT_INPUT_FREQUENCY / frequency;
    if (divisor == 0) {
        divisor = 1;
    }
    if (divisor > 65535) {
        divisor = 65535;
    }
    ticks = 0;
    outb(PIT_COMMAND, 0x34);
    outb(PIT_CHANNEL0, (uint8_t)(divisor & 0xFF));
    outb(PIT_CHANNEL0, (uint8_t)(divisor >> 8));
    pic_enable_irq(0);
    return 0;
}

void timer_tick(void) {
    ++ticks;
}

uint64_t timer_ticks(void) {
    return ticks;
}
