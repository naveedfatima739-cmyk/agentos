/* ============================================================
 * MyFS — journaled inode filesystem for AgentOS
 *
 * Write path:
 *   modify cached blocks -> journal_commit()
 *     write redo records -> flush
 *     write journal header (commit point) -> flush
 *     checkpoint records to final blocks -> flush
 *     clear journal header -> flush
 *
 * If power is lost after the header is written, mount() replays
 * the records, so the operation is all-or-nothing.
 * ============================================================ */
#include "myfs.h"
#include "block.h"
#include "console.h"
#include "io.h"

/* ---- on-disk layout ---- */
#define MYFS_MAGIC          0x4D594653u   /* "MYSF" */
#define MYFS_INODE_MAGIC    0x494E4F44u   /* "INOD" */
#define MYFS_JOURNAL_MAGIC  0x4A524E4Cu   /* "JRNL" */
#define MYFS_VERSION        2u

#define MYFS_BLOCK_SIZE     512u
#define MYFS_MIN_BLOCKS     256u          /* smallest sensible volume */

#define MYFS_SUPERBLOCK     0u
#define MYFS_JOURNAL_START  1u
#define MYFS_JOURNAL_BLOCKS 64u
#define MYFS_JOURNAL_DATA   (MYFS_JOURNAL_START + 1u)
#define MYFS_JOURNAL_MAX    60u
#define MYFS_INODE_BITMAP   65u           /* inode bitmap starts here  */
/* Everything after the inode bitmap is computed from capacity:
 *   [inode_bitmap .. +ib)  inode bitmap
 *   [.. .. +bb)            block bitmap
 *   [.. .. +inode_blocks)  inode table
 *   [data_start .. ]       data
 */
#define MYFS_MAX_INODES     1024u
#define MYFS_INODE_MIN      128u

#define MYFS_INODE_SIZE     128u
#define MYFS_INODES_PER_BLK 4u

#define MYFS_ROOT_INO       1u
#define MYFS_TYPE_FREE      0u
#define MYFS_TYPE_FILE      1u
#define MYFS_TYPE_DIR       2u

#define MYFS_DIRECT_BLOCKS  12u
#define MYFS_INDIRECT_COUNT 128u
#define MYFS_DOUBLE_COUNT   (MYFS_INDIRECT_COUNT * MYFS_INDIRECT_COUNT)
#define MYFS_MAX_FILE_BLOCKS (MYFS_DIRECT_BLOCKS + MYFS_INDIRECT_COUNT + MYFS_DOUBLE_COUNT)

/* bits per 512-byte bitmap block */
#define MYFS_BITS_PER_MAPBLK (MYFS_BLOCK_SIZE * 8u)

#define MYFS_MAX_FDS        16
#define MYFS_CACHE_BLOCKS   64

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t block_size;
    uint32_t total_blocks;
    uint32_t inode_count;
    uint32_t inode_bitmap;
    uint32_t block_bitmap;
    uint32_t inode_table;
    uint32_t inode_blocks;
    uint32_t data_start;
    uint32_t journal_start;
    uint32_t journal_blocks;
    uint32_t root_ino;
    uint32_t flags;
} myfs_super_t;

typedef struct {
    uint32_t magic;
    uint32_t type;
    uint32_t size;
    uint32_t blocks[MYFS_DIRECT_BLOCKS];
    uint32_t indirect;
    uint32_t double_indirect;   /* reserved[0] in v1 */
    uint32_t links;
    uint32_t reserved[14];
} myfs_inode_t;

typedef struct {
    uint32_t ino;
    char     name[MYFS_MAX_NAME];
} myfs_dirent_t;

typedef struct {
    uint32_t magic;
    uint32_t sequence;
    uint32_t count;
    uint32_t checksum;
    uint32_t dst[MYFS_JOURNAL_MAX];
} myfs_journal_t;

typedef struct {
    uint32_t block;
    uint32_t stamp;
    uint8_t  valid;
    uint8_t  dirty;
    uint8_t  data[MYFS_BLOCK_SIZE];
} cache_entry_t;

typedef struct {
    int      used;
    uint32_t ino;
    uint32_t offset;
    char     path[48];  /* full path, used for the system-partition check */
} fd_entry_t;

typedef struct {
    uint32_t dst;
    uint8_t *data;
} journal_rec_t;

/* ---- state ---- */
static myfs_super_t  super;
static cache_entry_t cache[MYFS_CACHE_BLOCKS];
static uint32_t      cache_clock;
static fd_entry_t    fds[MYFS_MAX_FDS];
static int           mounted;
static uint32_t      journal_sequence;

int fs_crash_after_commit = 0;

/* ---- forward declarations ---- */
static void     cache_invalidate(void);
static uint8_t *buf_read(uint32_t block);
static uint8_t *buf_write(uint32_t block);
static void     fs_commit_locked(void);
static int      inode_read(uint32_t ino, myfs_inode_t *out);
static int      inode_store(uint32_t ino, const myfs_inode_t *in);
static uint32_t inode_map(myfs_inode_t *in, uint32_t index, int create);
static uint32_t alloc_block(void);
static void     free_block(uint32_t block);
static uint32_t alloc_inode(void);
static void     free_inode(uint32_t ino);
static int      dir_lookup(uint32_t dir_ino, const char *name, uint32_t *out);
static int      dir_add(uint32_t parent, const char *name, uint32_t child);
static int      dir_remove(uint32_t parent, const char *name);
static int      dir_is_empty(uint32_t dir_ino);
static int      resolve(const char *path, uint32_t *out_ino);
static int      resolve_parent(const char *path, uint32_t *parent, char *leaf);

/* ============================================================
 * Small freestanding helpers
 * ============================================================ */
static void k_memzero(void *dst, uint32_t n) {
    uint8_t *p = (uint8_t *)dst;
    while (n--)
        *p++ = 0;
}

static void k_memcopy(void *dst, const void *src, uint32_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--)
        *d++ = *s++;
}

static uint32_t k_strlen(const char *s) {
    uint32_t n = 0;
    while (s[n])
        n++;
    return n;
}

