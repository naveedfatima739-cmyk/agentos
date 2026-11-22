# AgentOS

**A from-scratch operating system that treats AI agents as first-class workloads.**

AgentOS is a 32-bit Multiboot kernel plus an agent runtime, built entirely in
WSL Ubuntu and tested only inside QEMU. Nothing is installed on, or written to,
the Windows host. Version **v1.16**.

Repository: `naveedfatima739-cmyk/agentos` (private)

---

## 1. What it does

Normal operating systems treat an AI agent as just another process. AgentOS
gives agents a native runtime: they are supervised, isolated, capability-limited,
memory-backed, crash-contained, and auditable. If an agent faults or hangs, only
that agent is affected; the supervisor restarts it or quarantines it.

Design goals (all verified):

1. Agent-first scheduling with step/CPU budgets, deadlines, priorities and audit.
2. Ring3 isolation with per-agent page directories and capability checks.
3. Crash containment — watchdog + restart/quarantine policy, no whole-system panic.
4. Native agent memory service (store / embed / rank / context injection).
5. Atomic updates and verified boot (FNV-1a, SHA-256, RSA-2048, A/B slots).
6. Journaling filesystem with crash replay, `fsck`, and a RAM-disk fallback.
7. SMP: multi-core boot via ACPI MADT, per-CPU stacks/TSS and LAPIC timers.
8. Interactive operator console with 31 commands for live administration.

---

