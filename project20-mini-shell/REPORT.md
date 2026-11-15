## 1. Problem Statement

Build a small interactive shell in C that reads commands from the user, runs
built-in commands in the shell itself, and executes everything else as a
child process. It must keep prompting until the user asks to exit, handle
errors (bad commands, missing arguments), and show the current directory in
the prompt.

A shell is the mandatory bridge between a human and the operating system:
every interactive session with a Linux box begins and ends here. Writing one
from scratch exercises the three things an operating-systems course is
really about — **reading input, creating processes, and waiting for them** —
in a compact, demonstrable program. The deliverable is not a toy parser; it
is a faithful miniature of `bash`.

## 2. Objectives

1. Print a prompt, read a line, split it into words.
2. Support `exit` and `cd` as built-ins (they cannot be spawned as
   processes because they must affect the shell itself).
3. Run all other commands with `fork()` + `execvp()`.
4. Wait for foreground commands before prompting again.
5. Extension: show the current directory in the prompt (`getcwd()`).
6. Extension: trailing `&` to run a command in the background.
7. Be robust: no buffer overflows, no zombies, clean EOF/exit handling.

## 3. Background — the Unix process model the shell sits on

A Linux process is created by `fork(2)`. `fork()` duplicates the calling
process: memory, file descriptors, environment, current directory. The new
process is a **child**; the caller is the **parent**. Every parent–child
pair has a well-defined relationship:

- The child can, at any point, replace its own image with another program
  using `exec(3)`. `execvp()` is the `v` (argument vector) + `p` (search
  `PATH`) variant: `execvp("ls", (char* const*)args)` finds `ls` on the PATH
  and starts it without the shell needing the absolute path.
- The parent waits for the child to die with `wait(2)` / `waitpid(2)`,
  learning the child's exit status.
- A child whose parent has not yet waited for it is a **zombie**; a child
  whose parent has died first is an **orphan** adopted by `init` (pid 1).
- A process can only execute code inside its own address space. Changing
  the shell's working directory is impossible from a child, which is why
  `cd` must be a *built-in*.

Understanding this model is the entire point of the project: the shell is
the simplest program that forces you to confront process creation,
program replacement, and synchronization directly.

### 3.1 Why a shell exists

Without a shell, the kernel can only run a single program per boot. A
shell lets a user launch arbitrary programs, compose them, and repeat.
Every Linux distribution ships one because it is the universal interface.

## 4. Algorithm (pseudocode)

```
loop forever:
    reap any finished background children (WNOHANG)
    print "<cwd> myshell> "
    read line with fgets();  break on EOF (Ctrl+D)
    strip the trailing newline
    if line is empty: continue

    split line into words with strtok(" ")
    if no words: continue
    if too many words: print error, continue

    if last word == "&": background = true, drop it

    if args[0] == "exit":  break
    if args[0] == "cd":
        target = args[1] if given, else $HOME
        if chdir(target) fails: perror("cd")
        continue

    pid = fork()
    if fork failed: perror("fork"), continue
    if child:
        execvp(args[0], args)
        fprintf(stderr, "command not found: %s\n", args[0])
        exit(1)
    if background:  print "[background pid %d]"
    else:           wait(NULL)
```

### 4.1 Flowchart (text)

```
        ┌───────────────────────┐
        │  reap background kids │
        └──────────┬────────────┘
                   ▼
        ┌───────────────────────┐
        │ print cwd + myshell>  │
        └──────────┬────────────┘
                   ▼
        ┌───────────────────────┐
        │ empty? ──yes──────────┼──► next loop
        └──────┬────────────────┘
               ▼
        ┌───────────────────────┐
        │ split words (strtok)  │
        └──────┬────────────────┘
               ▼
        ┌───────────────────────┐
        │ trailing '&'?         │──yes──► background = true, drop '&'
        └──────┬────────────────┘
               ▼
   ┌───────────────────────────────┐
   │ args[0]=="exit"?  ──yes──► END │
   │ args[0]=="cd"?    ──yes──► chdir, next loop │
   │ else              ──► fork()  │
   └──────┬────────────────────────┘
          ▼
   child: execvp();  on failure → "command not found", exit(1)
   parent: if background → note pid;  else wait(NULL)
          └──► next loop
```

## 5. Implementation

### 5.1 Program structure

The program is deliberately one translation unit, `myshell.c` (106 lines).
There is no parser library; tokenization is done by the standard
`strtok()`. There is no job table; background children are tracked by
simply never forgetting their pids exist, then reaped with `waitpid(...,
WNOHANG)` at the top of the next prompt cycle.

