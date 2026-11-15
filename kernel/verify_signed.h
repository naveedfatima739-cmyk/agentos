#ifndef AGENTOS_VERIFY_SIGNED_H
#define AGENTOS_VERIFY_SIGNED_H

#include <stdint.h>

/* Signed-boot verification (Milestone L phase 4). */

/* 0 = signature valid, -2 = blob missing/unsigned, -1 = signature mismatch */
int  verify_signed_image(void);

#endif
