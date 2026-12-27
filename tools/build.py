"""Build a local client from an owner's copy or check compatibility without building."""
import argparse
import json
import sys
from pathlib import Path

from launcher import ROOT, prepare
from source import inspect_source, SOURCE_ERRORS

TARGETS = {
    "windows": "Requires the tested Mac 1.2.1 code and metadata on a Windows x64 build host.",
    "macos": "Needs a native macOS player and LAN integration.",
    "linux": "Needs an ELF runtime and Linux graphics conversion.",
    "android": "Needs an ARM64 Android runtime, graphics and input integration.",
    "ios": "Needs an ARM64 iOS player and a signed device build.",
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=TARGETS)
    parser.add_argument("source", type=Path)
    parser.add_argument("--check", action="store_true", help="Only inspect compatibility")
    parser.add_argument("--boards", action="store_true", help="Android development only. Build the ARM64 reader and local tile graphs.")
    args = parser.parse_args()
    if args.boards and (args.target != "android" or args.check):
        parser.error("--boards requires android without --check")
    try:
        app, report, _ = inspect_source(args.source)
        if args.target == "android":
            import android
            report["android"] = android.check(app)
        print(json.dumps(report, indent=2), flush=True)
        if args.boards:
            return android.prepare(app, report["platform"])
        if args.target != "windows" or report["windows"] != "supported":
            print("Unavailable.", TARGETS[args.target], "See docs/roadmap.md.", file=sys.stderr)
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
