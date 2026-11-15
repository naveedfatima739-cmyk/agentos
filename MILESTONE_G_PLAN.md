# Milestone G — Crash Containment (Plan)

> Goal: one agent dying is already contained (F). Milestone G makes death
> **recoverable**: a component supervisor restarts crashed agents, a watchdog
> detects hung agents that never crash, and a recovery policy decides when to
> restart versus quarantine. A chaos test kills healthy components and proves
> the system stays up.

## G3.1 Component model

- A **component** is a declarative, restartable agent: name, ring3 role,
  capability bits, tool mask, heap quota, restart limit, heartbeat interval.
- Components live in a fixed table (`MAX_COMPONENTS`), not the task table, so a
  dead task slot can be reused by a fresh instance of the same component.
- Each component records: state (`REGISTERED / RUNNING / QUARANTINED`), current
  pid, generation, restart count.
- Spawning uses the existing `task_create_user()` path, so every restart gets a
  fresh address space, page tables and frames.

## G3.2 Watchdog heartbeats

- New per-task fields: `heartbeat_interval`, `heartbeat_deadline`.
- Components opt in with a heartbeat interval when they are spawned.
- New syscall `14 SYS_HEARTBEAT` (requires `CAP_HEARTBEAT`) pushes the deadline
  to `now + interval`.
- The PIT tick scans every task. If a task has a heartbeat and
  `now >= deadline`, it is killed with `KILL_WATCHDOG` — even while sleeping,
  so a hung component cannot dodge the watchdog by blocking.
- A healthy component heartbeats faster than its deadline; a hung component
  never calls the syscall and is reaped.

## G3.3 Recovery policy

- `component_poll()` runs from the supervisor:
  1. find each component's task by pid
  2. if it is alive, do nothing
  3. if it is missing / `DEAD` / `KILLED`, reap the slot (freeing frames)
  4. increment the restart count
  5. if `restarts > restart_limit`: mark `QUARANTINED`, audit
     `COMPONENT_QUARANTINE`, and stop respawning it
  6. else spawn a fresh instance, audit `COMPONENT_RESTART`
- Policy per component:
  - **restart** — recover up to the limit (default 2)
  - **quarantine** — a component that keeps dying is isolated, not restarted
    forever
  - **report** — every start, restart, kill and quarantine is in the audit ring
- A `KILL_REQUEST` from the supervisor is the chaos-injection path.

## G3.4 Chaos test

Boot demo runs after the F isolation checks on the same boot:

1. reap F's dead slots and reset the audit ring
2. register three components:
   - `svc-ok` — heartbeats every 120 ms, deadline 600 ms, never crashes
   - `svc-fault` — reads `0x00100000`, page-faults on every run
   - `svc-hang` — sleeps for 100 s without heartbeating
3. start all three
4. supervisor loop polls every ~100 ms; after ~500 ms it force-kills `svc-ok`
   (`KILL_REQUEST`)
5. observe:
   - `svc-ok` restarts once and resumes heartbeating
   - `svc-fault` is restarted until its limit, then quarantined
   - `svc-hang` is watchdog-killed, restarted until its limit, then quarantined
   - the supervisor, idle task, filesystem and console stay alive throughout
6. supervisor dumps components + audit and halts

Expected evidence lines:

```
[ ok ] G: registered 3 restartable components
[chaos  ] force-kill svc-ok pid=...
[component] restart svc-ok (1/2)
[component] quarantine svc-fault after 3 failures (limit 2)
[component] quarantine svc-hang after 3 failures (limit 2)
[component] svc-ok state=RUNNING restarts=1 pid=...
[ ok ] G: kernel survived fault, watchdog and chaos kills
```

## New syscall / capability

| Item | Value |
|---|---|
| `SYS_HEARTBEAT` | 14 |
| `CAP_HEARTBEAT` | `1u << 5` |

## New audit events

`COMPONENT_START`, `COMPONENT_RESTART`, `COMPONENT_QUARANTINE`,
`KILL_WATCHDOG`.

## Files

- `component.c/.h` — component table, spawn, poll, dump
- `sched.c/.h` — heartbeat fields, watchdog scan, `sched_find_pid`,
  `sched_set_heartbeat`, `sched_heartbeat`, `agent_kill_pid`
- `syscall.c/.h` — `SYS_HEARTBEAT`, `CAP_HEARTBEAT` gate
- `audit.c/.h` — new event names
- `user/agent.asm` — roles 7 (heartbeat), 8 (always fault), 9 (hang)
- `kernel/kernel.c` — G demo after the F checkpoint
- docs — README / OS_SPEC / ROADMAP

## Verification

```bash
cd kernel
make
timeout 20 qemu-system-x86_64 -kernel build/kernel.elf \
  -drive file=build/disk.img,format=raw,if=ide \
  -display none -serial stdio -no-reboot -m 128M
```

Success criteria:

- F evidence still present and unchanged.
- `svc-ok` is force-killed, restarted, and keeps heartbeating.
- `svc-fault` is restarted 2 times, then quarantined on the 3rd failure.
- `svc-hang` is stopped by the watchdog (not by a fault), restarted 2 times,
  then quarantined.
- Component dump shows `RUNNING` for `svc-ok` and `QUARANTINED` for the two
  bad components.
- Audit ring contains `KILL_FAULT`, `KILL_WATCHDOG`, `KILL_REQUEST`,
  `COMPONENT_RESTART`, and `COMPONENT_QUARANTINE`.
- Boot counter still increments; `SELFTEST=1` still panics in ring0.

## Verification status — ✅ COMPLETE (Milestone G done)

Implementation and verification finished:

- `component.c/.h` supervisor landed (restart until limit, then quarantine).
- Watchdog landed: per-task heartbeat deadline + `SYS_HEARTBEAT` + PIT scan kill
  (`KILL_WATCHDOG`), effective even while an agent sleeps.
- Chaos injection landed: supervisor `KILL_REQUEST` + component respawn loop.
- Audit ring grew to 256 entries; final G run retained the full trail
  (sequences 1..136 in `/tmp/agentos_g2.log`).

Verified output (run logs `/tmp/agentos_g.log`, `/tmp/agentos_g2.log`):

```
[ ok ] G: registered 3 restartable components (restart -> quarantine)
[ ok ] G: svc-ok was force-killed, restarted, and is healthy again
[ ok ] G: kernel survived fault, watchdog and chaos kills
[component] svc-ok          RUNNING       20    2    1/2
[component] svc-fault       QUARANTINED   -    3    3/2
[component] svc-hang        QUARANTINED   -    3    3/2
```

Next: H — native memory service.
