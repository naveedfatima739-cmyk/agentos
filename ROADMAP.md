# AgentOS — Feature Step Breakdown (Build Roadmap)

> Every new feature is divided into small, verifiable steps.
> Build order is dependency-driven: foundations first.

## F1 — Agent-First Scheduler

- [x] F1.1 Define agent lifecycle states (created → running → paused → awaiting-tool → killed)
- [x] F1.2 Design scheduler policy interface (step budget, timeout, priority)
- [x] F1.3 Integrate kernel timer + preemption (depends on Phase 1 timer)
- [x] F1.4 Implement agent table + lifecycle manager
- [x] F1.5 Enforce step budget + timeout
- [x] F1.6 Kill policy + audit log (ring buffer)
- [x] F1.7 Test: runaway agent is stopped automatically

## F2 — Isolation / Capability Sandbox

- [x] F2.1 Define capability model (capabilities + namespaces)
- [x] F2.2 Per-agent address spaces (paging isolation)
- [x] F2.3 Syscall gate + permission checks
- [x] F2.4 Tool-execution broker (syscall proxy for tool calls)
- [x] F2.5 Resource limits (CPU / memory / I/O quotas)
- [x] F2.6 Escape test suite

## F3 — Crash Containment

- [x] F3.1 Kernel fault handler + panic capture (serial/framebuffer)
- [x] F3.2 Component supervisor: restart crashed agents
- [x] F3.3 Watchdog heartbeat monitoring
- [x] F3.4 Recovery policy (restart / quarantine / report)
- [x] F3.5 Chaos test: kill components, verify system stability

## F4 — Native Agent Memory

- [x] F4.1 Define memory API (store / retrieve)
- [x] F4.2 On-disk vector store backend
- [x] F4.3 Pluggable embedding interface
- [x] F4.4 Query + retrieval + ranking
- [x] F4.5 Per-agent memory namespaces + access control
- [x] F4.6 Scheduler integration (context injection)

## F5 — Atomic Updates + Verified Boot

- [x] F5.1 Read-only system partition with A/B slots
- [x] F5.2 Bootloader verification (hash/signature)
- [x] F5.3 Atomic slot switch + rollback
- [x] F5.4 Update service
- [x] F5.5 Failure + rollback test

## K1..K5 — v1.1 Hardening

- [x] K.1 Audit ring persisted to MyFS (`/audit.log`), bounded rotation (60 KiB)
- [x] K.2 Verification enforcement policy + `/boot.enforce` boot gate
- [x] K.3 Extent-coalescing physical frame allocator (16–32 MiB, 4096 frames)
- [x] K.4 Fair-share aging scheduler (cap HIGH; no LOW starvation)
- [x] K.5 Multi-page user windows (four 4 MiB windows, heap auto-spill)
- [x] K.6 PAUSED lifecycle + `SYS_AGENT_PAUSE/RESUME` (CAP_ADMIN)
- [x] K.7 Task table: static → heap-allocated onto the frame pool (cap removed entirely)
- [x] K.8 Bounded audit log rotation across boots (70 KiB MyFS cap vs unbounded append)

## L1..L4 — Signed Boot

- [x] L.1 SHA-256 (freestanding, KAT-verified)
- [x] L.2 RSA-2048 verify (freestanding, KAT-verified)
- [x] L.3 Build-time signer (two-pass `make sign`)
- [x] L.4 Signed-boot gate (`/boot.enforce` → refuse mismatched image)

## M.1..M.4 — Interactive Input + Shell

- [x] M.1 COM1 RX interrupt + ring buffer
- [x] M.2 `console_getc_nb()` non-blocking input
- [x] M.3 Shell task, line editing, built-ins (`help/ps/mem/echo/whoami/halt`)
- [x] M.4 Headless scripted QEMU pipe FIFO test
- [x] M.5 `INTERACTIVE=1` build flag; supervisor hands over to the shell

## N.1..N.6 — Shell Filesystem Utilities

- [x] N.1 Command dispatcher + tokeniser rewrite (`shell.c`)
- [x] N.2 `ls [path]` (fs_readdir, sizes, dir/file markers)
- [x] N.3 `cat <file>` (fs_open/read/close)
- [x] N.4 `echo TEXT > FILE` (fresh-file overwrite, fs_unlink + fs_create)
- [x] N.5 `rm <file>` (fs_unlink)
- [x] N.6 Headless round-trip verification over `-serial pipe:` harness

