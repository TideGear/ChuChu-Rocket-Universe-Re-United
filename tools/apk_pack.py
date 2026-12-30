"""Pure-Python 16 KB-aligned APK packer (no aapt2 or zipalign needed at runtime).

Produces ZIP archives matching ``zipalign -c -P 16 4``:
- Every ZIP_STORED ``lib/**/*.so`` entry starts at a 16,384-byte file offset.
- Every other ZIP_STORED entry (``resources.arsc``, ``assets/**``, icons) starts at a 4-byte offset.
- ``AndroidManifest.xml`` and ``classes*.dex`` are ZIP_DEFLATED.
"""
from __future__ import annotations

from pathlib import Path
import struct
import zipfile

PAGE_ALIGN = 16384
STORE_ALIGN = 4
# Android's zipalign padding extra field ID (ignored by ZIP parsers, recognized by zipalign).
_EXTRA_ALIGN_ID = 0xD935


def _pad_extra(offset: int, name_len: int, align: int) -> bytes:
    if align <= 1:
        return b""
    rem = (offset + 30 + name_len) % align
    return b"" if rem == 0 else (b"\x00" * (align - rem))


def _write_entry(
    zf: zipfile.ZipFile,
    arcname: str,
    data: bytes | Path,
    compress_type: int,
    align: int = 1,
) -> None:
    name_bytes = arcname.encode("utf-8")
    zi = zipfile.ZipInfo(arcname)
    zi.compress_type = compress_type
    zi.create_system = 3  # Unix
    zi.external_attr = 0o100644 << 16
    if compress_type == zipfile.ZIP_STORED and align > 1:
        zi.extra = _pad_extra(zf.fp.tell(), len(name_bytes), align)
    if isinstance(data, Path):
        if compress_type == zipfile.ZIP_STORED:
            # Stream large files directly without loading entire .so or asset into RAM.
            file_size = data.stat().st_size
            zi.file_size = file_size
            zi.compress_size = file_size
            zi.CRC = 0
            # zipfile computes CRC while streaming via open(..., "w").
            with zf.open(zi, mode="w") as dst, data.open("rb") as src:
                while True:
                    chunk = src.read(1 << 20)
                    if not chunk:
                        break
                    dst.write(chunk)
        else:
            zf.writestr(zi, data.read_bytes(), compress_type=compress_type)
    else:
        zf.writestr(zi, data, compress_type=compress_type)


def _write_entry_manual_stored(
    zf: zipfile.ZipFile,
    arcname: str,
    data: bytes | Path,
    align: int,
) -> None:
    """Write a ZIP_STORED entry guaranteeing exact data-offset alignment.

    Python's ``ZipFile.open(..., 'w')`` emits a data descriptor flag (bit 3) and
    may differ from ``writestr`` header size; writing via ``writestr`` for in-memory
    bytes or manually writing the local header for streamed files guarantees the
    exact offset checked by ``zipalign -c -P 16 4``.
    """
    import zlib

    name_bytes = arcname.encode("utf-8")
    off = zf.fp.tell()
    extra = _pad_extra(off, len(name_bytes), align)
    zi = zipfile.ZipInfo(arcname)
    zi.compress_type = zipfile.ZIP_STORED
    zi.create_system = 3
    zi.external_attr = 0o100644 << 16
    zi.extra = extra
    zi.flag_bits = 0  # No data descriptor; header matches exact file offset.
    if isinstance(data, bytes):
        size = len(data)
        crc = zlib.crc32(data) & 0xFFFFFFFF
        zi.file_size = size
        zi.compress_size = size
        zi.CRC = crc
        zi.header_offset = off
        zf.fp.write(zi.FileHeader(zip64=False))
        data_pos = zf.fp.tell()
        assert data_pos % align == 0, f"Misaligned {arcname}: {data_pos} % {align} != 0"
        zf.fp.write(data)
    else:
        size = data.stat().st_size
        crc = 0
        with data.open("rb") as src:
            while True:
                chunk = src.read(1 << 20)
                if not chunk:
                    break
                crc = zlib.crc32(chunk, crc)
        crc &= 0xFFFFFFFF
        zi.file_size = size
        zi.compress_size = size
        zi.CRC = crc
        zi.header_offset = off
        zf.fp.write(zi.FileHeader(zip64=False))
        data_pos = zf.fp.tell()
        assert data_pos % align == 0, f"Misaligned {arcname}: {data_pos} % {align} != 0"
        with data.open("rb") as src:
            while True:
                chunk = src.read(1 << 20)
                if not chunk:
                    break
                zf.fp.write(chunk)
    zf.filelist.append(zi)
    zf.NameToInfo[zi.filename] = zi
    zf.start_dir = zf.fp.tell()
    zf._didModify = True


