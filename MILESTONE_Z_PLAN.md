# Milestone Z — Operator Forensics (Plan)

> The operator console can drive everything except inspection of the raw
> storage artifacts. This milestone closes that: volume geometry, raw bytes
> of any file (including the signed-boot artifacts), and on-demand audit
> flush. All read-only from the console's perspective (audit-save appends a
> copy of the ring to disk — itself audited).

## Phases — all ✅ COMPLETE

- [x] **Z.1 `fsinfo`** — prints volume geometry: block device (+ capacity),
  MyFS version, total blocks, inode count, `data_start`, free blocks/inodes.
  Backed by new `fs_volume_info()` in `myfs.c` (locked, read-only). Verified:
  `block device ata0 (16384 KiB)`, `version 2`, `data start 330`,
  `free blocks 32380`, `free inodes 1010`.
- [x] **Z.2 `hexdump <file> [n]`** — offset | 16 hex bytes | ASCII gutter per
  line; 128-byte default, 1024 cap. Verified: `/notes/readme.txt` decodes
  exactly (`41 67 65 6e 74 4f 53…` = "AgentOS…"); `/boot.verify` shows the FNV baseline
  as hex-ASCII text.
- [x] **Z.3 `audit-save`** — flushes the ring to `/audit.log` via
  `audit_persist()`; prints `[audit-save] wrote 256 event(s)`.
- [x] **Z.4 Release v1.15** — banner, ROADMAP/README/OS_SPEC, SELFTEST passes

**Two gate bugs the gate caught this round** (both mine): `audit-save`'s
MyFS rewrite stalled the slow guest past the kill window (moved last, with
7 s slack), and one `printf` used single quotes with an unexpanded variable
(`inspect $NO_PID` reached the guest literally — the failure string the
gate found in the transcript). Both fixed; gate re-run green: **69/69**.
Also added a `DEBUG_GATE=1` env hook that copies the stage-5 transcript
out for post-mortems (used to find the quoting bug).

**v1.15 released.**
