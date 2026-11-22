#ifndef AGENTOS_SMP_H
#define AGENTOS_SMP_H

#include <stdint.h>

/* Maximum CPUs AgentOS can bring up. The boot GDT has room for the BSP
 * TSS; APs use a private trampoline GDT with their own TSS descriptor. */
#define SMP_MAX_CPUS 4

/* Per-CPU state. Each field is written only by its owner CPU (apart from
 * the initial lapic_id, filled by the BSP before the SIPI). */
typedef struct {
    volatile uint32_t online;    /* 1 after the AP reaches smp_ap_main() */
    volatile uint32_t lapic_id;  /* local APIC ID from the MADT */
    volatile uint32_t ticks;     /* LAPIC timer interrupts on this CPU */
    volatile uint32_t work;      /* AP idle-loop iterations */
} smp_cpu_t;

void smp_init(void);
void smp_ap_main(void);
void smp_timer_irq(void);

uint32_t smp_cpu_count(void);
uint32_t smp_online_count(void);
const smp_cpu_t *smp_cpu_info(uint32_t index);

#endif