def pack_aligned_apk(
    template_apk: Path,
    dex_files: list[tuple[str, Path]],
    so_files: list[tuple[str, Path]],
    icon_pngs: dict[str, bytes],
    assets_dir: Path,
    out_apk: Path,
    progress_cb=None,
) -> Path:
    """Assemble an unsigned 16 KB-aligned APK from template + runtime + converted assets.

    Args:
        template_apk: Compiled base APK containing AndroidManifest.xml, resources.arsc,
            and placeholder res/mipmap-*/ic_launcher.png entries.
        dex_files: List of ``(arcname, path)`` e.g. ``[("classes.dex", ...), ("classes2.dex", ...)]``.
        so_files: List of ``(arcname, path)`` e.g. ``[("lib/arm64-v8a/libunity.so", ...), ...]``.
        icon_pngs: Map of density folder (e.g. ``"mipmap-mdpi"``) -> PNG bytes.
        assets_dir: Directory whose files are written under ``assets/``.
        out_apk: Output unsigned APK path.
        progress_cb: Optional ``callable(done_count, total_count, current_label)``.
    """
    template_apk = Path(template_apk)
    assets_dir = Path(assets_dir)
    out_apk = Path(out_apk)
    out_apk.parent.mkdir(parents=True, exist_ok=True)
    tmp_apk = out_apk.with_suffix(out_apk.suffix + ".part")

    asset_files = sorted(p for p in assets_dir.rglob("*") if p.is_file())
    with zipfile.ZipFile(template_apk, "r") as tpl:
        tpl_infos = tpl.infolist()

    total = len(tpl_infos) + len(dex_files) + len(so_files) + len(asset_files)
    done = 0

    def tick(label: str) -> None:
        nonlocal done
        done += 1
        if progress_cb is not None and (done == total or done == 1 or done % 10 == 0):
            progress_cb(done, total, label)

    with zipfile.ZipFile(template_apk, "r") as tpl, zipfile.ZipFile(
        tmp_apk, "w", allowZip64=False
    ) as zf:
        # 1. Template entries (AndroidManifest.xml, resources.arsc, res/*).
        for info in tpl_infos:
            name = info.filename
            data = tpl.read(name)
            if name.startswith("res/mipmap-") and name.endswith("/ic_launcher.png"):
                # Match "res/mipmap-xxxhdpi-v4/ic_launcher.png" -> "mipmap-xxxhdpi".
                folder = name.split("/", 2)[1].split("-v", 1)[0]
                if folder in icon_pngs:
                    data = icon_pngs[folder]
                _write_entry_manual_stored(zf, name, data, STORE_ALIGN)
            elif info.compress_type == zipfile.ZIP_STORED or name == "resources.arsc":
                _write_entry_manual_stored(zf, name, data, STORE_ALIGN)
            else:
                _write_entry(zf, name, data, zipfile.ZIP_DEFLATED, 1)
            tick(name)

        # 2. DEX files (deflated).
        for arcname, path in dex_files:
            _write_entry(zf, arcname, Path(path), zipfile.ZIP_DEFLATED, 1)
            tick(arcname)

        # 3. Native ARM64 .so libraries (ZIP_STORED, 16 KB aligned).
        for arcname, path in so_files:
            _write_entry_manual_stored(zf, arcname, Path(path), PAGE_ALIGN)
            tick(arcname)

        # 4. Assets (ZIP_STORED, 4-byte aligned for direct AssetManager mmap).
        for fp in asset_files:
            arcname = "assets/" + fp.relative_to(assets_dir).as_posix()
            _write_entry_manual_stored(zf, arcname, fp, STORE_ALIGN)
            tick(arcname)

    tmp_apk.replace(out_apk)
    return out_apk
