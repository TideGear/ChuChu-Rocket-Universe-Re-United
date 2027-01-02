"""Stage and patch a native iOS 1.3.0 .app/.ipa for Re-United LAN play.

Never modifies the original .ipa or .app, and never interacts with any connected device.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import apple_hooks
import macho_patch

IOS_FRAMEWORK_SHA256 = "a9ad903fffd248e17c7e4c9648b89a95425f9b4bd7bd83624a8d7eca88d3665f"
IOS_UF_REL = Path("Frameworks/UnityFramework.framework/UnityFramework")
IOS_PLIST_REL = Path("Info.plist")
IOS_META_REL = Path("Data/Managed/Metadata/global-metadata.dat")
IOS_FW_INSTALL = "@rpath/ReUnitediOS.framework/ReUnitediOS"
DEFAULT_LAN_HOST = "http://127.0.0.1:27890"
CPU_TYPE_ARM64 = 0x0100000C
MH_DYLIB = 6


def _sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _resolve_ios_app(source: Path) -> Path:
    if source.is_dir():
        if (source / "Data").is_dir() and (source / "Frameworks").is_dir():
            return source
        raise ValueError(f"Not an extracted iOS .app directory: {source}")
    if source.suffix.lower() == ".ipa":
        dest = ROOT / "work/ipa"
        found = list(dest.glob("Payload/*.app"))
        if found and (found[0] / IOS_UF_REL).is_file():
            return found[0]
        dest.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(source) as zf:
            zf.extractall(dest)
        found = list(dest.glob("Payload/*.app"))
        if not found:
            raise ValueError(f"No Payload/*.app found inside {source}")
        return found[0]
    raise ValueError(f"Expected iOS .app directory or .ipa file: {source}")


def _copy_tree(src: Path, dst: Path) -> None:
    if dst.exists():
        shutil.rmtree(dst)
    dst.parent.mkdir(parents=True, exist_ok=True)
    try:
        shutil.copytree(src, dst, symlinks=True)
    except (shutil.Error, OSError):
        if dst.exists():
            shutil.rmtree(dst)
        shutil.copytree(src, dst, symlinks=False)


def _pack_unsigned_ipa(payload_parent: Path, out_ipa: Path) -> Path:
    payload_dir = payload_parent / "Payload"
    if not payload_dir.is_dir():
        raise ValueError(f"Missing Payload directory under {payload_parent}")
    out_ipa.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out_ipa, "w", compression=zipfile.ZIP_DEFLATED, allowZip64=True) as zf:
        for fp in sorted(payload_dir.rglob("*")):
            if fp.is_file():
                arc = fp.relative_to(payload_parent).as_posix()
                zf.write(fp, arc)
    return out_ipa


def patch_ios(
    source: Path,
    out_dir: Path | None = None,
    lan_host: str = DEFAULT_LAN_HOST,
    inject_dylib: bool = True,
    allow_unknown: bool = False,
    framework_path: Path | None = None,
    pack_ipa: Path | bool | None = None,
    cut_mac: Path | None = None,
) -> dict:
    """Stage and patch a private copy of iOS 1.3.0 Payload/ChuChu.app under work/ios/."""
    src_app = _resolve_ios_app(source)
    for rel in (IOS_UF_REL, IOS_PLIST_REL, IOS_META_REL):
        if not (src_app / rel).is_file():
            raise ValueError(f"Missing required iOS file: {src_app / rel}")

    fw_sha = _sha256(src_app / IOS_UF_REL)
    if fw_sha != IOS_FRAMEWORK_SHA256:
        msg = f"Unexpected UnityFramework SHA-256: {fw_sha} (expected {IOS_FRAMEWORK_SHA256})"
        if not allow_unknown:
            raise ValueError(msg)
        print(f"WARNING: {msg}", file=sys.stderr)

    work_dir = out_dir or (ROOT / "work/ios")
    staged_app = work_dir / "Payload/ChuChu.app"
    if staged_app.resolve() == src_app.resolve():
        raise ValueError("Refusing to patch the original iOS .app in place")

    _copy_tree(src_app, staged_app)
    if cut_mac:
        from cut_import import add_levels
        add_levels(cut_mac, staged_app / "Data/Raw/AssetBundles/ios", workers=4, folder="Cut Levels")

    meta_info = macho_patch.patch_metadata_gatekeeper(staged_app / IOS_META_REL, lan_host)
    if meta_info["version"] != 27:
        raise ValueError(f"Expected IL2CPP metadata v27 in iOS 1.3.0, got v{meta_info['version']}")
    macho_patch.enable_lan_ats(staged_app / IOS_PLIST_REL)
    for text in (staged_app / "Data/Raw/Language Strings").glob("*.bytes"):
        macho_patch.blank_untrue_texts(text)

    fw_patch = None
    hooks = None
    framework_bundled = False
    framework_source = None
    if inject_dylib:
        fw_patch = macho_patch.inject_load_dylib(staged_app / IOS_UF_REL, IOS_FW_INSTALL, strip_codesig=True)
        hooks = apple_hooks.install(staged_app / IOS_UF_REL, apple_hooks.IOS, fw_sha)
        fw_bundle = staged_app / "Frameworks/ReUnitediOS.framework"
        fw_bundle.mkdir(parents=True, exist_ok=True)
        if framework_path is None:
            default_ci = ROOT / "work/ci/ReUnitediOS.framework"
            if (default_ci / "ReUnitediOS").is_file():
                framework_path = default_ci
        plist_src = ROOT / "src/ios/Info.plist"
        if framework_path is not None:
            if framework_path.is_dir():
                fw_bin = framework_path / "ReUnitediOS"
                cand_plist = framework_path / "Info.plist"
            else:
                fw_bin = framework_path
                cand_plist = framework_path.parent / "Info.plist"
            if not fw_bin.is_file():
                raise ValueError(f"Pre-compiled ReUnitediOS binary not found: {fw_bin}")
            fi = macho_patch.inspect_macho_64(fw_bin.read_bytes())
            if fi["cputype"] != CPU_TYPE_ARM64 or fi["filetype"] != MH_DYLIB:
                raise ValueError(
                    f"Expected arm64 MH_DYLIB for {fw_bin}, got "
                    f"cputype={hex(fi['cputype'])} filetype={fi['filetype']}"
                )
            shutil.copyfile(fw_bin, fw_bundle / "ReUnitediOS")
            if cand_plist.is_file():
                plist_src = cand_plist
            framework_bundled = True
            framework_source = str(fw_bin.resolve())
        shutil.copyfile(plist_src, fw_bundle / "Info.plist")

    packed_ipa_path = None
    if pack_ipa:
        ipa_out = (work_dir / "ReUnited-iOS-Native.ipa") if isinstance(pack_ipa, bool) else Path(pack_ipa)
        _pack_unsigned_ipa(work_dir, ipa_out)
        packed_ipa_path = str(ipa_out.resolve())

    report = {
        "source": str(source.resolve()),
        "staged_app": str(staged_app.resolve()),
        "unity_framework_sha256": fw_sha,
        "lan_host": lan_host,
        "metadata_patch": meta_info,
        "ats_enabled": True,
        "framework_install_name": IOS_FW_INSTALL if inject_dylib else None,
        "framework_patch": fw_patch,
        "hooks": hooks,
        "framework_bundled": framework_bundled,
        "framework_source": framework_source,
        "packed_ipa": packed_ipa_path,
    }
    report_path = work_dir / "patch_report.json"
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    print(f"Staged native iOS app: {staged_app}")
    print(f"Report written: {report_path}")
    if packed_ipa_path:
        print(f"Packed unsigned IPA: {packed_ipa_path}")
        print("Sign and install on your own iOS device with Xcode, Sideloadly, AltStore, or SideStore using your Apple ID.")
    elif framework_bundled:
        print("ReUnitediOS.framework is bundled. Pass --pack-ipa to create an unsigned IPA for sideloading.")
    else:
        print("On a Mac with Xcode, compile ReUnitediOS.framework and repack unsigned IPA:")
        print(f'  bash src/ios/build_ios.sh "{staged_app}"')
    return report


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Path to iOS 1.3.0 .ipa or extracted .app directory")
    parser.add_argument("--out", type=Path, default=None, help="Output staging root (contains Payload/ChuChu.app)")
    parser.add_argument("--lan-host", default=DEFAULT_LAN_HOST, help="Gatekeeper LAN URL (<= 37 bytes)")
    parser.add_argument("--no-dylib", action="store_true", help="Skip LC_LOAD_DYLIB injection")
    parser.add_argument("--allow-unknown", action="store_true", help="Warn instead of failing on unknown UnityFramework SHA-256")
    parser.add_argument("--framework", type=Path, default=None, help="Pre-compiled arm64 ReUnitediOS.framework dir or binary (e.g. from GitHub Actions CI)")
    parser.add_argument("--pack-ipa", nargs="?", const=True, default=None, help="Pack unsigned Payload/ into an .ipa (optional output path)")
    args = parser.parse_args()
    pack_arg = Path(args.pack_ipa) if isinstance(args.pack_ipa, str) else args.pack_ipa
    patch_ios(args.source, args.out, args.lan_host, not args.no_dylib, args.allow_unknown, args.framework, pack_arg)
    return 0


if __name__ == "__main__":
    sys.exit(main())
