"""Inspect an owner's game locally. Only the Windows build needs 7-Zip for DMG input."""
import argparse
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import tempfile
from xml.parsers.expat import ExpatError
import zipfile

import image_safety
from lan_protocol import Reader

DEFS = "Game Definitions/game_definitions.bytes"
# The Mac copies that the Windows port was made for: SHA-256 of the code and of the metadata, and the Unity version.
MAC = {
    "1.3.0": ("d1ceec89c80383a338b5b4ddccd79a241fb3f2928688861e01e24fb2e514eeae",
              "65815e94a4d7ae887a9864927c9cc9af53192b41805f8c0095d2bc1cb4f5926d", b"2020.3.12f1"),
    "1.2.1": ("51b8f326b3772ab12bd591bb9e3033e68dcac68ea23226853fccdc1fbf0dcffd",
              "320a46af72edb8497a785ff79011c59f706c4de66eaee7be2ca09937f4cf92fa", b"2018.4.7f1"),
}
IOS_FRAMEWORK = "a9ad903fffd248e17c7e4c9648b89a95425f9b4bd7bd83624a8d7eca88d3665f"
RULESET = "6f5e74e67b0d7c8db79703d13330d73ca79f27501513b55b5634543dadcf3a07"
SOURCE_ERRORS = (OSError, ValueError, RuntimeError, zipfile.BadZipFile,
                 plistlib.InvalidFileException, subprocess.CalledProcessError)


def ruleset(data):
    # Map packs, bonus definitions and rules drive the simulation. The fourth
    # field lists cloud regions, which vary by edition and are unused on LAN.
    fields = Reader(data).message("Definitions")
    digest = hashlib.sha256(json.dumps(fields[:3], separators=(",", ":")).encode()).hexdigest()
    if digest != RULESET:
        raise ValueError("Unrecognized multiplayer maps or rules. Ruleset SHA-256 " + digest)
    return fields[:3]


def long_path(path):
    """The path in the form Windows opens at any length. Without it, most PCs refuse more than 259 characters."""
    path = os.path.abspath(path)
    if os.name != "nt" or path.startswith("\\\\?\\"):
        return path
    return "\\\\?\\UNC" + path[1:] if path.startswith("\\\\") else "\\\\?\\" + path


def find_apps(folder):
    """The Mac apps in a folder, without looking inside them."""
    apps = []
    for parent, names, _ in os.walk(folder):
        found = [name for name in names if (Path(parent) / name / "Contents/Info.plist").is_file()]
        apps += [Path(parent) / name for name in found]
        names[:] = [name for name in names if name not in found]
    return apps


def shorten(app):
    """Some disk images hold the app in one more folder. Move an app that was unpacked here out of it: work/sources/<key>/Game.app."""
    cache = Path("work/sources").resolve()
    if app.is_relative_to(cache) and len(app.relative_to(cache).parts) > 2:
        try:
            return app.rename(cache / app.relative_to(cache).parts[0] / app.name)
        except OSError:
            pass  # in use, so leave it
    return app


def sevenzip():
    exe = os.getenv("SEVENZIP", "C:/Program Files/7-Zip/7z.exe")
    if not Path(exe).is_file():
        raise ValueError("Install 7-Zip or set SEVENZIP to the path to 7z.exe.")
    return exe


