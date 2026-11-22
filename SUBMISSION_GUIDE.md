# AgentOS — Complete Submission Guide

**A from-scratch operating system that treats AI agents as first-class workloads.**

This is the single self-contained document for submitting AgentOS. It explains
what the system is, every feature it implements, how it differs from normal
operating systems, the exact languages/technologies used, where it runs, and
every command needed to build, boot, demonstrate and verify it.

---

## 1. Project identity

| Field | Value |
|---|---|
| **Name** | AgentOS |
| **Version** | v1.16 (latest release; SMP milestone) |
| **Type** | 32-bit Multiboot kernel + agent runtime, written from scratch |
| **Repository** | `https://github.com/naveedfatima739-cmyk/agentos` (private), branch `master` |
| **Latest commit** | `b6563de` — "Add SMP multi-core boot with per-CPU LAPIC timers (v1.16)" |
| **Kernel image** | `kernel/build/kernel.elf` (built from source; not committed) |
| **Boot method** | Multiboot 1 header, loaded by QEMU with `-kernel` (GRUB-compatible) |
| **Target machine** | x86 32-bit protected mode, virtualised in QEMU `x86_64` |
| **Memory** | 128 MiB guest RAM; 32 MiB identity-mapped kernel space |
| **Testing** | 100% headless QEMU: 69-check main gate + 10-check SMP gate |
| **Host OS used** | Windows 10/11 with WSL Ubuntu (no files written to Windows host) |
| **External libraries** | None — no libc, no third-party crypto, no bootloader package |

---

## 2. Problem statement and motivation

General-purpose operating systems (Windows, Linux, macOS) treat an AI agent as
just another user process. That creates five concrete gaps when the workload is
*autonomous code*:

| # | Gap in normal OSes | Consequence | AgentOS answer |
|---|---|---|---|
| 1 | No native agent supervision | A hung or looping agent must be killed externally | Agent scheduler with step/CPU budgets, deadlines, watchdog and kill policy |
| 2 | Untrusted code gets broad privileges | A prompt-injected agent can reach host resources | Ring3 isolation + per-agent page directories + capability bits at `int 0x80` |
| 3 | Faults propagate | BSOD / kernel panic takes down everything | Ring3 fault kills only that agent; components restart or get quarantined |
| 4 | Agent memory lives inside the app | RAG is bolted on, not shared or audited | Native memory service (`store`/`retrieve`/embed/rank) backed by MyFS |
| 5 | Updates are non-atomic and unverified | Bricked or tampered images | FNV baseline + SHA-256 + RSA-2048 verified boot, A/B slots, rollback |

**Goal:** prove, with a bootable system and machine-checked evidence, that an OS
can be designed around agents as first-class workloads rather than adapting a
general-purpose OS after the fact.

**Explicitly out of scope:** GUI compositors, real-time scheduling, network
stack, disk DMA, and running agent tasks on APs (see §15).

---

## 3. How AgentOS is different from other operating systems

| Aspect | Windows / Linux / macOS | Teaching kernels (xv6, JOS) | **AgentOS** |
|---|---|---|---|
| Primary workload | General applications | Processes, for teaching | **AI agents** |
| Agent lifecycle | Ordinary process; external supervisor | Not present | Built-in create/run/pause/resume/kill, budgets, deadlines, watchdog |
| Isolation model | User processes + POSIX permissions | User/kernel mode | Per-agent page directory, 4×4 MiB user windows, 6 capability bits, brokered tools |
| Crash behaviour | Process crash or kernel panic | Kernel panic | Fault containment: kill one agent, restart/quarantine component, kernel survives |
| Memory for AI | App-level vector DB / RAG | Not present | Kernel memory service with embedding, ranking, context injection |
| Filesystem | NTFS/ext4/APFS (external code) | Simple FS | **MyFS**, written from scratch: inodes, redo journal, crash replay, `fsck` |
| Update safety | Package managers, sometimes atomic | Not present | A/B slots + integrity baseline + RSA signature gate + rollback |
| Verification | Manual testing, CI | Unit tests | 9-stage headless QEMU gate with deliberate fault injection (79 checks total) |
| SMP | Fully symmetric, shared scheduler | Usually single-CPU | APs boot and tick their own LAPIC timer; BSP keeps scheduler (bounded, honest scope) |
| Size/dependencies | Millions of lines, huge toolchains | Small | ~10 k lines C+ASM, zero external libraries |

