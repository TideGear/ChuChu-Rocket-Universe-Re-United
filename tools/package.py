"""Build a Windows launcher ZIP from an explicit list of project sources."""
import json
from pathlib import Path
import shutil
import subprocess
import zipfile

from launcher import BUILD_FILES, ROOT

FILES = [
    *BUILD_FILES, "README.md", "docs/roadmap.md", "docs/multiplayer.md", "docs/hosting.md",
    "Play.cmd", "CutLevels.cmd", "tools/launcher.py",
    "docs/cut-levels.md",
    "tools/build.py", "src/launcher.cpp", "recomplauncher.json", ".decompbuddy.json",
]


def package():
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    exe = build / "ReUnited.exe"
    compiler = next((ROOT / "work/llvm").glob("*/bin/clang++.exe"), None)
    if compiler is None:
        for name in ("x86_64-w64-mingw32-clang++", "x86_64-w64-mingw32-g++", "g++", "clang++"):
            found = shutil.which(name)
            if found:
                compiler = found
                break
    if compiler is None:
        raise RuntimeError("No C++ compiler found (expected work/llvm/*/bin/clang++.exe, clang++, or g++).")
    subprocess.run([str(compiler), "-O2", "-static", "-municode", "-s", "-Wl,--no-insert-timestamp",
                    str(ROOT / "src/launcher.cpp"), "-o", str(exe), "-lbcrypt"], check=True)
    out = build / "ReUnited-windows-x64.zip"
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for name in FILES:
            path = ROOT / name
            if (not path.resolve().is_relative_to(ROOT) or path.stat().st_size > 1024 * 1024
                    or path.suffix not in (".txt", ".cmd", ".py", ".cpp", ".h", ".hpp", ".sh", ".json", ".md")):
                raise ValueError(name)
            text = path.read_text(encoding="utf-8")
            if "\0" in text:
                raise ValueError(name)
            if name.endswith(".json"):
                json.loads(text)
            if name.endswith(".cmd"):
                text = text.replace("\n", "\r\n")
            z.writestr(name, text)
        z.write(exe, exe.name)
    with zipfile.ZipFile(out) as z:
        if z.testzip() or z.namelist() != [*FILES, exe.name]:
            raise ValueError("ZIP verification failed")
        print(out, len(z.namelist()), "entries,", out.stat().st_size, "bytes")


if __name__ == "__main__":
    package()