The structure is:

| Section | Responsibility |
|---|---|
| `reap_background()` | non-blocking reap of dead children (kills zombies) |
| prompt | `getcwd()` + `printf` + `fflush(stdout)` |
| read | `fgets(line, 256, stdin)` — bounded read, no overflow |
| strip newline | `line[strcspn(line, "\n")] = 0;` |
| tokenize | `strtok(line, " ")` with `ARG_MAX` bound |
| `&` handling | check last token; drop it; remember to not wait() |
| built-ins | `exit` → `break`; `cd` → `chdir(target)` in the parent |
| spawn | `fork()` → child `execvp()`, parent `wait()` or note bg pid |

### 5.2 Built-ins vs external programs

Built-ins are the only commands handled inside the shell process.
**Everything else goes to a fresh child.** This mirrors `bash` exactly.
`cd` must be in-process because a directory is a property of the process,
not of the filesystem. `exit` ends the loop — it is the only way to
terminate without external help.

External commands are launched with `fork()` + `execvp()`. The child's
`execvp()` replaces its address space with the new program; if that fails
the child prints `command not found: <name>` and exits with code 1. The
parent never sees the failure except by reading its exit status later.

### 5.3 The prompt

The prompt prints the current working directory from `getcwd()`:

```
/mnt/c/Users/USer/OneDrive/Desktop/agentos/project20-mini-shell myshell> ls -l
```

This is the single feature that makes the shell feel like a real shell and
not a test harness. It costs one syscall per prompt.

### 5.4 Background execution

Appending `&` to a command runs it in the background:

```
myshell> sleep 5 &
```

The parent prints `[background pid N]` and returns to the prompt
immediately without `wait()`. Because nobody ever `wait()`s for that child,
it would become a zombie when it finished — so `reap_background()` calls
`waitpid(-1, &status, WNOHANG)` at the top of every prompt cycle and
collects every already-finished child. That call never blocks (hence
`WNOHANG`), so it costs nothing when there is nothing to reap.

### 5.5 Memory-safety

- `fgets(line, sizeof line, stdin)` — bounded, no overflow.
- `args[ARG_MAX + 1]` with `argc >= ARG_MAX` guard — no out-of-bounds write.
- `line[strcspn(line, "\n")] = 0;` is safe even if there is no newline.
- `strcspn` returns the first `\n` position; the rest of the buffer is
  irrelevant and `fgets` NUL-terminates.

### 5.6 What this shell is *not*

- No pipes (`|`), no redirection (`<`, `>`), no quoting or escaping.
- No job control features (Ctrl+Z, `fg`, `bg`, `jobs`).
- No environment-variable expansion (`$HOME`, `$PATH`).
- `cd` does not support `-` or `..` as special arguments (though `cd ..`
  works — it is an ordinary relative path for `chdir`).
- No `.myshellrc` and no prompt customization.

These are deliberate omissions to keep the program small enough to defend
line-by-line in a viva while still being a correct, useful shell.

## 6. Screenshots

![Project 20 — scripted demo run, exit code 0](screenshots/p20-demo.png)

*Figure 1 — `demo.sh` run: `ls -l` through `exit`; `exit_code=0` confirms clean termination.*

![Project 20 — interactive session](screenshots/p20-session.png)

*Figure 2 — live session: prompt shows cwd, `cd /tmp` + `pwd` work, the unknown command reports `command not found: notacommand`.*

## 7. Testing

Scripted input (`tests/input.txt`) piped into `./myshell`; transcript
captured in `tests/input-output.txt`.

| # | Input | Expected | Got |
|---|-------|----------|-----|
| 1 | `ls -l` | directory listing | listing printed ✓ |
| 2 | `date` | current date | printed ✓ |
| 3 | `cd /tmp` then `pwd` | `/tmp` | `/tmp` ✓ |
| 4 | `cd` (no argument) then `pwd` | `$HOME` (`/home/user`) | `/home/user` ✓ |
| 5 | `notacommand` | `command not found: notacommand` | exact message ✓ |
| 6 | (empty line) | new prompt, no error | new prompt ✓ |
| 7 | `exit` | shell exits, code 0 | exit code 0 ✓ |
| 8 | `sleep 5 &` then `date` | prompt returns immediately, date prints while sleep runs | 0.036 s total ✓ |
| 9 | `cd` then `pwd` (no arg) | `$HOME` | `/home/user` ✓ |
| 10 | `echo` with 70 words | "too many arguments" | error printed, shell continues ✓ |

Notes:

- `sleep 5 &` returns to the prompt in ~0.01 s instead of 5 s — background
  execution works.
