# Milestone X — `verify status`: Boot-Chain Integrity from the Console (Plan)

> The tamper gate, the signed image, the FNV baseline, `/boot.enforce` — all
> real, all verified in demos — but an operator on a running system has no
> way to ask "what is this machine actually executing, and would it refuse
> a wrong image?". This milestone adds the readout.

## Phases

- [ ] **X.1 `verify status`** (shell command) — prints:
  `[verify] image hash       0xHHHHHHHH` (FNV-1a over the image region),
  `[verify] /boot.verify     0xHHHHHHHH | none` (persisted baseline),
  `[verify] match            yes | MISMATCH | no baseline yet`,
  `[verify] enforced         yes | no` (`/boot.enforce` present on disk),
  `[verify] signature        integrity OK | unsigned build | mismatch`
  (`verify_signed_image()`). All read-only; prints facts, never acts.
- [ ] **X.2 Gate stage 5** extended: FIFO session runs `verify`; asserts
  `[verify] match` (the K demo writes a fresh baseline every boot, so the
  normal build always matches).
- [ ] **X.3 Release v1.13** — banner, ROADMAP/README/OS_SPEC, SELFTEST.

## Notes

- Normal (unsigned) builds: `signature` prints `unsigned build` (correct —
  they embed a zeroed blob). Signed images (`make sign`) print
  `integrity OK` if untouched.
- The TAMPER-armed refusal flow is already covered by gate stage 3; this
  milestone is about live observability, not enforcement.
- No new kernel internals — the command only calls `verify_compute()`,
  `verify_read_baseline()`, `verify_signed_image()`, `fs_stat()`.

## Status — ✅ COMPLETE (and it earned its keep)

- [x] X.1 `verify status` (shell v9): prints image hash, baseline, match,
  enforced, signature verdict. Read-only, all from existing kernel internals.
- [x] X.2 Gate stage 5 asserts `[verify] match            yes`.
- [x] X.3 v1.13 released — **and building this command exposed a real,
  serious bug.**

## What X found: the FNV "image integrity" was a same-instant tautology

The X.2 assertion expected `match yes`. What the console actually printed was
`match MISMATCH` — on a perfectly healthy boot. Root cause chain:

1. `verify_compute()` hashed `[_start, __bss_start)` — which includes `.data`.
2. `.data` held mutable kernel state: `next_pid = 1` (bumped by every task
   spawn), `free_extent_len = 1` + `free_extents[…] = {{0, FRAME_COUNT}}`
   (every frame allocation/free), `tick_hz = 100`.
3. Every spawn, allocation, and free therefore changed the hash. The
   baseline was only ever *written and checked in the same instant* — the
   "verify match" in the demos was self-referential; no cross-time integrity
   check could ever have passed.

### Fix (two parts, both verified)

- **Move all runtime state to `.bss`:** `frame.c` gets `frame_init()` doing
  what the static initializer did (extents/`free_extent_len`/`used_frames`
  zeroed); `next_pid` and `tick_hz` zero-initialized (their code already
  re-initializes them explicitly). `.data` now holds only the static
  link-time ISR/IRQ stub tables and the `__data_start` symbol — **never
  written at run time.**
- **Bound both hashes at the pre-blob end:** FNV and SHA-256 both cover
  `[__image_start, __verify_blob_start)` = `.text + .rodata + .data`(constant).

Verified end to end: interactive session prints `match yes`; the I-phase demo
still reports `verify_match=1`; all three K-phase verify fields stay `=1`;
signed flow `build → arm → enforce → verified boot → tamper refusal` stays
green (stage 8). SELFTEST passes; full gate re-run green: **62/62**.

**v1.13 released.**
