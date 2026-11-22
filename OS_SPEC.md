# AgentOS — Official Project Documentation

## 1. What AgentOS Is

**AgentOS** is a custom operating system being built from scratch with a singular
purpose: to host **AI agents as first-class workloads**.

While general-purpose OSes (Windows, Linux, macOS) treat AI agents as ordinary
user processes, AgentOS is engineered so that autonomous agents are first-class
citizens — supervised, isolated, memory-backed, and crash-contained.

## 2. What We Are Going to Build

A from-scratch OS (kernel + core services + agent runtime) that:

1. Boots on virtualized hardware via QEMU.
2. Provides core kernel services (memory, processes, interrupts, syscalls).
3. Exposes a native **agent runtime** with supervision.
4. Is hardened by design for autonomous code.

**Out of scope for v1:** fancy GUI compositors, real-time scheduling, custom
filesystems beyond journaling.

## 3. Features (v1)

- Agent-first scheduler (step limits, timeouts, kill policies, audit)
- Microkernel-style isolation for untrusted agent code
- Crash containment / panic recovery
- Native agent memory service (vector memory / RAG)
- Atomic updates + verified boot

## 4. Gaps Found in Existing OSes — Which AgentOS Fixes

| # | Gap | How Existing OSs Handle It (poorly) | How AgentOS Fixes It |
|---|---|---|---|
| 1 | No agent supervision | Not applicable — agents are just processes | Native agent scheduler |
| 2 | Privilege for untrusted agent code | Host-level privileges | Capability-limited sandbox |
| 3 | Instability propagation | BSOD / kernel panic | Panic containment + watchdog |
| 4 | Agent memory is app-level | RAG bolted into apps | Native memory service |
| 5 | Risky updates | Non-atomic updates | Atomic updates + verified boot |

## 5. Technology Stack

- **Emulator:** QEMU (`qemu-system-x86_64`), 128 MiB RAM, no host changes
- **Boot:** Multiboot 1 (BIOS), loaded by QEMU `-kernel`; GRUB-compatible
- **Kernel language:** C11 (freestanding) + NASM assembly
- **Build:** GCC `-m32`, GNU `ld`, GNU Make (inside WSL Ubuntu)
- **Storage:** ATA PIO block driver + **MyFS**, an inode-based journaling
  filesystem with a write-ahead redo log (RAM-disk fallback when no drive)
- **Isolation path:** x86 ring0/ring3, per-agent page directories, capability
  checks at the `int 0x80` syscall gate

## 6. Process to Fix the Gaps (Roadmap)

1. Phase 0 — Scope, mission, v1 success criteria, gap list
2. Phase 1 — Bootloader + kernel entry (boot → blank screen in QEMU)
3. Phase 2 — Core kernel services (memory, processes, syscalls)
4. Phase 3 — Storage/filesystem
5. Phase 4 — Drivers
6. Phase 5 — Userspace + reliability (agent runtime)
7. Phase 6 — Integration + hardening

Each phase ends with a **working, verifiable increment** inside QEMU.

## 7. Implementation Status

Everything below was built from scratch and verified by booting QEMU.

