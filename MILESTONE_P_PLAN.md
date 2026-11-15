# Milestone P — Operator Console: Live Agent Administration (Plan)

> The shell could observe agents (`ps`) but not administer them. All admin
> paths existed only inside the demos. This milestone wires the same
> supervision API into the interactive console — the operator can watch *and
> act* — plus bounded audit observability and an explicit `sync`.

## Phases — all ✅ COMPLETE (verified live, INTERACTIVE=1)

- [x] **P.1 `pause <pid>`**: `agent_pause()`; idempotent on already-PAUSED;
  refuses the idle task and self. Verified: `pid 24 paused`, `ps` shows
  `age-hi PAUSED` with switches frozen while the system kept running.
- [x] **P.2 `resume <pid>`**: `agent_resume()`; only valid from PAUSED.
  Verified: `pid 24 resumed`, `ps` returns to `READY` with new switches.
- [x] **P.3 `kill <pid>`**: `agent_kill_pid(pid, AUDIT_KILL_REQUEST, 0xBEEF)`.
  Verified: `pid 24 killed …`. Refuses the idle task (`refuse: the idle
  task must stay runnable`) and garbage (`usage: kill <pid>` /
  `no such agent`). sched.c additionally refuses self-targets and dead
  agents.
- [x] **P.4 `audit [n]`**: prints the last `n` audit events (default 12, cap
  32) as `seq tick pid event arg name` — verified live; e.g. prints
  `SLEEP`, `COMPONENT_RESTART` etc. Note: the ring is 256 entries and the
  shell sleeps fill it at ~10 events/s, so operator-command events age out
  within a minute unless queried promptly.
- [x] **P.5 `sync`**: `fs_commit()` — verified: `[sync] filesystem committed`.
- [x] **P.6 Headless verification** over `-serial pipe:` FIFOs, `INTERACTIVE=1`:
  pause → `ps` PAUSED → resume → `ps` READY → kill → refuse/garbage paths →
  `sync` → run; done on a live `age-hi` (HIGH aging demo agent, READY
  forever, no watchdog).

## Operator safety rails

- `agent_pause/resume/kill_pid` all refuse the caller and already-dead
  targets (sched.c guards).
- Shell refuses `pause 1`/`resume 1`/`kill 1` (idle must stay runnable).
- The shell is a ring0 operator; it is not capability-checked itself. Ring3
  agents still cannot reach these paths (`CAP_ADMIN` gates them at int 0x80).
- All three verbs audit themselves, so the shell's actions appear in
  `/audit.log`.
- Note: paused components cannot heartbeat, so watchdog-armed agents
  (`svc-ok`) are reaped by `KILL_WATCHDOG` while paused. That is the
  watchdog doing its job, not a shell bug.

## Verification transcript (fresh 16 MiB disk, INTERACTIVE=1)

```
agentos> pause 24            → pid 24 paused
agentos> ps                  → [agents] 24 age-hi PAUSED HIGH … 27
agentos> resume 24           → pid 24 resumed
agentos> ps                  → [agents] 24 age-hi READY … 37
agentos> kill 24             → pid 24 killed (a supervised component will restart)
agentos> pause 1             → refuse: the idle task must stay runnable
agentos> kill xyzzy          → usage: kill <pid>
agentos> pause 9999          → no such agent (or already dead)
agentos> audit 6             → seq=1018 tick=2550 pid=9 SLEEP …
agentos> sync                → [sync] filesystem committed
```

**v1.6 released.**