**One-sentence difference:** AgentOS is not a general-purpose OS with an agent
library added — it is an OS whose scheduler, isolation, memory, storage and boot
chain are designed around autonomous agents from the first line of code.

---

## 4. Complete feature list

Every item below was implemented and verified by booting QEMU. Milestone letters
map to the `MILESTONE_*_PLAN.md` files and to `ROADMAP.md`.

### 4.1 Kernel core (milestones A–C, K)
- Multiboot 1 entry, BSS zeroing, 1 MiB load address
- VGA text console **and** COM1 serial mirror (headless operation)
- GDT with flat ring0/ring3 code+data segments and a TSS
- IDT with 32 exception gates, 16 hardware IRQ gates, vector `0x40` (AP timer) and `int 0x80`
- 8259 PIC remapped to vectors 32–47; PIT channel 0 at 100 Hz
- 32 MiB identity-mapped paging; four 4 MiB user windows per agent
- Extent-coalescing physical frame allocator (4096 frames, first-fit + merge)
- Heap-allocated task table (no fixed task cap); stacks from the frame pool
- Preemptive round-robin scheduler with **aging** (LOW agents cannot starve)
- Context switch saving EFLAGS + callee-saved registers
- Syscall dispatch with pointer validation against the caller's address space
- Clean fault reporting: ring3 fault → kill agent; ring0 fault → FATAL + register dump (including CR2)

### 4.2 SMP / multi-core (milestone AA, v1.16)
- ACPI discovery: RSDP (`RSD PTR `) → RSDT → MADT (`APIC`) processor and LAPIC entries
- On-demand supervisor MMIO mapping for ACPI tables/LAPIC above the 32 MiB identity map
- 4 KiB real-mode AP trampoline at physical `0x7000`: A20, private flat GDT, protected mode, kernel paging, kernel IDT, per-CPU TSS
- INIT + two SIPIs with bounded wait; up to 4 CPUs; graceful 1-CPU fallback
- Per-CPU `online` flag, APIC id, tick counter and idle-work counter
- AP local APIC timer on vector `0x40` (periodic, divide 128); BSP keeps the PIT for scheduling
- `smp` console command and `make run-smp` / `make verify-smp`

### 4.3 Agent runtime (milestones E–G)
- Lifecycle: create, run, pause, resume, sleep, wait, kill
- Step budgets, CPU budgets, deadlines, watchdog heartbeats
- Capability bits: `CAP_CONSOLE`, `CAP_SLEEP`, `CAP_TOOL`, `CAP_MEMORY`, `CAP_ADMIN`, `CAP_HEARTBEAT`
- Tool broker: all side effects pass through the `int 0x80` gate; tools 10/11 are audited `file.read` / `file.write`
- Per-agent private page directories; ring3 page-fault containment
- Heap quotas; component supervisor: restart on crash, quarantine after N failures
- 256-entry in-kernel audit ring, persisted to `/audit.log` with 60 KiB rotation

### 4.4 Native agent memory (milestone H)
- `store` / `retrieve` API with an on-disk MyFS log backend
- Pluggable embedding interface, query ranking, context injection into `agent_step`
- Per-agent namespaces

### 4.5 Storage (milestones D, O, T, U)
- ATA PIO driver (primary master, LBA28) plus RAM-disk fallback (`ram0`) when no drive is attached
- **MyFS v2**: inodes, directories, multi-block bitmaps, double-indirect blocks
  (16 524 blocks ≈ 8.1 MiB per file), 16 MiB default volume
