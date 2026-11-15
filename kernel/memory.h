#ifndef AGENTOS_MEMORY_H
#define AGENTOS_MEMORY_H

#include <stdint.h>

/* Native agent memory (Milestone H). A "vector" is MEM_DIM uint32 components;
 * similarity is the dot product. Entries are owned per agent pid. */
#define MEM_DIM   4
#define MEM_MAX   64

#define MEM_LOG_PATH   "/memories"
#define MEM_LOG_REC    28

typedef struct {
    int32_t  agent_pid;
    uint32_t key;
    uint32_t vec[MEM_DIM];
    uint32_t stamp;
} mem_log_rec_t;

typedef struct {
    int32_t  agent_pid;
    uint32_t key;
    uint32_t vec[MEM_DIM];
    uint32_t stamp;
} mem_entry_t;

void     memory_init(void);

/* Save (or overwrite) one vector under key for an agent. Returns 0/-1. */
int      mem_save(int agent_pid, uint32_t key, const uint32_t *v);

/* Embedding interface (Milestone H phase 3). v1 = deterministic FNV-1a hash
 * of the text -> 4 u32 components. Returns 0 on success. */
int      mem_embed(const char *text, uint32_t *v);

/* Load one entry. Returns 0 found / -1 not found; fills out[MEM_DIM]. */
int      mem_load(int agent_pid, uint32_t key, uint32_t *out);

/* Number of stored entries for an agent. */
uint32_t mem_count(int agent_pid);

/* Bytes appended to the on-disk log so far (persistence bookkeeping). */
uint32_t mem_log_bytes(void);

/* Query: best dot-product match for the agent. Fills best_key / best_score /
 * count (0 when nothing stored). */
void     mem_query(int agent_pid, const uint32_t *q,
                   uint32_t *best_key, uint32_t *best_score, uint32_t *count);

/* Context injection (Milestone H phase 6): best stored vector for an agent. */
void     mem_context(int agent_pid, uint32_t *v, uint32_t *score, uint32_t *count);

/* Top-K query (Milestone H phase 4). Returns number of entries produced. */
void     mem_query_top(int agent_pid, const uint32_t *q, int top,
                       uint32_t *out_keys, uint32_t *out_scores, uint32_t *out_count);

#endif
