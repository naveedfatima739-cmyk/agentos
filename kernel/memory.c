/* ============================================================
 * AgentOS agent memory — native in-kernel vector store (Milestone H).
 *
 * Phase H1: per-agent entry table + store / load / query by dot product.
 * Phase H2: entries are appended to the MyFS log file `/mem` and reloaded
 *          from it on boot (journaled persistence).
 * ============================================================ */
#include "memory.h"
#include "myfs.h"
#include "sched.h"

static mem_entry_t mems[MEM_MAX];
static uint32_t     mem_used;
static uint32_t     mem_log_bytes_cnt;

static int mem_insert(int agent_pid, uint32_t key, const uint32_t *v, int to_log);

void memory_init(void) {
    mem_used = 0;
    mem_log_bytes_cnt = 0;

    int fd = fs_open(MEM_LOG_PATH);
    if (fd < 0) {
        if (fs_create(MEM_LOG_PATH) != 0)
            return; /* RAM-only mode */
        fd = fs_open(MEM_LOG_PATH);
    }
    if (fd < 0)
        return;

    mem_log_rec_t recs[8];
    for (;;) {
        int n = fs_read(fd, recs, MEM_LOG_REC);
        if (n != (int)MEM_LOG_REC)
            break;
        mem_insert(recs[0].agent_pid, recs[0].key, recs[0].vec, 0);
        mem_log_bytes_cnt += MEM_LOG_REC;
    }
    fs_close(fd);
}

int mem_save(int agent_pid, uint32_t key, const uint32_t *v) {
    return mem_insert((int)agent_pid, key, v, 1);
}

int mem_embed(const char *text, uint32_t *v) {
    if (!text || !v)
        return -1;

    uint32_t h = 2166136261u;
    while (*text) {
        h ^= (uint32_t)(uint8_t)*text++;
        h *= 16777619u;
    }

    for (uint32_t d = 0; d < MEM_DIM; d++)
        v[d] = (h >> (8 * d)) & 0xFFu;
    return 0;
}

int mem_load(int agent_pid, uint32_t key, uint32_t *out) {
    for (uint32_t i = 0; i < mem_used; i++) {
        if (mems[i].agent_pid == (int32_t)agent_pid && mems[i].key == key) {
            for (uint32_t d = 0; d < MEM_DIM; d++)
                out[d] = mems[i].vec[d];
            return 0;
        }
    }
    return -1;
}

uint32_t mem_count(int agent_pid) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < mem_used; i++) {
        if (mems[i].agent_pid == (int32_t)agent_pid)
            n++;
    }
    return n;
}

void mem_query(int agent_pid, const uint32_t *q,
               uint32_t *best_key, uint32_t *best_score, uint32_t *count) {
    uint32_t best = 0;
    uint32_t bk = 0;
    uint32_t c = 0;
    int found = 0;

    for (uint32_t i = 0; i < mem_used; i++) {
        if (mems[i].agent_pid != (int32_t)agent_pid)
            continue;
        c++;
        uint32_t dot = 0;
        for (uint32_t d = 0; d < MEM_DIM; d++)
            dot += q[d] * mems[i].vec[d];
        if (!found || dot > best) {
            found = 1;
            best = dot;
            bk = mems[i].key;
        }
    }

    *best_key = bk;
    *best_score = best;
    *count = c;
}

void mem_query_top(int agent_pid, const uint32_t *q, int top,
                   uint32_t *out_keys, uint32_t *out_scores, uint32_t *out_count) {
    uint32_t keys[8];
    uint32_t scores[8];
    uint32_t cnt = 0;

    for (uint32_t i = 0; i < mem_used; i++) {
        if (mems[i].agent_pid != (int32_t)agent_pid)
            continue;
        if (cnt < 8) {
            keys[cnt] = mems[i].key;
            uint32_t dot = 0;
            for (uint32_t d = 0; d < MEM_DIM; d++)
                dot += q[d] * mems[i].vec[d];
            scores[cnt] = dot;
        }
        cnt++;
    }

    int k = top;
    if (k < 0) k = 0;
    if (k > 8) k = 8;
    if ((uint32_t)k > cnt) k = (int)cnt;

    for (int i = 0; i < k; i++) {
        int best = i;
        for (int j = i + 1; j < k; j++) {
            if (scores[j] > scores[best])
                best = j;
        }
        uint32_t tk = keys[i]; keys[i] = keys[best]; keys[best] = tk;
        uint32_t ts = scores[i]; scores[i] = scores[best]; scores[best] = ts;
        if (i < (int)cnt) {
            out_keys[i] = keys[i];
            out_scores[i] = scores[i];
        }
    }

    *out_count = (uint32_t)k;
}

void mem_context(int agent_pid, uint32_t *v, uint32_t *score, uint32_t *count) {
    uint32_t best = 0;
    int found = 0;

    for (uint32_t i = 0; i < mem_used; i++) {
        if (mems[i].agent_pid != (int32_t)agent_pid)
            continue;

        if (!found) {
            /* first stored vector of this agent is the context reference */
            for (uint32_t d = 0; d < MEM_DIM; d++)
                v[d] = mems[i].vec[d];
            uint32_t dot = 0;
            for (uint32_t d = 0; d < MEM_DIM; d++)
                dot += v[d] * mems[i].vec[d];
            best = dot;
            found = 1;
        }
    }

    *score = found ? best : 0;
    *count = 0;
    for (uint32_t i = 0; i < mem_used; i++) {
        if (mems[i].agent_pid == (int32_t)agent_pid)
            (*count)++;
    }
}

uint32_t mem_log_bytes(void) {
    return mem_log_bytes_cnt;
}

/* ---- internal insert (optionally appending to the MyFS log) ---- */
static int mem_insert(int agent_pid, uint32_t key, const uint32_t *v, int to_log) {
    uint32_t found = (uint32_t)-1;

    for (uint32_t i = 0; i < mem_used; i++) {
        if (mems[i].agent_pid == (int32_t)agent_pid && mems[i].key == key) {
            found = i;
            break;
        }
    }

    if (found == (uint32_t)-1) {
        if (mem_used >= MEM_MAX)
            return -2;
        found = mem_used++;
    }

    mems[found].agent_pid = (int32_t)agent_pid;
    mems[found].key = key;
    for (uint32_t d = 0; d < MEM_DIM; d++)
        mems[found].vec[d] = v[d];
    mems[found].stamp = 1;

    if (to_log) {
        int fd = fs_open(MEM_LOG_PATH);
        if (fd < 0) {
            if (fs_create(MEM_LOG_PATH) != 0)
                return -1;
            fd = fs_open(MEM_LOG_PATH);
        }
        if (fd < 0)
            return -1;

        if (fs_seek(fd, mem_log_bytes_cnt) != 0) {
            fs_close(fd);
            return -1;
        }

        mem_log_rec_t rec;
        rec.agent_pid = (int32_t)agent_pid;
        rec.key = key;
        for (uint32_t d = 0; d < MEM_DIM; d++)
            rec.vec[d] = v[d];
        rec.stamp = 1;

        if (fs_write(fd, &rec, sizeof(rec)) != (int)sizeof(rec)) {
            fs_close(fd);
            return -1;
        }

        fs_close(fd);
        mem_log_bytes_cnt += sizeof(rec);
    }

    return 0;
}
