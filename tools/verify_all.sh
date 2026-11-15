#!/bin/bash
# ============================================================
# AgentOS release verification gate.
#
# Runs the full headless regression matrix inside WSL Ubuntu:
#   1. normal build + fresh-disk boot (FATAL=0, demos complete)
#   2. SELFTEST ring0 divide-by-zero -> clean FATAL halt
#   3. TAMPER=1 -> boot #1 arms /boot.enforce, boot #2 refuses
#   4. CRYPTOTEST=1 -> SHA-256 + RSA-2048 known-answer tests PASS
#   5. INTERACTIVE=1 -> FIFO-driven operator session (pause/resume/kill/sync)
#      + file management, spawn, update status, dmesg, fsck, fsinfo, hexdump,
#      audit-save; pids discovered dynamically from ps
#   6. CRASHTEST=1 -> boot #1 crashes post-journal-commit, boot #2 replays
#   7. RAM-disk fallback boot (no -drive): ram0, small layout, demos complete
#   8. signed boot end-to-end: arm enforce -> verify -> tamper refusal
#   9. tree restored to a normal build with a fresh 16 MiB disk
#
# Exits 0 iff every stage passes. Run from anywhere:
#   bash tools/verify_all.sh        # or: make verify   (inside kernel/)
# ============================================================
set -u

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO_ROOT=$(cd "$SCRIPT_DIR/.." && pwd)
KERNEL_DIR="$REPO_ROOT/kernel"
cd "$KERNEL_DIR" || { echo "FATAL: cannot cd to $KERNEL_DIR"; exit 2; }

WORK=$(mktemp -d /tmp/agentos_verify.XXXXXX)
LOG="$WORK/logs"
mkdir -p "$LOG"
DISK="$WORK/disk.img"
PASS=0
FAIL=0

pass() { PASS=$((PASS + 1)); printf 'ok    %s\n' "$*"; }
fail() { FAIL=$((FAIL + 1)); printf 'FAIL  %s\n' "$*"; }

expect_grep() { # <logfile> <ERE> <label>
    if grep -qE -- "$2" "$1" 2>/dev/null; then pass "$3"; else fail "$3 (pattern not found: $2)"; fi
}
expect_absent() { # <logfile> <ERE> <label>
    if grep -qE -- "$2" "$1" 2>/dev/null; then fail "$3 (unexpected match: $2)"; else pass "$3"; fi
}

new_disk() { rm -f "$DISK"; qemu-img create -f raw "$DISK" 16M >/dev/null || { echo "FATAL: qemu-img"; exit 2; }; }

boot_disk() { # <logfile> <seconds>
    timeout "$2" qemu-system-x86_64 -kernel build/kernel.elf \
        -drive file="$DISK",format=raw,if=ide \
        -display none -serial stdio -no-reboot -m 128M >"$1" 2>&1 || true
}

boot_noram() { # <logfile> <seconds> — no drive: exercises the ram0 fallback
    timeout "$2" qemu-system-x86_64 -kernel build/kernel.elf \
        -display none -serial stdio -no-reboot -m 128M >"$1" 2>&1 || true
}

build() { # <flag args...>  (make clean first; recreates nothing else)
    make clean >/dev/null || { echo "FAIL  make clean"; FAIL=$((FAIL + 1)); return 1; }
    make "$@" >"$LOG/build.log" 2>&1 || { echo "FAIL  make $* (see $LOG/build.log)"; FAIL=$((FAIL + 1)); return 1; }
    return 0
}

build_sign() { # <flag args...> — two-pass signed image via `make sign`
    make clean >/dev/null || { echo "FAIL  make clean"; FAIL=$((FAIL + 1)); return 1; }
    make sign "$@" >"$LOG/build_sign.log" 2>&1 || { echo "FAIL  make sign $* (see $LOG/build_sign.log)"; FAIL=$((FAIL + 1)); return 1; }
    return 0
}

