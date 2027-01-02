"""Unpack the installers of Unity 2020. Usage: python tools/unity_installer.py installer.exe folder    (the Windows x64 player)"""
import lzma
from pathlib import Path
import struct
import sys
import zlib


def extract(exe_path: Path, out_root: Path, wanted, progress_cb=None) -> int:
    """Extract Unity's 64-bit NSIS-3 fork (36-byte entries, 8 extra header bytes) in pure Python. 7-Zip cannot read it.

    wanted(folder, name) says which files to unpack.
    """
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
                if not wanted(dclean, name):
                    continue
                if (dclean, name) in seen:
                    continue
                seen.add((dclean, name))
                targets.append((dclean, name, pos))

        count = 0
        total = max(1, len(targets))
        for idx, (dclean, name, pos) in enumerate(targets, start=1):
            dst = (out_root / dclean / name).resolve()
            if not dst.is_relative_to(out_root.resolve()):
                raise ValueError(f"{exe_path.name} names a file outside its folder")
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_bytes(extract_at(pos))
            count += 1
            if progress_cb is not None and (idx == total or idx == 1 or idx % 5 == 0):
                progress_cb(0.5 + 0.5 * (idx / total), f"Extracting Unity player ({idx}/{total})")
        return count


def windows_player(folder, name):
    return (folder + "/").startswith("Variations/win64_nondevelopment_il2cpp/") and not name.endswith((".pdb", ".lib"))


if __name__ == "__main__":
    if not extract(Path(sys.argv[1]), Path(sys.argv[2]), windows_player):
        sys.exit("The installer has no Windows x64 player")
