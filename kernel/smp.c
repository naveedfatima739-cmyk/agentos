/* ============================================================
 * AgentOS SMP — CPU discovery, local APIC and application processors
 *
 * Scope (deliberate): the BSP keeps running the existing PIT-driven
 * scheduler, frame allocator and filesystem. APs bring themselves up,
 * install a private GDT/TSS and service a periodic local APIC timer on
 * vector 0x40. They only touch their own per-CPU state and their own
 * LAPIC, so no shared kernel structure needs a lock yet.
 *
 * Discovery uses ACPI: RSDP -> RSDT -> MADT ("APIC"). If no table is
 * present the kernel stays single-CPU instead of guessing.
 * ============================================================ */
#include "smp.h"
#include "console.h"
#include "idt.h"
#include "io.h"
#include "paging.h"

extern uint8_t ap_trampoline_start[];
extern uint8_t ap_trampoline_end[];

/* Local APIC registers (byte offsets from the MMIO base). */
#define LAPIC_ID          0x020u
#define LAPIC_EOI         0x0B0u
#define LAPIC_SVR         0x0F0u
#define LAPIC_ICR_LOW     0x300u
#define LAPIC_ICR_HIGH    0x310u
#define LAPIC_LVT_TIMER   0x320u
#define LAPIC_INIT_COUNT  0x380u
#define LAPIC_DIVIDE      0x3E0u

#define LAPIC_DEFAULT_PHYS 0xFEE00000u
#define TRAMP_PHYS         0x00007000u

/* Offsets inside the flat trampoline (keep in sync with
 * boot/ap_trampoline.asm). */
#define TRAMP_TSS_DESC    0x218u
#define TRAMP_PATCH_PD    0x230u
#define TRAMP_PATCH_STACK 0x234u
#define TRAMP_PATCH_ENTRY 0x238u
#define TRAMP_PATCH_IDTP  0x23Cu

#define AP_STACK_SIZE 16384u
#define TSS_SIZE      104u

static smp_cpu_t cpus[SMP_MAX_CPUS];
static volatile uint32_t cpu_count;
static volatile uint32_t online_count;
static volatile uint32_t *lapic;
static uint32_t lapic_phys;
static uint32_t bsp_id;

/* Private stacks and TSSes for APs 1..N-1 (slot 0 is the BSP). */
static uint8_t ap_stacks[SMP_MAX_CPUS - 1][AP_STACK_SIZE] __attribute__((aligned(16)));
static uint8_t ap_tsses[SMP_MAX_CPUS - 1][TSS_SIZE] __attribute__((aligned(16)));

static inline uint32_t lapic_read(uint32_t off) {
    return lapic[off >> 2];
}

static inline void lapic_write(uint32_t off, uint32_t val) {
    lapic[off >> 2] = val;
}

/* Interrupt-safe delay for the INIT/SIPI handshake. Interrupts are still
 * disabled in kernel_main at this point, so PIT ticks cannot be used. */
static void spin(uint32_t n) {
    for (volatile uint32_t i = 0; i < n; i++)
        io_wait();
}

/* ---- ACPI table walking (32-bit RSDT; enough for QEMU and real BIOS) ---- */
static int sig4(uint32_t addr, const char *s) {
    volatile uint8_t *b = (volatile uint8_t *)addr;
    return b[0] == s[0] && b[1] == s[1] && b[2] == s[2] && b[3] == s[3];
}

static uint32_t find_rsdt(void) {
    /* The ACPI 1.0 RSDP signature is the 8 bytes "RSD PTR "; it is also
     * 16-byte aligned inside the 0xE0000..0xFFFFF BIOS ROM region. */
    static const char rsdp_sig[8] = {
        'R', 'S', 'D', ' ', 'P', 'T', 'R', ' '
    };

    for (uint32_t p = 0x000E0000u; p < 0x000FFFFFu; p += 16u) {
        volatile uint8_t *b = (volatile uint8_t *)p;

        uint32_t match = 1;
        for (uint32_t k = 0; k < 8u; k++)
            if (b[k] != (uint8_t)rsdp_sig[k])
                match = 0;
        if (!match)
            continue;

        uint32_t sum = 0;
        for (uint32_t i = 0; i < 20u; i++)
            sum += b[i];
        if ((sum & 0xFFu) != 0)
            continue;

        uint32_t rsdt = *(volatile uint32_t *)(p + 16u);
        if (!rsdt)
            continue;
        paging_map_mmio(rsdt);
        if (sig4(rsdt, "RSDT"))
            return rsdt;
    }
    return 0;
}

static uint32_t find_madt(uint32_t rsdt) {
    /* ACPI tables often live well above the 32 MiB identity mapping. */
    paging_map_mmio(rsdt);
    uint32_t len = *(volatile uint32_t *)(rsdt + 4u);
    uint32_t entries = (len >= 36u) ? (len - 36u) / 4u : 0u;
    if (entries > 128u)
        entries = 128u;

    for (uint32_t i = 0; i < entries; i++) {
        uint32_t p = *(volatile uint32_t *)(rsdt + 36u + i * 4u);
        if (!p)
            continue;
        paging_map_mmio(p);
        if (sig4(p, "APIC"))
            return p;
    }
    return 0;
}