- Exit code measured with `./myshell < tests/input.txt; echo $?` → `0`.
- Background children produce no zombies (reaped before each prompt).
- EOF (Ctrl+D) terminates the shell with code 0 silently.
- The full scripted session reproduces from a fresh checkout:
  `./demo.sh` runs everything in Figure 1 in one command.

## 8. Errors faced and fixes

1. **Prompt did not flush.** `printf` without `fflush(stdout)` printed the
   prompt only after the command output when stdin was piped. Fixed with
   `fflush(stdout)` after printing the prompt.
2. **Trailing newline leaked into arguments.** `strtok(line, " ")` left the
   `\n` from `fgets` attached to the last word, so `ls\n` failed with
   "command not found". Fixed with `line[strcspn(line, "\n")] = 0;`.
3. **`cd` in a child had no effect.** First version forked for `cd` too —
   the directory changed only in the child, and the prompt kept showing the
   old one. Fixed by handling `cd` as a built-in in the parent.
4. **Empty `cd` argument.** `cd` with no argument called `chdir(NULL)` →
   crash/garbage. Fixed: default to `getenv("HOME")` when no argument given.
5. **Background jobs became zombies.** With `&`, the child finished while
   the shell went on prompting and nobody ever `wait()`ed for it. Fixed by
   reaping with `waitpid(-1, &status, WNOHANG)` at the top of each loop.
6. **Too-many-arguments overflow.** Naive word-count loop would write past
   `args[]`. Fixed with the `ARG_MAX` guard and an error message.
7. **Newlines in piped input were misparsed by the outer shell.** Passing
   multi-line input through a double-quoted string to `wsl.exe` preserved
   `\n` literally, producing bogus one-word commands such as
   `command not found: ls\npwd\nexit`. Fixed by running the test suite
   from a file (`< tests/input.txt`).
8. **PowerShell ate `$?`.** Inside double-quoted PowerShell strings, `$?`
   is expanded by PowerShell before the command runs, displaying `True`
   instead of the exit code. Fixed with single-quoted command strings.
9. **Prompt shows `?` when `getcwd()` fails.** A missing/unlinked cwd
   makes `getcwd()` return NULL; the prompt then degrades to `?` instead of
   crashing — a defensible choice.
10. **Background pid note skipped for `&`-only lines.** `myshell> &`
    produced a bare `&` and argc 0; caught by the `argc == 0` guard.

## 9. Comparison with bash

| Feature | bash | myshell |
|---|---|---|
| Prompt with cwd | ✓ (default shows cwd, customizable) | ✓ (getcwd) |
| Fork + exec model | ✓ | ✓ |
| Built-ins (`cd`, `exit`) | ✓ | ✓ |
| Background (`&`) | ✓ | ✓ |
| Pipes (`|`) | ✓ | — |
| Redirection (`>`, `|`) | ✓ | — |
| Quoting/escaping | ✓ | — |
| Variables (`$VAR`) | ✓ | — |
| Job control (`fg`, `jobs`) | ✓ | — (WNOHANG reap only) |
| History (`↑`, `history`) | ✓ | — |

myshell implements the minimal, correct core and both sanctioned
extensions. Roughly the first 80–100 bash "lines" of behaviour, in 106
lines of C.

## 10. Checklist mapping

| Required | Where |
|---|---|
| Infinite loop + prompt | `main()` `for (;;)` + `myshell>` |
| `fgets(line, …)` | `fgets(line, sizeof line, stdin)` |
| Strip newline | `line[strcspn(line, "\n")] = 0;` |
| strtok split + NULL end | words loop + `args[argc] = NULL` |
| `exit` built-in | `strcmp(args[0], "exit") == 0 → break` |
| `cd` built-in + chdir() | `cd` branch, defaults to `$HOME` |
| fork + execvp + perror | `pid == 0` branch |
| parent wait() | `waitpid(pid, NULL, 0)` |
| Extension: getcwd prompt | cwd prefix in prompt |
| Extension: trailing `&` background | `&` check + skip wait + reap |
| Tests | `tests/` transcripts above |

## 11. Conclusion

The shell does everything the brief asks and both sanctioned extensions.
It is small (106 lines), compiles warning-free with `-Wall -Wextra`, and
behaves the way a real interactive shell does: prompt with cwd, built-ins
handled in-process, external commands forked and exec'd, background jobs
tracked without blocking. Reading the source line-by-line is an honest
operating-systems tutorial: every construct (`fork`, `execvp`, `wait`,
`chdir`, `fgets`, `strtok`, `getcwd`) is load-bearing, and none is fluff.
