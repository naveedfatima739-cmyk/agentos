/* ============================================================
 * AgentOS block layer
 *
 * Provides one primary sector device. Prefers a real ATA disk
 * (persistent across QEMU runs); falls back to a 2 MiB RAM disk
 * so the kernel still boots with no drive attached.
 * ============================================================ */
#include "block.h"
#include "ata.h"

#define RAMDISK_BLOCKS 4096u   /* 2 MiB */

static uint8_t ramdisk[RAMDISK_BLOCKS * BLOCK_SECTOR_SIZE] __attribute__((aligned(16)));
static block_device_t ramdev;
static block_device_t *active;
static int initialized;

static int ram_read(uint32_t lba, void *buf) {
    if (lba >= ramdev.block_count)
        return -1;
    const uint8_t *src = ramdisk + (uint32_t)lba * BLOCK_SECTOR_SIZE;
    uint8_t *dst = (uint8_t *)buf;
    for (uint32_t i = 0; i < BLOCK_SECTOR_SIZE; i++)
        dst[i] = src[i];
    return 0;
}

static int ram_write(uint32_t lba, const void *buf) {
    if (lba >= ramdev.block_count)
        return -1;
    uint8_t *dst = ramdisk + (uint32_t)lba * BLOCK_SECTOR_SIZE;
    const uint8_t *src = (const uint8_t *)buf;
    for (uint32_t i = 0; i < BLOCK_SECTOR_SIZE; i++)
        dst[i] = src[i];
    return 0;
}

static int ram_flush(void) {
    return 0;
}

void block_init(void) {
    if (initialized)
        return;
    initialized = 1;

    if (ata_init() == 0) {
        active = ata_device();
        return;
    }

    ramdev.name        = "ram0";
    ramdev.block_size  = BLOCK_SECTOR_SIZE;
    ramdev.block_count = RAMDISK_BLOCKS;
    ramdev.present     = 1;
    ramdev.read        = ram_read;
    ramdev.write       = ram_write;
    ramdev.flush       = ram_flush;
    active = &ramdev;
}

block_device_t *block_primary(void) {
    return active;
}

int block_read(uint32_t lba, void *buf) {
    if (!active || !active->read)
        return -1;
    return active->read(lba, buf);
}

int block_write(uint32_t lba, const void *buf) {
    if (!active || !active->write)
        return -1;
    return active->write(lba, buf);
}

int block_flush(void) {
    if (!active || !active->flush)
        return -1;
    return active->flush();
}

uint32_t block_count(void) {
    return active ? active->block_count : 0;
}

const char *block_name(void) {
    return active ? active->name : "none";
}