| Milestone | What it proves | Status |
|---|---|---|
| A — Boot | Multiboot entry, VGA text + serial console | ✅ verified |
| B — Kernel core | GDT, IDT, PIC, PIT @100 Hz, paging, fault reporting | ✅ verified |
| C — Processes | Preemptive round-robin scheduler, context switch, `int 0x80` syscalls | ✅ verified |
| D — Storage | ATA PIO driver, MyFS inodes/directories, redo journal, crash replay | ✅ verified |
| E — Agent supervision | Lifecycle, priorities, step/CPU budgets, deadlines, tool waits, audit kills | ✅ verified |
| F — Isolation | Ring3 agents, per-agent address spaces, capabilities, tool broker, heap quotas, fault containment | ✅ verified |
| G — Crash containment | Component supervisor, watchdog heartbeats, restart/quarantine policy, chaos test | ✅ verified |
| H — Native memory | Agent memory API, MyFS log backend, embedding, ranking, context injection | ✅ verified |
| I — Atomic updates + verified boot | Read-only `/system/` FS, FNV-1a image verify, A/B slots, update service, rollback test | ✅ verified |
| J — Integration + hardening | End-to-end matrix, persisted-state reboots, fault-injection, crash-update recovery | ✅ verified (v1.0) |
| K — v1.1 hardening | Durable audit, enforcement gate, extent allocator, aging, 4 user windows, PAUSED, heap-allocated task table | ✅ verified (v1.1) |
| L — Signed boot | SHA-256, RSA-2048 verify, build-time signer, boot gate enforcement | ✅ verified (v1.2) |
| M — Interactive shell | COM1 RX IRQ + ring, shell task, built-ins, headless FIFO test | ✅ verified (v1.3) |
| N — Shell filesystem utilities | `ls`/`cat`/`echo >`/`rm` backed by MyFS, headless round-trip | ✅ verified (v1.4) |
| O — Larger MyFS | v2 dynamic layout from ATA capacity, multi-block bitmaps, double-indirect, 16 MiB default, layout validation | ✅ verified (v1.5) |
| P — Operator console | pause/resume/kill/audit/sync from the shell, headless-verified | ✅ verified (v1.6) |
| Q — Release verification gate | `make verify`: full headless matrix, green | ✅ verified (tooling) |
| R — Operator console II | touch/cp/mv/>>, spawn supervised ring3 agents, A/B update status | ✅ verified (v1.7) |
| S — Crash gate + dmesg | journal replay machine-checked; 32 KiB bounded boot log | ✅ verified (v1.8) |
| T — MyFS fsck | read-only consistency audit; clean on live volume; detects planted corruption | ✅ verified (v1.9) |
| U — RAM-disk coverage + stat/uptime | ram0 fallback boot machine-checked; both MyFS layouts gated | ✅ verified (v1.10) |
| V — Signed boot in the gate | sign → arm → enforce → tamper-refusal, three boots gated | ✅ verified (v1.11) |
| W — inspect + prio | deep agent dump; live re-prioritization (audited, idle/self-refused) | ✅ verified (v1.12) |
| X — verify status | boot-chain readout; found + fixed the FNV same-instant tautology | ✅ verified (v1.13) |
| Y — Brokered file tools | capability-gated, audited file I/O for ring3 agents | ✅ verified (v1.14) |
| Z — Operator forensics | `fsinfo` geometry, `hexdump`, `audit-save` flush | ✅ verified (v1.15) |
| AA — SMP | ACPI MADT CPU discovery, LAPIC MMIO, AP trampoline, per-CPU LAPIC timers, `smp` console command | ✅ verified (v1.16) |

### Milestone D evidence

- **Persistence:** two consecutive QEMU boots on the same 2 MiB disk image
  report boot counter `1` then `2`.
- **Indirect blocks:** an 8 KiB file is written and read back byte-for-byte
  through the single-indirect block.
- **Reclamation:** creating and unlinking a file returns its inode and block
  to the free pools.
- **Crash consistency:** the kernel commits a journal transaction and halts
  *before checkpoint*. The next boot reports `journal replay: 3 block(s)
  recovered` and the file written just before the crash is fully intact.

This storage layer is the foundation for native agent memory (F4) and atomic
A/B updates (F5).

### Milestone E evidence

- **Priority scheduling:** the HIGH-priority `runaway` agent held the CPU for
  its full 30-tick budget (300 ms) before NORMAL/LOW agents were scheduled.
- **CPU budget:** `runaway` was killed automatically at 30 ticks and recorded
  as `KILL_CPU_BUDGET`.
- **Step budget:** the LOW-priority `stepper` was killed on step 6 of a
  5-step budget (`KILL_STEP_BUDGET`, steps 6/5).
- **Tool wait/wake:** `waiter` blocked on tool 1; `broker` completed it with
  value `0xC0DE`; `waiter` resumed with that result and exited cleanly.
- **Deadline:** `sleepy` waited on an unserved tool and was killed exactly at
  its 250-tick (2.5 s) deadline (`KILL_TIMEOUT`).
- **Audit trail:** 31 events captured creation, start, sleep/wake, await,
  tool completion, exits, and all three kill reasons; the supervisor printed
  the live agent table and the audit ring before halting.

The audit log makes every supervision decision inspectable — the core
difference from running agents as ordinary unmonitored processes.

### Milestone F evidence

- **Ring3 execution:** six agents run at CPL=3 with their own page directory
  and page table; the kernel stays mapped supervisor-only in every address
  space. `schedule()` switches CR3 and the TSS `esp0` with the saved stack.
