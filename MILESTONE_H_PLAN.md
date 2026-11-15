# Milestone H — Native Agent Memory (Plan)

> Goal: give supervised agents a first-class memory service — store vectors,
> retrieve, query by similarity — persisted through the OS and injected into
> agent context. Fixes the "agent memory is app-level / RAG bolted on later" gap.

## Phase breakdown (each phase = build + QEMU test before the next)

- **H1 — Memory API (in-kernel agent memory table)**: store / retrieve / query.
- **H2 — On-disk vector store backend** via MyFS.
- **H3 — Pluggable embedding interface** (v1 = deterministic hash embedder).
- **H4 — Ranking / top-K retrieval**.
- **H5 — Per-agent memory namespaces + access control**.
- **H6 — Scheduler integration (context injection)**.

## H1 — Memory API

- Kernel module `memory.c/.h`: per-agent entry table
  (`agent_pid`, `key`, `vec[MEM_DIM=4]`, `stamp`), `MEM_MAX` capacity.
- C API: `mem_save(agent_pid, key, vec)`, `mem_query(agent_pid, qvec, &best_key,
  &best_score, &count)`.
- Similarity = dot product on uint32 vectors; best match = max score.
- Syscalls:
  - `15 SYS_MEM_SAVE` — ebx=key, ecx/edx/esi/ebp = v0..v3 → save vector for the
    calling task's pid; returns 0/-1.
  - `16 SYS_MEM_QUERY` — ebx=key, ecx/edx/esi/ebp = qv0..qv2? see below.
- Result convention: `SYS_MEM_QUERY` returns `eax = count`, `ebx = best_key`,
  `ecx = best_score`.

## H2 — On-disk vector store backend

- Persist saved memories through the existing MyFS (commit + journal replay).
- Flush policy: commit on `SYS_MEM_SAVE`.

## H3 — Pluggable embedding interface

- `embed(text_or_key, dim) -> vec`; v1 implementation = deterministic hash vector.

## H4 — Ranking / top-K

- `mem_query_top(agent_pid, q, k, out_keys, out_scores)`.

## H5 — Per-agent memory namespaces + access control

- Namespace = agent identity; agents may only touch their own memories.

## H6 — Scheduler integration (context injection)

- `SYS_AGENT_MEMORY` (or agent runtime fetch) returns the agent's context vector
  before the next step.

## H verification

- H demo in the supervisor: store two vectors, query with one → exact match with
  the expected score; `SELFTEST=1` ring0 panic regression still passes.
