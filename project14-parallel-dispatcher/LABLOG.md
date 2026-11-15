# Project 14 — Parallel Job Dispatcher — Lab Log (errors & fixes)

Session: 15 Nov 2026, WSL Ubuntu, gcc 13.x.

## 1. Jobs were running sequentially (first version)
**Symptom:** 6 jobs × ~2 s sleep = ~12 s wall time instead of ~3 s.
**Cause:** the parent called `wait()` inside the spawn loop, so each child
was reaped before the next was forked — a single-threaded pipeline.
**Fix:** spawn all N children first (no waiting), then a separate collection
loop calling `wait(&status)` N times. Wall time collapsed to
`max(job_times)` (~1–2 s for 1–3 s random sleeps).

## 2. `time ./dispatcher 3` printed nothing / output truncated
**Symptom:** first invocation returned only `===` header text.
**Cause:** the composite `time ./dispatcher 6 && echo …` string got mangled
by PowerShell → WSL quoting; the command exited before producing output.
**Fix:** wrote a reusable test harness script to `/tmp` inside WSL so the
quoting happened once, inside bash, not through two shell layers.

## 3. `tests/timing-output.txt: No such file or directory`
**Symptom:** transcript-capture script failed immediately.
**Cause:** `tests/` directory did not exist yet — `>` to a non-existent
directory fails.
**Fix:** `mkdir -p .../tests` before redirection.

## 4. Non-exited child status
**Symptom:** `WEXITSTATUS(status)` on a signal-killed child returns garbage.
**Fix:** guarded with `WIFEXITED(status)` (prints "terminated abnormally"
otherwise). Defensive — all generated children use `exit()`.

## 5. Identical random sleep every run
**Symptom:** every run printed the same job durations.
**Fix:** seeded with `time(NULL) ^ getpid()` instead of a fixed seed.

## 6. Interleaved (out-of-order) child output
**Symptom:** start lines printed in arbitrary order
(`Job 2 … Job 3 … Job 1 …`) — looks wrong at first glance.
**Cause:** all children print from their own stdout without a lock. This is
expected behaviour for concurrent processes and is itself the parallelism
demonstration.
**Status:** documented, not "fixed".

## 7. zsh-vs-bash script invocation in WSL
**Symptom:** `time ./dispatcher 6 && echo "=== run 2"` worked interactively;
the same line inside a `.sh` file ran under `/bin/sh` and broke.
**Fix:** all harness scripts start with `#!/bin/bash`.

## Environment used

- WSL Ubuntu, gcc -Wall -Wextra -std=c11 -O2, no warnings
- Timing runs captured with `date +%s%N` deltas in the harness
- Acceptance: `dispatcher 3` ≈ 1–3 s; `dispatcher 6` ≈ 1–3 s;
  error paths (`no args`, `abc`, `0`, `-3`) all behave; zombies: none