echo "============================================================"
echo " AgentOS release verification gate ($(date -u +%Y-%m-%dT%H:%M:%SZ))"
echo " kernel dir: $KERNEL_DIR"
echo " scratch:    $WORK"
echo "============================================================"
########## Stage 1 — normal build, fresh disk ##########
echo "==== [1/9] normal build + fresh-disk boot ===="
if build; then
    new_disk
    boot_disk "$LOG/s1.log" 55
    expect_grep "$LOG/s1.log" "AgentOS v1\.[0-9]+"                       "stage 1: banner present"
    expect_grep "$LOG/s1.log" "formatted a new MyFS volume"           "stage 1: fresh volume formatted"
    expect_grep "$LOG/s1.log" "paging enabled"                        "stage 1: paging up"
    expect_grep "$LOG/s1.log" "double-indirect: ok"                   "stage 1: MyFS double-indirect round-trip"
    expect_grep "$LOG/s1.log" "filer\] file.read ok"                  "stage 1: ring3 agent brokered file.read"
    expect_grep "$LOG/s1.log" "filer\] file.write ok"                 "stage 1: ring3 agent brokered file.write"
    expect_grep "$LOG/s1.log" "filer-denied\] tool denied as expected" "stage 1: maskless tool call denied"
    expect_grep "$LOG/s1.log" "delta=0"                               "stage 1: unlink reclaims all blocks"
    expect_grep "$LOG/s1.log" "All milestone demos complete"          "stage 1: demos complete"
    expect_grep "$LOG/s1.log" "halt requested"                        "stage 1: clean halt"
    if [ "$(grep -c FATAL "$LOG/s1.log")" = "0" ]; then pass "stage 1: no FATAL lines"; else fail "stage 1: FATAL lines present"; fi
else
    fail "stage 1: build failed"
fi

########## Stage 2 — SELFTEST regression ##########
echo "==== [2/9] SELFTEST ring0 divide-by-zero ===="
if build SELFTEST=1; then
    new_disk
    boot_disk "$LOG/s2.log" 8
    expect_grep "$LOG/s2.log" "Divide-by-zero"                        "stage 2: ring0 #0 raised"
    expect_grep "$LOG/s2.log" "System halted"                         "stage 2: clean halt after panic"
else
    fail "stage 2: build failed"
fi

########## Stage 3 — TAMPER: arm then refuse ##########
echo "==== [3/9] TAMPER two-boot refusal ===="
if build TAMPER=1; then
    new_disk
    boot_disk "$LOG/s3a.log" 55
    expect_grep "$LOG/s3a.log" "armed /boot.enforce"                  "stage 3: boot #1 arms /boot.enforce"
    expect_grep "$LOG/s3a.log" "demos complete"                       "stage 3: boot #1 otherwise healthy"
    boot_disk "$LOG/s3b.log" 8
    expect_grep "$LOG/s3b.log" "ENFORCED: image is unsigned; boot refused" "stage 3: boot #2 refused by gate"
    expect_absent "$LOG/s3b.log" "demos complete"                     "stage 3: boot #2 never reached demos"
else
    fail "stage 3: build failed"
fi

########## Stage 4 — crypto known-answer tests ##########
echo "==== [4/9] CRYPTOTEST known-answer tests ===="
if build CRYPTOTEST=1; then
    new_disk
    boot_disk "$LOG/s4.log" 55
    expect_grep "$LOG/s4.log" "\[cryptotest\] empty: PASS"            "stage 4: SHA-256 empty-string KAT"
    expect_grep "$LOG/s4.log" "\[cryptotest\] abc: PASS"              "stage 4: SHA-256 abc KAT"
    expect_grep "$LOG/s4.log" "\[cryptotest\] quick-fox: PASS"        "stage 4: SHA-256 quick-brown-fox KAT"
    expect_grep "$LOG/s4.log" "\[cryptotest\] rsa-2048: PASS"         "stage 4: RSA-2048 verify KAT"
    expect_absent "$LOG/s4.log" "cryptotest\] .*FAIL"                 "stage 4: no crypto FAILs"
else
    fail "stage 4: build failed"
fi