def mac_version(path):
    """The version that a Mac app or disk image says it has, or None. It unpacks nothing else, so it takes no time."""
    try:
        if path.is_dir():
            data = (path / "Contents/Info.plist").read_bytes()
        else:
            data = subprocess.run([sevenzip(), "e", "-so", str(path.resolve()), "-ir!*.app/Contents/Info.plist"],
                                  stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout
            data = data[:data.find(b"</plist>") + 8]  # the file's extended attributes can follow it
        return plistlib.loads(data).get("CFBundleShortVersionString")
    except (OSError, ValueError, AttributeError, ExpatError, plistlib.InvalidFileException):
        return None


def mac_copies(*folders):
    """Every Mac copy in these folders that can be built, the newest version first: [(version, path)]."""
    found = []
    for folder in folders:
        for path in sorted(folder.glob("*")):
            if path.suffix.lower() == ".dmg" or (path.suffix.lower() == ".app" and (path / "Contents").is_dir()):
                version = mac_version(path)
                if version in MAC:
                    found.append((version, path))
    # Of two copies of a version take the shorter name: "Game.dmg" before "Game (2).dmg"
    return sorted(found, key=lambda f: (-list(reversed(MAC)).index(f[0]), len(f[1].name), f[1].name))


def disk_image(path):
    exe = sevenzip()
    try:
        image_safety.check(path)
    except image_safety.UnsafeImage as exc:
        raise ValueError(f'{exc} To do that, run: py -3.12 tools/image_safety.py "{path}"') from exc
    with path.open("rb") as stream:
        key = hashlib.file_digest(stream, "sha256").hexdigest()[:16]
    cache = Path("work/sources").resolve() / key
    if not cache.exists():
        cache.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=long_path(cache.parent)) as tmp:
            dest = Path(tmp) / "image"
            status = subprocess.call([exe, "x", "-y", "-o" + str(dest), str(path.resolve()),
                                      "-ir!*.app/Contents/Info.plist", "-ir!*.app/Contents/Resources/Data/*",
                                      "-ir!*.app/Contents/Resources/PlayerIcon.icns",
                                      "-ir!*.app/Contents/Frameworks/GameAssembly.dylib"], stdout=subprocess.DEVNULL)
            if status or not dest.is_dir():
                raise ValueError("Could not unpack this disk image. It may be damaged or not a Mac disk image, "
                                 "or the drive may be full. Choose your Mac .dmg again.")
            dest.rename(cache)
    apps = find_apps(cache)
    if len(apps) != 1:
        raise ValueError("Expected one Mac app in the DMG. Select the extracted .app folder.")
    return shorten(apps[0])


@contextmanager
def bundle(path):
    """Read fixed members only. Never execute the app or extract an IPA."""
    if path.is_dir():
        def read(name, limit):
            p = Path(long_path(path / name))
            if not p.is_file() or p.stat().st_size > limit:
                raise ValueError("Missing or oversized " + name)
            return p.read_bytes()
        yield read, (path / "Contents").is_dir()
    elif path.suffix.lower() == ".ipa":
        with zipfile.ZipFile(path) as archive:
            apps = [n.rsplit("/", 1)[0] + "/" for n in archive.namelist()
                    if re.fullmatch(r"Payload/[^/]+\.app/Info\.plist", n, re.I)]
            if len(apps) != 1:
                raise ValueError("Expected one application under Payload in the IPA.")
            def read(name, limit):
                key = apps[0] + name
                matches = [f for f in archive.infolist() if f.filename == key]
                if len(matches) != 1 or matches[0].file_size > limit:
                    raise ValueError("Missing, duplicate or oversized " + name)
                return archive.read(matches[0])
            yield read, False
    else:
        raise ValueError("Choose the .app folder, .ipa or Mac .dmg.")


def read_definitions(path):
    if path.suffix.lower() == ".bytes":
        return path.read_bytes()
    if path.suffix.lower() == ".dmg":
        path = disk_image(path)
    with bundle(path) as (read, mac):
        folder = "Contents/Resources/Data/StreamingAssets/" if mac else "Data/Raw/"
        return read(folder + DEFS, 1048576)


