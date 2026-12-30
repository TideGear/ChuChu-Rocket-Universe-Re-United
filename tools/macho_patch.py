"""Shared pure-Python Mach-O 64-bit, IL2CPP metadata, and Info.plist patching helpers."""
from pathlib import Path
import plistlib
import struct

MH_MAGIC_64 = 0xFEEDFACF
LC_SEGMENT_64 = 0x19
LC_LOAD_DYLIB = 0xC
LC_CODE_SIGNATURE = 0x1D
LC_LOAD_WEAK_DYLIB = 0x80000018
LC_RPATH = 0x8000001C
LC_REEXPORT_DYLIB = 0x8000001F
LC_LOAD_UPWARD_DYLIB = 0x80000023

DYLIB_CMDS = (LC_LOAD_DYLIB, LC_LOAD_WEAK_DYLIB, LC_REEXPORT_DYLIB, LC_LOAD_UPWARD_DYLIB)
METADATA_MAGIC = 0xFAB11BAF
GATEKEEPER_URL = b"https://gatekeeper.hardlightgames.com"


def inspect_macho_64(data: bytes) -> dict:
    """Parse 64-bit little-endian Mach-O header and load commands."""
    if len(data) < 32:
        raise ValueError("Mach-O data too short")
    magic = struct.unpack_from("<I", data, 0)[0]
    if magic != MH_MAGIC_64:
        raise ValueError(f"Expected 64-bit LE Mach-O (0xFEEDFACF), got {hex(magic)}")
    cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags, _reserved = struct.unpack_from("<7I", data, 4)
    if 32 + sizeofcmds > len(data):
        raise ValueError("Mach-O load commands extend past end of file")

    off = 32
    min_sect_off = len(data)
    dylibs = []
    rpaths = []
    has_codesig = False
    cmds = []
    for _ in range(ncmds):
        if off + 8 > 32 + sizeofcmds:
            raise ValueError("Truncated Mach-O load command")
        cmd, cmdsize = struct.unpack_from("<2I", data, off)
        if cmdsize < 8 or off + cmdsize > 32 + sizeofcmds:
            raise ValueError(f"Invalid load command size {cmdsize} at {hex(off)}")
        cmds.append((off, cmd, cmdsize))
        if cmd == LC_SEGMENT_64:
            nsects = struct.unpack_from("<I", data, off + 64)[0]
            so = off + 72
            for _s in range(nsects):
                if so + 80 > off + cmdsize:
                    raise ValueError("Truncated Mach-O section_64 header")
                s_off = struct.unpack_from("<I", data, so + 48)[0]
                if 0 < s_off < min_sect_off:
                    min_sect_off = s_off
                so += 80
        elif cmd in DYLIB_CMDS:
            str_off = struct.unpack_from("<I", data, off + 8)[0]
            if str_off >= cmdsize:
                raise ValueError(f"Invalid dylib name offset {str_off}")
            name = data[off + str_off : off + cmdsize].split(b"\0", 1)[0].decode("utf-8", "replace")
            dylibs.append((cmd, name))
        elif cmd == LC_RPATH:
            str_off = struct.unpack_from("<I", data, off + 8)[0]
            if str_off >= cmdsize:
                raise ValueError(f"Invalid rpath offset {str_off}")
            name = data[off + str_off : off + cmdsize].split(b"\0", 1)[0].decode("utf-8", "replace")
            rpaths.append(name)
        elif cmd == LC_CODE_SIGNATURE:
            has_codesig = True
        off += cmdsize

    free_hdr_pad = min_sect_off - (32 + sizeofcmds)
    return {
        "cputype": cputype,
        "cpusubtype": cpusubtype,
        "filetype": filetype,
        "ncmds": ncmds,
        "sizeofcmds": sizeofcmds,
        "flags": flags,
        "min_sect_off": min_sect_off,
        "free_hdr_pad": free_hdr_pad,
        "dylibs": dylibs,
        "rpaths": rpaths,
        "has_codesig": has_codesig,
        "cmds": cmds,
    }


def inject_load_dylib(binary_path: Path, dylib_install_name: str, strip_codesig: bool = True) -> dict:
    """Inject an LC_LOAD_DYLIB command into a 64-bit LE Mach-O, optionally removing LC_CODE_SIGNATURE."""
    buf = bytearray(binary_path.read_bytes())
    info = inspect_macho_64(bytes(buf))
    ncmds = info["ncmds"]
    sizeofcmds = info["sizeofcmds"]
    min_sect_off = info["min_sect_off"]
    stripped_codesig = False

    if strip_codesig and info["has_codesig"]:
        kept = bytearray()
        new_ncmds = 0
        for off, cmd, cmdsize in info["cmds"]:
            if cmd == LC_CODE_SIGNATURE:
                stripped_codesig = True
                continue
            kept.extend(buf[off : off + cmdsize])
            new_ncmds += 1
        old_end = 32 + sizeofcmds
        buf[32 : 32 + len(kept)] = kept
        buf[32 + len(kept) : old_end] = b"\0" * (old_end - (32 + len(kept)))
        ncmds = new_ncmds
        sizeofcmds = len(kept)
        struct.pack_into("<2I", buf, 16, ncmds, sizeofcmds)

    already_present = any(
        cmd in (LC_LOAD_DYLIB, LC_LOAD_WEAK_DYLIB) and name == dylib_install_name
        for cmd, name in info["dylibs"]
    )
    if already_present:
        if stripped_codesig:
            binary_path.write_bytes(buf)
        return {
            "ncmds": ncmds,
            "sizeofcmds": sizeofcmds,
            "free_pad_after": min_sect_off - (32 + sizeofcmds),
            "stripped_codesig": stripped_codesig,
            "already_present": True,
        }

    name_b = dylib_install_name.encode("utf-8")
    cmdsize = (24 + len(name_b) + 1 + 7) & ~7
    new_sizeofcmds = sizeofcmds + cmdsize
    if 32 + new_sizeofcmds > min_sect_off:
        raise ValueError(
            f"Not enough Mach-O header padding in {binary_path}: need {cmdsize} bytes, "
            f"have {min_sect_off - (32 + sizeofcmds)} bytes"
        )

    cmd_blob = bytearray(cmdsize)
    struct.pack_into("<6I", cmd_blob, 0, LC_LOAD_DYLIB, cmdsize, 24, 2, 0x00010000, 0x00010000)
    cmd_blob[24 : 24 + len(name_b)] = name_b

    insert_at = 32 + sizeofcmds
    buf[insert_at : insert_at + cmdsize] = cmd_blob
    ncmds += 1
    sizeofcmds = new_sizeofcmds
    struct.pack_into("<2I", buf, 16, ncmds, sizeofcmds)
    binary_path.write_bytes(buf)

    return {
        "ncmds": ncmds,
        "sizeofcmds": sizeofcmds,
        "free_pad_after": min_sect_off - (32 + sizeofcmds),
        "stripped_codesig": stripped_codesig,
        "already_present": False,
    }