## O.1..O.6 — Larger MyFS

- [x] O.1 Runtime layout from the superblock (no compile-time layout macros)
- [x] O.2 Format from `block_count()` (dynamic inode_count/data_start), v2
- [x] O.3 Multi-block bitmaps (block + inode) with span helpers
- [x] O.4 Double-indirect block tier (16524 blocks / ~8.1 MiB per file)
- [x] O.5 Boot demo: 192 KiB big.dat write → read-back verify → unlink (delta=0)
- [x] O.6 `make disk` → 16 MiB; mount-time layout validation; v1 volumes auto-reformat

## P.1..P.6 — Operator Console (live agent administration)

- [x] P.1 `pause <pid>` (agent_pause; idle/self refused)
- [x] P.2 `resume <pid>` (agent_resume; PAUSED-only)
- [x] P.3 `kill <pid>` (AUDIT_KILL_REQUEST 0xBEEF; idle/self refused)
- [x] P.4 `audit [n]` (last n ring events, n ≤ 32)
- [x] P.5 `sync` (fs_commit)
- [x] P.6 headless verification (pause/resume/kill on age-hi + guard paths)

## Q — Release Verification Gate

- [x] Q.1 `tools/verify_all.sh` — one-command headless regression matrix
- [x] Q.2 `make verify` entry point
- [x] Q.3 Gate green: 29/29 (normal boot, SELFTEST, TAMPER refusal, KATs, FIFO operator session, tree restore)
- [x] Q.4 Docs updated

## R.1..R.8 — Operator Console II

- [x] R.1 `touch`; R.2 `cp`; R.3 `mv`; R.4 `>>` append redirect
- [x] R.5 `spawn <role>` — launch supervised ring3 agents from the console
- [x] R.6 `update status` — read-only A/B slot + verify report
- [x] R.7 Gate stage 5 extended (35/35 green); R.8 v1.7 released

## S.1..S.5 — Crash Recovery in the Gate + Boot Observability

- [x] S.1 `klog` (32 KiB mirror of console output); S.2 `dmesg [n]`
- [x] S.3 Gate stage: CRASHTEST two-boot journal replay + crashed-file recovery
- [x] S.4 Gate FIFO dmesg assertion; stages renumbered to 7
- [x] S.5 v1.8 released (gate 42/42)

## T.1..T.4 — MyFS Consistency Checker (fsck)

- [x] T.1 `fs_fsck()` — read-only volume audit (inodes, bitmaps, block trees, dirs)
- [x] T.2 `fsck` shell command
- [x] T.3 Gate stage 5 asserts `fsck: clean`
- [x] T.4 v1.9 released; corruption-tamper test proves detection

## U.1..U.4 — RAM-Disk Fallback Coverage + stat/uptime

- [x] U.1 Gate stage 7: boot with no `-drive` → ram0 fallback verified (50/50)
- [x] U.2 `stat <file>` (inode/type/size/blocks)
- [x] U.3 `uptime` (seconds + ticks)
- [x] U.4 v1.10 released

## V.1..V.4 — Signed Boot in the Release Gate

- [x] V.1 `make sign` forwards INTERACTIVE
- [x] V.2 Gate stage 8: signed image arm → enforce → verified → tamper-refused (3 boots, byte-exact tamper)
- [x] V.3 Tree restore renumbered to 9/9; V.4 v1.11 released (gate 56/56)

## W.1..W.4 — Inspect + Live Re-prioritization

- [x] W.1 `inspect <pid>` — deep agent dump (caps decoded, tools, budgets)
- [x] W.2 `prio <pid> <low|normal|high>` — live re-prioritization, audited, idle/self refused
- [x] W.3 Gate stage 5 extended (61/61 green)
- [x] W.4 v1.12 released

## X.1..X.3 — `verify status` + a real integrity fix

- [x] X.1 `verify status` — boot-chain integrity readout (shell v9)
- [x] X.2 Gate stage 5 asserts matching image (62/62 green)
- [x] X.3 Found + fixed the same-instant FNV-tautology (all runtime state to .bss; hash bounds restored)
- [x] X.4 v1.13 released

## Y.1..Y.5 — Brokered File Tools for Agents

- [x] Y.1 `file.read`/`file.write` brokered tools (tools 10/11), audited
- [x] Y.2 `filer` agent (role 11): brokered read of /notes/readme.txt + write of /notes/from-agent.txt
- [x] Y.3 `filer-denied` agent (role 12): maskless call denied by the gate
- [x] Y.4 Gate stage 1 asserts filer markers (66/66 green); pid discovery made dynamic
- [x] Y.5 v1.14 released

