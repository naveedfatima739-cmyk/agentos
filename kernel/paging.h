#ifndef AGENTOS_PAGING_H
#define AGENTOS_PAGING_H

#include <stdint.h>

#define PAGE_PRESENT 0x001u
#define PAGE_RW      0x002u
#define PAGE_USER    0x004u

/* User virtual layout (4 MiB windows, one PDE each). */
#define USER_BASE         0x40000000u
#define USER_LIMIT        0x40400000u
#define USER_CODE_VA      0x40000000u
#define USER_DATA_VA      0x40001000u
#define USER_STACK_BOTTOM 0x40002000u
#define USER_STACK_TOP    0x40004000u
#define USER_HEAP_VA      0x40010000u
#define USER_HEAP_LIMIT   0x40100000u   /* first window heap end */

#define USER_WINDOW_STRIDE 0x00400000u  /* 4 MiB */
#define USER_WINDOW_COUNT  4u           /* PDE 256..259, 16 MiB total */
#define USER_PDE_INDEX     (USER_BASE >> 22)

/* Overflow windows (each 4 MiB). */
#define USER_BASE_2       0x40400000u
#define USER_BASE_3       0x40800000u
#define USER_BASE_4       0x40C00000u
#define USER_LIMIT_2      0x40800000u   /* end of window 2 */
#define USER_LIMIT_4      0x41000000u   /* end of window 4 */
#define USER_PDE_INDEX_2  257u
#define USER_PDE_INDEX_3  258u
#define USER_PDE_INDEX_4  259u

/* Identity-map the first 16 MiB (supervisor-only) and enable paging. */
void paging_init(void);

/* Number of 4 KiB pages currently identity-mapped. */
uint32_t paging_mapped_pages(void);

uint32_t paging_kernel_pd_phys(void);

/* Identity-map one 4 KiB MMIO page (e.g. the local APIC at 0xFEE00000)
 * into the kernel directory. Supervisor-only, cache-default. */
void paging_map_mmio(uint32_t phys);

/* Load a page directory if it differs from the active one. */
void paging_switch(uint32_t pd_phys);
void paging_flush_tlb(void);

/* Build an agent address space: shared supervisor kernel + user PTs. */
void paging_build_user_pd(uint32_t *pd, uint32_t **pts, uint32_t num);

/* Check that PDE (256 + window) is present in a page directory. */
int paging_user_pd_has_window(uint32_t pd_phys, uint32_t window);
void paging_user_map(uint32_t *pt, uint32_t va, uint32_t phys, uint32_t flags);
void paging_user_unmap(uint32_t *pt, uint32_t va);

/* Pointer validation for ring3 syscall arguments. */
int paging_user_range_ok(uint32_t va, uint32_t len);
int paging_user_str_ok(const char *s, uint32_t max);

#endif
