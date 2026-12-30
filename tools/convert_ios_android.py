"""Convert iOS 1.3.0 Unity 2020.3.12f1 Data files for Android GLES3 (platform=13 / GPU platform=9).

Usage:
  convert_ios_android.py <ios_Data_dir> <out_assets_dir> [--android-builtin <path>] [--report <path>]
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
import gc
import json
import math
import os
from pathlib import Path
import shutil
import sys
import time
import traceback

import astc_encoder
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import macho_patch
import msl2glsl

ANDROID_PLATFORM = 13  # UnityEditor.BuildTarget.Android
GLES3_API = 11         # UnityEngine.Rendering.GraphicsDeviceType.OpenGLES3
PVRTC_FORMATS = (32, 33)  # PVRTC_RGB4, PVRTC_RGBA4
ASTC_6X6_FORMAT = 50   # TextureFormat.ASTC_6x6 (also ASTC_RGB_6x6 in older enum)
DEFAULT_LAN_HOST = "http://127.0.0.1:27890"
_ASTC_CTXS: dict[int, astc_encoder.ASTCContext] = {}
_ASTC_SWIZZLE = astc_encoder.ASTCSwizzle.from_str("RGBA")
_OPT_MB_PREFIXES = ("common_fx-", "common_scenes-", "zone_", "gui_scenes-", "boot-")


def _get_astc_ctx(color_space: int) -> astc_encoder.ASTCContext:
    cs = 1 if color_space == 1 else 0
    ctx = _ASTC_CTXS.get(cs)
    if ctx is None:
        profile = astc_encoder.ASTCProfile.LDR_SRGB if cs == 1 else astc_encoder.ASTCProfile.LDR
        cfg = astc_encoder.ASTCConfig(profile, 6, 6, 1, astc_encoder.ASTCQualityPreset.MEDIUM)
        ctx = astc_encoder.ASTCContext(cfg, 1)
        _ASTC_CTXS[cs] = ctx
    return ctx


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
    w, h = img.size
    orig_mips = max(1, int(t.get("m_MipCount", 1)))
    mip_count = int(math.floor(math.log2(max(w, h)))) + 1 if orig_mips > 1 else 1
    ctx = _get_astc_ctx(t.get("m_ColorSpace", 1))
    # Resize RGB and A separately with BOX to avoid PIL premultiply/unpremultiply division
    # blow-ups when alpha stores roughness/mask values near 0/255 (e.g. moon_master_d).
    rgb_src = Image.merge("RGB", img.split()[:3])
    alpha_src = img.split()[3]
    chunks = []
    for m in range(mip_count):
        mw = max(1, w >> m)
        mh = max(1, h >> m)
        if m == 0:
            mip_img = img
        else:
            mip_img = Image.merge(
                "RGBA",
                (*rgb_src.resize((mw, mh), Image.Resampling.BOX).split(),
                 alpha_src.resize((mw, mh), Image.Resampling.BOX)),
            )
        # Unity stores Texture2D rows bottom-up; UnityPy .image flips to top-down PIL orientation.
        raw = mip_img.transpose(Image.FLIP_TOP_BOTTOM).tobytes()
        aimg = astc_encoder.ASTCImage(astc_encoder.ASTCType.U8, mw, mh, 1, raw)
        enc = bytes(ctx.compress(aimg, _ASTC_SWIZZLE))
        expected = ((mw + 5) // 6) * ((mh + 5) // 6) * 16
        if len(enc) != expected:
            raise RuntimeError(f"ASTC 6x6 size mismatch for {t.get('m_Name')} mip {m} ({mw}x{mh}): {len(enc)} != {expected}")
        chunks.append(enc)
    blob = b"".join(chunks)
    t["m_TextureFormat"] = ASTC_6X6_FORMAT
    t["m_CompleteImageSize"] = len(blob)
    t["m_MipCount"] = mip_count
    t["m_ImageCount"] = 1
    t["m_TextureDimension"] = t.get("m_TextureDimension", 2)
    t["image data"] = blob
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
        check_mb = os.path.basename(src).startswith(_OPT_MB_PREFIXES)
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
                elif tn == "QualitySettings":
                    t = o.read_typetree()
                    for q in t.get("m_QualitySettings", []):
                        q["shadows"] = 1
                        q["shadowResolution"] = 0
                        q["shadowCascades"] = 1
                        q["anisotropicTextures"] = 0
                        q["softParticles"] = False
                        q["antiAliasing"] = 0
                    o.save_typetree(t)
                elif tn == "Camera":
                    t = o.read_typetree()
                    dirty = False
                    if t.get("m_AllowMSAA"):
                        t["m_AllowMSAA"] = False
                        dirty = True
                    if t.get("m_HDR"):
                        t["m_HDR"] = False
                        dirty = True
                    if dirty:
                        o.save_typetree(t)
                elif tn == "MonoBehaviour" and check_mb:
                    try:
                        t = o.read_typetree()
                    except Exception:
                        continue
                    if "finalBlitToCameraTarget" in t:
                        t["m_Enabled"] = 0
                        t["stopNaNPropagation"] = 0
                        o.save_typetree(t)
                    elif t.get("m_Name") in ("AmbientOcclusion", "Bloom", "Vignette") and "active" in t and isinstance(t.get("enabled"), dict):
                        t["active"] = 0
                        t["enabled"]["value"] = 0
                        o.save_typetree(t)
                elif tn == "PlayerSettings":
                    t = o.read_typetree()
                    t["productName"] = "ChuChu Rocket! Universe"
                    if "submitAnalytics" in t:
                        t["submitAnalytics"] = False
                    if "defaultScreenOrientation" in t:
                        t["defaultScreenOrientation"] = 4  # AutoRotation
                    if "resolutionScalingMode" in t:
                        t["resolutionScalingMode"] = 1  # FixedDpi
                    if "targetPixelDensity" in t:
                        t["targetPixelDensity"] = 160   # 1280x800 on 240 DPI tablet (1.5x HWC scale)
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
    progress_cb=None,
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
            if rel_parts[:2] == ("Raw", "Language Strings"):
                macho_patch.blank_untrue_texts(dst)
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

    def _handle_result(idx, res):
        nonlocal total_sh, total_pvrtc
        src, sh, pv, notes, err = res
        if err:
            failed.append((src, err))
            print(f"FAILED {src}:\n{err}", file=sys.stderr)
        else:
            total_sh += sh
            total_pvrtc += pv
            for n in notes:
                all_notes.setdefault(n, []).append(os.path.basename(src))
        if progress_cb is not None:
            progress_cb(idx, len(jobs), os.path.basename(src))

    if workers <= 1:
        # Process smallest-first so UI progress advances immediately and memory stays low.
        jobs.sort(key=lambda pair: os.path.getsize(pair[0]))
        for idx, job in enumerate(jobs, start=1):
            if progress_cb is not None:
                progress_cb(idx - 1, len(jobs), os.path.basename(job[0]))
            _handle_result(idx, _convert_file(job))
            if idx % 20 == 0:
                gc.collect()
    else:
        with ProcessPoolExecutor(max_workers=workers) as ex:
            for idx, res in enumerate(ex.map(_convert_file, jobs), start=1):
                _handle_result(idx, res)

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
