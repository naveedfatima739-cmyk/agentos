#ifndef AGENTOS_FRAME_H
#define AGENTOS_FRAME_H

#include <stdint.h>

#define FRAME_SIZE 4096u

/* Physical frame allocator: first-fit over the reserved 16 MiB
 * region at 16..32 MiB (identity-mapped, supervisor-only). */
void     frame_init(void);
uint32_t frame_alloc(void);
uint32_t frame_alloc_contiguous(uint32_t count);
void     frame_free(uint32_t phys);
uint32_t frame_used(void);
uint32_t frame_total(void);

#endif
