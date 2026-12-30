#!/usr/bin/env bash
set -euo pipefail

# Compile ReUnitediOS.framework (ARM64 iphoneos), install into a staged Payload/ChuChu.app,
# and repack ReUnited-iOS-Native.ipa for Xcode / sideload re-signing on your own iOS device.
if [[ $# -lt 1 ]]; then
  echo "Usage: $0 <staged Payload/ChuChu.app path> [output.ipa]" >&2
  exit 2
fi

APP_PATH="$(cd "$1" && pwd)"
PAYLOAD_DIR="$(dirname "${APP_PATH}")"
OUT_IPA="${2:-$(dirname "${PAYLOAD_DIR}")/ReUnited-iOS-Native.ipa}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FW_DIR="${APP_PATH}/Frameworks/ReUnitediOS.framework"

mkdir -p "${FW_DIR}"
cp "${SCRIPT_DIR}/Info.plist" "${FW_DIR}/Info.plist"

xcrun --sdk iphoneos clang++ -arch arm64 -miphoneos-version-min=13.0 \
  -std=c++20 -O2 -dynamiclib -DCCR_STANDALONE_MP \
  -install_name "@rpath/ReUnitediOS.framework/ReUnitediOS" \
  "${SCRIPT_DIR}/reunited_ios.cpp" \
  "${SCRIPT_DIR}/../apple/rt_apple.cpp" \
  "${SCRIPT_DIR}/../android_rt/rt_profile.cpp" \
  "${SCRIPT_DIR}/../android_rt/rt_mp_ui.cpp" \
  "${SCRIPT_DIR}/../android_rt/rt_ach_ui.cpp" \
  "${SCRIPT_DIR}/../multiplayer.cpp" \
  -o "${FW_DIR}/ReUnitediOS"

echo "Installed ReUnitediOS.framework into ${FW_DIR}"
(cd "$(dirname "${PAYLOAD_DIR}")" && zip -qry "${OUT_IPA}" Payload)
echo "Repacked unsigned IPA: ${OUT_IPA}"
echo "To install on your own device, re-sign with your Apple Developer certificate / provisioning profile:"
echo "  codesign --force --sign \"Apple Development: ...\" \"${FW_DIR}\""
echo "  codesign --force --sign \"Apple Development: ...\" \"${APP_PATH}/Frameworks/UnityFramework.framework\""
echo "  codesign --force --sign \"Apple Development: ...\" --entitlements <entitlements.plist> \"${APP_PATH}\""