## Z.1..Z.4 — Operator Forensics

- [x] Z.1 `fsinfo` — volume geometry from the console (block device, version, data_start, free space)
- [x] Z.2 `hexdump <file> [n]` — offset | hex | ASCII gutters, 128 default / 1024 cap
- [x] Z.3 `audit-save` — flush the audit ring to /audit.log on demand
- [x] Z.4 v1.15 released (gate 69/69)

## AA.1..AA.5 — SMP (multi-core boot)

- [x] AA.1 ACPI discovery: RSDP (`RSD PTR `) → RSDT → MADT, enabled CPU
      entries and LAPIC address; on-demand MMIO mapping above 32 MiB
- [x] AA.2 AP trampoline at physical 0x7000: A20, private flat GDT,
      protected mode, kernel page directory/IDT, per-CPU TSS; INIT + 2 SIPI
- [x] AA.3 Per-CPU state and LAPIC timer on vector 0x40; `smp` console
      command reports CPU count, online count, APIC id, ticks and work
- [x] AA.4 Headless `make verify-smp` gate: 10 checks (2-CPU boot, AP
      online, AP ticks advancing, 1-CPU fallback, normal build restored)
- [x] AA.5 v1.16 released (main gate 69/69, SMP gate 10/10)

## Dependency-Ordered Build Milestones

| Step | Milestone | Unlocks | Status |
|---|---|---|---|
| A | Toolchain + QEMU + minimal bootable kernel | everything | ✅ DONE |
| B | Memory / paging / interrupts / timer | F1.3, F2.2, F3.1 | ✅ DONE |
| C | Processes + syscalls | F1, F2.3 | ✅ DONE |
| D | Filesystem | F4, F5 | ✅ DONE |
| E | Agent scheduler | F1 | ✅ DONE |
| F | Isolation layer | F2 | ✅ DONE |
| G | Crash containment | F3 | ✅ DONE |
| H | Native memory service | F4 | ✅ DONE |
| I | Atomic updates + verified boot | F5 | ✅ DONE |
| J | Integration + hardening | ship v1 | ✅ DONE — v1.0 |
| K | v1.1 hardening (K1..K5 + fixes: PAUSED, heap-allocated task table, enforcement gate, 4 user windows) | ship v1.1 | ✅ DONE — v1.1 |
| L | Signed boot (L1..L4, RSA-2048) | ship v1.2 | ✅ DONE — v1.2 |
| M | Interactive input + shell | ship v1.3 | ✅ DONE — v1.3 |
| N | Shell filesystem utilities (ls/cat/echo>/rm) | ship v1.4 | ✅ DONE — v1.4 |
| O | Larger MyFS (dynamic v2 layout, double-indirect, 16 MiB volume) | ship v1.5 | ✅ DONE — v1.5 |
| P | Operator console (pause/resume/kill/audit/sync) | ship v1.6 | ✅ DONE — v1.6 |
| Q | Release verification gate (`make verify`) | tooling, v1.6 | ✅ DONE (now 43/43) |
| R | Operator console II (touch/cp/mv/>>, spawn, update status) | ship v1.7 | ✅ DONE — v1.7 |
| S | Crash-recovery gate stage + `dmesg` boot log | ship v1.8 | ✅ DONE — v1.8 |
| T | MyFS `fsck` — read-only consistency auditor | ship v1.9 | ✅ DONE — v1.9 |
| U | RAM-disk fallback gate coverage + `stat`/`uptime` | ship v1.10 | ✅ DONE — v1.10 |
| V | Signed boot end-to-end in the release gate | ship v1.11 | ✅ DONE — v1.11 |
| W | `inspect` (agent deep-dive) + `prio` (live re-prioritize) | ship v1.12 | ✅ DONE — v1.12 |
| X | `verify status` + FNV-tautology fix | ship v1.13 | ✅ DONE — v1.13 |
| Y | Brokered file tools for ring3 agents (file.read/file.write) | ship v1.14 | ✅ DONE — v1.14 |
| Z | Operator forensics (fsinfo, hexdump, audit-save) | ship v1.15 | ✅ DONE — v1.15 |
| AA | SMP (ACPI MADT, LAPIC, AP trampoline, per-CPU timers) | ship v1.16 | ✅ DONE — v1.16 |
