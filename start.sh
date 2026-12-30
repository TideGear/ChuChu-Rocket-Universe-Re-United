#!/bin/bash
# start.sh : launch a windowed test instance with the scripted input feed and leave it running; pid in work/t/pid
cd "$(dirname "$0")/work/game"; rm -f player.log runtime.log ../t/screenmgr.reg ../t/screenmgr.none; : > ../t/in.txt; export CCR_INPUT="$(cygpath -m "$PWD/../t/in.txt")"
MSYS2_ARG_CONV_EXCL="*" reg.exe export 'HKCU\Software\SEGA\ChuChu Rocket! Universe' "$(cygpath -w "$PWD/../t/screenmgr.reg")" /y >/dev/null 2>&1 || : > ../t/screenmgr.none
nohup ./"ChuChu Rocket Universe.exe" ${WIN--screen-fullscreen 0 -screen-width 1280 -screen-height 720} -logFile "$(cygpath -w "$PWD/player.log")" "$@" >/dev/null 2>&1 & P=$!; sleep 1; echo "$P $(cat /proc/$P/winpid)" > ../t/pid; cat ../t/pid
