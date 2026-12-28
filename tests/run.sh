#!/bin/bash
# tests/run.sh : every check that needs no window (about half a minute). Exit code 0 = all passed.
cd "$(dirname "$0")/.."; PY=work/venv/Scripts/python.exe; T=work/t/tests; H=work/t/run; B=work/llvm/$(ls work/llvm)/bin; mkdir -p $T $H; bad=0
APP="work/dmg/Chu Chu Rocket Universe.app/Contents"
if [ -s work/source.txt ]; then APP=$(cygpath -u "$(cat work/source.txt)"); fi
export CCR_APP=$(cygpath -m "$APP")
(cp build/GameAssembly.dll build/CcrRuntime.dll $H/; [ -d $H/il2cpp_data ] || cp -r "$APP/Resources/Data/il2cpp_data" $H/
 $B/clang++ -O2 -static -Wno-deprecated-declarations -o $H/host.exe tests/host.cpp && cd $H && timeout 60 ./host.exe) > $T/host.txt 2>&1 &
($B/clang++ -std=c++20 -O2 -static -o $T/net.exe tests/net.cpp -lws2_32 && timeout 60 $T/net.exe) > $T/net.txt 2>&1 &
$PY tests/compile_shaders.py > $T/compile.txt 2>&1 &
wait; ($PY tests/check_layouts.py > $T/layouts.txt 2>&1 & $PY tests/compare_shaders.py > $T/compare.txt 2>&1 & wait)
ck() { if eval "$2"; then echo "ok    $1"; else echo "FAIL  $1 (see $T)"; bad=1; fi; }
ck "runtime: exceptions, files, time zone, 8-thread garbage collection" "grep -q 'GC stress:.*corrupt=0' $T/host.txt && grep -q 'Int32.Parse threw System.FormatException' $T/host.txt"
ck "sockets: connect, poll, options, wake-up pipe on the loopback address" "grep -q '^net ok' $T/net.txt"
ck "cut-level server: sources, protocol, lobbies, arrows and results" "$PY tests/test_lan.py > $T/lan.txt 2>&1"
ck "in-game multiplayer: LAN and online lobbies, invites, router setup, hostile input" "$PY tests/test_multiplayer.py > $T/multiplayer.txt 2>&1"
ck "shaders: all 2000 Metal programs compile for D3D11" "grep -q '^ok 2000 of 2000' $T/compile.txt"
ck "shaders: constant buffer layouts equal the engine's tables" "grep -q 'param ok' $T/layouts.txt && ! grep -qE 'DIFF|not in source|'bad'|Traceback' $T/layouts.txt"
ck "shaders: converted passes keep their programs and keywords" "grep -q \"'programs': 10480\" $T/compare.txt && ! grep -qE 'DIFFER|no vertex program|Traceback' $T/compare.txt"
exit $bad
