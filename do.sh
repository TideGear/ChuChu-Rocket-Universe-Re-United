#!/bin/bash
# do.sh "<input line>" ... [@seconds] [+shot] : feed the running test instance; +name takes a screenshot into work/t/name.png
cd "$(dirname "$0")"; read P W < work/t/pid
for a in "$@"; do case "$a" in @*) sleep "${a#@}";; +*) powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -ProcId $W -Out "$(cygpath -w "$PWD/work/t/${a#+}.png")" >/dev/null || echo "no window";; *) echo "$a" >> work/t/in.txt;; esac; done