- Write-ahead redo journal with crash replay — a file killed mid-write recovers byte-exact
- Block cache; `fsck` read-only consistency auditor; `stat`, `fsinfo`, `hexdump` forensics

### 4.6 Security and updates (milestones I, L, V, X)
- FNV-1a image hash compared with `/boot.verify`; `/boot.enforce` boot gate
- In-tree SHA-256 (FIPS 180-4) and RSA-2048 signature verification, both known-answer tested
- Two-pass `make sign` embeds the real signature into the image
- Read-only `/system/`, A/B slots, atomic switch and automatic rollback
- `verify status` console command reports the boot chain from the operator prompt

### 4.7 Operator console (milestones M, N, P, R, Z) — 31 commands
`help`, `ps`, `mem`, `ls`, `cat`, `echo >`, `echo >>`, `rm`, `touch`, `cp`, `mv`,
`spawn`, `update status`, `dmesg`, `fsck`, `stat`, `uptime`, `smp`, `inspect`,
`prio`, `verify`, `fsinfo`, `hexdump`, `audit-save`, `pause`, `resume`, `kill`,
`audit`, `sync`, `whoami`, `halt`.

### 4.8 Verification engineering (milestones Q, S)
- 9-stage, fully headless QEMU gate that boots ~15 machine images
- Fault-injection builds: divide-by-zero, tampered image, crashed journal, wrong signature
- Machine-checked assertions on serial output, not visual inspection

---

## 5. Architecture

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

**Boot sequence**
1. QEMU loads `kernel.elf` at 1 MiB via the Multiboot header and jumps to `_start`.
2. BSS is zeroed, a stack is set, VGA + COM1 console come up.
3. GDT/TSS → IDT → PIC remap → COM1 RX IRQ → PIT at 100 Hz → paging.
4. `smp_init()` reads ACPI tables, maps the LAPIC, starts APs (when `-smp 2`).
5. MyFS is mounted from ATA or `ram0`; demo files are created; boot verification runs.
6. Supervisor starts kernel agents, then ring3 agents, then crash-containment demos.
7. With `INTERACTIVE=1`, the shell task takes over the COM1 prompt.

**Privilege model:** the kernel runs in ring0, agents in ring3 with their own page
directories and four 4 MiB virtual windows. Every side effect crosses `int 0x80`,
where capability bits and pointers are validated before a brokered tool runs.

**Isolation guarantee demonstrated:** a ring3 page fault prints
`[contain] ring3 Page fault (#14) ... killing agent, kernel survives` and the
system continues; a ring0 fault produces a clean FATAL halt.

---

## 6. Framework, technology and language used

| Layer | Exact technology | Purpose / why it was chosen |
|---|---|---|
| Kernel language | **C11, freestanding** (`-m32 -std=gnu11 -ffreestanding -fno-builtin -fno-pie -fno-stack-protector -mno-sse -mno-mmx`) | No OS headers or runtime; total control over generated 32-bit code |
| Assembly | **NASM** (`-f elf32` and `-f bin`) | Boot stub, GDT/IDT flush, ISR/IRQ stubs, context switch, user-mode entry, ring3 test agent, AP trampoline |
| Linker | **GNU `ld`** with custom `linker.ld` (`-m elf_i386`) | Places kernel at 1 MiB and defines image-hash/signature bounds |
| Build | **GNU Make** | `make`, `make run*`, `make verify*`, `make sign`, fault-injection switches |
| Compiler | **GCC with 32-bit support** (`gcc-multilib`) | Produces the freestanding 32-bit objects |
| Emulator | **QEMU** (`qemu-system-x86_64`, `qemu-img`) | Boots the kernel with no hardware changes; `-display none -serial stdio` for headless tests |
| Host environment | **WSL Ubuntu** on Windows 10/11 | Linux toolchain without touching the Windows filesystem |
| Filesystem | **MyFS** (custom, in-tree) | Journaling inode filesystem written from scratch; supports crash replay |
| Crypto | **In-tree SHA-256, RSA-2048 verify, FNV-1a** | Verified boot without external libraries |
| Test scripting | **Bash** | `tools/verify_all.sh`, `tools/verify_smp.sh`, `demo.sh` scripts |
| Image signing | **Python 3** | `tools/sign_image.py`, `tools/rsatool.py` generate keys/signatures |
| Reports | **HTML/CSS → PDF** via headless Chrome, PNG screenshots | Course-project deliverables |
| Version control | **Git + GitHub CLI (`gh`)** | Source history and private remote |

