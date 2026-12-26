#!/bin/bash
# stop.sh : stop the instance launched by start.sh
cd "$(dirname "$0")"; read P W < work/t/pid; powershell -NoProfile -Command "\$p=Get-Process -Id $W -ErrorAction SilentlyContinue; if (\$p -and \$p.ProcessName -eq 'ChuChu Rocket Universe') { Stop-Process -Id $W -Force; 'stopped $W' } else { 'not running' }"
