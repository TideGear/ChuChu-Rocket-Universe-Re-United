"""Build a local client from an owner's copy or check compatibility without building."""
import argparse
import json
import sys
from pathlib import Path

from launcher import ROOT, prepare
from source import inspect_source, SOURCE_ERRORS

TARGETS = {
    "windows": "Requires the tested Mac 1.2.1 code and metadata on a Windows x64 build host.",
    "macos": "Requires the tested Mac 1.2.1 copy (compile & ad-hoc sign companion dylib on a Mac).",
    "linux": "Requires the tested Mac 1.2.1 copy; runs the Windows x64 build via Wine/Proton + DXVK (tools/play_linux.sh).",
    "android": "Native relink requires the tested iOS 1.3.0 copy; Mac copies can use --portable-apk or --boards.",
    "ios": "Requires the tested iOS 1.3.0 copy (compile & sign companion framework on a Mac with Xcode).",
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=TARGETS)
    parser.add_argument("source", type=Path)
    parser.add_argument("--check", action="store_true", help="Only inspect compatibility")
    parser.add_argument("--boards", action="store_true", help="Android portable engine only: build ARM64 reader and local tile graphs.")
    parser.add_argument("--apk", action="store_true", help="Android: build signed ARM64 APK (native relink for iOS 1.3.0, portable for Mac).")
    parser.add_argument("--relink", action="store_true", help="Android: force native Unity 2020.3.12f1 relink APK from iOS 1.3.0.")
    parser.add_argument("--portable-apk", action="store_true", help="Android: build the standalone portable C++ APK from Mac or iOS.")
    parser.add_argument("--lan-host", default="http://127.0.0.1:27890", help="macOS/iOS gatekeeper LAN URL (<= 37 bytes).")
    parser.add_argument("--no-dylib", action="store_true", help="macOS/iOS: skip LC_LOAD_DYLIB injection.")
    parser.add_argument("--dylib", type=Path, default=None, help="macOS: pre-compiled x86_64 libReUnitedMac.dylib (e.g. from CI).")
    parser.add_argument("--framework", type=Path, default=None, help="iOS: pre-compiled arm64 ReUnitediOS.framework dir or binary (e.g. from CI).")
    parser.add_argument("--pack-ipa", action="store_true", help="iOS: pack unsigned Payload/ into ReUnited-iOS-Native.ipa for sideloading.")
    args = parser.parse_args()
    if (args.boards or args.apk or args.relink or args.portable_apk) and (args.target != "android" or args.check):
        parser.error("--boards/--apk/--relink/--portable-apk require android without --check")
    try:
        app, report, _ = inspect_source(args.source)
        if args.target == "android":
            import android
            report["android"] = android.check(app)
        print(json.dumps(report, indent=2), flush=True)
        if args.target == "android":
            if args.boards:
                return android.prepare(app, report["platform"])
            if args.portable_apk or (args.apk and report["platform"] == "macOS" and not args.relink):
                return android.build_apk(app, report["platform"])
            if report["platform"] == "iOS" and report.get("android_relink") == "supported":
                if args.check:
                    return 0
                import build_android_relink
                build_android_relink.build_apk(args.source)
                return 0
            print("Unavailable.", TARGETS["android"], "See docs/roadmap.md.", file=sys.stderr)
            return 2
        if args.target == "macos":
            if report["platform"] != "macOS" or report.get("macos") != "supported":
                print("Unavailable.", report.get("macos", TARGETS["macos"]), file=sys.stderr)
                return 2
            if args.check:
                return 0
            import patch_macos
            patch_macos.patch_macos(
                args.source,
                lan_host=args.lan_host,
                inject_dylib=not args.no_dylib,
                dylib_path=args.dylib,
            )
            return 0
        if args.target == "ios":
            if report["platform"] != "iOS" or report.get("ios") != "supported":
                print("Unavailable.", report.get("ios", TARGETS["ios"]), file=sys.stderr)
                return 2
            if args.check:
                return 0
            import patch_ios
            patch_ios.patch_ios(
                args.source,
                lan_host=args.lan_host,
                inject_dylib=not args.no_dylib,
                framework_path=args.framework,
                pack_ipa=args.pack_ipa,
            )
            return 0
        if args.target == "linux":
            if report["platform"] != "macOS" or report.get("windows") != "supported":
                print("Unavailable.", report.get("linux", TARGETS["linux"]), file=sys.stderr)
                return 2
            if args.check:
                return 0
            print(
                "Unity 2018.4.7f1 has no native Linux IL2CPP player (added in Unity 2019.3).\n"
                "Build the Windows x64 client (tools/build.py windows <mac copy>) so work/game/ is populated,\n"
                "then launch on Linux x64 via Wine/Proton + DXVK:\n"
                "  bash tools/play_linux.sh [--windowed] [--lan <host>] [--proton <path>]"
            )
            return 0
        if report["windows"] != "supported":
            print("Unavailable.", TARGETS["windows"], "See docs/roadmap.md.", file=sys.stderr)
            return 2
        if args.check:
            return 0
        if sys.platform != "win32":
            raise ValueError(TARGETS["windows"])
        return prepare(args.source, ROOT)
    except SOURCE_ERRORS as exc:
        print(exc, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
