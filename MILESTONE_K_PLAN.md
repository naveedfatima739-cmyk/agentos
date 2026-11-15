# Milestone K — v1.1 Hardening (Plan)

> Goal: take v1.0 → v1.1 by hardening the remaining known gaps.

## Phases — all ✅ COMPLETE

- **K.1 — Durable audit log**: `audit_persist()` flushes the ring to MyFS
  (`/audit.log`); entries persist across boots. The log is bounded (rotates at
  60 KiB so it can never exceed MyFS's 70 KiB per-file cap, which was detected as
  `-4` at boot 48).
- **K.2 — Verification enforcement**: `verify_enforce()` policy primitive —
  acceptance, tamper refusal, restore — plus a boot-time gate: an armed
  `/boot.enforce` locks the boot to a matching image (refusal proven via
  `TAMPER=1` arm/run, then disk restored).
- **K.3 — Physical frame allocator**: extent-coalescing allocator over the
  16–32 MiB reserved region; 4096 frames; identity mapping raised to 32 MiB.
- **K.4 — Aging fair-share scheduler**: `eff = min(prio + wait/50, HIGH)`;
  LOW agents no longer starve (age-lo 5→55 ticks, age-no 10→80).
- **K.5 — Multi-page user windows**: four 4 MiB windows per agent (PDE 256..259)
  with automatic heap overflow; `window2` agent allocated 250 pages.

## Limitation fixes (beyond K1..K5)

- **Pause/resume**: `TASK_PAUSED` lifecycle end-to-end; `SYS_AGENT_PAUSE(17)` /
  `SYS_AGENT_RESUME(18)` (CAP_ADMIN); demo proves freeze/resume/kill of a live agent.
- **Static task table**: `MAX_TASKS` raised 8 → 24.
- **Audit durability**: ring persisted to MyFS and accumulated across boots.
- **Verified boot**: boot-time gate (`/boot.enforce`) refuses mismatched images.
  Proven with the TAMPER flow; normal boot stays permissive by default.

## Known limits (documented in kernel/README)

- SMP is out of scope (single-CPU kernel).
- Static stacks and task table — heap-allocated task table is a vNext item
  (note: the static table is gone at this point — tasks are dynamically
  allocated onto the frame pool via `frame_alloc_contiguous`; `MAX_TASKS`
  was removed in v1.1).
- Audit log is bounded (60 KiB rotation), not an unbounded compliance record.
- MyFS is small and fixed (2 MiB); crash-safety via journal works.
- 32-bit only.

## Build hygiene fix

- Removed a stale 0-byte `kernel/interrupts.c` that repeatedly reappeared and
  broke the build with "multiple definition of `isr_handler`". The Makefile now
  pulls in `kernel/kernel.c` explicitly instead of a blind `kernel/*.c` wildcard.

Verification:

- `make clean && make`, QEMU boot prints K checks; SELFTEST=1 regression passes.
- Normal runs also re-verify A–J matrices.

**v1.1 released.**
