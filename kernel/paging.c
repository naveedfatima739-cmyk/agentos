/* ============================================================
 * AgentOS paging
 *
 *   Kernel: first 32 MiB identity-mapped supervisor-only.
 *   Agent:  private page directory + 4 user page tables covering
 *           0x40000000..0x40FFFFFF (16 MiB, PDE 256..259).
 *
 * The kernel mappings are copied into every agent directory, so the
 * kernel can keep running after CR3 switches to an agent.
 * ============================================================ */
#include "paging.h"

#define PAGE_SIZE        4096u
#define NUM_PAGE_TABLES  8u   /* 8 * 1024 * 4 KiB = 32 MiB */

static uint32_t kernel_pd[1024] __attribute__((aligned(PAGE_SIZE)));
static uint32_t kernel_pt[NUM_PAGE_TABLES][1024] __attribute__((aligned(PAGE_SIZE)));
/* Spare page tables for supervisor-only MMIO/ACPI mappings above the
 * identity-mapped 32 MiB. At most one is needed per 4 MiB region. */
#define MMIO_REGION_COUNT 8u
static uint32_t mmio_pt[MMIO_REGION_COUNT][1024] __attribute__((aligned(PAGE_SIZE)));
static uint8_t  mmio_slot[1024];   /* PDE index -> slot+1, 0 = unused */
static uint32_t mmio_used;
static uint32_t active_pd;

static inline void load_page_directory(uint32_t phys) {
    __asm__ volatile("mov %0, %%cr3" : : "r"(phys) : "memory");
}

static inline void enable_paging(void) {
    uint32_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000u; /* CR0.PG */
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
}

static inline void invlpg(uint32_t va) {
    __asm__ volatile("invlpg (%0)" : : "r"(va) : "memory");
}

void paging_init(void) {
    for (uint32_t i = 0; i < 1024; i++)
        kernel_pd[i] = PAGE_RW;     /* not present, read/write */

    for (uint32_t t = 0; t < NUM_PAGE_TABLES; t++) {
        for (uint32_t i = 0; i < 1024; i++) {
            uint32_t phys = (t * 1024u + i) * PAGE_SIZE;
            kernel_pt[t][i] = phys | PAGE_PRESENT | PAGE_RW;
        }
        kernel_pd[t] = ((uint32_t)kernel_pt[t]) | PAGE_PRESENT | PAGE_RW;
    }

    load_page_directory((uint32_t)kernel_pd);
    active_pd = (uint32_t)kernel_pd;
    enable_paging();
}

uint32_t paging_mapped_pages(void) {
    return NUM_PAGE_TABLES * 1024u;
}

uint32_t paging_kernel_pd_phys(void) {
    return (uint32_t)kernel_pd;
}

void paging_map_mmio(uint32_t phys) {
    uint32_t page = phys & ~0xFFFu;
    uint32_t pdi = page >> 22;
    uint32_t pti = (page >> 12) & 0x3FFu;

    uint32_t slot = mmio_slot[pdi];
    if (slot == 0u) {
        if (mmio_used >= MMIO_REGION_COUNT)
            return;
        slot = ++mmio_used;
        mmio_slot[pdi] = (uint8_t)slot;
        kernel_pd[pdi] = ((uint32_t)mmio_pt[slot - 1u]) | PAGE_PRESENT | PAGE_RW;
    }
    mmio_pt[slot - 1u][pti] = page | PAGE_PRESENT | PAGE_RW;
    invlpg(page);
}

void paging_switch(uint32_t pd_phys) {
    if (!pd_phys || pd_phys == active_pd)
        return;
    load_page_directory(pd_phys);
    active_pd = pd_phys;
}

void paging_flush_tlb(void) {
    load_page_directory(active_pd);
}

void paging_build_user_pd(uint32_t *pd, uint32_t **pts, uint32_t num) {
    for (uint32_t i = 0; i < 1024; i++)
        pd[i] = 0;

    /* Kernel half: same supervisor mappings as the kernel directory. */
    for (uint32_t t = 0; t < NUM_PAGE_TABLES; t++)
        pd[t] = ((uint32_t)kernel_pt[t]) | PAGE_PRESENT | PAGE_RW;

    /* User page tables: one 4 MiB window per PDE 256.. (up to num). */
    for (uint32_t w = 0; w < num && w < USER_WINDOW_COUNT; w++) {
        uint32_t *pt = pts[w];
        if (!pt)
            continue;
        for (uint32_t i = 0; i < 1024; i++)
            pt[i] = 0;
        pd[USER_PDE_INDEX + w] = ((uint32_t)pt) | PAGE_PRESENT | PAGE_RW | PAGE_USER;
    }
}

void paging_user_map(uint32_t *pt, uint32_t va, uint32_t phys, uint32_t flags) {
    uint32_t idx = (va >> 12) & 0x3FF;
    pt[idx] = (phys & ~0xFFFu) | flags | PAGE_PRESENT;
    invlpg(va);
}

void paging_user_unmap(uint32_t *pt, uint32_t va) {
    uint32_t idx = (va >> 12) & 0x3FF;
    pt[idx] = 0;
    invlpg(va);
}

int paging_user_pd_has_window(uint32_t pd_phys, uint32_t window) {
    if (window >= USER_WINDOW_COUNT || !pd_phys)
        return 0;

    uint32_t *pd = (uint32_t *)pd_phys;
    uint32_t pde = pd[USER_PDE_INDEX + window];
    return (pde & PAGE_PRESENT) ? 1 : 0;
}

int paging_user_range_ok(uint32_t va, uint32_t len) {
    if (len == 0)
        return 1;
    if (va < USER_BASE)
        return 0;
    if (va + len < va)                 /* overflow */
        return 0;
    uint32_t end = va + len - 1;
    if (end >= USER_LIMIT_4)
        return 0;

    uint32_t *pd = (uint32_t *)active_pd;
    uint32_t first = va >> 12;
    uint32_t last  = end >> 12;

    for (uint32_t page = first; page <= last; page++) {
        uint32_t pde = pd[page >> 10];
        if ((pde & (PAGE_PRESENT | PAGE_USER)) != (PAGE_PRESENT | PAGE_USER))
            return 0;

        uint32_t *pt = (uint32_t *)(pde & ~0xFFFu);
        uint32_t pte = pt[page & 0x3FF];
        if ((pte & (PAGE_PRESENT | PAGE_USER)) != (PAGE_PRESENT | PAGE_USER))
            return 0;
    }
    return 1;
}

int paging_user_str_ok(const char *s, uint32_t max) {
    uint32_t va = (uint32_t)s;
    if (!va)
        return 0;

    for (uint32_t i = 0; i < max; i++) {
        if (!paging_user_range_ok(va + i, 1))
            return 0;
        if (*(volatile const char *)(va + i) == '\0')
            return 1;
    }
    return 0;
}
