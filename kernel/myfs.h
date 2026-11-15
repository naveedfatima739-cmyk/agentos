#ifndef AGENTOS_MYFS_H
#define AGENTOS_MYFS_H

#include <stdint.h>

/*
 * MyFS — a small journaled filesystem.
 *
 * Version 2 (v1.5): layout is computed at format time from the block
 * device's capacity and stored in the superblock. On-disk shape:
 *
 *   [0]                    superblock (all layout offsets stored)
 *   [1 .. 64]              journal (header + 60 redo records)
 *   [65 .. ]               inode bitmap     - ceil(inode_count/4096) blocks
 *   [.. .. ]               block bitmap     - ceil(total_blocks/4096) blocks
 *   [.. .. ]               inode table      - inode_count/4 blocks
 *   [.. .. ]               data blocks      - everything else
 *
 * inode_count = clamp(total_blocks / 32, 128, 1024). Default 16 MiB disk
 * (32768 blocks): 1024 inodes, block bitmap 8 blocks, data_start = 330.
 * The 2 MiB RAM-disk fallback still yields the v1 layout exactly
 * (368 blocks of overhead, data_start = 99).
 *
 * Files use 12 direct blocks plus one single-indirect block plus one
 * double-indirect block (16524 blocks / 8,460,288 bytes maximum per file).
 */

#define MYFS_MAX_NAME 28

typedef struct {
    uint32_t ino;
    uint32_t type;    /* 1 = file, 2 = directory */
    uint32_t size;    /* bytes */
    uint32_t blocks;  /* allocated data blocks */
} fs_stat_t;

/* Returns 1 if a fresh volume was formatted, 0 if mounted, <0 on error. */
int fs_init(void);

/* Explicitly wipe and reformat the volume. Returns 0 on success. */
int fs_format(void);

int fs_create(const char *path);
int fs_mkdir(const char *path);
int fs_unlink(const char *path);

int fs_stat(const char *path, fs_stat_t *st);
int fs_readdir(const char *path, uint32_t index,
               char *name, uint32_t name_len, fs_stat_t *st);

int fs_open(const char *path);
int fs_read(int fd, void *buf, uint32_t len);
int fs_write(int fd, const void *buf, uint32_t len);
int fs_seek(int fd, uint32_t offset);
int fs_close(int fd);

uint32_t fs_free_blocks(void);
uint32_t fs_free_inodes(void);
void     fs_commit(void);

/* Read-only consistency audit. Returns problems found (0 == clean). */
int      fs_fsck(void);

/* Print volume geometry (block device, version, sizes, free space). */
void     fs_volume_info(void);

/* Test hook: halt after the journal header is committed, before checkpoint. */
extern int fs_crash_after_commit;

#endif
