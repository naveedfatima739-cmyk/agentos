#!/bin/bash
# ============================================================
# AgentOS SMP verification gate.
#
# Headless, no persistent session:
#   1. -smp 2 + INTERACTIVE console: MADT sees 2 CPUs, AP online,
#      LAPIC timer ticks on the AP increase between two `smp` samples.
#   2. default -smp 1: single-CPU fallback stays healthy.
#   3. restore the normal (non-interactive) build.
#
# Run with:  make verify-smp   (inside kernel/)
# ============================================================
set -u

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
KERNEL_DIR=$(cd "$SCRIPT_DIR/../kernel" && pwd)
cd "$KERNEL_DIR" || { echo "FATAL: cannot cd to $KERNEL_DIR"; exit 2; }

WORK=$(mktemp -d /tmp/agentos_smp_verify.XXXXXX)
LOG="$WORK/smp_interactive.log"
DISK="$WORK/disk.img"
PIPE="$WORK/pipe"
PASS=0
FAIL=0

pass() { PASS=$((PASS + 1)); printf 'ok    %s\n' "$*"; }
fail() { FAIL=$((FAIL + 1)); printf 'FAIL  %s\n' "$*"; }
expect_grep() { # <file> <ERE> <label>
    if grep -qE -- "$2" "$1" 2>/dev/null; then pass "$3"; else fail "$3"; fi
}

echo "============================================================"
echo " AgentOS SMP verification ($(date -u +%Y-%m-%dT%H:%M:%SZ))"
echo " scratch: $WORK"
echo "============================================================"

echo "==== [1/3] two-CPU boot + LAPIC timer ===="
make clean >/dev/null
if make INTERACTIVE=1 >"$WORK/build.log" 2>&1; then
    pass "interactive kernel builds"
else
    fail "interactive kernel builds"
    tail -20 "$WORK/build.log"
    echo "RESULT: $PASS passed, $FAIL failed"; exit 1
fi
qemu-img create -f raw "$DISK" 16M >/dev/null
mkdir -p "$PIPE"; mkfifo "$PIPE/ser.in" "$PIPE/ser.out"

timeout 45 qemu-system-x86_64 -smp 2 -kernel build/kernel.elf \
    -drive file="$DISK",format=raw,if=ide \
    -display none -serial pipe:"$PIPE/ser" -monitor none -no-reboot -m 128M &
QEMU_PID=$!
cat "$PIPE/ser.out" >"$LOG" &
READER_PID=$!

sleep 40
printf 'smp\n' >"$PIPE/ser.in"; sleep 2
printf 'smp\n' >"$PIPE/ser.in"; sleep 2
kill "$QEMU_PID" 2>/dev/null
kill "$READER_PID" 2>/dev/null
wait "$QEMU_PID" 2>/dev/null

expect_grep "$LOG" 'SMP: MADT reports 2 CPU'          'MADT discovers both CPUs'
expect_grep "$LOG" 'SMP: CPU 1 online'                'AP answers the SIPI'
expect_grep "$LOG" '\[smp\] 2 CPU\(s\) detected, 2 online' 'console reports 2/2 online'

T1=$(grep -E '^  cpu1 ' "$LOG" | head -1 | sed -E 's/.*ticks=([0-9]+).*/\1/')
T2=$(grep -E '^  cpu1 ' "$LOG" | sed -n '2p' | sed -E 's/.*ticks=([0-9]+).*/\1/')
if [ -n "$T1" ] && [ "$T1" -gt 0 ] 2>/dev/null; then
    pass "AP LAPIC timer ticking (ticks=$T1)"
else
    fail "AP LAPIC timer ticking (ticks=${T1:-none})"
fi
if [ -n "$T2" ] && [ -n "$T1" ] && [ "$T2" -gt "$T1" ] 2>/dev/null; then
    pass "AP tick counter advances ($T1 -> $T2)"
else
    fail "AP tick counter advances (${T1:-none} -> ${T2:-none})"
fi
if [ "$(grep -c FATAL "$LOG")" = "0" ]; then
    pass "no FATAL lines in SMP boot"
else
    fail "no FATAL lines in SMP boot"
fi

echo "==== [2/3] single-CPU boot ===="
ONELOG="$WORK/smp_one.log"
timeout 20 qemu-system-x86_64 -kernel build/kernel.elf \
    -drive file="$DISK",format=raw,if=ide \
    -display none -serial stdio -no-reboot -m 128M >"$ONELOG" 2>&1 || true
expect_grep "$ONELOG" 'SMP: MADT reports 1 CPU'       'single-CPU MADT path'
if [ "$(grep -c FATAL "$ONELOG")" = "0" ]; then
    pass "no FATAL lines in single-CPU boot"
else
    fail "no FATAL lines in single-CPU boot"
fi

echo "==== [3/3] restore normal build ===="
make clean >/dev/null && make >"$WORK/build_normal.log" 2>&1
if [ $? -eq 0 ]; then
    pass "normal kernel build restored"
else
    fail "normal kernel build restored"
fi

echo
echo "============================================================"
echo " AgentOS SMP verification: $PASS passed, $FAIL failed"
echo " log: $LOG"
echo "============================================================"
[ "$FAIL" -eq 0 ]
