#!/bin/bash
# [SHOTS="sec:file ..."] [AT="sec:command;sec:command"] run.sh <seconds> [extra args] : launch the work build windowed, stop only the process started here. $W in AT commands is its process id
cd "$(dirname "$0")/work/game"; S=$1; shift; rm -f player.log runtime.log; T="$(cygpath -w "$PWD/../t")"; PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
./"ChuChu Rocket Universe.exe" ${WIN--screen-fullscreen 0 -screen-width 1280 -screen-height 720} -logFile "$(cygpath -w "$PWD/player.log")" "$@" & P=$!
sleep 1; W=$(cat /proc/$P/winpid 2>/dev/null); echo "pid $W"; IFS=';' read -ra CM <<< "$AT"
for ((i=1;i<=S;i++)); do kill -0 $P 2>/dev/null || { echo "exited after ${i}s"; break; }
  for s in $SHOTS; do [ "${s%%:*}" = "$i" ] && $PS ../../tools/shot.ps1 -ProcId "$W" -Out "$T\\${s#*:}" >/dev/null & done
  for c in "${CM[@]}"; do [ "${c%%:*}" = "$i" ] && eval "${c#*:}" & done; sleep 1; done
if kill -0 $P 2>/dev/null; then [ -n "$KEEP" ] || { kill $P; echo "stopped after ${S}s"; }; fi