## 2. Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│  OPERATOR CONSOLE (COM1 serial + VGA)                           │
│  shell.c: help ps mem ls cat echo rm touch cp mv spawn update   │
│           dmesg fsck stat uptime smp inspect prio verify fsinfo │
│           hexdump audit-save pause resume kill audit sync       │
│           whoami halt                                           │
├─────────────────────────────────────────────────────────────────┤
│  AGENT RUNTIME (ring3)                                          │
│  lifecycle · step/CPU budgets · deadlines · tool broker         │
│  capability gate · heap quotas · memory service · supervisor    │
│  watchdog · restart/quarantine · audit ring                     │
├─────────────────────────────────────────────────────────────────┤
│  CORE KERNEL (ring0)                                            │
│  GDT/TSS · IDT (32 exceptions + 16 IRQs + vector 0x40 + 0x80)   │
│  PIC · PIT · LAPIC/AP trampoline · per-CPU stacks/TSS/ticks     │
│  paging · extent frame allocator · preemptive aging scheduler   │
│  context switch · syscall dispatch + pointer validation         │
├─────────────────────────────────────────────────────────────────┤
│  STORAGE & SECURITY                                             │
│  ATA PIO (LBA28) / ram0 · MyFS v2 journaling inode FS · fsck    │
│  block cache · FNV baseline · SHA-256 · RSA-2048 · A/B slots    │
├─────────────────────────────────────────────────────────────────┤
│  BOOT: Multiboot 1 header → load at 1 MiB → kernel_main()       │
└─────────────────────────────────────────────────────────────────┘
```

**Privilege model:** kernel runs in ring0; agents run in ring3 with their own
page directory and four 4 MiB virtual windows. All side effects cross the
`int 0x80` gate, where capability bits and pointers are checked before a
brokered tool runs. A ring3 fault kills only the offending agent; a ring0 fault
produces a clean FATAL halt with register dump.

**Verification model:** a 9-stage, fully headless QEMU gate (`make verify`)
boots ~15 machine images and machine-checks the output. It deliberately builds
fault-injection variants (divide-by-zero, tampered image, crashed journal,
wrong signature) and asserts the OS refuses or recovers correctly.

---

## 3. Technology stack

| Layer | Used |
|---|---|
| Kernel language | C11, freestanding (`-m32 -ffreestanding -fno-builtin`) |
| Assembly | NASM (32-bit ELF stubs + flat-binary ring3 agent) |
| Build | GNU Make, GCC 32-bit, GNU `ld`, NASM |
| Emulator | QEMU (`qemu-system-x86_64`, `qemu-img`), 128 MiB, headless serial |
| Host | Windows 10/11 + **WSL Ubuntu** (no host writes) |
| Filesystem | MyFS — custom inode/redo-log filesystem, written from scratch |
| Crypto | In-tree SHA-256, RSA-2048 verify, FNV-1a (no external libraries) |
| Scripting | Bash (test gate, demos), Python 3 (image signer, RSA key tool) |
| Reports | HTML/CSS → PDF via headless Chrome; screenshots in PNG |
| VCS | Git + GitHub CLI (`gh`) |

**No frameworks or external libraries are used.** There is no libc, no
`libm`, no third-party crypto, no bootloader package — every subsystem is
implemented in this repository. That is the point of the project.

---

## 4. Feature list (all verified in QEMU)

### Kernel core
- Multiboot 1 boot, VGA text + COM1 serial console, BSS zeroing
- GDT with ring0/ring3 segments and TSS; IDT with 32 exception + 16 IRQ stubs
- 8259 PIC remap, PIT at 100 Hz, preemptive timer scheduling
- 32 MiB identity map, per-agent address spaces, four 4 MiB user windows
- Extent-coalescing physical frame allocator (4096 frames, first-fit + merge)
- Heap-allocated task table (no fixed task cap), kernel stacks from frame pool
- Round-robin scheduler with **aging** — LOW agents cannot starve
- Clean fault reporting: ring3 fault → kill agent; ring0 fault → FATAL halt

### SMP (multi-core)
- ACPI discovery: RSDP → RSDT → MADT (`APIC`) processor/LAPIC entries
- LAPIC MMIO mapped on demand above the identity-mapped 32 MiB
- Real-mode AP trampoline at physical `0x7000`: A20, private flat GDT,
  protected mode, paging, kernel IDT, per-CPU TSS, then `smp_ap_main()`
- INIT/SIPI startup with bounded wait; up to 4 CPUs
- Per-CPU online flag, APIC id, tick counter and idle work counter
- AP LAPIC timer on vector 0x40 (periodic, divide 128); BSP keeps PIT IRQ0
- `smp` console command: CPU count, online count and per-CPU counters
- Deliberate scope: BSP keeps the scheduler/allocator/FS; no shared locking yet

### Agent runtime
- Lifecycle: create, run, pause, resume, sleep, wait, kill
- Step budgets, CPU budgets, deadlines, watchdog heartbeats
- Capability bits (`CAP_CONSOLE`, `CAP_SLEEP`, `CAP_TOOL`, `CAP_MEMORY`,
  `CAP_ADMIN`, `CAP_HEARTBEAT`) enforced at `int 0x80`
- Tool broker for brokered side effects, including audited `file.read` /
  `file.write` for ring3 agents (tools 10/11)
- Heap quotas; per-agent private page directories; ring3 page-fault containment
- Component supervisor: restart on crash, quarantine after N failures
- 256-entry in-kernel audit ring, persisted to `/audit.log` (60 KiB rotation)

### Native agent memory
- `store` / `retrieve` API backed by an on-disk MyFS log
- Pluggable embedding interface, query ranking, context injection into
  `agent_step`; per-agent namespaces

### Storage
- ATA PIO driver (primary master, LBA28) with RAM-disk fallback
- MyFS v2: inodes, directories, multi-block bitmaps, double-indirect blocks
  (16 524 blocks / ~8.1 MiB per file), 16 MiB default volume
- Write-ahead redo journal with crash replay — killed mid-write file recovers
  byte-exact on the next boot
- `fsck` read-only consistency auditor; `stat`, `fsinfo`, `hexdump` forensics

### Security / updates
- FNV-1a image hash vs. `/boot.verify` baseline; `/boot.enforce` gate
- Freestanding SHA-256 (FIPS 180-4) + RSA-2048 signature verification, both
  known-answer tested
- Two-pass `make sign` build embeds the real signature
- Read-only `/system/`, A/B slots, atomic switch and automatic rollback

### Operator console
`help`, `ps`, `mem`, `ls`, `cat`, `echo >`, `echo >>`, `rm`, `touch`, `cp`,
`mv`, `spawn`, `update status`, `dmesg`, `fsck`, `stat`, `uptime`, `smp`, `inspect`,
`prio`, `verify`, `fsinfo`, `hexdump`, `audit-save`, `pause`, `resume`, `kill`,
`audit`, `sync`, `whoami`, `halt`

### Automated verification
`make verify` → 9 stages, **69 checks**, expected result
`AgentOS verification gate: 69 passed, 0 failed`.

`make verify-smp` → **10 checks**: 2-CPU boot, AP online, AP ticks increasing,
single-CPU fallback and normal build restored. Expected result
`AgentOS SMP verification: 10 passed, 0 failed`.

---

## 5. How to run it manually

All commands run **inside WSL Ubuntu**, never in Windows CMD/PowerShell.

```bash
# 0. one-time: install toolchain (if not already present)
sudo apt update
sudo apt install -y build-essential gcc-multilib nasm qemu-system-x86 qemu-utils