########## Stage 5 — interactive operator session ##########
echo "==== [5/9] INTERACTIVE FIFO operator session ===="
if build INTERACTIVE=1; then
    new_disk
    rm -rf "$WORK/dr"; mkdir -p "$WORK/dr"
    mkfifo "$WORK/dr/ser.in" "$WORK/dr/ser.out"
    qemu-system-x86_64 -kernel build/kernel.elf \
        -drive file="$DISK",format=raw,if=ide \
        -display none -serial pipe:"$WORK/dr/ser" -monitor none -no-reboot -m 128M &
    QEMU=$!
    cat "$WORK/dr/ser.out" >"$LOG/s5.log" &
    READER=$!
    sleep 45
    printf 'help\n'     >"$WORK/dr/ser.in"; sleep 2
    printf 'ps\n'       >"$WORK/dr/ser.in"; sleep 2
    HI_PID=$(awk '/age-hi/ {print $2; exit}' "$LOG/s5.log")
    NO_PID=$(awk '/age-no/ {print $2; exit}' "$LOG/s5.log")
    echo "      (discovered: age-hi pid=$HI_PID, age-no pid=$NO_PID)"
    if [ -z "$HI_PID" ] || [ -z "$NO_PID" ]; then
        fail "stage 5: could not discover age-hi/age-no pids from ps output"
    else
        pass "stage 5: agent pids discovered from ps"
    fi
    printf "pause $HI_PID\n" >"$WORK/dr/ser.in"; sleep 1.5
    printf 'ps\n'       >"$WORK/dr/ser.in"; sleep 1.5
    printf "resume $HI_PID\n">"$WORK/dr/ser.in"; sleep 1.5
    printf 'ps\n'       >"$WORK/dr/ser.in"; sleep 1.5
    printf "kill $HI_PID\n"  >"$WORK/dr/ser.in"; sleep 1.5
    printf 'pause 1\n'  >"$WORK/dr/ser.in"; sleep 1
    printf 'kill xyzzy\n' >"$WORK/dr/ser.in"; sleep 1
    printf 'touch /notes/r-verify.txt\n' >"$WORK/dr/ser.in"; sleep 1
    printf 'echo gate-append-works >> /notes/r-verify.txt\n' >"$WORK/dr/ser.in"; sleep 1
    printf 'cp /notes/r-verify.txt /notes/r-verify2.txt\n' >"$WORK/dr/ser.in"; sleep 1
    printf 'mv /notes/r-verify2.txt /notes/r-verify3.txt\n' >"$WORK/dr/ser.in"; sleep 1
    printf 'cat /notes/r-verify3.txt\n' >"$WORK/dr/ser.in"; sleep 1
    printf 'rm /notes/r-verify.txt\n' >"$WORK/dr/ser.in"; sleep 1
    printf 'rm /notes/r-verify3.txt\n' >"$WORK/dr/ser.in"; sleep 1
    printf 'spawn 1\n'  >"$WORK/dr/ser.in"; sleep 1.5
    printf 'update status\n' >"$WORK/dr/ser.in"; sleep 1.5
    printf 'dmesg 512\n' >"$WORK/dr/ser.in"; sleep 1.5
    printf 'fsck\n' >"$WORK/dr/ser.in"; sleep 2
    printf 'fsinfo\n' >"$WORK/dr/ser.in"; sleep 1.5
    printf 'hexdump /notes/readme.txt 32\n' >"$WORK/dr/ser.in"; sleep 1.5
    printf "inspect $NO_PID\n" >"$WORK/dr/ser.in"; sleep 1.5
    printf 'verify\n' >"$WORK/dr/ser.in"; sleep 1.5
    printf "prio $NO_PID low\n" >"$WORK/dr/ser.in"; sleep 1.5
    printf 'ps\n' >"$WORK/dr/ser.in"; sleep 1.5
    printf "prio $NO_PID normal\n" >"$WORK/dr/ser.in"; sleep 1.5
    printf 'stat /notes/readme.txt\n' >"$WORK/dr/ser.in"; sleep 1
    printf 'uptime\n' >"$WORK/dr/ser.in"; sleep 1
    printf 'sync\n'     >"$WORK/dr/ser.in"; sleep 1.5
    printf 'audit-save\n' >"$WORK/dr/ser.in"; sleep 7
    kill $QEMU 2>/dev/null || true
    wait $QEMU 2>/dev/null || true
    kill $READER 2>/dev/null || true
    wait $READER 2>/dev/null || true
    if [ "${DEBUG_GATE:-0}" = "1" ]; then
        cp "$LOG/s5.log" /mnt/c/Users/USer/AppData/Local/Temp/opencode/gate_s5_debug.log 2>/dev/null || true
    fi
    expect_grep "$LOG/s5.log" "handing control to the shell"          "stage 5: supervisor hands over"
    expect_grep "$LOG/s5.log" "AgentOS shell v10"                        "stage 5: shell v10 banner"
    expect_grep "$LOG/s5.log" "pid $HI_PID paused"                     "stage 5: pause accepted"
    expect_grep "$LOG/s5.log" "age-hi[[:space:]]+PAUSED"               "stage 5: ps shows PAUSED"
    expect_grep "$LOG/s5.log" "pid $HI_PID resumed"                     "stage 5: resume accepted"
    expect_grep "$LOG/s5.log" "pid $HI_PID killed"                      "stage 5: kill accepted"
    expect_grep "$LOG/s5.log" "idle task must stay runnable"          "stage 5: idle-kill refused"
    expect_grep "$LOG/s5.log" "usage: kill <pid>"                     "stage 5: garbage pid rejected"
    expect_grep "$LOG/s5.log" "touched /notes/r-verify.txt"           "stage 5: touch creates file"
    expect_grep "$LOG/s5.log" "gate-append-works"                     "stage 5: >> append + cat round-trip"
    expect_grep "$LOG/s5.log" "copied"                                "stage 5: cp works"
    expect_grep "$LOG/s5.log" "moved"                                 "stage 5: mv works"
    expect_grep "$LOG/s5.log" "spawned ring3-a pid="                  "stage 5: supervised ring3 spawn"
    expect_grep "$LOG/s5.log" "verify slot-a"                         "stage 5: update status reports slot-a"
    expect_grep "$LOG/s5.log" "\[dmesg\] end"                           "stage 5: dmesg runs to completion"
    expect_grep "$LOG/s5.log" "fsck: clean"                            "stage 5: fsck audits the volume clean"
    expect_grep "$LOG/s5.log" "\\[fsinfo\\] data start"                  "stage 5: fsinfo prints geometry"
    expect_grep "$LOG/s5.log" "AgentOS native storage"                   "stage 5: hexdump shows file bytes"
    expect_grep "$LOG/s5.log" "audit-save\] wrote"                     "stage 5: audit-save flushes the ring"
    expect_grep "$LOG/s5.log" "\\[inspect\\] caps="                     "stage 5: inspect shows caps"
    expect_grep "$LOG/s5.log" "\\[verify\\] match            yes"        "stage 5: verify status reports a matching image"
    expect_grep "$LOG/s5.log" "tool_mask="                            "stage 5: inspect shows tool mask"
    expect_grep "$LOG/s5.log" "priority set to low"                   "stage 5: prio demote accepted"
    expect_grep "$LOG/s5.log" "priority set to normal"                "stage 5: prio restore accepted"
    expect_grep "$LOG/s5.log" "age-no.*LOW"                           "stage 5: ps confirms demotion"
    expect_grep "$LOG/s5.log" "inode="                                 "stage 5: stat prints inode info"
    expect_grep "$LOG/s5.log" "\[uptime\]"                             "stage 5: uptime prints"
    expect_grep "$LOG/s5.log" "filesystem committed"                  "stage 5: sync commits"