static void parse_madt(uint32_t madt) {
    paging_map_mmio(madt);
    volatile uint8_t *m = (volatile uint8_t *)madt;
    uint32_t len = *(volatile uint32_t *)(madt + 4u);
    if (len > 4096u)
        paging_map_mmio(madt + len - 1u);

    lapic_phys = *(volatile uint32_t *)(madt + 36u);
    if (!lapic_phys)
        lapic_phys = LAPIC_DEFAULT_PHYS;

    cpu_count = 0;
    for (uint32_t k = 0; k < SMP_MAX_CPUS; k++)
        cpus[k].lapic_id = 0xFFFFFFFFu;   /* .bss zeros are not a valid ID */

    for (uint32_t off = 44u; off + 2u <= len && cpu_count < SMP_MAX_CPUS; ) {
        uint8_t type = m[off];
        uint8_t elen = m[off + 1u];
        if (elen < 2u)
            break;

        if (type == 0u && elen >= 8u &&
            (*(volatile uint32_t *)(madt + off + 4u) & 1u)) {
            uint32_t id = m[off + 3u];
            int seen = 0;
            for (uint32_t i = 0; i < cpu_count; i++)
                if (cpus[i].lapic_id == id)
                    seen = 1;
            if (!seen) {
                cpus[cpu_count].lapic_id = id;
                cpus[cpu_count].online = 0;
                cpus[cpu_count].ticks = 0;
                cpus[cpu_count].work = 0;
                cpu_count++;
            }
        } else if (type == 5u && elen >= 12u) {
            uint32_t addr = *(volatile uint32_t *)(madt + off + 4u);
            if (addr)
                lapic_phys = addr;
        }
        off += elen;
    }
}

/* ---- Low-memory descriptor setup ---- */
static void write_tss_desc(uint8_t *d, uint32_t base) {
    d[0] = 0x67;                    /* limit 103 = sizeof(tss)-1 */
    d[1] = 0x00;
    d[2] = (uint8_t)(base & 0xFFu);
    d[3] = (uint8_t)((base >> 8) & 0xFFu);
    d[4] = (uint8_t)((base >> 16) & 0xFFu);
    d[5] = 0x89;                    /* present, ring0, 32-bit TSS */
    d[6] = 0x00;                    /* byte granularity */
    d[7] = (uint8_t)((base >> 24) & 0xFFu);
}

static void prepare_tss(uint8_t *t, uint32_t esp0) {
    for (uint32_t i = 0; i < TSS_SIZE; i++)
        t[i] = 0;
    *(uint32_t *)(t + 4u)   = esp0;          /* esp0 */
    *(uint32_t *)(t + 8u)   = 0x10u;         /* ss0 = ring0 data */
    *(uint16_t *)(t + 102u) = TSS_SIZE;      /* no I/O bitmap */
}

