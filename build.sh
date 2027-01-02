#!/bin/bash
# Rebuild everything that is compiled: recompiled image, generated thunks, runtime.
set -e; cd "$(dirname "$0")"; export PATH="$(pwd -P)/work/llvm/$(ls work/llvm)/bin:$PATH"; PY=./work/venv/Scripts/python.exe
APP="work/dmg/Chu Chu Rocket Universe.app/Contents"
if [ -s work/source.txt ]; then APP=$(cygpath -u "$(cat work/source.txt)"); fi
$PY tools/gen.py "$APP/Frameworks/GameAssembly.dylib"
V=$(cat work/edition.txt 2>/dev/null || echo 1.2.1)   # the game version, from setup.sh
$PY tools/recomp.py "$APP/Frameworks/GameAssembly.dylib" build/GameAssembly.dll $V &
FL="-std=c++20 -O2 -Wall -Wno-misleading-indentation"; [ $V = 1.2.1 ] || FL="$FL -DCCR_GAME_130=1"
for f in src/libc src/net src/cxx src/main src/api src/plugins src/achievements src/achievements_ui src/multiplayer src/multiplayer_ui gen/icalls; do o=build/$(basename $f).o; if [ ! -f $o ] || [ $f.cpp -nt $o ] || [ src/rt.h -nt $o ] || [ src/achievements.h -nt $o ] || [ src/achievement_catalog.h -nt $o ] || [ src/cut_levels_ui.h -nt $o ] || [ src/game_ui.h -nt $o ] || [ src/game_addr.h -nt $o ] || [ src/medal.h -nt $o ] || [ src/multiplayer.h -nt $o ]; then clang++ $FL -c $f.cpp -o $o & fi; done
for j in $(jobs -p); do wait $j; done
clang++ -shared -static -o build/CcrRuntime.dll build/{libc,net,cxx,main,api,plugins,achievements,achievements_ui,multiplayer,multiplayer_ui,icalls}.o -lws2_32 -ladvapi32 -lkernel32 -lxinput1_4 -luser32 -lole32 -lshell32 -lbcrypt -lwinmm
# test build: same runtime plus the scripted input feed
clang++ $FL -DCCR_TEST -c src/plugins.cpp -o build/plugins_t.o & clang++ $FL -DCCR_TEST -c src/multiplayer.cpp -o build/multiplayer_t.o & clang++ $FL -DCCR_TEST -c src/testinput.cpp -o build/testinput.o & wait; mkdir -p build/test
clang++ -shared -static -o build/test/CcrRuntime.dll build/{libc,net,cxx,main,api,plugins_t,achievements,achievements_ui,multiplayer_t,multiplayer_ui,testinput,icalls}.o -lws2_32 -ladvapi32 -lkernel32 -lxinput1_4 -luser32 -lole32 -lshell32 -lbcrypt -lwinmm
ls -la build/*.dll build/test/*.dll