else
    fail "stage 5: build failed"
fi

########## Stage 6 — crash recovery (journal replay) ##########
echo "==== [6/9] CRASHTEST two-boot journal replay ===="
if build CRASHTEST=1; then
    new_disk
    boot_disk "$LOG/s6a.log" 55
    expect_grep "$LOG/s6a.log" "SIMULATED CRASH"                      "stage 6: boot #1 crashed after journal commit"
    boot_disk "$LOG/s6b.log" 55
    expect_grep "$LOG/s6b.log" "journal replay"                        "stage 6: boot #2 replayed the journal"
    expect_grep "$LOG/s6b.log" "recovered /crash.txt"                  "stage 6: crashed file recovered intact"
    expect_grep "$LOG/s6b.log" "SIMULATED CRASH"                       "stage 6: crash hook fires on every boot (by design)"
    expect_grep "$LOG/s6b.log" "survived a crash"                      "stage 6: crashed payload is byte-exact"
    expect_absent "$LOG/s6b.log" "FATAL"                               "stage 6: no FATAL lines"
else
    fail "stage 6: build failed"
fi

########## Stage 7 — RAM-disk fallback boot ##########
echo "==== [7/9] RAM-disk fallback boot (ram0) ===="
if build; then
    boot_noram "$LOG/s7.log" 55
    expect_grep "$LOG/s7.log" "block device: ram0"                     "stage 7: ram0 fallback detected"
    expect_grep "$LOG/s7.log" "formatted a new MyFS volume"            "stage 7: small (2 MiB) layout formatted"
    expect_grep "$LOG/s7.log" "double-indirect: ok"                    "stage 7: double-indirect works on ram0"
    expect_grep "$LOG/s7.log" "All milestone demos complete"           "stage 7: demos complete on ram0"
    expect_absent "$LOG/s7.log" "FATAL"                                "stage 7: no FATAL lines"
