/* ============================================================
 * AgentOS GDT — flat 32-bit segments + ring3 segments + TSS.
 *
 * Selectors:
 *   0x08 ring0 code   0x10 ring0 data
 *   0x1B ring3 code   0x23 ring3 data
 *   0x28 TSS
 * ============================================================ */
#include "gdt.h"

#include <stdint.h>

struct gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_middle;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
} __attribute__((packed));

struct gdt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

/* 32-bit TSS. iomap_base == sizeof(tss) means "no I/O bitmap", so all
 * I/O instructions are privileged and fault in ring3. */
typedef struct {
    uint32_t prev_tss;
    uint32_t esp0, ss0, esp1, ss1, esp2, ss2;
    uint32_t cr3, eip, eflags;
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t es, cs, ss, ds, fs, gs;
    uint32_t ldt;
    uint16_t trap;
    uint16_t iomap_base;
} __attribute__((packed)) tss_t;

static struct gdt_entry gdt[6];
static struct gdt_ptr   gp;
static tss_t            tss;

extern void gdt_flush(uint32_t gdt_ptr_addr);

static void gdt_set_gate(int num, uint32_t base, uint32_t limit,
                         uint8_t access, uint8_t gran) {
    gdt[num].base_low    = (uint16_t)(base & 0xFFFF);
    gdt[num].base_middle = (uint8_t)((base >> 16) & 0xFF);
    gdt[num].base_high   = (uint8_t)((base >> 24) & 0xFF);

    gdt[num].limit_low   = (uint16_t)(limit & 0xFFFF);
    gdt[num].granularity = (uint8_t)(((limit >> 16) & 0x0F) | (gran & 0xF0));

    gdt[num].access = access;
}

static void tss_prepare(void) {
    uint8_t *p = (uint8_t *)&tss;
    for (uint32_t i = 0; i < sizeof(tss); i++)
        p[i] = 0;

    tss.ss0        = GDT_KERNEL_DATA;
    tss.iomap_base = (uint16_t)sizeof(tss_t);

    gdt_set_gate(5, (uint32_t)&tss, sizeof(tss_t) - 1, 0x89, 0x00);
}

void gdt_init(void) {
    gp.limit = (uint16_t)(sizeof(gdt) - 1);
    gp.base  = (uint32_t)&gdt;

    gdt_set_gate(0, 0, 0,          0x00, 0x00); /* null descriptor */
    gdt_set_gate(1, 0, 0x000FFFFF, 0x9A, 0xCF); /* ring0 code */
    gdt_set_gate(2, 0, 0x000FFFFF, 0x92, 0xCF); /* ring0 data */
    gdt_set_gate(3, 0, 0x000FFFFF, 0xFA, 0xCF); /* ring3 code */
    gdt_set_gate(4, 0, 0x000FFFFF, 0xF2, 0xCF); /* ring3 data */

    tss_prepare();
    gdt_flush((uint32_t)&gp);

    uint16_t sel = GDT_TSS;
    __asm__ volatile("ltr %0" : : "r"(sel));
}

void tss_set_esp0(uint32_t esp0) {
    tss.esp0 = esp0;
}

uint32_t tss_get_esp0(void) {
    return tss.esp0;
}