# 1. enter the kernel directory
cd /mnt/c/Users/USer/OneDrive/Desktop/agentos/kernel

# 2. clean build
make clean && make

# 3. boot — three choices
make run            # headless, RAM disk (fresh volume each boot)
make run-disk       # headless, persistent 16 MiB disk (build/disk.img)
make run-vga        # QEMU window with VGA text output
make run-smp        # headless, two CPUs (MADT + AP startup)

# 4. reboot on the same disk to prove persistence (counter increments)
make disk
make run-disk
make run-disk
```

Interrupt a headless run with `Ctrl+C` in WSL, or type `halt` at the shell when
using an interactive build.

### Interactive operator console

```bash
make clean && make INTERACTIVE=1
make run-disk
# at the "AgentOS>" prompt try:
#   help | ps | ls | smp | inspect <pid> | prio <pid> high | pause <pid> | resume <pid>
#   dmesg | fsck | fsinfo | stat /notes/readme.txt | hexdump /notes/readme.txt
#   audit-save | verify | update status | sync | halt
```

### Signed boot

```bash
make clean && make sign
make run-disk      # image signature verified at boot
```

### Fault-injection demos

```bash
make clean && make SELFTEST=1 && make run     # divide-by-zero → clean FATAL halt
make clean && make TAMPER=1 && make run-disk  # arms bad baseline → next boot refused
make clean && make CRASHTEST=1 && make run-disk  # journal crash → replay on reboot
```

Always finish with `make clean && make` to restore the normal build.

### Full regression gates

```bash
cd /mnt/c/Users/USer/OneDrive/Desktop/agentos/kernel
make verify        # 69-check main gate
make verify-smp    # 10-check multi-core gate (-smp 2)
```

### Course projects (separate, normal Linux C programs)

```bash
cd /mnt/c/Users/USer/OneDrive/Desktop/agentos/project20-mini-shell
gcc -Wall -Wextra -std=c11 -O2 -o myshell myshell.c && ./demo.sh

cd ../project14-parallel-dispatcher
gcc -Wall -Wextra -std=c11 -O2 -o dispatcher dispatcher.c && ./demo.sh
```

---

## 6. Repository map

```
README.md                  this file (start here)
OS_SPEC.md                 official project documentation + evidence
ROADMAP.md                 A->Z milestone checklist (all done)
MILESTONE_*_PLAN.md        plan for every individual milestone
kernel/                    kernel source, Makefile, 38 KB README
  kernel/kernel.c          kernel_main and boot demos
  myfs.c                   custom journaling filesystem
  sched.c                  agent scheduler and lifecycle
  smp.c / smp.h            ACPI MADT, LAPIC, AP startup, per-CPU state
  boot/ap_trampoline.asm   real-mode -> protected-mode AP bootstrap
  shell.c                  operator console
  rsa.c / sha256.c         freestanding cryptography
tools/                     sign_image.py, rsatool.py, verify_all.sh, verify_smp.sh
project20-mini-shell/      Mini Shell course project + PDF report
project14-parallel-dispatcher/  Parallel Job Dispatcher + PDF report
```

**SMP scope:** the BSP still owns the scheduler, allocator and filesystem.
Application processors bring themselves up, service their own LAPIC timer on
vector 0x40 and report per-CPU state. Shared kernel subsystems are not yet
lock-protected, so agent tasks are not migrated to APs.

**Private key policy:** `tools/devkey.txt` is a generated development key and is
ignored by Git — it must never be committed. `make sign` regenerates it if absent.

---

## 7. Known limits (intentional)

- 32-bit only; SMP brings APs online but they do not run agent tasks yet (no shared-kernel locking/migration).
- ATA: polled PIO, primary master only.
- MyFS has no permissions/ownership yet; per-agent namespaces are the next step.
- Filesystem transactions disable interrupts — correct, but not built for heavy
  concurrent I/O yet.
- Tool broker is synchronous and pure; async blocking tools would use the
  existing `SYS_AGENT_AWAIT` / `SYS_TOOL_DONE` pair.
