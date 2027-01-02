"""On-device Android builder pipeline invoked from BuilderActivity via Chaquopy."""
from __future__ import annotations

import gc
import io
from pathlib import Path
import shutil
import sys
import zipfile

# Ensure bundled ccr_tools modules can import each other directly (e.g. `import macho_patch`).
_TOOLS_DIR = Path(__file__).resolve().parent / "ccr_tools"
if str(_TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(_TOOLS_DIR))

import apk_pack
import app_icon
import convert_ios_android
import recomp_ios_android
import unity_android


def _extract_ipa_app(ipa_path: Path, dst_app: Path, report) -> Path:
    """Extract Payload/*.app from an iOS .ipa archive."""
    if dst_app.parent.exists():
        shutil.rmtree(dst_app.parent)
    dst_app.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(ipa_path, "r") as zf:
        entries = [
            info for info in zf.infolist()
            if not info.is_dir() and info.filename.startswith("Payload/") and ".app/" in info.filename
        ]
        if not entries:
            raise ValueError("Selected file does not contain Payload/*.app (is this a valid iOS 1.3.0 .ipa?)")
        total = len(entries)
        root_dir = dst_app.parent.parent
        for idx, info in enumerate(entries, start=1):
            parts = Path(info.filename).parts
            if ".." in parts:
                continue
            target = root_dir / Path(*parts)
            target.parent.mkdir(parents=True, exist_ok=True)
            with zf.open(info, "r") as src, target.open("wb") as out:
                while True:
                    chunk = src.read(1 << 18)
                    if not chunk:
                        break
                    out.write(chunk)
            if idx == 1 or idx == total or idx % 20 == 0:
                report(0.02 + 0.10 * (idx / total), f"Extracting iOS IPA ({idx}/{total})")

    # Locate the extracted .app directory.
    apps = sorted(p for p in (dst_app.parent.parent / "Payload").iterdir() if p.is_dir() and p.suffix == ".app")
    if not apps:
        raise FileNotFoundError("No .app directory found after extracting IPA")
    return apps[0]


def build_game_apk(
    ipa_path_str: str,
    work_dir_str: str,
    unity_cache_str: str,
    builder_assets_str: str,
    out_unsigned_apk_str: str,
    callback=None,
    cut_zip=None,
) -> str:
    """Build an unsigned 16 KB-aligned native Android APK from an iOS 1.3.0 .ipa."""
    def report(frac: float, msg: str) -> None:
        clamped = max(0.0, min(1.0, float(frac)))
        if callback is not None:
            callback.onProgress(clamped, str(msg))

    ipa_path = Path(ipa_path_str)
    work_dir = Path(work_dir_str)
    unity_cache = Path(unity_cache_str)
    builder_assets = Path(builder_assets_str)
    out_unsigned_apk = Path(out_unsigned_apk_str)

    if not ipa_path.is_file():
        raise FileNotFoundError(f"IPA not found: {ipa_path}")

    # Clean transient workspace while keeping unity_cache across rebuilds.
    if work_dir.exists():
        shutil.rmtree(work_dir)
    work_dir.mkdir(parents=True, exist_ok=True)

    # 1. Extract IPA (0.02 -> 0.12)
    report(0.02, "Opening iOS 1.3.0 IPA...")
    ios_app = _extract_ipa_app(ipa_path, work_dir / "Payload/ChuChu.app", report)
    uf_path = ios_app / "Frameworks/UnityFramework.framework/UnityFramework"
    ios_data = ios_app / "Data"
    if not uf_path.is_file() or not ios_data.is_dir():
        raise FileNotFoundError(
            "Missing Frameworks/UnityFramework.framework/UnityFramework or Data/ inside IPA"
        )

    # 2. Download / verify / extract Unity 2020.3.12f1 Android player (0.12 -> 0.34)
    report(0.12, "Checking Unity 2020.3.12f1 Android player...")
    player = unity_android.ensure_unity_android(
        unity_cache,
        progress_cb=lambda f, m: report(0.12 + 0.22 * f, m),
    )
    libmain = player / "Variations/il2cpp/Release/Libs/arm64-v8a/libmain.so"
    libunity = player / "Variations/il2cpp/Release/Libs/arm64-v8a/libunity.so"
    unity_dex = player / "Variations/il2cpp/Release/Classes/classes.dex"
    android_builtin = player / "Data/unity default resources"
    gc.collect()

    # 3. Relink iOS UnityFramework -> libil2cpp.so (0.34 -> 0.44)
    report(0.35, "Relinking iOS UnityFramework to Android ARM64...")
    libil2cpp = work_dir / "libil2cpp.so"
    recomp_ios_android.relink(uf_path, libil2cpp, work_dir / "relink_report.json")
    gc.collect()

    # 4. Convert iOS Data (Metal -> GLES3 shaders, PVRTC -> ASTC 6x6) (0.44 -> 0.84)
    report(0.44, "Converting shaders and textures for Android...")
    assets_dir = work_dir / "assets"
    convert_ios_android.convert_all(
        ios_data,
        assets_dir,
        android_builtin,
        report_path=work_dir / "conversion_report.json",
        workers=1,
        progress_cb=lambda done, total, name: report(
            0.44 + 0.40 * (done / max(1, total)),
            f"Converting ({done}/{total}): {name}",
        ),
    )
    gc.collect()

    if cut_zip:
        import cut_import
        report(0.84, "Adding Cut Levels from Mac 1.2.1...")
        mac = cut_import.unpack_mac_zip(cut_zip, work_dir / "mac_levels")
        cut_import.add_levels(mac, assets_dir / "AssetBundles/ios", workers=0)
        gc.collect()

    # 5. Decode original iOS AppIcon (0.84 -> 0.86)
    report(0.84, "Extracting original app icon...")
    icon_pngs: dict[str, bytes] = {}
    try:
        icon_src = app_icon.find_ios_app_icon(ios_app)
        icon_img = app_icon.decode_cgbi_png(icon_src)
        from PIL import Image
        for folder, size in app_icon.ANDROID_MIPMAPS:
            buf = io.BytesIO()
            icon_img.resize((size, size), Image.Resampling.LANCZOS).save(buf, format="PNG")
            icon_pngs[folder] = buf.getvalue()
    except Exception as exc:
        print(f"Warning: could not extract iOS AppIcon ({exc}); using placeholder")

    # 6. Pack 16 KB-aligned unsigned APK (0.86 -> 0.96)
    report(0.86, "Packaging 16 KB-aligned APK...")
    dex_files = [
        ("classes.dex", builder_assets / "game_classes.dex"),
        ("classes2.dex", unity_dex),
    ]
    so_files = [
        ("lib/arm64-v8a/libmain.so", libmain),
        ("lib/arm64-v8a/libunity.so", libunity),
        ("lib/arm64-v8a/libil2cpp.so", libil2cpp),
        ("lib/arm64-v8a/libccr_android_rt.so", builder_assets / "libccr_android_rt.so"),
    ]
    apk_pack.pack_aligned_apk(
        builder_assets / "template_base.apk",
        dex_files,
        so_files,
        icon_pngs,
        assets_dir,
        out_unsigned_apk,
        progress_cb=lambda done, total, name: report(
            0.86 + 0.10 * (done / max(1, total)),
            f"Packaging APK ({done}/{total})",
        ),
    )

    # Free transient extracted/converted files right away.
    try:
        shutil.rmtree(work_dir)
    except Exception:
        pass
    gc.collect()
    report(0.96, "Signing APK on device...")
    return str(out_unsigned_apk)
