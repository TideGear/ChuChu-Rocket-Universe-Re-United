"""Download/verify/extract Unity 2020.3.12f1 Android IL2CPP player (NSIS64 fork) into work/unityandroid/player."""
import argparse
import hashlib
from pathlib import Path
import sys
import urllib.request

import unity_installer

ROOT = Path(__file__).resolve().parents[1]
INSTALLER_URL = (
    "https://download.unity3d.com/download_unity/b3b2c6512326/"
    "TargetSupportInstaller/UnitySetup-Android-Support-for-Editor-2020.3.12f1.exe"
)
INSTALLER_SIZE = 252821240
INSTALLER_SHA256 = "de530692f915030909dc63cb376cb61a815bf7a3e5406db09da56339c03c48a5"

REQUIRED_FILES = [
    "Data/unity default resources",
    "Variations/il2cpp/Release/Classes/classes.jar",
    "Variations/il2cpp/Release/Classes/classes.dex",
    "Variations/il2cpp/Release/Libs/arm64-v8a/libunity.so",
    "Variations/il2cpp/Release/Libs/arm64-v8a/libmain.so",
]


def _sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _wanted(folder: str, name: str) -> bool:
    return (folder.startswith("Variations/il2cpp/Release") or folder == "Data"
            or "unity_builtin" in name.lower() or "unity default resources" in name.lower())


def ensure_unity_android(work_dir: Path | None = None, progress_cb=None) -> Path:
    work = Path(work_dir) if work_dir is not None else ROOT / "work"
    player = work / "unityandroid/player"
    if all((player / rel).is_file() for rel in REQUIRED_FILES):
        if progress_cb is not None:
            progress_cb(1.0, "Unity 2020.3.12f1 player ready (cached)")
        return player

    dl_dir = work / "dl"
    dl_dir.mkdir(parents=True, exist_ok=True)
    exe = dl_dir / "unity-android-2020.3.12f1.exe"
    if not exe.is_file() or exe.stat().st_size != INSTALLER_SIZE:
        part = exe.with_suffix(".exe.part")
        print(f"Downloading Unity 2020.3.12f1 Android player -> {exe} ...")
        req = urllib.request.Request(INSTALLER_URL, headers={"User-Agent": "ReUnited-Builder"})
        with urllib.request.urlopen(req, timeout=60) as resp, part.open("wb") as out:
            got = 0
            last_pct = -1
            while True:
                chunk = resp.read(1 << 18)
                if not chunk:
                    break
                out.write(chunk)
                got += len(chunk)
                pct = int(got * 100 / INSTALLER_SIZE)
                if progress_cb is not None and pct != last_pct:
                    last_pct = pct
                    mb_got = got / (1024 * 1024)
                    mb_tot = INSTALLER_SIZE / (1024 * 1024)
                    progress_cb(0.45 * min(1.0, got / INSTALLER_SIZE), f"Downloading Unity player ({mb_got:.0f}/{mb_tot:.0f} MB)")
        part.replace(exe)
    if progress_cb is not None:
        progress_cb(0.48, "Verifying Unity player SHA-256")
    digest = _sha256(exe)
    if digest != INSTALLER_SHA256:
        raise ValueError(f"SHA-256 mismatch for {exe}: {digest} != {INSTALLER_SHA256}")

    count = unity_installer.extract(exe, player, _wanted, progress_cb)
    print(f"Extracted {count} files to {player}")
    missing = [rel for rel in REQUIRED_FILES if not (player / rel).is_file()]
    if missing:
        raise FileNotFoundError(f"Missing required files after extraction: {missing}")
    return player


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Verify/report required Unity 2020.3.12f1 Android files")
    parser.add_argument("--work", type=Path, default=ROOT / "work", help="Work directory")
    args = parser.parse_args()

    player = args.work / "unityandroid/player"
    if args.check:
        missing = [rel for rel in REQUIRED_FILES if not (player / rel).is_file()]
        if missing:
            print(f"Missing files under {player}: {missing}", file=sys.stderr)
            return 1
        print(f"Unity 2020.3.12f1 Android player OK: {player}")
        for rel in REQUIRED_FILES:
            p = player / rel
            print(f"  {rel} ({p.stat().st_size:,} bytes)")
        return 0

    player = ensure_unity_android(args.work)
    print(f"Ready: {player}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
