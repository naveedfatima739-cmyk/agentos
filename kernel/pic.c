/* ============================================================
 * AgentOS 8259 PIC — remap IRQ0..15 to vectors 32..47
 * ============================================================ */
#include "pic.h"
#include "io.h"

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1

#define ICW1_INIT 0x10
#define ICW1_ICW4 0x01
#define ICW4_8086 0x01

void pic_remap(void) {
    outb(PIC1_CMD, ICW1_INIT | ICW1_ICW4);
    io_wait();
    outb(PIC2_CMD, ICW1_INIT | ICW1_ICW4);
    io_wait();

    outb(PIC1_DATA, 0x20); /* master vector offset 32 */
    io_wait();
    outb(PIC2_DATA, 0x28); /* slave vector offset 40 */
    io_wait();

    outb(PIC1_DATA, 0x04); /* master: slave on IRQ2 */
    io_wait();
    outb(PIC2_DATA, 0x02); /* slave: cascade identity */
    io_wait();

    outb(PIC1_DATA, ICW4_8086);
    io_wait();
    outb(PIC2_DATA, ICW4_8086);
    io_wait();

    /* Mask everything; drivers unmask what they need. */
    outb(PIC1_DATA, 0xFF);
    outb(PIC2_DATA, 0xFF);
}

void pic_ack(uint32_t irq) {
    if (irq >= 8) outb(PIC2_CMD, 0x20);
    outb(PIC1_CMD, 0x20);
}

void pic_mask(uint32_t irq) {
    uint16_t port = (irq < 8) ? PIC1_DATA : PIC2_DATA;
    uint8_t  bit  = (uint8_t)(irq & 7);
    uint8_t  mask = inb(port);
    outb(port, (uint8_t)(mask | (1 << bit)));
}

void pic_unmask(uint32_t irq) {
    uint16_t port = (irq < 8) ? PIC1_DATA : PIC2_DATA;
    uint8_t  bit  = (uint8_t)(irq & 7);
    uint8_t  mask = inb(port);
    outb(port, (uint8_t)(mask & ~(1 << bit)));
}