/* ---- BSP side ---- */
void smp_init(void) {
    uint32_t rsdt = find_rsdt();
    uint32_t madt = rsdt ? find_madt(rsdt) : 0u;

    if (!madt) {
        cpu_count = 1;
        online_count = 1;
        cpus[0].lapic_id = 0;
        cpus[0].online = 1;
        console_write("[ ok ] SMP: no ACPI MADT; 1 CPU (BSP only)\n");
        return;
    }

    parse_madt(madt);
    if (cpu_count == 0) {
        cpu_count = 1;
        online_count = 1;
        cpus[0].lapic_id = 0;
        cpus[0].online = 1;
        console_write("[ ok ] SMP: MADT has no enabled LAPIC; 1 CPU\n");
        return;
    }

    paging_map_mmio(lapic_phys);
    lapic = (volatile uint32_t *)lapic_phys;
    bsp_id = (lapic_read(LAPIC_ID) >> 24) & 0xFFu;

    console_write("[ ok ] SMP: MADT reports ");
    console_write_dec(cpu_count);
    console_write(" CPU(s), LAPIC @ 0x");
    console_write_hex(lapic_phys);
    console_write("\n");

    /* Enable the BSP's LAPIC so IPIs can be sent. Its LVT timer stays
     * masked: the PIT continues to drive the existing scheduler. */
    lapic_write(LAPIC_SVR, 0x000001FFu);

    int bsp_index = -1;
    for (uint32_t i = 0; i < cpu_count; i++)
        if (cpus[i].lapic_id == bsp_id)
            bsp_index = (int)i;
    if (bsp_index < 0) {
        console_write("[warn] SMP: BSP APIC id not in MADT; using 1 CPU\n");
        cpu_count = 1;
        online_count = 1;
        cpus[0].online = 1;
        return;
    }
    cpus[bsp_index].online = 1;
    online_count = 1;

    if (cpu_count == 1) {
        console_write("[ ok ] SMP: single CPU; scheduler remains on BSP\n");
        return;
    }

    /* Copy the real-mode trampoline below 1 MiB and patch its pointers. */
    {
        uint8_t *tr = (uint8_t *)TRAMP_PHYS;
        uint32_t len = (uint32_t)(ap_trampoline_end - ap_trampoline_start);
        if (len > 4096u)
            len = 4096u;
        for (uint32_t i = 0; i < len; i++)
            tr[i] = ap_trampoline_start[i];

        *(volatile uint32_t *)(tr + TRAMP_PATCH_PD)    = paging_kernel_pd_phys();
        *(volatile uint32_t *)(tr + TRAMP_PATCH_IDTP)  = idt_pointer_addr();
        *(volatile uint32_t *)(tr + TRAMP_PATCH_ENTRY) = (uint32_t)&smp_ap_main;
    }

    uint32_t ap_slot = 0;
    for (uint32_t i = 0; i < cpu_count; i++) {
        if ((int)i == bsp_index)
            continue;
        if (ap_slot >= SMP_MAX_CPUS - 1u)
            break;

        uint32_t stack_top = ((uint32_t)&ap_stacks[ap_slot][AP_STACK_SIZE]) & ~0xFu;
        uint8_t *tr = (uint8_t *)TRAMP_PHYS;
        *(volatile uint32_t *)(tr + TRAMP_PATCH_STACK) = stack_top;
        write_tss_desc(tr + TRAMP_TSS_DESC, (uint32_t)&ap_tsses[ap_slot][0]);
        prepare_tss(&ap_tsses[ap_slot][0], stack_top);

        cpus[i].online = 0;
        cpus[i].ticks = 0;
        cpus[i].work = 0;

        /* INIT IPI, then two SIPIs (the AP may miss the first). */
        lapic_write(LAPIC_ICR_HIGH, cpus[i].lapic_id << 24);
        lapic_write(LAPIC_ICR_LOW,  0x00004500u);
        spin(50000u);

        lapic_write(LAPIC_ICR_HIGH, cpus[i].lapic_id << 24);
        lapic_write(LAPIC_ICR_LOW,  0x00000607u);   /* vector 0x07 -> 0x7000 */
        spin(2000u);
        lapic_write(LAPIC_ICR_HIGH, cpus[i].lapic_id << 24);
        lapic_write(LAPIC_ICR_LOW,  0x00000607u);

        for (volatile uint32_t w = 0; w < 10000000u && !cpus[i].online; w++)
            io_wait();

        if (cpus[i].online) {
            /* The AP increments online_count itself; don't double-count. */
            ap_slot++;
            console_write("[ ok ] SMP: CPU ");
            console_write_dec(i);
            console_write(" online (APIC id ");
            console_write_dec(cpus[i].lapic_id);
            console_write(")\n");
        } else {
            console_write("[warn] SMP: CPU ");
            console_write_dec(i);
            console_write(" did not respond to SIPI\n");
        }
    }
}

/* ---- AP side (runs with the trampoline GDT and kernel paging) ---- */
void smp_ap_main(void) {
    uint32_t id = (lapic_read(LAPIC_ID) >> 24) & 0xFFu;
    uint32_t slot = SMP_MAX_CPUS;

    for (uint32_t i = 0; i < cpu_count; i++) {
        if (cpus[i].lapic_id == id) {
            slot = i;
            break;
        }
    }
    if (slot == SMP_MAX_CPUS)
        goto ap_hang;

    cpus[slot].online = 1;
    __sync_fetch_and_add((uint32_t *)&online_count, 1u);

    /* Periodic LAPIC timer on vector 0x40. Divide by 128, 65536 counts
     * gives roughly 100 Hz on a typical QEMU guest. */
    lapic_write(LAPIC_SVR,        0x000001FFu);
    lapic_write(LAPIC_DIVIDE,     0x0000000Au);
    lapic_write(LAPIC_LVT_TIMER,  0x00020040u);   /* periodic | vector 0x40 */
    lapic_write(LAPIC_INIT_COUNT, 0x00010000u);

    /* The trampoline entered protected mode with IF=0; enable interrupts
     * so the LAPIC timer can wake us from hlt. */
    for (;;) {
        cpus[slot].work++;
        __asm__ volatile("sti; hlt");
    }

ap_hang:
    for (;;)
        __asm__ volatile("hlt");
}

/* ---- Interrupt / introspection ---- */
void smp_timer_irq(void) {
    if (!lapic)
        return;
    uint32_t id = (lapic_read(LAPIC_ID) >> 24) & 0xFFu;
    lapic_write(LAPIC_EOI, 0u);

    for (uint32_t i = 0; i < cpu_count; i++)
        if (cpus[i].lapic_id == id) {
            cpus[i].ticks++;
            break;
        }
}

uint32_t smp_cpu_count(void) {
    return cpu_count;
}

uint32_t smp_online_count(void) {
    return online_count;
}

const smp_cpu_t *smp_cpu_info(uint32_t index) {
    return (index < cpu_count) ? &cpus[index] : 0;
}
