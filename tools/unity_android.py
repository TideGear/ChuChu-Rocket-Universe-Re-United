"""Download/verify/extract Unity 2020.3.12f1 Android IL2CPP player (NSIS64 fork) into work/unityandroid/player."""
import argparse
import hashlib
import lzma
from pathlib import Path
import struct
import sys
import urllib.request
import zlib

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


def _extract_nsis64(exe_path: Path, out_root: Path, progress_cb=None) -> int:
    """Extract Unity's 64-bit NSIS-3 fork (36-byte entries, 8 extra header bytes) in pure Python."""
    with exe_path.open("rb") as fh:
        # Scan the first 2 MB for NullsoftInst magic (always sits right after the NSIS PE stub).
        head = fh.read(2 << 20)
        magic_off = head.find(b"NullsoftInst")
        if magic_off < 8:
            raise ValueError(f"NullsoftInst header not found in {exe_path}")
        # Unity NSIS64 layout relative to flags dword:
        #   flags(4) + 0xdeadbeef(4) + "NullsoftInst"(12) + hsz(4) + asz(8) + reserved(4) + csz(4) + payload
        base = magic_off - 8
        _, sig = struct.unpack_from("<II", head, base)
        if sig != 0xDEADBEEF:
            raise ValueError(f"Unexpected NSIS signature: {hex(sig)}")
        hsz, _asz = struct.unpack_from("<IQ", head, base + 20)
        csz = struct.unpack_from("<I", head, base + 36)[0] & 0x7FFFFFFF
        fh.seek(base + 40)
        hdr_blob = fh.read(csz)
        props = hdr_blob[:5]
        hdr_stream = hdr_blob[5:]
        dec = lzma.decompress(
            props + struct.pack("<Q", 0xFFFFFFFFFFFFFFFF) + hdr_stream,
            format=lzma.FORMAT_ALONE,
        )
        if len(dec) != hsz:
            raise ValueError(f"Decompressed NSIS header size mismatch: {len(dec)} != {hsz}")

        blocks = [struct.unpack_from("<II", dec, 4 + i * 8) for i in range(8)]
        eo, en = blocks[2]
        so, _ = blocks[3]
        data_base = base + 40 + csz

        def gstr(idx: int) -> str:
            p = so + idx * 2
            out = []
            while p + 1 < len(dec):
                c = struct.unpack_from("<H", dec, p)[0]
                p += 2
                if c == 0:
                    break
                if c in (1, 2, 3, 4):
                    p += 2
                    continue
                out.append(chr(c))
            return "".join(out)

        def extract_at(pos: int) -> bytes:
            fh.seek(data_base + pos)
            raw_len = struct.unpack("<I", fh.read(4))[0]
            is_comp = bool(raw_len & 0x80000000)
            clen = raw_len & 0x7FFFFFFF
            payload = fh.read(clen)
            if not is_comp:
                return payload
            if payload[:1] == b"\x5d":
                return lzma.decompress(
                    payload[:5] + struct.pack("<Q", 0xFFFFFFFFFFFFFFFF) + payload[5:],
                    format=lzma.FORMAT_ALONE,
                )
            return zlib.decompress(payload, -15)

        cur_dir = ""
        seen = set()
        targets: list[tuple[str, str, int]] = []
        for i in range(en):
            op, *ps = struct.unpack_from("<9I", dec, eo + i * 36)
            if op == 11:  # EW_CREATEDIR
                cur_dir = gstr(ps[0])
            elif op == 20:  # EW_EXTRACTFILE
                name = gstr(ps[1])
                pos = ps[2] | (ps[3] << 32)
                dclean = cur_dir.lstrip("\\").replace("\\", "/")
                if not (
                    dclean.startswith("Variations/il2cpp/Release")
                    or dclean == "Data"
                    or "unity_builtin" in name.lower()
                    or "unity default resources" in name.lower()
                ):
                    continue
                if (dclean, name) in seen:
                    continue
                seen.add((dclean, name))
                targets.append((dclean, name, pos))

        count = 0
        total = max(1, len(targets))
        for idx, (dclean, name, pos) in enumerate(targets, start=1):
            dst = out_root / dclean / name
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_bytes(extract_at(pos))
            count += 1
            if progress_cb is not None and (idx == total or idx == 1 or idx % 5 == 0):
                progress_cb(0.5 + 0.5 * (idx / total), f"Extracting Unity player ({idx}/{total})")
        return count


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

    count = _extract_nsis64(exe, player, progress_cb=progress_cb)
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
