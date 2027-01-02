"""Windows first-run setup and player entry point, also used by the launcher manifest."""
import argparse
from contextlib import contextmanager
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys

import image_safety
from lan_server import ROOT
from source import mac_copies

BUILD_FILES = [
    "setup.sh", "build.sh", "requirements.txt", "tools/mac_only.txt",
    *("src/" + name for name in (
        "achievements.cpp", "achievement_catalog.h", "achievements_ui.cpp", "cut_levels_ui.h", "achievements.h", "game_ui.h", "game_addr.h", "medal.h", "net_words.hpp", "net_word_list.hpp", "profanity.h", "multiplayer.cpp", "multiplayer_ui.cpp", "multiplayer.h",
        "api.cpp", "cxx.cpp", "libc.cpp", "main.cpp", "net.cpp", "plugins.cpp",
        "testinput.cpp", "rt.h", "icall.h")),
    *("tools/" + name + ".py" for name in (
        "source", "image_safety", "unity_installer", "lan_protocol", "lan_server", "multiplayer", "cut_levels", "cut_import", "board_preview",
        "gen", "macho_syms", "machlib", "recomp", "convert_assets", "app_icon",
        "blob", "blob2020", "msl2hlsl", "shaderconv", "dxc")),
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
        raise ValueError(f"Could not unpack {archive.name}. Check that the drive has about 4 GB free and run setup again.")
    part.replace(target)


def build_record(root):
    """Identify the finished game: the release's build files and the two programs made from them.

    An update replaces the build files. Going back to an older release replaces the programs.
    """
    digest = hashlib.sha256()
    for path in (*(ROOT / name for name in BUILD_FILES), *(root / "work/game" / name for name in ("GameAssembly.dll", "CcrRuntime.dll"))):
        digest.update(path.name.encode() + b"\0" + path.read_bytes())
    return digest.hexdigest()


def up_to_date(root):
    try:
        return (root / "work/built.txt").read_text() == build_record(root)
    except OSError:
        return False


@contextmanager
def only_builder(root):
    """Stop here if another build or the game itself is using the files that are about to be replaced."""
    import msvcrt
    (root / "work").mkdir(parents=True, exist_ok=True)
    with open(root / "work/building.lock", "w") as lock:
        try:
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError:
            sys.exit("The game is already being built. Wait for it to finish.")
        try:
            open(root / "work/game/GameAssembly.dll", "r+b").close()
        except FileNotFoundError:
            pass
        except PermissionError:
            sys.exit("Close the game first. It has to be built again after the update.")
        yield


def prepare(dmg, root):
    if not dmg.exists():
        print("wrong-input game Choose the Mac .app folder or disk image.")
        return 2
    with only_builder(root):
        return build(dmg, root)


def build(dmg, root):
    print("progress 0.02 Checking build tools")
    bash, sevenzip = build_tools(root)
    os.environ["SEVENZIP"] = sevenzip.as_posix()
    if dmg.suffix.lower() == ".dmg":
        try:
            image_safety.confirm(dmg)
        except image_safety.UnsafeImage as exc:
            print("wrong-input game", exc, file=sys.stderr)
            return 2
    if not up_to_date(root):
        # A ZIP has no time zone, so its files can look older than what was compiled from the previous ones.
        for path in (root / "build").glob("*.o"):
            path.unlink()
    if root != ROOT:
        for name in BUILD_FILES:
            target = root / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / name, target)
    print("progress 0.08 Preparing tools and building the Windows game")
    env = {**os.environ, "SEVENZIP": sevenzip.as_posix(), "CCR_PYTHON": Path(sys.executable).as_posix()}
    status = subprocess.call([bash, "./setup.sh", dmg.resolve()], cwd=root, env=env)
    if not status:
        (root / "work/built.txt").write_text(build_record(root))
        print("progress 1 Ready")
    elif len(str(root)) > 140:  # the longest that has been tried; pip and some of the tools do not get much further
        print(f"The path to this folder has {len(str(root))} characters. That may be too long for Windows. "
              "Move it to a folder with a shorter path and run setup again.", file=sys.stderr)
    return status


