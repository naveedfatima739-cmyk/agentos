/* ============================================================
 * AgentOS interrupt dispatcher
 *   - int 0x80             -> syscall handler
 *   - CPU exceptions 0..31  -> ring0: panic; ring3: kill that agent
 *   - hardware IRQs 32..47 -> drivers, EOI, then preemption
 * ============================================================ */
#include "idt.h"
#include "audit.h"
#include "console.h"
#include "io.h"
#include "pic.h"
#include "timer.h"
#include "sched.h"
#include "syscall.h"
#include "smp.h"

static const char *exception_name(uint32_t n) {
    switch (n) {
        case 0:  return "Divide-by-zero";
        case 1:  return "Debug";
        case 2:  return "NMI";
        case 3:  return "Breakpoint";
        case 4:  return "Overflow";
        case 5:  return "Bound range";
        case 6:  return "Invalid opcode";
        case 7:  return "Device not available";
        case 8:  return "Double fault";
        case 10: return "Invalid TSS";
        case 11: return "Segment not present";
        case 12: return "Stack-segment fault";
        case 13: return "General protection fault";
        case 14: return "Page fault";
        case 16: return "x87 floating point";
        case 17: return "Alignment check";
        case 18: return "Machine check";
        case 19: return "SIMD floating point";
        case 20: return "Virtualization";
        case 21: return "Control protection";
        default: return "Unknown exception";
    }
}

static uint32_t read_cr2(void) {
    uint32_t v;
    __asm__ volatile("mov %%cr2, %0" : "=r"(v));
    return v;
}

void isr_handler(registers_t *r) {
    /* ---- AP local-APIC timer: no PIC EOI, no BSP scheduler ---- */
    if (r->int_no == 0x40) {
        smp_timer_irq();
        return;
    }

    /* ---- syscall gate ---- */
    if (r->int_no == 0x80) {
        syscall_handler(r);
        return;
    }

    /* ---- CPU exceptions ---- */
    if (r->int_no < 32) {
        uint32_t from_user = (r->cs & 3u) == 3u;

        if (from_user) {
            /* Containment: one agent dies, the kernel and the other
             * agents keep running. */
            uint32_t detail = (r->int_no == 14) ? read_cr2() : r->eip;

            console_write("\n[contain] ring3 ");
            console_write(exception_name(r->int_no));
            console_write(" (#");
            console_write_dec(r->int_no);
            console_write(") eip=");
            console_write_hex(r->eip);
            if (r->int_no == 14) {
                console_write(" addr=");
                console_write_hex(detail);
            }
            console_write("; killing agent, kernel survives\n");

            sched_kill_current(AUDIT_KILL_FAULT, detail);
        }

        /* Ring0 fault: the kernel itself is broken. */
        console_write("\n[AgentOS] FATAL: ");
        console_write(exception_name(r->int_no));
        console_write(" (#");
        console_write_dec(r->int_no);
        console_write(")  err=");
        console_write_hex(r->err_code);
        console_write("  eip=");
        console_write_hex(r->eip);
        console_write("  cr2=");
        console_write_hex(read_cr2());
        console_write("\n[AgentOS] System halted.\n");

        for (;;)
            __asm__ volatile("cli; hlt");
    }

    /* ---- hardware IRQs ---- */
    uint32_t irq = r->int_no - 32;

    switch (irq) {
        case 0:  timer_handle_irq(); break;   /* PIT */
        case 1:  break;                       /* keyboard (later) */
        case 4:
            console_rx_push(inb(0x3F8));      /* COM1 RX -> input ring */
            break;
        default: break;
    }

    pic_ack(irq);

    /* Preempt only after the PIC has been acknowledged. */
    if (irq == 0)
        sched_tick();
}
