#!/bin/bash
# ChuChu Rocket! Universe Re-United
# setup.sh : from the Mac disk image in "Original Game Files" to a playable Windows build in work/game. Run in Git Bash; safe to run again (finished steps are skipped).
# Needs: 7-Zip, Python 3.12 (py launcher), about 6 GB of disk. ReUnited.exe downloads portable copies of what is missing and passes them in SEVENZIP and CCR_PYTHON.
# Downloads about 850 MB the first time.
set -euo pipefail; cd "$(dirname "$0")"; Z="${SEVENZIP:-/c/Program Files/7-Zip/7z.exe}"; PY=work/venv/Scripts/python.exe; mkdir -p work/dl
py312() { if [ -n "${CCR_PYTHON:-}" ]; then "$CCR_PYTHON" "$@"; else py -3.12 "$@"; fi; }
step() { echo "== $*"; }
if [ $# -gt 0 ]; then SOURCE=$1; else
  shopt -s nullglob
  images=("Original Game Files/"*.dmg "Original Game Files/"*.app)
  [ ${#images[@]} -eq 1 ] || { echo "Pass the path to one Mac .app or .dmg to setup.sh."; exit 1; }
  SOURCE=${images[0]}
fi
step "Mac edition bonus: 271 cut-level bundles. Open CutLevels.cmd after setup. Some unfinished levels may not load."
step "check source"
APP=$(py312 -X utf8 tools/source.py --resolve "$SOURCE" | tr -d '\r')
APP=$(cygpath -u "$APP")
printf '%s\n' "$(cygpath -m "$APP")" > work/source.txt
get() { # file url sha256
  [ -f "work/dl/$1" ] || { curl -sSLf -o "work/dl/$1.part" "$2" && mv "work/dl/$1.part" "work/dl/$1"; }
  echo "$3 *work/dl/$1" | sha256sum -c --quiet - || { echo "checksum mismatch: $1"; return 1; }; }
step "downloads"; U=https://download.unity3d.com/download_unity/b9a993fd1334
get unity-il2cpp-win.exe $U/TargetSupportInstaller/UnitySetup-Windows-IL2CPP-Support-for-Editor-2018.4.7f1.exe e455f4bed2314439ad9b116b2540cc2c779beb4dc5caef2456e3124d438f82af & a=$!
get UnitySetup64.exe $U/Windows64EditorInstaller/UnitySetup64.exe bed4fcdedeca911e6efec536f7b7c2460587cf4317ab382dda3601e66ebad2c4 & b=$!
get llvm-mingw.zip https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/llvm-mingw-20261215-ucrt-x86_64.zip 3a8a99a53ba23f48e8f9c41214e3170a97aeb1b0b7d9dd2eb4e2c514669a2797 & c=$!
get il2cppdumper-win.zip https://github.com/Perfare/Il2CppDumper/releases/download/v6.7.46/Il2CppDumper-win-v6.7.46.zip f5fc60dfc5c034c1ff3fc651514416ebd47658a63493207734537fd25fa2dea2 & d=$!
for j in $a $b $c $d; do wait $j; done
step "extract"
[ -d work/unitywin/player ] || { "$Z" x -y -owork/unitywin work/dl/unity-il2cpp-win.exe >/dev/null; mv 'work/unitywin/$INSTDIR$_59_' work/unitywin/player; }
[ -d work/llvm ] || "$Z" x -y -owork/llvm work/dl/llvm-mingw.zip >/dev/null
[ -d work/dl/il2cppdumper-win ] || "$Z" x -y -owork/dl/il2cppdumper-win work/dl/il2cppdumper-win.zip >/dev/null
[ -d work/editor ] || "$Z" x -y -owork/editor work/dl/UnitySetup64.exe -r "unity default resources" D3Dcompiler_47.dll il2cpp-api-functions.h >/dev/null
for f in "$APP/Frameworks/GameAssembly.dylib" "$APP/Resources/Data/il2cpp_data/Metadata/global-metadata.dat" "$APP/Resources/Data/globalgamemanagers"; do [ -s "$f" ] || { echo "missing: $f"; exit 1; }; done
step "python"; [ -x $PY ] || py312 -m venv work/venv
if ! cmp -s requirements.txt work/venv/installed.txt; then
  $PY -m pip install -q -r requirements.txt
  cp requirements.txt work/venv/installed.txt
fi
step "il2cpp metadata"
if [ ! -f work/dump/script.json ]; then mkdir -p work/dump; sed -i 's/"RequireAnyKey": true/"RequireAnyKey": false/' work/dl/il2cppdumper-win/config.json; W="$(cygpath -aw "$APP")"
  work/dl/il2cppdumper-win/Il2CppDumper.exe "$W\\Frameworks\\GameAssembly.dylib" "$W\\Resources\\Data\\il2cpp_data\\Metadata\\global-metadata.dat" "$(cygpath -w "$PWD/work/dump")" </dev/null >/dev/null; [ -s work/dump/script.json ]; fi
$PY tools/macho_syms.py "$APP/Frameworks/GameAssembly.dylib" e | tail -1 | tr ' ' '\n' | tr -d '\r' | sed 's/^_//' | grep il2cpp_ | sort -u > work/mac_exports.txt
step "recompile"; mkdir -p gen build; ./build.sh >/dev/null
step "assets"; G=work/game; D="$G/ChuChu Rocket Universe_Data"; V=work/unitywin/player/Variations/win64_nondevelopment_il2cpp; mkdir -p "$D/Resources"
$PY tools/convert_assets.py "$APP/Resources/Data" "$D" | tail -1
cp "work/editor/Editor/Data/PlaybackEngines/windowsstandalonesupport/Variations/win64_nondevelopment_mono/Data/Resources/unity default resources" "$D/Resources/"
cp $V/WindowsPlayer.exe "$G/ChuChu Rocket Universe.exe"; cp $V/UnityPlayer.dll $V/UnityCrashHandler64.exe build/GameAssembly.dll build/CcrRuntime.dll $G/
[ -f "$APP/Resources/PlayerIcon.icns" ] && $PY tools/app_icon.py win "$APP/Resources/PlayerIcon.icns" "$G/ChuChu Rocket Universe.exe" || true
step "done: $G/ChuChu Rocket Universe.exe"
