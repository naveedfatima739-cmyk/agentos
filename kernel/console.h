#ifndef AGENTOS_CONSOLE_H
#define AGENTOS_CONSOLE_H

#include <stdint.h>

void console_init(void);
void console_clear(void);
void console_putc(char c);
void console_write(const char *s);
void console_write_dec(uint32_t value);
void console_write_hex(uint32_t value);

/* Push one received byte into the input ring (called from the IRQ4 handler). */
void console_rx_push(uint8_t b);

/* Non-blocking read of one input byte, or -1 if empty. */
int  console_getc_nb(void);

#endif
