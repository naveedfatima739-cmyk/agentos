# Milestone AA — SMP (Plan)

> The kernel has always been deliberately single-CPU. This milestone brings
> application processors online without disturbing the verified agent
> scheduler: the BSP keeps the PIT-driven scheduler, frame allocator and
> filesystem, while APs boot themselves, install private per-CPU state and
> service their own local APIC timer. Shared kernel subsystems are left
> untouched, so no locking or task migration is claimed.

## Phases — all ✅ COMPLETE

- [x] **AA.1 ACPI discovery** — scan the 0xE0000..0xFFFFF ROM region for the
  exact 8-byte `RSD PTR ` signature, verify the RSDP checksum, follow the
  RSDT to the MADT (`APIC`), collect enabled processor/LAPIC entries
  (unique APIC ids, sentinel `0xFFFFFFFF` de-dup) and the LAPIC address.
  ACPI tables live above the 32 MiB identity map, so `paging_map_mmio()`
  installs supervisor-only mappings for each needed 4 MiB region on demand
  (8 spare page tables). Missing tables fall back to a clean 1-CPU boot.
- [x] **AA.2 AP bootstrap** — 4 KiB flat trampoline copied to physical
  0x7000 and entered at SIPI vector 0x07. The AP enables A20, loads a
  private flat GDT, enters protected mode, turns on paging with the kernel
  page directory, loads the kernel IDT, installs its own TSS and calls
  `smp_ap_main()`. The BSP sends INIT and two SIPIs through the LAPIC with
  a bounded wait; a missing AP is reported as a warning, not a panic.
- [x] **AA.3 Per-CPU timers** — each CPU has an `online` flag, APIC id, tick
  counter and idle work counter, written only by its owner. The AP programs
  its LAPIC timer (divide 128, periodic, vector 0x40) and uses `sti; hlt`
  in its idle loop. Vector 0x40 is dispatched early in `isr_handler()`,
  writes the LAPIC EOI and bumps that CPU's tick counter. The BSP LVT timer
  stays masked so the PIT still drives the scheduler.
- [x] **AA.4 Console + gates** — `smp` command reports CPU count, online
  count and per-CPU APIC id/status/ticks/work; `make run-smp` boots headless
  with `-smp 2`; `make verify-smp` is a new 10-check headless gate covering
  MADT discovery, AP startup, increasing AP ticks, 1-CPU fallback and a
  restored normal build.
- [x] **AA.5 Release v1.16** — banner, ROADMAP/README/OS_SPEC/kernel README,
  main gate **69/69**, SMP gate **10/10**, SELFTEST passes.

## Bugs found and fixed during this milestone

1. RSDP signature is `RSD PTR ` (8 bytes), not `RSDP ` — the first scan
   found no tables.
2. ACPI tables sit above the 32 MiB identity mapping; `paging_map_mmio()`
   was extended from a single page table to multiple 4 MiB regions.
3. Zero-initialized `.bss` made APIC id 0 look like a duplicate; de-dup now
   uses a `0xFFFFFFFF` sentinel.
4. The MADT "enabled" bit is bit 0 of the flags at `madt + off + 4`, not
   the low bit of the APIC id (which hid CPU 0 and left only CPU 1).
5. `hlt` with `IF=0` froze the AP forever; the idle loop now uses `sti; hlt`.
6. `online_count` was incremented by both the AP and the BSP; the BSP
   increment was removed.

## Evidence

- Boot (`-smp 2`): `SMP: MADT reports 2 CPU(s)`, `SMP: CPU 1 online (APIC id 1)`.
- Console: `[smp] 2 CPU(s) detected, 2 online`; two samples 2 s apart show
  `cpu1 ... ticks=4738 -> 4970` (about 116 Hz) while `cpu0 ... ticks=0`.
- Gates: `make verify-smp` → `AgentOS SMP verification: 10 passed, 0 failed`;
  `make verify` → `AgentOS verification gate: 69 passed, 0 failed`.

**Deliberate scope:** APs do not run agent tasks. Adding shared-kernel
locking, a per-CPU scheduler and task migration is future work.

**v1.16 released.**
