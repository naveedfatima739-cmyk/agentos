#ifndef AGENTOS_VERIFY_H
#define AGENTOS_VERIFY_H

#include <stdint.h>

/* Image verification (Milestone I phase 2). The kernel computes an
 * FNV-1a hash over the immutable image region ([__image_start,
 * __verify_blob_start) = .text + .rodata + .data, with all mutable kernel
 * state confined to .bss) and matches it against a persisted baseline in
 * the file /boot.verify. */

uint32_t verify_compute(void);

/* Returns VERIFY_OK (match), VERIFY_RECORDED (baseline written),
 * or VERIFY_MISMATCH (tamper / wrong image). */
#define VERIFY_OK        0
#define VERIFY_RECORDED  1
#define VERIFY_MISMATCH  -1

int verify_check(void);
int verify_write_baseline(uint32_t hash);
uint32_t verify_read_baseline(void);

/* K.2 — policy-level boot enforcement.
 * Returns 0 when the image matches the persisted baseline, <0
 * (VERIFY_MISMATCH) otherwise. Used by the boot path when
 * /boot.enforce is present; exercised deterministically in the K demo. */
int verify_enforce(void);

#endif
