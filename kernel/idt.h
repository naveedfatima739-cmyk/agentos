#ifndef AGENTOS_IDT_H
#define AGENTOS_IDT_H

#include <stdint.h>

/* Register snapshot pushed by the ISR stubs (low -> high address).
 *
 * The stub does `pusha` first, then `push ds`, so the layout is:
 *   ds, edi, esi, ebp, esp, ebx, edx, ecx, eax, int_no, err, eip, cs, eflags
 */
typedef struct {
    uint32_t ds;
    uint32_t edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax;
    uint32_t int_no;
    uint32_t err_code;
    uint32_t eip, cs, eflags;
} registers_t;

void idt_init(void);
void idt_set_gate(uint8_t num, uint32_t base, uint16_t sel, uint8_t flags);

/* Linear address of the 6-byte IDT pointer, used by the AP trampoline. */
uint32_t idt_pointer_addr(void);

#endif
