/* ============================================================
 * AgentOS image verification (Milestone I phase 2)
 *
 * Computes an FNV-1a hash over the immutable kernel image region
 * ([__image_start, __verify_blob_start) = .text + .rodata + .data;
 * all mutable kernel state lives in .bss or the heap, so this
 * region is byte-identical at every instant of a verified boot).
 * Checked against a persisted baseline in the MyFS file /boot.verify.
 * ============================================================ */
#include "verify.h"
#include "console.h"
#include "myfs.h"

extern uint8_t __image_start;
extern uint8_t __verify_blob_start[];

uint32_t verify_compute(void) {
    const uint8_t *p = &__image_start;
    const uint8_t *end = __verify_blob_start;

    uint32_t h = 2166136261u;
    for (const uint8_t *q = p; q < end; q++) {
        h ^= (uint32_t)*q;
        h *= 16777619u;
    }
    return h;
}

static uint32_t parse_hex(const char *s) {
    uint32_t v = 0;
    while (*s && *s != '\n') {
        char c = *s++;
        uint32_t n;
        if (c >= '0' && c <= '9')       n = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') n = (uint32_t)(c - 'a') + 10u;
        else if (c >= 'A' && c <= 'F') n = (uint32_t)(c - 'A') + 10u;
        else if (c == 'x' || c == 'X') continue;
        else return 0;
        v = (v << 4) | n;
    }
    return v;
}

static void hex8(uint32_t v, char *out) {
    static const char *hexd = "0123456789abcdef";
    for (int i = 0; i < 8; i++)
        out[i] = hexd[(v >> ((7 - i) * 4)) & 0xFu];
    out[8] = '\0';
}

uint32_t verify_read_baseline(void) {
    char buf[16];
    buf[0] = '\0';

    int fd = fs_open("/boot.verify");
    if (fd < 0)
        return 0;

    int n = fs_read(fd, buf, sizeof(buf) - 1);
    fs_close(fd);

    if (n <= 0)
        return 0;
    buf[n] = '\0';
    return parse_hex(buf);
}

int verify_write_baseline(uint32_t hash) {
    char buf[16];
    buf[0] = '0';
    buf[1] = 'x';
    hex8(hash, buf + 2);
    buf[10] = '\n';
    buf[11] = '\0';

    int fd = fs_open("/boot.verify");
    if (fd < 0) {
        if (fs_create("/boot.verify") != 0)
            return -1;
        fd = fs_open("/boot.verify");
    }
    if (fd < 0)
        return -1;

    int w = fs_write(fd, buf, 11);
    fs_close(fd);
    return w == 11 ? 0 : -1;
}

int verify_enforce(void) {
    /* Enforced boot: a missing baseline is a refusal, not an authorization. */
    if (verify_read_baseline() == 0)
        return VERIFY_MISMATCH;

    return verify_check() == VERIFY_OK ? 0 : VERIFY_MISMATCH;
}

int verify_check(void) {
    uint32_t h = verify_compute();
    uint32_t base = verify_read_baseline();

    if (base == 0) {
        /* No baseline yet: record and authorize. */
        if (verify_write_baseline(h) != 0)
            return -2;
        return VERIFY_RECORDED;
    }

    return base == h ? VERIFY_OK : VERIFY_MISMATCH;
}