def patch_metadata_gatekeeper(meta_path: Path, new_url: str) -> dict:
    """Replace the gatekeeper URL literal in-place inside IL2CPP global-metadata.dat (v24 or v27)."""
    if not (new_url.startswith("http://") or new_url.startswith("https://")):
        raise ValueError(f"Gatekeeper URL must start with http:// or https://: {new_url}")
    url_b = new_url.encode("utf-8")
    if len(url_b) > len(GATEKEEPER_URL):
        raise ValueError(f"Gatekeeper URL exceeds {len(GATEKEEPER_URL)} bytes: {new_url}")

    buf = bytearray(meta_path.read_bytes())
    if len(buf) < 24:
        raise ValueError(f"Metadata file too small: {meta_path}")
    magic, ver, lit_off, lit_sz, str_off, str_sz = struct.unpack_from("<6I", buf, 0)
    if magic != METADATA_MAGIC or ver not in (24, 27):
        raise ValueError(f"Unsupported global-metadata.dat header: magic={hex(magic)} version={ver}")
    if lit_off < 24 or lit_off % 4 or lit_sz % 8 or lit_off + lit_sz > str_off or str_off + str_sz > len(buf):
        raise ValueError("Invalid global-metadata.dat string literal table bounds")

    pos = lit_off
    end = lit_off + lit_sz
    already_match = None
    while pos + 8 <= end:
        ln, so = struct.unpack_from("<2I", buf, pos)
        if so + ln <= str_sz:
            raw = bytes(buf[str_off + so : str_off + so + ln])
            if ln == len(GATEKEEPER_URL) and raw == GATEKEEPER_URL:
                slot_start = str_off + so
                buf[slot_start : slot_start + len(GATEKEEPER_URL)] = url_b + b"\0" * (len(GATEKEEPER_URL) - len(url_b))
                struct.pack_into("<I", buf, pos, len(url_b))
                meta_path.write_bytes(buf)
                return {
                    "version": ver,
                    "entry_off": pos,
                    "str_off": slot_start,
                    "old_url": GATEKEEPER_URL.decode("utf-8"),
                    "new_url": new_url,
                    "already_patched": False,
                }
            if raw == url_b and already_match is None:
                already_match = (pos, str_off + so)
        pos += 8

    if already_match is not None:
        return {
            "version": ver,
            "entry_off": already_match[0],
            "str_off": already_match[1],
            "old_url": GATEKEEPER_URL.decode("utf-8"),
            "new_url": new_url,
            "already_patched": True,
        }
    raise ValueError(f"Gatekeeper URL literal not found in {meta_path}")


def enable_lan_ats(plist_path: Path) -> None:
    """Allow HTTP LAN connections in Info.plist NSAppTransportSecurity."""
    info = plistlib.loads(plist_path.read_bytes())
    if not isinstance(info, dict):
        raise ValueError(f"Invalid Info.plist root object: {plist_path}")
    ats = info.get("NSAppTransportSecurity")
    if not isinstance(ats, dict):
        ats = {}
        info["NSAppTransportSecurity"] = ats
    ats["NSAllowsArbitraryLoads"] = True
    plist_path.write_bytes(plistlib.dumps(info, fmt=plistlib.FMT_XML))


# iOS 1.3.0 messages that are not true in our builds: saves stay on the device, so nothing reaches iCloud.
UNTRUE_TEXTS = (b"BODY_SAVEGAME_ICLOUD_TIP",)


def blank_untrue_texts(path: Path) -> int:
    """Replace those messages in one "Language Strings/*.bytes" file with spaces. Every length in the file stays the same."""
    buf = bytearray(path.read_bytes())
    done = 0
    for key in UNTRUE_TEXTS:
        at = buf.find(b"\x01" + bytes([len(key) + 1]) + key + b"\x02")    # stored lengths are one too large
        if at < 0:
            continue
        at += len(key) + 3
        size = shift = 0
        while True:
            b = buf[at]
            at += 1
            size |= (b & 0x7F) << shift
            shift += 7
            if b < 0x80:
                break
        size -= 1
        bytes(buf[at : at + size]).decode("utf-8")
        buf[at : at + size] = b" " * size
        done += 1
    if done:
        path.write_bytes(buf)
    return done
