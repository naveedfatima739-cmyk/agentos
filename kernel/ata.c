/* ============================================================
 * AgentOS ATA PIO driver (primary master, LBA28)
 *
 * Polled PIO keeps the driver small and dependency-free. All
 * accesses are single-sector; the filesystem batches them.
 * ============================================================ */
#include "ata.h"
#include "block.h"
#include "console.h"
#include "io.h"

#define ATA_DATA      0x1F0
#define ATA_ERROR     0x1F1
#define ATA_SECCOUNT  0x1F2
#define ATA_LBA_LO    0x1F3
#define ATA_LBA_MID   0x1F4
#define ATA_LBA_HI    0x1F5
#define ATA_DRIVE     0x1F6
#define ATA_STATUS    0x1F7
#define ATA_COMMAND   0x1F7

#define ATA_SR_BSY    0x80
#define ATA_SR_DRDY   0x40
#define ATA_SR_DF     0x20
#define ATA_SR_DRQ    0x08
#define ATA_SR_ERR    0x01

#define ATA_CMD_READ  0x20
#define ATA_CMD_WRITE 0x30
#define ATA_CMD_FLUSH 0xE7
#define ATA_CMD_IDENT 0xEC

static block_device_t device;
static int detected;

/* 400 ns bus-settle delay: four reads of the status port. */
static void ata_delay400(void) {
    for (int i = 0; i < 4; i++)
        (void)inb(ATA_STATUS);
}

/*
 * Wait until BSY clears. When want_drq is non-zero, also wait for DRQ.
 * Returns 0 on success, -1 on error/timeout.
 */
static int ata_wait(int want_drq) {
    for (uint32_t spin = 0; spin < 5000000u; spin++) {
        uint8_t s = inb(ATA_STATUS);
        if (s & ATA_SR_BSY)
            continue;
        if (s & ATA_SR_ERR)
            return -1;
        if (!want_drq)
            return 0;
        if ((s & ATA_SR_DRQ) && !(s & ATA_SR_DF))
            return 0;
    }
    return -1;
}

static int ata_read(uint32_t lba, void *buf) {
    if (!device.present || lba >= device.block_count)
        return -1;

    if (ata_wait(0) != 0)
        return -1;

    outb(ATA_DRIVE, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    ata_delay400();
    outb(ATA_SECCOUNT, 1);
    outb(ATA_LBA_LO,  (uint8_t)(lba & 0xFF));
    outb(ATA_LBA_MID, (uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_LBA_HI,  (uint8_t)((lba >> 16) & 0xFF));
    outb(ATA_COMMAND, ATA_CMD_READ);

    if (ata_wait(1) != 0)
        return -1;

    uint16_t *words = (uint16_t *)buf;
    for (uint32_t i = 0; i < 256; i++)
        words[i] = inw(ATA_DATA);

    return 0;
}

static int ata_write(uint32_t lba, const void *buf) {
    if (!device.present || lba >= device.block_count)
        return -1;

    if (ata_wait(0) != 0)
        return -1;

    outb(ATA_DRIVE, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    ata_delay400();
    outb(ATA_SECCOUNT, 1);
    outb(ATA_LBA_LO,  (uint8_t)(lba & 0xFF));
    outb(ATA_LBA_MID, (uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_LBA_HI,  (uint8_t)((lba >> 16) & 0xFF));
    outb(ATA_COMMAND, ATA_CMD_WRITE);

    if (ata_wait(1) != 0)
        return -1;

    const uint16_t *words = (const uint16_t *)buf;
    for (uint32_t i = 0; i < 256; i++)
        outw(ATA_DATA, words[i]);

    return 0;
}

static int ata_flush_dev(void) {
    if (!device.present)
        return -1;

    outb(ATA_COMMAND, ATA_CMD_FLUSH);
    return ata_wait(0);
}

int ata_init(void) {
    device.name        = "ata0";
    device.block_size  = BLOCK_SECTOR_SIZE;
    device.block_count = 0;
    device.present     = 0;
    device.read        = ata_read;
    device.write       = ata_write;
    device.flush       = ata_flush_dev;

    /* Select primary master (0xA0), then issue IDENTIFY. */
    outb(ATA_DRIVE, 0xA0);
    ata_delay400();

    outb(ATA_SECCOUNT, 0);
    outb(ATA_LBA_LO, 0);
    outb(ATA_LBA_MID, 0);
    outb(ATA_LBA_HI, 0);
    outb(ATA_COMMAND, ATA_CMD_IDENT);

    uint8_t status = inb(ATA_STATUS);
    if (status == 0)
        return -1;              /* no drive on the bus          */
    if (ata_wait(0) != 0)
        return -1;

    /* Non-zero LBA mid/high means SATA/ATAPI, not plain ATA. */
    if (inb(ATA_LBA_MID) != 0 || inb(ATA_LBA_HI) != 0)
        return -1;

    if (ata_wait(1) != 0)
        return -1;

    uint16_t ident[256];
    for (uint32_t i = 0; i < 256; i++)
        ident[i] = inw(ATA_DATA);

    uint32_t sectors = ((uint32_t)ident[61] << 16) | ident[60];
    if (sectors == 0)
        return -1;

    device.block_count = sectors;
    device.present     = 1;
    detected           = 1;
    return 0;
}

block_device_t *ata_device(void) {
    return detected ? &device : 0;
}
