# AgentOS Kernel

32-bit Multiboot kernel built from scratch. Runs entirely inside **QEMU** —
nothing is installed on or written to the Windows host.

## Status

| Milestone | Contents | Status |
|---|---|---|
| A | Toolchain + QEMU + boot to banner (VGA + serial) | ✅ done |
| B | GDT, IDT, PIC, PIT timer, paging | ✅ done |
| C | Tasks, preemptive scheduler, `int 0x80` syscalls | ✅ done |
| D | ATA block driver + journaled MyFS filesystem | ✅ done |
| E | Agent scheduler (lifecycle, budgets, kill policy) | ✅ done |
| F | Ring3 isolation, capabilities, tool broker, quotas | ✅ done |
| G | Crash containment (components, watchdog, quarantine, chaos) | ✅ done |
| H | Native agent memory (API, MyFS log, embedder, ranking, context) | ✅ done |
| I | Atomic updates + verified boot (read-only FS, verify, A/B slots, update) | ✅ done |
| J | Integration + hardening (end-to-end matrix, release) | ✅ done — v1.0 |
| K | v1.1 hardening (durable audit, enforcement, frame allocator, aging, 2nd window) | ✅ done — v1.1 |
| L | Signed boot (SHA-256, RSA-2048, build-time signer, boot gate) | ✅ done — v1.2 |
| M | Interactive input + shell (COM1 RX IRQ, ring buffer, built-ins) | ✅ done — v1.3 |
| N | Shell filesystem utilities (ls/cat/echo>/rm, MyFS-backed) | ✅ done — v1.4 |
| O | Larger MyFS (dynamic v2 layout, multi-block bitmaps, double-indirect, 16 MiB default) | ✅ done — v1.5 |
| P | Operator console (pause/resume/kill/audit/sync from the shell) | ✅ done — v1.6 |
| Q | Release verification gate (`make verify`) | ✅ done — tooling (no kernel change) |
| R | Operator console II (file management, spawn, update status) | ✅ done — v1.7 |
| S | Crash-recovery gate stage + `dmesg` boot log | ✅ done — v1.8 |
| T | MyFS `fsck` — read-only consistency auditor | ✅ done — v1.9 |
| U | RAM-disk fallback gate coverage + `stat`/`uptime` | ✅ done — v1.10 |
| V | Signed boot verified end-to-end in the release gate | ✅ done — v1.11 |
| W | `inspect` (agent deep-dive) + `prio` (live re-prioritize) | ✅ done — v1.12 |
| X | `verify status` + FNV same-instant tautology fixed | ✅ done — v1.13 |
| Y | Brokered file tools for ring3 agents (`file.read`/`file.write`) | ✅ done — v1.14 |
| Z | Operator forensics (`fsinfo`, `hexdump`, `audit-save`) | ✅ done — v1.15 |
| AA | SMP (ACPI MADT, LAPIC, AP trampoline, per-CPU timers) | ✅ done — v1.16 |

### Milestone B

- **GDT** — flat ring0 + ring3 segments and a TSS, CS/DS reloaded via far jump
- **IDT** — 32 CPU exception gates + 16 hardware IRQ gates
- **PIC** — IRQ0..15 remapped to vectors 32..47
- **PIT** — channel 0 at 100 Hz (10 ms tick)
- **Paging** — first 32 MiB identity-mapped, paging enabled
- **Exceptions** — faults reported (name, vector, err, EIP) and halted cleanly

### Milestone C

- **Tasks** — heap-allocated nodes in a circular list; 16 KiB kernel stacks
  allocated from the frame pool at spawn time
- **Scheduler** — preemptive round-robin, 50 ms quantum (5 ticks), idle fallback
- **Context switch** — `switch_context()` saves/restores eflags + callee
  registers, swaps stacks; new tasks start via `task_entry_trampoline`
- **Syscalls** — `int 0x80`, number in `eax`, args in `ebx/ecx/edx`
  - `1 SYS_WRITE` — print a string
  - `2 SYS_YIELD` — voluntarily give up the CPU
  - `3 SYS_EXIT`  — mark the task dead and schedule away
  - `4 SYS_GETPID` — return the task's PID
- **Atomic console** — output disables interrupts around each write so lines
  from different tasks never interleave

The original C demo (`alpha` cooperative, `beta` never-yielding) proved
preemption; it has been replaced by the supervised agent demo in Milestone E.

### Milestone D — storage

**Block layer (`block.c`)**

- One primary sector device with `read` / `write` / `flush`.
- Probes the primary-master ATA disk (LBA28, polled PIO, `0xE7` flush).
- Falls back to a 2 MiB RAM disk when QEMU is started without `-drive`.

**MyFS (`myfs.c`)** — v2 (v1.5): volume size comes from the block device;
layout is computed at format time and stored in the superblock. 512-byte
blocks; default disk image is **16 MiB** (`make disk`):

```
[0]              superblock (all layout offsets stored)
[1..64]          journal (header + 60 redo records)
[65..]           inode bitmap  - ceil(inode_count / 4096) blocks
[.. ..]          block bitmap  - ceil(total_blocks / 4096) blocks
[.. ..]          inode table   - inode_count/4 blocks
[.. ..]          data blocks   - everything else
```