- **Address-space isolation:** `ring3-a` and `ring3-b` write different values
  to the same virtual address and each reads back its own value after a
  blocking sleep — both print `private data survived sleep: isolation OK`.
- **Capability gate:** `rogue-cap` calls `SYS_HALT` without `CAP_ADMIN`; the
  call returns `-1`, is recorded as `CAP_DENIED`, and the agent keeps running.
- **Tool broker:** `SYS_TOOL_CALL(1, 20)` returns `41`, proving tool dispatch
  is mediated by `CAP_TOOL` + the per-agent `tool_mask`.
- **Heap quota:** `allocator` receives two heap pages through `SYS_MEM_ALLOC`,
  then the next request is denied (`MEM_DENIED`) — `memory quota enforced
  after 2 pages`.
- **Fault containment:** `rogue-mem` reads `0x00100000` (kernel memory); the
  page fault prints `[contain] ring3 Page fault ... addr=0x00100000; killing
  agent, kernel survives`, audits `KILL_FAULT`, and the other agents continue.
- **Bad-pointer containment:** `rogue-ptr` passes `0x00100000` to `SYS_WRITE`;
  the gate validates the user string, kills the agent with
  `KILL_BAD_POINTER`, and never dereferences the kernel pointer.
- **Kernel panic preserved:** `SELFTEST=1` still reports the ring0
  divide-by-zero panic and halts cleanly, so containment did not weaken the
  kernel's own fault path.
- **Persistence:** the same image boots twice and reports boot counter `1`
  then `2`, so the F work did not disturb storage.

Agents can now fault, probe kernel memory, exceed memory, or attempt a
privileged call without taking down the kernel or each other. This is the
foundation for crash containment (G), native agent memory (H) and atomic
updates (I).

### Milestone G evidence

- **Component restart:** the supervisor force-killed the healthy `svc-ok` via
  `KILL_REQUEST`; the component supervisor respawned it (restart 1/2) and it
  resumed heartbeating (new pid 20).
- **Recovery policy:** the always-faulting `svc-fault` was restarted twice and
  then quarantined (`COMPONENT_QUARANTINE`) after exceeding its limit of 2.
- **Watchdog:** the heartbeating-less `svc-hang` was stopped by the watchdog
  (`KILL_WATCHDOG`) while sleeping, then restarted once and quarantined after
  the limit.
- **Chaos:** the supervisor loop (force kill → restart, watchdog → kill,
  quarantine) completed while console, supervisor, idle and healthy agents kept
  running.

### Milestone H evidence

- **Memory API:** save + query round-trip with exact match detected
  (dot product score = 30 for vector (1,2,3,4)).
