"""Stage zero-game-file, zero-Unity-binary inputs for building android_builder/.

Outputs (gitignored):
  android_builder/app/src/main/assets/builder/libccr_android_rt.so
  android_builder/app/src/main/assets/builder/game_classes.dex
  android_builder/app/src/main/assets/builder/template_base.apk
  android_builder/app/src/main/python/ccr_tools/*.py
"""
from __future__ import annotations

import argparse
import importlib.util
import io
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
BUILDER = ROOT / "android_builder"
ASSETS_OUT = BUILDER / "app/src/main/assets/builder"
PY_OUT = BUILDER / "app/src/main/python/ccr_tools"

PY_TOOL_MODULES = [
    "unity_android.py",
    "unity_installer.py",
    "recomp_ios_android.py",
    "machlib.py",
    "macho_patch.py",
    "convert_ios_android.py",
    "cut_import.py",
    "mac_only.txt",
    "msl2glsl.py",
    "msl2hlsl.py",
    "blob2020.py",
    "app_icon.py",
    "apk_pack.py",
]

ANDROID_MIPMAPS = ("mipmap-mdpi", "mipmap-hdpi", "mipmap-xhdpi", "mipmap-xxhdpi", "mipmap-xxxhdpi")

RT_SOURCES = [
    ROOT / "src/android_rt/rt_main.cpp",
    ROOT / "src/android_rt/rt_cxx.cpp",
    ROOT / "src/android_rt/rt_darwin.cpp",
    ROOT / "src/android_rt/rt_plugins.cpp",
    ROOT / "src/android_rt/rt_profile.cpp",
    ROOT / "src/android_rt/rt_net.cpp",
    ROOT / "src/android_rt/rt_mp_ui.cpp",
    ROOT / "src/android_rt/rt_ach_ui.cpp",
    ROOT / "src/multiplayer.cpp",
]


def _find_sdk() -> Path:
    for env in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        v = os.getenv(env)
        if v and Path(v).is_dir():
            return Path(v)
    win_default = Path.home() / "AppData/Local/Android/Sdk"
    if win_default.is_dir():
        return win_default
    linux_default = Path.home() / "Android/Sdk"
    if linux_default.is_dir():
        return linux_default
    raise FileNotFoundError("Android SDK not found (set ANDROID_HOME)")


def _latest_subdir(parent: Path, prefix: str = "") -> Path:
    cands = sorted(
        (p for p in parent.iterdir() if p.is_dir() and p.name.startswith(prefix)),
        key=lambda p: [(1, int(x), "") if x.isdigit() else (0, 0, x) for x in p.name.replace("-", ".").split(".")],
    )
    if not cands:
        raise FileNotFoundError(f"No subdirectory matching '{prefix}*' in {parent}")
    return cands[-1]


def _find_javac() -> str:
    for base in (os.getenv("JAVA_HOME"), r"C:\Program Files\Eclipse Adoptium\jdk-21.0.13.9-hotspot"):
        if base:
            exe = Path(base) / "bin" / ("javac.exe" if os.name == "nt" else "javac")
            if exe.is_file():
                return str(exe)
    found = shutil.which("javac")
    if found:
        return found
    raise FileNotFoundError("javac not found (set JAVA_HOME to JDK 17/21)")


def _build_rt_so(sdk: Path, out_so: Path) -> None:
    ndk_env = os.getenv("ANDROID_NDK_LATEST_HOME") or os.getenv("ANDROID_NDK_HOME")
    ndk = Path(ndk_env) if ndk_env and Path(ndk_env).is_dir() else _latest_subdir(sdk / "ndk")
    host_tag = "windows-x86_64" if os.name == "nt" else "linux-x86_64"
    clang_ext = ".cmd" if os.name == "nt" else ""
    clang = ndk / f"toolchains/llvm/prebuilt/{host_tag}/bin/aarch64-linux-android26-clang++{clang_ext}"
    if not clang.is_file():
        clang = ndk / f"toolchains/llvm/prebuilt/{host_tag}/bin/aarch64-linux-android26-clang++.exe"
    if not clang.is_file():
        clang = ndk / "toolchains/llvm/prebuilt/darwin-x86_64/bin/aarch64-linux-android26-clang++"
    out_so.parent.mkdir(parents=True, exist_ok=True)
    cmd = [
        str(clang),
        "-std=c++20", "-shared", "-O2", "-fPIC", "-DCCR_STANDALONE_MP",
        "-Wl,-z,max-page-size=16384",
        "-Wl,-soname,libccr_android_rt.so",
        "-Wl,--export-dynamic",
        "-Wl,--no-undefined",
        "-static-libstdc++",
        *map(str, RT_SOURCES),
        "-llog", "-landroid", "-ldl", "-lm", "-lc",
        "-o", str(out_so),
    ]
    subprocess.run(cmd, check=True)