**Frameworks:** none. There is deliberately no libc, no libm, no third-party
crypto library, no bootloader framework and no OS SDK. Every subsystem in the
table is implemented inside this repository. This is the central academic point
of the project.

---

## 7. Where can it be run?

| Environment | Supported? | Notes |
|---|---|---|
| **Windows 10/11 + WSL Ubuntu** | ✅ Primary setup used | All commands run *inside WSL*, never in Windows CMD/PowerShell. Repo lives under `/mnt/c/...`; no host files are modified. |
| **Native Ubuntu / Debian Linux** | ✅ Yes | Same `apt` packages and `make` commands; no WSL needed. |
| **Other Linux distros** | ✅ Usually | Needs GCC multilib, NASM, QEMU and GNU Make; package names differ. |
| **macOS** | ⚠️ Not tested | Requires an x86 cross-compiler and QEMU; not part of the submission. |
| **Bare metal PC** | ❌ Not supported | The kernel is a teaching/research image tested only in QEMU. |
| **Windows CMD / PowerShell directly** | ❌ No | NASM/ELF/GCC-multilib/QEMU are Linux tools here. Use WSL (§8). |

**Minimum packages (WSL Ubuntu):**
`build-essential`, `gcc-multilib`, `nasm`, `qemu-system-x86`, `qemu-utils`,
`git`, `python3`. Guest RAM 128 MiB; host needs a few hundred MB free.

---

## 8. Installation and first boot — step by step from your Windows CMD

> You open **Windows Command Prompt or PowerShell** only to type `wsl`.
> Everything after that is typed at the **WSL Ubuntu** prompt (`$`).

### Step 1 — open WSL
```cmd
wsl
```
If WSL is not installed, in an **administrator** PowerShell run `wsl --install`,
reboot, then open Ubuntu and set a username/password.

### Step 2 — install the toolchain (once)
```bash
sudo apt update
sudo apt install -y build-essential gcc-multilib nasm qemu-system-x86 qemu-utils git python3
```
Verify:
```bash
gcc --version | head -1
nasm -v
qemu-system-x86_64 --version | head -1
```

### Step 3 — get the source (if not already present)
```bash
cd ~
git clone https://github.com/naveedfatima739-cmyk/agentos.git
cd agentos
```
If the repository is already at the OneDrive path, use that instead:
```bash
cd /mnt/c/Users/USer/OneDrive/Desktop/agentos
```

### Step 4 — build and boot headless
```bash
cd kernel
make clean && make
make run
```
`make run` boots QEMU with no window; the kernel prints to your terminal over
COM1 serial. Press **Ctrl+C** to stop QEMU.

### Step 5 — boot with a persistent disk and the interactive shell
```bash
make clean && make INTERACTIVE=1
make run-disk
```
At the `AgentOS>` prompt type `help`, then `smp`, `ps`, `ls`, `mem`. Type `halt`
to stop cleanly.

### Step 6 — verify the whole system
```bash
make clean && make
make verify         # expects: AgentOS verification gate: 69 passed, 0 failed
make verify-smp     # expects: AgentOS SMP verification: 10 passed, 0 failed
```
Both gates are headless and take a few minutes. They leave the tree in a normal
build with a fresh 16 MiB disk.

---

## 9. Every build/run target explained

Run all of these from the `kernel/` directory inside WSL.

