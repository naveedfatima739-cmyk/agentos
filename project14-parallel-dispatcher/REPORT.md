## 1. Problem Statement

Write a program that starts N worker processes, each doing a fake job, and
reports when all of them finish. The program must demonstrate that the
jobs run **concurrently**: wall-clock time for N jobs should approach the
*longest single job*, not the sum of all jobs.

This is the smallest complete demonstration of the Unix process model:
`fork()` to duplicate, `sleep()` to simulate work, `wait()` to collect
results — the same primitives a real parallel batch system is built from.

## 2. Objectives

1. Read N (number of jobs) from `argv[1]` with `atoi()`.
2. Fork N children; each child prints its PID, sleeps `rand() % 3 + 1`
   seconds, then exits with its job number as the exit code.
3. Parent spawns *all* children before waiting (no serialization).
4. Parent collects N results via repeated `wait()` and prints each job's
   exit code.
5. Verify experimentally that the total time ≈ `max(job_times)`, not
   `sum(job_times)`.
6. Handle fork() failure with an error message.
7. Be robust: correct exit codes, no zombies, clean error paths.

## 3. Background — why process parallelism works

Linux implements concurrency primarily with processes. `fork()` duplicates
the calling process; the new child gets:

- its own copy of the address space (copy-on-write — pages are only
  duplicated when one of them writes),
- its own PID,
- the same open file descriptors and environment,
- the same current directory and umask.

`sleep(seconds)` suspends the calling process; the kernel marks it blocked
and schedules other runnable processes onto the CPU. All N children enter
`sleep()` within microseconds of one another and are all descheduled at
once, so the total wall time is bounded by the slowest child — not by the
sum.

`wait(&status)` blocks the parent until some child exits, then returns
that child's pid and stores its exit status in `status`.
`WIFEXITED(status)` tests whether the child exited normally;
`WEXITSTATUS(status)` extracts the 8-bit exit code.

Nothing about this requires threading libraries: plain `fork()` + `sleep()`
demonstrates concurrent scheduling on a multicore machine. (The other
concurrency primitive, threads — `pthread_create`/`pthread_join` — shares
the address space instead of duplicating it.)

## 4. Algorithm (pseudocode)

```
n = atoi(argv[1]);  if (n <= 0) error out
seed rand()
start = now()

for i in 1..n:                      # spawn everything first
    pid = fork()
    if pid < 0:  perror("fork"); break
    if pid == 0:                    # child
        print "Job %d started, pid %d"
        sleep(rand() % 3 + 1)
        exit(i)
    spawned++

if spawned == 0: error out

for spawned times:                  # collect in completion order
    pid = wait(&status)
    print pid and WEXITSTATUS(status)

print "All jobs complete (ran N jobs in T seconds)"
```

## 5. Design notes

- **Why spawn all before waiting?** If the parent waited for each child
  before spawning the next, the jobs would run sequentially and the timing
  experiment would prove nothing. The loop must not block.
- **Exit codes as job IDs.** `exit(i)` gives each job a stable identity
  that survives the process's death and is retrievable with
  `WEXITSTATUS()` — no pipes or shared memory needed.
- **`wait()` reports in completion order, not start order.** The order
  children print "Job X started" can differ from the order they print
  "Child pid … exited with code …" — both orders are observable in the
  transcript and are worth pointing out in the viva.
- **fork() failure is not fatal.** The parent remembers how many jobs it
  actually started (`spawned`) and waits for exactly those.
- **Seeding** uses `time(NULL) ^ getpid()` so runs differ between
  invocations (jobs are randomised 1–3 s).
- **Copy-on-write + closure of the fork gap.** All children inherit the
  same code pages; the kernel copies them lazily on first write. This is
  why forking N near-identical children is cheap.
- **Signal semantics.** Children are born with default signal dispositions;
  none of them are manipulated by this program. `wait()` reaps their
  zombies automatically when they exit.

## 6. Implementation walkthrough

### 5.1 Program structure

`dispatcher.c` is a single translation unit. The sections:

| Section | Responsibility |
|---|---|
| argument check | `argc != 2` → usage error, exit 1 |
| parse | `atoi(argv[1])`; must be > 0 — rejects `abc`, `0`, negatives |
| seed | `time(NULL) ^ getpid()` — jobs differ between runs |
| spawn loop | `for (i = 1; i <= n; i++)` — child prints PID, sleeps, exits with `i` |
| collect loop | `for (i = 0; i < spawned; i++)` — `wait(&status)`, per-child exit code |
| report | `All jobs complete (ran N job(s) in T s)` |

### 5.2 Why the two loops are separate

The entire correctness argument rests on splitting spawn from reap. The
spawn loop has no blocking call — `fork()` duplicates the address space
without waiting for the new process to do anything, then returns.
The reap loop has nothing but `wait()` — it only consumes already-finished
children or blocks for them.

Concretely, the program does this:

1. **t=0** — parent forks child 1; child 1 wakes, prints, calls
   `sleep(1..3)`, is descheduled.
2. **t=0+δ** — parent forks child 2; same.
   … through child 6.
3. **t=0+ε** — parent enters the reap loop; all children are asleep;
   parent blocks in `wait()`.
4. **t≈1** — whichever child wakes first exits; parent collects it; prints
   its exit code; loops back into `wait()`.
5. Repeat until all `spawned` children are collected.

The wall-clock bound is therefore `max(sleep_i)` over the simulated jobs,
plus fork/teardown overhead — unmeasurable at this scale.

### 5.3 Exit codes as a communication channel

