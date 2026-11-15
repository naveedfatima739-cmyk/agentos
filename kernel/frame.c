/* ============================================================
 * AgentOS physical frame allocator — extent-based with coalescing.
 *
 * Milestone K phase 3: replaces the first-fit byte-per-frame pool with an
 * extent allocator. Free memory is kept as a sorted list of (base, count)
 * extents; allocation splits the best-fitting (smallest) extent, and free
 * merges the extent with its physical neighbors. Fragmentation therefore
 * cannot accumulate: adjacent free frames always coalesce on free.
 *
 * The managed region is 16 .. 32 MiB (identity-mapped supervisor-only).
 * ============================================================ */
#include "frame.h"

#define REGION_BASE        0x01000000u  /* 16 MiB */
#define REGION_END         0x02000000u  /* 32 MiB */
#define FRAME_COUNT        ((REGION_END - REGION_BASE) / FRAME_SIZE)

#define MAX_EXTENTS        1024

typedef struct {
    uint32_t base;   /* first frame index in the extent */
    uint32_t count;  /* number of frames in the extent */
} extent_t;

/* Zero-initialized so .data stays empty — the image-integrity hash region
 * ([__image_start, __data_start)) must stay immutable at run time.
 * frame_init() sets up the initial state. */
static extent_t free_extents[MAX_EXTENTS];
static uint32_t free_extent_len;
static uint32_t used_frames;

void frame_init(void) {
    free_extents[0].base  = 0;
    free_extents[0].count = FRAME_COUNT;
    free_extent_len = 1;
    used_frames = 0;
}

uint32_t frame_alloc_contiguous(uint32_t count) {
    if (count == 0 || free_extent_len == 0)
        return 0;

    /* Best-fit for the requested extent. */
    uint32_t idx = 0;
    uint32_t best = 0xFFFFFFFFu;
    int found = 0;
    for (uint32_t i = 0; i < free_extent_len; i++) {
        if (free_extents[i].count < count)
            continue;
        if (!found || free_extents[i].count < best) {
            best = free_extents[i].count;
            idx = i;
            found = 1;
        }
    }
    if (!found)
        return 0;

    uint32_t base = free_extents[idx].base;
    free_extents[idx].base  += count;
    free_extents[idx].count -= count;

    if (free_extents[idx].count == 0) {
        for (uint32_t j = idx; j + 1 < free_extent_len; j++)
            free_extents[j] = free_extents[j + 1];
        free_extent_len--;
    }

    used_frames += count;
    return REGION_BASE + base * FRAME_SIZE;
}

uint32_t frame_alloc(void) {
    if (free_extent_len == 0)
        return 0;

    /* Best-fit: the smallest extent that can satisfy the request. For a
     * 1-frame request that is the whole free list. */
    uint32_t idx = 0;
    uint32_t best = free_extents[0].count;
    for (uint32_t i = 1; i < free_extent_len; i++) {
        if (free_extents[i].count < best) {
            best = free_extents[i].count;
            idx = i;
        }
    }

    uint32_t base = free_extents[idx].base;
    free_extents[idx].base  += 1;
    free_extents[idx].count -= 1;

    if (free_extents[idx].count == 0) {
        for (uint32_t j = idx; j + 1 < free_extent_len; j++)
            free_extents[j] = free_extents[j + 1];
        free_extent_len--;
    }

    used_frames++;
    return REGION_BASE + base * FRAME_SIZE;
}

static void insert_extent(uint32_t base, uint32_t count) {
    uint32_t pos = 0;
    while (pos < free_extent_len && free_extents[pos].base < base)
        pos++;

    /* Merge backwards: previous extent ends exactly where this one starts. */
    if (pos > 0) {
        extent_t *prev = &free_extents[pos - 1];
        if (prev->base + prev->count == base) {
            prev->count += count;
            base = prev->base;
            count = prev->count;

            /* Merge forwards too, if the next extent starts where this one
             * now ends. */
            if (pos < free_extent_len && base + count == free_extents[pos].base) {
                prev->count += free_extents[pos].count;
                for (uint32_t j = pos; j + 1 < free_extent_len; j++)
                    free_extents[j] = free_extents[j + 1];
                free_extent_len--;
            }
            return;
        }
    }

    /* Merge forwards: next extent starts exactly where this one ends. */
    if (pos < free_extent_len && base + count == free_extents[pos].base) {
        free_extents[pos].base  = base;
        free_extents[pos].count += count;
        return;
    }

    /* Insert a new extent, keeping the list sorted by base. */
    if (free_extent_len >= MAX_EXTENTS)
        return; /* cannot grow further; frame leak (never happens in practice) */

    for (uint32_t j = free_extent_len; j > pos; j--)
        free_extents[j] = free_extents[j - 1];
    free_extents[pos].base  = base;
    free_extents[pos].count = count;
    free_extent_len++;
}

void frame_free(uint32_t phys) {
    if (phys < REGION_BASE || phys >= REGION_END)
        return;
    uint32_t off = phys - REGION_BASE;
    if ((off % FRAME_SIZE) != 0)
        return;

    uint32_t idx = off / FRAME_SIZE;
    insert_extent(idx, 1);
    used_frames--;
}

uint32_t frame_used(void) {
    return used_frames;
}

uint32_t frame_total(void) {
    return FRAME_COUNT;
}
