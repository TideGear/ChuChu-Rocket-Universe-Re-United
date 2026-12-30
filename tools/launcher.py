"""Windows first-run setup and player entry point, also used by the launcher manifest."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys

from lan_server import ROOT

BUILD_FILES = [
    "setup.sh", "build.sh", "requirements.txt", "tools/mac_only.txt",
    *("src/" + name for name in (
        "achievements.cpp", "achievement_catalog.h", "achievements_ui.cpp", "achievements.h", "game_ui.h", "medal.h", "net_words.hpp", "net_word_list.hpp", "profanity.h", "multiplayer.cpp", "multiplayer_ui.cpp", "multiplayer.h",
        "api.cpp", "cxx.cpp", "libc.cpp", "main.cpp", "net.cpp", "plugins.cpp",
        "testinput.cpp", "rt.h", "icall.h")),
    *("tools/" + name + ".py" for name in (
        "source", "lan_protocol", "lan_server", "multiplayer", "cut_levels", "board_preview",
        "gen", "macho_syms", "machlib", "recomp", "convert_assets", "app_icon",
        "blob", "msl2hlsl", "shaderconv", "dxc")),
]


def fetch(name, url, sha256, folder):
    """Download a file once. Return its path after checking its SHA-256."""
    path = folder / name
    if not path.is_file():
        part = folder / (name + ".part")
        curl = Path(os.environ["SystemRoot"], "System32/curl.exe")
        if subprocess.call([curl, "-sSLf", "--retry", "3", "-o", part, url]):
            raise ValueError(f"Could not download {name}. Check your internet connection and run setup again.")
        part.replace(path)
    with path.open("rb") as stream:
        actual = hashlib.file_digest(stream, "sha256").hexdigest()
    if actual != sha256:
        path.unlink()
        raise ValueError(f"The download of {name} was damaged. Run setup again.")
    return path


def build_tools(root):
    """Return Git Bash and 7-Zip: the installed ones, or else portable copies kept in work/tools."""
    installed = os.getenv("CCR_PORTABLE_TOOLS") != "1"  # 1 ignores them, to test a PC without them
    tools = root / "work/tools"
    sevenzip = Path(os.getenv("SEVENZIP", "C:/Program Files/7-Zip/7z.exe"))
    if not installed or not sevenzip.is_file():
        sevenzip = tools / "7zip/7z.exe"
        if not sevenzip.is_file():
            print("progress 0.03 Downloading 7-Zip (2 MB)")
            tools.mkdir(parents=True, exist_ok=True)
            url = "https://github.com/ip7z/7zip/releases/download/26.07/"
            small = fetch("7zr.exe", url + "7zr.exe",
                          "62eaefc9b69b9e9946438f552ba465521988c10611ed5e703e6bbb15747f2beb", tools)
            full = fetch("7z2607-x64.exe", url + "7z2607-x64.exe",
                         "8e060d5a418d7f546bfe731676c8eccf7955f529f17b15a33bf4059200c37e49", tools)
            unpack(small, full, tools / "7zip")
    git = shutil.which("git.exe")
    found = [Path(git).parents[n] / "bin/bash.exe" for n in (1, 2)] if git else []
    found.append(Path("C:/Program Files/Git/bin/bash.exe"))
    bash = next((p for p in found if installed and p.is_file() and (p.parents[1] / "usr/bin/cygpath.exe").is_file()), None)
    if not bash:
        bash = tools / "git/bin/bash.exe"
        if not bash.is_file():
            print("progress 0.04 Downloading Git Bash (67 MB)")
            tools.mkdir(parents=True, exist_ok=True)
            name = "PortableGit-2.56.1.2-64-bit.7z.exe"
            archive = fetch(name, "https://github.com/git-for-windows/git/releases/download/v2.56.1.windows.2/" + name,
                            "61c3b2828a05e801c8b0f70abfd6df3d8af8c25dfd117d96aadb28f6f326f391", tools)
            unpack(sevenzip, archive, tools / "git", "bin", "etc", "usr", "ucrt64/bin", "ucrt64/etc")
            archive.unlink()
    return bash, sevenzip


def unpack(sevenzip, archive, target, *names):
    """Unpack beside the target first, so an interrupted run is never taken for a finished one."""
    part = target.with_name(target.name + ".part")
    shutil.rmtree(part, ignore_errors=True)
    if subprocess.call([sevenzip, "x", "-y", f"-o{part}", archive, *names], stdout=subprocess.DEVNULL):
        raise ValueError(f"Could not unpack {archive.name}. Check that the drive has about 7 GB free and run setup again.")
    part.replace(target)


def prepare(dmg, root):
    if not dmg.exists():
        print("wrong-input game Choose the Mac .app folder or disk image.")
        return 2
    print("progress 0.02 Checking build tools")
    bash, sevenzip = build_tools(root)
    if root != ROOT:
        for name in BUILD_FILES:
            target = root / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / name, target)
    print("progress 0.08 Preparing tools and building the Windows game")
    env = {**os.environ, "SEVENZIP": sevenzip.as_posix(), "CCR_PYTHON": Path(sys.executable).as_posix()}
    status = subprocess.call([bash, "./setup.sh", dmg.resolve()], cwd=root, env=env)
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
    game = root / "work/game/ChuChu Rocket Universe.exe"
    return subprocess.call([game, *flags], cwd=game.parent)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError) as exc:
        sys.exit(str(exc))