def inspect_source(path):
    if path.suffix.lower() == ".dmg":
        path = disk_image(path)
    else:
        path = shorten(path.resolve())
    with bundle(path) as (read, mac):
        info = plistlib.loads(read("Contents/Info.plist" if mac else "Info.plist", 1048576))
        if not isinstance(info, dict):
            raise ValueError("Invalid application Info.plist.")
        base = "Contents/Resources/Data/" if mac else "Data/"
        defs = read(base + ("StreamingAssets/" if mac else "Raw/") + DEFS, 1048576)
        report = dict(platform="macOS" if mac else "iOS", version=info.get("CFBundleShortVersionString"),
                      build=info.get("CFBundleVersion"), bundle=info.get("CFBundleIdentifier"))
        try:
            ruleset(defs)
            report["server"] = "supported"
        except ValueError as exc:
            report["server"] = str(exc)
        report["windows"] = "iOS ARM64 client conversion is not implemented"
        if mac:
            code = read("Contents/Frameworks/GameAssembly.dylib", 128 << 20)
            metadata = read(base + "il2cpp_data/Metadata/global-metadata.dat", 64 << 20)
            report["code_sha256"] = hashlib.sha256(code).hexdigest()
            report["metadata_sha256"] = hashlib.sha256(metadata).hexdigest()
            reason = "supported"
            code_sum, metadata_sum, unity = MAC.get(report["version"], ("", "", b""))
            if report["code_sha256"] != code_sum or report["metadata_sha256"] != metadata_sum:
                reason = "Unrecognized Mac code or metadata. The Windows port needs the tested 1.3.0 or 1.2.1 copy."
            elif unity + b"\0" not in read(base + "globalgamemanagers", 16 << 20)[:64]:
                reason = f"Expected Unity {unity.decode()} game data."
            elif report["server"] != "supported":
                reason = report["server"]
            else:
                for name in ("level0", "resources.assets", "sharedassets0.assets", "globalgamemanagers.assets"):
                    if not Path(long_path(path / base / name)).is_file():
                        reason = "Missing Mac game data file " + name
                        break
            report["windows"] = reason
            if reason == "supported" and report["version"] != "1.2.1":
                report["macos"] = report["linux"] = "requires Mac 1.2.1 copy"
            else:
                report["macos"] = reason
                report["linux"] = (
                    "supported (Wine/Proton + DXVK via Windows x64 build)" if reason == "supported" else reason
                )
            report["android_relink"] = "requires iOS 1.3.0 ARM64 copy"
            report["ios"] = "requires iOS 1.3.0 copy"
        else:
            fw = read("Frameworks/UnityFramework.framework/UnityFramework", 128 << 20)
            fw_sha = hashlib.sha256(fw).hexdigest()
            report["framework_sha256"] = fw_sha
            ggm_head = read(base + "globalgamemanagers", 16 << 20)[:64]
            ios_reason = "supported"
            if fw_sha != IOS_FRAMEWORK:
                ios_reason = "Unrecognized iOS UnityFramework. The native iOS/Android relink needs the tested 1.3.0 layout."
            elif b"2020.3.12f1\0" not in ggm_head:
                ios_reason = "Expected Unity 2020.3.12f1 iOS game data."
            elif report["server"] != "supported":
                ios_reason = report["server"]
            report["android_relink"] = ios_reason
            report["ios"] = ios_reason
            report["macos"] = "requires Mac 1.2.1 copy"
            report["linux"] = "requires Mac 1.2.1 copy"
        return path.resolve(), report, defs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--resolve", action="store_true", help="Print the path to build from and its version")
    parser.add_argument("--find", action="store_true", help="Print the best Mac copy in this folder")
    args = parser.parse_args()
    try:
        if args.find:
            copies = mac_copies(args.source)
            if not copies:
                raise ValueError("Put your Mac .dmg or .app in this folder, or pass the path to it to setup.sh.")
            print(copies[0][1].as_posix())
            return 0
        path, report, _ = inspect_source(args.source)
        if not args.resolve:
            print(json.dumps(report, indent=2))
        elif report["windows"] != "supported":
            raise ValueError(report["windows"])
        else:
            print((path / "Contents").as_posix())
            print(report["version"])
    except SOURCE_ERRORS as exc:
        print("wrong-input game", exc, file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
