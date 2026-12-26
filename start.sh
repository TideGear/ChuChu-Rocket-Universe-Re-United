#!/bin/bash
# start.sh : launch a windowed test instance with the scripted input feed and leave it running; pid in work/t/pid
cd "$(dirname "$0")/work/game"; rm -f player.log runtime.log; : > ../t/in.txt; export CCR_INPUT="$(cygpath -m "$PWD/../t/in.txt")"
nohup ./"ChuChu Rocket Universe.exe" ${WIN--screen-fullscreen 0 -screen-width 1280 -screen-height 720} -logFile "$(cygpath -w "$PWD/player.log")" "$@" >/dev/null 2>&1 & P=$!; sleep 1; echo "$P $(cat /proc/$P/winpid)" > ../t/pid; cat ../t/pid
