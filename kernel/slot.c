/* ============================================================
 * AgentOS A/B slots (Milestone I phase 3)
 *
 * Two system-image slots live in the data namespace as plain files
 * (/slot-a, /slot-b). The active slot is marked in /boot.slot. An
 * update is staged into the inactive slot, verified by FNV-1a, and the
 * marker is flipped only when verification passes. Any failure leaves
 * the previous slot active (atomic switch / rollback).
 * ============================================================ */
#include "slot.h"
#include "myfs.h"

static uint32_t fnv1a(const void *data, uint32_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < len; i++) {
        h ^= (uint32_t)p[i];
        h *= 16777619u;
    }
    return h;
}

static void k_strcpy_local(char *dst, const char *src) {
    while ((*dst++ = *src++))
        ;
}

static int k_streq_local(const char *a, const char *b) {
    while (*a && *b && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static void hex8(uint32_t v, char *out) {
    static const char *hexd = "0123456789abcdef";
    for (int i = 0; i < 8; i++)
        out[i] = hexd[(v >> ((7 - i) * 4)) & 0xFu];
    out[8] = '\0';
}

static void slot_paths(char which, char *content, char *hash) {
    if (which == SLOT_A) {
        k_strcpy_local(content, "/slot-a");
        k_strcpy_local(hash, "/slot-a.h");
    } else {
        k_strcpy_local(content, "/slot-b");
        k_strcpy_local(hash, "/slot-b.h");
    }
}

static int write_file(const char *path, const void *data, uint32_t len) {
    int fd = fs_open(path);
    if (fd < 0) {
        if (fs_create(path) != 0)
            return -1;
        fd = fs_open(path);
    }
    if (fd < 0)
        return -1;

    fs_seek(fd, 0);
    int w = fs_write(fd, data, len);
    fs_close(fd);
    return w == (int)len ? 0 : -1;
}

static uint32_t read_file(const char *path, void *buf, uint32_t max) {
    int fd = fs_open(path);
    if (fd < 0)
        return 0;

    int n = fs_read(fd, buf, max);
    fs_close(fd);
    return n > 0 ? (uint32_t)n : 0;
}

void slot_init(void) {
    int fd = fs_open("/boot.slot");
    if (fd >= 0) {
        fs_close(fd);
        return;
    }

    /* First use: default to slot A. */
    if (fs_create("/boot.slot") != 0)
        return;
    fd = fs_open("/boot.slot");
    if (fd < 0)
        return;
    fs_write(fd, "a\n", 2);
    fs_close(fd);
}

int slot_active(void) {
    char buf[4];
    buf[0] = '\0';

    int fd = fs_open("/boot.slot");
    if (fd < 0)
        return 0;

    int n = fs_read(fd, buf, sizeof(buf));
    fs_close(fd);

    if (n < 1)
        return 0;
    return buf[0];
}

int slot_stage(const void *data, uint32_t len) {
    int cur = slot_active();
    if (cur != SLOT_A && cur != SLOT_B)
        cur = SLOT_A;

    char content[32], hash[32];
    char which = (cur == SLOT_A) ? SLOT_B : SLOT_A;
    slot_paths(which, content, hash);

    if (write_file(content, data, len) != 0)
        return -1;

    uint32_t h = fnv1a(data, len);
    char hex[12];
    hex8(h, hex);
    hex[8] = '\n';
    hex[9] = '\0';

    if (write_file(hash, hex, 9) != 0)
        return -1;

    return 0;
}

int slot_verify(char which) {
    char content[32], hash[32];
    slot_paths(which, content, hash);

    uint8_t buf[256];
    uint32_t len = read_file(content, buf, sizeof(buf));
    if (len == 0)
        return -1;

    uint32_t h = fnv1a(buf, len);

    char hex[12];
    hex8(h, hex);
    hex[8] = '\n';
    hex[9] = '\0';

    uint8_t exp[16];
    uint32_t elen = read_file(hash, exp, sizeof(exp));
    if (elen == 0)
        return -1;
    exp[elen] = '\0';

    return k_streq_local((char *)exp, hex) ? 0 : -1;
}

int slot_switch(void) {
    int cur = slot_active();
    char which = (cur == SLOT_A) ? SLOT_B : SLOT_A;

    if (slot_verify(which) != 0)
        return -1; /* rollback: current slot stays active */

    if (write_file("/boot.slot", &which, 1) != 0)
        return -1;

    return 0;
}
