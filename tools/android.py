"""Prepare an experimental native tile reader and local board data, without an APK or device access."""
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import zipfile

from source import bundle

ROOT = Path(__file__).resolve().parents[1]
TILE = struct.Struct("<9f8i")
IOS_CODE = "Frameworks/UnityFramework.framework/UnityFramework"


def ndk_compiler():
    host = {"win32": "windows", "linux": "linux", "darwin": "darwin"}[sys.platform]
    sdk = Path(os.getenv("ANDROID_HOME") or os.getenv("ANDROID_SDK_ROOT")
               or Path(os.getenv("LOCALAPPDATA", ".")) / "Android/Sdk")
    folders = sorted((sdk / "ndk").glob("*"), key=lambda p: tuple(map(int, re.findall(r"\d+", p.name))),
                     reverse=True)
    if os.getenv("ANDROID_NDK_HOME"):
        folders.insert(0, Path(os.environ["ANDROID_NDK_HOME"]))
    for folder in folders:
        path = folder / "toolchains/llvm/prebuilt" / (host + "-x86_64") / "bin"
        compiler = path / ("clang++.exe" if host == "windows" else "clang++")
        if compiler.is_file():
            return compiler
    return None


def check(app):
    with bundle(app) as (read, mac):
        binary = read("Contents/Frameworks/GameAssembly.dylib" if mac else IOS_CODE, 128 << 20)
        if len(binary) < 32 or binary[:4] != b"\xcf\xfa\xed\xfe":
            raise ValueError("Expected a thin 64-bit Mach-O image.")
        arch = {0x1000007: "x86_64", 0x100000c: "arm64"}.get(struct.unpack_from("<I", binary, 4)[0])
        if arch != ("x86_64" if mac else "arm64"):
            raise ValueError("Unsupported game architecture.")
        data = "Contents/Resources/Data/" if mac else "Data/"
        managers = read(data + "globalgamemanagers", 16 << 20)
        version = re.search(rb"20\d\d\.\d+\.\d+f\d+\x00", managers[:128])
        meta = read(data + ("il2cpp_data/" if mac else "Managed/") + "Metadata/global-metadata.dat", 64 << 20)
        if not version or len(meta) < 8 or meta[:4] != b"\xaf\x1b\xb1\xfa":
            raise ValueError("Unsupported Unity player or IL2CPP metadata.")
        compiler = ndk_compiler()
        return dict(source_cpu=arch, unity=version[0][:-1].decode(),
                    metadata=struct.unpack_from("<I", meta, 4)[0],
                    target="arm64-v8a", ndk=str(compiler) if compiler else "missing",
                    code_port="x64 gameplay needs an ARM64 implementation" if mac else
                              "ARM64 UnityFramework still depends on the iOS player",
                    apk=False)


def levels(app):
    if app.is_dir():
        base = ("Contents/Resources/Data/StreamingAssets/AssetBundles/osx" if (app / "Contents").is_dir()
                else "Data/Raw/AssetBundles/ios")
        for path in sorted((app / base / "level_definitions").iterdir()):
            if path.is_file() and path.stat().st_size <= 16 << 20:
                yield path.name, path.read_bytes()
    else:
        with zipfile.ZipFile(app) as ipa:
            for entry in ipa.infolist():
                if re.fullmatch(r"Payload/[^/]+\.app/Data/Raw/AssetBundles/ios/level_definitions/[^/]+",
                                entry.filename) and entry.file_size <= 16 << 20:
                    yield entry.filename.rsplit("/", 1)[1], ipa.read(entry)


def encode(nodes):
    if not 0 < len(nodes) <= 65536:
        raise ValueError("Invalid board size")
    out = bytearray(struct.pack("<4sI", b"CCR1", len(nodes)))
    for i, node in enumerate(nodes):
        exits = node["Exits"]
        if (node["Id"] != i or len(exits) != 4 or any(e < -1 or e >= len(nodes) for e in exits)):
            raise ValueError("Unsupported tile links")
        vectors = [node[k][axis] for k in ("Pos", "Normal", "Direction") for axis in "xyz"]
        out.extend(TILE.pack(*vectors, *exits, node["Height"], node["RampExit"],
                             node["NodeType"], node["VisualVariant"]))
    return out


def prepare(app, platform):
    try:
        import UnityPy
    except ImportError:
        raise ValueError("Install requirements.txt into this Python environment first.") from None
    compiler = ndk_compiler()
    if not compiler:
        raise ValueError("Set ANDROID_NDK_HOME to the installed Android NDK.")
    out = ROOT / "work/android" / platform
    out.mkdir(parents=True, exist_ok=True)
    lib = out / "libccrboard.so"
    subprocess.run([compiler, "--target=aarch64-linux-android26", "-O2", "-shared", "-fPIC",
                    "-fvisibility=hidden", "-static-libstdc++", "-Wl,-z,max-page-size=16384",
                    ROOT / "src/board.cpp", "-o", lib], check=True)
    with lib.open("rb") as stream:
        header = stream.read(20)
        if header[:6] != b"\x7fELF\x02\x01" or header[16:20] != b"\x03\0\xb7\0":
            raise ValueError("Unexpected Android native library format.")
    seen = set()
    count = 0
    temp = out / "boards.tmp"
    with zipfile.ZipFile(temp, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, raw in levels(app):
            key = re.sub(r"-[0-9]+$", "", name.lower())
            if not re.fullmatch(r"[a-z0-9_ -]+", key) or key in seen:
                raise ValueError("Unsupported or duplicate level identifier " + key)
            env = UnityPy.load(raw)
            fields = {o.path_id: o.read_typetree() for o in env.objects if o.type.name == "MonoBehaviour"}
            graphs = list(dict.fromkeys(f["GameField"]["m_PathID"] for f in fields.values() if "GameField" in f))
            if not graphs:
                raise ValueError("No tile graph in " + name)
            for i, graph in enumerate(graphs):
                nodes = fields[graph]["GameFieldNodes"]
                archive.writestr(key + (f".{i+1}" if i else "") + ".board", encode(nodes))
                count += len(nodes)
            seen.add(key)
        if not seen:
            raise ValueError("No level definitions found")
    temp.replace(out / "boards.zip")
    print(len(seen), "bundles,", count, "tiles in", out)
    print("Local development files only. No APK. Do not distribute the extracted data.")
    return 0
