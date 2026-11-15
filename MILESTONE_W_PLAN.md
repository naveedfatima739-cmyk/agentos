# Milestone W — Deep Agent Inspection + Live Re-prioritization (Plan)

> The operator could watch agents (`ps`) and administer them
> (pause/resume/kill/spawn), but not see *inside* one and not steer its
> scheduling. This milestone adds both, small and safe.

## Phases — all ✅ COMPLETE

- [x] **W.1 `inspect <pid>`** — full per-agent dump: state/prio, caps (hex +
  decoded bits, e.g. `CONSOLE|SLEEP|TOOL`), tool_mask, quota vs used, steps,
  CPU budget, deadline, wait_ticks, switches/ticks, wake, heartbeat; refuses
  dead/unused pids. Verified live: `[inspect] caps=0xFFFFFFFF CONSOLE|…`
- [x] **W.2 `prio <pid> <low|normal|high>`** — `agent_set_priority()`: refuses
  idle/caller/dead, resets wait_ticks, audits as `AUDIT_AGENT_PRIO` (new
  trailing enum value — ABI-safe). Verified live: age-hi demoted to LOW in
  `ps`, restored.
- [x] **W.3 Gate stage 5** extended with inspect/prio assertions (retargeted
  from killed pid 24 → live pid 25 after the gate's own kill test broke the
  first version — the gate caught my mistake, twice, incl. a
  `grep -E` character-class bracket bug in the assertion).
- [x] **W.4 Release v1.12** — banner, ROADMAP/README/OS_SPEC, SELFTEST passes.

## Verification note

The gate's kill test intentionally kills pid 24 before the W stage; the W
commands must target a still-live agent (pid 25). Both bugs were caught by
the gate itself and fixed; gate re-run green: **61/61** (2026-11-14).

**v1.12 released.**
