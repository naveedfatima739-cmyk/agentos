# Project 20 — Mini Shell in C

A tiny interactive command shell written in C. It reads a line, splits it
into words, runs built-ins inside the shell itself, and `fork()`s +
`execvp()`s everything else.

## Build (Linux, e.g. WSL Ubuntu)

```bash
gcc -Wall -Wextra -std=c11 -O2 -o myshell myshell.c
```

No warnings. One source file, no dependencies beyond libc/POSIX.

## Run

```bash
./myshell
```

Exit with `exit` or Ctrl+D (EOF).

## Usage

```
<cwd> myshell> <command> [arguments...]
```

The prompt always shows your current working directory.

### Built-ins

| Command | Behaviour |
|---|---|
| `exit` | terminate the shell |
| `cd [dir]` | change directory (no argument → `$HOME`) |

### Everything else

Anything else is run as an external program:

```
<cwd> myshell> ls -l
<cwd> myshell> date
<cwd> myshell> notacommand
command not found: notacommand
```

A trailing `&` runs the command in the background (the prompt returns
immediately):

```
<cwd> myshell> sleep 5 &
[background pid 459]
<cwd> myshell> date
Sun Nov 15 11:43:09 PKT 2026
```

Background children are reaped automatically (no zombies) the next time the
prompt appears.

## Features (beyond the spec)

- Prompt shows the current working directory via `getcwd()` (spec extension)
- Trailing `&` for background execution (spec extension)
- Background children auto-reaped with `waitpid(..., WNOHANG)` — no zombies
- `cd` with no argument goes to `$HOME` (POSIX convention)
- Handles EOF (Ctrl+D) and empty lines cleanly
- Argument overflow guarded (`too many arguments`)

## Files

```
myshell.c               source code
tests/input.txt         scripted test session (see report)
tests/input-output.txt  captured transcript
tests/background.txt    background-mode test
tests/background-output.txt
README.md               this file
REPORT.md               project report (problem, algorithm, tests, errors)
```

## Test transcript

See `tests/input-output.txt` and `tests/background-output.txt`.
