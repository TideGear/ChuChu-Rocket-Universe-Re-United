#!/bin/bash
# stop.sh : stop the instance launched by start.sh and restore Unity display registry settings
cd "$(dirname "$0")"; read P W < work/t/pid; powershell -NoProfile -Command "\$p=Get-Process -Id $W -ErrorAction SilentlyContinue; if (\$p -and \$p.ProcessName -eq 'ChuChu Rocket Universe') { Stop-Process -Id $W -Force; 'stopped $W' } else { 'not running' }"
REG='HKCU\Software\SEGA\ChuChu Rocket! Universe'
if [ -f work/t/screenmgr.reg ]; then MSYS2_ARG_CONV_EXCL="*" reg.exe delete "$REG" /f >/dev/null 2>&1 || true; MSYS2_ARG_CONV_EXCL="*" reg.exe import "$(cygpath -w "$PWD/work/t/screenmgr.reg")" >/dev/null 2>&1 || true; rm -f work/t/screenmgr.reg; elif [ -f work/t/screenmgr.none ]; then MSYS2_ARG_CONV_EXCL="*" reg.exe delete "$REG" /f >/dev/null 2>&1 || true; rm -f work/t/screenmgr.none; fi
