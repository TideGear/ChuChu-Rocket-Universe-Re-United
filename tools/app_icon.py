"""Extract and embed original app icons for local Windows and Android builds."""
from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
import io
from pathlib import Path
import struct
import sys
import zlib

from PIL import Image

PNG_SIG = b"\x89PNG\r\n\x1a\n"
ANDROID_MIPMAPS = (
    ("mipmap-mdpi", 48),
    ("mipmap-hdpi", 72),
    ("mipmap-xhdpi", 96),
    ("mipmap-xxhdpi", 144),
    ("mipmap-xxxhdpi", 192),
)
WIN_ICON_SIZES = [(256, 256), (128, 128), (64, 64), (48, 48), (32, 32), (16, 16)]

RT_ICON = 3
RT_GROUP_ICON = 14


def _png_chunk(ctype: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(ctype + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + ctype + data + struct.pack(">I", crc)


def decode_cgbi_png(path: Path) -> Image.Image:
    """Decode standard or Apple CgBI-crushed PNG into RGBA Pillow Image."""
    raw = path.read_bytes()
    if not raw.startswith(PNG_SIG):
        raise ValueError(f"Not a PNG file: {path}")

    pos = len(PNG_SIG)
    has_cgbi = False
    ihdr = None
    idat_parts: list[bytes] = []
    other_chunks: list[tuple[bytes, bytes]] = []

    while pos + 8 <= len(raw):
        length = struct.unpack_from(">I", raw, pos)[0]
        ctype = raw[pos + 4 : pos + 8]
        cdata = raw[pos + 8 : pos + 8 + length]
        pos += 12 + length
        if ctype == b"CgBI":
            has_cgbi = True
        elif ctype == b"IHDR":
            ihdr = cdata
        elif ctype == b"IDAT":
            idat_parts.append(cdata)
        elif ctype == b"IEND":
            break
        elif not has_cgbi:
            other_chunks.append((ctype, cdata))

    if not has_cgbi:
        return Image.open(io.BytesIO(raw)).convert("RGBA")

    if ihdr is None or not idat_parts:
        raise ValueError(f"Invalid CgBI PNG: {path}")

    # Apple CgBI uses raw deflate (no zlib wrapper) and premultiplied BGRA.
    inflated = zlib.decompress(b"".join(idat_parts), -15)
    std_png = bytearray(PNG_SIG)
    std_png += _png_chunk(b"IHDR", ihdr)
    std_png += _png_chunk(b"IDAT", zlib.compress(inflated, 6))
    std_png += _png_chunk(b"IEND", b"")

    img = Image.open(io.BytesIO(bytes(std_png))).convert("RGBA")
    px = bytearray(img.tobytes())
    for i in range(0, len(px), 4):
        b, g, r, a = px[i], px[i + 1], px[i + 2], px[i + 3]
        if 0 < a < 255:
            r = min(255, round(r * 255 / a))
            g = min(255, round(g * 255 / a))
            b = min(255, round(b * 255 / a))
        px[i], px[i + 1], px[i + 2], px[i + 3] = r, g, b, a
    return Image.frombytes("RGBA", img.size, bytes(px))


def find_ios_app_icon(ios_app_dir: Path) -> Path:
    candidates = sorted(
        (p for p in ios_app_dir.glob("AppIcon*.png") if p.is_file()),
        key=lambda p: p.stat().st_size,
        reverse=True,
    )
    if not candidates:
        raise FileNotFoundError(f"No AppIcon*.png found in {ios_app_dir}")
    # Prefer highest decoded resolution, breaking ties by file size.
    best_path = candidates[0]
    best_area = -1
    for p in candidates:
        try:
            with Image.open(p) as im:
                area = im.size[0] * im.size[1]
        except Exception:
            area = 0
        if area > best_area:
            best_area = area
            best_path = p
    return best_path


def stage_android_icons(ios_app_dir: Path, stage_res_dir: Path) -> Path:
    """Decode iOS AppIcon and emit ic_launcher.png across all mipmap densities."""
    icon_src = find_ios_app_icon(ios_app_dir)
    img = decode_cgbi_png(icon_src)
    for folder, size in ANDROID_MIPMAPS:
        out_dir = stage_res_dir / folder
        out_dir.mkdir(parents=True, exist_ok=True)
        resized = img.resize((size, size), Image.Resampling.LANCZOS)
        resized.save(out_dir / "ic_launcher.png", format="PNG")
    return icon_src


def _build_ico_bytes(icns_path: Path) -> list[tuple[int, int, int, int, int, int, bytes]]:
    """Return list of (width_byte, height_byte, colors, planes, bitcount, size, data)."""
    img = Image.open(icns_path).convert("RGBA")
    buf = io.BytesIO()
    img.save(buf, format="ICO", sizes=WIN_ICON_SIZES)
    ico = buf.getvalue()

    reserved, itype, count = struct.unpack_from("<HHH", ico, 0)
    if reserved != 0 or itype != 1 or count == 0:
        raise ValueError(f"Failed to encode ICO from {icns_path}")

    entries: list[tuple[int, int, int, int, int, int, bytes]] = []
    for i in range(count):
        off = 6 + i * 16
        w, h, colors, _res, planes, bitcount, size, data_off = struct.unpack_from("<BBBBHHII", ico, off)
        data = ico[data_off : data_off + size]
        entries.append((w, h, colors, planes, bitcount, size, data))
    return entries


def _enum_res_ids_and_langs(k32, exe_path: Path, rtype: int) -> list[tuple[int | str, int]]:
    LOAD_LIBRARY_AS_DATAFILE = 0x2
    hmod = k32.LoadLibraryExW(str(exe_path), None, LOAD_LIBRARY_AS_DATAFILE)
    if not hmod:
        return []
    found: list[tuple[int | str, int]] = []
    try:
        names: list[int | str] = []
        ENUM_NAME_PROC = ctypes.WINFUNCTYPE(
            wintypes.BOOL, wintypes.HMODULE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p
        )
        ENUM_LANG_PROC = ctypes.WINFUNCTYPE(
            wintypes.BOOL, wintypes.HMODULE, ctypes.c_void_p, ctypes.c_void_p, wintypes.WORD, ctypes.c_void_p
        )

        def on_name(_hm, _rt, rn, _lp):
            if rn is None:
                return True
            if rn < 0x10000:
                names.append(int(rn))
            else:
                names.append(ctypes.wstring_at(rn))
            return True

        k32.EnumResourceNamesW(hmod, ctypes.c_void_p(rtype), ENUM_NAME_PROC(on_name), None)

        for rn in names:
            rn_arg = ctypes.c_void_p(rn) if isinstance(rn, int) else ctypes.c_wchar_p(rn)
            langs: list[int] = []

            def on_lang(_hm, _rt, _rn, lang, _lp):
                langs.append(int(lang))
                return True

            k32.EnumResourceLanguagesW(hmod, ctypes.c_void_p(rtype), rn_arg, ENUM_LANG_PROC(on_lang), None)
            for lang in langs:
                found.append((rn, lang))
    finally:
        k32.FreeLibrary(hmod)
    return found


def embed_windows_icon(icns_path: Path, exe_path: Path) -> None:
    """Replace RT_GROUP_ICON and RT_ICON in a Windows PE executable using PlayerIcon.icns."""
    if sys.platform != "win32":
        raise RuntimeError("embed_windows_icon is only supported on Windows")
    if not icns_path.is_file():
        raise FileNotFoundError(icns_path)
    if not exe_path.is_file():
        raise FileNotFoundError(exe_path)

    entries = _build_ico_bytes(icns_path)

    k32 = ctypes.windll.kernel32
    k32.LoadLibraryExW.restype = wintypes.HMODULE
    k32.LoadLibraryExW.argtypes = [wintypes.LPCWSTR, wintypes.HANDLE, wintypes.DWORD]
    k32.EnumResourceNamesW.argtypes = [wintypes.HMODULE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p]
    k32.EnumResourceLanguagesW.argtypes = [
        wintypes.HMODULE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p
    ]
    k32.FreeLibrary.argtypes = [wintypes.HMODULE]

    k32.BeginUpdateResourceW.restype = wintypes.HANDLE
    k32.BeginUpdateResourceW.argtypes = [wintypes.LPCWSTR, wintypes.BOOL]
    k32.UpdateResourceW.restype = wintypes.BOOL
    k32.UpdateResourceW.argtypes = [
        wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, wintypes.WORD, ctypes.c_void_p, wintypes.DWORD
    ]
    k32.EndUpdateResourceW.restype = wintypes.BOOL
    k32.EndUpdateResourceW.argtypes = [wintypes.HANDLE, wintypes.BOOL]

    old_groups = _enum_res_ids_and_langs(k32, exe_path, RT_GROUP_ICON)
    old_icons = _enum_res_ids_and_langs(k32, exe_path, RT_ICON)

    group_id: int | str = old_groups[0][0] if old_groups else 1
    lang_id = 0x0409

    hupd = k32.BeginUpdateResourceW(str(exe_path), False)
    if not hupd:
        raise ctypes.WinError()

    committed = False
    try:
        for rn, lang in old_icons:
            rn_arg = ctypes.c_void_p(rn) if isinstance(rn, int) else ctypes.c_wchar_p(rn)
            if not k32.UpdateResourceW(hupd, ctypes.c_void_p(RT_ICON), rn_arg, lang, None, 0):
                raise ctypes.WinError()
        for rn, lang in old_groups:
            rn_arg = ctypes.c_void_p(rn) if isinstance(rn, int) else ctypes.c_wchar_p(rn)
            if not k32.UpdateResourceW(hupd, ctypes.c_void_p(RT_GROUP_ICON), rn_arg, lang, None, 0):
                raise ctypes.WinError()

        grp = bytearray(struct.pack("<HHH", 0, 1, len(entries)))
        for idx, (w, h, colors, planes, bitcount, size, data) in enumerate(entries, start=1):
            buf = ctypes.create_string_buffer(data, size)
            if not k32.UpdateResourceW(hupd, ctypes.c_void_p(RT_ICON), ctypes.c_void_p(idx), lang_id, buf, size):
                raise ctypes.WinError()
            grp += struct.pack("<BBBBHHIH", w, h, colors, 0, planes, bitcount, size, idx)

        grp_buf = ctypes.create_string_buffer(bytes(grp), len(grp))
        grp_arg = ctypes.c_void_p(group_id) if isinstance(group_id, int) else ctypes.c_wchar_p(group_id)
        if not k32.UpdateResourceW(
            hupd, ctypes.c_void_p(RT_GROUP_ICON), grp_arg, lang_id, grp_buf, len(grp)
        ):
            raise ctypes.WinError()

        if not k32.EndUpdateResourceW(hupd, False):
            raise ctypes.WinError()
        committed = True
    finally:
        if not committed:
            k32.EndUpdateResourceW(hupd, True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_win = sub.add_parser("win", help="Embed PlayerIcon.icns into a Windows PE executable")
    p_win.add_argument("icns", type=Path)
    p_win.add_argument("exe", type=Path)

    p_and = sub.add_parser("android", help="Extract iOS AppIcon into Android mipmap-* folders")
    p_and.add_argument("ios_app", type=Path)
    p_and.add_argument("res_dir", type=Path)

    args = parser.parse_args()
    if args.cmd == "win":
        embed_windows_icon(args.icns, args.exe)
        print(f"Embedded Windows icon from {args.icns.name} into {args.exe}")
    elif args.cmd == "android":
        src = stage_android_icons(args.ios_app, args.res_dir)
        print(f"Staged Android mipmap icons from {src.name} into {args.res_dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
