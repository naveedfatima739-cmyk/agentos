/* ============================================================
 * AgentOS update service (Milestone I phase 4)
 *
 * Thin end-to-end pipeline over the A/B slots and the image
 * verification primitive:
 *   stage -> verify -> atomic switch (or rollback on any failure)
 * ============================================================ */
#include "update.h"
#include "slot.h"

void update_service_init(void) {
    slot_init();
}

int update_stage_image(const void *payload, uint32_t len) {
    return slot_stage(payload, len);
}

int update_apply(void) {
    /* Verifies the staged slot and flips the marker; fails atomically. */
    return slot_switch();
}

int update_rollback(void) {
    /* Flip back to the previously active slot (verify before switching). */
    return slot_switch();
}

int update_active(void) {
    return slot_active();
}