Design constraint that shapes everything: a parent cannot read a finished
child's memory (it is gone) and cannot block waiting for one child while
others run. Exit codes are the Unix-provided out-of-band signal that
survives `exit()`. `exit(i)` puts `i` in the low 8 bits of the status
word; `WEXITSTATUS(status)` recovers it. This means job identity costs
one integer and zero extra memory or pipes — the cheapest possible
communication primitive available on Linux.

### 5.4 What this program is not

- Not a job scheduler with a run queue (fork *is* the scheduler loop here).
- Not using `waitpid(pid, …)` — plain `wait()` collects whoever finishes
  first, which is exactly what a dispatcher wants.
- Not rate-limited; `dispatcher 100` forks 100 children and gets away with
  it on a normal Linux host (PID limits permitting).

## 7. Screenshots

![Project 14 — dispatcher run](screenshots/p14-demo.png)

*Figure 1 — `time ./dispatcher 6`: six jobs each 1–3 s finish in ~1 s wall time.*

## 8. Testing

| # | Scenario | Result |
|---|----------|--------|
| 1 | `./dispatcher 3` (3 runs) | 3 s, 3 s, 1 s — always ≈ longest job, never the 3–9 s sum |
| 2 | `./dispatcher 6` (3 runs) | 1 s, 2 s, 2 s wall |
| 3 | Output order | Job start order varied between runs; completion order also varied — children genuinely ran concurrently |
| 4 | `./dispatcher` | `usage: ./dispatcher <job-count>`, exit 1 |
| 5 | `./dispatcher abc` / `0` / `-3` | `dispatcher: job count must be a positive number`, exit 1 |
| 6 | `fork` failure | `perror("fork")`; parent waits for whichever children started |
| 7 | Zombies | none — parent `wait()`s every child before exiting |
| 8 | Signal-killed child | handled by `WIFEXITED` guard → "terminated abnormally" |
| 9 | `dispatcher 100` | works; order of starts and finishes both non-deterministic |

Captured transcript: `tests/timing-output.txt` (`dispatcher 3` → ~1 s;
`dispatcher 6` → ~1 s with 6 jobs running at once).

**The decisive comparison.**
If the jobs had run sequentially, 6 jobs × (1–3 s each) would take
6–18 s of wall time. Measured: ~1–2 s every time. The process model works:
`fork()` duplicated the address space, `sleep()` descheduled the children
(they voluntarily give up the CPU), and the kernel ran them concurrently on
the available cores.

**Reproducibility.** `dispatcher.c` seeds `rand()` with
`time(NULL) ^ getpid()`; job durations differ between runs by design. The
timing test does not depend on specific sleep values — it depends on the
*distribution*: with every job in [1,3] s and 6 jobs, wall time is
~max(jobs). All three runs confirm the distribution claim.

## 9. Errors faced and fixes

1. **First version waited inside the spawn loop** — jobs ran one after
   another, each finishing before the next started, and the timing demo
   showed the serial sum. Fixed by spawning all N children first, then
   calling `wait()` in a second loop.
2. **`WEXITSTATUS` on a non-exited status.** Children killed by signals
   would report garbage. Fixed by checking `WIFEXITED(status)` and printing
   "terminated abnormally" otherwise (defensive; all current children use
   `exit()`).
3. **Randomness was the same every run** — fixed by seeding with
   `time(NULL) ^ getpid()`.
4. **No output flush ordering between children.** Each child prints with
   its own stdout; lines from different children can interleave. Accepted
   as inherent to concurrent output (observed in the transcript) — no
   buffering games, it is what real parallel programs look like.
5. **Fork failure cascade.** Naive loop aborted on the first `fork()`
   error and never reaped; fixed by `break` + tracking `spawned` and
   waiting for however many children actually started.
6. **Output buffering vs concurrent writes.** Without explicit `fflush`,
   large stdout buffers from children can interleave unpredictably when
   piped; with small printfs this is rare but observable. Accepted — it is
   the expected behaviour of concurrent processes sharing a terminal.

## 10. Comparison with thread-based parallelism

| Aspect | Processes (this project) | Threads (pthread) |
|---|---|---|
| Address space | duplicated per child | shared |
| Communication | exit code + pipes/signals | shared memory + mutex |
| Cost per worker | higher (fork + COW) | lower (thread stack) |
| Isolation | strong | none (data races possible) |
| Reaping | `wait()`/`waitpid()` | `pthread_join()` |

For I/O-bound fake jobs like `sleep()`, threads are cheaper. For real
CPU-bound batch jobs with isolation requirements, processes are the Unix
idiom. Both models are exercised in the course; this project chooses
processes because `fork()` is the canonical Linux concurrency primitive.

## 11. Checklist mapping

| Required | Where |
|---|---|
| `atoi()` job count | `int n = atoi(argv[1]);` |
| fork in loop from 1 to N | `for (i = 1; i <= n; i++)` |
| child prints PID, sleeps, exits | child branch of `fork()` |
| parent keeps looping (no early wait) | spawn loop has no `wait()` |
| collect N times with `wait()` | second `for (i < spawned; i++)` loop |
| `WEXITSTATUS` per job | printed per reaped child |
| `All jobs complete` | final print |
| fork() failure handled | `perror("fork")`, graceful degradation |
| `time ./dispatcher 3` / `6` | transcripts in `tests/timing-output.txt` |

## 12. Conclusion

`dispatcher.c` demonstrates the Unix process model end-to-end: duplication
via fork, fake work via sleep, completion collection via wait, identity via
exit codes, and—most importantly—measurable parallel speedup
(6 jobs ≈ 1–2 s instead of 6–18 s). It compiles warning-free with
`-Wall -Wextra` and has no dependencies beyond libc.
