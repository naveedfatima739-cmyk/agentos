# Milestone M — Interactive Input + Shell (Plan)

> Goal: make AgentOS genuinely interactive — keyboard/serial input to a first-class
> console shell, all shell behavior testable headlessly via QEMU.

## Phases — all ✅ COMPLETE

- **M.1 — COM1 RX path**: UART RX interrupt (COM1 IER RDA bit + PIC unmask IRQ4) →
  IRQ4 handler → 64-byte RX ring buffer in `console.c`.
- **M.2 — `console_rx_push()` / `console_getc_nb()`**: non-blocking byte reads for
  shell polling.
- **M.3 — Interactive shell**: `shell.c` (kernel task, polls + `sys_sleep(10)`),
  line editing (backspace), built-ins `help/ps/mem/echo/whoami/halt`.
- **M.4 — Scripted headless test**: `-serial pipe:path` FIFO pair with a
  concurrent `cat path.out` reader — the full transcript verified end-to-end.

## Interactive run

```bash
make INTERACTIVE=1
mkdir -p /tmp/dr && mkfifo /tmp/dr/ser.{in,out}
qemu-system-x86_64 -kernel build/kernel.elf \
  -drive file=build/disk.img,format=raw,if=ide \
  -display none -serial pipe:/tmp/dr/ser -monitor none -no-reboot -m 128M &
cat /tmp/dr/ser.out > /tmp/rx.log &
printf 'help\n' > /tmp/dr/ser.in
```

## Verified commands (live, in order)

```
help   → command list printed
mem    → [mem] frames used=308 total=4096
whoami → AgentOS shell — interactive console v1
echo hello-agentos-interactive → hello-agentos-interactive
ps     → full agent table (shell pid 9 READY)
```

## Status

- [x] M.1 RX interrupt path
- [x] M.2 non-blocking reads
- [x] M.3 shell task + built-ins
- [x] M.4 headless scripted interaction test

**v1.3 released.**
