#!/bin/bash
# dispatcher demo — run ./demo.sh, then snip this window with Win+Shift+S
clear
cat <<'EOF'
==============================================
   dispatcher — Parallel Job Dispatcher (Project 14)
   gcc -Wall -Wextra -std=c11 -O2 -o dispatcher dispatcher.c
==============================================
EOF
echo
echo '$ time ./dispatcher 6'
time ./dispatcher 6
echo
echo "=============================================="
echo "   Project 14 — done"
echo "=============================================="
