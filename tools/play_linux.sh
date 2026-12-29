#!/usr/bin/env bash
set -euo pipefail

# Linux x64 launcher for ChuChu Rocket! Universe Re-United.
# Unity 2018.4.7f1 has no native Linux IL2CPP player (Linux IL2CPP was introduced in Unity 2019.3),
# so Linux x64 runs the Windows x64 Re-United build (work/game/ChuChu.exe) via Proton or Wine + DXVK,
# preserving full visuals, audio, multiplayer, achievements, and native Mac controls.

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
GAME_DIR="${ROOT_DIR}/work/game"
EXE="${GAME_DIR}/ChuChu.exe"
RT_DLL="${GAME_DIR}/CcrRuntime.dll"

WINDOWED=0
PROTON_BIN="${PROTON:-}"
WINE_BIN="${WINE:-wine}"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --windowed)
      WINDOWED=1
      shift
      ;;
    --lan)
      export CCR_LAN="${2:?--lan requires a host or IP}"
      shift 2
      ;;
    --save-dir)
      export CCR_SAVE_DIR="${2:?--save-dir requires a path}"
      shift 2
      ;;
    --proton)
      PROTON_BIN="${2:?--proton requires a path}"
      shift 2
      ;;
    -h|--help)
      echo "Usage: $0 [--windowed] [--lan <host>] [--save-dir <dir>] [--proton <path>]"
      exit 0
      ;;
    *)
      echo "Unknown option: $1" >&2
      exit 2
      ;;
  esac
done

if [[ ! -f "${EXE}" || ! -f "${RT_DLL}" ]]; then
  echo "Missing Windows x64 Re-United build in ${GAME_DIR} (need ChuChu.exe and CcrRuntime.dll)." >&2
  echo "Build it on Windows first (tools/build.py windows <mac copy>), then copy work/game here." >&2
  exit 2
fi

export WINEDLLOVERRIDES="CcrRuntime=n,b"
ARGS=()
if [[ "${WINDOWED}" -eq 1 ]]; then
  ARGS+=(-screen-fullscreen 0 -screen-width 1280 -screen-height 720)
fi

if [[ -n "${PROTON_BIN}" ]]; then
  export STEAM_COMPAT_DATA_PATH="${STEAM_COMPAT_DATA_PATH:-${ROOT_DIR}/work/proton_prefix}"
  export STEAM_COMPAT_CLIENT_INSTALL_PATH="${STEAM_COMPAT_CLIENT_INSTALL_PATH:-${HOME}/.local/share/Steam}"
  mkdir -p "${STEAM_COMPAT_DATA_PATH}"
  exec "${PROTON_BIN}" run "${EXE}" "${ARGS[@]}"
fi

if ! command -v "${WINE_BIN}" >/dev/null 2>&1; then
  echo "Neither PROTON nor '${WINE_BIN}' found. Install Wine + DXVK or pass --proton <path>." >&2
  exit 2
fi
exec "${WINE_BIN}" "${EXE}" "${ARGS[@]}"
