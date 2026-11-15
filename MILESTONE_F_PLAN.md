# Milestone F — Isolation & Capability Sandbox (Plan)

> Goal: untrusted agents run in **ring3**, each in its own address space,
> with kernel-mediated capabilities, tool access, and memory quotas.
> The kernel must survive an agent that faults, probes kernel memory, or
> calls a privileged syscall.

## F2.1 Capability model + namespaces

- Capability bits per agent (`caps.h`):
  - `CAP_CONSOLE` — may call `SYS_WRITE`
  - `CAP_SLEEP` — may call `SYS_SLEEP`
  - `CAP_TOOL` — may use the tool broker
  - `CAP_MEMORY` — may allocate heap pages
  - `CAP_ADMIN` — dump/audit/halt
  - `CAP_ALL` — kernel threads
- Tool namespace: per-agent `tool_mask` bitmask. The broker only dispatches
  tool ids present in the mask, even when `CAP_TOOL` is granted.
- Kernel threads get `CAP_ALL` and `tool_mask = 0xFFFFFFFF`.
- Every denial is recorded in the audit ring.

## F2.2 Per-agent address spaces

- Keep the first 16 MiB identity-mapped **supervisor-only** in every address
  space (kernel code, stacks, page tables, frames).
- User region: `0x40000000 .. 0x403FFFFF` (one 4 MiB page table per agent).
  - `0x40000000` code (user, read-only), 1 page
  - `0x40001000` data (user, RW), 1 page
  - `0x40002000..0x40003FFF` stack (user, RW), 2 pages, top `0x40004000`
  - `0x40010000..` heap (user, RW), allocated on demand
- Each agent owns a static page directory + page table and private physical
  frames from a static frame pool.
- The scheduler loads the next task's CR3 before `switch_context`.
- The TSS `esp0` is updated to the next task's kernel stack top on every
  switch, so ring3 traps land on the correct kernel stack.

## F2.3 Syscall gate + permission checks

- `int 0x80` already has DPL=3; ring3 can call it.
- Each syscall checks the current agent's capability bits.
- `SYS_WRITE` validates the whole user string:
  - must lie inside `0x40000000..0x403FFFFF`
  - every page must be present with the user bit
  - a bad pointer kills the agent (`KILL_BAD_POINTER`) instead of reading
    kernel memory.
- `SYS_HALT`, dumps, audit dump require `CAP_ADMIN`.
- Returns `-1` on a denied capability; the caller stays alive.

## F2.4 Tool-execution broker

- New `SYS_TOOL_CALL(tool, arg)`:
  1. require `CAP_TOOL`
  2. require `tool_mask & (1 << tool)`
  3. dispatch through `tool.c` (`tool_call`)
  4. audit `TOOL_CALL`
- Tool 1: pure computation (`arg * 2 + 1`).
- Tool 2: `arg ^ 0x5A5A` (second namespace entry).
- Existing async `SYS_AGENT_AWAIT` / `SYS_TOOL_DONE` require `CAP_TOOL`.

## F2.5 Resource limits

- CPU quotas already exist (Milestone E).
- Add a per-agent heap page quota:
  - `SYS_MEM_ALLOC` maps one zeroed page at `heap_next`
  - denied when `mem_pages_used >= mem_page_quota`, when the frame pool is
    empty, or when the heap window is exhausted
  - records `MEM_ALLOC` / `MEM_DENIED`
- Frames are released when a task slot is reaped.

## F2.6 Fault containment + escape tests

- Ring3 faults must **not** halt the system:
  - read CR2 for page faults
  - audit `KILL_FAULT` with the fault address
  - mark only that agent `KILLED`, then schedule away
- Ring0 faults keep the existing panic path.
- Boot demo (runs after the Milestone E demo on the same boot):
  1. reap E's dead/killed task slots
  2. create six ring3 agents
  3. verify:
     - two agents write different values to the same virtual address and
       each reads back its own value (address-space isolation)
     - tool 1 returns `arg*2+1` through the broker
     - agent reading `0x00100000` dies with a page fault, kernel survives
     - agent calling `SYS_HALT` without `CAP_ADMIN` gets `-1` and prints the
       denial
     - agent allocating past its 2-page quota gets `-1`
     - agent passing `0x00100000` to `SYS_WRITE` is killed before the kernel
       dereferences it
  4. supervisor dumps the agent table + fresh audit ring and halts.

## Memory map

```
0x00000000..0x00FFFFFF  kernel, identity-mapped, supervisor-only (16 MiB)
0x40000000              user code page
0x40001000              user data page
0x40002000..0x40003FFF  user stack (top 0x40004000)
0x40010000..0x400FFFFF  user heap window
```

## Build changes

- `user/agent.asm` -> `nasm -f bin` flat binary at `ORG 0x40000000`.
- `asm/user_blob.asm` uses `incbin "build/agent.bin"` and exports start/end.
- `asm/user.asm` provides `user_enter(entry, stack, arg)` which loads user
  segments and `iret`s to ring3.
- Makefile gains a rule for `build/agent.bin` and a dependency for
  `build/user_blob.o`.

## Verification commands

```bash
cd kernel
make
timeout 12 qemu-system-x86_64 -kernel build/kernel.elf \
  -drive file=build/disk.img,format=raw,if=ide \
  -display none -serial stdio -no-reboot -m 128M
```

Success criteria (all verified on QEMU boots 1 and 2):

- E evidence still present (step/CPU/timeout kills, tool wake).
- F prints both isolation OK lines, tool OK, capability denial, quota denial.
- Fault log names the rogue agent; kernel keeps running.
- Supervisor's F audit contains `KILL_FAULT`, `KILL_BAD_POINTER`,
  `CAP_DENIED`, `MEM_DENIED`, and tool/memory events.
- `SELFTEST=1` still reports the divide-by-zero panic in ring0.

Verified output (run logs `/tmp/agentos_f.log`, `/tmp/agentos_f2.log`,
`/tmp/agentos_selftest_f.log`):

```
[fs] boot counter = 2 (persisted on disk)
[ring3-a] tool broker result OK
[contain] ring3 Page fault (#14) eip=0x400000ED addr=0x00100000; killing agent, kernel survives
[rogue-cap] capability check denied the call
[allocator] memory quota enforced after 2 pages
[syscall] bad user pointer from agent rogue-ptr; killing it
[ring3-a] private data survived sleep: isolation OK
[ring3-b] private data survived sleep: isolation OK
[supervisor] Milestone F demo complete; halting.
```

Milestone F is complete. Next: G — crash containment (component restart,
watchdog heartbeats, recovery policy, chaos test).
