#ifndef LUMOS_PIC_H
#define LUMOS_PIC_H

#include <stdint.h>

void pic_init(void);
void pic_enable_irq(uint8_t irq);
void pic_disable_irq(uint8_t irq);
void pic_send_eoi(uint8_t irq);

#endif