| Command | What it does |
|---|---|
| `make` / `make all` | Builds `build/kernel.elf` and a blank 16 MiB disk image |
| `make clean` | Removes the whole `build/` directory |
| `make run` | Headless boot, **RAM disk** (fresh volume every boot, 128 MiB guest) |
| `make run-disk` | Headless boot using persistent `build/disk.img` |
| `make run-vga` | Boots with a QEMU graphics window showing VGA text |
| `make run-smp` | Headless boot with **two CPUs** (`-smp 2`) |
| `make disk` | Creates a fresh blank 16 MiB `build/disk.img` |
| `make sign` | Signs the image with RSA-2048 and embeds the signature |
| `make run-signed` | Signs, then boots with signature verification |
| `make verify` | Full 9-stage, 69-check headless release gate |
| `make verify-smp` | 10-check multi-core headless gate |
| `make clean && make SELFTEST=1 && make run` | Ring0 divide-by-zero → clean FATAL halt |
| `make clean && make TAMPER=1 && make run-disk` | Arms a bad baseline; next boot is refused |
| `make clean && make CRASHTEST=1 && make run-disk` | Crashes after journal commit; next boot replays it |
| `make clean && make INTERACTIVE=1 && make run-disk` | Enables the `AgentOS>` operator shell |
| `make clean && make CRYPTOTEST=1 && make run` | SHA-256 and RSA-2048 known-answer tests |

**Always finish with `make clean && make`** to restore the normal build.

---

## 10. Operator console command reference

Available in `INTERACTIVE=1` builds at the `AgentOS>` prompt.

| Command | Meaning |
|---|---|
| `help` | Print this list |
| `ps` | Dump the agent table (pid, state, priority, budgets) |
| `mem` | Frame allocator usage |
| `ls [path]` | List a directory (default `/`) |
| `cat <file>` | Print file contents |
| `echo X > Y` | Create/overwrite file `Y` with `X` |
| `echo X >> Y` | Append `X` to file `Y` |
| `rm <file>` | Delete a file |
| `touch <file>` | Create an empty file |
| `cp <src> <dst>` | Copy a file |
| `mv <src> <dst>` | Move/rename a file |
| `spawn <role>` | Launch a supervised ring3 agent (roles 1, 2, 3, 5, 10) |
| `update status` | Show A/B slot and verification status |
| `dmesg [n]` | Last `n` bytes of the kernel boot log (default 1024) |
| `fsck` | Read-only MyFS consistency audit |
| `stat <file>` | Inode, type, size and block count |
| `uptime` | Seconds and ticks since boot |
| `smp` | CPU count, online count, per-CPU APIC id/status/ticks/work |
| `inspect <pid>` | Deep per-agent view (caps, tools, budgets, memory) |
| `prio <pid> <low\|normal\|high>` | Live re-prioritisation (audited) |
| `verify` | Read-only boot-chain integrity report |
| `fsinfo` | Volume geometry (device, version, sizes, free space) |
| `hexdump <file> [n]` | Dump the first `n` bytes as offset/hex/ASCII |
| `audit-save` | Flush the audit ring to `/audit.log` |
| `audit [n]` | Last `n` audit events (default 12, max 32) |
| `pause <pid>` | Pause an agent |
| `resume <pid>` | Resume a paused agent |
| `kill <pid>` | Kill an agent (components may restart it) |
| `sync` | Commit the filesystem to disk |
| `whoami` | Identify the running environment |
| `halt` | Stop the machine cleanly |

---

## 11. Verification and evidence

### 11.1 Main release gate — `make verify`
Nine stages, 69 machine-checked assertions:

1. Normal build + fresh-disk boot (demos complete, no FATAL)
2. `SELFTEST` ring0 divide-by-zero → clean FATAL halt
3. `TAMPER` two-boot refusal (arm → refuse)
4. `CRYPTOTEST` SHA-256 and RSA-2048 known-answer tests
5. `INTERACTIVE` FIFO operator session — pause/resume/kill, file management,
   spawn, update status, dmesg, fsck, fsinfo, hexdump, audit-save, inspect,
   prio, stat, uptime, sync (pids discovered dynamically)
