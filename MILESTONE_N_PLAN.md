# Milestone N — Shell Filesystem Utilities (Plan)

> Goal: make the shell a real tool, not a demo — it can now read, write and
> delete files on the MyFS volume, all verified headlessly.

## Phases — all ✅ COMPLETE

- **N.1 — Command dispatcher rewrite** (`shell.c`): proper tokeniser
  (`tokenise`, in-place split on spaces, `ARGV_MAX=16`), `>` redirect
  detection (`find_redirect`), per-command handlers.
- **N.2 — `ls [path]`**: `fs_readdir` loop, prints `[file]`/`[dir ]` prefix,
  name, size (`fs_stat`). Defaults to `/`.
- **N.3 — `cat <file>`**: `fs_open` + `fs_read` in 128-byte chunks,
  `fs_close`. Graceful "cannot open" on missing file.
- **N.4 — `echo TEXT > FILE`**: joins args between `>`, fresh-file semantics
  (`fs_unlink` + `fs_create`) so no stale tail bytes ever survive an
  overwrite; reports byte count written.
- **N.5 — `rm <file>`**: `fs_unlink` with error reporting.
- **N.6 — Headless verification**: `INTERACTIVE=1` build driven over
  `-serial pipe:` FIFOs; full write/read/delete round-trip on the live
  volume.

## Headless transcript (INTERACTIVE=1, fresh 2 MiB disk, in order)

```
[ok] supervisor prints "Demos complete; handing control to the shell."
agentos> ls
[file] boot.count  2
[dir ] notes  512/
[file] memories  84
...
agentos> ls /notes
[file] readme.txt  143
[file] large.dat  8192
agentos> cat /notes/readme.txt
AgentOS native storage is alive.
...
agentos> echo shell-fs-works-42 > /notes/from-shell.txt
wrote 18 bytes to /notes/from-shell.txt
agentos> cat /notes/from-shell.txt
shell-fs-works-42
agentos> ls /notes          → shows from-shell.txt  18
agentos> rm /notes/from-shell.txt
removed /notes/from-shell.txt
agentos> ls /notes          → back to readme.txt + large.dat only
agentos> whoami
AgentOS shell — interactive console v2
```

## Notes

- `echo X > Y` is overwrite-only (fresh-file). Append (`>>`) would require
  MyFS append support; deliberately not in this milestone.
- All operations go through the same `fs_*` layer as the demos, so journaling
  and crash recovery semantics apply identically to shell-written files.
- Shell itself is unprivileged test surface: it runs ring0 as a kernel task,
  but exercises the exact MyFS call graph ring3 agents use via `fs_*`.
- `INTERACTIVE=1` no longer optional for exercising these commands: the
  default (non-interactive) build still halts the machine after demos; the
  shell is spawned in both, but only the INTERACTIVE build hands it control.

## Status

- [x] N.1 dispatcher + tokeniser
- [x] N.2 ls
- [x] N.3 cat
- [x] N.4 echo > (fresh-file overwrite)
- [x] N.5 rm
- [x] N.6 end-to-end headless verification (round-trip + delete)

**v1.4 released.**
