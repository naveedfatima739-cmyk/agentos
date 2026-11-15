#ifndef AGENTOS_RSA_H
#define AGENTOS_RSA_H

#include <stdint.h>

#define RSA_LIMBS 64   /* 2048-bit, little-endian limbs */

/* RSA-2048 verify: compute sig^e mod n and compare against the SHA-256
 * message hash interpreted as a big-endian bignum. Returns 1 on success. */
int rsa_verify(const uint8_t msg_hash[32], const uint32_t sig[RSA_LIMBS],
               const uint32_t n[RSA_LIMBS], uint32_t e);

#endif
