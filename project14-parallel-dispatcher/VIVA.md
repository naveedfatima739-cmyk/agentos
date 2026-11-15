# Project 14 — Parallel Job Dispatcher — Viva Prep

## Likely examiner questions and answers

**Q1. Why does your program fork N children instead of calling the
sleep() N times in one process?**
To run the sleeps concurrently. One process can only do one sleep() at a
time; N children each sleep independently and the kernel schedules them
all on separate cores — that is the whole speedup demonstration.

**Q2. Why spawn *all* children before any `wait()`?**
If the parent waited for child 1 before forking child 2, the jobs would
run sequentially. By forking everything first, every child is in the
ready queue before anyone blocks; the parent then collects them with N
calls to `wait()`.

**Q3. What does `wait(&status)` return, and in what order?**
The PID of whichever child finished *first* (completion order, not start
order). `status` encodes how the child terminated; `WIFEXITED(status)` is
true for a normal `exit()`, and `WEXITSTATUS(status)` extracts the code.

**Q4. What does the child exit with, and why?**
`exit(i)` — the job number. It is the cheapest way to tag each result so
the parent can print which job number finished, without pipes or shared
memory.

**Q5. What is the maximum exit-code value?**
255 (`exit()` truncates to 8 bits). Our job numbers are tiny; fine.

**Q6. How is this different from Project 17 (threads)?**
Threads share the same address space and communicate via shared memory
(with a mutex to avoid races). Processes get independent address spaces,
communicate via the exit status, and are heavier per instance but isolated.

**Q7. How would you extend it to do real work instead of sleep()?**
Replace the `sleep()` with any CPU-bound or I/O-bound computation — the
dispatcher skeleton stays the same: fork, work, exit(i), wait(), report.
For a real `make -jN` style build system you'd collect the actual build
exit codes the same way.

**Q8. What if fork() fails mid-loop?**
`perror("fork")` prints the reason; the loop `break`s and the parent waits
only for the children that did start, then exits 1 if none did.

**Q9. How do you know the jobs actually ran in parallel (not just
reaped quickly)?**
Compare wall time vs the sum of job sleeps: `./dispatcher 6` with jobs
sleeping 1–3 s each finishes in ~1–3 s, not ~12 s. The transcript in
`tests/timing-output.txt` shows this with `time`.

**Q10. Why is output from different children interleaved?**
All children write to the same terminal with no lock. The kernel
schedules the writes atomically per `printf` call, but order between
children is unspecified — that interleaving is itself evidence the jobs
ran concurrently.

## Demo script (5 minutes)

1. `gcc -Wall -Wextra -std=c11 -O2 -o dispatcher dispatcher.c`
2. `time ./dispatcher 3`
3. `time ./dispatcher 6` — same wall time, 6 jobs
4. Point out the exit codes printed by `wait()` in completion order
5. `./dispatcher abc` → error path; `./dispatcher` → usage error

## Numbers to quote

- 6 jobs × 1–3 s sleep → measured wall time ≈ **1–2 s**
- 3 jobs × 1–3 s sleep → measured wall time ≈ **1–3 s**
- Serial equivalent would be 6–18 s
