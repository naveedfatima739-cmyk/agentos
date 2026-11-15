# Milestone U — Gate Coverage for the RAM-Disk Fallback + Console Round-Out (Plan)

> The release gate verifies the ATA 16 MiB path exhaustively, but MyFS has a
> second life on the 2 MiB RAM disk: a different layout (128 inodes,
> `data_start = 99`), a different bitmap span, no persistence. It has never
> been verified — dead weight or broken, we don't know. This milestone
> verifies it, and rounds the operator console out with `stat` and `uptime`.

## Phases — all ✅ COMPLETE

- [x] **U.1 Gate stage 7/8 — RAM-disk fallback boot.** Boot with **no**
  `-drive`: `block device: ram0 (2048 KiB)`, fresh volume formats on boot,
  small layout (data_start = 99: `free blocks: 3996, free inodes: 127`),
  double-indirect round-trip passes, demos complete, `FATAL=0`. Tree restore
  renumbered to stage 8/8.
- [x] **U.2 `stat <file>`** — inode, type, size, blocks printed from every path
  (files and directories; gated via FIFO stage 5).
- [x] **U.3 `uptime`** — `[uptime] Ns (T ticks)` via `timer_ticks()`.
- [x] **U.4 Release v1.10** — banner, ROADMAP/README/OS_SPEC, SELFTEST passes.

## Verification

- RAM-disk boot: formatted fresh, full demo suite green, `FATAL=0`.
- SELFTEST passes. Full gate re-run green: **50/50** — the gate now covers
  *both* block-device paths MyFS can run on (ATA 16 MiB and ram0 2 MiB).

**v1.10 released.**
