/* ============================================================
 * AgentOS IDT — 32 CPU exception gates + 16 hardware IRQ gates
 * ============================================================ */
#include "idt.h"

struct idt_entry {
    uint16_t base_lo;
    uint16_t sel;
    uint8_t  always0;
    uint8_t  flags;
    uint16_t base_hi;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

static struct idt_entry idt[256];
static struct idt_ptr   idtp;

/* Stub address tables exported from asm/isr.asm */
extern uint32_t isr_stub_table[];
extern uint32_t irq_stub_table[];
extern uint32_t smp_timer_stub[];

extern void idt_load(uint32_t idt_ptr_addr);
extern void syscall_stub(void);

void idt_set_gate(uint8_t num, uint32_t base, uint16_t sel, uint8_t flags) {
    idt[num].base_lo = (uint16_t)(base & 0xFFFF);
    idt[num].sel     = sel;
    idt[num].always0 = 0;
    idt[num].flags   = flags;
    idt[num].base_hi = (uint16_t)((base >> 16) & 0xFFFF);
}

void idt_init(void) {
    for (int i = 0; i < 256; i++) {
        idt[i].base_lo = 0;
        idt[i].sel     = 0;
        idt[i].always0 = 0;
        idt[i].flags   = 0;
        idt[i].base_hi = 0;
    }

    idtp.limit = (uint16_t)(sizeof(idt) - 1);
    idtp.base  = (uint32_t)&idt;

    /* 0x8E = present, ring 0, 32-bit interrupt gate */
    for (int i = 0; i < 32; i++)
        idt_set_gate((uint8_t)i, isr_stub_table[i], 0x08, 0x8E);

    for (int i = 0; i < 16; i++)
        idt_set_gate((uint8_t)(32 + i), irq_stub_table[i], 0x08, 0x8E);

    /* vector 0x40: local APIC timer on application processors.
     * Not routed through the PIC; the BSP never enables its LVT timer. */
    idt_set_gate(0x40, (uint32_t)smp_timer_stub, 0x08, 0x8E);

    /* int 0x80: DPL=3 so ring3 code can call it once user mode exists. */
    idt_set_gate(0x80, (uint32_t)syscall_stub, 0x08, 0xEE);

    idt_load((uint32_t)&idtp);
}

uint32_t idt_pointer_addr(void) {
    return (uint32_t)&idtp;
}
