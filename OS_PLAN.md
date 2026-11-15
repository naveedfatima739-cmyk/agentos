# AgentOS — Operating System Project Plan

## Vision

Build a custom operating system ("AgentOS") from scratch, focused on **reliability**,
with the goal of producing a working, self-hosted OS before adding bells and
whistles.

**Guiding principle:** plan first, build in small verifiable steps.

## Confirmed Decisions

- **Target:** Custom OS development
- **Host OS:** Windows (UNTOUCHED — development happens inside QEMU VM)
- **Emulator:** QEMU (`qemu-system-x86_64`) — recommended
- **Boot approach:** UEFI/EFI + initramfs (or BIOS fallback)

## Gap Analysis (AgentOS vs. existing OSes)

### Gap 1: No native agent supervision
- Existing: process managers only handle CPU/memory lifecycles
- AgentOS: agent scheduler — step limits, timeouts, kill policies, audit trail

### Gap 2: Uncontrolled privilege for untrusted agent code
- Existing: agent tool execution runs with host privileges
- AgentOS: microkernel-style capability-limited isolation

### Gap 3: Crash / instability propagation
- Existing: bad process/driver can take down OS
- AgentOS: panic containment + watchdog recovery

### Gap 4: Agent memory not native
- Existing: RAG/vector memory is app-level
- AgentOS: native agent memory service

### Gap 5: Risky updates
- Existing: non-atomic updates / weak boot verification
- AgentOS: atomic updates + verified boot

## Gaps AgentOS will fix (v1 focus)
1. Agent supervision
2. Isolation
3. Crash containment
4. Native memory

## Gaps AgentOS will NOT fix in v1 (explicit non-goals)
- Fancy GUI compositors, real-time scheduling, custom filesystems beyond journaling.

## Phase Plan

### Phase 0 — Scope & Requirements
- [ ] Define OS mission / use case
- [ ] Define success criteria for v1
- [ ] List non-goals

### Phase 1 — Kernel Foundations (Boot → Blank Screen)
- [ ] Bootloader stages / UEFI application + initramfs
- [ ] Kernel entry point, low memory init
- [ ] GDT / IDT setup, interrupt stubs, timer

### Phase 2 — Core Kernel Services
- [ ] Memory manager (paging)
- [ ] Process/thread manager + scheduler
- [ ] Syscall interface

### Phase 3 — Storage & Filesystem
- [ ] VFS design
- [ ] Block device driver + filesystem (journaling)

### Phase 4 — Drivers
- [ ] ACPI, timer, keyboard, framebuffer, PCI, storage

### Phase 5 — Userspace & Reliability
- [ ] Init process / userspace API
- [ ] Security + isolation

### Phase 6 — Integration
- [ ] Boot → services → shell → (optional GUI)

## Reliability Features (v1 priority)

High value:
- Memory isolation / crash containment
- Watchdog timer + panic capture
- Verified boot / boot integrity
- Atomic updates

Lower priority for v1:
- Fancy drivers, compositor, real-time guarantees

## Dev Environment

- Emulator: QEMU (`qemu-system-x86_64`)
- VM disk: virtual (never physical)
- Host: Windows (untouched)

## Step Breakdown

1. Write formal scope/requirements doc (Phase 0)
2. Set up QEMU dev VM + toolchain
3. Bootloader + kernel entry (Phase 1)
4. Interrupts/memory paging (Phase 1→2)
5. Scheduler/processes/syscalls (Phase 2)
6. Filesystem (Phase 3)
7. Drivers (Phase 4)
8. Userspace + reliability (Phase 5)
9. Integration (Phase 6)

## Next Actions

- [ ] Finalize Phase 0 requirements
- [ ] Set up QEMU VM environment
- [ ] Begin Phase 1
