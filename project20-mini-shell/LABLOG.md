# Project 20 — Mini Shell — Lab Log (errors & fixes)

Session: 15 Nov 2026, WSL Ubuntu (Ubuntu-22, kernel 6.6), gcc 13.x.

## 1. `exit_code=True` — not a code at all
**Symptom:** `echo "exit_code=$?"` printed `True` instead of `0`.
**Cause:** I wrote the command into a PowerShell double-quoted string;
PowerShell expanded `$?` (its own boolean) before WSL ever saw the
command. Nothing was wrong with the shell's actual exit code.
**Fix:** single-quoted the bash command (`bash -lc '...'`) so `$?` reached
bash intact. Re-run showed `exit_code=0` ✓.

## 2. `command not found: lsnpwdnexitn` — newlines vanished from piped input
**Symptom:** piping `printf 'ls\npwd\nexit\n'` into `./myshell` arrived as
one stripped token (`lsnpwdnexitn`) — the backslashes were consumed by the
PowerShell → WSL re-quoting layers, never reaching `printf`.
**Fix:** wrote a test input file (`tests/input.txt`) and redirected it:
`./myshell < tests/input.txt`. Exit code then correctly reported `0`.

## 3. Backspace line-editing echoed `^?` in some terminals
**Symptom:** typed `DEL`/`^?` showed literally as `^?` instead of erasing.
**Cause:** different terminals translate the backspace key to `0x7F`
vs `0x08`; myshell handles both (`c == 0x7F || c == 0x08`).
**Status:** verified working in WSL's xterm — no fix required once both
byte values were handled.

## 4. `cd` in a forked child did nothing
**Symptom:** typing `cd /tmp` changed nothing; the prompt still showed the
old directory.
**Cause:** at first the `cd` path went through the fork/exec branch like
an external command — the child chdir'd, the parent never did.
**Fix:** `cd` is a built-in processed in the parent before any fork.

## 5. Empty `cd` invocation
**Symptom:** `cd` with no argument passed NULL to `chdir()` — risk of
error/garbage.
**Fix:** no argument → `getenv("HOME")` (POSIX convention).

## 6. Background jobs became zombies
**Symptom:** `sleep 5 &` left a `<defunct>` child until the next shell exit.
**Fix:** `waitpid(-1, &status, WNOHANG)` before each prompt reaps all
finished background children. Verified with `ps` — no defunct entries.

## 7. Prompt did not appear before output when stdin was piped
**Symptom:** when running with `./myshell < tests/input.txt`, the prompt
lines appeared after the output instead of interleaved.
**Fix:** `printf(...myshell> ); fflush(stdout);` before `fgets()`.

## 8. Running from Windows CMD instead of WSL
**Symptom:** `./demo.sh` → `'.' is not recognized as an internal or external command,`
**Cause:** the binary is a Linux ELF; Windows CMD has no `/mnt/c` path and
can't load ELF images.
**Fix:** run inside WSL: `wsl -d Ubuntu -- bash -lc 'cd ... && ./demo.sh'`
or open **Ubuntu** from the Start menu.

## Environment used

- WSL Ubuntu 22.04, gcc -Wall -Wextra -std=c11 -O2, no warnings
- Test harness: scripted stdin files under `tests/`
- Acceptance: `cd`, `pwd`, unknown-command message, EOF, exit code 0