6. `CRASHTEST` two-boot journal replay, byte-exact recovery
7. RAM-disk fallback (`ram0`) boot
8. Signed boot: sign → arm enforce → verify → tamper refusal
9. Restore normal build with a fresh 16 MiB disk

**Expected final line:**
```
AgentOS verification gate: 69 passed, 0 failed
```

### 11.2 SMP gate — `make verify-smp`
Ten assertions over two headless boots:
- `-smp 2`: MADT discovers 2 CPUs, AP answers SIPI, console reports 2/2 online,
  AP tick counter increases between two samples, no FATAL lines
- `-smp 1`: single-CPU path healthy
- normal build restored

**Expected final line:**
```
AgentOS SMP verification: 10 passed, 0 failed
```

### 11.3 Observed SMP evidence
```
[ ok ] SMP: MADT reports 2 CPU(s), LAPIC @ 0x0xFEE00000
[ ok ] SMP: CPU 1 online (APIC id 1)
[smp] 2 CPU(s) detected, 2 online
  cpu0  id=0  online   ticks=0  work=0
  cpu1  id=1  online   ticks=4722  work=4714
  ...
  cpu1  id=1  online   ticks=4972  work=4964     (2 seconds later, ~116 Hz)
```

### 11.4 Where the evidence lives
- `OS_SPEC.md` — milestone-by-milestone evidence and transcripts
- `kernel/README.md` — per-version release notes (v1.0 → v1.16)
- `MILESTONE_*_PLAN.md` — plans and bug fixes for each milestone
- `ROADMAP.md` — full A→AA checklist with statuses

---

## 12. Repository map

```
README.md                  landing page (start here)
SUBMISSION_GUIDE.md        this handoff document
OS_SPEC.md                 official project documentation + evidence
OS_PLAN.md                 original plan / gap analysis
ROADMAP.md                 A→AA milestone checklist (all done)
MILESTONE_*_PLAN.md        plan for every individual milestone
kernel/                    kernel source, Makefile, 38 KB README
  kernel/kernel.c          kernel_main and boot demos
  myfs.c                   custom journaling filesystem
  sched.c                  agent scheduler and lifecycle
  smp.c / smp.h            ACPI MADT, LAPIC, AP startup, per-CPU state
  boot/ap_trampoline.asm   real-mode → protected-mode AP bootstrap
  shell.c                  operator console (31 commands)
  rsa.c / sha256.c         freestanding cryptography
  idt.c / paging.c / gdt.c interrupts, memory and privilege
tools/                     sign_image.py, rsatool.py, verify_all.sh, verify_smp.sh
project20-mini-shell/      companion course project + PDF report
project14-parallel-dispatcher/  companion course project + PDF report
```

Binary artefacts (`kernel/build/`, `*.img`, `*.o`, `*.zip`, `tools/devkey.txt`)
are intentionally **not** in Git — they are rebuilt or generated locally.

---

## 13. Companion course projects (separate from the OS)

These are ordinary Linux C programs included in the same submission folder:

| Project | Source | Demo | Report |
|---|---|---|---|
| Mini Shell (Project 20) | `project20-mini-shell/myshell.c` | `demo.sh` | `REPORT.md`, `full-report.html`, `Project20-MiniShell.pdf` |
| Parallel Job Dispatcher (Project 14) | `project14-parallel-dispatcher/dispatcher.c` | `demo.sh` | `REPORT.md`, `full-report.html`, `Project14-ParallelJobDispatcher.pdf` |

Build and run each with:
```bash
cd project20-mini-shell
gcc -Wall -Wextra -std=c11 -O2 -o myshell myshell.c && ./demo.sh

cd ../project14-parallel-dispatcher
gcc -Wall -Wextra -std=c11 -O2 -o dispatcher dispatcher.c && ./demo.sh
```
Each folder also contains `LABLOG.md`, `VIVA.md`, screenshots and tests.

---

## 14. Troubleshooting

