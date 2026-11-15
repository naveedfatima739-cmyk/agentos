/* ============================================================
 * AgentOS PIT timer — 8253/8254 channel 0, IRQ0
 * ============================================================ */
#include "timer.h"
#include "console.h"
#include "io.h"
#include "pic.h"

#define PIT_BASE_FREQ 1193182u
#define PIT_CMD       0x43
#define PIT_CHANNEL0  0x40

static volatile uint32_t ticks;
static uint32_t tick_hz;    /* zero-init: set by timer_init() */

void timer_init(uint32_t hz) {
    if (hz == 0) hz = 100;
    tick_hz = hz;

    uint32_t divisor = PIT_BASE_FREQ / hz;
    if (divisor > 0xFFFF) divisor = 0xFFFF;

    outb(PIT_CMD, 0x36);                       /* channel 0, lobyte/hibyte, square wave */
    outb(PIT_CHANNEL0, (uint8_t)(divisor & 0xFF));
    outb(PIT_CHANNEL0, (uint8_t)((divisor >> 8) & 0xFF));

    ticks = 0;
    pic_unmask(0);
}

void timer_handle_irq(void) {
    ticks++;

    /* Heartbeat once per second. */
    if (tick_hz && (ticks % tick_hz) == 0) {
        console_write("[tick] ");
        console_write_dec(ticks);
        console_write(" ticks | uptime ");
        console_write_dec(ticks / tick_hz);
        console_write("s\n");
    }
}

uint32_t timer_ticks(void) {
    return ticks;
}

uint32_t timer_hz(void) {
    return tick_hz;
}
