# Milestone I — Atomic Updates + Verified Boot (Plan)

> Goal: make the system update path safe — read-only system partition, verified
> boot, atomic slot switch with rollback, update service, failure/rollback test.

## Phases

- **I.1 — Read-only system partition + A/B slot layout**
  - Mark a system namespace/region read-only in MyFS.
  - Writes to system paths are denied; writes to data paths succeed.

- **I.2 — Bootloader verification (hash/signature)**
  - Compute a hash over the booted kernel region.
  - Persist and compare at boot; on mismatch halt with a clear error.

- **I.3 — Atomic slot switch + rollback**
  - Update writes to the inactive slot, then flips the active slot atomically.

- **I.4 — Update service**
  - End-to-end: stage update -> verify -> switch -> rollback path.

- **I.5 — Failure + rollback test**

## Verification status — ✅ COMPLETE (Milestone I done)

All phases implemented and verified on QEMU (logs `/tmp/agentos_i1.log` …
`/tmp/agentos_i4.log`):

- I.1: `/system/` read-only enforced at `fs_create/fs_mkdir/fs_write/fs_unlink`;
  data paths unaffected.
- I.2: FNV-1a hash of `[_start, __bss_start)`; tamper detection and baseline
  restore both verified. (Superseded by milestone X: the hash region is now
  `[__image_start, __verify_blob_start)` with all mutable state confined to
  `.bss`, after runtime state was found to drift the hash — the baseline had
  only ever been checked in the same instant it was written.)
- I.3: A/B slots (`/slot-a`, `/slot-b`) with marker in `/boot.slot`; corrupted
  slot refused; marker held; re-stage succeeds.
- I.4/I.5: End-to-end update pipeline; `update_apply=1`, corrupted update refused
  (`update_bad_apply=0`), rollback held, clean re-apply.
- `SELFTEST=1` ring0 panic regression passed.

Success criteria:

- `make clean && make`, QEMU boot, scripted writes against read-only system paths — PASS.
- SELFTEST=1 ring0 panic regression — PASS.

Next: J — Integration + hardening.
