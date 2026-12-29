"""Convert iOS 1.3.0 Unity 2020.3.12f1 Data files for Android GLES3 (platform=13 / GPU platform=9).

Usage:
  convert_ios_android.py <ios_Data_dir> <out_assets_dir> [--android-builtin <path>] [--report <path>]
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
import json
import os
from pathlib import Path
import shutil
import sys
import time
import traceback

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import macho_patch
import msl2glsl

ANDROID_PLATFORM = 13  # UnityEditor.BuildTarget.Android
GLES3_API = 11         # UnityEngine.Rendering.GraphicsDeviceType.OpenGLES3
PVRTC_FORMATS = (32, 33)  # PVRTC_RGB4, PVRTC_RGBA4
RGBA32_FORMAT = 4
DEFAULT_LAN_HOST = "http://127.0.0.1:27890"


def _iter_serialized(f):
    from UnityPy.files import SerializedFile
    if isinstance(f, SerializedFile):
        yield f
    elif hasattr(f, "files"):
        for x in f.files.values():
            yield from _iter_serialized(x)


def _convert_pvrtc_texture(obj) -> bool:
    t = obj.read_typetree()
    if t.get("m_TextureFormat") not in PVRTC_FORMATS:
        return False
    img = obj.read().image.convert("RGBA")
    # Unity stores Texture2D rows bottom-up; UnityPy .image flips to top-down PIL orientation.
    rgba = img.transpose(Image.FLIP_TOP_BOTTOM).tobytes()
    t["m_TextureFormat"] = RGBA32_FORMAT
    t["m_CompleteImageSize"] = len(rgba)
    t["m_MipCount"] = 1
    t["m_ImageCount"] = 1
    t["m_TextureDimension"] = t.get("m_TextureDimension", 2)
    t["image data"] = rgba
    if "m_StreamData" in t and isinstance(t["m_StreamData"], dict):
        t["m_StreamData"]["offset"] = 0
        t["m_StreamData"]["size"] = 0
        t["m_StreamData"]["path"] = ""
    if "m_MipsStripped" in t:
        t["m_MipsStripped"] = 0
    if "m_StreamingMipmaps" in t:
        t["m_StreamingMipmaps"] = False
    obj.save_typetree(t)
    return True


def _convert_file(args):
    src, dst = args
    try:
        import UnityPy
        from UnityPy.enums import BuildTarget
        env = UnityPy.load(src)
        top = env.file
        sfs = list(_iter_serialized(top)) if top is not None else []
        if not sfs:
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst)
            return src, 0, 0, [], None

        shaders = 0
        pvrtc = 0
        notes = []
        changed = False
        for sf in sfs:
            sf._m_target_platform = ANDROID_PLATFORM
            sf.target_platform = BuildTarget(ANDROID_PLATFORM)
            sf.mark_changed()
            changed = True
            for o in sf.objects.values():
                tn = o.type.name
                if tn == "Shader":
                    ns = msl2glsl.convert_shader_2020_gles3(o)
                    notes.extend(ns or [])
                    shaders += 1
                elif tn == "Texture2D":
                    if _convert_pvrtc_texture(o):
                        pvrtc += 1
                elif tn == "BuildSettings":
                    t = o.read_typetree()
                    t["m_GraphicsAPIs"] = [GLES3_API]
                    o.save_typetree(t)
                elif tn == "PlayerSettings":
                    t = o.read_typetree()
                    t["productName"] = "ChuChu Rocket! Universe"
                    if "submitAnalytics" in t:
                        t["submitAnalytics"] = False
                    if "defaultScreenOrientation" in t:
                        t["defaultScreenOrientation"] = 4  # AutoRotation
                    o.save_typetree(t)

        if changed:
            data = top.save(packer="lz4") if top.__class__.__name__ == "BundleFile" else top.save()
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(dst, "wb") as fh:
                fh.write(data)
        return src, shaders, pvrtc, notes, None
    except Exception:
        return src, 0, 0, [], traceback.format_exc()


def _is_unity_data_file(p: Path) -> bool:
    if p.suffix.lower() in (".ress", ".resource", ".dat", ".json", ".config", ".bytes", ".txt", ".xml", ".dll"):
        return False
    try:
        with p.open("rb") as fh:
            h = fh.read(16)
    except OSError:
        return False
    if h.startswith(b"UnityFS"):
        return True
    name = p.name.lower()
    return (
        name in ("globalgamemanagers", "globalgamemanagers.assets", "unity_builtin_extra")
        or name.endswith(".assets")
        or name.startswith("level")
    )


def convert_all(
    ios_data: Path,
    out_assets: Path,
    android_builtin: Path,
    report_path: Path | None = None,
    workers: int = 8,
    lan_host: str = DEFAULT_LAN_HOST,
) -> dict:
    t0 = time.time()
    jobs = []
    copied = 0
    replaced_builtin = False

    for p in sorted(ios_data.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(ios_data)
        rel_parts = rel.parts

        # Raw/* maps directly to APK assets/ root (Application.streamingAssetsPath)
        if rel_parts[0] == "Raw":
            dst = out_assets / Path(*rel_parts[1:])
        else:
            # Skip iOS-only dummy files if any
            if rel_parts == ("unity default resources",):
                dst = out_assets / "bin/Data/unity default resources"
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(android_builtin, dst)
                replaced_builtin = True
                continue
            dst = out_assets / "bin/Data" / rel

        if _is_unity_data_file(p):
            jobs.append((str(p), str(dst)))
        else:
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(p, dst)
            copied += 1

    if not replaced_builtin and android_builtin.is_file():
        dst = out_assets / "bin/Data/unity default resources"
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(android_builtin, dst)
        replaced_builtin = True

    jobs.sort(key=lambda pair: -os.path.getsize(pair[0]))
    total_sh = 0
    total_pvrtc = 0
    failed = []
    all_notes = {}

    with ProcessPoolExecutor(max_workers=workers) as ex:
        for src, sh, pv, notes, err in ex.map(_convert_file, jobs):
            if err:
                failed.append((src, err))
                print(f"FAILED {src}:\n{err}", file=sys.stderr)
            else:
                total_sh += sh
                total_pvrtc += pv
                for n in notes:
                    all_notes.setdefault(n, []).append(os.path.basename(src))

    meta_out = out_assets / "bin/Data/Managed/Metadata/global-metadata.dat"
    meta_patch = None
    if meta_out.is_file():
        meta_patch = macho_patch.patch_metadata_gatekeeper(meta_out, lan_host)

    dt = time.time() - t0
    report = {
        "ios_data": str(ios_data),
        "out_assets": str(out_assets),
        "files_converted": len(jobs) - len(failed),
        "files_copied": copied,
        "files_failed": len(failed),
        "shaders_converted": total_sh,
        "pvrtc_converted": total_pvrtc,
        "replaced_unity_default_resources": replaced_builtin,
        "lan_host": lan_host,
        "metadata_patch": meta_patch,
        "notes_count": {k: len(v) for k, v in sorted(all_notes.items())},
        "elapsed_sec": round(dt, 1),
    }
    if report_path is not None:
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(
        f"Converted {report['files_converted']} files ({copied} copied, {len(failed)} failed), "
        f"{total_sh} shaders, {total_pvrtc} PVRTC textures in {dt:.1f}s"
    )
    if failed:
        raise RuntimeError(f"{len(failed)} asset file(s) failed conversion")
    return report


def main() -> int:
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ios_data", type=Path)
    parser.add_argument("out_assets", type=Path)
    parser.add_argument(
        "--android-builtin",
        type=Path,
        default=root / "work/unityandroid/player/Data/unity default resources",
    )
    parser.add_argument("--report", type=Path, default=None)
    parser.add_argument("--workers", type=int, default=8)
    parser.add_argument("--lan-host", default=DEFAULT_LAN_HOST)
    args = parser.parse_args()
    convert_all(args.ios_data, args.out_assets, args.android_builtin, args.report, args.workers, args.lan_host)
    return 0


if __name__ == "__main__":
    sys.exit(main())
