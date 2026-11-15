#ifndef AGENTOS_UPDATE_H
#define AGENTOS_UPDATE_H

#include <stdint.h>

/* Update service (Milestone I phase 4): stage an update image into the
 * inactive slot, verify it, and atomically switch the active slot. Any
 * failure leaves the previous slot active (no partial update). */

void update_service_init(void);
int  update_stage_image(const void *payload, uint32_t len);
int  update_apply(void);
int  update_rollback(void);
int  update_active(void);

#endif
