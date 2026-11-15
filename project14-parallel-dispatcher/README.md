# Project 14 — Parallel Job Dispatcher

Starts N worker processes, each doing a fake job (a random 1–3 second
`sleep`), waits for all of them, and reports the exit code of each.

The point of the program: prove that the jobs run **in parallel**, not one
after another — 6 jobs finish in ~1–3 seconds, not ~12.

## Build (Linux, e.g. WSL Ubuntu)

```bash
gcc -Wall -Wextra -std=c11 -O2 -o dispatcher dispatcher.c
```

No warnings. One file, libc only.

## Run

```bash
./dispatcher 3
./dispatcher 6
```

`atoi()` parses `argv[1]`; it must be a positive integer.

## Example output

```
Job 1 started, pid 477
Job 2 started, pid 478
Job 6 started, pid 482
Child pid 480 exited with code 4
Child pid 477 exited with code 1
All jobs complete (ran 6 job(s) in 1 s)
```

Note the start lines can print out of job-number order — every child is
running concurrently. The `wait()` loop reports children in *completion*
order, which is not the same as start order.

## Error handling

| Invocation | Result |
|---|---|
| `./dispatcher` | `usage: ./dispatcher <job-count>`, exit 1 |
| `./dispatcher abc` | `dispatcher: job count must be a positive number`, exit 1 |
| `./dispatcher 0` | same, exit 1 |
| `./dispatcher -3` | same, exit 1 |
| `fork()` failure | `fork: …` via `perror`, runs as many jobs as were started |

## How the parallelism is visible

```bash
$ time ./dispatcher 6      # 6 jobs, each 1–3 s of sleep
real    0m1.0s             # NOT ~12 s
```

All children call `sleep()` and are descheduled simultaneously; the parent
only `wait()`s after spawning all of them. Total wall time ≈ the **longest
single job**, not the sum — the report shows several timed runs.

## Files

```
dispatcher.c              source
tests/timing-output.txt   captured transcript (3 and 6 jobs)
README.md                 this file
REPORT.md                 project report
```

## Implementation details

- `argv[1]` → `atoi`; validated (> 0).
- Parent spawns N children in a loop; children print their PID, sleep
  `rand() % 3 + 1` seconds, then `exit(i)` with their job number as the
  code.
- Parent waits N times with `wait(&status)`, printing
  `WEXITSTATUS(status)` per completed child.
- `fork()` failure → `perror("fork")`, keeps whichever jobs spawned
  successfully, waits for those, then exits 1 if none could start.
- `time(NULL)` is used for a friendly wall-time print at the end.
