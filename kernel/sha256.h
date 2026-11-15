#ifndef AGENTOS_SHA256_H
#define AGENTOS_SHA256_H

#include <stdint.h>

/* Freestanding SHA-256 (Milestone L phase 1). */

typedef struct {
    uint32_t state[8];
    uint64_t bytes;          /* total bytes processed */
    uint8_t  buf[64];        /* partial block buffer */
    uint32_t buf_len;        /* bytes in buf */
} sha256_ctx_t;

#define SHA256_LEN 32

void sha256_init(sha256_ctx_t *ctx);
void sha256_update(sha256_ctx_t *ctx, const void *data, uint32_t len);
void sha256_final(sha256_ctx_t *ctx, uint8_t out[SHA256_LEN]);

/* One-shot convenience helper. */
void sha256(const void *data, uint32_t len, uint8_t out[SHA256_LEN]);

#endif