| Symptom | Cause / fix |
|---|---|
| `gcc: error: cannot find -lgcc` or 32-bit headers missing | `sudo apt install gcc-multilib` |
| `nasm: command not found` | `sudo apt install nasm` |
| `qemu-system-x86_64: command not found` | `sudo apt install qemu-system-x86 qemu-utils` |
| `make` fails with "No rule to make target build/ap_trampoline.bin" | Run `make clean && make`; the trampoline is generated in `build/` |
| QEMU window will not close | Use `make run` (headless), or type `halt` in the interactive shell |
| FIFO "File exists" in a gate | Gates use WSL-native `/tmp`; do not run them from the `/mnt/c` mount |
| `mkfifo: cannot create fifo ... File exists` in `/mnt/c` | Copy the repo into WSL's home (`~`) or let the gate's `/tmp` scratch handle it |
| `verify` reports a mismatched image | You rebuilt after arming `/boot.enforce`; use a fresh disk with `make disk` |
| Windows `git` shows CRLF warnings | Harmless; files are stored with LF in Git |

---

## 15. Known limitations (intentional and honest)

- 32-bit only; no 64-bit long mode.
- SMP brings APs online, but they only tick a local timer — the BSP still owns the
  scheduler, frame allocator and filesystem. There is no shared-kernel locking
  or task migration yet, so APs do not run agent tasks.
- ATA is polled PIO, primary master only; no DMA or interrupt-driven I/O.
- MyFS has no permissions/ownership model; per-agent namespaces are the next step.
- Filesystem transactions disable interrupts — correct, but not suited to heavy
  concurrent I/O yet.
- Tool broker is synchronous; async tools would use the existing
  `SYS_AGENT_AWAIT` / `SYS_TOOL_DONE` pair.
- No network stack, GUI, or bare-metal driver support.

---

## 16. Quick cheat sheet (copy/paste)

```bash
# From Windows CMD/PowerShell:  wsl

# Inside WSL Ubuntu, one time:
sudo apt update
sudo apt install -y build-essential gcc-multilib nasm qemu-system-x86 qemu-utils git python3

# Build and boot:
cd /mnt/c/Users/USer/OneDrive/Desktop/agentos/kernel
make clean && make
make run                 # headless RAM-disk boot (Ctrl+C to stop)

# Multi-core boot:
make run-smp

# Interactive shell:
make clean && make INTERACTIVE=1 && make run-disk
#   help / smp / ps / ls / mem / halt

# Prove it works:
make clean && make
make verify              # 69 passed, 0 failed
make verify-smp          # 10 passed, 0 failed

# Restore the normal build:
make clean && make
```

---

## 17. Glossary

| Term | Meaning |
|---|---|
| **Multiboot 1** | Standard boot header letting QEMU/GRUB load the kernel at a known address |
| **ring0 / ring3** | x86 privilege levels: kernel (ring0) and untrusted agents (ring3) |
| **GDT / IDT** | Global Descriptor Table (segments) / Interrupt Descriptor Table (handlers) |
| **PIC / PIT** | Programmable Interrupt Controller / Programmable Interval Timer (100 Hz tick) |
| **LAPIC / SIPI** | Local APIC (per-CPU interrupt controller) / Start-Up IPI used to wake an AP |
| **BSP / AP** | Bootstrap Processor (first CPU) / Application Processor (additional CPU) |
| **Syscall `int 0x80`** | Controlled gate from ring3 into ring0 with capability and pointer checks |
| **Capability** | A single bit authorising one kind of side effect for an agent |
| **MyFS** | The custom journaling filesystem implemented in this project |
| **Redo journal** | Write-ahead log that replays committed transactions after a crash |
| **A/B slots** | Two update partitions allowing atomic switch and rollback |
| **FNV-1a / SHA-256 / RSA-2048** | Hash and signature algorithms used for verified boot |
| **Headless** | QEMU with no window; all output captured from the serial port |

---

## 18. Why the limitations remain (viva preparation)

These are **deliberate scope boundaries, not unfinished bugs**. The goal was
*depth* — prove, with machine-checked evidence, that an agent-first OS works —
rather than *breadth* (support every hardware feature). Every limitation is
documented openly so it cannot be mistaken for a hidden defect.