`inode_count = clamp(total_blocks / 32, 128, 1024)`. The 16 MiB disk
(32768 blocks): 1024 inodes, inode table 256 blocks, block bitmap 8
blocks, `data_start = 330`. The 2 MiB RAM-disk fallback yields the same
v1 layout (128 inodes, data_start = 99).

- Inodes: 12 direct blocks + 1 single-indirect + 1 double-indirect block
  (16524 blocks / 8,460,288 bytes maximum per file).
- Mount validates the stored layout (offsets must match the version-2
  formula and fit the device) before trusting it; any mismatch — including
  a v1 volume — is auto-reformatted.
- Directories: 32-byte entries (`ino` + 28-byte name), 16 per block.
- API: `fs_init`, `fs_create`, `fs_mkdir`, `fs_unlink`, `fs_stat`,
  `fs_readdir`, `fs_open/read/write/seek/close`, plus free-space counters.
- 64-block write-back cache; all dirty blocks are committed together.

**Journaling**

1. write redo records to the journal
2. flush
3. write the journal header (the commit point)
4. flush
5. checkpoint records to their final blocks
6. flush
7. clear the journal header
8. flush

If power is lost after step 3, the next mount verifies the checksum and
replays the records, so the operation is all-or-nothing.

**Boot demo** (`kernel/kernel.c`)

- mounts (or formats) the volume and prints free blocks/inodes
- increments a persistent `/boot.count` file
- creates `/notes`, writes and reads back `/notes/readme.txt`
- writes/reads an 8 KiB `/notes/large.dat` through the indirect block
- creates and unlinks `/notes/temp.txt` to prove reclamation
- lists `/` and `/notes`
- if a crash-test file exists, prints its recovered contents

### Milestone E — agent supervision

**Scheduler policy (`sched.c`)**

- Fixed priorities **HIGH > NORMAL > LOW**, round-robin within a level.
- Lifecycle: `CREATED → READY → RUNNING → {AWAITING_TOOL, SLEEPING} → DEAD`
  or `KILLED` (`PAUSED` is defined for the future pause/resume syscalls).
- Per-agent limits: step budget, CPU-tick budget, absolute deadline in ms.
- `agent_step()` charges a step; exceeding the budget kills the agent.
- `agent_await_tool(id)` blocks until `agent_tool_done(id, value)` wakes it.
- `agent_sleep_ms(ms)` sleeps until an absolute PIT wake tick.
- The timer tick enforces CPU budgets and deadlines even while an agent is
  sleeping or waiting, so no agent can dodge its limits by blocking.
- `agent_dump()` prints the live task table (state, priority, steps, CPU,
  switches, kill reason).

**New syscalls**

- `5 SYS_AGENT_STEP` — charge one agent step (kills on overflow)
- `6 SYS_AGENT_AWAIT` — block until a tool id completes
- `7 SYS_TOOL_DONE` — wake every agent waiting on a tool
- `8 SYS_SLEEP` — sleep for N milliseconds
- `9 SYS_AGENT_DUMP` — print the live agent table
- `10 SYS_AUDIT_DUMP` — print the audit ring
- `11 SYS_HALT` — stop the machine
- `12 SYS_TOOL_CALL` — brokered tool invocation (F)
- `13 SYS_MEM_ALLOC` — allocate one quota-controlled heap page (F)

### Milestone G — crash containment

**Component supervisor (`component.c`)**

- Components are restartable agent specs: name, ring3 role, caps, tool mask,
  heap quota, restart limit, watchdog heartbeat.
- `component_poll()` detects a dead instance, reaps its task slot (freeing the
  private address space), counts the failure and either respawns or
  quarantines (restarts > limit).
- `KILL_REQUEST` via the supervisor forces a kill and drives the restart loop.

**Watchdog (`sched.c`, `caps.h`, `syscall.h/.c`)**

- Per-task `heartbeat_interval` / `heartbeat_deadline`; components opt in at
  spawn (`sched_set_heartbeat`).
- `14 SYS_HEARTBEAT` (cap `CAP_HEARTBEAT`) refreshes the deadline; the PIT tick
  kills a missed heartbeat with `KILL_WATCHDOG` — even while sleeping, so a hung
  component cannot dodge it by blocking.

**Recovery policy**

- restart up to `restart_limit`, then `COMPONENT_QUARANTINE` (audit `COMPONENT_START`,
  `COMPONENT_RESTART`, `COMPONENT_QUARANTINE`).

**G boot demo (after the F checkpoint)**

- registers `svc-ok` (heartbeats, healthy), `svc-fault` (always faults) and
  `svc-hang` (sleeps without heartbeat)
- force-kills `svc-ok` (`KILL_REQUEST`), observes restart (1/2) and health
- observes `svc-fault` quarantined after 3 failures (limit 2) and
  `svc-hang` quarantined after 3 watchdog kills (limit 2)

Verified evidence (logs `/tmp/agentos_g.log`, `/tmp/agentos_g2.log`): the full G audit
trail survived (`KILL_FAULT`, `KILL_WATCHDOG`, `KILL_REQUEST`, `COMPONENT_START`,
`COMPONENT_RESTART`, `COMPONENT_QUARANTINE` all present), `svc-ok` was killed and
restarted to pid 20, both bad components quarantined, and the supervisor dumped the
component table before halting. `SELFTEST=1` still reports the ring0 divide-by-zero
panic, so watchdog containment did not weaken the kernel panic path.

**Audit log (`audit.c`)**

