/* ============================================================
 * AgentOS signed-boot verification (Milestone L)
 *
 * Layout of .verify_blob (filled at sign time):
 *   [0..8)    magic  "AGTSIG2\0"  (must match sign_image.py)
 *   [8..264)  RSA modulus n  (64 little-endian u32 words, 256 B)
 *   [264..268) e (uint32 LE, 65537)
 *   [268..524) RSA signature sig (64 little-endian u32 words, 256 B)
 *   [524..4096) zero padding
 *
 * The signature covers the SHA-256 of the memory image
 * [__image_start, __verify_blob_start) — i.e. everything BEFORE this
 * blob. The blob contents themselves are excluded from the signed
 * hash, so they can carry the signature without a cycle.
 * ============================================================ */
#include "verify_signed.h"
#include "rsa.h"
#include "sha256.h"

extern uint8_t __image_start;
extern uint8_t __verify_blob_start[];

#define BLOB_N_OFF    8
#define BLOB_E_OFF    264
#define BLOB_SIG_OFF  268

static uint32_t load_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int verify_signed_image(void) {
    const uint8_t *blob = (const uint8_t *)&__verify_blob_start;

    /* Blob must carry the magic — otherwise image is not signed. */
    static const uint8_t magic[8] = { 'A','G','T','S','I','G','2','\0' };
    for (int i = 0; i < 8; i++) {
        if (blob[i] != magic[i])
            return -2;              /* unsigned image */
    }

    /* SHA-256 over [__image_start, __verify_blob_start). */
    uint8_t hash[SHA256_LEN];
    sha256_ctx_t ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, &__image_start,
                  (uint32_t)((uint32_t)&__verify_blob_start - (uint32_t)&__image_start));
    sha256_final(&ctx, hash);

    uint32_t n[RSA_LIMBS];
    uint32_t sig[RSA_LIMBS];
    const uint8_t *p = blob + BLOB_N_OFF;
    for (int i = 0; i < RSA_LIMBS; i++)
        n[i] = load_le32(p + i * 4);
    p = blob + BLOB_E_OFF;
    uint32_t e = load_le32(p);
    p = blob + BLOB_SIG_OFF;
    for (int i = 0; i < RSA_LIMBS; i++)
        sig[i] = load_le32(p + i * 4);

    return rsa_verify(hash, sig, n, e) ? 0 : -1;
}