### 18.1 Limitation-by-limitation rationale

| Limitation | Why we did not do it | What it would really require |
|---|---|---|
| **32-bit only, no long mode** | We chose Multiboot 1 + 32-bit protected mode as the explicit target (`OS_SPEC.md` §2). It is enough to demonstrate ring0/ring3 isolation and paging. | A 64-bit port is effectively a new kernel: 64-bit GDT descriptors, 4-level page tables, `SYSCALL` instead of `int 0x80`, rewritten ISR/context-switch assembly, and every pointer-width assumption revisited. The entire 69-check gate would need rebuilding. |
| **SMP: APs only tick a timer** | Bringing APs up *at all* was the hard, verifiable increment (ACPI → trampoline → LAPIC → per-CPU TSS). We stopped there on purpose. Running tasks on them would touch the already-verified single-CPU paths. | Spinlocks/mutexes for the scheduler, frame allocator and MyFS; per-CPU runqueues; TLB-shootdown IPIs; task migration. That is a full SMP kernel, not a feature toggle — and it would invalidate the "69 passed" evidence already held. |
| **ATA: polled PIO only** | PIO is deterministic and simple, and sufficient to prove journaling and crash replay (gate stage 6). Correctness was the priority, not throughput. | Bus-master DMA descriptors, interrupt-driven completion, and a block-layer request queue with callbacks. |
| **MyFS has no permissions/ownership** | Agent isolation is already enforced by **page directories + capability bits + the tool broker**. File permissions would be a second overlapping mechanism. | Adding uid/gid/mode to every inode changes the on-disk format, all `fsck` logic, and multiple gate assertions. Genuinely the next step — not a defect. |
| **FS transactions disable interrupts** | Intentional: it makes journal commits atomic with respect to the PIT and scheduler. It is *correct*, just not highly concurrent. | Fine-grained locking and a transaction manager — which would risk the byte-exact crash-recovery guarantee that is actually verified. |
| **Synchronous tool broker** | Simpler to reason about and fully audited. The needed syscalls (`SYS_AGENT_AWAIT` / `SYS_TOOL_DONE`) already exist, so this is a contained enhancement. | Scheduler work to park/resume agents on tool completion. |
| **No network, GUI, bare-metal drivers** | Explicitly out of scope in the original plan. They do not demonstrate any of the five gaps AgentOS was built to fix. | Entire new subsystems — months of work, orthogonal to the project's thesis. |

### 18.2 Ready-made answer for the teacher

> "These are scope boundaries, not failures. We deliberately chose a narrow,
> deeply verified system: every feature we claim is boot-tested and machine-checked
> by a 69-check gate plus a 10-check SMP gate. Adding long mode, full SMP locking,
> DMA or file permissions would have meant rewriting the verified core and losing
> that evidence. We documented every unsupported area openly rather than claiming
> capabilities we did not implement. The project's contribution is the agent-first
> runtime — supervision, isolation, containment, native memory and verified boot —
> not hardware coverage."

This is a stronger position than claiming a half-working 64-bit or half-locked SMP
kernel. An examiner can reproduce all 79 checks in minutes; they cannot reproduce
vague claims.

### 18.3 If you want to shrink the list before submitting

Ordered by effort:

1. **Async tool broker** — medium, contained; builds on syscalls already present.
2. **MyFS permissions (uid/gid/mode)** — medium, but touches the on-disk format and `fsck`.
3. **Interrupt-driven ATA** — large; needs a block request layer.
4. **Real SMP task execution** — very large; shared-kernel locking + per-CPU schedulers.
5. **x86-64 port** — effectively a rewrite.

Options 1 and 2 are realistic before a deadline; 3–5 are separate projects.

---

**Bottom line for the teacher:** clone the repo, install five apt packages, run
`make`, then `make run` (or `make run-smp`), and finally `make verify` +
`make verify-smp`. The two green gate lines are the machine-checked proof that
every feature listed in §4 actually works.