- Fixed 256-entry ring buffer, IRQ-safe, allocation-free.
- Records `CREATED`, `STARTED`, `SLEEP`, `SLEEP_WAKE`, `AWAIT_TOOL`,
  `TOOL_DONE`, `EXIT`, and every kill reason (`KILL_STEP_BUDGET`,
  `KILL_CPU_BUDGET`, `KILL_TIMEOUT`).
- Each entry carries a sequence number, PIT tick, pid, event, argument, name.

**Boot demo — idle + 7 agents fills the task table**

| Agent | Priority | Policy | Expected result |
|---|---|---|---|
| `worker` | NORMAL | 12-step budget | exits cleanly after 12 steps |
| `stepper` | LOW | 5-step budget | killed on step 6 |
| `runaway` | HIGH | 30 CPU-tick budget | killed after monopolizing 300 ms |
| `waiter` | NORMAL | awaits tool 1 | woken by broker, exits cleanly |
| `broker` | NORMAL | 300 ms sleep | completes tool 1, wakes waiter |
| `sleepy` | NORMAL | awaits tool 99, 2.5 s deadline | killed by timeout |
| `supervisor` | HIGH | sleeps 1 s then 4 s | dumps agents + audit, then halts |

Verified evidence from one boot: `KILL_STEP_BUDGET` at step 6,
`KILL_CPU_BUDGET` at 30 ticks, `TOOL_DONE` followed by the waiter exiting,
`KILL_TIMEOUT` at tick 250, and 31 audit records. The HIGH runaway held the
CPU for its full budget before the NORMAL/LOW agents ran, confirming priority
ordering.

### Milestone F — isolation and capability sandbox

**Ring3 agents (`asm/user.asm`, `user/agent.asm`)**

- `user_enter()` loads ring3 data segments (`0x23`), builds the SS/ESP/EFLAGS/
  CS/EIP frame and `iret`s to CPL=3.
- `user/agent.asm` is assembled as a flat binary at `0x40000000`, embedded
  into the kernel with `incbin`, and copied into each agent's private code page.
- The TSS supplies `ss0`/`esp0`, so syscalls, interrupts and faults from ring3
  land on that agent's own 16 KiB kernel stack.

**Per-agent address spaces (`paging.c`, `frame.c`)**

- Kernel: first 32 MiB identity-mapped **supervisor-only** and copied into
  every agent page directory.
- Agent: four private 4 MiB windows (`0x40000000..0x40FFFFFF`, PDE 256..259),
  each with its own page table; heap overflows window by window on demand.
- Physical frames come from the 16–32 MiB reserved region; the extent
  allocator coalesces on free; reclaiming a dead task returns all of its frames.
- `schedule()` switches CR3 and the TSS `esp0` together with the saved stack.

**Capabilities and tools (`caps.h`, `tool.c`)**

- Per-agent capability bits: `CAP_CONSOLE`, `CAP_SLEEP`, `CAP_TOOL`,
  `CAP_MEMORY`, `CAP_ADMIN`; kernel threads get `CAP_ALL`.
- `SYS_TOOL_CALL(tool, arg)` requires `CAP_TOOL` **and** the matching
  `tool_mask` bit.
- Tools are pure broker functions: tool 1 = `arg*2+1`, tool 2 = `arg^0x5A5A`.
- Every denial is audited (`CAP_DENIED`, `TOOL_DENIED`).

**Pointer validation and fault containment**

- `SYS_WRITE` validates every byte of a ring3 string against the agent's own
  present user pages. A kernel pointer is rejected **before** the kernel reads
  it; the agent is killed with `KILL_BAD_POINTER`.
