#!/usr/bin/env bash
set -euo pipefail

# Compile libReUnitedMac.dylib (x86_64) for native Mac 1.2.1 (Intel & Apple Silicon via Rosetta 2),
# install it inside the staged .app bundle, and ad-hoc sign for local execution.
if [[ $# -lt 1 ]]; then
  echo "Usage: $0 <staged .app path>" >&2
  exit 2
fi

APP_PATH="$1"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_DYLIB="${APP_PATH}/Contents/Frameworks/libReUnitedMac.dylib"

if [[ ! -d "${APP_PATH}/Contents/Frameworks" ]]; then
  echo "Error: ${APP_PATH}/Contents/Frameworks not found" >&2
  exit 2
fi

clang++ -arch x86_64 -mmacosx-version-min=10.15 -std=c++20 -O2 -dynamiclib -DCCR_STANDALONE_MP \
  -install_name "@executable_path/../Frameworks/libReUnitedMac.dylib" \
  "${SCRIPT_DIR}/reunited_mac.cpp" \
  "${SCRIPT_DIR}/../apple/rt_apple.cpp" \
  "${SCRIPT_DIR}/../android_rt/rt_profile.cpp" \
  "${SCRIPT_DIR}/../android_rt/rt_mp_ui.cpp" \
  "${SCRIPT_DIR}/../android_rt/rt_ach_ui.cpp" \
  "${SCRIPT_DIR}/../multiplayer.cpp" \
  -o "${OUT_DYLIB}"

codesign --force --deep --sign - "${APP_PATH}"
echo "Built and ad-hoc signed: ${APP_PATH}"
echo "Launch with optional LAN override: CCR_LAN=192.168.1.50 open \"${APP_PATH}\""
