# Milestone Y — Brokered File Tools for Agents (Plan)

> The flagship gap: agents live in capability sandboxes — console, tools,
> memory — but cannot touch the filesystem at all. For an agent-first OS this
> is backwards: agents should be able to read and write files, brokered and
> audited, exactly like every other side effect.

## Design (two new brokered tools — no new syscall surface)

The tool broker already multiplexes side effects behind `CAP_TOOL` +
per-agent `tool_mask` + audit. File I/O plugs in as tools 10 and 11:

- **tool 10 — `file.read`**: agent passes a pointer to a user-memory request
  struct `{ path_ptr, buf_ptr, max_len }` (12 bytes, in the agent's own
  windows). The kernel validates every field against the *caller's* address
  space, opens the MyFS file, copies up to `max_len` bytes (cap 4096) into
  `buf_ptr`, returns the byte count.
- **tool 11 — `file.write`**: same shape; fresh-file semantics (unlink +
  create) so repeated runs are idempotent. `/system/` stays untouchable —
  `fs_create`/`fs_write` refuse it at the MyFS layer.

An agent can only ever touch **its own** memory (the validator checks against
the caller's page directory) — perfect isolation. `CAP_TOOL` + bit 10/11 in
its `tool_mask`, enforced at `int 0x80` exactly like existing tools; every
call audited as `AUDIT_TOOL_CALL`/`AUDIT_TOOL_DENIED`.

## Phases — all ✅ COMPLETE

- [x] **Y.1 — tools 10/11 in `tool.c`** (`file_read`, `file_write`), full
  range/string validation, 4096-byte cap, fresh-file semantics for writes,
  `/system/` refused by MyFS layer, audited via existing
  `AUDIT_TOOL_CALL`/`AUDIT_TOOL_DENIED`
- [x] **Y.2 — ring3 role 11 (`filer`)**: reads `/notes/readme.txt` —
  `file.read ok (143 bytes, starts with A)`; writes `/notes/from-agent.txt`
  — `file.write ok`. Verified live on a normal boot
- [x] **Y.3 — ring3 role 12 (`filer-denied`)**: same call, empty tool_mask,
  expects `-1` → `tool denied as expected`. Audit shows `TOOL_DENIED 10`
- [x] **Y.4 — F-phase spawns both**; gate stage 1 asserts all filer markers
  on a normal boot. Full matrix re-run green: **66/66**. (The gate also
  caught its own pid-hardcoding bug: adding two agents shifted the aging
  agent pids, and the stage-5 pause/resume/kill targets were dead —
  retargeted to dynamic `ps` discovery of age-hi/age-no, pids 26/27.)
- [x] **Y.5 — Release v1.14** — banner, ROADMAP/README/OS_SPEC, SELFTEST passes

**v1.14 released.**
