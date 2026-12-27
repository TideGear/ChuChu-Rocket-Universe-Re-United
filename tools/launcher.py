"""Windows first-run setup and player entry point, also used by the launcher manifest."""
import argparse
import asyncio
import os
from pathlib import Path
import shutil
import subprocess
import sys

from multiplayer import ROOT, host_game, launch, local_ip

BUILD_FILES = [
    "setup.sh", "build.sh", "requirements.txt", "tools/mac_only.txt",
    *("src/" + name for name in (
        "api.cpp", "cxx.cpp", "libc.cpp", "main.cpp", "net.cpp", "plugins.cpp",
        "testinput.cpp", "rt.h", "icall.h")),
    *("tools/" + name + ".py" for name in (
        "source", "lan_protocol", "lan_server", "multiplayer", "cut_levels", "board_preview",
        "gen", "macho_syms", "machlib", "recomp", "convert_assets",
        "blob", "msl2hlsl", "shaderconv", "dxc")),
]


def prepare(dmg, root):
    if not dmg.exists():
        print("wrong-input game Choose the Mac .app folder or disk image.")
        return 2
    print("progress 0.02 Checking build tools")
    git = shutil.which("git.exe")
    bash = Path(git).parents[1] / "bin/bash.exe" if git else Path("C:/Program Files/Git/bin/bash.exe")
    if not bash.is_file():
        raise ValueError("Install Git for Windows with Git Bash.")
    if not Path(os.getenv("SEVENZIP", "C:/Program Files/7-Zip/7z.exe")).is_file():
        raise ValueError("Install 7-Zip or set SEVENZIP to the full Windows path to 7z.exe.")
    if not shutil.which("dotnet.exe"):
        raise ValueError("Install the x64 .NET runtime for Il2CppDumper (net6.0).")
    if root != ROOT:
        for name in BUILD_FILES:
            target = root / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / name, target)
    print("progress 0.08 Preparing tools and building the Windows game")
    status = subprocess.call([bash, "./setup.sh", dmg.resolve()], cwd=root)
    if not status:
        print("progress 1 Ready")
    return status


def pick_image():
    images = [p for folder in (ROOT, ROOT / "Original Game Files") for pattern in ("*.dmg", "*.app")
              for p in folder.glob(pattern) if p.suffix.lower() == ".dmg" or (p / "Contents").is_dir()]
    if len(images) == 1:
        return images[0]
    from tkinter.filedialog import askopenfilename
    name = askopenfilename(title="Choose your Mac 1.2.1 disk image", filetypes=[("Mac game", "*.dmg")])
    return Path(name) if name else None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prepare", type=Path, metavar="MAC_APP_OR_DMG")
    parser.add_argument("--mode", choices=("solo", "host", "join"), default="solo")
    parser.add_argument("--ip", help="Host IPv4 address on a trusted LAN")
    parser.add_argument("--windowed", action="store_true")
    parser.add_argument("--cut", action="store_true", help="Browse the separate Mac cut levels")
    args = parser.parse_args()
    data = os.getenv("RECOMPLAUNCHER_DATA")
    root = Path(data).resolve() / "port" if data else ROOT
    if args.prepare:
        return prepare(args.prepare, root)
    if not (root / "work/game/ChuChu Rocket Universe.exe").is_file():
        if data:
            raise ValueError("Run launcher setup with your Mac 1.2.1 DMG first.")
        image = pick_image()
        if not image:
            return 1
        status = prepare(image, root)
        if status:
            return status
    flags = []
    if data:
        saves = root.parent / "saves"
        saves.mkdir(exist_ok=True)
        os.environ["CCR_SAVE_DIR"] = str(saves)
        flags.extend(["-logFile", str(root.parent / "Player.log")])
    if args.windowed:
        flags.extend(["-screen-fullscreen", "0", "-screen-width", "1280", "-screen-height", "720"])
    if args.cut:
        return subprocess.call([root / "work/venv/Scripts/python.exe", root / "tools/cut_levels.py",
                                *(["--windowed"] if args.windowed else [])], cwd=root)
    ip = "127.0.0.1"
    if args.mode != "solo":
        address = args.ip
        if not address:
            from tkinter.simpledialog import askstring
            address = askstring("Re-United | " + args.mode.title(),
                                "Trusted networks only. Traffic is unencrypted.\n"
                                "Enter the host PC's private IPv4 address.")
            if not address:
                return 0
        ip = local_ip(address.strip())
    if args.mode == "join":
        return launch(ip, root, flags).wait()
    return asyncio.run(host_game(ip, root, flags))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError) as exc:
        sys.exit(str(exc))
