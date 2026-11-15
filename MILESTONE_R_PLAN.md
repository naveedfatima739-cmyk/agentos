# Milestone R — Operator Console II: File Management + Agent Spawning (Plan)

> M gave the console bytes in, N gave it the filesystem, P gave it agent
> administration. This milestone rounds the operator's toolkit out: daily
> file management (`touch` / `cp` / `mv` / `>>` append), a way to launch a
> supervised ring3 agent from the console, and an A/B update status readout.

## Phases — all ✅ COMPLETE

- [x] **R.1 `touch <file>`** — create if missing; existing files reported, never truncated
- [x] **R.2 `cp <src> <dst>`** — 512-byte chunked copy; fresh-file destination (unlink+create); `/system/` as source fine, as destination refused by MyFS
- [x] **R.3 `mv <src> <dst>`** — copy + unlink src; partial failure reported honestly on read-only sources
- [x] **R.4 `echo ... >> <file>`** — append redirect beside `>`; creates if missing (uninitialized-stat bug found and fixed in review)
- [x] **R.5 `spawn <role>`** — 1 ring3-a (CONSOLE|SLEEP|TOOL) / 2 ring3-b / 3 rogue-mem / 5 allocator (quota 2) / 10 window2 (quota 250); prints pid; agent fully supervised afterwards. Verified: `spawn 1` → hello-from-ring3 ran; `spawn 3` → faulted at 0x100000 → contained (KILL_FAULT path)
- [x] **R.6 `update status`** — read-only A/B report: active slot + FNV verify PASS/MISMATCH per slot. Verified: `active slot a`, `verify slot-a PASS`, `verify slot-b PASS`
- [x] **R.7 Gate extension** — `tools/verify_all.sh` stage 5 exercises touch/>>/cp/mv/spawn/update; one stale assertion caught and fixed (shell v3→v4); full gate re-run green: **35/35**
- [x] **R.8 Release v1.7** — banner, ROADMAP/README/OS_SPEC, SELFTEST passes

## Transcript highlights (INTERACTIVE=1)

```
agentos> touch /notes/r1.txt              → touched /notes/r1.txt
agentos> echo contents-r1 >> /notes/r1.txt → appended 12 bytes
agentos> echo appended-line >> /notes/r1.txt → appended 14 bytes
agentos> cat /notes/r1.txt                → contents-r1\nappended-line
agentos> cp /notes/r1.txt /notes/r2.txt   → copied 26 bytes
agentos> mv /notes/r2.txt /notes/r3.txt   → moved 26 bytes (r2 -> r3)
agentos> spawn 1                          → spawned ring3-a pid=29 (supervised)
       [ring3-a] hello from ring3, testing tool broker
agentos> spawn 3                          → spawned rogue-mem pid=30 (supervised)
agentos> update status                    → active slot a / verify slot-a PASS / verify slot-b PASS
```

**v1.7 released.**

## Safety properties

- No new ring0→ring3 paths; spawning uses the same `task_create_user()`
  the supervisor demos use — the console cannot create a more powerful
  agent than the demos can.
- `update` is read-only by construction; the A/B switch stays gated by
  `slot_verify` + the signed-update service, never by a typed command.
- File management respects the MyFS `/system/` read-only namespace via the
  same `fs_create`/`fs_write` refusals (nothing new to bypass them).
- `spawn` of role 3 (rogue-mem) is safe by design: the agent faults,
  gets killed by the containment path, and is audited.

## Verification (headless FIFO, INTERACTIVE=1)

```
agentos> touch /notes/r1.txt           → touched /notes/r1.txt
agentos> echo contents-r1 >> /notes/r1.txt  → wrote 13 bytes to /notes/r1.txt
agentos> cat /notes/r1.txt             → contents-r1
agentos> cp /notes/r1.txt /notes/r2.txt → copied 13 bytes
agentos> mv /notes/r2.txt /notes/r3.txt → moved 13 bytes (removed source)
agentos> cat /notes/r3.txt             → contents-r1
agentos> spawn 1                       → spawned ring3-a pid=<N> (supervised)
agentos> update status                 → active slot a / verify a PASS / verify b …
agentos> spawn 3                       → spawned rogue-mem pid=<N>; shortly
                                      KILL_FAULT in audit (containment holds)
```
