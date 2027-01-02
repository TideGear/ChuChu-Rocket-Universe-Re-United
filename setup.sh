#!/bin/bash
# ChuChu Rocket! Universe Re-United
# setup.sh : from the Mac disk image in "Original Game Files" to a playable Windows build in work/game. Run in Git Bash; safe to run again (finished steps are skipped).
# Needs: 7-Zip, Python 3.12 (py launcher), about 4 GB of disk. ReUnited.exe downloads portable copies of what is missing and passes them in SEVENZIP and CCR_PYTHON.
# Builds Mac 1.3.0 or 1.2.1, whichever it is given. With several copies in the folder and no path, it takes the newest version.
# Downloads about 270 MB (1.3.0) or 830 MB (1.2.1) the first time and deletes the archives after unpacking them.
set -euo pipefail; cd "$(dirname "$0")"; Z="${SEVENZIP:-/c/Program Files/7-Zip/7z.exe}"; PY=work/venv/Scripts/python.exe; mkdir -p work/dl
py312() { if [ -n "${CCR_PYTHON:-}" ]; then "$CCR_PYTHON" "$@"; else py -3.12 "$@"; fi; }
step() { echo "== $*"; }
export SEVENZIP="$(cygpath -m "$Z")"
if [ $# -gt 0 ]; then SOURCE=$1; else SOURCE=$(py312 -X utf8 tools/source.py --find "Original Game Files" | tr -d '\r'); echo "Using $SOURCE"; fi
step "check source"
FOUND=$(py312 -X utf8 tools/source.py --resolve "$SOURCE" | tr -d '\r'); VERSION=${FOUND##*$'\n'}
APP=$(cygpath -u "${FOUND%$'\n'*}"); step "Mac $VERSION"
printf '%s\n' "$(cygpath -m "$APP")" > work/source.txt
# folder archive url sha256 [names]: download an archive, unpack it into a folder and delete it. A finished folder is used again, also offline.
# Releases before 2026.12.30.2 left no .sha256 file. They used these same versions, and their folders are complete if they finished the game. Remove that exception when a version changes.
unpacked() {
  local dir=$1 file=work/dl/$2 url=$3 sum=$4 have; shift 4
  have=$(cat "$dir.sha256" 2>/dev/null) || [ ! -f "work/game/ChuChu Rocket Universe.exe" ] || have=$sum
  if [ ! -d "$dir" ] || [ "$have" != "$sum" ]; then
    [ -f "$file" ] || { curl -sSLf --retry 3 -o "$file.part" "$url" && mv "$file.part" "$file"; } || { echo "Could not download ${file##*/}. Check your internet connection and run setup again." >&2; return 1; }
    echo "$sum *$file" | sha256sum -c --status - || { rm -f "$file"; echo "The download of ${file##*/} was damaged. Run setup again." >&2; return 1; }
    rm -rf "$dir.part"
    if [ "${1:-}" = unity2020 ]; then py312 tools/unity_installer.py "$file" "$dir.part"; else "$Z" x -y "-o$dir.part" "$file" "$@" >/dev/null; fi && rm -rf "$dir" && mv "$dir.part" "$dir" || { echo "Could not unpack ${file##*/}. Check that the drive has about 4 GB free and run setup again." >&2; return 1; }
  fi
  echo "$sum" > "$dir.sha256"; rm -f "$file"; }
step "download and unpack tools"; jobs=()
if [ $VERSION = 1.2.1 ]; then U=https://download.unity3d.com/download_unity/b9a993fd1334; PLAYER=work/unitywin/player
  unpacked work/unitywin unity-il2cpp-win.exe $U/TargetSupportInstaller/UnitySetup-Windows-IL2CPP-Support-for-Editor-2018.4.7f1.exe e455f4bed2314439ad9b116b2540cc2c779beb4dc5caef2456e3124d438f82af & jobs+=($!)
  unpacked work/editor UnitySetup64.exe $U/Windows64EditorInstaller/UnitySetup64.exe bed4fcdedeca911e6efec536f7b7c2460587cf4317ab382dda3601e66ebad2c4 -r "unity default resources" D3Dcompiler_47.dll il2cpp-api-functions.h & jobs+=($!)
else PLAYER=work/unitywin2020
  unpacked $PLAYER unity-il2cpp-win-2020.exe https://download.unity3d.com/download_unity/b3b2c6512326/TargetSupportInstaller/UnitySetup-Windows-IL2CPP-Support-for-Editor-2020.3.12f1.exe 09b513cffd766ee32c3e041db491d6d99c44190cc0889acd12c6011197626073 unity2020 & jobs+=($!)
fi
unpacked work/llvm llvm-mingw.zip https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/llvm-mingw-20261215-ucrt-x86_64.zip 3a8a99a53ba23f48e8f9c41214e3170a97aeb1b0b7d9dd2eb4e2c514669a2797 & jobs+=($!)
if [ -f work/dump/script.json ] && [ "$(cat work/edition.txt 2>/dev/null || echo 1.2.1)" = $VERSION ]; then rm -f work/dl/il2cppdumper*.zip; else unpacked work/dl/il2cppdumper-win il2cppdumper-win.zip https://github.com/Perfare/Il2CppDumper/releases/download/v6.7.46/Il2CppDumper-win-v6.7.46.zip f5fc60dfc5c034c1ff3fc651514416ebd47658a63493207734537fd25fa2dea2 & jobs+=($!); fi
failed=0; for j in "${jobs[@]}"; do wait $j || failed=1; done; [ $failed = 0 ] || exit 1
[ $VERSION != 1.2.1 ] || [ -d work/unitywin/player ] || mv 'work/unitywin/$INSTDIR$_59_' work/unitywin/player
for f in "$APP/Frameworks/GameAssembly.dylib" "$APP/Resources/Data/il2cpp_data/Metadata/global-metadata.dat" "$APP/Resources/Data/globalgamemanagers"; do [ -s "$f" ] || { echo "missing: $f"; exit 1; }; done
# Moving the folder or removing the Python it was made with breaks a venv.
step "python"; $PY -m pip --version >/dev/null 2>&1 || { rm -rf work/venv; py312 -m venv work/venv; }
if ! cmp -s requirements.txt work/venv/installed.txt; then
  $PY -m pip install -q -r requirements.txt
  cp requirements.txt work/venv/installed.txt
fi
# What was compiled from the other version is no use here. Builds from before 1.3.0 was supported have no edition.txt.
if [ "$(cat work/edition.txt 2>/dev/null || echo 1.2.1)" != $VERSION ]; then rm -rf work/dump work/mac_exports.txt work/level-audit.json gen build/*.o build/*.dll build/test; fi
echo $VERSION > work/edition.txt
step "il2cpp metadata"
if [ ! -f work/dump/script.json ]; then mkdir -p work/dump; $PY tools/machlib.py "$APP/Frameworks/GameAssembly.dylib" work/dump/GameAssembly.dylib; sed -i 's/"RequireAnyKey": true/"RequireAnyKey": false/' work/dl/il2cppdumper-win/config.json; W="$(cygpath -aw "$APP")"
  work/dl/il2cppdumper-win/Il2CppDumper.exe "$(cygpath -w "$PWD/work/dump/GameAssembly.dylib")" "$W\\Resources\\Data\\il2cpp_data\\Metadata\\global-metadata.dat" "$(cygpath -w "$PWD/work/dump")" </dev/null >/dev/null; rm work/dump/GameAssembly.dylib; [ -s work/dump/script.json ]; fi
$PY tools/macho_syms.py "$APP/Frameworks/GameAssembly.dylib" e | tail -1 | tr ' ' '\n' | tr -d '\r' | sed 's/^_//' | grep il2cpp_ | sort -u > work/mac_exports.txt
step "recompile"; mkdir -p gen build; ./build.sh >/dev/null
step "assets"; echo "This build was not finished. Run setup again." > work/unfinished.txt; G=work/game; D="$G/ChuChu Rocket Universe_Data"; V=$PLAYER/Variations/win64_nondevelopment_il2cpp
[ "$(cat $G/edition.txt 2>/dev/null || echo 1.2.1)" = $VERSION ] || rm -rf "$G"
mkdir -p "$D/Resources"; echo $VERSION > $G/edition.txt
$PY tools/convert_assets.py "$APP/Resources/Data" "$D" | tail -1
if [ "$VERSION" = 1.3.0 ]; then
  $PY -X utf8 tools/cut_import.py --windows "$SOURCE" "$D/StreamingAssets/AssetBundles/osx"
fi
R=$V; if [ $VERSION = 1.2.1 ]; then R=work/editor/Editor/Data/PlaybackEngines/windowsstandalonesupport/Variations/win64_nondevelopment_mono; else cp $V/baselib.dll $G/; fi
cp "$R/Data/Resources/unity default resources" "$D/Resources/"
cp $V/WindowsPlayer.exe "$G/ChuChu Rocket Universe.exe"; cp $V/UnityPlayer.dll $V/UnityCrashHandler64.exe build/GameAssembly.dll build/CcrRuntime.dll $G/
[ -f "$APP/Resources/PlayerIcon.icns" ] && $PY tools/app_icon.py win "$APP/Resources/PlayerIcon.icns" "$G/ChuChu Rocket Universe.exe" || true
rm -f work/unfinished.txt
step "done: $G/ChuChu Rocket Universe.exe"
