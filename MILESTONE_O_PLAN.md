# Milestone O — Larger MyFS (Plan)

> v1 MyFS was deliberately tiny: a fixed 2 MiB volume, one block per bitmap,
> and a 140-block (~70 KiB) per-file ceiling. This milestone makes the volume
> size come from the block device, generalises the bitmaps across blocks, and
> adds a double-indirect level so files can span the whole data area.

## Design (v2 on-disk format)

Layout is **computed at format time from the block device's capacity** and
stored in the superblock (as v1 already did for its few offsets — v2 extends
that to everything):

```
[0]              superblock (magic, version=2, total_blocks, inode_count,
                             inode_bitmap, block_bitmap, inode_table,
                             inode_blocks, data_start, journal_*)
[1 .. 64]        journal (header + 60 redo records)          (unchanged)
[65 .. ]         inode bitmap      — ceil(inode_count / 4096) blocks
[.. .. ]         block bitmap      — ceil(total_blocks / 4096) blocks
[.. .. ]         inode table       — inode_count/4 blocks
[.. .. ]         data blocks       — everything else
```

`inode_count = clamp(total_blocks / 32, 128, 1024)`. For the new default
**16 MiB disk** (32768 blocks): 1024 inodes, inode table 256 blocks,
block bitmap 8 blocks, `data_start = 330`.

Small volumes still work unchanged: the 2 MiB RAM-disk fallback yields the
identical v1 layout (4096 blocks, 128 inodes, 1-block bitmaps, data_start=99).

### Per-file ceiling: double indirect

```
12 direct  + 128 single-indirect  + 128 * 128 double-indirect
= 16524 blocks = 8,460,288 bytes (~8.1 MiB) per file
```

`myfs_inode_t` stays exactly 128 bytes: `reserved[0]` becomes
`double_indirect` (keeping `reserved[14]`). Directories and all other
inode consumers are untouched.

### Compatibility

- `MYFS_VERSION` 1 → **2**. A v1 superblock is rejected on mount and the
  volume is **auto-reformatted** (contents lost — it was a dev image).
- Mount validates the stored layout before trusting it:
  `total_blocks >= 256`, `total_blocks <= block_count()` (a disk grown
  without reformat keeps working; extra space stays unused until reformat),
  `inode_count` sane, bitmap/table offsets in bounds, `data_start <
  total_blocks`. Any violation → reformat, same as a bad magic today.

## Phases — all ✅ COMPLETE

- [x] **O.1** Runtime layout from the superblock (delete compile-time layout
  macros; `block_bitmap + bit/4096` spanning helpers)
- [x] **O.2** Format from `block_count()` (multi-block bitmaps, dynamic
  `inode_count`/`data_start`), version 2, mount-time layout validation
- [x] **O.3** Multi-block bitmap allocators (`alloc_block`, `free_block`,
  `alloc_inode`, `free_inode`, `fs_free_blocks`, `fs_free_inodes`, format
  bitmap sweep)
- [x] **O.4** Double-indirect block tier in `inode_map`, plus
  `inode_free_blocks` walks the whole tree (direct → single → double)
- [x] **O.5** Boot demo: `/notes/big.dat`, 192 KiB deterministic pattern,
  write → seek(0) → read-back verify, then unlink (proves double-indirect
  + reclamation on a 16 MiB volume)
- [x] **O.6** `make disk` now creates **16 MiB**; SELFTEST + normal boot +
  fresh-disk format verified; docs bumped to **v1.5**

## Verification log (all ✅)

1. Fresh 16 MiB disk → first boot prints `formatted a new MyFS volume` and
   `free blocks: 32437` (330 reserved).
2. `big_roundtrip` passes byte-exact: `[fs] 192 KiB round-trip via double-indirect: ok`.
3. Unlink returns all 388 blocks: `free blocks before=32381 after=32381 delta=0`.
4. Journal replay unchanged (v2 format boot on second boot: `mounted existing MyFS volume`).
5. SELFTEST divide-by-zero → clean FATAL halt.
6. Interactive shell (INTERACTIVE=1) round-trip on the 16 MiB volume:
   `echo shell-works-on-16mib > /notes/v15.txt` → `wrote 21 bytes`, `cat`
   reads it back, `rm` removes it.
7. Mount-time layout validation rejects anything but the exact v2 formula
   (a v1 volume auto-reformats).

**v1.5 released.**
