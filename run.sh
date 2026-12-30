#!/bin/bash
# [SHOTS="sec:file ..."] [AT="sec:command;sec:command"] run.sh <seconds> [extra args] : launch the work build windowed, stop only the process started here. $W in AT commands is its process id
cd "$(dirname "$0")/work/game"; S=$1; shift; rm -f player.log runtime.log; T="$(cygpath -w "$PWD/../t")"; PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
REG='HKCU\Software\SEGA\ChuChu Rocket! Universe'; REGB="$T\\screenmgr.reg"; rm -f "$PWD/../t/screenmgr.reg"
MSYS2_ARG_CONV_EXCL="*" reg.exe export "$REG" "$REGB" /y >/dev/null 2>&1 || true
restore_reg() { if [ -f "$PWD/../t/screenmgr.reg" ]; then MSYS2_ARG_CONV_EXCL="*" reg.exe delete "$REG" /f >/dev/null 2>&1 || true; MSYS2_ARG_CONV_EXCL="*" reg.exe import "$REGB" >/dev/null 2>&1 || true; rm -f "$PWD/../t/screenmgr.reg"; else MSYS2_ARG_CONV_EXCL="*" reg.exe delete "$REG" /f >/dev/null 2>&1 || true; fi; }
./"ChuChu Rocket Universe.exe" ${WIN--screen-fullscreen 0 -screen-width 1280 -screen-height 720} -logFile "$(cygpath -w "$PWD/player.log")" "$@" & P=$!
sleep 1; W=$(cat /proc/$P/winpid 2>/dev/null); echo "pid $W"; IFS=';' read -ra CM <<< "$AT"
for ((i=1;i<=S;i++)); do kill -0 $P 2>/dev/null || { echo "exited after ${i}s"; break; }
  for s in $SHOTS; do [ "${s%%:*}" = "$i" ] && $PS ../../tools/shot.ps1 -ProcId "$W" -Out "$T\\${s#*:}" >/dev/null & done
  for c in "${CM[@]}"; do [ "${c%%:*}" = "$i" ] && eval "${c#*:}" & done; sleep 1; done
if kill -0 $P 2>/dev/null; then [ -n "$KEEP" ] || { kill $P; wait $P 2>/dev/null || true; echo "stopped after ${S}s"; }; fi
[ -n "$KEEP" ] || restore_reg
