# Milestone Q — Release Verification Gate (Plan)

> Every AgentOS milestone is only worth as much as its QEMU evidence. Until now
> that evidence lived in session-temp scripts (wiped unpredictably). This
> milestone builds an **in-tree, one-command verification gate**:
> `make verify` runs the whole release matrix and fails loudly.

## Stages (all headless, all deterministic)

1. **Normal build + boot** — banner v1.6, fresh 16 MiB disk formats, MyFS
   double-indirect round-trip `ok`, `delta=0` free-block reclamation,
   `[supervisor] All milestone demos complete`, `FATAL=0`.
2. **SELFTEST regression** — `SELFTEST=1` boot must die on ring0 divide-by-zero
   with `System halted.` (proves the ring0 panic path still works).
3. **TAMPER two-boot refusal** — `TAMPER=1` build: boot #1 arms
   `/boot.enforce` with a wrong baseline; boot #2 must refuse with
   `ENFORCED: image is unsigned; boot refused.`
4. **Crypto KATs** — `CRYPTOTEST=1` boot must print
   `[cryptotest] SHA-256 empty/abc/quick-fox: PASS` and `rsa-2048: PASS`.
5. **Interactive shell, headless FIFO** — `INTERACTIVE=1` boot driven over
   `-serial pipe:` (WSL-native tmp dir): `help` → `pause 24` → ps PAUSED →
   `resume 24` → ps READY → `kill 24` → refusal paths (`pause 1`,
   `kill xyzzy`) → `sync` → `halt`; assert markers in the guest log.
6. **Tree restore** — final normal `make clean && make` + fresh 16 MiB
   `build/disk.img`, so the repo is left in a known-good state.

The signed-image refusal path (`make sign` + `/boot.enforce`) stays a manual
check as documented in MILESTONE_L_PLAN.md; it is not byte-flip deterministic
and is deliberately excluded from the automated gate.

## Artifacts

- `tools/verify_all.sh` — the gate; WSL/bash; prints `ok`/`FAIL` per stage;
  exits non-zero on any failure.
- `make verify` — convenient entry point from `kernel/`.
- Docs: ROADMAP (Q section + v1.6 row), kernel/README (verify section),
  OS_SPEC (Q row + evidence).

## Acceptance criteria

`make verify` from a clean tree prints `==== verify: N passed, 0 failed ====`
and exits 0. Any regression (missing marker, wrong refusal, crashed boot)
makes it exit non-zero.

## Status — ✅ COMPLETE (gate green: 29/29)

- [x] Q.1 `tools/verify_all.sh` implemented (six stages, WSL-safe FIFO handling)
- [x] Q.2 `make verify` wired in (`kernel/Makefile`)
- [x] Q.3 Full run recorded green — `AgentOS verification gate: 29 passed, 0 failed`
      (2026-11-10T14:57Z; one regex bug found and fixed on the way —
      `1[0-9]+` → literal `paging enabled`)
- [x] Q.4 Docs updated (ROADMAP / README / OS_SPEC)

Note: no kernel changes in this milestone — banner remains **v1.6** The gate
verifies the existing release exactly as built. Signed-image refusal stays a
manual check (MILESTONE_L_PLAN.md).