def _dex_classes(dex: bytes) -> set[str]:
    """Names of the classes a dex file defines. Classes it only refers to are not included."""
    def u32(at: int) -> int:
        return struct.unpack_from("<I", dex, at)[0]

    string_ids, type_ids, class_count, class_defs = u32(0x3C), u32(0x44), u32(0x60), u32(0x64)
    names = set()
    for i in range(class_count):
        at = u32(string_ids + 4 * u32(type_ids + 4 * u32(class_defs + 32 * i)))
        while dex[at] & 0x80:      # skip the length
            at += 1
        names.add(dex[at + 1:dex.index(0, at + 1)].decode("utf-8"))
    return names


def _check_game_dex(dex: bytes) -> None:
    """The game crashes at launch if one of our classes is missing, and Unity's own must not be replaced by the stubs."""
    def expected(folder: Path) -> set[str]:
        return {f"L{p.relative_to(folder).with_suffix('').as_posix()};" for p in folder.rglob("*.java")}

    have = _dex_classes(dex)
    missing = expected(ROOT / "android_relink/src") - have
    stubs = expected(BUILDER / "unity_stubs") & have
    if missing or stubs:
        raise RuntimeError(f"game_classes.dex: missing {sorted(missing)}, compile-only stubs {sorted(stubs)}")


def _stage_dex_and_template(sdk: Path) -> None:
    bt = _latest_subdir(sdk / "build-tools")
    platform = _latest_subdir(sdk / "platforms", "android-")
    android_jar = platform / "android.jar"
    exe = ".exe" if os.name == "nt" else ""
    d8_ext = ".bat" if os.name == "nt" else ""
    javac = _find_javac()

    ASSETS_OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)
        cls_dir = td_path / "classes"
        stub_dir = td_path / "stubs"
        dex_dir = td_path / "dex"
        cls_dir.mkdir()
        stub_dir.mkdir()
        dex_dir.mkdir()

        stub_srcs = sorted((BUILDER / "unity_stubs").rglob("*.java"))
        act_srcs = sorted((ROOT / "android_relink/src").rglob("*.java"))
        subprocess.run(
            [javac, "--release", "11", "-classpath", str(android_jar), "-d", str(stub_dir), *map(str, stub_srcs)],
            check=True,
        )
        # The compile-only Unity stubs stay in their own folder, so everything in cls_dir belongs in the game.
        subprocess.run(
            [javac, "--release", "11", "-classpath", os.pathsep.join((str(android_jar), str(stub_dir))),
             "-d", str(cls_dir), *map(str, act_srcs)],
            check=True,
        )
        act_classes = sorted(cls_dir.rglob("*.class"))
        subprocess.run(
            [str(bt / f"d8{d8_ext}"), "--min-api", "26", "--lib", str(android_jar),
             "--classpath", str(stub_dir), "--output", str(dex_dir), *map(str, act_classes)],
            check=True,
        )
        _check_game_dex((dex_dir / "classes.dex").read_bytes())
        shutil.copyfile(dex_dir / "classes.dex", ASSETS_OUT / "game_classes.dex")

        # Build template_base.apk with placeholder 1x1 launcher icons (replaced on-device!).
        res_dir = td_path / "res"
        (res_dir / "values").mkdir(parents=True)
        shutil.copyfile(ROOT / "android_relink/res/values/strings.xml", res_dir / "values/strings.xml")
        ph = io.BytesIO()
        Image.new("RGBA", (1, 1), (0, 0, 0, 255)).save(ph, format="PNG")
        ph_bytes = ph.getvalue()
        for folder in ANDROID_MIPMAPS:
            d = res_dir / folder
            d.mkdir(parents=True)
            (d / "ic_launcher.png").write_bytes(ph_bytes)
        res_flat = td_path / "res_flat.zip"
        subprocess.run(
            [str(bt / f"aapt2{exe}"), "compile", "--dir", str(res_dir), "-o", str(res_flat)],
            check=True,
        )
        subprocess.run(
            [str(bt / f"aapt2{exe}"), "link",
             "--manifest", str(ROOT / "android_relink/AndroidManifest.xml"),
             "-I", str(android_jar),
             "-o", str(ASSETS_OUT / "template_base.apk"),
             str(res_flat)],
            check=True,
        )


