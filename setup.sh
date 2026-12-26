#!/bin/bash
# ChuChu Rocket! Universe Re-United
# setup.sh : from the Mac disk image in "Original Game Files" to a playable Windows build in work/game. Run in Git Bash; safe to run again (finished steps are skipped).
# Needs: 7-Zip, Python 3.12 (py launcher), .NET runtime for Il2CppDumper, about 6 GB of disk. Downloads about 850 MB the first time.
set -euo pipefail; cd "$(dirname "$0")"; Z="${SEVENZIP:-/c/Program Files/7-Zip/7z.exe}"; PY=work/venv/Scripts/python.exe; mkdir -p work/dl
step() { echo "== $*"; }
get() { # file url md5
  [ -f "work/dl/$1" ] || { curl -sSLf -o "work/dl/$1.part" "$2" && mv "work/dl/$1.part" "work/dl/$1"; }
  [ -z "${3:-}" ] || echo "$3 *work/dl/$1" | md5sum -c --quiet - || { echo "checksum mismatch: $1"; return 1; }; }
step "downloads"; U=https://download.unity3d.com/download_unity/b9a993fd1334
get unity-il2cpp-win.exe $U/TargetSupportInstaller/UnitySetup-Windows-IL2CPP-Support-for-Editor-2018.4.7f1.exe 348f34b1c158296e46546277c01c77d3 & a=$!
get UnitySetup64.exe $U/Windows64EditorInstaller/UnitySetup64.exe e628e42cf74ef98408338ce60ff002f5 & b=$!
get llvm-mingw.zip https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/llvm-mingw-20261215-ucrt-x86_64.zip & c=$!
get il2cppdumper.zip https://github.com/Perfare/Il2CppDumper/releases/download/v6.7.46/Il2CppDumper-net6-win-v6.7.46.zip & d=$!
for j in $a $b $c $d; do wait $j; done
step "extract"; DMG=$(ls "Original Game Files/"*.dmg | head -1); APP="work/dmg/Chu Chu Rocket Universe.app/Contents"
# 7-Zip returns 2 for the image's symbolic links, which are not needed; the files that matter are checked below
[ -d "$APP" ] || "$Z" x -y -owork/dmg "$DMG" >/dev/null || true
[ -d work/unitywin/player ] || { "$Z" x -y -owork/unitywin work/dl/unity-il2cpp-win.exe >/dev/null; mv 'work/unitywin/$INSTDIR$_59_' work/unitywin/player; }
[ -d work/llvm ] || "$Z" x -y -owork/llvm work/dl/llvm-mingw.zip >/dev/null
[ -d work/dl/il2cppdumper ] || "$Z" x -y -owork/dl/il2cppdumper work/dl/il2cppdumper.zip >/dev/null
[ -d work/editor ] || "$Z" x -y -owork/editor work/dl/UnitySetup64.exe -r "unity default resources" D3Dcompiler_47.dll il2cpp-api-functions.h >/dev/null
for f in "$APP/Frameworks/GameAssembly.dylib" "$APP/Resources/Data/il2cpp_data/Metadata/global-metadata.dat" "$APP/Resources/Data/globalgamemanagers"; do [ -s "$f" ] || { echo "missing: $f"; exit 1; }; done
step "python"; [ -x $PY ] || { py -3.12 -m venv work/venv; $PY -m pip install -q -r requirements.txt; }
step "il2cpp metadata"
if [ ! -f work/dump/script.json ]; then mkdir -p work/dump; sed -i 's/"RequireAnyKey": true/"RequireAnyKey": false/' work/dl/il2cppdumper/config.json; W="$(cygpath -w "$PWD/$APP")"
  work/dl/il2cppdumper/Il2CppDumper.exe "$W\\Frameworks\\GameAssembly.dylib" "$W\\Resources\\Data\\il2cpp_data\\Metadata\\global-metadata.dat" "$(cygpath -w "$PWD/work/dump")" </dev/null >/dev/null; [ -s work/dump/script.json ]; fi
$PY tools/macho_syms.py "$APP/Frameworks/GameAssembly.dylib" e | tail -1 | tr ' ' '\n' | tr -d '\r' | sed 's/^_//' | grep il2cpp_ | sort -u > work/mac_exports.txt
step "recompile"; mkdir -p gen build; ./build.sh >/dev/null
step "assets"; G=work/game; D="$G/ChuChu Rocket Universe_Data"; V=work/unitywin/player/Variations/win64_nondevelopment_il2cpp; mkdir -p "$D/Resources"
$PY tools/convert_assets.py "$APP/Resources/Data" "$D" | tail -1
cp "work/editor/Editor/Data/PlaybackEngines/windowsstandalonesupport/Variations/win64_nondevelopment_mono/Data/Resources/unity default resources" "$D/Resources/"
cp $V/WindowsPlayer.exe "$G/ChuChu Rocket Universe.exe"; cp $V/UnityPlayer.dll $V/UnityCrashHandler64.exe build/GameAssembly.dll build/CcrRuntime.dll $G/
step "done: $G/ChuChu Rocket Universe.exe"
