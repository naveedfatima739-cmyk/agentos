#ifndef AGENTOS_SLOT_H
#define AGENTOS_SLOT_H

#include <stdint.h>

/* A/B boot slots (Milestone I phase 3): stage an update into the inactive
 * slot, verify it (FNV-1a), then atomically flip the active-slot marker.
 * If verification fails the marker is left untouched (rollback). */

#define SLOT_A 'a'
#define SLOT_B 'b'

void     slot_init(void);          /* ensure marker + slot files exist */
int      slot_active(void);        /* 'a' or 'b' */
int      slot_stage(const void *data, uint32_t len); /* stage into inactive slot */
int      slot_verify(char which);  /* 0 ok, -1 mismatch/unavailable */
int      slot_switch(void);        /* verify inactive, flip marker; else -1 (rollback) */

#endif
