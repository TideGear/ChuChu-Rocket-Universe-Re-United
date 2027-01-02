"""Stage and patch a native macOS 1.2.1 .app bundle for Re-United LAN play.

Never modifies the original .app or .dmg. Compiles libReUnitedMac.dylib and ad-hoc
signs automatically when executed on macOS with clang++.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import apple_hooks
import image_safety
import macho_patch

MAC_BIN_REL = Path("Contents/MacOS/Chu Chu Rocket Universe")
MAC_GA_REL = Path("Contents/Frameworks/GameAssembly.dylib")
MAC_PLIST_REL = Path("Contents/Info.plist")
MAC_META_REL = Path("Contents/Resources/Data/il2cpp_data/Metadata/global-metadata.dat")
MAC_DYLIB_INSTALL = "@executable_path/../Frameworks/libReUnitedMac.dylib"
DEFAULT_LAN_HOST = "http://127.0.0.1:27890"
CPU_TYPE_X86_64 = 0x01000007
MH_DYLIB = 6


def _extract_full_dmg(dmg_path: Path, extract_root: Path) -> Path:
    exe = os.getenv("SEVENZIP", "C:/Program Files/7-Zip/7z.exe")
    if not Path(exe).is_file():
        raise ValueError("Install 7-Zip or set SEVENZIP to the path to 7z.exe.")
    image_safety.confirm(dmg_path)
    if extract_root.exists():
        shutil.rmtree(extract_root)
    extract_root.mkdir(parents=True, exist_ok=True)
    subprocess.run([exe, "x", "-y", f"-o{extract_root}", str(dmg_path.resolve())], check=True, stdout=subprocess.DEVNULL)
    apps = [p.parent.parent for p in extract_root.rglob("*.app/Contents/Info.plist")]
    if len(apps) != 1:
        raise ValueError(f"Expected one Mac .app in DMG, found {len(apps)}")
    return apps[0]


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


def _sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def patch_macos(
    source: Path,
    out_app: Path | None = None,
    lan_host: str = DEFAULT_LAN_HOST,
    inject_dylib: bool = True,
    dylib_path: Path | None = None,
) -> dict:
    """Stage and patch a private copy of Mac 1.2.1 .app into work/macos/."""
    work_dir = ROOT / "work/macos"
    work_dir.mkdir(parents=True, exist_ok=True)
    if source.suffix.lower() == ".dmg":
        src_app = _extract_full_dmg(source, work_dir / "_dmg_extract")
    elif source.is_dir() and (source / "Contents").is_dir():
        src_app = source
    else:
        raise ValueError(f"Expected Mac .app directory or .dmg file: {source}")

    for rel in (MAC_BIN_REL, MAC_GA_REL, MAC_PLIST_REL, MAC_META_REL):
        if not (src_app / rel).is_file():
            raise ValueError(f"Missing required Mac file: {src_app / rel}")

    staged = out_app or (work_dir / "Chu Chu Rocket Universe Re-United.app")
    if staged.resolve() == src_app.resolve():
        raise ValueError("Refusing to patch the original .app in place")

    _copy_tree(src_app, staged)

    meta_info = macho_patch.patch_metadata_gatekeeper(staged / MAC_META_REL, lan_host)
    macho_patch.enable_lan_ats(staged / MAC_PLIST_REL)
    dylib_info = None
    hooks = None
    ga_sha = _sha256(src_app / MAC_GA_REL)
    dylib_bundled = False
    dylib_source = None
    if inject_dylib:
        dylib_info = macho_patch.inject_load_dylib(staged / MAC_BIN_REL, MAC_DYLIB_INSTALL, strip_codesig=True)
        hooks = apple_hooks.install(staged / MAC_GA_REL, apple_hooks.MAC, ga_sha)
        if dylib_path is None:
            default_ci = ROOT / "work/ci/libReUnitedMac.dylib"
            if default_ci.is_file():
                dylib_path = default_ci
        if dylib_path is not None:
            if not dylib_path.is_file():
                raise ValueError(f"Pre-compiled macOS dylib not found: {dylib_path}")
            di = macho_patch.inspect_macho_64(dylib_path.read_bytes())
            if di["cputype"] != CPU_TYPE_X86_64 or di["filetype"] != MH_DYLIB:
                raise ValueError(
                    f"Expected x86_64 MH_DYLIB for {dylib_path}, got "
                    f"cputype={hex(di['cputype'])} filetype={di['filetype']}"
                )
            dst_dylib = staged / "Contents/Frameworks/libReUnitedMac.dylib"
            dst_dylib.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(dylib_path, dst_dylib)
            dylib_bundled = True
            dylib_source = str(dylib_path.resolve())

    built_dylib = False
    signed = False
    if inject_dylib and sys.platform == "darwin":
        if dylib_bundled and shutil.which("codesign"):
            subprocess.run(["codesign", "--force", "--deep", "--sign", "-", str(staged)], check=True)
            signed = True
        elif not dylib_bundled and shutil.which("clang++"):
            subprocess.run(["bash", str(ROOT / "src/macos/build_macos.sh"), str(staged)], check=True)
            built_dylib = True
            signed = True

    report = {
        "source": str(source.resolve()),
        "staged_app": str(staged.resolve()),
        "game_assembly_sha256": ga_sha,
        "lan_host": lan_host,
        "metadata_patch": meta_info,
        "ats_enabled": True,
        "dylib_install_name": MAC_DYLIB_INSTALL if inject_dylib else None,
        "dylib_patch": dylib_info,
        "hooks": hooks,
        "dylib_bundled": dylib_bundled,
        "dylib_source": dylib_source,
        "dylib_compiled_and_signed": built_dylib,
        "signed": signed,
    }
    report_path = staged.parent / "patch_report.json"
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    print(f"Staged native macOS bundle: {staged}")
    print(f"Report written: {report_path}")
    if inject_dylib and not signed:
        if dylib_bundled:
            print("On a Mac, ad-hoc sign the app (no compiler needed):")
            print(f'  codesign --force --deep --sign - "{staged}"')
        else:
            print("On a Mac, compile libReUnitedMac.dylib and ad-hoc sign:")
            print(f'  bash src/macos/build_macos.sh "{staged}"')
    return report


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Path to Mac 1.2.1 .app directory or .dmg")
    parser.add_argument("--out", type=Path, default=None, help="Output staged .app path")
    parser.add_argument("--lan-host", default=DEFAULT_LAN_HOST, help="Gatekeeper LAN URL (<= 37 bytes)")
    parser.add_argument("--no-dylib", action="store_true", help="Skip LC_LOAD_DYLIB injection")
    parser.add_argument("--dylib", type=Path, default=None, help="Pre-compiled x86_64 libReUnitedMac.dylib (e.g. from GitHub Actions CI)")
    args = parser.parse_args()
    patch_macos(args.source, args.out, args.lan_host, not args.no_dylib, args.dylib)
    return 0


if __name__ == "__main__":
    sys.exit(main())