- A ring3 CPU exception reads CR2 (for #PF), prints a containment line, audits
  `KILL_FAULT`, and kills only that agent. Ring0 faults still panic.
- `SYS_HALT`, agent dumps and audit dumps require `CAP_ADMIN`.

**Heap quotas**

- `SYS_MEM_ALLOC` maps one zeroed user page at `heap_next`, increments
  `mem_pages_used`, and denies with `MEM_DENIED` once the agent's quota is hit.

**New syscalls**

- `12 SYS_TOOL_CALL` — brokered tool invocation
- `13 SYS_MEM_ALLOC` — allocate one quota-controlled heap page

**Boot demo — six ring3 agents after the E checks**

| Agent | Role | Caps | Expected result |
|---|---|---|---|
| `ring3-a` | tool + private data | CONSOLE, SLEEP, TOOL | tool 1 returns 41; data survives sleep |
| `ring3-b` | same virtual data address | CONSOLE, SLEEP | its own data survives sleep |
| `rogue-mem` | read `0x00100000` | CONSOLE | page fault; only it dies |
| `rogue-cap` | `SYS_HALT` | CONSOLE | `-1` + `CAP_DENIED` |
| `allocator` | 2-page heap quota | CONSOLE, MEMORY | two pages, then `MEM_DENIED` |
| `rogue-ptr` | kernel pointer to `SYS_WRITE` | CONSOLE | `KILL_BAD_POINTER` |

Verified evidence from one boot: both isolation lines, `tool broker result OK`,
`capability check denied the call`, `memory quota enforced after 2 pages`,
`KILL_FAULT` at `0x00100000`, `KILL_BAD_POINTER`, `CAP_DENIED`, `MEM_DENIED`,
and the kernel continued through the supervisor dump and clean halt.

`SELFTEST=1` still reports the ring0 divide-by-zero panic, so fault containment
did not weaken the kernel panic path.

QEMU does not exit on `SYS_HALT` (the CPU is halted with interrupts off), so
scripted runs use a timeout:

```bash
timeout 15 make run-disk
```

### Milestone I — atomic updates + verified boot

**Read-only system partition (phase I.1)**

- MyFS reserves the `/system/` namespace as read-only: create/mkdir/write/
  unlink are denied there; data paths (`/notes`, `/memories`, …) remain writable.

**Image verification (phase I.2)**

- `verify.c/.h` hashes the immutable kernel image region
  (`[__image_start, __verify_blob_start)` — .text + .rodata + .data; all
  mutable kernel state lives in .bss, so the region is byte-identical at
  every instant)
  with FNV-1a and matches it against `/boot.verify`; mismatch is detected.

**A/B boot slots (phase I.3)**

- `slot.c/.h` keeps two system-image slots (`/slot-a`, `/slot-b`); the active slot
  is marked in `/boot.slot`. Updates are staged into the inactive slot, verified
  by FNV-1a, and the marker flips only when verification passes (atomic switch /
  rollback).

**Update service (phases I.4/I.5)**

- `update.c/.h` stages an update image, verifies it, and flips the marker — any
  failure leaves the previous slot active. The demo shows a corrupted update being
  rejected and a clean one being applied.

Verified evidence (logs `/tmp/agentos_i1.log` … `/tmp/agentos_i4.log`):

```
[I] sys_create_denied=1  sys_unlink_denied=1  data_write=1
[I] verify_match=1  verify_tamper_detected=1  verify_restored=1
[I] slot_switch=1  slot_tamper_blocked=1  slot_reswitch=1
[I] update_apply=1  update_bad_apply=0  update_rollback_held=1
```

## Requirements (inside WSL Ubuntu)

`gcc`, `nasm`, `make`, `ld`, `qemu-system-x86_64`, `qemu-img`

## Build

```bash
cd /mnt/c/Users/USer/OneDrive/Desktop/agentos/kernel
make
```

## Run

RAM disk (fresh volume every boot):

```bash
make run
```

Persistent 16 MiB disk (`build/disk.img`):

```bash
make run-disk
```

With a QEMU window (VGA text output), add `-vga`:

```bash
make run-vga
make run-disk-vga
```

`make clean` deletes `build/`, including the disk image.

## Verify

```bash
make verify    # bash ../tools/verify_all.sh
```

One command, whole headless regression matrix (run inside WSL Ubuntu):

1. normal build + fresh-disk boot (banner, MyFS double-indirect round-trip,
   `delta=0`, demos complete, `FATAL=0`)
2. SELFTEST ring0 divide-by-zero → clean halt
3. TAMPER=1 two-boot refusal (`/boot.enforce` armed wrong → next boot
   refused by the verified-boot gate)
4. CRYPTOTEST SHA-256 + RSA-2048 known-answer tests
5. INTERACTIVE=1 FIFO-driven operator session (pause/resume/kill/audit,
   file management, `spawn`, `update status`, `dmesg`, `fsck`, `stat`,
   `uptime`, `verify`, `inspect`, `prio`, `sync`; agent pids discovered
   from `ps` dynamically)
6. CRASHTEST=1 two-boot journal replay (crash → recover byte-exact)
7. RAM-disk fallback boot (no `-drive`): ram0, small layout, demos complete
8. signed boot end-to-end (arm → enforce → verified boot → tamper refusal)
9. tree restored to a normal build with a fresh 16 MiB disk

Prints `AgentOS verification gate: 69 passed, 0 failed` on success and exits
non-zero otherwise. See `MILESTONE_Q_PLAN.md` (and S/R/T/U/V/W/X/Y/Z for the additions).

### Persistence test

```bash
make disk
make run-disk     # first boot: formats, counter = 1
make run-disk     # second boot: mounts, counter = 2
```

### Crash-recovery test

```bash
# build the kernel that halts after committing the journal
make clean && make CRASHTEST=1
make run-disk     # prints "SIMULATED CRASH: ... checkpoint skipped"

# back up the crashed image, then rebuild normally
cp build/disk.img /tmp/agentos_disk_crashed.img
make clean && make
cp /tmp/agentos_disk_crashed.img build/disk.img
make run-disk     # prints "journal replay: N block(s) recovered"
```

The recovered file `/crash.txt` contains `survived a crash`.

### Self-test: exception path

```bash
make clean && make SELFTEST=1
make run
```

Expected tail:

```
[selftest] triggering divide-by-zero...

[AgentOS] FATAL: Divide-by-zero (#0)  err=0x00000000  eip=0x...
[AgentOS] System halted.
```

Rebuild normally (`make clean && make`) afterwards.

## Layout

```
boot/boot.asm        Multiboot header, BSS zeroing, stack, entry
asm/gdt_flush.asm    lgdt + segment reload
asm/idt_load.asm     lidt
asm/isr.asm          32 exception + 16 IRQ stubs + int 0x80, stub tables
asm/switch.asm       context switch + new-task trampoline
asm/user.asm         user_enter(): load ring3 segments, iret to CPL=3
asm/user_blob.asm    incbin the flat ring3 agent image
user/agent.asm       ring3 test agent roles (tool, private data, rogues, allocator, svc-*)
kernel/kernel.c      kernel_main, E demo, F isolation demo, G crash demo, fs demo
console.c/.h         VGA text + COM1 serial, dec/hex printing
gdt.c/.h             flat 32-bit GDT + ring3 segments + TSS
idt.c/.h             IDT + registers_t frame layout
interrupts.c         dispatcher: syscall / ring3 kill vs ring0 panic / IRQs
pic.c/.h             8259 remap / mask / ack
timer.c/.h           PIT channel 0 + tick counter
paging.c/.h          kernel identity map + per-agent user address spaces
frame.c/.h           extent-coalescing physical frame allocator (16–32 MiB)
caps.h               capability bits checked at the syscall gate
sched.c/.h           agent table, priorities, budgets, waits, CR3/TSS switch
audit.c/.h           IRQ-safe 256-entry agent event ring
syscall.c/.h         int 0x80 dispatch, caps, pointer validation, wrappers
tool.c/.h            brokered side-effect-free tool functions
component.c/.h       restartable component supervisor (restart / quarantine)
memory.c/.h          native agent memory store / embed / query / context
verify.c/.h          image integrity (FNV-1a) + baseline in /boot.verify
slot.c/.h            A/B boot slots (stage / verify / atomic switch)
update.c/.h          update service: stage -> verify -> switch (or rollback)
sha256.c/.h          freestanding SHA-256 (FIPS 180-4), known-answer tests
rsa.c/.h             freestanding RSA-2048 verify (64-limb little-endian)
rsa_test_vectors.h   embedded RSA-2048 signature test vectors (KAT)
verify_signed.c/.h   signed-boot verifier (SHA-256 + RSA-2048 over image)
shell.c/.h           interactive shell task (built-ins, line editing)
block.c/.h           block-device abstraction + RAM-disk fallback
ata.c/.h             ATA PIO (primary master, LBA28)
myfs.c/.h            MyFS: inodes, directories, bitmaps, journal, file API
linker.ld            load at 1 MiB, exports __image_start/__data_start/__bss_start/__verify_blob_start
Makefile             build + sign + agent blob + run/disk/crash/self-test targets
```

## Notes / known limits

- Every user agent gets **four** 4 MiB virtual windows (`0x40000000..0x40FFFFFF`,
  PDE 256..259, one page table each). Heap pages spill from the first window
  (after `USER_HEAP_LIMIT`) into the later windows automatically; frames are
  drawn from the 4096-frame pool.
- Physical memory for user pages is managed by an extent allocator with
  coalescing over the 16–32 MiB reserved region (first-fit over extents, with
  merging on free).
- Agents share the read-only code page contents but not the physical page:
  each gets its own copy of `agent.bin`. The code is currently one page.
- The tool broker is synchronous and pure. Long-running or blocking tools will
  move behind the `SYS_AGENT_AWAIT`/`SYS_TOOL_DONE` pair once real I/O tools
  exist.
- `PAUSED` is implemented end-to-end: `SYS_AGENT_PAUSE(17)` / `SYS_AGENT_RESUME(18)`
  with `CAP_ADMIN`, gate-audited, demonstrated pausing/resuming a live agent.
- A ring3 fault is contained (agent killed via `KILL_FAULT`) and has a
  recovery policy: the component supervisor respawns the agent, or quarantines
  it after the restart limit. Watchdog heartbeats (`KILL_WATCHDOG`) back the
  recovery for hung components.
- Filesystem calls disable interrupts while a transaction is open, so they are
  atomic with respect to the scheduler but not yet suitable for long
  concurrent I/O. A filesystem service will own them in a later milestone.
- MyFS v2 is a dynamic volume (up to the device's capacity; 16 MiB by
  default) with a double-indirect tier (~8.1 MiB per-file ceiling), but
  still no permissions/ownership; namespaces arrive with F4.5.
- ATA support is polled PIO, primary master only.
- The scheduler mixes fixed priorities with aging: effective priority =
  `min(priority + waiting_ticks/50, HIGH)`. LOW agents no longer starve.
- The audit ring keeps the most recent 256 events; `/audit.log` is a bounded
  (rotates at 60 KiB), durable evidence trail on disk, survives reboots.
- Boot-time verified boot is enforced when `/boot.enforce` exists (image hash
  mismatch → boot refused). Create the flag to opt in; removing it (or
  reimaging) opts out. The normal boot ships permissive.
- Wake-ups are noticed on timer ticks, so an await/sleep wake can take up to
  one 50 ms quantum to be scheduled.
- Kernel is 32-bit, single CPU (SMP is out of scope for this line of work).

## v1.0 — Released (milestone J complete)

AgentOS v1.0 builds and boots end-to-end: boot, scheduler, isolation, journaled
filesystem, agent supervision, containment (fault/watchdog/chaos/quarantine),
native memory, verified boot, A/B atomic updates.

The end-of-boot integration matrix prints:

```
[J] fs_boot_count_ok=1   (storage milestone persisted)
[J] mem_memory_ok=1      (native memory reload across boots)
[J] image_verify_ok=1    (verified-boot baseline present)
[J] slot_active_ok=1     (A/B slot marker valid)
[J] components_registered=1
[supervisor] All milestone demos complete; halting.
```

## v1.1 — Released (milestone K complete)

Hardening over v1.0 (all K1..K5 + limitation fixes verified in QEMU; SELFTEST
regression passes):

- Heap-allocated task table (cap removed); kernel stacks from the frame pool
- Durable, bounded audit log (`/audit.log`, rotates at 60 KiB)
- Boot-time verification gate: `/boot.enforce` refuses mismatched images
  (TAMPER-armed boot proves refusal)
- Extent-coalescing physical frame allocator (16–32 MiB, 4096 frames)
- Fair-share aging scheduler (LOW agents no longer starve)
- Four 4 MiB user windows per agent (PDE 256..259); heap auto-spills
  window-by-window on demand
- `PAUSED` lifecycle end-to-end: `SYS_AGENT_PAUSE(17)` /
  `SYS_AGENT_RESUME(18)` (CAP_ADMIN), with demo proving freeze/resume/kill

## v1.2 — Released (milestone L complete)

Signed boot — the kernel image is cryptographically signed at build time and
refused on tamper:

- `sha256.c` — freestanding SHA-256 (FIPS 180-4), known-answer tests pass
- `rsa.c` — freestanding RSA-2048 verify (64-limb schoolbook, audit-friendly)
- `make sign` — two-pass build: signer reads the image pre-`.verify_blob`,
  signs its SHA-256 with RSA-2048, then re-links embedding
  magic|n|e|sig into `.verify_blob`
- Boot gate: `/boot.enforce` on disk → `[verify] enforced: signed image
  integrity OK` on match; any 1-bit flip anywhere before `.verify_blob` →
  `[verify] ENFORCED: signature mismatch; boot refused.`

## v1.3 — Released (milestone M complete)

Interactive shell — input finally flows into the system:

- COM1 RX interrupt path (`IRQ4` → `pic_unmask(4)`, `console_rx_push`) with
  a 64-byte RX ring in `console.c`
- `console_getc_nb()` — non-blocking reads for shell polling
- `shell.c` — interactive console task: line editing, backspace, built-ins
  `help/ps/mem/echo/whoami/halt`
- `INTERACTIVE=1` build → supervisor hands over to the shell at the end of
  demos; headless test drives it over `-serial pipe:` FIFOs (`help`, `ps`,
  `mem`, `echo`, `whoami` all verified interactively)

## v1.4 — Released (milestone N complete)

Filesystem built-ins — the shell reads and writes the MyFS volume:

- command dispatcher + tokeniser rewrite (`shell.c`), `>` redirect detection
- `ls [path]` — `fs_readdir` loop with `[file]`/`[dir ]` and sizes
- `cat <file>` — open/read/close over MyFS
- `echo TEXT > FILE` — fresh-file overwrite (`fs_unlink` + `fs_create`) so no
  stale tail bytes survive an overwrite; reports bytes written
- `rm <file>` — `fs_unlink`
- verified headlessly over `-serial pipe:` FIFOs on a fresh disk:
  write → read-back → list → delete round-trip on `/notes/from-shell.txt`,
  with the `INTERACTIVE=1` supervisor handoff printing
  `Demos complete; handing control to the shell.`

## v1.5 — Released (milestone O complete)

Larger MyFS — the volume finally scales with the disk, and files can span
it:

- v2 on-disk format: layout computed at format time from `block_count()`
  (ATA IDENTIFY words 60-61), stored in the superblock; `MYFS_VERSION = 2`
- multi-block bitmaps: block bitmap spans `ceil(total_blocks/4096)` blocks
  (8 blocks on a 16 MiB disk), inode bitmap spans `ceil(inode_count/4096)`
- `inode_count = clamp(total_blocks / 32, 128, 1024)`; 1024 inodes on
  16 MiB (`data_start = 330`); the 2 MiB RAM-disk fallback keeps the exact
  v1 layout
- mount validates the stored layout formula before trusting it; any
  mismatch (including a v1 volume) is auto-reformatted
- double-indirect block tier: 12 direct + 128 single + 128x128 double =
  16524 blocks (~8.1 MiB) per file; unlink walks and frees the whole tree
- boot demo: 192 KiB `/notes/big.dat` written in 8 KiB chunks, byte-exact
  read-back verification, then unlinked — `delta=0` free blocks returned
- `make disk` now creates a **16 MiB** image (`qemu-img create … 16M`)
- verified: fresh-format boot (`free blocks: 32437`), second-boot mount of
  the same image, journal replay unchanged, SELFTEST regression passes,
  interactive shell round-trip on the 16 MiB volume

## v1.6 — Released (milestone P complete)

Operator console — the shell can now administer agents, not just watch them:

- `pause <pid>` / `resume <pid>` — `agent_pause`/`agent_resume`; PAUSED-only
  resume; idle and self refused by the shell and by sched.c guards
- `kill <pid>` — `agent_kill_pid(pid, AUDIT_KILL_REQUEST, 0xBEEF)`; idle
  (pid 1) refused shell-side; supervised components restart per policy
- `audit [n]` — prints the last n audit-ring events (cap 32) in
  `seq tick pid event arg name` form
- `sync` — `fs_commit()`; flushes the MyFS cache to disk
- verified live on `age-hi` (HIGH aging agent): PAUSED in `ps` with switches
  frozen, resumed to READY, then killed; refusal paths tested; SELFTEST
  regression passes
- operator note: paused components cannot heartbeat, so watchdog-armed
  agents (`svc-ok`) are reaped by `KILL_WATCHDOG` while paused — intended
  behaviour, documented in MILESTONE_P_PLAN.md

## v1.7 — Released (milestone R complete)

Operator console II — file management and agent spawning from the console:

- `touch <file>` — create if missing (never truncates)
- `echo ... >> <file>` — append redirect (creates if missing)
- `cp <src> <dst>` — 512-byte chunked copy, fresh-file destination
- `mv <src> <dst>` — copy + unlink; partial failure reported on read-only sources
- `spawn <role>` — launch a supervised ring3 agent, same roles/caps as the
  demos (`1 ring3-a` / `2 ring3-b` / `3 rogue-mem` / `5 allocator` /
  `10 window2`); prints the pid; containment + audit apply identically
- `update status` — read-only A/B report: active slot, FNV verify per slot
- `tools/verify_all.sh` stage 5 extended to cover all of it; full matrix
  re-run green (**35/35**); SELFTEST regression passes

## v1.8 — Released (milestone S complete)

Crash recovery is now machine-checked, and the boot log is observable:

- `klog.c` — bounded **32 KiB** mirror of everything `console_write`/
  `console_putc` emit; drops oldest on overflow; no allocation
- `dmesg [n]` — shell command: print the last n bytes (default 1024, cap
  32768) of the kernel log; shows the recent agents/audit output live;
  ends with `[dmesg] end`
- gate stage 6 — `CRASHTEST=1` two-boot journal replay: boot #1 halts
  inside the fs commit path (`SIMULATED CRASH`); boot #2 prints
  `journal replay` and `recovered /crash.txt: survived a crash` — asserted
  on every `make verify` run (stages renumbered to **7**; gate now **42/42**)
- honest scope note: `dmesg` shows the *recent* tail, not an archive — the
  full boot log is only available over the serial FIFO
- SELFTEST regression passes

## v1.9 — Released (milestone T complete)

`fsck` — a read-only consistency auditor for MyFS, callable from the console:

- walks every inode (bitmap ↔ table agreement, magic/type validity)
- walks every block-tree pointer (direct / single-indirect / double-indirect):
  range check, allocation-bit check, cross-link detection
- reserved-region invariant (all bits below `data_start` must be set)
- leak detection: allocated bits no inode references
- directory audit: dirents must reference live, used inodes; orphan check —
  used inodes no directory references
- never writes, never repairs — audit only; prints `fsck: clean` or a full
  error report
- **detects planted corruption:** root inode magic bit-flipped on disk →
  fsck pinpoints `root inode missing or not a directory`, counts the
  orphaned block as leaked, reports `PROBLEMS FOUND`; the boot survives
- verified clean on a healthy 16 MiB volume after the full demo suite
  (`13 used inodes, 57 referenced blocks, 0 leaked, 0 errors`)
- release gate asserts `fsck: clean` on every run; full matrix **43/43**;
  SELFTEST passes

## v1.10 — Released (milestone U complete)

RAM-disk fallback coverage — the gate now proves *both* MyFS universes:

- new gate stage 7/8: boot with **no** `-drive`; the block layer falls back
  to `ram0` (2 MiB, 4096 blocks); asserts `block device: ram0`, fresh small
  volume format (`free blocks: 3996, free inodes: 127`, `data_start = 99`),
  double-indirect round-trip, demos complete, `FATAL=0`
- stages renumbered to **8**; full matrix **50/50** green; SELFTEST passes
- `stat <file>` — inode/type/size/blocks (files and directories)
- `uptime` — seconds + ticks since boot (`timer_ticks()`)

## v1.11 — Released (milestone V complete)

Signed boot, verified end-to-end by the release gate:

- new gate stage 8/9: `make sign INTERACTIVE=1` (two-pass signed image)
- boot #1 permissive; the operator creates `/boot.enforce` from the shell
- boot #2 — `[verify] enforced: signed image integrity OK` — demos complete
- one byte flipped in the signed region (`GDT loaded` string offset) →
  boot #3 refused with `signature mismatch; boot refused.` before any demo
  runs
- `make sign` now forwards `INTERACTIVE` (was silently signing only the
  non-interactive configuration)
- stages renumbered to **9**; full matrix **56/56** green; SELFTEST passes

## v1.12 — Released (milestone W complete)

Agent inspection + live re-prioritization from the console:

- `inspect <pid>` — full per-agent dump: state/prio, caps decoded to names
  (`CONSOLE|SLEEP|…`), tool_mask, memory quota vs used, step budget, CPU
  budget, deadline, wait_ticks, switches/ticks, wake/heartbeat; refuses dead
  pids
- `prio <pid> <low|normal|high>` — `agent_set_priority()`: refuses idle,
  caller, dead agents; resets aging; audits as `AUDIT_AGENT_PRIO`
- gate stage 5 extended; the gate's own kill test had to be retargeted
  (pid 24 → 25) after the first version failed — caught and fixed by the
  gate; full matrix **61/61** green; SELFTEST passes

## v1.13 — Released (milestone X complete)

Boot-chain integrity, from the console — and the biggest bug this project
has shipped a fix for in public:

- `verify status` — read-only: image hash vs `/boot.verify` baseline, match
  verdict, `/boot.enforce` flag, signature verdict. All from existing
  internals; nothing it prints goes unverified itself.
- **The bug it exposed:** the FNV `verify_compute()` hashed `[_start,
  __bss_start)` — over `.data`. `.data` held `next_pid` (every spawn),
  `free_extents` and `free_extent_len` (every allocation/free), `tick_hz`.
  Every task spawn and frame operation drifted the hash; the "baseline" had
  only ever been checked in the same instant it was written (self-referential,
  never a cross-time identity).
- **Fix:** `frame_init()` + `next_pid`/`tick_hz` zero-initialized → all
  mutable kernel state in `.bss`; `.data` holds only the static ISR/IRQ stub
  tables (never written). Hash covers `[__image_start, __verify_blob_start)`,
  byte-identical at every instant; interactive session prints `match yes`,
  K-demo enforcement stays `=1`, stage 8 signed-boot flow unchanged.
- gate re-run green: **62/62**; SELFTEST passes

## v1.14 — Released (milestone Y complete)

Brokered file tools for ring3 agents — the agent-first storage gap is closed:

- **tool 10 `file.read` / tool 11 `file.write`** — brokered through the same
  capability gate as every other side effect: `CAP_TOOL` + per-agent
  `tool_mask`, all requests validated against the *caller's own* address
  space (an agent can never touch foreign memory), `/system/` stays
  read-only via the MyFS layer, fresh-file semantics on writes, 4096-byte cap,
  every call audited (`AUDIT_TOOL_CALL`/`AUDIT_TOOL_DENIED`)
- new ring3 role 11 `filer` (mask `1<<10|1<<11`): reads `/notes/readme.txt`
  (143 bytes, verified `A`), writes `/notes/from-agent.txt` — transcript:
  `file.read ok (143 bytes, starts with A)` + `file.write ok`
- new ring3 role 12 `filer-denied` (mask 0): same call → `tool denied as
  expected`, audit `TOOL_DENIED 10`
- gate stage 1 asserts all markers on every run; the gate's stage-5 pid
  targets are now discovered dynamically from `ps` (the two new F-phase
  agents shifted all downstream pids — found and fixed); full matrix
  **66/66** green; SELFTEST passes

## v1.15 — Released (milestone Z complete)

Operator forensics — the console can now inspect raw storage artifacts:

- `fsinfo` — volume geometry: block device (+ capacity), MyFS version,
  total blocks, inode count, `data_start`, free blocks/inodes (backed by
  `fs_volume_info()`; read-only, locked)
- `hexdump <file> [n]` — offset | hex bytes | ASCII gutter; 128-byte
  default, 1024 cap; verified decoding `/notes/readme.txt` byte-for-byte
  (`41 67 65 6e 74 4f 53…` = "AgentOS…") and `/boot.verify` (FNV baseline
  as hex-ASCII text)
- `audit-save` — flushes the in-memory audit ring to `/audit.log` via
  `audit_persist()`; verified `[audit-save] wrote 256 event(s) to /audit.log`
- gate stage 5 extended to assert all three; **69/69** green; SELFTEST
  passes; gate gained a `DEBUG_GATE=1` transcript-dump hook for post-mortems

## v1.16 — Released (milestone AA complete)

SMP — multi-core boot with per-CPU LAPIC timers, without disturbing the
single-CPU agent scheduler:

- **Discovery:** ACPI RSDP (`RSD PTR ` in the 0xE0000..0xFFFFF ROM region)
  → RSDT → MADT (`APIC`). Enabled processor entries and the LAPIC address
  are parsed; up to 4 CPUs are supported. Missing tables fall back cleanly
  to a 1-CPU boot.
- **Mapping:** ACPI tables live above the 32 MiB identity map, so
  `paging_map_mmio()` installs supervisor-only identity mappings for each
  4 MiB region on demand (8 spare page tables), including the LAPIC at
  `0xFEE00000`.
- **AP startup:** a 4 KiB flat trampoline is copied to physical `0x7000`
  and entered at SIPI vector `0x07`. The AP enables A20, loads a private
  flat GDT, switches to protected mode with the kernel page directory,
  loads the kernel IDT, installs its own TSS and calls `smp_ap_main()`.
  INIT + two SIPIs are sent through the BSP LAPIC with a bounded wait.
- **Per-CPU state:** each CPU has an `online` flag, APIC id, tick counter
  and idle work counter. Only the owning CPU writes its counters; the AP
  increments `online_count` itself once it reaches `smp_ap_main()`.
- **AP timer:** the AP programs its local APIC timer (divide 128, periodic,
  vector `0x40`) and uses `sti; hlt` in its idle loop. Vector `0x40` is
  dispatched directly in `isr_handler()`; it writes the LAPIC EOI and bumps
  that CPU's tick counter. The BSP LVT timer stays masked — the PIT still
  drives the scheduler.
- **`smp` console command:** CPU count, online count and per-CPU APIC id,
  status, ticks and work.
- **`make run-smp`** — headless QEMU boot with `-smp 2`.
- **`make verify-smp`** — new 10-check headless gate: MADT sees 2 CPUs,
  AP answers the SIPI, console reports 2/2 online, AP ticks increase
  between two samples, single-CPU fallback stays FATAL-free, and the normal
  build is restored. Observed `ticks=4738 -> 4970` at ~116 Hz.
- Full main gate remains **69/69** green; SELFTEST passes.

**Deliberate scope:** the BSP keeps the scheduler, frame allocator and
filesystem. No shared kernel locking or task migration is added yet, so
APs do not run agent workloads.
