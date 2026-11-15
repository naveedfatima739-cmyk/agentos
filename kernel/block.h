#ifndef AGENTOS_BLOCK_H
#define AGENTOS_BLOCK_H

#include <stdint.h>

#define BLOCK_SECTOR_SIZE 512u

/* A sector-addressable block device. Every driver fills one of these. */
typedef struct block_device {
    const char *name;
    uint32_t    block_size;
    uint32_t    block_count;
    int         present;
    int       (*read)(uint32_t lba, void *buf);
    int       (*write)(uint32_t lba, const void *buf);
    int       (*flush)(void);
} block_device_t;

/* Probe for a real ATA disk, else fall back to an in-memory disk. */
void block_init(void);

block_device_t *block_primary(void);

int          block_read(uint32_t lba, void *buf);
int          block_write(uint32_t lba, const void *buf);
int          block_flush(void);
uint32_t     block_count(void);
const char  *block_name(void);

#endif
