# Milestone J — Integration + Hardening (Plan) — ship v1

> Goal: tie every milestone into one end-to-end verified system, then harden it
> and produce the v1 release checklist. This is the final v1 milestone.

## Phases — all ✅ COMPLETE

- **J.1 — End-to-end integration matrix**: QEMU boot prints one line per
  subsystem and halts cleanly — `fs_boot_count_ok=1`, `mem_memory_ok=1`,
  `image_verify_ok=1`, `slot_active_ok=1`, `components_registered=1`.
- **J.2 — Persisted state across reboots**: consecutive boots show the boot
  counter incrementing and every persisted artifact (memory log, verify
  baseline, A/B marker, boot count) surviving and re-validating.
- **J.3 — Fault-injection matrix**: `SELFTEST=1` ring0 divide-by-zero panic
  still halts cleanly; ring3 faults, bad pointers and hung agents remain
  contained (F/G).
- **J.4 — Crash-during-update**: journal-commit-without-checkpoint recovers on
  next mount (`journal replay: 3 block(s) recovered`), `/crash.txt` intact.
- **J.5 — v1 release**: banner v1.0; all milestones A–J documented and verified;
  QEMU 20-second run with full matrix green.

Verification: `make clean && make`, QEMU boot prints the matrix and halts;
`SELFTEST=1` regression passes.

**v1.0 released.**
