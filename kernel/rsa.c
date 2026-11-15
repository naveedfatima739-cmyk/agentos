/* ============================================================
 * AgentOS RSA-2048 verify — freestanding, 64-limb little-endian.
 *
 * Schoolbook reduction: additions and subtractions guarded by
 * compare-and-subtract, plus a 65-bit carry path for sums that
 * overflow a full 2048-bit limb array. No windowing or Montgomery —
 * simplicity and auditability are the goals; e = 65537 needs only
 * 17 squarings + 1 multiply.
 * ============================================================ */
#include "rsa.h"

static void limb_cpy_64(uint32_t *d, const uint32_t *s) {
    for (int i = 0; i < RSA_LIMBS; i++) d[i] = s[i];
}

static void limb_zero_64(uint32_t *d) {
    for (int i = 0; i < RSA_LIMBS; i++) d[i] = 0;
}

/* r = a + b; returns carry bit (1 if sum exceeded 2^2048). */
static uint32_t limb_add(const uint32_t *a, const uint32_t *b, uint32_t *r) {
    uint64_t carry = 0;
    for (int i = 0; i < RSA_LIMBS; i++) {
        uint64_t t = (uint64_t)a[i] + b[i] + carry;
        r[i]   = (uint32_t)t;
        carry  = t >> 32;
    }
    return (uint32_t)carry;
}

/* r = a - b (requires a >= b). */
static void limb_sub(const uint32_t *a, const uint32_t *b, uint32_t *r) {
    uint64_t borrow = 0;
    for (int i = 0; i < RSA_LIMBS; i++) {
        uint64_t t = (uint64_t)a[i] - b[i] - borrow;
        r[i]    = (uint32_t)t;
        borrow  = (t >> 63) & 1u;
    }
}

/* cmp: > 0 if a > b, < 0 if a < b, 0 if equal. */
static int limb_cmp(const uint32_t *a, const uint32_t *b) {
    for (int i = RSA_LIMBS - 1; i >= 0; i--) {
        if (a[i] > b[i]) return 1;
        if (a[i] < b[i]) return -1;
    }
    return 0;
}

/* r = r + (2^2048 - m)   (i.e. subtract m after an overflowing add).
 * Assumes m != 0. 2^2048 - m equals (~m + 1) mod 2^2048. */
static void add_compl_mod(uint32_t *r, const uint32_t *m) {
    uint32_t two_c[RSA_LIMBS];
    uint32_t c = 1;
    for (int i = 0; i < RSA_LIMBS; i++) {
        uint32_t x = ~m[i] + c;
        uint32_t newc = (c && m[i] == 0xFFFFFFFFu) ? 1u : 0u;
        two_c[i] = x;
        c = newc;
    }
    limb_add(r, two_c, r);
}

/* Reduce a mod m (a may have an out-of-band carry bit set in 'carry'). */
static void reduce_mod(uint32_t *a, uint32_t carry, const uint32_t *m) {
    if (carry) {
        add_compl_mod(a, m);
        /* value is now guaranteed < m */
        return;
    }
    if (limb_cmp(a, m) >= 0)
        limb_sub(a, m, a);
}

/* r = 2a mod m. */
static void double_mod(const uint32_t *a, const uint32_t *m, uint32_t *r) {
    uint32_t carry = limb_add(a, a, r);
    reduce_mod(r, carry, m);
}

/* r = (a + b) mod m  (a,b < m). */
static void add_mod(const uint32_t *a, const uint32_t *b, const uint32_t *m, uint32_t *r) {
    uint32_t carry = limb_add(a, b, r);
    reduce_mod(r, carry, m);
}

/* r = a * b mod m, a,b < m. Schoolbook bit-by-bit. */
static void modmul(const uint32_t *a, const uint32_t *b, const uint32_t *m, uint32_t *r) {
    uint32_t acc[RSA_LIMBS];
    uint32_t cur[RSA_LIMBS];
    limb_zero_64(acc);
    limb_cpy_64(cur, a);

    for (int bit = RSA_LIMBS * 32 - 1; bit >= 0; bit--) {
        double_mod(acc, m, acc);

        int word = bit >> 5;
        if ((b[word] >> (uint32_t)(bit & 31)) & 1u)
            add_mod(acc, cur, m, acc);
    }

    limb_cpy_64(r, acc);
}

/* r = base^exp mod n   (exp fits in 32 bits, e.g. 65537). */
static void modexp_u32(const uint32_t *base, uint32_t exp, const uint32_t *n, uint32_t *r) {
    uint32_t result[RSA_LIMBS];
    uint32_t cur[RSA_LIMBS];
    limb_zero_64(result);
    result[0] = 1;
    limb_cpy_64(cur, base);

    for (int i = 31; i >= 0; i--) {
        modmul(result, result, n, result);

        if ((exp >> (uint32_t)i) & 1u)
            modmul(result, cur, n, result);
    }

    limb_cpy_64(r, result);
}

/* Convert a big-endian 32-byte hash into RSA_LIMBS little-endian limbs.
 * limb[i] holds bits 32*i..32*i+31 of the integer. */
static void hash_to_limbs(uint32_t *limbs, const uint8_t hash[32]) {
    for (int i = 0; i < 8; i++) {
        int off = (7 - i) * 4;        /* limb i reads hash bytes off..off+4 */
        limbs[i] = ((uint32_t)hash[off + 0] << 24) |
                   ((uint32_t)hash[off + 1] << 16) |
                   ((uint32_t)hash[off + 2] << 8)  |
                   ((uint32_t)hash[off + 3]);
    }
}

int rsa_verify(const uint8_t msg_hash[32], const uint32_t sig[RSA_LIMBS],
               const uint32_t n[RSA_LIMBS], uint32_t e) {
    uint32_t m_expected[RSA_LIMBS];
    uint32_t m_computed[RSA_LIMBS];

    hash_to_limbs(m_expected, msg_hash);

    /* m_expected holds only 8 meaningful limbs; pad zeros for the rest. */
    for (int i = 8; i < RSA_LIMBS; i++)
        m_expected[i] = 0;

    modexp_u32(sig, e, n, m_computed);

    return limb_cmp(m_computed, m_expected) == 0;
}
