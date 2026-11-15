#ifndef AGENTOS_TIMER_H
#define AGENTOS_TIMER_H

#include <stdint.h>

void timer_init(uint32_t hz);
void timer_handle_irq(void);
uint32_t timer_ticks(void);
uint32_t timer_hz(void);

#endif