def _copy_pure_pkg(src_dir: Path, dst_dir: Path) -> int:
    if dst_dir.exists():
        shutil.rmtree(dst_dir)
    count = 0
    for p in sorted(src_dir.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(src_dir)
        if "__pycache__" in rel.parts:
            continue
        # Skip native accelerators (e.g. UnityPyBoost*.pyd / .so) and compiled bytecode.
        if p.suffix.lower() in (".pyd", ".so", ".dll", ".dylib", ".pyc", ".pyo", ".c", ".cpp", ".h"):
            continue
        out = dst_dir / rel
        out.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(p, out)
        count += 1
    return count


def _stage_sdist_pkg(pkg_name: str, pypi_url: str, dst_dir: Path) -> int:
    spec = importlib.util.find_spec(pkg_name)
    if spec is not None and spec.submodule_search_locations:
        src_dir = Path(next(iter(spec.submodule_search_locations)))
        return _copy_pure_pkg(src_dir, dst_dir)
    with tempfile.TemporaryDirectory() as td:
        tgz = Path(td) / f"{pkg_name}.tar.gz"
        urllib.request.urlretrieve(pypi_url, tgz)
        with tarfile.open(tgz, "r:gz") as tf:
            tf.extractall(td)
        matches = [p for p in Path(td).rglob(pkg_name) if p.is_dir() and (p / "__init__.py").is_file()]
        if not matches:
            raise FileNotFoundError(f"Package directory {pkg_name} not found inside {pypi_url}")
        return _copy_pure_pkg(matches[0], dst_dir)


def _stage_python_tools() -> None:
    if PY_OUT.exists():
        shutil.rmtree(PY_OUT)
    PY_OUT.mkdir(parents=True)
    (PY_OUT / "__init__.py").write_text("", encoding="utf-8")
    for mod in PY_TOOL_MODULES:
        src = ROOT / "tools" / mod
        if not src.is_file():
            raise FileNotFoundError(src)
        shutil.copyfile(src, PY_OUT / mod)

    py_root = BUILDER / "app/src/main/python"
    n_tpk = _stage_sdist_pkg(
        "tpk_ar",
        "https://files.pythonhosted.org/packages/source/t/tpk-ar/tpk_ar-0.2.4.tar.gz",
        py_root / "tpk_ar",
    )
    n_upy = _stage_sdist_pkg(
        "UnityPy",
        "https://files.pythonhosted.org/packages/source/U/UnityPy/unitypy-1.25.4.tar.gz",
        py_root / "UnityPy",
    )
    print(f"Staged pure-Python tpk_ar ({n_tpk} files) and UnityPy ({n_upy} files)")


def _audit_apk(apk_path: Path) -> None:
    import zipfile
    forbidden_suffixes = (
        ".ipa", ".dmg", ".unity3d", ".assets", ".ress",
        "global-metadata.dat", "globalgamemanagers",
        "libunity.so", "libil2cpp.so", "libmain.so",
    )
    with zipfile.ZipFile(apk_path, "r") as zf:
        names = zf.namelist()
        _check_game_dex(zf.read("assets/builder/game_classes.dex"))
    bad = [n for n in names if n.lower().endswith(forbidden_suffixes)]
    if bad:
        raise RuntimeError(f"Forbidden files in builder APK: {bad}")
    print(f"Builder APK audit OK: {len(names)} entries, 0 forbidden files")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rt-so", type=Path, default=None, help="Pre-built libccr_android_rt.so to copy")
    parser.add_argument("--audit", type=Path, default=None, help="Verify a built builder APK has zero game/Unity files")
    args = parser.parse_args()

    if args.audit is not None:
        _audit_apk(args.audit)
        return 0

    sdk = _find_sdk()
    ASSETS_OUT.mkdir(parents=True, exist_ok=True)
    rt_dst = ASSETS_OUT / "libccr_android_rt.so"
    if args.rt_so is not None:
        if not args.rt_so.is_file():
            raise FileNotFoundError(args.rt_so)
        shutil.copyfile(args.rt_so, rt_dst)
    else:
        _build_rt_so(sdk, rt_dst)

    _stage_dex_and_template(sdk)
    _stage_python_tools()

    print(f"Staged android_builder assets in {ASSETS_OUT}:")
    for p in sorted(ASSETS_OUT.iterdir()):
        print(f"  {p.name}: {p.stat().st_size:,} bytes")
    print(f"Staged {len(PY_TOOL_MODULES)} Python tool modules in {PY_OUT}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