else
    fail "stage 7: build failed"
fi

########## Stage 8 — signed boot, end-to-end ##########
echo "==== [8/9] signed boot: arm -> enforce -> tamper refusal ===="
if build_sign INTERACTIVE=1; then
    new_disk
    rm -rf "$WORK/dr4"; mkdir -p "$WORK/dr4"
    mkfifo "$WORK/dr4/ser.in" "$WORK/dr4/ser.out"
    qemu-system-x86_64 -kernel build/kernel.elf \
        -drive file="$DISK",format=raw,if=ide \
        -display none -serial pipe:"$WORK/dr4/ser" -monitor none -no-reboot -m 128M &
    QEMU=$!
    cat "$WORK/dr4/ser.out" >"$LOG/s8a.log" &
    READER=$!
    sleep 22
    printf 'echo 1 > /boot.enforce\n' >"$WORK/dr4/ser.in"; sleep 2
    printf 'halt\n' >"$WORK/dr4/ser.in"; sleep 2
    kill $QEMU 2>/dev/null || true
    wait $QEMU 2>/dev/null || true
    kill $READER 2>/dev/null || true
    wait $READER 2>/dev/null || true
    expect_grep "$LOG/s8a.log" "Demos complete; handing control to the shell"  "stage 8: signed image boots (permissive)"
    expect_grep "$LOG/s8a.log" "wrote"                               "stage 8: /boot.enforce was created"

    boot_disk "$LOG/s8b.log" 55
    expect_grep "$LOG/s8b.log" "enforced: signed image integrity OK" "stage 8: enforced boot verifies"
    expect_grep "$LOG/s8b.log" "Demos complete; handing control to the shell"  "stage 8: verified image runs demos"

    OFF=$(grep -abo -m1 "GDT loaded" build/kernel.elf | cut -d: -f1 || true)
    if [ -n "$OFF" ]; then
        printf '\xFF' | dd of=build/kernel.elf bs=1 seek="$OFF" conv=notrunc 2>/dev/null
        boot_disk "$LOG/s8c.log" 8
        expect_grep "$LOG/s8c.log" "signature mismatch; boot refused" "stage 8: tampered image refused"
        expect_absent "$LOG/s8c.log" "demos complete"                 "stage 8: refusal happens before demos"
    else
        fail "stage 8: signed-region marker string not found in image"
    fi
else
    fail "stage 8: signed build failed"
fi

########## Stage 9 — restore the tree ##########
echo "==== [9/9] restore normal build + fresh disk ===="
if build; then
    make disk >/dev/null 2>&1 || { mkdir -p build; qemu-img create -f raw build/disk.img 16M >/dev/null; }
    [ -f build/kernel.elf ] && [ -f build/disk.img ] && pass "stage 9: tree left clean (normal build + 16 MiB disk)"
else
    fail "stage 9: rebuild failed"
fi

echo
echo "============================================================"
echo " AgentOS verification gate: $PASS passed, $FAIL failed"
echo " logs: $LOG"
echo "============================================================"
[ "$FAIL" -eq 0 ]
