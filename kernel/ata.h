#ifndef AGENTOS_ATA_H
#define AGENTOS_ATA_H

#include "block.h"

/* Probe the primary-master ATA drive. Returns 0 on success, -1 otherwise. */
int ata_init(void);

/* Block device backed by the detected ATA disk (valid after ata_init). */
block_device_t *ata_device(void);

#endif
