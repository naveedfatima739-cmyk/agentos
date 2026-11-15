/* ============================================================
 * AgentOS console — VGA text mode + COM1 serial mirror
 * ============================================================ */
#include "console.h"
#include "io.h"
#include "klog.h"

#include <stddef.h>

#define VGA_WIDTH  80
#define VGA_HEIGHT 25
#define VGA_MEMORY ((volatile uint16_t *)0xB8000)
#define VGA_COLOR  0x0A /* light green on black */

#define COM1 0x3F8

static size_t term_row;
static size_t term_col;

/* ---- Serial RX ring (input) ---- */
#define RX_BUF_SIZE 64
static volatile uint8_t rx_buf[RX_BUF_SIZE];
static volatile uint8_t rx_head;   /* write position */
static volatile uint8_t rx_tail;   /* read position */
static volatile uint8_t rx_count;  /* bytes pending */

void console_rx_push(uint8_t b) {
    if (rx_count >= RX_BUF_SIZE)
        return;                       /* ring full: drop the byte */

    rx_buf[rx_head] = b;
    rx_head = (uint8_t)((rx_head + 1) % RX_BUF_SIZE);
    rx_count++;
}

int console_getc_nb(void) {
    uint32_t flags = irq_save();
    if (rx_count == 0) {
        irq_restore(flags);
        return -1;
    }
    uint8_t b = rx_buf[rx_tail];
    rx_tail = (uint8_t)((rx_tail + 1) % RX_BUF_SIZE);
    rx_count--;
    irq_restore(flags);
    return (int)b;
}

/* ---- Serial (COM1) ---- */
static void serial_init(void) {
    outb(COM1 + 1, 0x00); /* disable interrupts */
    outb(COM1 + 3, 0x80); /* enable DLAB */
    outb(COM1 + 0, 0x03); /* divisor low: 115200 baud */
    outb(COM1 + 1, 0x00); /* divisor high */
    outb(COM1 + 3, 0x03); /* 8 bits, no parity, 1 stop */
    outb(COM1 + 2, 0xC7); /* FIFO enable/clear, 14-byte threshold */
    outb(COM1 + 4, 0x0B); /* IRQs enabled (RX available), RTS/DSR set */
    outb(COM1 + 1, 0x01); /* IER: enable received-data-available interrupt */
}

static void serial_putc(char c) {
    while ((inb(COM1 + 5) & 0x20) == 0) {
        /* wait for transmit holding register empty */
    }
    outb(COM1, (uint8_t)c);
}

/* ---- VGA text mode ---- */
static uint16_t vga_entry(char c, uint8_t color) {
    return (uint16_t)(uint8_t)c | ((uint16_t)color << 8);
}

static void term_clear(void) {
    for (size_t y = 0; y < VGA_HEIGHT; y++)
        for (size_t x = 0; x < VGA_WIDTH; x++)
            VGA_MEMORY[y * VGA_WIDTH + x] = vga_entry(' ', VGA_COLOR);
}

static void term_scroll(void) {
    for (size_t y = 0; y < VGA_HEIGHT - 1; y++)
        for (size_t x = 0; x < VGA_WIDTH; x++)
            VGA_MEMORY[y * VGA_WIDTH + x] = VGA_MEMORY[(y + 1) * VGA_WIDTH + x];
    for (size_t x = 0; x < VGA_WIDTH; x++)
        VGA_MEMORY[(VGA_HEIGHT - 1) * VGA_WIDTH + x] = vga_entry(' ', VGA_COLOR);
}

static void term_newline(void) {
    term_col = 0;
    if (++term_row == VGA_HEIGHT) {
        term_scroll();
        term_row = VGA_HEIGHT - 1;
    }
}

static void term_putc(char c) {
    if (c == '\n') {
        term_newline();
        return;
    }
    if (c == '\r') {
        term_col = 0;
        return;
    }
    VGA_MEMORY[term_row * VGA_WIDTH + term_col] = vga_entry(c, VGA_COLOR);
    if (++term_col == VGA_WIDTH) term_newline();
}

/* ---- Public API ---- */
void console_init(void) {
    serial_init();
    term_row = 0;
    term_col = 0;
    term_clear();
}

void console_clear(void) {
    term_row = 0;
    term_col = 0;
    term_clear();
}

void console_putc(char c) {
    uint32_t flags = irq_save();
    term_putc(c);
    serial_putc(c);
    klog_push_byte(c);
    irq_restore(flags);
}

void console_write(const char *s) {
    uint32_t flags = irq_save();
    while (*s) {
        term_putc(*s);
        serial_putc(*s);
        klog_push_byte(*s);
        s++;
    }
    irq_restore(flags);
}

void console_write_dec(uint32_t value) {
    char rev[10];
    char out[12];
    int n = 0;
    int j = 0;

    if (value == 0)
        rev[n++] = '0';
    while (value > 0) {
        rev[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0)
        out[j++] = rev[--n];
    out[j] = '\0';

    console_write(out);
}

void console_write_hex(uint32_t value) {
    static const char hex[] = "0123456789ABCDEF";
    char out[11];
    int j = 0;

    out[j++] = '0';
    out[j++] = 'x';
    for (int shift = 28; shift >= 0; shift -= 4)
        out[j++] = hex[(value >> shift) & 0xF];
    out[j] = '\0';

    console_write(out);
}