def announce(text):
    """Print a line. Also show it in the console window that Windows opens when a launcher without one starts this."""
    print(text)
    if not sys.stdout.isatty():
        try:
            with open("CONOUT$", "w", encoding="utf-8") as console:
                console.write(text + "\n")
        except OSError:
            pass


def build_before_play(root, playable, managed):
    """Build the game when there is none yet or a new release has replaced the files it was built from."""
    source = None
    try:
        # .../Game.app/Contents, as setup.sh saved it. For a disk image that is the copy kept in work/sources.
        source = Path((root / "work/source.txt").read_text(encoding="utf-8").strip()).parent
    except (OSError, ValueError):
        pass
    if not source or not (source / "Contents").is_dir():
        if managed and not playable:
            raise ValueError("Run launcher setup with your Mac disk image first.")
        source = None if managed else pick_image()
    if source:
        announce("Building the game after the update. This takes a minute or two." if playable else
                 "Building the game. The first time takes several minutes.")
        try:
            status = prepare(source, root)
        except (ValueError, OSError) as exc:
            print(exc, file=sys.stderr)
            status = 1
    else:
        status = 1
    if status and playable and not (root / "work/unfinished.txt").exists():
        announce("The game could not be updated. Starting the version that was built before.")
        return 0
    return status


def pick_image():
    """The player's own copy beside the program, the newest version if there are several. Ask when there is none."""
    folders = ROOT, ROOT / "Original Game Files"
    images = [p for folder in folders for p in folder.glob("*") if p.suffix.lower() in (".dmg", ".app")]
    if len(images) == 1:
        return images[0]
    if images:
        print("progress 0.01 Looking at your game files")
        os.environ["SEVENZIP"] = build_tools(ROOT)[1].as_posix()
        if copies := mac_copies(*folders):
            version, image = copies[0]
            announce(f"Using {image.name} (Mac {version}).")
            return image
    from tkinter.filedialog import askopenfilename
    name = askopenfilename(title="Choose your Mac disk image: 1.3.0 if you have it, otherwise 1.2.1", filetypes=[("Mac game", "*.dmg")])
    return Path(name) if name else None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prepare", type=Path, metavar="MAC_APP_OR_DMG")
    parser.add_argument("--windowed", action="store_true")
    parser.add_argument("--cut", action="store_true", help="Browse the separate Mac cut levels")
    args, extra = parser.parse_known_args()  # the rest goes to the game
    data = os.getenv("RECOMPLAUNCHER_DATA")
    root = Path(data).resolve() / "port" if data else ROOT
    if args.prepare:
        return prepare(args.prepare, root)
    game = root / "work/game/ChuChu Rocket Universe.exe"
    playable = game.is_file() and not (root / "work/unfinished.txt").exists()
    if not playable or not (up_to_date(root) or (ROOT / ".git").exists()):  # in a source checkout, build when you like
        status = build_before_play(root, playable, bool(data))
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
        edition = root / "work/edition.txt"
        if edition.exists() and edition.read_text().strip() == "1.3.0":
            source = Path((root / "work/source.txt").read_text(encoding="utf8").strip()).parent
            os.environ["SEVENZIP"] = build_tools(root)[1].as_posix()
            target = game.parent / "ChuChu Rocket Universe_Data/StreamingAssets/AssetBundles/osx"
            with only_builder(root):
                status = subprocess.call([root / "work/venv/Scripts/python.exe", "-X", "utf8",
                                          root / "tools/cut_import.py", "--windows", source, target], cwd=root)
            return status or subprocess.call([game, *flags, *extra], cwd=game.parent)
        return subprocess.call([root / "work/venv/Scripts/python.exe", root / "tools/cut_levels.py",
                                *(["--windowed"] if args.windowed else []), *extra], cwd=root)
    return subprocess.call([game, *flags, *extra], cwd=game.parent)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError) as exc:
        sys.exit(str(exc))
