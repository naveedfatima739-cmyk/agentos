# Project 20 — Mini Shell — Viva Prep

## Likely examiner questions and answers

**Q1. Why do you call `fork()` for external commands but handle `cd` and `exit` inside the shell?**
`cd` changes the working directory of the *calling* process — a child can
`chdir()` all it likes, the parent never feels it. So `cd` and `exit` are
built-ins the shell handles itself. Everything else (`ls`, `date`, …) would
have no effect on the shell if run in a child, so they are forked and
executed with `execvp()`.

**Q2. What does `execvp()` do differently from `exec()`?**
`execvp()` searches the `PATH` for the program name. That is why `./myshell
> ls -l` works without typing `/bin/ls`. `execvp()` also takes the argument
vector directly (`args`), which is how the shell hands over the words it
already split.

**Q3. What happens if `execvp()` fails?**
The child prints `command not found: <name>` and exits with code 1. Nothing
in the parent is affected — the shell just prompts again.

**Q4. How does your shell avoid zombie processes?**
Background children spawned with `&` are never awaited, so they become
zombies when they exit. Each time the prompt appears the shell calls
`waitpid(-1, &status, WNOHANG)` and reaps everything already finished.

**Q5. How does line editing (backspace) work?**
On each character received the shell echoes it, stores it in the line
buffer, and on `DEL`/`BS` (0x7F/0x08) drops the last character and prints
`\b \b` to erase it on screen.

**Q6. Why is `exit 1` used in the child when exec fails instead of `return`?**
Because we are in the *child* after `fork()`. Returning from `main()` there
would leak control flow back into the parent's loop in the wrong process.
`exit(1)` ends the child only.

**Q7. What does the trailing `&` change?**
The parent prints `[background pid N]` and does not call `wait()`, so the
prompt returns immediately while the child runs on.

**Q8. How does your shell behave on Ctrl+D?**
`fgets()` returns NULL on EOF; the loop breaks and `main()` returns 0 —
a clean exit with code 0.

**Q9. What are the limits of your shell?**
No pipes, no redirection (`>`, `|`), no quoting/escapes, no job control
keys (Ctrl+Z), no environment variable expansion (`echo $HOME` prints
literally). Deliberate scope: a correct, small teaching shell.

**Q10. How would you extend it for production use?**
Add a pipe parser (split on `|`, fork per stage, connect with `pipe()` and
`dup2()`), redirection with `dup2()`, signal handling (SIGINT/SIGTSTP), and
a built-in `help`.

## Demo script (5 minutes)

1. `./myshell`
2. `ls -l` — show external command through fork/exec
3. `cd /tmp` then `pwd` — show built-in changing the directory
4. `cd` (no argument) then `pwd` — default to $HOME
5. `notacommand` — show `command not found: notacommand`
6. `sleep 5 &` then `date` — background execution
7. `exit` — `echo $?` shows 0
