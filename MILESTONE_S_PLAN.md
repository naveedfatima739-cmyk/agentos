# Milestone S — Crash Recovery in the Gate + Boot Observability (Plan)

> Two honest gaps: (1) the journal crash-recovery path is verified by hand
> but never runs in `make verify`; (2) once the boot scrolls by, the log is
> gone — an operator has no way to ask "what happened while this machine
> booted?". This milestone builds both, as one coherent observability story.

## Phases — all ✅ COMPLETE

- [x] **S.1 — `klog`** (`klog.c` / `klog.h`): bounded **32 KiB** ring mirroring
  every byte `console_putc`/`console_write` emit; drops oldest on overflow.
  (First klog_dump draft was overcomplicated and used a 32 KiB stack buffer —
  rewritten to a zero-stack-byte loop before ever landing.)
- [x] **S.2 — `dmesg [bytes]`**: prints the tail of the kernel log (default
  1024, cap 32768); ends with `[dmesg] end`. Honest scope note: it shows
  the *recent* kilobytes, not an archive.
- [x] **S.3 — Gate stage 6/7: crash recovery.** `CRASHTEST=1` two-boot test:
  boot #1 `SIMULATED CRASH` after journal commit; boot #2 `journal replay:
  3 block(s) recovered` + `recovered /crash.txt: survived a crash` — and the
  crash hook re-arms on every boot by design (verified), which is why
  "demos complete" is *not* a valid marker on a CRASHTEST boot (gate caught
  and fixed this).
- [x] **S.4 — Gate stage 5 extended** with `dmesg 512` (asserts `[dmesg]
  end`, not the fragile historical handoff line). Stages renumbered 6 → **7**.
- [x] **S.5 — Release v1.8** — banner, ROADMAP/README/OS_SPEC, SELFTEST passes.

## Verification

- `dmesg` live: prints the tail including ps/audit output; ring self-logs
  (the dump re-enters the ring, expected).
- Gate re-run end-to-end: **42/42 green** (2026-11-14). One gate assertion
  found wrong by the gate and fixed ("demos complete" unreachable on
  CRASHTEST builds — the crash hook halts every boot by design).

**v1.8 released.**
