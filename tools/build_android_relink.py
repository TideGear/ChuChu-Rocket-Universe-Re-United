"""Build a signed, 16 KB-aligned ARM64 APK running relinked iOS 1.3.0 inside Unity 2020.3.12f1 Android.

Local private build only. Never installs to any connected device.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import app_icon
import unity_android
import recomp_ios_android
import convert_ios_android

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


def _android_tools():
    sdk = Path(
        os.getenv("ANDROID_HOME")
        or os.getenv("ANDROID_SDK_ROOT")
        or Path(os.getenv("LOCALAPPDATA", ".")) / "Android/Sdk"
    )
    ver_key = lambda p: tuple(map(int, re.findall(r"\d+", p.name)))
    ext = ".bat" if sys.platform == "win32" else ""
    exe = ".exe" if sys.platform == "win32" else ""
    bt_dirs = sorted((sdk / "build-tools").glob("*"), key=ver_key, reverse=True)
    bt = next(
        (
            d
            for d in bt_dirs
            if (d / f"aapt2{exe}").is_file()
            and (d / f"d8{ext}").is_file()
            and (d / f"zipalign{exe}").is_file()
            and (d / f"apksigner{ext}").is_file()
        ),
        None,
    )
    pl_dirs = sorted((sdk / "platforms").glob("android-*"), key=ver_key, reverse=True)
    android_jar = next((d / "android.jar" for d in pl_dirs if (d / "android.jar").is_file()), None)
    ndk_dirs = sorted((sdk / "ndk").glob("*"), key=ver_key, reverse=True)
    if os.getenv("ANDROID_NDK_HOME"):
        ndk_dirs.insert(0, Path(os.environ["ANDROID_NDK_HOME"]))
    host = {"win32": "windows", "linux": "linux", "darwin": "darwin"}[sys.platform]
    clang_name = "aarch64-linux-android26-clang++.cmd" if host == "windows" else "aarch64-linux-android26-clang++"
    clang = next(
        (
            d / "toolchains/llvm/prebuilt" / f"{host}-x86_64/bin" / clang_name
            for d in ndk_dirs
            if (d / "toolchains/llvm/prebuilt" / f"{host}-x86_64/bin" / clang_name).is_file()
        ),
        None,
    )
    if not bt or not android_jar or not clang:
        raise RuntimeError(f"Missing Android SDK/NDK tools under {sdk}: bt={bt} jar={android_jar} clang={clang}")
    return bt, android_jar, clang, ext, exe


def _resolve_ios_app(source: Path, work_dir: Path) -> Path:
    if source.is_dir():
        if (source / "Data").is_dir() and (source / "Frameworks").is_dir():
            return source
        raise ValueError(f"Not an extracted iOS .app directory: {source}")
    if source.suffix.lower() == ".ipa":
        dest = work_dir / "ipa"
        found = list(dest.glob("Payload/*.app"))
        if found and (found[0] / "Frameworks/UnityFramework.framework/UnityFramework").is_file():
            return found[0]
        dest.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(source) as zf:
            zf.extractall(dest)
        found = list(dest.glob("Payload/*.app"))
        if not found:
            raise ValueError(f"No Payload/*.app found inside {source}")
        return found[0]
    raise ValueError(f"Expected iOS .app directory or .ipa file: {source}")


def build_runtime(clang: Path, out_so: Path) -> None:
    out_so.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [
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
        ],
        check=True,
    )


def build_apk(
    source: Path,
    out_apk: Path | None = None,
    force_assets: bool = False,
    lan_host: str = "http://127.0.0.1:27890",
    cut_mac: Path | None = None,
) -> Path:
    work_dir = ROOT / "work"
    out_dir = work_dir / "android_relink"
    out_dir.mkdir(parents=True, exist_ok=True)
    apk_out = out_apk or (out_dir / "ReUnited-Android-Real.apk")

    bt, android_jar, clang, ext, exe = _android_tools()
    javac = shutil.which("javac")
    keytool = shutil.which("keytool")
    if not javac or not keytool:
        raise RuntimeError("JDK tools (javac, keytool) not found on PATH.")

    print("== 1/6 Unity 2020.3.12f1 Android player")
    player = unity_android.ensure_unity_android(work_dir)
    libunity = player / "Variations/il2cpp/Release/Libs/arm64-v8a/libunity.so"
    libmain = player / "Variations/il2cpp/Release/Libs/arm64-v8a/libmain.so"
    unity_jar = player / "Variations/il2cpp/Release/Classes/classes.jar"
    android_builtin = player / "Data/unity default resources"

    print("== 2/6 Resolve iOS 1.3.0 app")
    ios_app = _resolve_ios_app(source, work_dir)
    uf_path = ios_app / "Frameworks/UnityFramework.framework/UnityFramework"
    ios_data = ios_app / "Data"

    print("== 3/6 Relink iOS UnityFramework -> libil2cpp.so")
    libil2cpp = out_dir / "libil2cpp.so"
    relink_report = out_dir / "relink_report.json"
    info = recomp_ios_android.relink(uf_path, libil2cpp, relink_report)
    print(f"   {libil2cpp.name}: {info['output_size']:,} bytes, {info['il2cpp_exports']} il2cpp_* exports")

    print("== 4/6 Compile libccr_android_rt.so")
    librt = out_dir / "libccr_android_rt.so"
    build_runtime(clang, librt)
    print(f"   {librt.name}: {librt.stat().st_size:,} bytes")

    print("== 5/6 Convert iOS Data (Metal->GLES3 shaders, PVRTC->RGBA32 textures)")
    assets_dir = out_dir / "assets"
    bundles = assets_dir / "AssetBundles/ios"
    catalogue = bundles / "inapp_catalogue"
    if not cut_mac and catalogue.is_file() and b'"cut_levels"' in catalogue.read_bytes():
        force_assets = True  # Never carry an earlier import into a build without the companion.
    conv_report = out_dir / "conversion_report.json"
    if force_assets or not conv_report.is_file() or not (assets_dir / "bin/Data/globalgamemanagers").is_file():
        if assets_dir.exists():
            shutil.rmtree(assets_dir)
        convert_ios_android.convert_all(ios_data, assets_dir, android_builtin, conv_report, lan_host=lan_host)
    else:
        print(f"   Reusing converted assets at {assets_dir} (pass --force-assets to rebuild)")
        for text in (assets_dir / "Language Strings").glob("*.bytes"):    # older conversions kept the iCloud message
            convert_ios_android.macho_patch.blank_untrue_texts(text)

    if cut_mac:
        from cut_import import add_levels
        add_levels(cut_mac, bundles, workers=4, folder="Cut Levels")
    print("== 6/6 Package, zipalign (16 KB), and sign APK")
    stage = out_dir / "apk_stage"
    if stage.exists():
        shutil.rmtree(stage)
    classes_dir = stage / "classes"
    dex_dir = stage / "dex"
    classes_dir.mkdir(parents=True)
    dex_dir.mkdir(parents=True)

    java_srcs = sorted((ROOT / "android_relink/src").rglob("*.java"))
    cp = f"{android_jar}{os.pathsep}{unity_jar}"
    subprocess.run(
        [javac, "--release", "11", "-classpath", cp, "-d", str(classes_dir), *map(str, java_srcs)],
        check=True,
    )
    class_files = sorted(classes_dir.rglob("*.class"))
    subprocess.run(
        [
            str(bt / f"d8{ext}"), "--min-api", "26", "--lib", str(android_jar),
            "--output", str(dex_dir), *map(str, class_files), str(unity_jar),
        ],
        check=True,
    )

    unaligned = stage / "unaligned.apk"
    aligned = stage / "aligned.apk"
    link_cmd = [
        str(bt / f"aapt2{exe}"), "link",
        "--manifest", str(ROOT / "android_relink/AndroidManifest.xml"),
        "-I", str(android_jar),
        "-o", str(unaligned),
    ]
    res_dir = ROOT / "android_relink/res"
    stage_res = stage / "res"
    if res_dir.is_dir():
        shutil.copytree(res_dir, stage_res)
    else:
        stage_res.mkdir(parents=True)
    icon_src = app_icon.stage_android_icons(ios_app, stage_res)
    print(f"   Staged Android launcher icons from {icon_src.name}")
    res_flat = stage / "res_flat.zip"
    subprocess.run(
        [str(bt / f"aapt2{exe}"), "compile", "--dir", str(stage_res), "-o", str(res_flat)],
        check=True,
    )
    link_cmd.append(str(res_flat))
    subprocess.run(link_cmd, check=True)

    # Insert classes.dex (deflated), all 4 ARM64 .so libraries (ZIP_STORED), and all assets (ZIP_STORED for direct mmap).
    with zipfile.ZipFile(unaligned, "a", allowZip64=True) as apk:
        apk.write(dex_dir / "classes.dex", "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
        for name, path in [
            ("lib/arm64-v8a/libmain.so", libmain),
            ("lib/arm64-v8a/libunity.so", libunity),
            ("lib/arm64-v8a/libil2cpp.so", libil2cpp),
            ("lib/arm64-v8a/libccr_android_rt.so", librt),
        ]:
            apk.write(path, name, compress_type=zipfile.ZIP_STORED)
        for fp in sorted(assets_dir.rglob("*")):
            if not fp.is_file():
                continue
            arc = "assets/" + fp.relative_to(assets_dir).as_posix()
            ctype = zipfile.ZIP_STORED
            apk.write(fp, arc, compress_type=ctype)

    subprocess.run(
        [str(bt / f"zipalign{exe}"), "-f", "-P", "16", "4", str(unaligned), str(aligned)],
        check=True,
    )

    keystore = work_dir / "android/debug.keystore"
    if not keystore.is_file():
        keystore.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(
            [
                keytool, "-genkeypair", "-keystore", str(keystore),
                "-storepass", "android", "-keypass", "android",
                "-alias", "androiddebugkey", "-keyalg", "RSA", "-keysize", "2048",
                "-validity", "10000", "-dname", "CN=ReUnited Debug,O=Local,C=US",
            ],
            check=True,
        )

    subprocess.run(
        [
            str(bt / f"apksigner{ext}"), "sign",
            "--ks", str(keystore), "--ks-pass", "pass:android", "--key-pass", "pass:android",
            "--out", str(apk_out), str(aligned),
        ],
        check=True,
    )
    subprocess.run([str(bt / f"zipalign{exe}"), "-c", "-P", "16", "4", str(apk_out)], check=True)
    subprocess.run([str(bt / f"apksigner{ext}"), "verify", "--verbose", str(apk_out)], check=True)
    for tmp_apk in (unaligned, aligned):
        if tmp_apk.is_file():
            tmp_apk.unlink()
    print(f"Built signed 16KB-aligned APK: {apk_out} ({apk_out.stat().st_size:,} bytes)")
    print("Local private build only. Do not distribute. Not installed to any device.")
    return apk_out


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Path to iOS 1.3.0 .ipa or extracted .app directory")
    parser.add_argument("--out", type=Path, default=None)
    parser.add_argument("--force-assets", action="store_true")
    parser.add_argument("--lan-host", default="http://127.0.0.1:27890")
    args = parser.parse_args()
    build_apk(args.source, args.out, args.force_assets, args.lan_host)
    return 0


if __name__ == "__main__":
    sys.exit(main())