static int k_streq(const char *a, const char *b) {
    while (*a && *b && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* The read-only system namespace: paths beginning with "/system/". */
static int is_system_path(const char *path) {
    static const char prefix[] = "/system/";
    if (!path)
        return 0;
    for (uint32_t i = 0; i < sizeof(prefix) - 1; i++) {
        if (path[i] != prefix[i])
            return 0;
    }
    return 1;
}

static void path_copy(char *dst, const char *src) {
    uint32_t i = 0;
    while (src[i] && i + 1 < 48) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static uint32_t rotl32(uint32_t x, uint32_t n) {
    return (x << n) | (x >> (32 - n));
}

static int bit_test(const uint8_t *map, uint32_t bit) {
    return (map[bit >> 3] >> (bit & 7)) & 1;
}

static void bit_set(uint8_t *map, uint32_t bit) {
    map[bit >> 3] |= (uint8_t)(1u << (bit & 7));
}

static void bit_clear(uint8_t *map, uint32_t bit) {
    map[bit >> 3] &= (uint8_t)~(1u << (bit & 7));
}

/* ============================================================
 * Locking: filesystem calls are non-reentrant. Disabling IRQs
 * also prevents preemption in the middle of a transaction.
 * ============================================================ */
static int      fs_lock_depth;
static uint32_t fs_lock_flags;

static void fs_lock(void) {
    if (fs_lock_depth++ == 0)
        fs_lock_flags = irq_save();
}

static void fs_unlock(void) {
    if (--fs_lock_depth == 0)
        irq_restore(fs_lock_flags);
}

/* ============================================================
 * Block cache
 * ============================================================ */
static void cache_invalidate(void) {
    for (uint32_t i = 0; i < MYFS_CACHE_BLOCKS; i++) {
        cache[i].valid = 0;
        cache[i].dirty = 0;
        cache[i].block = 0;
        cache[i].stamp = 0;
    }
    cache_clock = 0;
}

static cache_entry_t *cache_get(uint32_t block) {
    for (uint32_t i = 0; i < MYFS_CACHE_BLOCKS; i++)
        if (cache[i].valid && cache[i].block == block)
            return &cache[i];

    for (int attempt = 0; attempt < 2; attempt++) {
        cache_entry_t *victim = 0;

        for (uint32_t i = 0; i < MYFS_CACHE_BLOCKS; i++) {
            if (!cache[i].valid) {
                victim = &cache[i];
                break;
            }
        }

        if (!victim) {
            for (uint32_t i = 0; i < MYFS_CACHE_BLOCKS; i++) {
                if (cache[i].dirty)
                    continue;
                if (!victim || cache[i].stamp < victim->stamp)
                    victim = &cache[i];
            }
        }

        if (!victim) {
            /* Every entry is dirty: checkpoint, then retry. */
            fs_commit_locked();
            continue;
        }

        if (block_read(block, victim->data) != 0)
            return 0;

        victim->block = block;
        victim->valid = 1;
        victim->dirty = 0;
        victim->stamp = ++cache_clock;
        return victim;
    }

    return 0;
}

static uint8_t *buf_read(uint32_t block) {
    cache_entry_t *e = cache_get(block);
    if (!e)
        return 0;
    e->stamp = ++cache_clock;
    return e->data;
}

static uint8_t *buf_write(uint32_t block) {
    cache_entry_t *e = cache_get(block);
    if (!e)
        return 0;
    e->dirty = 1;
    e->stamp = ++cache_clock;
    return e->data;
}

/* ============================================================
 * Journal
 * ============================================================ */
static uint32_t checksum_add(uint32_t sum, uint32_t dst, const uint8_t *data) {
    sum = rotl32(sum, 5) ^ dst;
    for (uint32_t i = 0; i < MYFS_BLOCK_SIZE; i++)
        sum = rotl32(sum, 5) ^ data[i];
    return sum;
}

static int journal_commit(journal_rec_t *rec, uint32_t count) {
    uint8_t header[MYFS_BLOCK_SIZE];

    if (count == 0 || count > MYFS_JOURNAL_MAX)
        return -1;

    /* 1. redo records */
    for (uint32_t i = 0; i < count; i++) {
        if (block_write(MYFS_JOURNAL_DATA + i, rec[i].data) != 0)
            return -1;
    }
    if (block_flush() != 0)
        return -1;

    /* 2. commit point */
    k_memzero(header, sizeof(header));
    myfs_journal_t *j = (myfs_journal_t *)header;
    j->magic    = MYFS_JOURNAL_MAGIC;
    j->sequence = ++journal_sequence;
    j->count    = count;

    uint32_t sum = 0x9E3779B9u;
    for (uint32_t i = 0; i < count; i++) {
        j->dst[i] = rec[i].dst;
        sum = checksum_add(sum, rec[i].dst, rec[i].data);
    }
    j->checksum = sum;

    if (block_write(MYFS_JOURNAL_START, header) != 0 || block_flush() != 0)
        return -1;

    if (fs_crash_after_commit) {
        console_write("[fs] SIMULATED CRASH: journal committed, checkpoint skipped\n");
        __asm__ volatile("cli");
        for (;;)
            __asm__ volatile("hlt");
    }

    /* 3. checkpoint */
    for (uint32_t i = 0; i < count; i++) {
        if (block_write(rec[i].dst, rec[i].data) != 0)
            return -1;
    }
    if (block_flush() != 0)
        return -1;

    /* 4. clear commit record */
    k_memzero(header, sizeof(header));
    if (block_write(MYFS_JOURNAL_START, header) != 0)
        return -1;
    return block_flush();
}

static void journal_replay(void) {
    uint8_t header[MYFS_BLOCK_SIZE];

    if (block_read(MYFS_JOURNAL_START, header) != 0)
        return;

    myfs_journal_t *j = (myfs_journal_t *)header;
    if (j->magic != MYFS_JOURNAL_MAGIC)
        return;

    if (j->count == 0 || j->count > MYFS_JOURNAL_MAX) {
        k_memzero(header, sizeof(header));
        block_write(MYFS_JOURNAL_START, header);
        block_flush();
        return;
    }

    uint8_t tmp[MYFS_BLOCK_SIZE];
    uint32_t sum = 0x9E3779B9u;

    for (uint32_t i = 0; i < j->count; i++) {
        if (block_read(MYFS_JOURNAL_DATA + i, tmp) != 0)
            return;
        sum = checksum_add(sum, j->dst[i], tmp);
    }

    if (sum != j->checksum) {
        console_write("[fs] journal checksum mismatch - transaction discarded\n");
    } else {
        for (uint32_t i = 0; i < j->count; i++) {
            if (block_read(MYFS_JOURNAL_DATA + i, tmp) != 0)
                return;
            if (block_write(j->dst[i], tmp) != 0)
                return;
        }
        if (block_flush() != 0)
            return;
        console_write("[fs] journal replay: ");
        console_write_dec(j->count);
        console_write(" block(s) recovered\n");
    }

    k_memzero(header, sizeof(header));
    block_write(MYFS_JOURNAL_START, header);
    block_flush();
}

static void fs_commit_locked(void) {
    if (!mounted)
        return;

    for (;;) {
        journal_rec_t rec[MYFS_JOURNAL_MAX];
        cache_entry_t *ents[MYFS_JOURNAL_MAX];
        uint32_t n = 0;

        for (uint32_t i = 0; i < MYFS_CACHE_BLOCKS && n < MYFS_JOURNAL_MAX; i++) {
            if (cache[i].valid && cache[i].dirty) {
                rec[n].dst  = cache[i].block;
                rec[n].data = cache[i].data;
                ents[n]     = &cache[i];
                n++;
            }
        }

        if (n == 0)
            return;

        if (journal_commit(rec, n) != 0) {
            console_write("[fs] ERROR: journal commit failed\n");
            return;
        }

        for (uint32_t i = 0; i < n; i++)
            ents[i]->dirty = 0;
    }
}

/* ============================================================
 * Dynamic v2 layout helpers
 * ============================================================ */
static uint32_t inode_bitmap_blocks(void) {
    return (super.inode_count + MYFS_BITS_PER_MAPBLK - 1) / MYFS_BITS_PER_MAPBLK;
}

static uint32_t block_bitmap_blocks(void) {
    return (super.total_blocks + MYFS_BITS_PER_MAPBLK - 1) / MYFS_BITS_PER_MAPBLK;
}

/* ============================================================
 * Bitmaps and inode table
 * ============================================================ */
static uint32_t alloc_block(void) {
    uint32_t bb    = block_bitmap_blocks();
    uint32_t first = super.data_start;

    for (uint32_t off = 0; off < bb; off++) {
        uint8_t *map = buf_read(super.block_bitmap + off);
        if (!map)
            return 0;

        uint32_t base = off * MYFS_BITS_PER_MAPBLK;

        for (uint32_t i = 0; i < MYFS_BLOCK_SIZE; i++) {
            uint8_t byte = map[i];
            if (byte == 0xFF)
                continue;

            for (uint32_t bit = 0; bit < 8; bit++) {
                uint32_t local = i * 8 + bit;
                uint32_t g     = base + local;

                if (g < first || g >= super.total_blocks)
                    continue;

                if (!(byte & (1u << bit))) {
                    map = buf_write(super.block_bitmap + off);
                    if (!map)
                        return 0;
                    bit_set(map, local);
                    return g;
                }
            }
        }
    }
    return 0;
}

static void free_block(uint32_t block) {
    if (block < super.data_start || block >= super.total_blocks)
        return;
    uint32_t off = block / MYFS_BITS_PER_MAPBLK;
    uint32_t local = block % MYFS_BITS_PER_MAPBLK;
    uint8_t *map = buf_write(super.block_bitmap + off);
    if (map)
        bit_clear(map, local);
}

static uint32_t alloc_inode(void) {
    uint32_t ib = inode_bitmap_blocks();

    for (uint32_t off = 0; off < ib; off++) {
        uint8_t *map = buf_read(super.inode_bitmap + off);
        if (!map)
            return 0;

        uint32_t base = off * MYFS_BITS_PER_MAPBLK;

        for (uint32_t i = 0; i < MYFS_BLOCK_SIZE; i++) {
            uint8_t byte = map[i];
            if (byte == 0xFF)
                continue;

            for (uint32_t bit = 0; bit < 8; bit++) {
                uint32_t local = i * 8 + bit;
                uint32_t g     = base + local;

                if (g >= super.inode_count)
                    return 0;

                if (!(byte & (1u << bit))) {
                    uint32_t ino = g + 1;

                    myfs_inode_t zero;
                    k_memzero(&zero, sizeof(zero));
                    if (inode_store(ino, &zero) != 0)
                        return 0;

                    map = buf_write(super.inode_bitmap + off);
                    if (!map)
                        return 0;
                    bit_set(map, local);
                    return ino;
                }
            }
        }
    }
    return 0;
}

static void free_inode(uint32_t ino) {
    if (ino < 1 || ino > super.inode_count)
        return;

    myfs_inode_t zero;
    k_memzero(&zero, sizeof(zero));
    inode_store(ino, &zero);

    uint32_t bit = ino - 1;
    uint8_t *map = buf_write(super.inode_bitmap + bit / MYFS_BITS_PER_MAPBLK);
    if (map)
        bit_clear(map, bit % MYFS_BITS_PER_MAPBLK);
}

static int inode_read(uint32_t ino, myfs_inode_t *out) {
    if (ino < 1 || ino > super.inode_count)
        return -1;

    uint32_t block = super.inode_table + (ino - 1) / MYFS_INODES_PER_BLK;
    uint32_t off   = ((ino - 1) % MYFS_INODES_PER_BLK) * MYFS_INODE_SIZE;

    uint8_t *data = buf_read(block);
    if (!data)
        return -1;

    k_memcopy(out, data + off, MYFS_INODE_SIZE);
    return out->magic == MYFS_INODE_MAGIC ? 0 : -1;
}

static int inode_store(uint32_t ino, const myfs_inode_t *in) {
    if (ino < 1 || ino > super.inode_count)
        return -1;

    uint32_t block = super.inode_table + (ino - 1) / MYFS_INODES_PER_BLK;
    uint32_t off   = ((ino - 1) % MYFS_INODES_PER_BLK) * MYFS_INODE_SIZE;

    uint8_t *data = buf_write(block);
    if (!data)
        return -1;

    k_memcopy(data + off, in, MYFS_INODE_SIZE);
    return 0;
}

/* Allocate a block and zero it (data blocks, indirect maps). */
static uint32_t alloc_zeroed_block(void) {
    uint32_t b = alloc_block();
    if (!b)
        return 0;
    uint8_t *p = buf_write(b);
    if (!p)
        return 0;
    k_memzero(p, MYFS_BLOCK_SIZE);
    return b;
}

/*
 * Map a logical file block to a physical block. With create=1,
 * allocates data and indirect blocks on demand.
 * Index tiers: direct (0..11) | single-indirect (12..139) |
 *              double-indirect (140..16523).
 */
static uint32_t inode_map(myfs_inode_t *in, uint32_t index, int create) {
    if (index < MYFS_DIRECT_BLOCKS) {
        if (in->blocks[index] == 0 && create) {
            uint32_t b = alloc_zeroed_block();
            if (!b)
                return 0;
            in->blocks[index] = b;
        }
        return in->blocks[index];
    }

    uint32_t idx = index - MYFS_DIRECT_BLOCKS;

    if (idx < MYFS_INDIRECT_COUNT) {
        if (in->indirect == 0) {
            if (!create)
                return 0;
            uint32_t b = alloc_zeroed_block();
            if (!b)
                return 0;
            in->indirect = b;
        }

        uint32_t *ind = (uint32_t *)buf_read(in->indirect);
        if (!ind)
            return 0;

        if (ind[idx] == 0) {
            if (!create)
                return 0;
            uint32_t b = alloc_zeroed_block();
            if (!b)
                return 0;

            /* alloc may have evicted the indirect entry */
            ind = (uint32_t *)buf_write(in->indirect);
            if (!ind)
                return 0;
            ind[idx] = b;
        }

        return ind[idx];
    }

    idx -= MYFS_INDIRECT_COUNT;
    if (idx >= MYFS_DOUBLE_COUNT)
        return 0;

    uint32_t sub = idx / MYFS_INDIRECT_COUNT;
    uint32_t off = idx % MYFS_INDIRECT_COUNT;

    if (in->double_indirect == 0) {
        if (!create)
            return 0;
        uint32_t b = alloc_zeroed_block();
        if (!b)
            return 0;
        in->double_indirect = b;
    }

    uint32_t *lvl1 = (uint32_t *)buf_read(in->double_indirect);
    if (!lvl1)
        return 0;

    if (lvl1[sub] == 0) {
        if (!create)
            return 0;
        uint32_t b = alloc_zeroed_block();
        if (!b)
            return 0;

        /* alloc may have evicted the level-1 map entry */
        lvl1 = (uint32_t *)buf_write(in->double_indirect);
        if (!lvl1)
            return 0;
        lvl1[sub] = b;
    }

    uint32_t lvl1_block = lvl1[sub];

    uint32_t *lvl2 = (uint32_t *)buf_read(lvl1_block);
    if (!lvl2)
        return 0;

    if (lvl2[off] == 0) {
        if (!create)
            return 0;
        uint32_t b = alloc_zeroed_block();
        if (!b)
            return 0;

        /* alloc may have evicted the level-2 map entry */
        lvl2 = (uint32_t *)buf_write(lvl1_block);
        if (!lvl2)
            return 0;
        lvl2[off] = b;
    }

    return lvl2[off];
}

/* ============================================================
 * Directories
 * ============================================================ */
static int dir_lookup(uint32_t dir_ino, const char *name, uint32_t *out) {
    myfs_inode_t in;
    if (inode_read(dir_ino, &in) != 0 || in.type != MYFS_TYPE_DIR)
        return -1;

    uint32_t nblocks = (in.size + MYFS_BLOCK_SIZE - 1) / MYFS_BLOCK_SIZE;

    for (uint32_t i = 0; i < nblocks; i++) {
        uint32_t blk = inode_map(&in, i, 0);
        if (!blk)
            continue;

        myfs_dirent_t *d = (myfs_dirent_t *)buf_read(blk);
        if (!d)
            continue;

        for (uint32_t j = 0; j < MYFS_BLOCK_SIZE / sizeof(myfs_dirent_t); j++) {
            if (d[j].ino && k_streq(d[j].name, name)) {
                *out = d[j].ino;
                return 0;
            }
        }
    }
    return -1;
}

static int dir_add(uint32_t parent, const char *name, uint32_t child) {
    myfs_inode_t in;
    if (inode_read(parent, &in) != 0 || in.type != MYFS_TYPE_DIR)
        return -1;

    uint32_t nblocks = (in.size + MYFS_BLOCK_SIZE - 1) / MYFS_BLOCK_SIZE;
    uint32_t per_block = MYFS_BLOCK_SIZE / sizeof(myfs_dirent_t);

    for (uint32_t i = 0; i < nblocks; i++) {
        uint32_t blk = inode_map(&in, i, 0);
        if (!blk)
            continue;

        myfs_dirent_t *d = (myfs_dirent_t *)buf_write(blk);
        if (!d)
            return -1;

        for (uint32_t j = 0; j < per_block; j++) {
            if (d[j].ino == 0) {
                d[j].ino = child;
                k_memzero(d[j].name, MYFS_MAX_NAME);
                uint32_t n = k_strlen(name);
                if (n >= MYFS_MAX_NAME)
                    n = MYFS_MAX_NAME - 1;
                k_memcopy(d[j].name, name, n);
                return inode_store(parent, &in);
            }
        }
    }

    /* Directory is full: extend it by one block. */
    uint32_t idx = nblocks;
    uint32_t blk = inode_map(&in, idx, 1);
    if (!blk)
        return -1;

    myfs_dirent_t *d = (myfs_dirent_t *)buf_write(blk);
    if (!d)
        return -1;
    k_memzero(d, MYFS_BLOCK_SIZE);
    d[0].ino = child;
    k_memzero(d[0].name, MYFS_MAX_NAME);
    uint32_t n = k_strlen(name);
    if (n >= MYFS_MAX_NAME)
        n = MYFS_MAX_NAME - 1;
    k_memcopy(d[0].name, name, n);

    in.size += MYFS_BLOCK_SIZE;
    return inode_store(parent, &in);
}

static int dir_remove(uint32_t parent, const char *name) {
    myfs_inode_t in;
    if (inode_read(parent, &in) != 0 || in.type != MYFS_TYPE_DIR)
        return -1;

    uint32_t nblocks = (in.size + MYFS_BLOCK_SIZE - 1) / MYFS_BLOCK_SIZE;
    uint32_t per_block = MYFS_BLOCK_SIZE / sizeof(myfs_dirent_t);

    for (uint32_t i = 0; i < nblocks; i++) {
        uint32_t blk = inode_map(&in, i, 0);
        if (!blk)
            continue;

        myfs_dirent_t *d = (myfs_dirent_t *)buf_write(blk);
        if (!d)
            return -1;

        for (uint32_t j = 0; j < per_block; j++) {
            if (d[j].ino && k_streq(d[j].name, name)) {
                d[j].ino = 0;
                k_memzero(d[j].name, MYFS_MAX_NAME);
                return 0;
            }
        }
    }
    return -1;
}

static int dir_is_empty(uint32_t dir_ino) {
    myfs_inode_t in;
    if (inode_read(dir_ino, &in) != 0 || in.type != MYFS_TYPE_DIR)
        return 0;

    uint32_t nblocks = (in.size + MYFS_BLOCK_SIZE - 1) / MYFS_BLOCK_SIZE;
    uint32_t per_block = MYFS_BLOCK_SIZE / sizeof(myfs_dirent_t);

    for (uint32_t i = 0; i < nblocks; i++) {
        uint32_t blk = inode_map(&in, i, 0);
        if (!blk)
            continue;
        myfs_dirent_t *d = (myfs_dirent_t *)buf_read(blk);
        if (!d)
            continue;
        for (uint32_t j = 0; j < per_block; j++)
            if (d[j].ino)
                return 0;
    }
    return 1;
}

/* ============================================================
 * Paths
 * ============================================================ */
static int resolve(const char *path, uint32_t *out_ino) {
    if (!path || path[0] != '/')
        return -1;

    uint32_t cur = MYFS_ROOT_INO;
    const char *p = path;
    while (*p == '/')
        p++;
    if (!*p) {
        *out_ino = MYFS_ROOT_INO;
        return 0;
    }

    while (*p) {
        char comp[MYFS_MAX_NAME];
        uint32_t n = 0;

        while (*p && *p != '/') {
            if (n >= MYFS_MAX_NAME - 1)
                return -1;
            comp[n++] = *p++;
        }
        comp[n] = '\0';
        while (*p == '/')
            p++;

        uint32_t child;
        if (dir_lookup(cur, comp, &child) != 0)
            return -1;
        cur = child;
    }

    *out_ino = cur;
    return 0;
}

static int resolve_parent(const char *path, uint32_t *parent, char *leaf) {
    if (!path || path[0] != '/')
        return -1;

    uint32_t cur = MYFS_ROOT_INO;
    const char *p = path;
    while (*p == '/')
        p++;
    if (!*p)
        return -1;

    for (;;) {
        char comp[MYFS_MAX_NAME];
        uint32_t n = 0;

        while (*p && *p != '/') {
            if (n >= MYFS_MAX_NAME - 1)
                return -1;
            comp[n++] = *p++;
        }
        comp[n] = '\0';
        while (*p == '/')
            p++;

        if (!*p) {
            k_memcopy(leaf, comp, n + 1);
            *parent = cur;
            return 0;
        }

        uint32_t child;
        if (dir_lookup(cur, comp, &child) != 0)
            return -1;

        myfs_inode_t in;
        if (inode_read(child, &in) != 0 || in.type != MYFS_TYPE_DIR)
            return -1;
        cur = child;
    }
}

/* ============================================================
 * Inode block freeing
 * ============================================================ */
static void inode_free_blocks(uint32_t ino) {
    myfs_inode_t in;
    if (inode_read(ino, &in) != 0)
        return;

    uint32_t nblocks = (in.size + MYFS_BLOCK_SIZE - 1) / MYFS_BLOCK_SIZE;

    for (uint32_t i = 0; i < nblocks && i < MYFS_DIRECT_BLOCKS; i++)
        if (in.blocks[i])
            free_block(in.blocks[i]);

    if (in.indirect) {
        uint32_t entries[MYFS_INDIRECT_COUNT];
        uint8_t *ind = buf_read(in.indirect);
        if (ind) {
            k_memcopy(entries, ind, sizeof(entries));
            for (uint32_t i = 0; i < MYFS_INDIRECT_COUNT; i++)
                if (entries[i])
                    free_block(entries[i]);
        }
        free_block(in.indirect);
    }

    if (in.double_indirect) {
        uint32_t lvl1[MYFS_INDIRECT_COUNT];
        uint8_t *l1 = buf_read(in.double_indirect);
        if (l1) {
            k_memcopy(lvl1, l1, sizeof(lvl1));
            for (uint32_t s = 0; s < MYFS_INDIRECT_COUNT; s++) {
                if (!lvl1[s])
                    continue;
                uint32_t lvl2[MYFS_INDIRECT_COUNT];
                uint8_t *l2 = buf_read(lvl1[s]);
                if (l2) {
                    k_memcopy(lvl2, l2, sizeof(lvl2));
                    for (uint32_t i = 0; i < MYFS_INDIRECT_COUNT; i++)
                        if (lvl2[i])
                            free_block(lvl2[i]);
                }
                free_block(lvl1[s]);
            }
        }
        free_block(in.double_indirect);
    }
}

/* ============================================================
 * Format / mount
 * ============================================================ */
static int fs_format_raw(void) {
    uint8_t zero[MYFS_BLOCK_SIZE];
    k_memzero(zero, sizeof(zero));

    uint32_t total = block_count();
    if (total < MYFS_MIN_BLOCKS)
        return -1;

    uint32_t inodes = total / 32;
    if (inodes < MYFS_INODE_MIN)
        inodes = MYFS_INODE_MIN;
    if (inodes > MYFS_MAX_INODES)
        inodes = MYFS_MAX_INODES;

    uint32_t ib            = (inodes + MYFS_BITS_PER_MAPBLK - 1) / MYFS_BITS_PER_MAPBLK;
    uint32_t bb            = (total + MYFS_BITS_PER_MAPBLK - 1) / MYFS_BITS_PER_MAPBLK;
    uint32_t inode_bitmap  = MYFS_INODE_BITMAP;
    uint32_t block_bitmap  = inode_bitmap + ib;
    uint32_t inode_table   = block_bitmap + bb;
    uint32_t inode_blocks  = inodes / MYFS_INODES_PER_BLK;
    uint32_t data_start    = inode_table + inode_blocks;

    if (data_start >= total)
        return -1;

    k_memzero(&super, sizeof(super));
    super.magic          = MYFS_MAGIC;
    super.version        = MYFS_VERSION;
    super.block_size     = MYFS_BLOCK_SIZE;
    super.total_blocks   = total;
    super.inode_count    = inodes;
    super.inode_bitmap   = inode_bitmap;
    super.block_bitmap   = block_bitmap;
    super.inode_table    = inode_table;
    super.inode_blocks   = inode_blocks;
    super.data_start     = data_start;
    super.journal_start  = MYFS_JOURNAL_START;
    super.journal_blocks = MYFS_JOURNAL_BLOCKS;
    super.root_ino       = MYFS_ROOT_INO;
    super.flags          = 0;

    if (block_write(MYFS_JOURNAL_START, zero) != 0)
        return -1;

    /* inode bitmap: root inode used */
    for (uint32_t off = 0; off < ib; off++) {
        uint8_t bmap[MYFS_BLOCK_SIZE];
        k_memzero(bmap, sizeof(bmap));
        if (off == 0)
            bit_set(bmap, MYFS_ROOT_INO - 1);
        if (block_write(inode_bitmap + off, bmap) != 0)
            return -1;
    }

    /* block bitmap: everything through the root directory's block is reserved
     * (direct block I/O — the cache is not flushed until after mount) */
    for (uint32_t off = 0; off < bb; off++) {
        uint8_t bmap[MYFS_BLOCK_SIZE];
        uint32_t base = off * MYFS_BITS_PER_MAPBLK;
        k_memzero(bmap, sizeof(bmap));

        for (uint32_t bit = 0; bit < MYFS_BITS_PER_MAPBLK; bit++) {
            uint32_t g = base + bit;
            if (g > data_start)
                break;
            bit_set(bmap, bit);
        }
        if (block_write(block_bitmap + off, bmap) != 0)
            return -1;
    }

    for (uint32_t i = 0; i < super.inode_blocks; i++)
        if (block_write(super.inode_table + i, zero) != 0)
            return -1;

    uint8_t root_block[MYFS_BLOCK_SIZE];
    k_memzero(root_block, sizeof(root_block));
    myfs_inode_t *root = (myfs_inode_t *)root_block;
    root->magic        = MYFS_INODE_MAGIC;
    root->type         = MYFS_TYPE_DIR;
    root->size         = MYFS_BLOCK_SIZE;
    root->blocks[0]    = super.data_start;
    root->links        = 2;
    if (block_write(super.inode_table, root_block) != 0)
        return -1;

    if (block_write(super.data_start, zero) != 0)
        return -1;

    uint8_t sb[MYFS_BLOCK_SIZE];
    k_memzero(sb, sizeof(sb));
    k_memcopy(sb, &super, sizeof(super));
    if (block_write(MYFS_SUPERBLOCK, sb) != 0)
        return -1;

    return block_flush();
}

/* Validate a superblock's stored layout before trusting it. */
static int fs_layout_valid(const myfs_super_t *sb) {
    if (sb->magic != MYFS_MAGIC ||
        sb->version != MYFS_VERSION ||
        sb->block_size != MYFS_BLOCK_SIZE ||
        sb->total_blocks < MYFS_MIN_BLOCKS ||
        sb->total_blocks > block_count() ||
        sb->inode_count < MYFS_INODE_MIN ||
        sb->inode_count > MYFS_MAX_INODES)
        return 0;

    uint32_t ib = (sb->inode_count + MYFS_BITS_PER_MAPBLK - 1) / MYFS_BITS_PER_MAPBLK;
    uint32_t bb = (sb->total_blocks + MYFS_BITS_PER_MAPBLK - 1) / MYFS_BITS_PER_MAPBLK;

    if (sb->inode_bitmap != MYFS_INODE_BITMAP)
        return 0;
    if (sb->block_bitmap != sb->inode_bitmap + ib)
        return 0;
    if (sb->inode_table != sb->block_bitmap + bb)
        return 0;
    if (sb->inode_blocks != sb->inode_count / MYFS_INODES_PER_BLK)
        return 0;
    if (sb->data_start != sb->inode_table + sb->inode_blocks)
        return 0;
    if (sb->data_start >= sb->total_blocks)
        return 0;

    return 1;
}

int fs_format(void) {
    fs_lock();
    block_init();

    int rc = -1;
    if (block_count() >= MYFS_MIN_BLOCKS) {
        if (fs_format_raw() == 0) {
            cache_invalidate();
            mounted = 1;
            journal_sequence = 0;
            for (uint32_t i = 0; i < MYFS_MAX_FDS; i++)
                fds[i].used = 0;
            rc = 0;
        }
    }

    fs_unlock();
    return rc;
}

int fs_init(void) {
    fs_lock();
    block_init();

    if (block_count() < MYFS_MIN_BLOCKS) {
        fs_unlock();
        return -1;
    }

    uint8_t raw[MYFS_BLOCK_SIZE];
    if (block_read(MYFS_SUPERBLOCK, raw) != 0) {
        fs_unlock();
        return -2;
    }

    myfs_super_t sb;
    k_memcopy(&sb, raw, sizeof(sb));

    if (!fs_layout_valid(&sb)) {
        int rc = fs_format_raw();
        if (rc != 0) {
            fs_unlock();
            return -3;
        }
        cache_invalidate();
        journal_sequence = 0;
        mounted = 1;
        fs_unlock();
        return 1;
    }

    k_memcopy(&super, &sb, sizeof(super));
    journal_replay();

    cache_invalidate();
    for (uint32_t i = 0; i < MYFS_MAX_FDS; i++)
        fds[i].used = 0;
    mounted = 1;

    fs_unlock();
    return 0;
}

/* ============================================================
 * Public namespace operations (locked wrappers)
 * ============================================================ */
static int do_create(const char *path, uint32_t type) {
    uint32_t parent;
    char leaf[MYFS_MAX_NAME];

    if (resolve_parent(path, &parent, leaf) != 0)
        return -1;

    uint32_t existing;
    if (dir_lookup(parent, leaf, &existing) == 0)
        return -1;

    uint32_t ino = alloc_inode();
    if (!ino)
        return -1;

    myfs_inode_t in;
    k_memzero(&in, sizeof(in));
    in.magic = MYFS_INODE_MAGIC;
    in.type  = type;
    in.size  = 0;
    in.links = 1;

    if (inode_store(ino, &in) != 0 || dir_add(parent, leaf, ino) != 0) {
        free_inode(ino);
        fs_commit_locked();
        return -1;
    }

    fs_commit_locked();
    return 0;
}

int fs_create(const char *path) {
    fs_lock();
    int rc = (mounted && !is_system_path(path)) ? do_create(path, MYFS_TYPE_FILE) : -1;
    fs_unlock();
    return rc;
}

int fs_mkdir(const char *path) {
    fs_lock();
    int rc = (mounted && !is_system_path(path)) ? do_create(path, MYFS_TYPE_DIR) : -1;
    fs_unlock();
    return rc;
}

int fs_unlink(const char *path) {
    fs_lock();

    int rc = -1;
    uint32_t ino;

    if (!mounted)
        goto out;

    if (is_system_path(path))
        goto out;

    if (resolve(path, &ino) != 0 || ino == MYFS_ROOT_INO)
        goto out;

    myfs_inode_t in;
    if (inode_read(ino, &in) != 0)
        goto out;

    if (in.type == MYFS_TYPE_DIR && !dir_is_empty(ino))
        goto out;

    uint32_t parent;
    char leaf[MYFS_MAX_NAME];
    if (resolve_parent(path, &parent, leaf) != 0)
        goto out;

    if (dir_remove(parent, leaf) != 0)
        goto out;

    inode_free_blocks(ino);
    free_inode(ino);
    fs_commit_locked();
    rc = 0;

out:
    fs_unlock();
    return rc;
}

static void fill_stat(uint32_t ino, const myfs_inode_t *in, fs_stat_t *st) {
    st->ino    = ino;
    st->type   = in->type;
    st->size   = in->size;
    st->blocks = (in->size + MYFS_BLOCK_SIZE - 1) / MYFS_BLOCK_SIZE;
}

int fs_stat(const char *path, fs_stat_t *st) {
    fs_lock();

    int rc = -1;
    uint32_t ino;

    if (mounted && st && resolve(path, &ino) == 0) {
        myfs_inode_t in;
        if (inode_read(ino, &in) == 0) {
            fill_stat(ino, &in, st);
            rc = 0;
        }
    }

    fs_unlock();
    return rc;
}

int fs_readdir(const char *path, uint32_t index,
               char *name, uint32_t name_len, fs_stat_t *st) {
    fs_lock();

    int rc = -1;
    uint32_t ino;

    if (!mounted || !name || name_len == 0)
        goto out;

    if (resolve(path, &ino) != 0)
        goto out;

    myfs_inode_t in;
    if (inode_read(ino, &in) != 0 || in.type != MYFS_TYPE_DIR)
        goto out;

    uint32_t nblocks = (in.size + MYFS_BLOCK_SIZE - 1) / MYFS_BLOCK_SIZE;
    uint32_t per_block = MYFS_BLOCK_SIZE / sizeof(myfs_dirent_t);
    uint32_t seen = 0;

    for (uint32_t i = 0; i < nblocks; i++) {
        uint32_t blk = inode_map(&in, i, 0);
        if (!blk)
            continue;

        myfs_dirent_t *d = (myfs_dirent_t *)buf_read(blk);
        if (!d)
            continue;

        for (uint32_t j = 0; j < per_block; j++) {
            if (!d[j].ino)
                continue;

            if (seen == index) {
                uint32_t n = 0;
                while (n + 1 < name_len && d[j].name[n]) {
                    name[n] = d[j].name[n];
                    n++;
                }
                name[n] = '\0';

                if (st) {
                    myfs_inode_t child;
                    if (inode_read(d[j].ino, &child) == 0)
                        fill_stat(d[j].ino, &child, st);
                    else
                        k_memzero(st, sizeof(*st));
                }
                rc = 0;
                goto out;
            }
            seen++;
        }
    }

out:
    fs_unlock();
    return rc;
}

/* ============================================================
 * File handles
 * ============================================================ */
int fs_open(const char *path) {
    fs_lock();

    int fd = -1;
    uint32_t ino;

    if (!mounted || resolve(path, &ino) != 0)
        goto out;

    myfs_inode_t in;
    if (inode_read(ino, &in) != 0 || in.type != MYFS_TYPE_FILE)
        goto out;

    for (int i = 0; i < MYFS_MAX_FDS; i++) {
        if (!fds[i].used) {
            fds[i].used   = 1;
            fds[i].ino    = ino;
            fds[i].offset = 0;
            path_copy(fds[i].path, path);
            fd = i;
            break;
        }
    }

out:
    fs_unlock();
    return fd;
}

int fs_read(int fd, void *buf, uint32_t len) {
    fs_lock();

    int rc = -1;
    if (!mounted || fd < 0 || fd >= MYFS_MAX_FDS || !fds[fd].used || !buf)
        goto out;

    myfs_inode_t in;
    if (inode_read(fds[fd].ino, &in) != 0 || in.type != MYFS_TYPE_FILE)
        goto out;

    if (fds[fd].offset >= in.size) {
        rc = 0;
        goto out;
    }
    if (len > in.size - fds[fd].offset)
        len = in.size - fds[fd].offset;

    uint32_t done = 0;
    while (done < len) {
        uint32_t off   = fds[fd].offset;
        uint32_t index = off / MYFS_BLOCK_SIZE;
        uint32_t bpos  = off % MYFS_BLOCK_SIZE;
        uint32_t n     = MYFS_BLOCK_SIZE - bpos;
        if (n > len - done)
            n = len - done;

        uint32_t blk = inode_map(&in, index, 0);
        if (!blk) {
            uint8_t *d = (uint8_t *)buf + done;
            k_memzero(d, n);
        } else {
            uint8_t *p = buf_read(blk);
            if (!p) {
                rc = -1;
                goto out;
            }
            k_memcopy((uint8_t *)buf + done, p + bpos, n);
        }

        fds[fd].offset += n;
        done += n;
    }

    rc = (int)done;

out:
    fs_unlock();
    return rc;
}

int fs_write(int fd, const void *buf, uint32_t len) {
    fs_lock();

    int rc = -1;
    uint32_t written = 0;

    if (!mounted || fd < 0 || fd >= MYFS_MAX_FDS || !fds[fd].used || !buf)
        goto out;

    if (is_system_path(fds[fd].path))
        goto out;

    myfs_inode_t in;
    if (inode_read(fds[fd].ino, &in) != 0 || in.type != MYFS_TYPE_FILE)
        goto out;

    uint32_t capacity = MYFS_MAX_FILE_BLOCKS * MYFS_BLOCK_SIZE;
    if (fds[fd].offset + len > capacity) {
        if (fds[fd].offset >= capacity)
            goto out;
        len = capacity - fds[fd].offset;
    }

    const uint8_t *src = (const uint8_t *)buf;

    while (written < len) {
        uint32_t off   = fds[fd].offset;
        uint32_t index = off / MYFS_BLOCK_SIZE;
        uint32_t bpos  = off % MYFS_BLOCK_SIZE;
        uint32_t n     = MYFS_BLOCK_SIZE - bpos;
        if (n > len - written)
            n = len - written;

        uint32_t blk = inode_map(&in, index, 1);
        if (!blk)
            goto out;

        uint8_t *p = buf_write(blk);
        if (!p)
            goto out;

        k_memcopy(p + bpos, src + written, n);

        fds[fd].offset += n;
        written += n;
    }

    if (fds[fd].offset > in.size)
        in.size = fds[fd].offset;

    if (inode_store(fds[fd].ino, &in) != 0) {
        written = 0;
        goto out;
    }

    fs_commit_locked();
    rc = (int)written;

out:
    fs_unlock();
    return rc;
}

int fs_seek(int fd, uint32_t offset) {
    fs_lock();

    int rc = -1;
    if (mounted && fd >= 0 && fd < MYFS_MAX_FDS && fds[fd].used) {
        fds[fd].offset = offset;
        rc = 0;
    }

    fs_unlock();
    return rc;
}

int fs_close(int fd) {
    fs_lock();

    int rc = -1;
    if (fd >= 0 && fd < MYFS_MAX_FDS && fds[fd].used) {
        fds[fd].used   = 0;
        fds[fd].ino    = 0;
        fds[fd].offset = 0;
        rc = 0;
    }

    fs_unlock();
    return rc;
}

void fs_commit(void) {
    fs_lock();
    fs_commit_locked();
    fs_unlock();
}

/* ============================================================
 * Statistics
 * ============================================================ */
uint32_t fs_free_blocks(void) {
    fs_lock();

    uint32_t free_count = 0;
    if (mounted) {
        uint32_t bb = block_bitmap_blocks();

        for (uint32_t off = 0; off < bb; off++) {
            uint8_t *map = buf_read(super.block_bitmap + off);
            if (!map)
                continue;

            uint32_t base = off * MYFS_BITS_PER_MAPBLK;

            for (uint32_t i = 0; i < MYFS_BLOCK_SIZE; i++) {
                uint8_t byte = map[i];
                if (byte == 0xFF)
                    continue;

                for (uint32_t bit = 0; bit < 8; bit++) {
                    uint32_t g = base + i * 8 + bit;
                    if (g >= super.data_start && g < super.total_blocks &&
                        !(byte & (1u << bit)))
                        free_count++;
                }
            }
        }
    }

    fs_unlock();
    return free_count;
}

uint32_t fs_free_inodes(void) {
    fs_lock();

    uint32_t free_count = 0;
    if (mounted) {
        uint32_t ib = inode_bitmap_blocks();

        for (uint32_t off = 0; off < ib; off++) {
            uint8_t *map = buf_read(super.inode_bitmap + off);
            if (!map)
                continue;

            uint32_t base = off * MYFS_BITS_PER_MAPBLK;

            for (uint32_t i = 0; i < MYFS_BLOCK_SIZE; i++) {
                uint8_t byte = map[i];
                if (byte == 0xFF)
                    continue;

                for (uint32_t bit = 0; bit < 8; bit++) {
                    uint32_t g = base + i * 8 + bit;
                    if (g < super.inode_count && !(byte & (1u << bit)))
                        free_count++;
                }
            }
        }
    }

    fs_unlock();
    return free_count;
}

/* ============================================================
 * fsck — read-only consistency audit (milestone T)
 *
 * Walks every inode, cross-checks both bitmaps against every
 * block-tree pointer, verifies directory entries and the reserved
 * region. Never writes anything. Returns the number of problems
 * found (0 == clean).
 * ============================================================ */
#define FSCK_MAX_BLOCK_BITMAP (32768u / 8u)   /* 4 KiB covers 16 MiB */

static uint8_t fsck_seen_blocks[FSCK_MAX_BLOCK_BITMAP];
static uint8_t fsck_seen_inodes[MYFS_MAX_INODES / 8 + 1];

static int fsck_seen_bit(const uint8_t *set, uint32_t bit) {
    return (set[bit >> 3] >> (bit & 7)) & 1;
}

static void fsck_set_bit(uint8_t *set, uint32_t bit) {
    set[bit >> 3] |= (uint8_t)(1u << (bit & 7));
}

struct fsck_ctx {
    uint32_t errors;
    uint32_t leaked;
    uint32_t referenced;
    uint32_t inodes;
};

static void fsck_walk_block(struct fsck_ctx *c, uint32_t ino, uint32_t block) {
    (void)ino;

    if (block == 0)
        return;

    if (block < super.data_start || block >= super.total_blocks) {
        c->errors++;
        console_write("[fsck] inode references out-of-range block ");
        console_write_dec(block);
        console_write("\n");
        return;
    }

    if (fsck_seen_bit(fsck_seen_blocks, block)) {
        c->errors++;
        console_write("[fsck] block ");
        console_write_dec(block);
        console_write(" referenced twice (cross-linked)\n");
        return;
    }
    fsck_set_bit(fsck_seen_blocks, block);
    c->referenced++;

    uint32_t off = block / MYFS_BITS_PER_MAPBLK;
    uint8_t *bmap = buf_read(super.block_bitmap + off);
    if (!bmap || !bit_test(bmap, block % MYFS_BITS_PER_MAPBLK)) {
        c->errors++;
        console_write("[fsck] block ");
        console_write_dec(block);
        console_write(" referenced but not marked allocated\n");
    }
}

static void fsck_walk_indirect(struct fsck_ctx *c, uint32_t ino, uint32_t block) {
    if (block == 0)
        return;
    fsck_walk_block(c, ino, block);
    uint32_t *ind = (uint32_t *)buf_read(block);
    if (!ind)
        return;
    for (uint32_t i = 0; i < MYFS_INDIRECT_COUNT; i++)
        if (ind[i])
            fsck_walk_block(c, ino, ind[i]);
}

static void fsck_walk_double(struct fsck_ctx *c, uint32_t ino, uint32_t block) {
    if (block == 0)
        return;
    fsck_walk_block(c, ino, block);
    uint32_t *l1 = (uint32_t *)buf_read(block);
    if (!l1)
        return;
    for (uint32_t s = 0; s < MYFS_INDIRECT_COUNT; s++) {
        if (!l1[s])
            continue;
        fsck_walk_block(c, ino, l1[s]);
        uint32_t *l2 = (uint32_t *)buf_read(l1[s]);
        if (!l2)
            continue;
        for (uint32_t i = 0; i < MYFS_INDIRECT_COUNT; i++)
            if (l2[i])
                fsck_walk_block(c, ino, l2[i]);
    }
}

static void fsck_scan_dir(struct fsck_ctx *c, uint32_t dir_ino, const myfs_inode_t *in) {
    (void)dir_ino;

    uint32_t nblocks = (in->size + MYFS_BLOCK_SIZE - 1) / MYFS_BLOCK_SIZE;
    if (nblocks > MYFS_MAX_FILE_BLOCKS) {
        c->errors++;
        return;
    }

    /* scan the same blocks the file-tree walk covered */
    for (uint32_t idx = 0; idx < nblocks; idx++) {
        uint32_t blk = inode_map((myfs_inode_t *)in, idx, 0);
        if (!blk)
            continue;

        myfs_dirent_t *d = (myfs_dirent_t *)buf_read(blk);
        if (!d)
            continue;

        for (uint32_t j = 0; j < MYFS_BLOCK_SIZE / sizeof(myfs_dirent_t); j++) {
            if (!d[j].ino)
                continue;

            if (d[j].ino > super.inode_count) {
                c->errors++;
                console_write("[fsck] dir entry with out-of-range inode ");
                console_write_dec(d[j].ino);
                console_write("\n");
                continue;
            }

            uint32_t bit = d[j].ino - 1;
            uint8_t *imap = buf_read(super.inode_bitmap + bit / MYFS_BITS_PER_MAPBLK);
            if (!imap || !bit_test(imap, bit % MYFS_BITS_PER_MAPBLK)) {
                c->errors++;
                console_write("[fsck] dir entry points at free inode ");
                console_write_dec(d[j].ino);
                console_write("\n");
            } else {
                fsck_set_bit(fsck_seen_inodes, d[j].ino);
            }

            if (d[j].name[0] == '\0') {
                c->errors++;
                console_write("[fsck] dir entry with empty name\n");
            }
        }
    }
}

int fs_fsck(void) {
    fs_lock();

    struct fsck_ctx c;
    k_memzero(&c, sizeof(c));
    k_memzero(fsck_seen_blocks, sizeof(fsck_seen_blocks));
    k_memzero(fsck_seen_inodes, sizeof(fsck_seen_inodes));

    if (!mounted) {
        console_write("fsck: filesystem not mounted\n");
        fs_unlock();
        return 1;
    }

    if (super.total_blocks > FSCK_MAX_BLOCK_BITMAP * 8u) {
        console_write("fsck: volume too large for the built-in audit bitmap\n");
        fs_unlock();
        return 1;
    }

    /* 1. root must be a directory */
    {
        myfs_inode_t in;
        if (inode_read(MYFS_ROOT_INO, &in) != 0 || in.type != MYFS_TYPE_DIR) {
            c.errors++;
            console_write("[fsck] root inode missing or not a directory\n");
        }
    }

    /* 2+3. inodes: bitmap, magic/type, block-tree walk */
    for (uint32_t ino = 1; ino <= super.inode_count; ino++) {
        uint32_t bit = ino - 1;
        uint8_t *imap = buf_read(super.inode_bitmap + bit / MYFS_BITS_PER_MAPBLK);
        int used_bit = imap ? bit_test(imap, bit % MYFS_BITS_PER_MAPBLK) : 0;

        myfs_inode_t in;
        int readable = (inode_read(ino, &in) == 0);

        if (used_bit && !readable) {
            c.errors++;
            console_write("[fsck] inode ");
            console_write_dec(ino);
            console_write(" marked used but unreadable\n");
            continue;
        }

        if (!used_bit) {
            /* free slot with live block pointers = leak candidate */
            if (readable &&
                (in.type == MYFS_TYPE_FILE || in.type == MYFS_TYPE_DIR)) {
                for (uint32_t i = 0; i < MYFS_DIRECT_BLOCKS; i++)
                    if (in.blocks[i]) {
                        c.errors++;
                        console_write("[fsck] free inode ");
                        console_write_dec(ino);
                        console_write(" holds block pointers\n");
                        break;
                    }
            }
            continue;
        }

        if (in.type != MYFS_TYPE_FILE && in.type != MYFS_TYPE_DIR) {
            c.errors++;
            console_write("[fsck] inode ");
            console_write_dec(ino);
            console_write(" has invalid type\n");
            continue;
        }

        c.inodes++;
        fsck_set_bit(fsck_seen_inodes, ino);

        for (uint32_t i = 0; i < MYFS_DIRECT_BLOCKS; i++)
            if (in.blocks[i])
                fsck_walk_block(&c, ino, in.blocks[i]);
        fsck_walk_indirect(&c, ino, in.indirect);
        fsck_walk_double(&c, ino, in.double_indirect);
    }

    /* 4. reserved region: every bit below data_start must be set */
    for (uint32_t b = 0; b < super.data_start; b++) {
        uint32_t off = b / MYFS_BITS_PER_MAPBLK;
        uint8_t *bmap = buf_read(super.block_bitmap + off);
        if (!bmap || !bit_test(bmap, b % MYFS_BITS_PER_MAPBLK)) {
            c.errors++;
            console_write("[fsck] reserved block ");
            console_write_dec(b);
            console_write(" not marked allocated\n");
        }
    }

    /* 5. leaked blocks: marked allocated but unreferenced */
    for (uint32_t b = super.data_start; b < super.total_blocks; b++) {
        uint32_t off = b / MYFS_BITS_PER_MAPBLK;
        uint8_t *bmap = buf_read(super.block_bitmap + off);
        if (!bmap)
            continue;
        if (bit_test(bmap, b % MYFS_BITS_PER_MAPBLK) &&
            !fsck_seen_bit(fsck_seen_blocks, b))
            c.leaked++;
    }

    /* 6. directory entries reference live inodes */
    for (uint32_t ino = 1; ino <= super.inode_count; ino++) {
        uint32_t bit = ino - 1;
        uint8_t *imap = buf_read(super.inode_bitmap + bit / MYFS_BITS_PER_MAPBLK);
        if (!imap || !bit_test(imap, bit % MYFS_BITS_PER_MAPBLK))
            continue;

        myfs_inode_t in;
        if (inode_read(ino, &in) != 0 || in.type != MYFS_TYPE_DIR)
            continue;

        fsck_scan_dir(&c, ino, &in);
    }

    /* 7. orphan check: used inodes no directory references */
    for (uint32_t ino = 2; ino <= super.inode_count; ino++) {
        uint32_t bit = ino - 1;
        uint8_t *imap = buf_read(super.inode_bitmap + bit / MYFS_BITS_PER_MAPBLK);
        if (!imap || !bit_test(imap, bit % MYFS_BITS_PER_MAPBLK))
            continue;

        if (!fsck_seen_bit(fsck_seen_inodes, ino)) {
            c.errors++;
            console_write("[fsck] inode ");
            console_write_dec(ino);
            console_write(" is used but not referenced by any directory\n");
        }
    }

    /* 8. report */
    console_write("fsck: ");
    console_write_dec(c.inodes);
    console_write(" used inodes, ");
    console_write_dec(c.referenced);
    console_write(" referenced blocks, ");
    console_write_dec(c.leaked);
    console_write(" leaked block(s), ");
    console_write_dec(c.errors);
    console_write(" error(s)\n");

    if (c.errors == 0 && c.leaked == 0)
        console_write("fsck: clean\n");
    else
        console_write("fsck: PROBLEMS FOUND\n");

    fs_unlock();
    return (int)(c.errors + c.leaked);
}

/* ============================================================
 * fsinfo — print volume geometry (milestone Z)
 * ============================================================ */
void fs_volume_info(void) {
    fs_lock();

    if (!mounted) {
        console_write("fsinfo: filesystem not mounted\n");
        fs_unlock();
        return;
    }

    console_write("[fsinfo] block device    ");
    console_write(block_name());
    console_write(" (");
    console_write_dec(block_count() * BLOCK_SECTOR_SIZE / 1024);
    console_write(" KiB)\n");
    console_write("[fsinfo] MyFS version    ");
    console_write_dec(super.version);
    console_write("\n[fsinfo] total blocks    ");
    console_write_dec(super.total_blocks);
    console_write("\n[fsinfo] inode count     ");
    console_write_dec(super.inode_count);
    console_write("\n[fsinfo] data start      ");
    console_write_dec(super.data_start);
    console_write("\n[fsinfo] free blocks     ");
    console_write_dec(fs_free_blocks());
    console_write("\n[fsinfo] free inodes     ");
    console_write_dec(fs_free_inodes());
    console_write("\n");

    fs_unlock();
}