- **On-disk backend:** entries persist through the MyFS log (`/memories) and are
  reloaded on the next boot (log bytes grew across consecutive boots).
- **Embedding:** deterministic FNV-1a embedder produced (127,229,115,139) and the
  stored vector matched the query exactly (score = Σv² = 101116).
- **Ranking:** top-K query returned the expected best entries.
- **Context injection:** `agent_step()` refreshed the task's memory context
  (score=30, ctx=(1,2,3,4)).

### Milestone I evidence

- **Read-only system partition:** `/system/` namespace rejects create/mkdir/write/
  unlink; the data partition works (`sys_create_denied=1`, `sys_unlink_denied=1`,
  `data_write=1`).
- **Image verification:** the kernel image is hashed (FNV-1a) and matched against a
  persisted baseline; a tampered baseline is detected (`verify_tamper_detected=1`).
- **A/B slots:** updates are staged in the inactive slot, verified, and the boot
  marker flips only on success; a corrupted update is refused and the marker held
  (`update_bad_apply=0`, `update_rollback_held=1`).
- **Update service:** stage → verify → switch pipeline with clean apply after a
  tampered attempt (`update_reapply=1`).

### Milestone J evidence (v1.0)

- **Integration matrix:** the full A→I flow runs in one boot and prints
  `fs_boot_count_ok=1, mem_memory_ok=1, image_verify_ok=1, slot_active_ok=1,
  components_registered=1`, then halts cleanly.
- **Persisted state across reboots:** consecutive boots show `boot counter`
  incrementing (1 → … → 25 → 26) while memory, the verify baseline and the A/B
  marker persist and re-validate each boot.
- **Fault injection:** `SELFTEST=1` still reports the ring0 divide-by-zero
  panic and halts; ring3 faults and bad pointers remain contained per F/G.
- **Crash mid-update:** a simulated journal-committed-but-uncheckpointed crash
  recovers on the next boot (`journal replay: 3 block(s) recovered`), and
  `/crash.txt` reads `survived a crash`.

### Milestone K evidence (v1.1)

- **Durable audit:** the in-RAM audit ring is flushed to MyFS (`/audit.log`,
  ~8 KiB) and survives reboots (`audit_persist_count=140`,
  `audit_log_bytes=8159`).
- **Enforcement policy:** `verify_enforce()` accepts a good baseline, refuses a
  tampered one, and accepts the restored image.
- **Frame allocator:** identity mapping raised to 32 MiB; the first-fit allocator
  manages ~4096 frames in the reserved 16–32 MiB region; all agent frames
  allocate/free correctly.
- **Aging scheduler:** LOW/NORMAL agents accumulate effective priority (capped at
  HIGH, 50-tick step); the LOW `age-lo` agent went from ~1s of CPU access starved
  to even round-robin (5→55 ticks) alongside HIGH/NORMAL agents.
- **Second user window:** the `window2` agent allocated 250 pages, overflowing the
  first window's heap (240) into PDE 257 — `mem=250/250`, `heap spill into
  second window: ok`.

### Milestone L evidence (v1.2)

- **SHA-256 verified:** empty string, `"abc"`, and the quick-brown-fox message all
  match FIPS-180-4 KATs.
- **RSA-2048 verified:** the embedded signature over `"agentos-v1-verify"` verifies in
  the kernel.
- **Build-time signing:** `make sign` produces a signed image via a two-pass build.
- **Signed gate:** with `/boot.enforce` on the disk, the boot prints
  `[verify] /boot.enforce present; verifying image signature` followed by
  `[verify] enforced: signed image integrity OK`.
- **Tamper refusal:** flipping one byte anywhere in the signed region refuses the
  boot with `[verify] ENFORCED: signature mismatch; boot refused.`

### Milestone M evidence (v1.3)

- **COM1 RX interrupt:** UART IER enabled for RDA, PIC IRQ4 unmasked, console
  ring buffer captures bytes, `console_getc_nb()` exposes them non-blocking.
- **Shell @ pid 9:** spawned by the scheduler at boot, polls at 10 ms cadence,
  line editing with backspace, built-ins parsed in C (`help`, `ps`, `mem`,
  `echo`, `whoami`, `halt`).
- **Headless transcript:** `-serial pipe:` FIFOs with a concurrent reader.
  Typed `help`/`mem`/`whoami`/`echo hello-agentos-interactive`/`ps` produce:
  ```
  help    → command list
  mem     → [mem] frames used=308 total=4096
  whoami  → AgentOS shell — interactive console v1
  ps      → full agent table; shell pid 9 READY
  ```
- **SELFTEST regression:** still panics and halts cleanly on ring0 divide-by-zero.

### Milestone N evidence (v1.4)

- **Console RX path is finally exercised:** the shell accepts typed input and
  acts on it inside the live MyFS volume.
- **Write/read round-trip:** `echo shell-fs-works-42 > /notes/from-shell.txt`
  reported `wrote 18 bytes to /notes/from-shell.txt`; `cat` read back exactly
  `shell-fs-works-42`; `ls /notes` listed the file with its 18-byte size.
- **Delete:** `rm /notes/from-shell.txt` reported `removed`; a follow-up
  `ls /notes` showed only the demo files again.
- **Handoff:** the `INTERACTIVE=1` build prints
  `Demos complete; handing control to the shell.` when the supervisor exits.
- **SELFTEST regression:** still panics and halts cleanly on ring0 divide-by-zero.

### Milestone O evidence (v1.5)

- **Fresh 16 MiB format:** boot prints `formatted a new MyFS volume` and
  `free blocks: 32437, free inodes: 1023` (330 reserved blocks; 1024 inodes,
  `data_start = 330`).
- **Second-boot mount:** the same image mounts as an existing MyFS volume;
  journal and boot-counter paths unchanged.
- **Double-indirect tier:** a 192 KiB `/notes/big.dat` (384 blocks) is
  written and read back byte-exact — file blocks 140+ flow through the
  double-indirect map (`[fs] 192 KiB round-trip via double-indirect: ok`).
- **No leaks:** after unlinking big.dat, `delta=0` free blocks returned to
  the pool (direct + single-indirect + double-indirect tree all reclaimed).
- **Layout validation:** mount recomputes the v2 layout formula from the
  superblock and rejects anything inconsistent (or a v1 volume) — it
  auto-reformats instead of trusting it.
- **SELFTEST regression:** still panics and halts cleanly on ring0 divide-by-zero.

### Milestone P evidence (v1.6)

- **Admin verbs from the shell, on a live agent:** `pause 24` → `ps` shows
  `[agents] 24 age-hi PAUSED HIGH 0/inf 135/inf 27` with switches frozen
  while the rest of the system kept running; `resume 24` → `READY` again
  (switches climb to 37); `kill 24` → `pid 24 killed (a supervised
  component will restart)`.
- **Guard rails verified:** `pause 1` → `refuse: the idle task must stay
  runnable`; `kill xyzzy` → `usage: kill <pid>`; `pause 9999` →
  `no such agent (or already dead)`. sched.c additionally refuses
  self-targets and dead agents.
- **`sync`:** `[sync] filesystem committed` (fs_commit flushes the MyFS
  cache).
- **Supervision is honest:** pausing the watchdog-armed `svc-ok` froze it and
  the watchdog reaped it with `KILL_WATCHDOG` before `resume` ran — correct
  behaviour, documented in MILESTONE_P_PLAN.md. Non-watchdog agents
  (`age-hi/no/lo`) are the right interactive targets.
- **SELFTEST regression:** still panics and halts cleanly on ring0 divide-by-zero.

### Milestone Q evidence (release gate, `make verify`)

`tools/verify_all.sh` runs nine stages, all headless, all deterministic:

- **Normal build:** banner, fresh-volume format, paging, MyFS
  double-indirect round-trip, `delta=0` reclamation, demos complete,
  `FATAL=0`.
- **SELFTEST:** ring0 divide-by-zero → clean halt.
- **TAMPER two-boot:** boot #1 arms `/boot.enforce` (wrong baseline);
  boot #2 refuses with `ENFORCED: image is unsigned; boot refused.`
- **CRYPTOTEST KATs:** SHA-256 empty/abc/quick-brown-fox and RSA-2048
  all PASS, no FAILs.
- **Interactive operator session:** supervisor handoff, shell banner,
  `pause`/`resume`/`kill` accepted, `ps` shows PAUSED, idle-kill refused,
  garbage pid rejected, file management, `spawn`, `update status`, `dmesg`,
  `fsck`, `stat`, `uptime`, `sync` commits — all via a WSL-native FIFO.
- **Crash recovery (CRASHTEST two-boot):** journal replay + crashed file
  recovered byte-exact.
- **RAM-disk fallback:** boot with no drive → ram0, small layout, demos
  complete.
- **Signed boot end-to-end:** SIGN build → permissive boot → enforce armed
  → verified boot runs demos → one byte flipped → boot refused before
  demos.
- **Tree restore:** leaves a normal build + fresh 16 MiB disk.

Result: **green** (29/29 at release; **35/35** after R; **42/42** after S;
**43/43** after T; **50/50** after U; **56/56** after V added the
signed-boot stage; **61/61** after W; **62/62** after X; **66/66** after Y;
**69/69** after Z — 2026-11-14). Bugs found and fixed along the way: an
overly strict regex in stage 1, a stale shell-version assertion in stage 5,
unreachable "demos complete" on CRASHTEST boots, two signed-boot stage
assertions (wrong string for the interactive image; `grep` needed `-a`),
a pid collision (the gate's own kill removed the W target), the FNV
image-integrity hash drifting with every spawn/frame allocation (X),
hard-coded demo pids in stage 5 (now dynamic), the `audit-save` journal
rewrite stalling the slow guest past the kill window (moved last), and
a single-quoted `printf` with an unexpanded variable that reached the
guest verbatim (found via a new `DEBUG_GATE=1` transcript hook).

### Milestone R evidence (v1.7)

- **File management:** `touch` creates without truncating; `echo ... >>`
  appends (12 + 14 = 26 bytes across two runs; `cat` shows both lines);
  `cp` copies chunked (`copied 26 bytes`); `mv` moves and removes the
  source. Round-trip verified byte-exact.
- **Spawn from the console:** `spawn 1` → `spawned ring3-a pid=29
  (supervised)` — the agent prints its banner and exits cleanly; fully
  budget-limited and audited afterwards like any demo-spawned agent.
  `spawn 3` → rogue-mem points at kernel memory and follows the
  containment kill path exactly as in the F demos.
- **A/B update status:** `update status` → `active slot a`,
  `verify slot-a PASS`, `verify slot-b PASS`.
- **Release gate:** the interactive stage now covers all of the above;
  full matrix re-run green (**35/35**), SELFTEST passes.

### Milestone S evidence (v1.8)

- **Crash recovery is machine-checked:** `CRASHTEST=1` boots halt inside the
  fs commit path; the next boot prints `[fs] journal replay: 3 block(s)
  recovered` and `[fs] recovered /crash.txt: survived a crash`, and the
  crashed payload is byte-exact. The gate asserts both markers on every run.
- **`dmesg` works on a live system:** prints the bounded 32 KiB ring's tail
  (verified output: recent agents/audit lines), self-logs, ends with
  `[dmesg] end` in the interactive gate session.
- **SELFTEST regression:** still panics and halts cleanly on ring0 divide-by-zero.

### Milestone T evidence (v1.9)

- **Healthy volume audits clean:** after the full demo suite on a fresh
  16 MiB volume, `fsck` reports `13 used inodes, 57 referenced blocks,
  0 leaked block(s), 0 error(s)` → `fsck: clean`.
- **Detection is proven, not assumed:** the root inode's magic was
  deliberately bit-flipped on disk (`dd` at block 74); the next boot's
  `fsck` reports `root inode missing or not a directory`,
  `inode 1 marked used but unreadable`, counts the orphaned block as
  leaked, and prints `fsck: PROBLEMS FOUND`. The boot survives corruption.
- **Release gate** asserts `fsck: clean` on every run; full matrix green
  (**43/43**), SELFTEST passes.

### Milestone U evidence (v1.10)

- **ram0 fallback is machine-checked:** booting with no `-drive` detects
  `block device: ram0 (2048 KiB)`, formats the small layout
  (`free blocks: 3996, free inodes: 127` — the exact v1-derived layout,
  `data_start = 99`), passes the double-indirect round-trip, completes all
  demos, `FATAL=0`.
- **Both MyFS layouts now covered by the gate:** ATA 16 MiB (stage 1) and
  ram0 2 MiB (stage 7); stages renumbered to **8**; full matrix **50/50**.
- **`stat` / `uptime`** verified live in the interactive gate session.
- **SELFTEST regression:** still panics and halts cleanly on ring0 divide-by-zero.

### Milestone V evidence (v1.11)

- **The signed chain runs in `make verify`:** a signed `INTERACTIVE` image
  is built; boot #1 is permissive and the operator creates `/boot.enforce`
  from the shell; boot #2 prints `[verify] enforced: signed image
  integrity OK` and completes; then a single byte inside the signed region
  is flipped (`GDT loaded` string offset) and boot #3 is refused with
  `[verify] ENFORCED: signature mismatch; boot refused.` — never reaches
  the demos.
- **`make sign` now forwards `INTERACTIVE`** (was silently signing only
  the non-interactive configuration).
- **SELFTEST regression:** still panics and halts cleanly on ring0 divide-by-zero.

### Milestone W evidence (v1.12)

- **`inspect <pid>` works on a live agent:** full dump printed — state,
  priority, caps decoded (`CONSOLE|SLEEP|TOOL|MEMORY|ADMIN|HEARTBEAT`),
  tool_mask, quota vs used, steps, CPU budget, deadline, wait_ticks,
  switches/ticks, wake, heartbeat; refuses dead/unused pids.
- **`prio` works and is safe:** `prio 25 low` demotes a live agent — `ps`
  confirms `age-no READY LOW`; restore to NORMAL accepted; idle (pid 1),
  self, garbage arguments, and dead pids all refused.
- **Supervision preserved:** the gate re-routes its own kill test before
  invoking the W commands (the gate's pid-24 kill had been breaking the W
  assertions — caught by the gate, fixed by retargeting to pid 25).
- **Release gate:** re-run green (**61/61**), SELFTEST passes.

### Milestone X evidence (v1.13)

- **`verify status` works from the console:** prints image hash, persisted
  baseline (`/boot.verify`), match verdict, enforcement flag, and signature
  verdict — all read-only.
- **The command caught a real bug:** on a healthy boot it printed
  `match MISMATCH` — the FNV baseline could never match twice. Root cause:
  `.data` held `next_pid` (every spawn), the frame allocator's `free_extents`
  list and `free_extent_len` (every allocation/free). Every task spawn and
  every frame operation drifted the hash; the "baseline" had only ever been
  checked in the same instant it was written.
- **Fix verified end-to-end:** all mutable kernel state now lives in
  `.bss` (`frame_init()`; `next_pid`/`tick_hz` zero-init), so the signed and
  hashed region is byte-identical at every instant; interactive session
  prints `match yes`; K-demo enforcement fields stay `=1`; signed-boot flow
  (stage 8) stays green. Gate re-run green: **62/62**.
- **SELFTEST regression:** still panics and halts cleanly on ring0 divide-by-zero.

### Milestone Y evidence (v1.14)

- **A ring3 agent reads a file through the broker:** `filer` (role 11,
  mask `1<<10|1<<11`) calls `file.read` on `/notes/readme.txt` — the gate
  asserts the transcript prints `[filer] file.read ok (143 bytes, starts
  with A)`.
- **A ring3 agent writes a file through the broker:** `filer` then calls
  `file.write` on `/notes/from-agent.txt` (22 bytes) — transcript prints
  `[filer] file.write ok`; the file persists on the volume (fsck stays
  clean).
- **The capability gate denies without a mask bit:** `filer-denied`
  (role 12, mask 0) calls the same tool — transcript prints
  `[filer-denied] tool denied as expected`, audit shows
  `TOOL_DENIED 10`.
- **Brokered I/O is audited:** `TOOL_CALL 10 filer` recorded for the
  allowed calls.
- **Full matrix re-run green (66/66)** — the gate's pid targets are now
  discovered dynamically from `ps` (adding two F-phase agents shifted the
  aging-agent pids and broke the fixed-pid assertions), SELFTEST passes.

### Milestone Z evidence (v1.15)

- **Volume geometry from the console:** `fsinfo` prints block device
  (`ata0 (16384 KiB)`), MyFS version 2, total blocks 32768, inode count
  1024, `data start 330`, free blocks 32380, free inodes 1010.
- **Raw file bytes:** `hexdump /notes/readme.txt 48` prints offset | hex |
  `|ASCII|` gutter and decodes the file exactly (`AgentOS native storage is
  alive…`); `hexdump /boot.verify 16` shows the FNV baseline as hex-ASCII.
- **Audit flush on demand:** `audit-save` prints `[audit-save] wrote 256
  event(s) to /audit.log`.
- **Release gate:** re-run green (**69/69** — two more stage-5 checks);
  SELFTEST passes. The gate now also includes a `DEBUG_GATE=1` transcript
  dump for post-mortems.

### Milestone AA evidence (v1.16)

- **ACPI discovery:** boot log prints `SMP: MADT reports 2 CPU(s), LAPIC @
  0xFEE00000` for `qemu-system-x86_64 -smp 2`; the RSDP is found by its
  exact 8-byte signature `RSD PTR ` in the 0xE0000..0xFFFFF region and the
  RSDT/MADT pages (above the 32 MiB identity map) are mapped on demand by
  `paging_map_mmio()`.
- **AP startup:** `SMP: CPU 1 online (APIC id 1)`; the trampoline at
  physical 0x7000 moves the AP from real mode through a private flat GDT,
  protected mode, kernel paging, kernel IDT and a per-CPU TSS into
  `smp_ap_main()` after INIT + two SIPIs.
- **Per-CPU timers:** two `smp` samples 2 s apart report `2 CPU(s)
  detected, 2 online` and `cpu1 ... ticks=4738 -> 4970` (about 116 Hz);
  `cpu0` stays at `ticks=0` because the BSP keeps the PIT-driven scheduler.
- **No regressions:** no `FATAL` lines in either the 2-CPU or 1-CPU boot;
  `make verify-smp` reports **10 passed, 0 failed** and the main release
  gate stays **69 passed, 0 failed**.
- **Bounded scope:** shared kernel subsystems (scheduler, allocator,
  filesystem) remain BSP-owned; APs only touch their own state and LAPIC,
  so no locking or task migration is claimed.

---

**Summary:** AgentOS = AI-agent-first OS that fixes the five biggest gaps
(supervision, isolation, containment, memory, updates) that general-purpose OSes
do not address.
