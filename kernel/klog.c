/* ============================================================
 * klog — bounded kernel log ring.
 *
 * Every byte that flows through console_putc/console_write is
 * mirrored here. The ring holds the last ~32 KiB of output;
 * overflow drops the oldest bytes. No allocation; the caller
 * (console) already runs inside irq_save.
 * ============================================================ */
#include "klog.h"
#include "console.h"

#define KLOG_SIZE 32768u

static uint8_t  klog[KLOG_SIZE];
static uint32_t klog_head;   /* next write position */
static uint32_t klog_len;    /* bytes currently stored (<= KLOG_SIZE) */

void klog_push_byte(char c) {
    klog[klog_head] = (uint8_t)c;
    klog_head = (klog_head + 1) % KLOG_SIZE;
    if (klog_len < KLOG_SIZE)
        klog_len++;
}

void klog_write(const char *s) {
    while (*s)
        klog_push_byte(*s++);
}

void klog_dump(uint32_t tail_bytes) {
    if (tail_bytes > klog_len)
        tail_bytes = klog_len;

    uint32_t start = (klog_head + KLOG_SIZE - tail_bytes) % KLOG_SIZE;
    for (uint32_t i = 0; i < tail_bytes; i++)
        console_putc((char)klog[(start + i) % KLOG_SIZE]);
}
