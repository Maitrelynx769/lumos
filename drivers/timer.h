#ifndef LUMOS_TIMER_H
#define LUMOS_TIMER_H

#include <stdint.h>

int timer_init(uint32_t frequency);
void timer_tick(void);
uint64_t timer_ticks(void);

#endif
