#!/bin/bash
# myshell demo — run ./demo.sh, then snip this window with Win+Shift+S
clear
cat <<'EOF'
==============================================
   myshell — Mini Shell in C (Project 20)
   gcc -Wall -Wextra -std=c11 -O2 -o myshell myshell.c
==============================================
EOF
echo
echo '$ ./myshell'
./myshell <<'EOF'
ls -l
date
cd /tmp
pwd
cd
pwd
notacommand
exit
EOF
echo
echo "exit_code=$?"
echo
echo "=============================================="
echo "   Project 20 — done"
echo "=============================================="
