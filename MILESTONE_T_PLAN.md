# Milestone T — MyFS Consistency Checker (`fsck`) (Plan)

> The journal guarantees atomic transactions, and the O-milestone leak check
> proved unlink reclaims everything — but nothing ever audits the whole
> volume. This milestone builds a read-only, offline `fsck`: it walks every
> inode's block tree, cross-checks both bitmaps, validates directory entries,
> and reports anything inconsistent. Report-only: it never repairs, never
> writes, and runs from the operator console.

## Checks (all read-only, via the existing block cache)

1. **Root** — inode 1 must exist, be a directory.
2. **Inode bitmap vs table** — every bit set in the inode bitmap must be an
   in-range inode with valid magic and type ∈ {FILE, DIR}; free-marked
   inodes that hold non-zero block pointers are flagged (leak candidate).
3. **Block-tree walk** — for every used inode, walk direct + single-indirect
   + double-indirect pointers; every referenced block must
   (a) be ≥ `data_start` and < `total_blocks`,
   (b) have its bit **set** in the block bitmap (else double-allocation risk),
   (c) be counted exactly once across the whole volume (duplicate reference
   = cross-linked block).
4. **Reserved region** — every bit below `data_start` must be set (format
   invariant). Any free bit there is an error.
5. **Leaked blocks** — bits set ≥ `data_start` that no inode references.
   Reported as warnings (a crashed fs can legitimately leak; a clean one
   should not).
6. **Directory entries** — for every DIR inode, every non-zero dirent must
   reference an in-range, bitmap-used inode; name must be non-empty.
   Reported counts; mismatch = error.
7. **Summary** — `fsck: N used inodes, M referenced blocks, L leaked,
   E errors` and either `fsck: clean` or `fsck: PROBLEMS FOUND`.

## Implementation

- `fs_fsck()` lives in `myfs.c` (static helpers all in scope); exposed in
  `myfs.h`. No syscalls — shell calls it directly (shell is ring0 operator).
- Seen-block set: static 4096-byte bit array (32768 bits covers 16 MiB).
- Shell command `fsck` prints the report; exits 0/1 (printed, not returned —
  the console has no status channel; the text is the contract).

## Phases — all ✅ COMPLETE

- [x] T.1 `fs_fsck()` — full walk + 8 check groups, zero writes anywhere
- [x] T.2 `fsck` shell command (shell v6)
- [x] T.3 Gate stage 5: `fsck` runs in the interactive session and asserts
      `fsck: clean`
- [x] T.4 v1.9 released — and the checker finds nothing on a live volume,
      or rather: it *does* nothing, and is *proven* to fire

## Verification — the interesting part

- **Healthy volume (fresh 16 MiB, full demos):** `fsck: 13 used inodes,
  57 referenced blocks, 0 leaked block(s), 0 error(s)` → `fsck: clean`.
  Consistent with `delta=0` from the O-milestone leak tests and with the
  journal design (no leaked blocks after clean transactions).
- **Deliberately corrupted volume:** root inode magic bit-flipped on disk
  via `dd` (offset 74*512), re-booted the SAME image:
  ```
  [fsck] root inode missing or not a directory
  [fsck] inode 1 marked used but unreadable
  fsck: 5 used inodes, 21 referenced blocks, 1 leaked block(s), 2 error(s)
  fsck: PROBLEMS FOUND
  ```
  The boot survives the corruption (no panic), and fsck pinpoints it.
- **SELFTEST** passes; full gate re-run green: **43/43**.

**v1.9 released.**
