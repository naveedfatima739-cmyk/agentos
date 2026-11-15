#ifndef AGENTOS_PIC_H
#define AGENTOS_PIC_H

#include <stdint.h>

void pic_remap(void);
void pic_ack(uint32_t irq);
void pic_mask(uint32_t irq);
void pic_unmask(uint32_t irq);

#endif
